/**
 * @file type_registry_enum_values.c
 * @brief Enum and flags value conversion and vtable helpers.
 */

#include "type/nmo_dynamic_types.h"
#include "type/nmo_type_system.h"
#include "type_value_internal.h"
#include "core/nmo_arena.h"
#include "core/nmo_debug.h"
#include "core/nmo_error.h"
#include "core/nmo_parse.h"
#include "core/nmo_utils.h"
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


/* ============================================================================
 * Enum/Flags Converters (require type metadata)
 * ============================================================================ */

static void format_enum_fallback(
    const nmo_type_descriptor_t *type,
    int32_t enum_value,
    char *buffer,
    size_t buffer_size)
{
    if (type->name) {
        snprintf(buffer, buffer_size, "%s(%d)", type->name, enum_value);
    } else {
        snprintf(buffer, buffer_size, "enum(%d)", enum_value);
    }
}

static void format_flags_fallback(
    const nmo_type_descriptor_t *type,
    uint32_t flags_value,
    char *buffer,
    size_t buffer_size)
{
    if (type->name) {
        snprintf(buffer, buffer_size, "%s(0x%X)", type->name, flags_value);
    } else {
        snprintf(buffer, buffer_size, "flags(0x%X)", flags_value);
    }
}

static const nmo_specialized_metadata_t *get_matching_metadata(
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    uint16_t metadata_type)
{
    if (!type || !registry ||
        type->specialized_index == NMO_SPECIALIZED_INDEX_INVALID ||
        type->specialized_index >= registry->metadata.count) {
        return NULL;
    }

    const nmo_specialized_metadata_t *const *slot =
        (const nmo_specialized_metadata_t *const *)nmo_arena_array_get(
            (nmo_arena_array_t *)&registry->metadata,
            type->specialized_index);
    const nmo_specialized_metadata_t *metadata = slot ? *slot : NULL;
    if (!metadata || metadata->metadata_type != metadata_type) {
        return NULL;
    }

    return metadata;
}


static nmo_status_t copy_wrapped_type_value(
    const nmo_type_descriptor_t *type,
    const char *string,
    char *stack_buf,
    size_t stack_buf_size,
    const char *oom_message,
    char **out_inner,
    bool *out_matched)
{
    *out_inner = NULL;
    *out_matched = false;

    if (!type->name) {
        NMO_RETURN_OK();
    }

    size_t name_len = strlen(type->name);
    size_t string_len = strlen(string);
    if (string_len <= name_len + 2u ||
        strncmp(string, type->name, name_len) != 0 ||
        string[name_len] != '(' ||
        string[string_len - 1u] != ')') {
        NMO_RETURN_OK();
    }

    size_t inner_len = string_len - name_len - 2u;
    char *inner = stack_buf;
    if (inner_len + 1u > stack_buf_size) {
        inner = (char *)malloc(inner_len + 1u);
        if (!inner) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "%s", oom_message);
        }
    }

    memcpy(inner, string + name_len + 1u, inner_len);
    inner[inner_len] = '\0';
    *out_inner = inner;
    *out_matched = true;
    NMO_RETURN_OK();
}

static void free_wrapped_type_value(char *inner, const char *stack_buf)
{
    if (inner != stack_buf) {
        free(inner);
    }
}

nmo_status_t nmo_type_enum_to_string(
    const void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer,
    size_t buffer_size,
    bool use_name)
{
    if (!value || !type || !buffer || buffer_size < 16) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for enum_to_string");
    }

    if (!(type->category & NMO_TYPE_CATEGORY_ENUM)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Type is not an enum");
    }

    int32_t enum_value = *(const int32_t*)value;

    /* If name not requested or no registry, output numeric value with type context */
    if (!use_name) {
        format_enum_fallback(type, enum_value, buffer, buffer_size);
        NMO_RETURN_OK();
    }

    const nmo_specialized_metadata_t *metadata =
        get_matching_metadata(type, registry, NMO_METADATA_TYPE_ENUM);
    if (!metadata) {
        format_enum_fallback(type, enum_value, buffer, buffer_size);
        NMO_RETURN_OK();
    }

    /* Search for matching enum value */
    for (size_t i = 0; i < metadata->enum_meta.value_count; i++) {
        if (metadata->enum_meta.values[i].value == enum_value &&
            !(metadata->enum_meta.values[i].flags & NMO_ENUM_VALUE_FLAG_ALIAS)) {
            snprintf(buffer, buffer_size, "%s", metadata->enum_meta.values[i].name);
            NMO_RETURN_OK();
        }
    }

    /* No name found, output numeric value with type context */
    format_enum_fallback(type, enum_value, buffer, buffer_size);
    NMO_RETURN_OK();
}

nmo_status_t nmo_type_enum_from_string(
    void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const char *string)
{
    if (!value || !type || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for enum_from_string");
    }

    if (!(type->category & NMO_TYPE_CATEGORY_ENUM)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Type is not an enum");
    }

    const nmo_specialized_metadata_t *metadata =
        get_matching_metadata(type, registry, NMO_METADATA_TYPE_ENUM);
    if (metadata) {
        for (size_t i = 0; i < metadata->enum_meta.value_count; i++) {
            if (strcmp(metadata->enum_meta.values[i].name, string) == 0) {
                *(int32_t*)value = (int32_t)metadata->enum_meta.values[i].value;
                NMO_RETURN_OK();
            }
        }
    }

    char stack_buf[64];
    char *inner = NULL;
    bool matched = false;
    NMO_RETURN_IF_ERROR(copy_wrapped_type_value(
        type, string, stack_buf, sizeof(stack_buf),
        "Failed to allocate enum fallback value", &inner, &matched));
    if (matched) {
        int32_t result = 0;
        nmo_status_t parse_status =
            nmo_parse_i32_range_base(inner, 0, INT32_MIN, INT32_MAX, &result);
        free_wrapped_type_value(inner, stack_buf);
        if (parse_status == NMO_OK) {
            *(int32_t*)value = result;
            NMO_RETURN_OK();
        }
    }

    // Try to parse as integer
    int32_t result = 0;
    if (nmo_parse_i32_range_base(string, 0, INT32_MIN, INT32_MAX, &result) != NMO_OK) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Invalid enum value");
    }

    *(int32_t*)value = result;
    NMO_RETURN_OK();
}

/* ============================================================================
 * Flags Converters
 * ============================================================================ */

nmo_status_t nmo_type_flags_to_string(
    const void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer,
    size_t buffer_size,
    bool use_names)
{
    if (!value || !type || !buffer || buffer_size < 16) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for flags_to_string");
    }

    if (!(type->category & NMO_TYPE_CATEGORY_FLAGS)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Type is not flags");
    }

    uint32_t flags_value = *(const uint32_t*)value;

    /* If names not requested or no registry, output hex with type context */
    if (!use_names) {
        format_flags_fallback(type, flags_value, buffer, buffer_size);
        NMO_RETURN_OK();
    }

    const nmo_specialized_metadata_t *metadata =
        get_matching_metadata(type, registry, NMO_METADATA_TYPE_FLAGS);
    if (!metadata) {
        format_flags_fallback(type, flags_value, buffer, buffer_size);
        NMO_RETURN_OK();
    }

    /* Build name1|name2 format */
    size_t offset = 0;
    bool first = true;
    for (size_t i = 0; i < metadata->flags_meta.bit_count; i++) {
        if ((flags_value & metadata->flags_meta.bits[i].mask) == metadata->flags_meta.bits[i].mask) {
            /* room for the separator and the terminator */
            if (!first && offset + 1u < buffer_size) {
                buffer[offset++] = '|';
            }
            first = false;
            const char *name = metadata->flags_meta.bits[i].name;
            while (*name && offset < buffer_size - 1) {
                buffer[offset++] = *name++;
            }
        }
    }

    /* If no flags matched, output hex with type context */
    if (first) {
        format_flags_fallback(type, flags_value, buffer, buffer_size);
    } else {
        buffer[offset] = '\0';
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_type_flags_from_string(
    void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const char *string)
{
    if (!value || !type || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for flags_from_string");
    }

    if (!(type->category & NMO_TYPE_CATEGORY_FLAGS)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Type is not flags");
    }

    // Try numeric format
    uint32_t result = 0;
    if (nmo_parse_u32_range_base(string, 0, 0, UINT32_MAX, &result) == NMO_OK) {
        *(uint32_t*)value = result;
        NMO_RETURN_OK();
    }

    char stack_buf[64];
    char *inner = NULL;
    bool matched = false;
    NMO_RETURN_IF_ERROR(copy_wrapped_type_value(
        type, string, stack_buf, sizeof(stack_buf),
        "Failed to allocate flags fallback value", &inner, &matched));
    if (matched) {
        nmo_status_t parse_status =
            nmo_parse_u32_range_base(inner, 0, 0, UINT32_MAX, &result);
        free_wrapped_type_value(inner, stack_buf);
        if (parse_status == NMO_OK) {
            *(uint32_t*)value = result;
            NMO_RETURN_OK();
        }
    }

    const nmo_specialized_metadata_t *metadata =
        get_matching_metadata(type, registry, NMO_METADATA_TYPE_FLAGS);
    if (metadata) {
        uint32_t flags_result = 0;
        const char *start = string;

        while (*start) {
            // Skip whitespace
            while (*start && isspace((unsigned char)*start)) start++;
            if (!*start) break;

            // Find end of name: '|', or ',' as Virtools writes flag defaults
            const char *end = start;
            while (*end && *end != '|' && *end != ',') end++;

            // Match the name without trailing whitespace
            size_t name_len = end - start;
            while (name_len > 0 && isspace((unsigned char)start[name_len - 1])) name_len--;
            bool found = false;
            for (size_t i = 0; i < metadata->flags_meta.bit_count; i++) {
                const char *bit_name = metadata->flags_meta.bits[i].name;
                /* CKFlagsStringFunc compares names without case (e.g. POV/Pov). */
                size_t matched_len = 0;
                while (matched_len < name_len && bit_name[matched_len] != '\0' &&
                       tolower((unsigned char)bit_name[matched_len]) ==
                           tolower((unsigned char)start[matched_len])) matched_len++;
                if (matched_len == name_len && bit_name[matched_len] == '\0') {
                    flags_result |= (uint32_t)metadata->flags_meta.bits[i].mask;
                    found = true;
                    break;
                }
            }

            if (!found) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Unknown flag name");
            }

            // Move to next
            start = (*end == '|' || *end == ',') ? end + 1 : end;
        }

        *(uint32_t*)value = flags_result;
        NMO_RETURN_OK();
    }

    NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Invalid flags format");
}

static nmo_status_t nmo_enum_vt_to_string(
    const void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer,
    size_t buffer_size,
    int depth)
{
    (void)depth;
    return nmo_type_enum_to_string(value, type, registry, buffer, buffer_size, true);
}

static nmo_status_t nmo_enum_vt_from_string(
    void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const char *string)
{
    return nmo_type_enum_from_string(value, type, registry, string);
}

static nmo_status_t nmo_flags_vt_to_string(
    const void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer,
    size_t buffer_size,
    int depth)
{
    (void)depth;
    return nmo_type_flags_to_string(value, type, registry, buffer, buffer_size, true);
}

static nmo_status_t nmo_flags_vt_from_string(
    void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const char *string)
{
    return nmo_type_flags_from_string(value, type, registry, string);
}

NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_type_vtable_enum,
    nmo_vt_equals_int32, nmo_vt_hash_int32,
    nmo_enum_vt_to_string,
    nmo_enum_vt_from_string)

NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_type_vtable_flags,
    nmo_vt_equals_uint32, nmo_vt_hash_uint32,
    nmo_flags_vt_to_string,
    nmo_flags_vt_from_string)

