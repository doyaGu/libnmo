#include "edit_plan_json_internal.h"

#include "core/nmo_guid.h"

#include <stdlib.h>
#include <string.h>

static char *bytes_to_hex(const uint8_t *bytes, size_t byte_count)
{
    static const char hex[] = "0123456789ABCDEF";
    if (byte_count == 0u) {
        char *empty = (char *)malloc(1u);
        if (empty != NULL) {
            empty[0] = '\0';
        }
        return empty;
    }
    if (bytes == NULL || byte_count > (SIZE_MAX - 1u) / 2u) {
        return NULL;
    }
    char *out = (char *)malloc(byte_count * 2u + 1u);
    if (out == NULL) {
        return NULL;
    }
    for (size_t i = 0u; i < byte_count; ++i) {
        out[i * 2u] = hex[(bytes[i] >> 4) & 0x0Fu];
        out[i * 2u + 1u] = hex[bytes[i] & 0x0Fu];
    }
    out[byte_count * 2u] = '\0';
    return out;
}

static void add_ref_json(yyjson_mut_doc *doc,
                         yyjson_mut_val *obj,
                         const char *operation_key,
                         const char *handle_key,
                         size_t operation_index,
                         const char *handle_name)
{
    yyjson_mut_obj_add_uint(doc, obj, operation_key,
                            (uint64_t)(operation_index + 1u));
    edit_op_json_add_str_safe(doc, obj, handle_key, handle_name);
}

static const char *edit_op_json_enum_name(
    const edit_op_json_enum_name_t *names,
    int value)
{
    for (const edit_op_json_enum_name_t *entry = names; entry->name != NULL;
         ++entry) {
        if (entry->value == value) {
            return entry->name;
        }
    }
    return names[0].name;
}

static bool edit_op_json_field_present(const edit_op_json_field_t *field,
                                       const nmo_edit_op_t *op)
{
    if (field->presence_offset == 0u) {
        return true;
    }
    const unsigned char *ptr = (const unsigned char *)op + field->presence_offset;
    if (field->presence_mask != 0u) {
        uint32_t flags = 0u;
        memcpy(&flags, ptr, sizeof(flags));
        return (flags & field->presence_mask) != 0u;
    }
    bool present = false;
    memcpy(&present, ptr, sizeof(present));
    return present;
}

static void edit_op_json_write_fields(yyjson_mut_doc *doc,
                                      yyjson_mut_val *obj,
                                      const edit_op_json_codec_t *codec,
                                      const nmo_edit_op_t *op)
{
    for (size_t i = 0u; i < codec->field_count; ++i) {
        const edit_op_json_field_t *field = &codec->fields[i];
        const unsigned char *ptr = (const unsigned char *)op + field->offset;
        const unsigned char *aux = (const unsigned char *)op + field->aux_offset;
        if (!edit_op_json_field_present(field, op)) {
            continue;
        }
        switch (field->type) {
            case EDIT_OP_JSON_ID:
            case EDIT_OP_JSON_U32:
            case EDIT_OP_JSON_OPT_U32: {
                uint32_t value = 0u;
                memcpy(&value, ptr, sizeof(value));
                yyjson_mut_obj_add_uint(doc, obj, field->key, (uint64_t)value);
                break;
            }
            case EDIT_OP_JSON_OPT_BOOL: {
                bool value = false;
                memcpy(&value, ptr, sizeof(value));
                yyjson_mut_obj_add_bool(doc, obj, field->key, value);
                break;
            }
            case EDIT_OP_JSON_STRING:
            case EDIT_OP_JSON_OPT_STRING: {
                const char *value = NULL;
                memcpy(&value, ptr, sizeof(value));
                edit_op_json_add_str_safe(doc, obj, field->key, value);
                break;
            }
            case EDIT_OP_JSON_GUID:
            case EDIT_OP_JSON_OPT_GUID: {
                nmo_guid_t value;
                memcpy(&value, ptr, sizeof(value));
                if (field->type == EDIT_OP_JSON_GUID || !nmo_guid_is_null(value)) {
                    edit_op_json_add_guid(doc, obj, field->key, value);
                }
                break;
            }
            case EDIT_OP_JSON_ENUM:
            case EDIT_OP_JSON_OPT_ENUM: {
                int value = 0;
                memcpy(&value, ptr, sizeof(value));
                yyjson_mut_obj_add_str(
                    doc, obj, field->key,
                    edit_op_json_enum_name(field->names, value));
                break;
            }
            case EDIT_OP_JSON_REF:
            case EDIT_OP_JSON_OPT_REF: {
                nmo_edit_handle_ref_t ref;
                nmo_object_id_t id = 0u;
                memcpy(&ref, aux, sizeof(ref));
                memcpy(&id, ptr, sizeof(id));
                if (ref.has_ref) {
                    add_ref_json(doc, obj, field->operation_key,
                                 field->handle_key, ref.operation_index,
                                 ref.handle_name);
                } else if (field->type == EDIT_OP_JSON_REF ||
                           field->presence_offset != 0u) {
                    yyjson_mut_obj_add_uint(doc, obj, field->key, (uint64_t)id);
                } else {
                    edit_op_json_add_optional_id(doc, obj, field->key, id);
                }
                break;
            }
            case EDIT_OP_JSON_HEX: {
                const uint8_t *bytes = NULL;
                size_t count = 0u;
                memcpy(&bytes, ptr, sizeof(bytes));
                memcpy(&count, aux, sizeof(count));
                char *hex = bytes_to_hex(bytes, count);
                if (hex != NULL) {
                    yyjson_mut_obj_add_strcpy(doc, obj, field->key, hex);
                    free(hex);
                }
                break;
            }
            case EDIT_OP_JSON_ID_ARRAY: {
                const nmo_object_id_t *ids = NULL;
                size_t count = 0u;
                memcpy(&ids, ptr, sizeof(ids));
                memcpy(&count, aux, sizeof(count));
                yyjson_mut_val *arr = yyjson_mut_arr(doc);
                if (arr != NULL) {
                    for (size_t j = 0u; j < count; ++j) {
                        yyjson_mut_arr_add_uint(doc, arr, (uint64_t)ids[j]);
                    }
                    yyjson_mut_obj_add_val(doc, obj, field->key, arr);
                }
                break;
            }
            case EDIT_OP_JSON_FOLD_MAPS: {
                const nmo_behavior_fold_map_t *maps = NULL;
                size_t count = 0u;
                memcpy(&maps, ptr, sizeof(maps));
                memcpy(&count, aux, sizeof(count));
                yyjson_mut_obj_add_val(
                    doc, obj, field->key,
                    edit_op_json_fold_maps_to_json(doc, maps, count));
                break;
            }
            case EDIT_OP_JSON_MANAGER_ENTRY:
                edit_op_json_add_manager_entry(
                    doc, obj,
                    (const nmo_manager_entry_options_t *)(const void *)ptr);
                break;
        }
    }
}

static yyjson_mut_val *edit_op_to_json(yyjson_mut_doc *doc,
                                       const nmo_edit_op_t *op)
{
    yyjson_mut_val *obj = yyjson_mut_obj(doc);
    if (obj == NULL || op == NULL) {
        return obj;
    }

    yyjson_mut_obj_add_str(doc, obj, "op", nmo_edit_op_kind_name(op->kind));

    const edit_op_json_codec_t *codec = edit_op_json_codec_find(op->kind);
    if (codec != NULL) {
        edit_op_json_write_fields(doc, obj, codec, op);
    }
    return obj;
}

static nmo_status_t edit_plan_json_write_root(
    const nmo_edit_plan_t *plan,
    const char *input_path,
    const char *output_path,
    bool include_paths,
    char **out_json)
{
    if (plan == NULL || out_json == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (include_paths &&
        (input_path == NULL || input_path[0] == '\0' ||
         output_path == NULL || output_path[0] == '\0')) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_json = NULL;

    yyjson_mut_doc *doc = yyjson_mut_doc_new(NULL);
    if (doc == NULL) {
        return NMO_ERR_NOMEM;
    }
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_val *ops = yyjson_mut_arr(doc);
    if (root == NULL || ops == NULL) {
        yyjson_mut_doc_free(doc);
        return NMO_ERR_NOMEM;
    }
    yyjson_mut_doc_set_root(doc, root);

    yyjson_mut_obj_add_uint(doc, root, "version", 2u);
    if (include_paths) {
        edit_op_json_add_str_safe(doc, root, "input", input_path);
        edit_op_json_add_str_safe(doc, root, "output", output_path);
    }

    size_t count = nmo_edit_plan_count(plan);
    for (size_t i = 0u; i < count; ++i) {
        const nmo_edit_op_t *op = nmo_edit_plan_get(plan, i);
        yyjson_mut_val *op_obj = edit_op_to_json(doc, op);
        if (op_obj == NULL) {
            yyjson_mut_doc_free(doc);
            return NMO_ERR_NOMEM;
        }
        yyjson_mut_arr_add_val(ops, op_obj);
    }
    yyjson_mut_obj_add_val(doc, root, "operations", ops);
    const nmo_probe_selector_result_t *analysis =
        nmo_edit_plan_get_probe_selector_analysis(plan);
    if (analysis != NULL) {
        yyjson_mut_val *analysis_obj =
            edit_op_json_probe_analysis_to_json(doc, analysis);
        if (analysis_obj == NULL) {
            yyjson_mut_doc_free(doc);
            return NMO_ERR_NOMEM;
        }
        yyjson_mut_obj_add_val(doc, root, "probe_selector_analysis",
                               analysis_obj);
    }

    size_t json_len = 0u;
    /* names that are not UTF-8 are {"text", "raw_hex"} objects */
    char *json = yyjson_mut_write(doc, 0, &json_len);
    yyjson_mut_doc_free(doc);
    if (json == NULL) {
        return NMO_ERR_NOMEM;
    }

    *out_json = json;
    return NMO_OK;
}

nmo_status_t nmo_edit_plan_json_write(
    const nmo_edit_plan_t *plan,
    char **out_json)
{
    return edit_plan_json_write_root(plan, NULL, NULL, false, out_json);
}

nmo_status_t nmo_edit_plan_manifest_json_write(
    const nmo_edit_plan_t *plan,
    const char *input_path,
    const char *output_path,
    char **out_json)
{
    return edit_plan_json_write_root(
        plan, input_path, output_path, true, out_json);
}

void nmo_edit_plan_manifest_json_free(char *json)
{
    free(json);
}
