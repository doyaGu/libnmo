/**
 * @file type_registry_struct_values.c
 * @brief Reflected struct and object-ref value behavior
 */

#include "type/nmo_type_string.h"
#include "type/nmo_type_system.h"
#include "type/nmo_reflection.h"
#include "type/nmo_type_guids.h"
#include "type_value_internal.h"
#include "core/nmo_array.h"
#include "core/nmo_color.h"
#include "core/nmo_error.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

enum { NMO_MAX_TO_STRING_DEPTH = 6 };

/* ============================================================================
 * Reflected struct formatting helpers
 * ============================================================================ */
typedef struct nmo_string_builder_t {
    char *buf;
    size_t cap;
    size_t len;
} nmo_string_builder_t;

static nmo_status_t nmo_sb_append(nmo_string_builder_t *sb, const char *fmt, ...) {
    if (!sb || !fmt) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid string builder args");
    }
    if (sb->cap == 0 || sb->len >= sb->cap) {
        NMO_RETURN_ERROR(NMO_ERR_BUFFER_OVERRUN, NMO_SEVERITY_ERROR, "Buffer too small");
    }

    va_list args;
    va_start(args, fmt);
    int wrote = vsnprintf(sb->buf + sb->len, sb->cap - sb->len, fmt, args);
    va_end(args);

    if (wrote < 0) {
        NMO_RETURN_ERROR(NMO_ERR_INTERNAL, NMO_SEVERITY_ERROR, "Failed to format string");
    }
    if ((size_t)wrote >= sb->cap - sb->len) {
        NMO_RETURN_ERROR(NMO_ERR_BUFFER_OVERRUN, NMO_SEVERITY_ERROR, "Buffer too small");
    }

    sb->len += (size_t)wrote;
    NMO_RETURN_OK();
}

static const nmo_type_descriptor_t *nmo_to_string_resolve_type(
    const nmo_type_registry_t *registry,
    nmo_guid_t guid
) {
    if (!registry) {
        return NULL;
    }

    const nmo_type_descriptor_t *t = nmo_type_registry_find_by_guid(registry, guid);
    return t;
}

static bool nmo_get_specialized_struct_fields(
    const nmo_type_registry_t *registry,
    const nmo_type_descriptor_t *type,
    const nmo_struct_descriptor_t **out_fields,
    size_t *out_field_count)
{
    *out_fields = NULL;
    *out_field_count = 0;

    if (!registry || !type) {
        return false;
    }

    const nmo_specialized_metadata_t *meta =
        nmo_type_registry_get_metadata(registry, type->id);
    if (!meta) {
        return false;
    }

    if (meta->metadata_type == NMO_METADATA_TYPE_STRUCT) {
        *out_fields = meta->struct_meta.fields;
        *out_field_count = meta->struct_meta.field_count;
    } else if (meta->metadata_type == NMO_METADATA_TYPE_UNION) {
        *out_fields = meta->union_meta.fields;
        *out_field_count = meta->union_meta.field_count;
    } else {
        return false;
    }

    return *out_fields && *out_field_count > 0;
}



/* ============================================================================
 * Reflected struct formatter
 * ============================================================================ */
static nmo_status_t nmo_struct_like_to_string(
    const void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer,
    size_t buffer_size,
    int depth
) {
    if (!value || !type || !buffer) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments for struct_to_string");
    }
    if (buffer_size == 0) {
        NMO_RETURN_ERROR(NMO_ERR_BUFFER_OVERRUN, NMO_SEVERITY_ERROR, "Buffer too small");
    }

    if (depth >= NMO_MAX_TO_STRING_DEPTH) {
        if (type->name) {
            snprintf(buffer, buffer_size, "<%s ...>", type->name);
        } else {
            snprintf(buffer, buffer_size, "<%s %u bytes>",
                     (type->category & NMO_TYPE_CATEGORY_UNION) ? "union" : "struct",
                     type->size);
        }
        NMO_RETURN_OK();
    }

    /* If no reflection fields, try specialized struct metadata */
    const nmo_struct_descriptor_t *sfields = NULL;
    size_t scount = 0;
    if ((!type->fields || type->field_count == 0) &&
        nmo_get_specialized_struct_fields(registry, type, &sfields, &scount)) {
        nmo_string_builder_t sb = { .buf = buffer, .cap = buffer_size, .len = 0 };
        NMO_RETURN_IF_ERROR(nmo_sb_append(&sb, "{"));

        bool first = true;
        for (size_t i = 0; i < scount; i++) {
            const nmo_struct_descriptor_t *sf = &sfields[i];
            if ((uint64_t)sf->offset + sf->size > type->size) continue;

            const nmo_type_descriptor_t *ft =
                nmo_to_string_resolve_type(registry, sf->type_guid);
            const uint8_t *fptr = (const uint8_t *)value + sf->offset;

            if (!first) {
                NMO_RETURN_IF_ERROR(nmo_sb_append(&sb, ", "));
            }
            first = false;
            NMO_RETURN_IF_ERROR(nmo_sb_append(&sb, "%s=",
                sf->name ? sf->name : "<unnamed>"));

            if (!ft) {
                NMO_RETURN_IF_ERROR(nmo_sb_append(&sb, "<unknown>"));
                continue;
            }

            if (sf->array_count > 0) {
                NMO_RETURN_IF_ERROR(nmo_sb_append(&sb, "<array[%u]>",
                    (unsigned)sf->array_count));
                continue;
            }

            size_t saved = sb.len;
            size_t avail = sb.cap > sb.len ? sb.cap - sb.len : 0;
            if (avail == 0) break;
            char *slot = sb.buf + sb.len;
            nmo_status_t r = nmo_type_value_to_string_depth_internal(
                fptr, ft, registry, slot, avail, depth + 1);
            if (r == NMO_OK) {
                sb.len += strlen(slot);
            } else {
                sb.len = saved;
                NMO_RETURN_IF_ERROR(nmo_sb_append(&sb, "<error>"));
            }
        }

        NMO_RETURN_IF_ERROR(nmo_sb_append(&sb, "}"));
        NMO_RETURN_OK();
    }

    nmo_string_builder_t sb = { .buf = buffer, .cap = buffer_size, .len = 0 };
    NMO_RETURN_IF_ERROR(nmo_sb_append(&sb, "{"));

    for (size_t i = 0; i < type->field_count; i++) {
        const nmo_type_field_t *field = &type->fields[i];

        if (i > 0) {
            NMO_RETURN_IF_ERROR(nmo_sb_append(&sb, ", "));
        }
        NMO_RETURN_IF_ERROR(nmo_sb_append(&sb, "%s=", field->name ? field->name : "<unnamed>"));

        size_t saved = sb.len;
        size_t avail = sb.cap > sb.len ? sb.cap - sb.len : 0;
        if (avail == 0) break;
        char *slot = sb.buf + sb.len;
        nmo_status_t r = nmo_type_field_to_string_depth_internal(
            value, type, field, registry, slot, avail, depth + 1);
        if (r == NMO_OK) {
            sb.len += strlen(slot);
        } else if (r == NMO_ERR_BUFFER_OVERRUN) {
            return r; /* let the caller retry with a larger buffer */
        } else {
            sb.len = saved;
            NMO_RETURN_IF_ERROR(nmo_sb_append(&sb, "<error>"));
        }
    }

    NMO_RETURN_IF_ERROR(nmo_sb_append(&sb, "}"));
    NMO_RETURN_OK();
}

/*
 * Format one reflected field of `instance` the way a struct dump shows it:
 * arrays by element count, pointer fields dereferenced, object references by
 * runtime id, and pointer-typed scalars by type name. Field storage is never
 * reinterpreted as the element type, and no process address is printed, so
 * the text is the same from run to run.
 */
nmo_status_t nmo_type_field_to_string_depth_internal(
    const void *instance,
    const nmo_type_descriptor_t *owner,
    const nmo_type_field_t *field,
    const nmo_type_registry_t *registry,
    char *buffer,
    size_t buffer_size,
    int depth)
{
    if (!instance || !owner || !field || !buffer) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments for field_to_string");
    }
    if (buffer_size == 0) {
        NMO_RETURN_ERROR(NMO_ERR_BUFFER_OVERRUN, NMO_SEVERITY_ERROR, "Buffer too small");
    }

    nmo_string_builder_t sb = { .buf = buffer, .cap = buffer_size, .len = 0 };
    buffer[0] = '\0';

    const nmo_type_descriptor_t *field_type =
        nmo_to_string_resolve_type(registry, field->type_guid);
    if (!field_type) {
        return nmo_sb_append(&sb, "<unknown>");
    }

    const uint8_t *field_ptr = (const uint8_t *)instance + field->offset;

    if (field->flags & NMO_FIELD_POINTER) {
        if (field->flags & NMO_FIELD_REPEATED) {
            uint32_t count = 0;
            if (nmo_field_resolve_count(owner, field, instance, &count) == NMO_OK) {
                return nmo_sb_append(&sb, "[%u items]", count);
            }
            return nmo_sb_append(&sb, "[...]");
        }
        const void *pointee = *(const void *const *)field_ptr;
        if (!pointee) {
            return nmo_sb_append(&sb, "(null)");
        }
        field_ptr = (const uint8_t *)pointee;
    } else if (field->flags & NMO_FIELD_REPEATED) {
        if (field->size == sizeof(nmo_array_t)) {
            const nmo_array_t *array = (const nmo_array_t *)field_ptr;
            return nmo_sb_append(&sb, "[%llu]", (unsigned long long)array->count);
        }
        uint32_t count = 0;
        if (nmo_field_resolve_count(owner, field, instance, &count) == NMO_OK) {
            return nmo_sb_append(&sb, "[%llu]", (unsigned long long)count);
        }
        return nmo_sb_append(&sb, "[...]");
    } else if (field_type->category == NMO_TYPE_CATEGORY_POINTER &&
               field->size == sizeof(void *)) {
        /* A stored pointer: its address is meaningless and unstable. */
        const void *pointee = *(const void *const *)field_ptr;
        if (!pointee) {
            return nmo_sb_append(&sb, "null");
        }
        return nmo_sb_append(&sb, "<%s>", field_type->name ? field_type->name : "pointer");
    }

    if (nmo_guid_equals(field->type_guid, CKPGUID_COLOR) &&
        field->size == sizeof(uint32_t) &&
        field_type->size == sizeof(nmo_color_t)) {
        /* Packed ARGB storage, narrower than the color type itself. */
        uint32_t argb;
        memcpy(&argb, field_ptr, sizeof(argb));
        return nmo_sb_append(&sb, "0x%08X", argb);
    }

    nmo_object_id_t ref_id = NMO_OBJECT_ID_NONE;
    const void *format_value = field_ptr;
    if ((field->flags & NMO_FIELD_REFERENCE) != 0u &&
        nmo_guid_equals(field->type_guid, CKPGUID_ID) &&
        field->size == sizeof(nmo_ref_t)) {
        const nmo_ref_t *ref = (const nmo_ref_t *)field_ptr;
        ref_id = ref->state == NMO_REF_RESOLVED ? ref->id : ref->raw_id;
        format_value = &ref_id;
    }
    return nmo_type_value_to_string_depth_internal(
        format_value, field_type, registry, buffer, buffer_size, depth);
}


/* ============================================================================
 * Reflected struct parser
 * ============================================================================ */
static const char *nmo_parse_skip_ws(const char *p)
{
    while (p && *p && isspace((unsigned char)*p)) {
        p++;
    }
    return p;
}

static const char *nmo_parse_trim_end(const char *start, const char *end)
{
    while (end > start && isspace((unsigned char)end[-1])) {
        end--;
    }
    return end;
}

static const char *nmo_find_struct_field_end(const char *p)
{
    int paren_depth = 0;
    int brace_depth = 0;
    int bracket_depth = 0;
    bool in_string = false;
    bool escaped = false;

    for (; *p; ++p) {
        char ch = *p;
        if (in_string) {
            if (escaped) {
                escaped = false;
            } else if (ch == '\\') {
                escaped = true;
            } else if (ch == '"') {
                in_string = false;
            }
            continue;
        }

        if (ch == '"') {
            in_string = true;
            continue;
        }
        if (ch == '(') paren_depth++;
        else if (ch == ')' && paren_depth > 0) paren_depth--;
        else if (ch == '{') brace_depth++;
        else if (ch == '}' && brace_depth > 0) brace_depth--;
        else if (ch == '[') bracket_depth++;
        else if (ch == ']' && bracket_depth > 0) bracket_depth--;
        else if ((ch == ',' || ch == '}') &&
                 paren_depth == 0 && brace_depth == 0 && bracket_depth == 0) {
            return p;
        }
    }

    return p;
}

static bool nmo_field_name_matches(
    const char *expected,
    const char *start,
    const char *end)
{
    if (!expected) {
        return false;
    }

    start = nmo_parse_skip_ws(start);
    end = nmo_parse_trim_end(start, end);
    size_t len = (size_t)(end - start);
    return strlen(expected) == len && strncmp(expected, start, len) == 0;
}

static nmo_status_t nmo_copy_trimmed_segment(
    const char *start,
    const char *end,
    char **out_string)
{
    if (!start || !end || end < start || !out_string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid string segment");
    }

    start = nmo_parse_skip_ws(start);
    end = nmo_parse_trim_end(start, end);
    size_t len = (size_t)(end - start);
    char *copy = (char *)malloc(len + 1u);
    if (!copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "Failed to allocate string segment");
    }

    memcpy(copy, start, len);
    copy[len] = '\0';
    *out_string = copy;
    NMO_RETURN_OK();
}

static void *struct_array_alloc(void *user_data, size_t size, size_t alignment)
{
    return nmo_arena_alloc(user_data, size, alignment);
}

/* A raw address is never an input value. Scalar pointers and dynamically
 * sized arrays require an explicit owner, fixed arrays live in the struct. */
static nmo_status_t parse_elements(
    void *dest, size_t bytes, const nmo_type_descriptor_t *element,
    const nmo_type_registry_t *registry, const char *begin, const char *end,
    bool pointer, bool repeated, size_t count, bool dynamic, nmo_arena_t *arena)
{
    begin = nmo_parse_skip_ws(begin);
    end = nmo_parse_trim_end(begin, end);
    if (!element || !element->size || (element->category & NMO_TYPE_CATEGORY_POINTER))
        return NMO_ERR_NOT_SUPPORTED;
    if (pointer && bytes != sizeof(void *)) return NMO_ERR_INVALID_FORMAT;
    if (pointer && end - begin == 4 && !memcmp(begin, "null", 4)) {
        if (repeated && count) return NMO_ERR_INVALID_FORMAT;
        memset(dest, 0, bytes);
        return NMO_OK;
    }
    if ((dynamic || pointer) && !arena) return NMO_ERR_INVALID_ARGUMENT;
    if (repeated) {
        if (end - begin < 2 || *begin != '[' || end[-1] != ']') return NMO_ERR_INVALID_FORMAT;
        ++begin;
        --end;
    }
    if (count > SIZE_MAX / element->size) return NMO_ERR_LIMIT_EXCEEDED;
    nmo_array_t array = {0};
    uint8_t *items = dest;
    if (dynamic) {
        /* The arena reclaims the array storage on rewind or destruction. */
        nmo_allocator_t allocator = nmo_allocator_custom(struct_array_alloc, NULL, arena);
        NMO_RETURN_IF_ERROR(nmo_array_init(&array, element->size, 0, &allocator));
    } else if (pointer) {
        items = count ? nmo_arena_alloc(arena, count * element->size, element->alignment) : NULL;
        if (count && !items) return NMO_ERR_NOMEM;
    } else if (bytes != element->size * count) {
        return NMO_ERR_INVALID_FORMAT;
    }
    size_t written = 0;
    while ((begin = nmo_parse_skip_ws(begin)) < end) {
        if (!dynamic && written >= count) return NMO_ERR_INVALID_FORMAT;
        const char *next = nmo_find_struct_field_end(begin);
        if (next > end) next = end;
        if (next == begin) return NMO_ERR_INVALID_FORMAT;
        if (dynamic) {
            NMO_RETURN_IF_ERROR(nmo_array_resize(&array, written + 1));
            items = array.data;
        }
        char *part = NULL;
        NMO_RETURN_IF_ERROR(nmo_copy_trimmed_segment(begin, next, &part));
        void *slot = items + written * element->size;
        nmo_status_t rc = arena && element->category == NMO_TYPE_CATEGORY_STRUCT
            ? nmo_type_struct_from_string_in_arena(slot, element, registry, part, arena)
            : nmo_type_value_from_string(slot, element, registry, part);
        free(part);
        if (rc != NMO_OK) return rc;
        ++written;
        if (next == end) break;
        if (*next != ',' || nmo_parse_skip_ws(next + 1) >= end) return NMO_ERR_INVALID_FORMAT;
        begin = next + 1;
    }
    if (!dynamic && written != count) return NMO_ERR_INVALID_FORMAT;
    if (dynamic) memcpy(dest, &array, sizeof(array));
    else if (pointer) memcpy(dest, &items, sizeof(items));
    return NMO_OK;
}

static nmo_status_t nmo_parse_reflected_struct_field(
    void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const char *name_start,
    const char *name_end,
    const char *value_start,
    const char *value_end, nmo_arena_t *arena)
{
    for (size_t i = 0; i < type->field_count; i++) {
        const nmo_type_field_t *field = &type->fields[i];
        if (!nmo_field_name_matches(field->name, name_start, name_end)) {
            continue;
        }
        if ((uint64_t)field->offset + field->size > type->size) {
            NMO_RETURN_ERROR(NMO_ERR_OUT_OF_BOUNDS, NMO_SEVERITY_ERROR,
                             "Struct field extends beyond value size");
        }
        if (field->flags & (NMO_FIELD_POINTER | NMO_FIELD_REPEATED)) {
            const nmo_type_descriptor_t *element =
                nmo_to_string_resolve_type(registry, field->type_guid);
            if (!element || !element->size) return NMO_ERR_NOT_FOUND;
            bool pointer = (field->flags & NMO_FIELD_POINTER) != 0;
            bool repeated = (field->flags & NMO_FIELD_REPEATED) != 0;
            const nmo_struct_descriptor_t *meta = NULL;
            size_t fields = 0;
            bool declared = nmo_get_specialized_struct_fields(registry, type, &meta, &fields)
                && i < fields && meta[i].offset == field->offset && meta[i].array_count;
            bool dynamic = !pointer && !declared && field->size == sizeof(nmo_array_t);
            uint32_t count = pointer ? 1 : field->size / element->size;
            if (pointer && repeated)
                NMO_RETURN_IF_ERROR(nmo_field_resolve_count(type, field, value, &count));
            if (field->element_size && field->element_size != element->size)
                return NMO_ERR_NOT_SUPPORTED;
            return parse_elements((uint8_t *)value + field->offset, field->size, element,
                                  registry, value_start, value_end, pointer, repeated,
                                  count, dynamic, arena);
        }
        for (size_t j = 0; j < type->field_count; ++j) {
            const nmo_type_field_t *array = &type->fields[j];
            if ((array->flags & NMO_FIELD_POINTER) && (array->flags & NMO_FIELD_REPEATED) &&
                nmo_field_resolve_count_field(type, array) == field &&
                (size_t)array->offset + sizeof(void *) <= type->size) {
                void *stored = NULL;
                memcpy(&stored, (uint8_t *)value + array->offset, sizeof(stored));
                if (stored) return NMO_ERR_INVALID_FORMAT;
            }
        }

        const nmo_type_descriptor_t *field_type =
            nmo_to_string_resolve_type(registry, field->type_guid);
        if (!field_type) {
            NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                             "Struct field type not found");
        }

        char *field_string = NULL;
        NMO_RETURN_IF_ERROR(nmo_copy_trimmed_segment(value_start, value_end, &field_string));
        void *field_ptr = (uint8_t *)value + field->offset;
        nmo_status_t st;
        if ((field->flags & NMO_FIELD_REFERENCE) != 0u &&
            nmo_guid_equals(field->type_guid, CKPGUID_ID) &&
            field->size == sizeof(nmo_ref_t)) {
            nmo_object_id_t id = NMO_OBJECT_ID_NONE;
            st = nmo_type_value_from_string(
                &id, field_type, registry, field_string);
            if (st == NMO_OK) {
                nmo_ref_t *ref = (nmo_ref_t *)field_ptr;
                ref->raw_id = id;
                ref->id = id;
                ref->state = (id == NMO_OBJECT_ID_NONE ||
                              id == NMO_OBJECT_ID_INVALID)
                    ? NMO_REF_NONE : NMO_REF_RESOLVED;
            }
        } else {
            st = nmo_type_value_from_string(
                field_ptr, field_type, registry, field_string);
        }
        free(field_string);
        return st;
    }

    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "Unknown struct field");
}

static nmo_status_t nmo_parse_specialized_struct_field(
    void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const nmo_struct_descriptor_t *fields,
    size_t field_count,
    const char *name_start,
    const char *name_end,
    const char *value_start,
    const char *value_end, nmo_arena_t *arena)
{
    for (size_t i = 0; i < field_count; i++) {
        const nmo_struct_descriptor_t *field = &fields[i];
        if (!nmo_field_name_matches(field->name, name_start, name_end)) {
            continue;
        }
        if ((uint64_t)field->offset + field->size > type->size) {
            NMO_RETURN_ERROR(NMO_ERR_OUT_OF_BOUNDS, NMO_SEVERITY_ERROR,
                             "Struct metadata field extends beyond value size");
        }
        if (field->array_count > 0 || field->pointer_depth > 0) {
            if (field->pointer_depth > 1 || (field->pointer_depth && field->array_count))
                return NMO_ERR_NOT_SUPPORTED;
            const nmo_type_descriptor_t *element = nmo_to_string_resolve_type(
                registry, field->pointer_depth ? field->pointee_guid : field->type_guid);
            return parse_elements((uint8_t *)value + field->offset, field->size, element,
                                  registry, value_start, value_end, field->pointer_depth != 0,
                                  field->array_count != 0, field->array_count ? field->array_count : 1,
                                  false, arena);
        }

        const nmo_type_descriptor_t *field_type =
            nmo_to_string_resolve_type(registry, field->type_guid);
        if (!field_type) {
            NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                             "Struct metadata field type not found");
        }

        char *field_string = NULL;
        NMO_RETURN_IF_ERROR(nmo_copy_trimmed_segment(value_start, value_end, &field_string));
        nmo_status_t st = nmo_type_value_from_string(
            (uint8_t *)value + field->offset, field_type, registry, field_string);
        free(field_string);
        return st;
    }

    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "Unknown struct metadata field");
}

static nmo_status_t nmo_parse_struct_fields(
    void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const nmo_struct_descriptor_t *specialized_fields,
    size_t specialized_field_count,
    const char *string, nmo_arena_t *arena)
{
    const char *p = nmo_parse_skip_ws(string);
    if (*p != '{') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Struct value must start with '{'");
    }
    p++;

    memset(value, 0, type->size);

    for (;;) {
        p = nmo_parse_skip_ws(p);
        if (*p == '}') {
            p++;
            p = nmo_parse_skip_ws(p);
            if (*p != '\0') {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                                 "Unexpected trailing characters after struct");
            }
            NMO_RETURN_OK();
        }
        if (*p == '\0') {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Unclosed struct value");
        }

        const char *name_start = p;
        while (*p && *p != '=' && *p != '}') {
            p++;
        }
        if (*p != '=') {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Struct field must use name=value");
        }
        const char *name_end = p;
        p++;

        const char *value_start = p;
        const char *value_end = nmo_find_struct_field_end(p);
        if (value_end == value_start) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Struct field value is empty");
        }

        if (specialized_fields && specialized_field_count > 0) {
            NMO_RETURN_IF_ERROR(nmo_parse_specialized_struct_field(
                value, type, registry, specialized_fields, specialized_field_count,
                name_start, name_end, value_start, value_end, arena));
        } else {
            NMO_RETURN_IF_ERROR(nmo_parse_reflected_struct_field(
                value, type, registry, name_start, name_end, value_start, value_end, arena));
        }

        p = value_end;
        p = nmo_parse_skip_ws(p);
        if (*p == ',') {
            p++;
            continue;
        }
        if (*p == '}') {
            continue;
        }
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Struct fields must be separated by ','");
    }
}

nmo_status_t nmo_type_struct_from_string_in_arena(
    void *value, const nmo_type_descriptor_t *type, const nmo_type_registry_t *registry,
    const char *string, nmo_arena_t *arena)
{
    if (!value || !type || !type->size || !registry || !string || !arena ||
        type->category != NMO_TYPE_CATEGORY_STRUCT) return NMO_ERR_INVALID_ARGUMENT;
    nmo_arena_mark_t mark;
    NMO_RETURN_IF_ERROR(nmo_arena_mark(arena, &mark));
    void *staged = nmo_arena_alloc(arena, type->size, type->alignment);
    const nmo_struct_descriptor_t *meta = NULL;
    size_t count = 0;
    nmo_get_specialized_struct_fields(registry, type, &meta, &count);
    if (type->field_count) {
        bool pointer = false;
        for (size_t i = 0; i < count; ++i) pointer |= meta[i].pointer_depth != 0;
        if (!pointer) count = 0;
    }
    nmo_status_t rc = staged ? nmo_parse_struct_fields(
        staged, type, registry, meta, count, string, arena) : NMO_ERR_NOMEM;
    /* A count can appear after an empty array, or without its array. Check
     * the final pair before publishing any pointers to the caller. */
    for (size_t i = 0; rc == NMO_OK && !count && i < type->field_count; ++i) {
        const nmo_type_field_t *field = &type->fields[i];
        if (!(field->flags & NMO_FIELD_POINTER) || !(field->flags & NMO_FIELD_REPEATED)) continue;
        if ((uint64_t)field->offset + sizeof(void *) > type->size) {
            rc = NMO_ERR_INVALID_FORMAT;
            break;
        }
        uint32_t length = 0;
        void *ptr = NULL;
        memcpy(&ptr, (uint8_t *)staged + field->offset, sizeof(ptr));
        rc = nmo_field_resolve_count(type, field, staged, &length);
        if (rc == NMO_OK && length && !ptr) rc = NMO_ERR_INVALID_FORMAT;
    }
    if (rc != NMO_OK) {
        NMO_RETURN_IF_ERROR(nmo_arena_rewind(arena, &mark));
        return rc;
    }
    NMO_RETURN_IF_ERROR(nmo_arena_release_mark(arena, &mark));
    memcpy(value, staged, type->size);
    return NMO_OK;
}

static nmo_status_t nmo_struct_like_from_string(
    void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const char *string)
{
    if (!value || !type || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments for struct_from_string");
    }

    if (type->fields && type->field_count > 0) {
        return nmo_parse_struct_fields(value, type, registry, NULL, 0, string, NULL);
    }

    const nmo_struct_descriptor_t *fields = NULL;
    size_t field_count = 0;
    if (nmo_get_specialized_struct_fields(registry, type, &fields, &field_count)) {
        return nmo_parse_struct_fields(
            value, type, registry, fields, field_count, string, NULL);
    }

    NMO_RETURN_ERROR(NMO_ERR_NOT_IMPLEMENTED, NMO_SEVERITY_ERROR,
                     "Struct-from-string requires field metadata");
}

nmo_status_t nmo_reflected_struct_vt_to_string(
    const void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer,
    size_t buffer_size,
    int depth)
{
    return nmo_struct_like_to_string(value, type, registry, buffer, buffer_size, depth);
}

nmo_status_t nmo_reflected_struct_vt_from_string(
    void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const char *string)
{
    return nmo_struct_like_from_string(value, type, registry, string);
}

nmo_status_t nmo_object_ref_vt_to_string(
    const void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer,
    size_t buffer_size,
    int depth)
{
    return nmo_struct_like_to_string(value, type, registry, buffer, buffer_size, depth);
}

nmo_status_t nmo_object_ref_vt_from_string(
    void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const char *string)
{
    const char *p = nmo_parse_skip_ws(string);
    if (*p == '{') {
        return nmo_struct_like_from_string(value, type, registry, string);
    }
    const nmo_type_descriptor_t *id_type =
        nmo_to_string_resolve_type(registry, CKPGUID_ID);
    if (!id_type) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "Object ID type not found");
    }
    return nmo_type_value_from_string(value, id_type, registry, string);
}

