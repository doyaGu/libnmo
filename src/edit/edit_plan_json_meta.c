#include "edit_plan_json_internal.h"

#include "core/nmo_guid.h"
#include "object/nmo_manager_guids.h"
#include "../export/export_json_util_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void edit_op_json_add_str_safe(yyjson_mut_doc *doc,
                               yyjson_mut_val *obj,
                               const char *key,
                               const char *value)
{
    yyjson_mut_val *text =
        value != NULL ? nmo_json_make_text_lossless(doc, value) : NULL;
    if (text != NULL) {
        yyjson_mut_obj_add_val(doc, obj, key, text);
    }
}

void edit_op_json_add_guid(yyjson_mut_doc *doc,
                           yyjson_mut_val *obj,
                           const char *key,
                           nmo_guid_t guid)
{
    char guid_text[32];
    if (nmo_guid_format(guid, guid_text, sizeof(guid_text)) > 0) {
        yyjson_mut_obj_add_strcpy(doc, obj, key, guid_text);
    }
}

void edit_op_json_add_optional_id(yyjson_mut_doc *doc,
                                  yyjson_mut_val *obj,
                                  const char *key,
                                  nmo_object_id_t id)
{
    if (id != 0u) {
        yyjson_mut_obj_add_uint(doc, obj, key, (uint64_t)id);
    }
}

static bool json_key_allowed(const char *key,
                             const char *const *allowed,
                             size_t allowed_count)
{
    if (key == NULL || allowed == NULL) {
        return false;
    }
    for (size_t i = 0u; i < allowed_count; ++i) {
        if (strcmp(key, allowed[i]) == 0) {
            return true;
        }
    }
    return false;
}

nmo_status_t edit_op_json_reject_unknown_fields(yyjson_val *obj,
                                                const char *where,
                                                const char *const *allowed,
                                                size_t allowed_count)
{
    size_t idx = 0u;
    size_t max = 0u;
    yyjson_val *key = NULL;
    yyjson_val *val = NULL;
    yyjson_obj_foreach(obj, idx, max, key, val) {
        (void)val;
        const char *name = yyjson_get_str(key);
        if (!json_key_allowed(name, allowed, allowed_count)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Unknown field '%s' in %s",
                             name != NULL ? name : "(null)", where);
        }
    }
    NMO_RETURN_OK();
}

bool edit_op_json_read_required_u32(yyjson_val *obj,
                                    const char *key,
                                    uint32_t *out_value,
                                    bool allow_zero)
{
    yyjson_val *value = yyjson_obj_get(obj, key);
    if (value == NULL || !yyjson_is_uint(value) ||
        yyjson_get_uint(value) > UINT32_MAX) {
        nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                            __FILE__, __LINE__, "Missing or invalid %s", key);
        return false;
    }
    if (!allow_zero && yyjson_get_uint(value) == 0u) {
        nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                            __FILE__, __LINE__, "Missing or invalid %s", key);
        return false;
    }
    *out_value = (uint32_t)yyjson_get_uint(value);
    return true;
}

bool edit_op_json_read_optional_u32(yyjson_val *obj,
                                    const char *key,
                                    uint32_t *out_value)
{
    yyjson_val *value = yyjson_obj_get(obj, key);
    if (value == NULL) {
        return true;
    }
    if (!yyjson_is_uint(value) || yyjson_get_uint(value) > UINT32_MAX) {
        nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                            __FILE__, __LINE__, "Invalid %s", key);
        return false;
    }
    *out_value = (uint32_t)yyjson_get_uint(value);
    return true;
}

bool edit_op_json_read_optional_bool(yyjson_val *obj,
                                     const char *key,
                                     bool default_value,
                                     bool *out_value)
{
    yyjson_val *value = yyjson_obj_get(obj, key);
    if (value == NULL) {
        *out_value = default_value;
        return true;
    }
    if (!yyjson_is_bool(value)) {
        nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                            __FILE__, __LINE__, "Invalid %s", key);
        return false;
    }
    *out_value = yyjson_get_bool(value);
    return true;
}

bool edit_op_json_read_required_string(yyjson_val *obj,
                                       const char *key,
                                       const char **out_value)
{
    yyjson_val *value = yyjson_obj_get(obj, key);
    if (value == NULL || !yyjson_is_str(value) ||
        yyjson_get_str(value)[0] == '\0') {
        nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                            __FILE__, __LINE__, "Missing or invalid %s", key);
        return false;
    }
    *out_value = yyjson_get_str(value);
    return true;
}

static bool read_optional_string(yyjson_val *obj,
                                 const char *key,
                                 const char **out_value)
{
    yyjson_val *value = yyjson_obj_get(obj, key);
    if (value == NULL) {
        *out_value = NULL;
        return true;
    }
    if (!yyjson_is_str(value)) {
        nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                            __FILE__, __LINE__, "Invalid %s", key);
        return false;
    }
    *out_value = yyjson_get_str(value);
    return true;
}

static bool read_optional_guid(yyjson_val *obj,
                               const char *key,
                               nmo_guid_t *out_guid)
{
    const char *text = NULL;
    if (!read_optional_string(obj, key, &text)) {
        return false;
    }
    if (text == NULL) {
        *out_guid = NMO_GUID_NULL;
        return true;
    }
    *out_guid = nmo_guid_parse(text);
    if (nmo_guid_is_null(*out_guid)) {
        nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                            __FILE__, __LINE__, "Invalid %s", key);
        return false;
    }
    return true;
}

static bool read_optional_double(yyjson_val *obj,
                                 const char *key,
                                 double *out_value)
{
    yyjson_val *value = yyjson_obj_get(obj, key);
    if (value == NULL) {
        *out_value = 0.0;
        return true;
    }
    if (!yyjson_is_num(value)) {
        nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                            __FILE__, __LINE__, "Invalid %s", key);
        return false;
    }
    *out_value = yyjson_is_real(value)
                     ? yyjson_get_real(value)
                     : (double)yyjson_get_uint(value);
    return true;
}

static const char *manager_entry_policy_string(
    nmo_manager_entry_policy_t policy)
{
    return policy == NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING
               ? "create_missing"
               : "require_existing";
}

static const char *manager_entry_schema_string(
    nmo_manager_entry_schema_t schema)
{
    switch (schema) {
        case NMO_MANAGER_ENTRY_SCHEMA_MESSAGE:
            return "message";
        case NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE:
            return "attribute";
        case NMO_MANAGER_ENTRY_SCHEMA_AUTO:
        default:
            return "auto";
    }
}

static bool parse_manager_entry_policy_value(
    yyjson_val *policy_val,
    nmo_manager_entry_policy_t *out_policy)
{
    if (policy_val == NULL || out_policy == NULL || !yyjson_is_str(policy_val)) {
        nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                            __FILE__, __LINE__, "Invalid manager_entry.policy");
        return false;
    }
    const char *policy_text = yyjson_get_str(policy_val);
    if (strcmp(policy_text, "require_existing") == 0) {
        *out_policy = NMO_MANAGER_ENTRY_POLICY_REQUIRE_EXISTING;
        return true;
    }
    if (strcmp(policy_text, "create_missing") == 0) {
        *out_policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING;
        return true;
    }
    nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                        __FILE__, __LINE__, "Invalid manager_entry.policy");
    return false;
}

static bool parse_manager_entry_schema_value(
    yyjson_val *schema_val,
    nmo_manager_entry_schema_t *out_schema)
{
    if (schema_val == NULL || out_schema == NULL || !yyjson_is_str(schema_val)) {
        nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                            __FILE__, __LINE__, "Invalid manager_entry.schema");
        return false;
    }
    const char *schema_text = yyjson_get_str(schema_val);
    if (strcmp(schema_text, "auto") == 0) {
        *out_schema = NMO_MANAGER_ENTRY_SCHEMA_AUTO;
        return true;
    }
    if (strcmp(schema_text, "message") == 0) {
        *out_schema = NMO_MANAGER_ENTRY_SCHEMA_MESSAGE;
        return true;
    }
    if (strcmp(schema_text, "attribute") == 0) {
        *out_schema = NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE;
        return true;
    }
    nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                        __FILE__, __LINE__, "Invalid manager_entry.schema");
    return false;
}

static bool parse_manager_entry_create_options_value(
    yyjson_val *create_val,
    nmo_manager_entry_create_options_t *out_create)
{
    static const char *const allowed[] = {
        "attribute_type_guid", "category", "compatible_class_id", "flags",
    };
    if (create_val == NULL || out_create == NULL || !yyjson_is_obj(create_val)) {
        nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                            __FILE__, __LINE__, "Invalid manager_entry.create");
        return false;
    }
    if (edit_op_json_reject_unknown_fields(
            create_val, "manager_entry.create", allowed,
            sizeof(allowed) / sizeof(allowed[0])) != NMO_OK) {
        return false;
    }
    out_create->enabled = true;

    yyjson_val *type_val = yyjson_obj_get(create_val, "attribute_type_guid");
    if (type_val != NULL) {
        if (!yyjson_is_str(type_val)) {
            nmo_last_error_setf(
                NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, __FILE__, __LINE__,
                "Invalid manager_entry.create.attribute_type_guid");
            return false;
        }
        out_create->attribute_type_guid =
            nmo_guid_parse(yyjson_get_str(type_val));
        if (nmo_guid_is_null(out_create->attribute_type_guid)) {
            nmo_last_error_setf(
                NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, __FILE__, __LINE__,
                "Invalid manager_entry.create.attribute_type_guid");
            return false;
        }
    }

    yyjson_val *category_val = yyjson_obj_get(create_val, "category");
    if (category_val != NULL) {
        if (!yyjson_is_str(category_val)) {
            nmo_last_error_setf(
                NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, __FILE__, __LINE__,
                "Invalid manager_entry.create.category");
            return false;
        }
        out_create->category = yyjson_get_str(category_val);
    }

    yyjson_val *class_val = yyjson_obj_get(create_val, "compatible_class_id");
    if (class_val != NULL) {
        if (!yyjson_is_uint(class_val)) {
            nmo_last_error_setf(
                NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, __FILE__, __LINE__,
                "Invalid manager_entry.create.compatible_class_id");
            return false;
        }
        out_create->has_compatible_class_id = true;
        out_create->compatible_class_id = (uint32_t)yyjson_get_uint(class_val);
    }

    yyjson_val *flags_val = yyjson_obj_get(create_val, "flags");
    if (flags_val != NULL) {
        if (!yyjson_is_uint(flags_val)) {
            nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                                __FILE__, __LINE__,
                                "Invalid manager_entry.create.flags");
            return false;
        }
        out_create->has_flags = true;
        out_create->flags = (uint32_t)yyjson_get_uint(flags_val);
    }
    return true;
}

bool edit_op_json_parse_manager_entry(
    yyjson_val *entry_val,
    nmo_manager_entry_options_t *out_options)
{
    static const char *const allowed[] = {
        "policy", "schema", "manager_guid", "key", "create",
    };
    if (entry_val == NULL || out_options == NULL || !yyjson_is_obj(entry_val)) {
        nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                            __FILE__, __LINE__, "Invalid manager_entry");
        return false;
    }

    *out_options = nmo_manager_entry_options_default();
    if (edit_op_json_reject_unknown_fields(
            entry_val, "manager_entry", allowed,
            sizeof(allowed) / sizeof(allowed[0])) != NMO_OK) {
        return false;
    }
    yyjson_val *policy_val = yyjson_obj_get(entry_val, "policy");
    if (policy_val != NULL &&
        !parse_manager_entry_policy_value(policy_val, &out_options->policy)) {
        return false;
    }
    yyjson_val *schema_val = yyjson_obj_get(entry_val, "schema");
    if (schema_val != NULL &&
        !parse_manager_entry_schema_value(schema_val, &out_options->schema)) {
        return false;
    }
    yyjson_val *guid_val = yyjson_obj_get(entry_val, "manager_guid");
    if (guid_val != NULL) {
        if (!yyjson_is_str(guid_val)) {
            nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                                __FILE__, __LINE__,
                                "Invalid manager_entry.manager_guid");
            return false;
        }
        out_options->manager_guid = nmo_guid_parse(yyjson_get_str(guid_val));
        if (nmo_guid_is_null(out_options->manager_guid)) {
            nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                                __FILE__, __LINE__,
                                "Invalid manager_entry.manager_guid");
            return false;
        }
    } else if (out_options->schema == NMO_MANAGER_ENTRY_SCHEMA_MESSAGE) {
        out_options->manager_guid = NMO_MANAGER_GUID_MESSAGE;
    } else if (out_options->schema == NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE) {
        out_options->manager_guid = NMO_MANAGER_GUID_ATTRIBUTE;
    }
    yyjson_val *key_val = yyjson_obj_get(entry_val, "key");
    if (key_val != NULL) {
        if (!yyjson_is_str(key_val)) {
            nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                                __FILE__, __LINE__, "Invalid manager_entry.key");
            return false;
        }
        out_options->key = yyjson_get_str(key_val);
    }
    yyjson_val *create_val = yyjson_obj_get(entry_val, "create");
    if (create_val != NULL &&
        !parse_manager_entry_create_options_value(create_val,
                                                  &out_options->create)) {
        return false;
    }
    return true;
}

void edit_op_json_add_manager_entry(yyjson_mut_doc *doc,
                                    yyjson_mut_val *obj,
                                    const nmo_manager_entry_options_t *options)
{
    if (doc == NULL || obj == NULL || options == NULL) {
        return;
    }
    yyjson_mut_val *entry = yyjson_mut_obj(doc);
    if (entry == NULL) {
        return;
    }
    yyjson_mut_obj_add_str(doc, entry, "policy",
                           manager_entry_policy_string(options->policy));
    yyjson_mut_obj_add_str(doc, entry, "schema",
                           manager_entry_schema_string(options->schema));
    nmo_guid_t manager_guid = options->manager_guid;
    if (nmo_guid_is_null(manager_guid) &&
        options->schema == NMO_MANAGER_ENTRY_SCHEMA_MESSAGE) {
        manager_guid = NMO_MANAGER_GUID_MESSAGE;
    } else if (nmo_guid_is_null(manager_guid) &&
               options->schema == NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE) {
        manager_guid = NMO_MANAGER_GUID_ATTRIBUTE;
    }
    if (!nmo_guid_is_null(manager_guid)) {
        edit_op_json_add_guid(doc, entry, "manager_guid", manager_guid);
    }
    edit_op_json_add_str_safe(doc, entry, "key", options->key);
    if (options->create.enabled) {
        yyjson_mut_val *create = yyjson_mut_obj(doc);
        if (create != NULL) {
            if (!nmo_guid_is_null(options->create.attribute_type_guid)) {
                edit_op_json_add_guid(doc, create, "attribute_type_guid",
                                      options->create.attribute_type_guid);
            }
            edit_op_json_add_str_safe(doc, create, "category",
                                      options->create.category);
            if (options->create.has_compatible_class_id) {
                yyjson_mut_obj_add_uint(
                    doc, create, "compatible_class_id",
                    (uint64_t)options->create.compatible_class_id);
            }
            if (options->create.has_flags) {
                yyjson_mut_obj_add_uint(
                    doc, create, "flags", (uint64_t)options->create.flags);
            }
            yyjson_mut_obj_add_val(doc, entry, "create", create);
        }
    }
    yyjson_mut_obj_add_val(doc, obj, "manager_entry", entry);
}

yyjson_mut_val *edit_op_json_fold_maps_to_json(
    yyjson_mut_doc *doc,
    const nmo_behavior_fold_map_t *maps,
    size_t count)
{
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    if (arr == NULL) {
        return NULL;
    }
    for (size_t i = 0u; maps != NULL && i < count; ++i) {
        yyjson_mut_val *item = yyjson_mut_obj(doc);
        if (item == NULL) {
            return arr;
        }
        yyjson_mut_obj_add_uint(doc, item, "old_index",
                                (uint64_t)maps[i].old_index);
        yyjson_mut_obj_add_uint(doc, item, "new_index",
                                (uint64_t)maps[i].new_index);
        edit_op_json_add_optional_id(doc, item, "old_id", maps[i].old_id);
        edit_op_json_add_optional_id(doc, item, "new_id", maps[i].new_id);
        edit_op_json_add_str_safe(doc, item, "label", maps[i].label);
        yyjson_mut_arr_add_val(arr, item);
    }
    return arr;
}

nmo_status_t edit_op_json_parse_fold_maps(
    yyjson_val *arr,
    nmo_behavior_fold_map_kind_t kind,
    nmo_behavior_fold_map_t **out_maps,
    size_t *out_count)
{
    *out_maps = NULL;
    *out_count = 0u;
    if (arr == NULL) {
        return NMO_OK;
    }
    if (!yyjson_is_arr(arr)) {
        return NMO_ERR_INVALID_FORMAT;
    }
    size_t count = yyjson_arr_size(arr);
    if (count == 0u) {
        return NMO_OK;
    }
    nmo_behavior_fold_map_t *maps =
        (nmo_behavior_fold_map_t *)calloc(count, sizeof(*maps));
    if (maps == NULL) {
        return NMO_ERR_NOMEM;
    }
    size_t idx = 0u;
    size_t max = 0u;
    yyjson_val *item = NULL;
    yyjson_arr_foreach(arr, idx, max, item) {
        static const char *const allowed[] = {
            "old_index", "new_index", "old_id", "new_id",
            "old_io_id", "new_io_id",
            "old_parameter_id", "new_parameter_id", "label",
        };
        uint32_t old_index = 0u;
        uint32_t new_index = 0u;
        uint32_t old_id = 0u;
        uint32_t new_id = 0u;
        if (!yyjson_is_obj(item) ||
            edit_op_json_reject_unknown_fields(
                item, "fold map", allowed,
                sizeof(allowed) / sizeof(allowed[0])) != NMO_OK ||
            !edit_op_json_read_required_u32(item, "old_index", &old_index, true) ||
            !edit_op_json_read_required_u32(item, "new_index", &new_index, true)) {
            free(maps);
            return NMO_ERR_INVALID_FORMAT;
        }
        const char *old_id_key =
            yyjson_obj_get(item, "old_id") != NULL ? "old_id" :
            (kind == NMO_BEHAVIOR_FOLD_MAP_PARAMETER
                 ? "old_parameter_id"
                 : "old_io_id");
        const char *new_id_key =
            yyjson_obj_get(item, "new_id") != NULL ? "new_id" :
            (kind == NMO_BEHAVIOR_FOLD_MAP_PARAMETER
                 ? "new_parameter_id"
                 : "new_io_id");
        if (!edit_op_json_read_optional_u32(item, old_id_key, &old_id) ||
            !edit_op_json_read_optional_u32(item, new_id_key, &new_id)) {
            free(maps);
            return NMO_ERR_INVALID_FORMAT;
        }
        maps[idx].kind = kind;
        maps[idx].old_index = old_index;
        maps[idx].new_index = new_index;
        maps[idx].old_id = old_id;
        maps[idx].new_id = new_id;
        yyjson_val *label_val = yyjson_obj_get(item, "label");
        maps[idx].label =
            label_val != NULL && yyjson_is_str(label_val)
                ? yyjson_get_str(label_val)
                : NULL;
    }
    *out_maps = maps;
    *out_count = count;
    return NMO_OK;
}

static yyjson_mut_val *probe_candidate_to_json(
    yyjson_mut_doc *doc,
    const nmo_probe_selector_candidate_t *candidate)
{
    yyjson_mut_val *obj = yyjson_mut_obj(doc);
    if (obj == NULL || candidate == NULL) {
        return obj;
    }
    edit_op_json_add_optional_id(doc, obj, "node_id", candidate->node_id);
    edit_op_json_add_optional_id(doc, obj, "parent_id", candidate->parent_id);
    edit_op_json_add_optional_id(doc, obj, "boundary_behavior_id",
                                 candidate->boundary_behavior_id);
    edit_op_json_add_optional_id(doc, obj, "link_id", candidate->link_id);
    edit_op_json_add_optional_id(doc, obj, "operation_id", candidate->operation_id);
    edit_op_json_add_optional_id(doc, obj, "from_io_id", candidate->from_io_id);
    edit_op_json_add_optional_id(doc, obj, "to_io_id", candidate->to_io_id);
    if (candidate->has_delay) {
        yyjson_mut_obj_add_uint(doc, obj, "delay",
                                (uint64_t)candidate->delay);
    }
    edit_op_json_add_optional_id(doc, obj, "source_parameter_id",
                                 candidate->source_parameter_id);
    edit_op_json_add_optional_id(doc, obj, "value_parameter_id",
                                 candidate->value_parameter_id);
    edit_op_json_add_optional_id(doc, obj, "dataarray_id", candidate->dataarray_id);
    if (!nmo_guid_is_null(candidate->column_type_guid)) {
        edit_op_json_add_guid(doc, obj, "column_type_guid",
                              candidate->column_type_guid);
    }
    if (candidate->confidence != 0.0) {
        yyjson_mut_obj_add_real(doc, obj, "confidence",
                                candidate->confidence);
    }
    if (!nmo_guid_is_null(candidate->bb_guid)) {
        edit_op_json_add_guid(doc, obj, "bb_guid", candidate->bb_guid);
    }
    edit_op_json_add_str_safe(doc, obj, "proto_name", candidate->proto_name);
    const char *role_name = nmo_probe_candidate_role_name(candidate->role);
    if (role_name[0] != '\0') {
        yyjson_mut_obj_add_str(doc, obj, "role", role_name);
    }
    edit_op_json_add_str_safe(doc, obj, "rejection_code", candidate->rejection_code);
    return obj;
}

static yyjson_mut_val *probe_safe_insertion_to_json(
    yyjson_mut_doc *doc,
    const nmo_probe_safe_insertion_t *safe)
{
    yyjson_mut_val *obj = yyjson_mut_obj(doc);
    if (obj == NULL || safe == NULL) {
        return obj;
    }
    yyjson_mut_obj_add_bool(doc, obj, "selected", safe->selected);
    edit_op_json_add_optional_id(doc, obj, "selected_node_id",
                                 safe->selected_node_id);
    edit_op_json_add_optional_id(doc, obj, "selected_link_id",
                                 safe->selected_link_id);
    edit_op_json_add_optional_id(doc, obj, "selected_operation_id",
                                 safe->selected_operation_id);
    edit_op_json_add_optional_id(doc, obj, "remove_link_id", safe->remove_link_id);
    edit_op_json_add_optional_id(doc, obj, "insert_from_io_id",
                                 safe->insert_from_io_id);
    edit_op_json_add_optional_id(doc, obj, "insert_to_io_id",
                                 safe->insert_to_io_id);
    if (safe->has_preserved_delay) {
        yyjson_mut_obj_add_uint(doc, obj, "preserved_delay",
                                (uint64_t)safe->preserved_delay);
    }
    return obj;
}

yyjson_mut_val *edit_op_json_probe_analysis_to_json(
    yyjson_mut_doc *doc,
    const nmo_probe_selector_result_t *analysis)
{
    yyjson_mut_val *obj = yyjson_mut_obj(doc);
    if (obj == NULL || analysis == NULL) {
        return obj;
    }
    yyjson_mut_obj_add_str(doc, obj, "mode",
                           nmo_probe_selector_mode_name(analysis->mode));
    yyjson_mut_obj_add_str(doc, obj, "status",
                           nmo_probe_selector_status_name(analysis->status));
    edit_op_json_add_str_safe(doc, obj, "rejection_code", analysis->rejection_code);
    edit_op_json_add_str_safe(doc, obj, "message", analysis->message);
    edit_op_json_add_optional_id(doc, obj, "selected_node_id",
                                 analysis->selected_node_id);
    edit_op_json_add_optional_id(doc, obj, "selected_link_id",
                                 analysis->selected_link_id);
    edit_op_json_add_optional_id(doc, obj, "selected_operation_id",
                                 analysis->selected_operation_id);
    edit_op_json_add_optional_id(doc, obj, "from_io_id", analysis->from_io_id);
    edit_op_json_add_optional_id(doc, obj, "to_io_id", analysis->to_io_id);
    if (analysis->has_delay) {
        yyjson_mut_obj_add_uint(doc, obj, "delay",
                                (uint64_t)analysis->delay);
    }
    yyjson_mut_obj_add_val(
        doc, obj, "safe_insertion",
        probe_safe_insertion_to_json(doc, &analysis->safe_insertion));
    yyjson_mut_val *candidates = yyjson_mut_arr(doc);
    if (candidates != NULL) {
        for (size_t i = 0u; i < analysis->candidate_count; ++i) {
            yyjson_mut_arr_add_val(
                candidates,
                probe_candidate_to_json(doc, &analysis->candidates[i]));
        }
        yyjson_mut_obj_add_val(doc, obj, "candidates", candidates);
    }
    return obj;
}

static bool lookup_enum_value(
    yyjson_val *value,
    const char *what,
    const edit_op_json_enum_name_t *entries,
    int *out_value)
{
    if (value == NULL || out_value == NULL || !yyjson_is_str(value)) {
        nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                            __FILE__, __LINE__, "Invalid %s", what);
        return false;
    }
    const char *text = yyjson_get_str(value);
    for (const edit_op_json_enum_name_t *e = entries; e->name != NULL; ++e) {
        if (strcmp(e->name, text) == 0) {
            *out_value = e->value;
            return true;
        }
    }
    nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                        __FILE__, __LINE__, "Invalid %s", what);
    return false;
}

static bool parse_probe_selector_mode_value(
    yyjson_val *value,
    nmo_probe_selector_mode_t *out_mode)
{
    static const edit_op_json_enum_name_t k_modes[] = {
        {"auto", NMO_PROBE_SELECTOR_MODE_AUTO},
        {"explicit_node", NMO_PROBE_SELECTOR_MODE_EXPLICIT_NODE},
        {"explicit_link", NMO_PROBE_SELECTOR_MODE_EXPLICIT_LINK},
        {"explicit_operation", NMO_PROBE_SELECTOR_MODE_EXPLICIT_OPERATION},
        {"explicit_data_cell", NMO_PROBE_SELECTOR_MODE_EXPLICIT_DATA_CELL},
        {"explicit", NMO_PROBE_SELECTOR_MODE_EXPLICIT},
        {NULL, 0},
    };
    int val = 0;
    if (!lookup_enum_value(value, "probe_selector_analysis.mode", k_modes, &val)) {
        return false;
    }
    *out_mode = (nmo_probe_selector_mode_t)val;
    return true;
}

static bool parse_probe_selector_status_value(
    yyjson_val *value,
    nmo_probe_selector_status_t *out_status)
{
    static const edit_op_json_enum_name_t k_statuses[] = {
        {"selected", NMO_PROBE_SELECTOR_STATUS_SELECTED},
        {"none", NMO_PROBE_SELECTOR_STATUS_NONE},
        {"ambiguous", NMO_PROBE_SELECTOR_STATUS_AMBIGUOUS},
        {"unsafe", NMO_PROBE_SELECTOR_STATUS_UNSAFE},
        {NULL, 0},
    };
    int val = 0;
    if (!lookup_enum_value(value, "probe_selector_analysis.status", k_statuses, &val)) {
        return false;
    }
    *out_status = (nmo_probe_selector_status_t)val;
    return true;
}

static bool parse_probe_candidate_role_value(
    yyjson_val *value,
    nmo_probe_candidate_role_t *out_role)
{
    static const edit_op_json_enum_name_t k_roles[] = {
        {"", NMO_PROBE_CANDIDATE_UNKNOWN},
        {"message", NMO_PROBE_CANDIDATE_MESSAGE},
        {"sender", NMO_PROBE_CANDIDATE_MESSAGE_SENDER},
        {"waiter", NMO_PROBE_CANDIDATE_MESSAGE_WAITER},
        {"receiver", NMO_PROBE_CANDIDATE_MESSAGE_RECEIVER},
        {"data_writer", NMO_PROBE_CANDIDATE_DATA_WRITER},
        {"data_write_operation", NMO_PROBE_CANDIDATE_DATA_WRITE_OPERATION},
        {"data_write_link", NMO_PROBE_CANDIDATE_DATA_WRITE_LINK},
        {NULL, 0},
    };
    if (out_role == NULL) {
        nmo_last_error_setf(
            NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, __FILE__, __LINE__,
            "Invalid probe_selector_analysis.candidates.role");
        return false;
    }
    if (value == NULL) {
        *out_role = NMO_PROBE_CANDIDATE_UNKNOWN;
        return true;
    }
    int val = 0;
    if (!lookup_enum_value(value, "probe_selector_analysis.candidates.role",
                           k_roles, &val)) {
        return false;
    }
    *out_role = (nmo_probe_candidate_role_t)val;
    return true;
}

static nmo_status_t parse_probe_safe_insertion(
    yyjson_val *obj,
    nmo_probe_safe_insertion_t *out_safe)
{
    if (obj == NULL) {
        memset(out_safe, 0, sizeof(*out_safe));
        return NMO_OK;
    }
    if (!yyjson_is_obj(obj)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Invalid probe_selector_analysis.safe_insertion");
    }
    static const char *const allowed[] = {
        "selected", "selected_node_id", "selected_link_id",
        "selected_operation_id", "remove_link_id", "insert_from_io_id",
        "insert_to_io_id", "preserved_delay",
    };
    NMO_RETURN_IF_ERROR(edit_op_json_reject_unknown_fields(
        obj, "probe_selector_analysis.safe_insertion", allowed,
        sizeof(allowed) / sizeof(allowed[0])));
    bool selected = false;
    if (!edit_op_json_read_optional_bool(obj, "selected", false, &selected) ||
        !edit_op_json_read_optional_u32(obj, "selected_node_id",
                                        &out_safe->selected_node_id) ||
        !edit_op_json_read_optional_u32(obj, "selected_link_id",
                                        &out_safe->selected_link_id) ||
        !edit_op_json_read_optional_u32(obj, "selected_operation_id",
                                        &out_safe->selected_operation_id) ||
        !edit_op_json_read_optional_u32(obj, "remove_link_id",
                                        &out_safe->remove_link_id) ||
        !edit_op_json_read_optional_u32(obj, "insert_from_io_id",
                                        &out_safe->insert_from_io_id) ||
        !edit_op_json_read_optional_u32(obj, "insert_to_io_id",
                                        &out_safe->insert_to_io_id)) {
        return NMO_ERR_INVALID_FORMAT;
    }
    out_safe->selected = selected;
    yyjson_val *delay = yyjson_obj_get(obj, "preserved_delay");
    if (delay != NULL) {
        if (!yyjson_is_uint(delay) || yyjson_get_uint(delay) > UINT32_MAX) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Invalid probe_selector_analysis.safe_insertion.preserved_delay");
        }
        out_safe->has_preserved_delay = true;
        out_safe->preserved_delay = (uint32_t)yyjson_get_uint(delay);
    }
    return NMO_OK;
}

static nmo_status_t parse_probe_candidate(
    yyjson_val *obj,
    nmo_probe_selector_candidate_t *out_candidate)
{
    if (obj == NULL || out_candidate == NULL || !yyjson_is_obj(obj)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Invalid probe_selector_analysis.candidates");
    }
    static const char *const allowed[] = {
        "node_id", "parent_id", "boundary_behavior_id", "link_id",
        "operation_id", "from_io_id", "to_io_id", "delay",
        "source_parameter_id", "value_parameter_id", "dataarray_id",
        "column_type_guid", "confidence", "bb_guid", "proto_name", "role",
        "rejection_code",
    };
    NMO_RETURN_IF_ERROR(edit_op_json_reject_unknown_fields(
        obj, "probe_selector_analysis.candidates", allowed,
        sizeof(allowed) / sizeof(allowed[0])));
    memset(out_candidate, 0, sizeof(*out_candidate));
    if (!edit_op_json_read_optional_u32(obj, "node_id", &out_candidate->node_id) ||
        !edit_op_json_read_optional_u32(obj, "parent_id", &out_candidate->parent_id) ||
        !edit_op_json_read_optional_u32(obj, "boundary_behavior_id",
                                        &out_candidate->boundary_behavior_id) ||
        !edit_op_json_read_optional_u32(obj, "link_id", &out_candidate->link_id) ||
        !edit_op_json_read_optional_u32(obj, "operation_id",
                                        &out_candidate->operation_id) ||
        !edit_op_json_read_optional_u32(obj, "from_io_id", &out_candidate->from_io_id) ||
        !edit_op_json_read_optional_u32(obj, "to_io_id", &out_candidate->to_io_id) ||
        !edit_op_json_read_optional_u32(obj, "source_parameter_id",
                                        &out_candidate->source_parameter_id) ||
        !edit_op_json_read_optional_u32(obj, "value_parameter_id",
                                        &out_candidate->value_parameter_id) ||
        !edit_op_json_read_optional_u32(obj, "dataarray_id",
                                        &out_candidate->dataarray_id) ||
        !read_optional_guid(obj, "column_type_guid",
                            &out_candidate->column_type_guid) ||
        !read_optional_guid(obj, "bb_guid", &out_candidate->bb_guid) ||
        !read_optional_double(obj, "confidence",
                              &out_candidate->confidence)) {
        return NMO_ERR_INVALID_FORMAT;
    }
    yyjson_val *delay = yyjson_obj_get(obj, "delay");
    if (delay != NULL) {
        if (!yyjson_is_uint(delay) || yyjson_get_uint(delay) > UINT32_MAX) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Invalid probe_selector_analysis.candidates.delay");
        }
        out_candidate->has_delay = true;
        out_candidate->delay = (uint32_t)yyjson_get_uint(delay);
    }
    const char *proto_name = NULL;
    const char *rejection_code = NULL;
    if (!read_optional_string(obj, "proto_name", &proto_name) ||
        !read_optional_string(obj, "rejection_code", &rejection_code)) {
        return NMO_ERR_INVALID_FORMAT;
    }
    if (proto_name != NULL) {
        snprintf(out_candidate->proto_name,
                 sizeof(out_candidate->proto_name), "%s", proto_name);
    }
    if (rejection_code != NULL) {
        snprintf(out_candidate->rejection_code,
                 sizeof(out_candidate->rejection_code), "%s",
                 rejection_code);
    }
    if (!parse_probe_candidate_role_value(yyjson_obj_get(obj, "role"),
                                          &out_candidate->role)) {
        return NMO_ERR_INVALID_FORMAT;
    }
    return NMO_OK;
}

nmo_status_t edit_op_json_parse_probe_analysis(
    yyjson_val *obj,
    nmo_probe_selector_result_t *out_analysis)
{
    if (obj == NULL) {
        return NMO_OK;
    }
    if (!yyjson_is_obj(obj)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Invalid probe_selector_analysis");
    }
    static const char *const allowed[] = {
        "mode", "status", "rejection_code", "message",
        "selected_node_id", "selected_link_id", "selected_operation_id",
        "from_io_id", "to_io_id", "delay", "safe_insertion", "candidates",
    };
    NMO_RETURN_IF_ERROR(edit_op_json_reject_unknown_fields(
        obj, "probe_selector_analysis", allowed,
        sizeof(allowed) / sizeof(allowed[0])));
    if (!parse_probe_selector_mode_value(yyjson_obj_get(obj, "mode"),
                                         &out_analysis->mode) ||
        !parse_probe_selector_status_value(yyjson_obj_get(obj, "status"),
                                           &out_analysis->status) ||
        !edit_op_json_read_optional_u32(obj, "selected_node_id",
                                        &out_analysis->selected_node_id) ||
        !edit_op_json_read_optional_u32(obj, "selected_link_id",
                                        &out_analysis->selected_link_id) ||
        !edit_op_json_read_optional_u32(obj, "selected_operation_id",
                                        &out_analysis->selected_operation_id) ||
        !edit_op_json_read_optional_u32(obj, "from_io_id",
                                        &out_analysis->from_io_id) ||
        !edit_op_json_read_optional_u32(obj, "to_io_id",
                                        &out_analysis->to_io_id)) {
        return NMO_ERR_INVALID_FORMAT;
    }
    const char *rejection_code = NULL;
    const char *message = NULL;
    if (!read_optional_string(obj, "rejection_code", &rejection_code) ||
        !read_optional_string(obj, "message", &message)) {
        return NMO_ERR_INVALID_FORMAT;
    }
    if (rejection_code != NULL) {
        snprintf(out_analysis->rejection_code,
                 sizeof(out_analysis->rejection_code), "%s",
                 rejection_code);
    }
    if (message != NULL) {
        snprintf(out_analysis->message, sizeof(out_analysis->message), "%s",
                 message);
    }
    yyjson_val *delay = yyjson_obj_get(obj, "delay");
    if (delay != NULL) {
        if (!yyjson_is_uint(delay) || yyjson_get_uint(delay) > UINT32_MAX) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Invalid probe_selector_analysis.delay");
        }
        out_analysis->has_delay = true;
        out_analysis->delay = (uint32_t)yyjson_get_uint(delay);
    }
    NMO_RETURN_IF_ERROR(parse_probe_safe_insertion(
        yyjson_obj_get(obj, "safe_insertion"),
        &out_analysis->safe_insertion));

    yyjson_val *candidates = yyjson_obj_get(obj, "candidates");
    if (candidates == NULL || !yyjson_is_arr(candidates)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Invalid probe_selector_analysis.candidates");
    }
    yyjson_val *candidate_obj = NULL;
    yyjson_arr_iter iter;
    yyjson_arr_iter_init(candidates, &iter);
    while ((candidate_obj = yyjson_arr_iter_next(&iter)) != NULL) {
        nmo_probe_selector_candidate_t candidate;
        NMO_RETURN_IF_ERROR(parse_probe_candidate(candidate_obj, &candidate));
        NMO_RETURN_IF_ERROR(nmo_probe_selector_result_add_candidate(
            out_analysis, &candidate));
    }
    if (out_analysis->safe_insertion.selected &&
        out_analysis->safe_insertion.selected_node_id != 0u &&
        out_analysis->selected_node_id != 0u &&
        out_analysis->safe_insertion.selected_node_id !=
            out_analysis->selected_node_id) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "probe_selector_analysis safe_insertion conflicts with selected_node_id");
    }
    return NMO_OK;
}
