#include "edit_plan_json_internal.h"

#include "core/nmo_guid.h"
#include "../platform/platform.h"
#include "../export/export_json_util_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *dup_string(const char *value)
{
    if (value == NULL) {
        return NULL;
    }
    size_t len = strlen(value);
    char *copy = (char *)malloc(len + 1u);
    if (copy == NULL) {
        return NULL;
    }
    memcpy(copy, value, len + 1u);
    return copy;
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return 10 + (c - 'a');
    }
    if (c >= 'A' && c <= 'F') {
        return 10 + (c - 'A');
    }
    return -1;
}

static nmo_status_t parse_hex_bytes(const char *hex,
                                    uint8_t **out_bytes,
                                    size_t *out_count)
{
    if (hex == NULL || out_bytes == NULL || out_count == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    size_t len = strlen(hex);
    if ((len % 2u) != 0u) {
        return NMO_ERR_INVALID_FORMAT;
    }
    size_t count = len / 2u;
    uint8_t *bytes = NULL;
    if (count != 0u) {
        bytes = (uint8_t *)malloc(count);
        if (bytes == NULL) {
            return NMO_ERR_NOMEM;
        }
    }
    for (size_t i = 0u; i < count; ++i) {
        int hi = hex_nibble(hex[i * 2u]);
        int lo = hex_nibble(hex[i * 2u + 1u]);
        if (hi < 0 || lo < 0) {
            free(bytes);
            return NMO_ERR_INVALID_FORMAT;
        }
        bytes[i] = (uint8_t)((hi << 4) | lo);
    }
    *out_bytes = bytes;
    *out_count = count;
    return NMO_OK;
}

static nmo_status_t parse_id_array(yyjson_val *arr,
                                   nmo_object_id_t **out_ids,
                                   size_t *out_count)
{
    if (arr == NULL || !yyjson_is_arr(arr) || yyjson_arr_size(arr) == 0u ||
        out_ids == NULL || out_count == NULL) {
        return NMO_ERR_INVALID_FORMAT;
    }
    size_t count = yyjson_arr_size(arr);
    nmo_object_id_t *ids = (nmo_object_id_t *)calloc(count, sizeof(*ids));
    if (ids == NULL) {
        return NMO_ERR_NOMEM;
    }
    size_t idx = 0u;
    size_t max = 0u;
    yyjson_val *item = NULL;
    yyjson_arr_foreach(arr, idx, max, item) {
        if (!yyjson_is_uint(item) || yyjson_get_uint(item) == 0u ||
            yyjson_get_uint(item) > UINT32_MAX) {
            free(ids);
            return NMO_ERR_INVALID_FORMAT;
        }
        ids[idx] = (nmo_object_id_t)yyjson_get_uint(item);
    }
    *out_ids = ids;
    *out_count = count;
    return NMO_OK;
}

static nmo_status_t validate_operation_ref_index(
    const char *key,
    size_t ref_index,
    size_t current_index)
{
    if (ref_index >= current_index) {
        NMO_RETURN_ERROR(
            NMO_ERR_INVALID_FORMAT,
            NMO_SEVERITY_ERROR,
            "%s must reference an earlier operation",
            key != NULL ? key : "operation reference");
    }
    return NMO_OK;
}

static bool edit_op_json_is_ref(const edit_op_json_field_t *field)
{
    return field->type == EDIT_OP_JSON_REF ||
           field->type == EDIT_OP_JSON_OPT_REF;
}

static nmo_status_t validate_parsed_op_refs(
    const nmo_edit_op_t *op,
    size_t current_index)
{
    if (op == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    const edit_op_json_codec_t *codec = edit_op_json_codec_find(op->kind);
    for (size_t i = 0u; codec != NULL && i < codec->field_count; ++i) {
        const edit_op_json_field_t *field = &codec->fields[i];
        if (!edit_op_json_is_ref(field)) {
            continue;
        }
        nmo_edit_handle_ref_t ref;
        memcpy(&ref, (const unsigned char *)op + field->aux_offset, sizeof(ref));
        if (ref.has_ref) {
            NMO_RETURN_IF_ERROR(validate_operation_ref_index(
                field->operation_key, ref.operation_index, current_index));
        }
    }
    return NMO_OK;
}

static nmo_status_t edit_op_json_read_ref(yyjson_val *obj,
                                          const edit_op_json_field_t *field,
                                          nmo_edit_op_kind_t kind,
                                          unsigned char *id_ptr,
                                          unsigned char *ref_ptr)
{
    yyjson_val *id_val = yyjson_obj_get(obj, field->key);
    yyjson_val *operation_val = yyjson_obj_get(obj, field->operation_key);
    yyjson_val *handle_val = yyjson_obj_get(obj, field->handle_key);
    bool has_id = id_val != NULL;
    bool has_ref = operation_val != NULL || handle_val != NULL;
    bool required = field->type == EDIT_OP_JSON_REF;

    if (!has_id && !has_ref && !required) {
        return NMO_OK;
    }
    if (has_id == has_ref) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "%s%s requires either %s or %s plus %s",
                         nmo_edit_op_kind_name(kind),
                         required ? "" : " operation",
                         field->key, field->operation_key, field->handle_key);
    }
    if (has_id) {
        if (!yyjson_is_uint(id_val) || yyjson_get_uint(id_val) > UINT32_MAX ||
            (required && yyjson_get_uint(id_val) == 0u)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Missing or invalid %s", field->key);
        }
        nmo_object_id_t id = (nmo_object_id_t)yyjson_get_uint(id_val);
        memcpy(id_ptr, &id, sizeof(id));
        return NMO_OK;
    }
    if (operation_val == NULL || !yyjson_is_uint(operation_val) ||
        yyjson_get_uint(operation_val) == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Missing or invalid %s", field->operation_key);
    }
    if (handle_val == NULL || !yyjson_is_str(handle_val) ||
        yyjson_get_str(handle_val)[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Missing or invalid %s", field->handle_key);
    }
    nmo_edit_handle_ref_t ref = {
        .has_ref = true,
        .operation_index = (size_t)(yyjson_get_uint(operation_val) - 1u),
        .handle_name = yyjson_get_str(handle_val),
    };
    memcpy(ref_ptr, &ref, sizeof(ref));
    return NMO_OK;
}

static nmo_status_t edit_op_json_read_field(yyjson_val *obj,
                                            const edit_op_json_field_t *field,
                                            nmo_edit_op_t *op)
{
    unsigned char *ptr = (unsigned char *)op + field->offset;
    unsigned char *aux = (unsigned char *)op + field->aux_offset;
    switch (field->type) {
        case EDIT_OP_JSON_ID:
        case EDIT_OP_JSON_U32:
        case EDIT_OP_JSON_OPT_U32: {
            uint32_t value = 0u;
            bool ok = field->type == EDIT_OP_JSON_OPT_U32
                          ? edit_op_json_read_optional_u32(obj, field->key, &value)
                          : edit_op_json_read_required_u32(
                                obj, field->key, &value,
                                field->type == EDIT_OP_JSON_U32);
            memcpy(ptr, &value, sizeof(value));
            return ok ? NMO_OK : NMO_ERR_INVALID_FORMAT;
        }
        case EDIT_OP_JSON_OPT_BOOL: {
            bool value = false;
            if (!edit_op_json_read_optional_bool(obj, field->key, false, &value)) {
                return NMO_ERR_INVALID_FORMAT;
            }
            memcpy(ptr, &value, sizeof(value));
            return NMO_OK;
        }
        case EDIT_OP_JSON_STRING: {
            const char *value = NULL;
            if (!edit_op_json_read_required_string(obj, field->key, &value)) {
                return NMO_ERR_INVALID_FORMAT;
            }
            memcpy(ptr, &value, sizeof(value));
            return NMO_OK;
        }
        case EDIT_OP_JSON_OPT_STRING: {
            yyjson_val *value = yyjson_obj_get(obj, field->key);
            if (value == NULL) {
                return NMO_OK;
            }
            if (!yyjson_is_str(value) || yyjson_get_str(value)[0] == '\0') {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                                 "Invalid %s", field->key);
            }
            const char *text = yyjson_get_str(value);
            memcpy(ptr, &text, sizeof(text));
            return NMO_OK;
        }
        case EDIT_OP_JSON_GUID:
        case EDIT_OP_JSON_ENUM:
        case EDIT_OP_JSON_OPT_ENUM: {
            const char *text = NULL;
            if (field->type == EDIT_OP_JSON_OPT_ENUM) {
                yyjson_val *value = yyjson_obj_get(obj, field->key);
                if (value == NULL) {
                    return NMO_OK;
                }
                text = yyjson_get_str(value);
            } else if (!edit_op_json_read_required_string(obj, field->key, &text)) {
                return NMO_ERR_INVALID_FORMAT;
            }
            if (field->type == EDIT_OP_JSON_GUID) {
                nmo_guid_t value = nmo_guid_parse(text);
                if (!nmo_guid_is_null(value)) {
                    memcpy(ptr, &value, sizeof(value));
                    return NMO_OK;
                }
            } else {
                for (const edit_op_json_enum_name_t *entry = field->names;
                     text != NULL && entry->name != NULL; ++entry) {
                    if (strcmp(entry->name, text) == 0) {
                        memcpy(ptr, &entry->value, sizeof(entry->value));
                        return NMO_OK;
                    }
                }
            }
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Invalid %s", field->key);
        }
        case EDIT_OP_JSON_OPT_GUID: {
            yyjson_val *value = yyjson_obj_get(obj, field->key);
            if (value == NULL) {
                return NMO_OK;
            }
            nmo_guid_t guid =
                yyjson_is_str(value) ? nmo_guid_parse(yyjson_get_str(value))
                                     : NMO_GUID_NULL;
            if (nmo_guid_is_null(guid)) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                                 "Invalid %s", field->key);
            }
            memcpy(ptr, &guid, sizeof(guid));
            return NMO_OK;
        }
        case EDIT_OP_JSON_REF:
        case EDIT_OP_JSON_OPT_REF:
            return edit_op_json_read_ref(obj, field, op->kind, ptr, aux);
        case EDIT_OP_JSON_HEX: {
            const char *hex = NULL;
            uint8_t *bytes = NULL;
            size_t count = 0u;
            if (!edit_op_json_read_required_string(obj, field->key, &hex)) {
                return NMO_ERR_INVALID_FORMAT;
            }
            NMO_RETURN_IF_ERROR(parse_hex_bytes(hex, &bytes, &count));
            memcpy(ptr, &bytes, sizeof(bytes));
            memcpy(aux, &count, sizeof(count));
            return NMO_OK;
        }
        case EDIT_OP_JSON_ID_ARRAY: {
            nmo_object_id_t *ids = NULL;
            size_t count = 0u;
            NMO_RETURN_IF_ERROR(
                parse_id_array(yyjson_obj_get(obj, field->key), &ids, &count));
            memcpy(ptr, &ids, sizeof(ids));
            memcpy(aux, &count, sizeof(count));
            return NMO_OK;
        }
        case EDIT_OP_JSON_FOLD_MAPS: {
            nmo_behavior_fold_map_t *maps = NULL;
            size_t count = 0u;
            NMO_RETURN_IF_ERROR(edit_op_json_parse_fold_maps(
                yyjson_obj_get(obj, field->key),
                (nmo_behavior_fold_map_kind_t)field->map_kind, &maps, &count));
            memcpy(ptr, &maps, sizeof(maps));
            memcpy(aux, &count, sizeof(count));
            return NMO_OK;
        }
        case EDIT_OP_JSON_MANAGER_ENTRY: {
            nmo_manager_entry_options_t options =
                nmo_manager_entry_options_default();
            yyjson_val *value = yyjson_obj_get(obj, field->key);
            if (value != NULL &&
                !edit_op_json_parse_manager_entry(value, &options)) {
                return NMO_ERR_INVALID_FORMAT;
            }
            memcpy(ptr, &options, sizeof(options));
            return NMO_OK;
        }
    }
    return NMO_ERR_INVALID_FORMAT;
}

static void edit_op_json_release_fields(const edit_op_json_codec_t *codec,
                                        nmo_edit_op_t *op)
{
    for (size_t i = 0u; i < codec->field_count; ++i) {
        const edit_op_json_field_t *field = &codec->fields[i];
        if (field->type == EDIT_OP_JSON_HEX ||
            field->type == EDIT_OP_JSON_ID_ARRAY ||
            field->type == EDIT_OP_JSON_FOLD_MAPS) {
            void *allocation = NULL;
            memcpy(&allocation, (unsigned char *)op + field->offset,
                   sizeof(allocation));
            free(allocation);
        }
    }
}

static bool edit_op_json_field_has_key(const edit_op_json_field_t *field,
                                       const char *name)
{
    return strcmp(name, field->key) == 0 ||
           (field->operation_key != NULL &&
            strcmp(name, field->operation_key) == 0) ||
           (field->handle_key != NULL && strcmp(name, field->handle_key) == 0);
}

static void edit_op_json_mark_present(yyjson_val *op_obj,
                                      const edit_op_json_field_t *field,
                                      nmo_edit_op_t *op)
{
    if (field->presence_offset == 0u) {
        return;
    }
    bool present = yyjson_obj_get(op_obj, field->key) != NULL ||
                   (field->operation_key != NULL &&
                    yyjson_obj_get(op_obj, field->operation_key) != NULL) ||
                   (field->handle_key != NULL &&
                    yyjson_obj_get(op_obj, field->handle_key) != NULL);
    if (!present) {
        return;
    }
    unsigned char *ptr = (unsigned char *)op + field->presence_offset;
    if (field->presence_mask != 0u) {
        uint32_t flags = 0u;
        memcpy(&flags, ptr, sizeof(flags));
        flags |= field->presence_mask;
        memcpy(ptr, &flags, sizeof(flags));
    } else {
        memcpy(ptr, &present, sizeof(present));
    }
}

static nmo_status_t parse_codec_op(yyjson_val *op_obj,
                                   const edit_op_json_codec_t *codec,
                                   nmo_edit_plan_t *plan)
{
    size_t idx = 0u;
    size_t max = 0u;
    yyjson_val *key = NULL;
    yyjson_val *val = NULL;
    yyjson_obj_foreach(op_obj, idx, max, key, val) {
        (void)val;
        const char *name = yyjson_get_str(key);
        bool allowed = name != NULL && strcmp(name, "op") == 0;
        for (size_t i = 0u; !allowed && name != NULL && i < codec->field_count;
             ++i) {
            allowed = edit_op_json_field_has_key(&codec->fields[i], name);
        }
        if (!allowed) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Unknown field '%s' in %s operation",
                             name != NULL ? name : "(null)",
                             nmo_edit_op_kind_name(codec->kind));
        }
    }

    nmo_edit_op_t op;
    memset(&op, 0, sizeof(op));
    op.kind = codec->kind;
    nmo_status_t st = NMO_OK;
    for (size_t i = 0u; st == NMO_OK && i < codec->field_count; ++i) {
        edit_op_json_mark_present(op_obj, &codec->fields[i], &op);
        st = edit_op_json_read_field(op_obj, &codec->fields[i], &op);
    }
    if (st == NMO_OK) {
        st = codec->build(plan, &op);
    }
    edit_op_json_release_fields(codec, &op);
    return st;
}

static nmo_status_t parse_operations_array(yyjson_val *ops,
                                           nmo_edit_plan_t *plan)
{
    yyjson_val *op_obj = NULL;
    yyjson_arr_iter iter;
    yyjson_arr_iter_init(ops, &iter);
    while ((op_obj = yyjson_arr_iter_next(&iter)) != NULL) {
        nmo_status_t st = NMO_OK;
        size_t op_index = nmo_edit_plan_count(plan);
        if (!yyjson_is_obj(op_obj)) {
            return NMO_ERR_INVALID_FORMAT;
        }
        const char *op_name = NULL;
        if (!edit_op_json_read_required_string(op_obj, "op", &op_name)) {
            return NMO_ERR_INVALID_FORMAT;
        }
        nmo_edit_op_kind_t kind = (nmo_edit_op_kind_t)0;
        st = nmo_edit_op_kind_parse(op_name, &kind);
        if (st != NMO_OK) {
            return st;
        }
        const edit_op_json_codec_t *codec = edit_op_json_codec_find(kind);
        st = codec != NULL ? parse_codec_op(op_obj, codec, plan)
                           : NMO_ERR_NOT_SUPPORTED;
        if (st != NMO_OK) {
            return st;
        }
        const nmo_edit_op_t *op = nmo_edit_plan_get(plan, op_index);
        st = validate_parsed_op_refs(op, op_index);
        if (st != NMO_OK) {
            return st;
        }
    }
    return NMO_OK;
}

nmo_status_t nmo_edit_plan_json_read(
    const char *json,
    size_t json_len,
    nmo_edit_plan_t **out_plan)
{
    if (json == NULL || out_plan == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_plan = NULL;

    yyjson_doc *doc = nmo_json_read_lossless(json, json_len);
    if (doc == NULL) {
        return NMO_ERR_INVALID_FORMAT;
    }
    yyjson_val *root = yyjson_doc_get_root(doc);
    if (root == NULL || !yyjson_is_obj(root)) {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Edit plan root must be an object");
    }
    yyjson_val *version = yyjson_obj_get(root, "version");
    yyjson_val *ops = yyjson_obj_get(root, "operations");
    if (version == NULL || !yyjson_is_uint(version) ||
        yyjson_get_uint(version) != 2u) {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Current edit plan version 2 is required");
    }
    if (ops == NULL || !yyjson_is_arr(ops) ||
        yyjson_arr_size(ops) == 0u) {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Edit plan operations must be a non-empty array");
    }
    static const char *const root_allowed[] = {
        "version", "operations", "probe_selector_analysis",
    };
    nmo_status_t st = edit_op_json_reject_unknown_fields(
        root, "edit plan root", root_allowed,
        sizeof(root_allowed) / sizeof(root_allowed[0]));
    if (st != NMO_OK) {
        yyjson_doc_free(doc);
        return st;
    }

    nmo_edit_plan_t *plan = NULL;
    st = nmo_edit_plan_create(&plan);
    if (st == NMO_OK) {
        st = parse_operations_array(ops, plan);
    }
    yyjson_val *analysis_val = yyjson_obj_get(root, "probe_selector_analysis");
    if (st == NMO_OK && analysis_val != NULL) {
        nmo_probe_selector_result_t analysis;
        nmo_probe_selector_result_init(&analysis);
        st = edit_op_json_parse_probe_analysis(analysis_val, &analysis);
        if (st == NMO_OK) {
            st = nmo_edit_plan_set_probe_selector_analysis(plan, &analysis);
        }
        nmo_probe_analysis_dispose(&analysis);
    }
    yyjson_doc_free(doc);
    if (st != NMO_OK) {
        nmo_edit_plan_destroy(plan);
        return st;
    }
    *out_plan = plan;
    return NMO_OK;
}

nmo_status_t nmo_edit_plan_manifest_json_read(
    const char *json,
    size_t json_len,
    nmo_edit_plan_manifest_t *out_manifest)
{
    if (json == NULL || out_manifest == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    memset(out_manifest, 0, sizeof(*out_manifest));

    yyjson_doc *doc = nmo_json_read_lossless(json, json_len);
    if (doc == NULL) {
        return NMO_ERR_INVALID_FORMAT;
    }
    yyjson_val *root = yyjson_doc_get_root(doc);
    if (root == NULL || !yyjson_is_obj(root)) {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Edit plan manifest root must be an object");
    }
    yyjson_val *version = yyjson_obj_get(root, "version");
    yyjson_val *input = yyjson_obj_get(root, "input");
    yyjson_val *output = yyjson_obj_get(root, "output");
    yyjson_val *ops = yyjson_obj_get(root, "operations");
    if (version == NULL || !yyjson_is_uint(version) ||
        yyjson_get_uint(version) != 2u) {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Current edit plan manifest version 2 is required");
    }
    if (input == NULL || !yyjson_is_str(input) ||
        yyjson_get_str(input)[0] == '\0') {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Edit plan manifest requires input");
    }
    if (output == NULL || !yyjson_is_str(output) ||
        yyjson_get_str(output)[0] == '\0') {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Edit plan manifest requires output");
    }
    if (ops == NULL || !yyjson_is_arr(ops) ||
        yyjson_arr_size(ops) == 0u) {
        yyjson_doc_free(doc);
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Edit plan manifest operations must be a non-empty array");
    }
    static const char *const root_allowed[] = {
        "version", "input", "output", "operations",
        "probe_selector_analysis",
        /* where the objects the operations name sit in the input; the CLI
           checks them before applying (nmo-cli's cli/nmo_patch_anchor.c) */
        "anchors",
    };
    nmo_status_t st = edit_op_json_reject_unknown_fields(
        root, "edit plan manifest root", root_allowed,
        sizeof(root_allowed) / sizeof(root_allowed[0]));
    if (st != NMO_OK) {
        yyjson_doc_free(doc);
        return st;
    }

    nmo_edit_plan_t *plan = NULL;
    st = nmo_edit_plan_create(&plan);
    if (st != NMO_OK) {
        yyjson_doc_free(doc);
        return st;
    }

    st = parse_operations_array(ops, plan);
    yyjson_val *analysis_val = yyjson_obj_get(root, "probe_selector_analysis");
    if (st == NMO_OK && analysis_val != NULL) {
        nmo_probe_selector_result_t analysis;
        nmo_probe_selector_result_init(&analysis);
        st = edit_op_json_parse_probe_analysis(analysis_val, &analysis);
        if (st == NMO_OK) {
            st = nmo_edit_plan_set_probe_selector_analysis(plan, &analysis);
        }
        nmo_probe_analysis_dispose(&analysis);
    }

    if (st == NMO_OK) {
        out_manifest->input_path = dup_string(yyjson_get_str(input));
        out_manifest->output_path = dup_string(yyjson_get_str(output));
        if (out_manifest->input_path == NULL ||
            out_manifest->output_path == NULL) {
            st = NMO_ERR_NOMEM;
        } else {
            out_manifest->plan = plan;
            plan = NULL;
        }
    }

    nmo_edit_plan_destroy(plan);
    yyjson_doc_free(doc);
    if (st != NMO_OK) {
        nmo_edit_plan_manifest_dispose(out_manifest);
    }
    return st;
}

nmo_status_t nmo_edit_plan_manifest_json_read_file(
    const char *path,
    nmo_edit_plan_manifest_t *out_manifest)
{
    FILE *fp = NULL;
    long size = 0;
    char *json = NULL;
    size_t bytes_read = 0u;
    nmo_status_t st = NMO_OK;

    if (path == NULL || out_manifest == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    memset(out_manifest, 0, sizeof(*out_manifest));

    fp = nmo_platform_fopen(path, "rb");
    if (fp == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_CANT_OPEN_FILE, NMO_SEVERITY_ERROR,
                         "Failed to open edit plan manifest file: %s", path);
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        NMO_RETURN_ERROR(NMO_ERR_CANT_READ_FILE, NMO_SEVERITY_ERROR,
                         "Failed to seek edit plan manifest file: %s", path);
    }
    size = ftell(fp);
    if (size < 0) {
        fclose(fp);
        NMO_RETURN_ERROR(NMO_ERR_CANT_READ_FILE, NMO_SEVERITY_ERROR,
                         "Failed to size edit plan manifest file: %s", path);
    }
    rewind(fp);

    json = (char *)malloc((size_t)size + 1u);
    if (json == NULL) {
        fclose(fp);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "Failed to allocate edit plan manifest buffer");
    }
    bytes_read = fread(json, 1u, (size_t)size, fp);
    fclose(fp);
    if (bytes_read != (size_t)size) {
        free(json);
        NMO_RETURN_ERROR(NMO_ERR_CANT_READ_FILE, NMO_SEVERITY_ERROR,
                         "Failed to read edit plan manifest file: %s", path);
    }
    json[bytes_read] = '\0';

    st = nmo_edit_plan_manifest_json_read(json, bytes_read, out_manifest);
    free(json);
    return st;
}

void nmo_edit_plan_manifest_dispose(nmo_edit_plan_manifest_t *manifest)
{
    if (manifest == NULL) {
        return;
    }
    free(manifest->input_path);
    free(manifest->output_path);
    nmo_edit_plan_destroy(manifest->plan);
    memset(manifest, 0, sizeof(*manifest));
}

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
