/**
 * @file object_import.c
 * @brief JSON-to-object import via reflection (inverse of object_summary)
 *
 * Parses a JSON document containing object field values and writes them
 * into live objects using the type system's from_string converters.
 */

#include "object/nmo_object_edit.h"

#include "type/nmo_type_system.h"
#include "type/nmo_type_string.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_type_query.h"
#include "type/nmo_reflection.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_ref.h"
#include "format/nmo_object.h"
#include "core/nmo_array.h"
#include "core/nmo_arena.h"
#include "core/nmo_color.h"
#include "core/nmo_error.h"
#include "core/nmo_guid.h"
#include "core/nmo_parse.h"
#include "core/nmo_utils.h"

#include "runtime_internal.h"
#include "workspace_edit_internal.h"

#include "yyjson.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* ============================================================================
 * Internal Helpers
 * ============================================================================ */

#define IMPORT_VALUE_BUF_SIZE      512

static nmo_status_t import_snapshot_fields(void *state,
                                           const nmo_type_descriptor_t *type,
                                           const nmo_type_registry_t *registry,
                                           nmo_arena_t *storage_arena,
                                           nmo_arena_t *scratch_arena,
                                           yyjson_val *fields_arr,
                                           nmo_import_result_t *result,
                                           uint32_t flags,
                                           nmo_document_edit_t *edit);

/**
 * @brief Convert a yyjson value to a string suitable for from_string parsing.
 *
 * JSON strings are used as-is. Numbers and booleans are converted to their
 * text representation. Returns NULL for null/object/array values.
 */
static const char *json_val_to_str(yyjson_val *val, char *buf, size_t buf_size)
{
    if (!val || yyjson_is_null(val)) return NULL;

    if (yyjson_is_str(val)) {
        return yyjson_get_str(val);
    }
    if (yyjson_is_bool(val)) {
        return yyjson_get_bool(val) ? "true" : "false";
    }
    if (yyjson_is_int(val)) {
        snprintf(buf, buf_size, "%lld", (long long)yyjson_get_sint(val));
        return buf;
    }
    if (yyjson_is_real(val)) {
        snprintf(buf, buf_size, "%.17g", yyjson_get_real(val));
        return buf;
    }
    /* For uint that isn't covered by int */
    if (yyjson_is_num(val)) {
        snprintf(buf, buf_size, "%llu", (unsigned long long)yyjson_get_uint(val));
        return buf;
    }
    return NULL;
}

/**
 * @brief Write an integer count value into a field of variable size.
 */
static void write_count_field(
    void *state,
    const nmo_type_field_t *count_field,
    uint64_t count)
{
    void *ptr = nmo_field_get_ptr(state, count_field);
    if (!ptr) return;

    switch (count_field->size) {
    case 1: *(uint8_t *)ptr  = (uint8_t)count; break;
    case 2: *(uint16_t *)ptr = (uint16_t)count; break;
    case 4: *(uint32_t *)ptr = (uint32_t)count; break;
    case 8: *(uint64_t *)ptr = count; break;
    default: break;
    }
}

static nmo_status_t prepare_array_count_field(
    const nmo_type_field_t *array_field,
    const nmo_type_field_t *count_field,
    uint64_t element_count,
    uint64_t *out_stored_count)
{
    if (!count_field || !out_stored_count) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    uint32_t multiplier = nmo_field_get_count_multiplier(array_field);
    if (multiplier == 0u) {
        return NMO_ERR_INVALID_FORMAT;
    }
    if (element_count % (uint64_t)multiplier != 0u) {
        return NMO_ERR_INVALID_FORMAT;
    }
    uint64_t stored_count = element_count / (uint64_t)multiplier;
    switch (count_field->size) {
    case 1:
        if (stored_count > UINT8_MAX) return NMO_ERR_INVALID_FORMAT;
        break;
    case 2:
        if (stored_count > UINT16_MAX) return NMO_ERR_INVALID_FORMAT;
        break;
    case 4:
        if (stored_count > UINT32_MAX) return NMO_ERR_INVALID_FORMAT;
        break;
    case 8:
        break;
    default:
        return NMO_ERR_INVALID_FORMAT;
    }
    *out_stored_count = stored_count;
    return NMO_OK;
}

static size_t import_element_size_for_field(
    const nmo_type_field_t *field,
    const nmo_type_descriptor_t *field_type)
{
    if (nmo_field_uses_ref_records(field)) return sizeof(nmo_ref_t);
    return nmo_field_resolve_element_size(field, field_type);
}

/* ============================================================================
 * Field Import
 * ============================================================================ */

/**
 * @brief Import a single scalar field value from a JSON value.
 *
 * Converts the JSON value to a string, then uses nmo_type_value_from_string
 * to parse it into the destination buffer.
 *
 * @param fptr       Destination buffer (pre-allocated, field->size bytes)
 * @param field      Field descriptor
 * @param registry   Type registry
 * @param json_val   JSON value to import
 * @param dry_run    If true, parse but do not write
 * @return NMO_OK on success
 */
static nmo_status_t import_scalar_value(void *fptr,
                                        const nmo_type_field_t *field,
                                        const nmo_type_registry_t *registry,
                                        yyjson_val *json_val,
                                        bool dry_run)
{
    char conv_buf[IMPORT_VALUE_BUF_SIZE];
    const char *str = json_val_to_str(json_val, conv_buf, sizeof(conv_buf));
    if (!str) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    const nmo_type_descriptor_t *field_type =
        nmo_type_registry_find_by_guid(registry, field->type_guid);
    if (!field_type) {
        return NMO_ERR_NOT_FOUND;
    }

    if (nmo_guid_equals(field->type_guid, CKPGUID_COLOR) &&
        field->size == sizeof(uint32_t) &&
        field_type->size == sizeof(nmo_color_t)) {
        nmo_color_t parsed;
        nmo_status_t st =
            nmo_type_value_from_string(&parsed, field_type, registry, str);
        if (st != NMO_OK) return st;
        if (!dry_run) {
            *(uint32_t *)fptr = nmo_color_to_argb32(&parsed);
        }
        return NMO_OK;
    }

    if (dry_run) {
        /* Parse into a temporary buffer to validate */
        uint8_t temp[256];
        void *parse_buf = temp;
        if (field_type->size > sizeof(temp)) {
            parse_buf = calloc(1, field_type->size);
            if (!parse_buf) return NMO_ERR_NOMEM;
        }
        nmo_status_t st = nmo_type_value_from_string(parse_buf, field_type, registry, str);
        if (parse_buf != temp) free(parse_buf);
        return st;
    }

    return nmo_type_value_from_string(fptr, field_type, registry, str);
}

static nmo_status_t import_array_element_value(
    void *dest,
    const nmo_type_field_t *array_field,
    const nmo_type_descriptor_t *field_type,
    const nmo_type_registry_t *registry,
    nmo_arena_t *storage_arena,
    nmo_arena_t *scratch_arena,
    yyjson_val *elem,
    size_t elem_size,
    uint32_t flags)
{
    if (!dest || !array_field || !elem || elem_size == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    bool dry_run = (flags & NMO_IMPORT_DRY_RUN) != 0;
    if (nmo_field_uses_ref_records(array_field)) {
        yyjson_val *value = elem;
        if (yyjson_is_obj(elem)) {
            yyjson_val *nested = yyjson_obj_get(elem, "value");
            if (nested != NULL) value = nested;
        }
        nmo_object_id_t id = NMO_OBJECT_ID_NONE;
        nmo_type_field_t scalar_field = *array_field;
        scalar_field.offset = 0;
        scalar_field.size = sizeof(id);
        scalar_field.flags = NMO_FIELD_REFERENCE;
        scalar_field.count_field_name = NULL;
        scalar_field.count_multiplier = 0;
        NMO_RETURN_IF_ERROR(import_scalar_value(
            &id, &scalar_field, registry, value, false));
        *(nmo_ref_t *)dest = nmo_ref_from_id(id);
        return NMO_OK;
    }
    if (yyjson_is_obj(elem)) {
        const char *kind = yyjson_get_str(yyjson_obj_get(elem, "kind"));
        if (kind && strcmp(kind, "struct") == 0) {
            yyjson_val *fields = yyjson_obj_get(elem, "fields");
            if (!field_type || !nmo_type_has_reflection(field_type) ||
                !fields || !yyjson_is_arr(fields)) {
                return NMO_ERR_INVALID_FORMAT;
            }
            nmo_import_result_t nested_result = {0};
            return import_snapshot_fields(
                dest,
                field_type,
                registry,
                storage_arena,
                scratch_arena,
                fields,
                &nested_result,
                flags,
                NULL); /* an element of a new array, not the state */
        }
        if (kind && strcmp(kind, "scalar") == 0) {
            yyjson_val *value = yyjson_obj_get(elem, "value");
            if (!value) {
                return NMO_ERR_INVALID_FORMAT;
            }
            nmo_type_field_t scalar_field = *array_field;
            scalar_field.offset = 0;
            scalar_field.size = (uint32_t)elem_size;
            scalar_field.flags &= (NMO_FIELD_REFERENCE | NMO_FIELD_ID);
            scalar_field.count_field_name = NULL;
            scalar_field.count_multiplier = 0;
            return import_scalar_value(dest, &scalar_field, registry, value, dry_run);
        }
    }

    nmo_type_field_t scalar_field = *array_field;
    scalar_field.offset = 0;
    scalar_field.size = (uint32_t)elem_size;
    scalar_field.flags &= (NMO_FIELD_REFERENCE | NMO_FIELD_ID);
    scalar_field.count_field_name = NULL;
    scalar_field.count_multiplier = 0;
    return import_scalar_value(dest, &scalar_field, registry, elem, dry_run);
}

static bool array_items_have_semantic_values(yyjson_val *items)
{
    if (!items || !yyjson_is_arr(items)) {
        return false;
    }

    yyjson_val *elem;
    yyjson_arr_iter iter;
    yyjson_arr_iter_init(items, &iter);
    while ((elem = yyjson_arr_iter_next(&iter)) != NULL) {
        if (yyjson_is_null(elem)) {
            return false;
        }
    }
    return true;
}

/* Put the array `temp` holds in `arr`. Within an edit the array replaced
 * stays alive until it ends (an undo restores a raw copy of the state); else
 * `temp` is left holding it, for the caller to dispose. */
static nmo_status_t import_put_array(nmo_document_edit_t *edit, nmo_array_t *arr,
                                     nmo_array_t *temp)
{
    if (edit != NULL) {
        return workspace_edit_replace_array(edit, arr, temp);
    }
    if (arr->element_size == 0) {
        *arr = *temp;
        memset(temp, 0, sizeof(*temp));
        return NMO_OK;
    }
    return nmo_array_swap(arr, temp);
}

/**
 * @brief Import a field value from JSON, dispatching by field flags.
 */
static nmo_status_t import_field_value(void *state,
                                       const nmo_type_descriptor_t *owner_type,
                                       const nmo_type_field_t *field,
                                       const nmo_type_registry_t *registry,
                                       nmo_arena_t *storage_arena,
                                       nmo_arena_t *scratch_arena,
                                       yyjson_val *json_val,
                                       nmo_import_result_t *result,
                                       uint32_t flags,
                                       nmo_document_edit_t *edit)
{
    if (!field || !json_val || yyjson_is_null(json_val)) {
        return NMO_OK; /* null => skip */
    }

    bool dry_run = (flags & NMO_IMPORT_DRY_RUN) != 0;
    void *fptr = nmo_field_get_ptr(state, field);
    if (!fptr) {
        result->errors++;
        return NMO_ERR_INVALID_STATE;
    }

    const nmo_type_descriptor_t *field_type =
        nmo_type_registry_find_by_guid(registry, field->type_guid);

    /* ---- pointer-sized repeated storage (raw counted pointer arrays) ---- */
    if (nmo_field_uses_pointer_array_storage(field)) {
        if (!yyjson_is_arr(json_val)) {
            result->fields_skipped++;
            return NMO_OK;
        }
        if (!nmo_field_is_counted_pointer_array(field)) {
            result->errors++;
            return NMO_ERR_INVALID_ARGUMENT;
        }

        size_t arr_count = yyjson_arr_size(json_val);
        size_t elem_size = import_element_size_for_field(field, field_type);
        size_t byte_count = 0;
        if ((arr_count != 0 && elem_size == 0) ||
            !nmo_safe_mul_size(arr_count, elem_size, &byte_count)) {
            result->errors++;
            return NMO_ERR_INVALID_FORMAT;
        }
        const nmo_type_field_t *count_field =
            nmo_field_resolve_count_field(owner_type, field);
        if (!count_field) {
            result->errors++;
            return NMO_ERR_INVALID_ARGUMENT;
        }
        uint64_t stored_count = 0;
        nmo_status_t count_status = prepare_array_count_field(
            field, count_field, arr_count, &stored_count);
        if (count_status != NMO_OK) {
            result->errors++;
            return count_status;
        }

        if (arr_count == 0) {
            if (!dry_run) {
                *(void **)fptr = NULL;
                write_count_field(state, count_field, stored_count);
            }
            result->fields_written++;
            return NMO_OK;
        }

        void *buf = nmo_arena_alloc(scratch_arena, byte_count, 8);
        if (!buf) {
            result->errors++;
            return NMO_ERR_NOMEM;
        }
        memset(buf, 0, byte_count);

        size_t idx = 0;
        yyjson_val *elem;
        yyjson_arr_iter iter;
        yyjson_arr_iter_init(json_val, &iter);
        while ((elem = yyjson_arr_iter_next(&iter)) != NULL) {
            if (!field_type) {
                result->errors++;
                return NMO_ERR_INVALID_ARGUMENT;
            }
            void *dest = (uint8_t *)buf + idx * elem_size;
            nmo_status_t st = import_array_element_value(
                dest, field, field_type, registry, storage_arena, scratch_arena, elem, elem_size, flags);
            if (st != NMO_OK) {
                result->errors++;
                return st;
            }
            idx++;
        }

        if (!dry_run) {
            void *persistent = nmo_arena_alloc(storage_arena, byte_count, 8);
            if (!persistent) {
                result->errors++;
                return NMO_ERR_NOMEM;
            }
            memcpy(persistent, buf, byte_count);
            *(void **)fptr = persistent;
            write_count_field(state, count_field, stored_count);
        }
        result->fields_written++;
        return NMO_OK;
    }

    /* ---- REPEATED (nmo_array_t): dynamic array ---- */
    if (field->flags & NMO_FIELD_REPEATED) {
        if (!yyjson_is_arr(json_val)) {
            result->fields_skipped++;
            return NMO_OK;
        }

        size_t arr_count = yyjson_arr_size(json_val);

        /* Only operate on nmo_array_t sized fields */
        if (field->size != sizeof(nmo_array_t)) {
            result->fields_skipped++;
            return NMO_OK;
        }

        nmo_array_t *arr = (nmo_array_t *)fptr;
        size_t elem_size = arr->element_size != 0
                               ? arr->element_size
                               : import_element_size_for_field(field, field_type);
        if (arr_count != 0 && elem_size == 0) {
            result->errors++;
            return NMO_ERR_INVALID_FORMAT;
        }
        if (arr_count == 0) {
            if (!dry_run && edit != NULL && arr->count > 0) {
                /* an empty array in its place: its elements stay for the undo */
                nmo_array_t empty = *arr;
                empty.data = NULL;
                empty.count = 0;
                empty.capacity = 0;
                nmo_status_t st = import_put_array(edit, arr, &empty);
                if (st != NMO_OK) {
                    result->errors++;
                    return st;
                }
            } else if (!dry_run) {
                nmo_array_clear(arr);
            }
            result->fields_written++;
            return NMO_OK;
        }

        uint8_t stack_buf[256];
        void *elem_buf = stack_buf;
        if (elem_size > sizeof(stack_buf)) {
            elem_buf = nmo_arena_alloc(scratch_arena, elem_size, 8);
            if (!elem_buf) {
                result->errors++;
                return NMO_ERR_NOMEM;
            }
        }

        if (!field_type) {
            result->errors++;
            return NMO_ERR_INVALID_ARGUMENT;
        }

        const nmo_allocator_t *array_allocator =
            (arr->element_size != 0 && arr->allocator.alloc && arr->allocator.free)
                ? &arr->allocator
                : NULL;
        nmo_array_t temp;
        nmo_status_t st = nmo_array_init(&temp, elem_size, arr_count, array_allocator);
        if (st != NMO_OK) {
            result->errors++;
            return st;
        }
        if (arr->element_size != 0) {
            nmo_array_set_lifecycle(&temp, arr->lifecycle);
        }

        yyjson_val *elem;
        yyjson_arr_iter iter;
        yyjson_arr_iter_init(json_val, &iter);
        while ((elem = yyjson_arr_iter_next(&iter)) != NULL) {
            memset(elem_buf, 0, elem_size);
            st = import_array_element_value(
                elem_buf, field, field_type, registry, storage_arena, scratch_arena, elem, elem_size, flags);
            if (st != NMO_OK) {
                nmo_array_dispose(&temp);
                result->errors++;
                return st;
            }
            st = nmo_array_append(&temp, elem_buf);
            if (st != NMO_OK) {
                nmo_array_dispose(&temp);
                result->errors++;
                return st;
            }
        }

        if (!dry_run) {
            st = import_put_array(edit, arr, &temp);
            if (st != NMO_OK) {
                nmo_array_dispose(&temp);
                result->errors++;
                return st;
            }
        }
        nmo_array_dispose(&temp);

        result->fields_written++;
        return NMO_OK;
    }

    /* ---- POINTER (single pointer, not repeated) ---- */
    if (field->flags & NMO_FIELD_POINTER) {
        if (!field_type || field_type->size == 0) {
            result->fields_skipped++;
            return NMO_OK;
        }

        /* Nested struct behind pointer */
        if ((field_type->category & NMO_TYPE_CATEGORY_STRUCT) && yyjson_is_obj(json_val)) {
            void *scratch_pointee = nmo_arena_alloc(
                scratch_arena,
                field_type->size,
                field_type->alignment > 0 ? field_type->alignment : 8);
            if (!scratch_pointee) {
                result->errors++;
                return NMO_ERR_NOMEM;
            }
            memset(scratch_pointee, 0, field_type->size);

            /* Iterate JSON object keys and match to struct fields */
            yyjson_obj_iter obj_iter;
            yyjson_obj_iter_init(json_val, &obj_iter);
            yyjson_val *key;
            while ((key = yyjson_obj_iter_next(&obj_iter)) != NULL) {
                yyjson_val *val = yyjson_obj_iter_get_val(key);
                const char *key_str = yyjson_get_str(key);
                if (!key_str) continue;

                const nmo_type_field_t *sub_field = nmo_type_get_field_by_name(field_type, key_str);
                if (!sub_field) continue;
                if (sub_field->flags & (NMO_FIELD_DEPRECATED | NMO_FIELD_RUNTIME_ONLY | NMO_FIELD_ID)) continue;

                import_field_value(
                    scratch_pointee,
                    field_type,
                    sub_field,
                    registry,
                    scratch_arena,
                    scratch_arena,
                    val,
                    result,
                    flags | NMO_IMPORT_DRY_RUN,
                    NULL);
            }

            if (!dry_run) {
                void *pointee = nmo_arena_alloc(
                    storage_arena,
                    field_type->size,
                    field_type->alignment > 0 ? field_type->alignment : 8);
                if (!pointee) {
                    result->errors++;
                    return NMO_ERR_NOMEM;
                }
                memset(pointee, 0, field_type->size);

                yyjson_obj_iter_init(json_val, &obj_iter);
                while ((key = yyjson_obj_iter_next(&obj_iter)) != NULL) {
                    yyjson_val *val = yyjson_obj_iter_get_val(key);
                    const char *key_str = yyjson_get_str(key);
                    if (!key_str) continue;

                    const nmo_type_field_t *sub_field = nmo_type_get_field_by_name(field_type, key_str);
                    if (!sub_field) continue;
                    if (sub_field->flags & (NMO_FIELD_DEPRECATED | NMO_FIELD_RUNTIME_ONLY | NMO_FIELD_ID)) continue;

                    import_field_value(
                        pointee,
                        field_type,
                        sub_field,
                        registry,
                        storage_arena,
                        scratch_arena,
                        val,
                        result,
                        flags,
                        NULL); /* the pointee is outside the state the edit restores */
                }
                *(void **)fptr = pointee;
            }
            result->fields_written++;
            return NMO_OK;
        }

        /* Scalar behind pointer */
        void *scratch_pointee = nmo_arena_alloc(
            scratch_arena,
            field_type->size,
            field_type->alignment > 0 ? field_type->alignment : 8);
        if (!scratch_pointee) {
            result->errors++;
            return NMO_ERR_NOMEM;
        }
        memset(scratch_pointee, 0, field_type->size);

        /* Build a temporary field descriptor pointing at offset 0 for from_string */
        nmo_type_field_t tmp_field = *field;
        tmp_field.offset = 0;
        tmp_field.size = field_type->size;
        tmp_field.flags = field->flags & (uint32_t)~NMO_FIELD_POINTER;

        nmo_status_t st = import_scalar_value(scratch_pointee, &tmp_field, registry, json_val, false);
        if (st == NMO_OK) {
            if (!dry_run) {
                void *pointee = nmo_arena_alloc(
                    storage_arena,
                    field_type->size,
                    field_type->alignment > 0 ? field_type->alignment : 8);
                if (!pointee) {
                    result->errors++;
                    return NMO_ERR_NOMEM;
                }
                memcpy(pointee, scratch_pointee, field_type->size);
                *(void **)fptr = pointee;
            }
            result->fields_written++;
        } else {
            result->fields_skipped++;
        }
        return NMO_OK;
    }

    /* ---- REFERENCE (object ID field) ---- */
    if (field->flags & NMO_FIELD_REFERENCE) {
        if (field->size == sizeof(nmo_ref_t)) {
            nmo_object_id_t id = NMO_OBJECT_ID_NONE;
            nmo_type_field_t id_field = *field;
            id_field.offset = 0;
            id_field.size = sizeof(id);
            nmo_status_t st = import_scalar_value(
                &id, &id_field, registry, json_val, false);
            if (st == NMO_OK) {
                if (!dry_run) {
                    *(nmo_ref_t *)fptr = nmo_ref_from_id(id);
                }
                result->fields_written++;
            } else {
                result->fields_skipped++;
            }
            return NMO_OK;
        }
        /* Handled the same as scalar: from_string accepts "#123" or name */
        nmo_status_t st = import_scalar_value(fptr, field, registry, json_val, dry_run);
        if (st == NMO_OK) {
            result->fields_written++;
        } else {
            result->fields_skipped++;
        }
        return NMO_OK;
    }

    /* ---- Nested STRUCT (inline, not pointer) ---- */
    if (field_type && (field_type->category & NMO_TYPE_CATEGORY_STRUCT) &&
        nmo_type_has_reflection(field_type) && yyjson_is_obj(json_val))
    {
        yyjson_obj_iter obj_iter;
        yyjson_obj_iter_init(json_val, &obj_iter);
        yyjson_val *key;
        while ((key = yyjson_obj_iter_next(&obj_iter)) != NULL) {
            yyjson_val *val = yyjson_obj_iter_get_val(key);
            const char *key_str = yyjson_get_str(key);
            if (!key_str) continue;

            const nmo_type_field_t *sub_field = nmo_type_get_field_by_name(field_type, key_str);
            if (!sub_field) continue;
            if (sub_field->flags & (NMO_FIELD_DEPRECATED | NMO_FIELD_RUNTIME_ONLY | NMO_FIELD_ID)) continue;

            import_field_value(
                fptr,
                field_type,
                sub_field,
                registry,
                storage_arena,
                scratch_arena,
                val,
                result,
                flags,
                edit);
        }
        result->fields_written++;
        return NMO_OK;
    }

    /* ---- Scalar (default) ---- */
    {
        nmo_status_t st = import_scalar_value(fptr, field, registry, json_val, dry_run);
        if (st == NMO_OK) {
            result->fields_written++;
        } else {
            result->fields_skipped++;
        }
    }

    return NMO_OK;
}

/* ============================================================================
 * Snapshot Schema Import
 * ============================================================================ */

static nmo_status_t decode_raw_hex_exact(yyjson_val *raw_val,
                                         void *out,
                                         size_t expected_size)
{
    if (!raw_val || !yyjson_is_str(raw_val) || (!out && expected_size > 0)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    size_t decoded = 0;
    nmo_status_t st = nmo_parse_hex_bytes(
        yyjson_get_str(raw_val), (uint8_t *)out, expected_size, &decoded);
    if (st != NMO_OK) {
        return st;
    }
    return decoded == expected_size ? NMO_OK : NMO_ERR_INVALID_FORMAT;
}

static nmo_status_t import_array_raw_hex(
    void *state,
    const nmo_type_descriptor_t *owner_type,
    const nmo_type_field_t *field,
    const nmo_type_descriptor_t *field_type,
    nmo_arena_t *storage_arena,
    nmo_arena_t *scratch_arena,
    yyjson_val *raw_hex,
    uint64_t count,
    bool dry_run,
    nmo_import_result_t *result,
    nmo_document_edit_t *edit)
{
    void *fptr = nmo_field_get_ptr(state, field);
    if (!fptr) {
        result->errors++;
        return NMO_ERR_INVALID_STATE;
    }

    size_t elem_size = import_element_size_for_field(field, field_type);
    if (field->size == sizeof(nmo_array_t)) {
        const nmo_array_t *arr = (const nmo_array_t *)fptr;
        if (arr->element_size != 0) {
            elem_size = arr->element_size;
        }
    }
    if (count > SIZE_MAX || (count != 0 && elem_size == 0)) {
        result->errors++;
        return NMO_ERR_INVALID_FORMAT;
    }
    size_t expected_size = 0;
    if (!nmo_safe_mul_size((size_t)count, elem_size, &expected_size)) {
        result->errors++;
        return NMO_ERR_INVALID_FORMAT;
    }

    if (field->size != sizeof(nmo_array_t)) {
        const nmo_type_field_t *count_field =
            nmo_field_resolve_count_field(owner_type, field);
        uint64_t stored_count = 0;
        nmo_status_t count_status = prepare_array_count_field(
            field, count_field, count, &stored_count);
        if (count_status != NMO_OK) {
            result->errors++;
            return count_status;
        }
        void *buf = NULL;
        if (expected_size > 0) {
            buf = nmo_arena_alloc(scratch_arena, expected_size, 8);
            if (!buf) {
                result->errors++;
                return NMO_ERR_NOMEM;
            }
            nmo_status_t st = decode_raw_hex_exact(raw_hex, buf, expected_size);
            if (st != NMO_OK) {
                result->errors++;
                return st;
            }
        }
        if (!dry_run) {
            void *persistent = NULL;
            if (expected_size > 0) {
                persistent = nmo_arena_alloc(storage_arena, expected_size, 8);
                if (!persistent) {
                    result->errors++;
                    return NMO_ERR_NOMEM;
                }
                memcpy(persistent, buf, expected_size);
            }
            *(void **)fptr = persistent;
            write_count_field(state, count_field, stored_count);
        }
        result->fields_written++;
        return NMO_OK;
    }

    nmo_array_t *arr = (nmo_array_t *)fptr;
    const nmo_allocator_t *array_allocator =
        (arr->element_size != 0 && arr->allocator.alloc && arr->allocator.free)
            ? &arr->allocator
            : NULL;
    nmo_array_t temp;
    nmo_status_t st = nmo_array_init(&temp, elem_size, (size_t)count, array_allocator);
    if (st != NMO_OK) {
        result->errors++;
        return st;
    }
    if (arr->element_size != 0) {
        nmo_array_set_lifecycle(&temp, arr->lifecycle);
    }
    if (expected_size > 0) {
        void *data = NULL;
        st = nmo_array_extend(&temp, (size_t)count, &data);
        if (st == NMO_OK) {
            st = decode_raw_hex_exact(raw_hex, data, expected_size);
        }
        if (st != NMO_OK) {
            nmo_array_dispose(&temp);
            result->errors++;
            return st;
        }
    }
    if (!dry_run) {
        st = import_put_array(edit, arr, &temp);
        if (st != NMO_OK) {
            nmo_array_dispose(&temp);
            result->errors++;
            return st;
        }
    }
    nmo_array_dispose(&temp);
    result->fields_written++;
    return NMO_OK;
}

static nmo_status_t import_snapshot_field_value(
    void *state,
    const nmo_type_descriptor_t *owner_type,
    const nmo_type_field_t *field,
    const nmo_type_registry_t *registry,
    nmo_arena_t *storage_arena,
    nmo_arena_t *scratch_arena,
    yyjson_val *field_item,
    nmo_import_result_t *result,
    uint32_t flags,
    nmo_document_edit_t *edit)
{
    const char *kind = yyjson_get_str(yyjson_obj_get(field_item, "kind"));
    yyjson_val *value = yyjson_obj_get(field_item, "value");
    yyjson_val *raw_hex = yyjson_obj_get(field_item, "raw_hex");
    if (!kind || !value) {
        result->errors++;
        return NMO_ERR_INVALID_FORMAT;
    }

    bool dry_run = (flags & NMO_IMPORT_DRY_RUN) != 0u;
    void *fptr = nmo_field_get_ptr(state, field);
    if (!fptr) {
        result->errors++;
        return NMO_ERR_INVALID_STATE;
    }
    const nmo_type_descriptor_t *field_type =
        nmo_type_registry_find_by_guid(registry, field->type_guid);

    if (strcmp(kind, "array") == 0) {
        yyjson_val *items = yyjson_obj_get(field_item, "items");
        yyjson_val *count_val = yyjson_obj_get(field_item, "count");
        if (!items || !yyjson_is_arr(items) || !count_val || !yyjson_is_uint(count_val)) {
            result->errors++;
            return NMO_ERR_INVALID_FORMAT;
        }
        uint64_t count = yyjson_get_uint(count_val);
        if (yyjson_arr_size(items) != count) {
            result->errors++;
            return NMO_ERR_INVALID_FORMAT;
        }
        if (array_items_have_semantic_values(items)) {
            return import_field_value(
                state, owner_type, field, registry, storage_arena, scratch_arena, items, result, flags,
                edit);
        }
        if ((raw_hex && yyjson_is_str(raw_hex)) || count == 0) {
            return import_array_raw_hex(
                state, owner_type, field, field_type, storage_arena, scratch_arena, raw_hex, count, dry_run, result,
                edit);
        }
        result->errors++;
        return NMO_ERR_INVALID_FORMAT;
    }

    if (raw_hex && yyjson_is_str(raw_hex) &&
        strcmp(kind, "scalar") == 0 && field->size > 0) {
        if (!dry_run) {
            nmo_status_t st = decode_raw_hex_exact(raw_hex, fptr, field->size);
            if (st != NMO_OK) {
                result->errors++;
                return st;
            }
        } else {
            uint8_t tmp[512];
            void *buf = tmp;
            if (field->size > sizeof(tmp)) {
                buf = malloc(field->size);
                if (!buf) {
                    result->errors++;
                    return NMO_ERR_NOMEM;
                }
            }
            nmo_status_t st = decode_raw_hex_exact(raw_hex, buf, field->size);
            if (buf != tmp) free(buf);
            if (st != NMO_OK) {
                result->errors++;
                return st;
            }
        }
        result->fields_written++;
        return NMO_OK;
    }

    if (strcmp(kind, "struct") == 0 && raw_hex && yyjson_is_str(raw_hex) && field->size > 0) {
        if (!dry_run) {
            nmo_status_t st = decode_raw_hex_exact(raw_hex, fptr, field->size);
            if (st != NMO_OK) {
                result->errors++;
                return st;
            }
        }
        result->fields_written++;
        return NMO_OK;
    }

    if (strcmp(kind, "pointer") == 0) {
        if (yyjson_is_null(value)) {
            if (!dry_run) {
                *(void **)fptr = NULL;
            }
            result->fields_written++;
            return NMO_OK;
        }
        if (!field_type || field_type->size == 0 || !raw_hex || !yyjson_is_str(raw_hex)) {
            result->errors++;
            return NMO_ERR_INVALID_FORMAT;
        }
        void *scratch_pointee = nmo_arena_alloc(
            scratch_arena, field_type->size, field_type->alignment > 0 ? field_type->alignment : 8);
        if (!scratch_pointee) {
            result->errors++;
            return NMO_ERR_NOMEM;
        }
        nmo_status_t st = decode_raw_hex_exact(raw_hex, scratch_pointee, field_type->size);
        if (st != NMO_OK) {
            result->errors++;
            return st;
        }
        if (!dry_run) {
            void *pointee = nmo_arena_alloc(
                storage_arena, field_type->size, field_type->alignment > 0 ? field_type->alignment : 8);
            if (!pointee) {
                result->errors++;
                return NMO_ERR_NOMEM;
            }
            memcpy(pointee, scratch_pointee, field_type->size);
            *(void **)fptr = pointee;
        }
        result->fields_written++;
        return NMO_OK;
    }

    return import_field_value(
        state, owner_type, field, registry, storage_arena, scratch_arena, value, result, flags,
        edit);
}

static nmo_status_t import_snapshot_fields(void *state,
                                           const nmo_type_descriptor_t *type,
                                           const nmo_type_registry_t *registry,
                                           nmo_arena_t *storage_arena,
                                           nmo_arena_t *scratch_arena,
                                           yyjson_val *fields_arr,
                                           nmo_import_result_t *result,
                                           uint32_t flags,
                                           nmo_document_edit_t *edit)
{
    if (!state || !type || !yyjson_is_arr(fields_arr)) {
        return NMO_ERR_INVALID_FORMAT;
    }

    const nmo_type_descriptor_ext_t *layout = type->ext;
    bool has_layout = layout && layout->hierarchy && layout->hierarchy_depth > 0;
    size_t level_count = has_layout ? layout->hierarchy_depth : 1u;

    yyjson_arr_iter iter;
    yyjson_arr_iter_init(fields_arr, &iter);
    yyjson_val *item;
    while ((item = yyjson_arr_iter_next(&iter)) != NULL) {
        if (!yyjson_is_obj(item)) {
            return NMO_ERR_INVALID_FORMAT;
        }
        const char *name = yyjson_get_str(yyjson_obj_get(item, "name"));
        const char *kind = yyjson_get_str(yyjson_obj_get(item, "kind"));
        const char *type_guid = yyjson_get_str(yyjson_obj_get(item, "type_guid"));
        if (!name || !kind || !type_guid || !yyjson_obj_get(item, "value")) {
            return NMO_ERR_INVALID_FORMAT;
        }

        nmo_guid_t parsed_type_guid = nmo_guid_parse(type_guid);
        if (nmo_guid_is_null(parsed_type_guid)) {
            return NMO_ERR_INVALID_FORMAT;
        }

        yyjson_val *owner_type_guid_val = yyjson_obj_get(item, "owner_type_guid");
        bool has_owner_type_guid = owner_type_guid_val != NULL;
        nmo_guid_t owner_type_guid = NMO_GUID_NULL;
        if (has_owner_type_guid) {
            const char *owner_type_guid_text = yyjson_get_str(owner_type_guid_val);
            if (!owner_type_guid_text) {
                return NMO_ERR_INVALID_FORMAT;
            }
            owner_type_guid = nmo_guid_parse(owner_type_guid_text);
            if (nmo_guid_is_null(owner_type_guid)) {
                return NMO_ERR_INVALID_FORMAT;
            }
        }

        bool found = false;
        for (size_t lvl = 0; lvl < level_count; ++lvl) {
            const nmo_type_descriptor_t *lvl_type =
                has_layout ? layout->hierarchy[lvl] : type;
            if (!lvl_type) {
                continue;
            }
            uint32_t state_offset =
                has_layout && layout->state_offsets ? layout->state_offsets[lvl] : 0u;
            void *lvl_state = (uint8_t *)state + state_offset;
            if (has_owner_type_guid &&
                !nmo_guid_equals(lvl_type->guid, owner_type_guid)) {
                continue;
            }
            const nmo_type_field_t *field = nmo_type_get_field_by_name(lvl_type, name);
            if (!field ||
                !nmo_guid_equals(field->type_guid, parsed_type_guid) ||
                nmo_field_is_base_embedding(lvl_type, field)) {
                continue;
            }
            found = true;
            if (field->flags & (NMO_FIELD_DEPRECATED | NMO_FIELD_RUNTIME_ONLY | NMO_FIELD_ID)) {
                result->fields_skipped++;
                break;
            }
            nmo_status_t st = import_snapshot_field_value(
                lvl_state, lvl_type, field, registry, storage_arena, scratch_arena, item, result, flags,
                edit);
            if (st != NMO_OK && st != NMO_ERR_INVALID_ARGUMENT) {
                return st;
            }
            break;
        }
        if (!found) {
            result->fields_skipped++;
        }
    }
    return NMO_OK;
}

/* ============================================================================
 * Public API
 * ============================================================================ */

static nmo_status_t object_edit_import_json_impl(
    nmo_workspace_t *workspace,
    const nmo_type_registry_t *registry,
    nmo_arena_t *scratch_arena,
    const char *json_data,
    size_t json_size,
    uint32_t flags,
    nmo_import_result_t *result)
{
    nmo_import_result_t local_result;
    memset(&local_result, 0, sizeof(local_result));
    if (!result) result = &local_result;
    else memset(result, 0, sizeof(*result));

    if (!workspace || !registry || !scratch_arena || !json_data) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "nmo_object_edit_import_json: NULL argument");
    }

    nmo_document_t *document = nmo_workspace_get_document(workspace);
    if (document == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    if (json_size == 0) {
        json_size = strlen(json_data);
    }

    /* Parse JSON (immutable doc) */
    yyjson_read_err err;
    yyjson_doc *doc = yyjson_read_opts((char *)json_data, json_size, 0, NULL, &err);
    if (!doc) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "JSON parse error at position %zu: %s",
                         err.pos, err.msg ? err.msg : "unknown");
    }

    yyjson_val *root = yyjson_doc_get_root(doc);
    if (!yyjson_is_obj(root)) {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "JSON root must be an object");
    }

    /* Get "objects" array -- support both flat format and envelope format.
     * Flat:     {"objects": [...]}
     * Envelope: {"data": {"objects": [...]}} (from nmo --format json object export) */
    yyjson_val *objects_arr = yyjson_obj_get(root, "objects");
    if (!objects_arr || !yyjson_is_arr(objects_arr)) {
        /* Try envelope format: root.data.objects */
        yyjson_val *data_val = yyjson_obj_get(root, "data");
        if (data_val && yyjson_is_obj(data_val)) {
            objects_arr = yyjson_obj_get(data_val, "objects");
        }
    }
    if (!objects_arr || !yyjson_is_arr(objects_arr)) {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "JSON missing \"objects\" array");
    }

    nmo_object_repository_t *repo = nmo_workspace_internal_repository(workspace);
    if (!repo) {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Workspace has no object repository");
    }

    /* Iterate each object entry */
    yyjson_arr_iter arr_iter;
    yyjson_arr_iter_init(objects_arr, &arr_iter);
    yyjson_val *entry;
    while ((entry = yyjson_arr_iter_next(&arr_iter)) != NULL) {
        if (!yyjson_is_obj(entry)) {
            result->errors++;
            continue;
        }

        /* Read identity fields */
        yyjson_val *id_val = yyjson_obj_get(entry, "id");
        yyjson_val *class_name_val = yyjson_obj_get(entry, "class_name");
        yyjson_val *name_val = yyjson_obj_get(entry, "name");
        yyjson_val *fields_val = yyjson_obj_get(entry, "fields");

        if (!fields_val || !yyjson_is_arr(fields_val)) {
            yyjson_doc_free(doc);
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "object import snapshot requires fields array");
        }

        nmo_object_id_t obj_id = 0;
        if (id_val && yyjson_is_num(id_val)) {
            obj_id = (nmo_object_id_t)yyjson_get_uint(id_val);
        }

        const char *class_name = NULL;
        if (class_name_val && yyjson_is_str(class_name_val)) {
            class_name = yyjson_get_str(class_name_val);
        }

        const char *obj_name = NULL;
        if (name_val && yyjson_is_str(name_val)) {
            obj_name = yyjson_get_str(name_val);
        }

        /* Find the object in the repository */
        nmo_object_t *obj = NULL;
        if (obj_id != 0) {
            obj = nmo_object_repository_find_by_id(repo, obj_id);
        }
        if (!obj && obj_name) {
            obj = nmo_object_repository_find_by_name(repo, obj_name);
        }
        nmo_object_id_t created_id = 0;
        nmo_document_edit_t *edit = NULL;
        const nmo_type_descriptor_t *type = NULL;
        void *state = NULL;
        nmo_arena_t *storage_arena = NULL;
        nmo_class_id_t pending_create_cid = 0;

        /* Object not found -- create or skip */
        if (!obj) {
            if (flags & NMO_IMPORT_CREATE_MISSING) {
                if (class_name) {
                    pending_create_cid = nmo_type_query_class_id_from_name(registry, class_name);
                }
                if (pending_create_cid == 0) {
                    result->errors++;
                    continue;
                }

                type = nmo_type_registry_find_by_class_id_inherited(registry, pending_create_cid);
                if (!type || !nmo_type_has_reflection(type)) {
                    result->errors++;
                    continue;
                }

                result->objects_created++;
                if ((flags & NMO_IMPORT_DRY_RUN) != 0u) {
                    state = nmo_arena_alloc(
                        scratch_arena,
                        type->size,
                        type->alignment > 0 ? type->alignment : 8);
                    if (state == NULL) {
                        yyjson_doc_free(doc);
                        return NMO_ERR_NOMEM;
                    }
                    memset(state, 0, type->size);
                } else {
                    nmo_status_t edit_st =
                        nmo_document_edit_begin(nmo_workspace_get_document(workspace), "object.import", &edit);
                    if (edit_st != NMO_OK) {
                        result->errors++;
                        continue;
                    }

                    const nmo_object_create_desc_t create_desc = {
                        .class_id = pending_create_cid,
                        .name = obj_name,
                        .type_guid = NMO_GUID_NULL,
                    };
                    nmo_status_t create_st =
                        nmo_object_edit_create(edit, &create_desc, &created_id);
                    if (create_st != NMO_OK || created_id == 0) {
                        nmo_document_edit_rollback(edit);
                        result->errors++;
                        continue;
                    }

                    obj = nmo_object_repository_find_by_id(repo, created_id);
                    if (!obj) {
                        nmo_document_edit_rollback(edit);
                        result->errors++;
                        continue;
                    }
                }
            } else {
                result->errors++;
                continue;
            }
        }

        /* Resolve type descriptor */
        if (obj != NULL) {
            type = nmo_type_query_find_for_object(registry, obj);
        }
        if (!type || !nmo_type_has_reflection(type)) {
            if (edit != NULL) {
                nmo_document_edit_rollback(edit);
            }
            result->errors++;
            continue;
        }

        /* Get mutable state */
        if (obj != NULL) {
            state = nmo_object_get_state(obj);
            storage_arena = nmo_object_get_storage_arena(obj);
        }
        if (!state || (((flags & NMO_IMPORT_DRY_RUN) == 0u) && storage_arena == NULL)) {
            if (edit != NULL) {
                nmo_document_edit_rollback(edit);
            }
            result->errors++;
            continue;
        }

        if ((flags & NMO_IMPORT_DRY_RUN) == 0u && edit == NULL) {
            nmo_status_t edit_st =
                nmo_document_edit_begin(nmo_workspace_get_document(workspace), "object.import", &edit);
            if (edit_st != NMO_OK) {
                result->errors++;
                continue;
            }
            if (type->size > 0u) {
                edit_st = nmo_document_edit_snapshot_bytes(edit, state, type->size);
                if (edit_st != NMO_OK) {
                    nmo_document_edit_rollback(edit);
                    result->errors++;
                    continue;
                }
            }
        }

        size_t fields_before = result->fields_written;

        /* Import snapshot fields */
        nmo_status_t import_st =
            import_snapshot_fields(
                state,
                type,
                registry,
                storage_arena,
                scratch_arena,
                fields_val,
                result,
                flags,
                edit);
        if (import_st != NMO_OK) {
            if (edit != NULL) {
                nmo_document_edit_rollback(edit);
            }
            yyjson_doc_free(doc);
            return import_st;
        }
        if (edit != NULL) {
            if (result->fields_written > fields_before) {
                nmo_document_edit_mark(
                    edit,
                    NMO_WORKSPACE_EDIT_OBJECT_STATE |
                    NMO_WORKSPACE_EDIT_REFERENCES |
                    NMO_WORKSPACE_EDIT_BEHAVIOR_GRAPH |
                    NMO_WORKSPACE_EDIT_NAMES |
                    NMO_WORKSPACE_EDIT_RESOURCES);
            }
            nmo_status_t edit_st = nmo_document_edit_commit(edit);
            if (edit_st != NMO_OK) {
                yyjson_doc_free(doc);
                return edit_st;
            }
        }
        result->objects_updated++;
    }

    yyjson_doc_free(doc);
    return NMO_OK;
}

nmo_status_t nmo_object_edit_import_json(
    nmo_workspace_t *workspace,
    const char *json_data,
    size_t json_size,
    uint32_t flags,
    nmo_import_result_t *result)
{
    if (workspace == NULL || json_data == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_document_t *document = nmo_workspace_get_document(workspace);
    nmo_context_t *ctx = document != NULL ? nmo_document_get_context(document) : NULL;
    const nmo_type_registry_t *registry =
        ctx != NULL ? nmo_context_get_type_registry(ctx) : NULL;
    if (registry == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_arena_t *scratch_arena = nmo_arena_create(NULL, 0);
    if (scratch_arena == NULL) {
        return NMO_ERR_NOMEM;
    }

    nmo_status_t status = object_edit_import_json_impl(
        workspace,
        registry,
        scratch_arena,
        json_data,
        json_size,
        flags,
        result);
    nmo_arena_destroy(scratch_arena);
    return status;
}

