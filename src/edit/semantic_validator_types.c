#include "semantic_validator_internal.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

bool semantic_parameter_type_guid(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_object_id_t parameter_id,
    nmo_guid_t *out_guid)
{
    if (out_guid == NULL) {
        return false;
    }
    *out_guid = NMO_GUID_NULL;
    nmo_object_t *object = repo != NULL
        ? nmo_object_repository_find_by_id(repo, parameter_id)
        : NULL;
    if (object == NULL) {
        return false;
    }
    if (nmo_guid_is_null(nmo_object_get_type_guid(object))) {
        switch (nmo_object_get_class_id(object)) {
        case NMO_CID_PARAMETERIN: {
            const nmo_parameterin_state_t *state =
                (const nmo_parameterin_state_t *)nmo_object_get_state(object);
            if (state == NULL) {
                return false;
            }
            *out_guid = state->type_guid;
            return true;
        }
        case NMO_CID_PARAMETEROUT:
        case NMO_CID_PARAMETERLOCAL:
        case NMO_CID_PARAMETER: {
            const nmo_parameter_state_t *state =
                nmo_parameter_get_state(object);
            if (state == NULL) {
                return false;
            }
            *out_guid = state->type_guid;
            return true;
        }
        default:
            break;
        }
    }

    const nmo_parameterin_state_t *input =
        (const nmo_parameterin_state_t *)semantic_get_object_state(
            registry, object, NMO_CID_PARAMETERIN,
            CKPGUID_PARAMETERIN);
    if (input != NULL) {
        *out_guid = input->type_guid;
        return true;
    }
    const nmo_parameter_state_t *value =
        (const nmo_parameter_state_t *)semantic_get_object_state(
            registry, object, NMO_CID_PARAMETER,
            CKPGUID_PARAMETER);
    if (value != NULL) {
        *out_guid = value->type_guid;
        return true;
    }
    return false;
}

nmo_status_t semantic_add_parameter_type_mismatch_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t source_parameter_id,
    nmo_object_id_t target_parameter_id)
{
    nmo_guid_t source_guid = NMO_GUID_NULL;
    nmo_guid_t target_guid = NMO_GUID_NULL;
    if (!semantic_parameter_type_guid(
            registry, repo, source_parameter_id, &source_guid) ||
        !semantic_parameter_type_guid(
            registry, repo, target_parameter_id, &target_guid)) {
        return NMO_OK;
    }
    if (nmo_guid_is_null(source_guid) || nmo_guid_is_null(target_guid) ||
        nmo_type_guids_compatible(registry, source_guid, target_guid)) {
        return NMO_OK;
    }
    return semantic_add_risk(
        risks,
        risk_count,
        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
        "parameter_type_mismatch",
        "Parameter connection links incompatible source and target types",
        target_parameter_id);
}

nmo_status_t semantic_add_parameter_type_desc_mismatch_risk(
    const nmo_type_registry_t *registry,
    const nmo_type_descriptor_t *source_type,
    const nmo_type_descriptor_t *target_type,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id)
{
    if (source_type == NULL || target_type == NULL ||
        nmo_type_guids_compatible(registry, source_type->guid, target_type->guid)) {
        return NMO_OK;
    }
    return semantic_add_risk(
        risks,
        risk_count,
        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
        "parameter_type_mismatch",
        "Parameter connection links incompatible source and target types",
        object_id);
}

/* A handle of a block an add_node makes, as its kind and 1-based position:
 * "input_param:B" and "input_param#3" name the same port */
typedef struct semantic_slot {
    const char *prefix;
    size_t prefix_len;
    uint32_t position;
} semantic_slot_t;

static uint32_t semantic_name_position(const char *name, const char *const *names,
                                       const nmo_behavior_param_desc_t *params, uint32_t count)
{
    for (uint32_t i = 0u; i < count; ++i) {
        const char *other = names != NULL ? names[i] : params[i].name;
        if (other != NULL && strcmp(other, name) == 0) {
            return i + 1u;
        }
    }
    return 0u;
}

static bool semantic_handle_slot(nmo_context_t *ctx, const nmo_edit_plan_t *plan, size_t ref_index,
                                 const char *handle, semantic_slot_t *out)
{
    const char *sep = handle != NULL ? strpbrk(handle, ":#") : NULL;
    if (sep == NULL) {
        return false;
    }
    out->prefix = handle;
    out->prefix_len = (size_t)(sep - handle);
    if (*sep == '#') {
        out->position = (uint32_t)strtoul(sep + 1, NULL, 10);
        return out->position != 0u;
    }
    const nmo_edit_op_t *ref_op = nmo_edit_plan_get(plan, ref_index);
    const nmo_behavior_proto_t *proto =
        ref_op != NULL && ref_op->kind == NMO_EDIT_OP_ADD_NODE && ctx != NULL
            ? nmo_behavior_registry_find(nmo_context_get_bb_registry(ctx), ref_op->data.add_node.bb_guid)
            : NULL;
    if (proto == NULL) {
        return false;
    }
    const char *name = sep + 1;
    if (out->prefix_len == 5u && strncmp(handle, "input", 5u) == 0) {
        out->position = semantic_name_position(name, proto->inputs, NULL, proto->input_count);
    } else if (out->prefix_len == 6u && strncmp(handle, "output", 6u) == 0) {
        out->position = semantic_name_position(name, proto->outputs, NULL, proto->output_count);
    } else if ((out->prefix_len == 11u && strncmp(handle, "input_param", 11u) == 0) ||
               (out->prefix_len == 18u && strncmp(handle, "input_param_source", 18u) == 0)) {
        out->position = semantic_name_position(name, NULL, proto->input_params,
                                               proto->input_param_count);
    } else if (out->prefix_len == 12u && strncmp(handle, "output_param", 12u) == 0) {
        out->position = semantic_name_position(name, NULL, proto->output_params,
                                               proto->output_param_count);
    } else {
        return false;
    }
    return out->position != 0u;
}

static bool semantic_same_handle(nmo_context_t *ctx, const nmo_edit_plan_t *plan, size_t ref_index,
                                 const char *a, const char *b)
{
    if (strcmp(a, b) == 0) {
        return true;
    }
    semantic_slot_t x, y;
    return semantic_handle_slot(ctx, plan, ref_index, a, &x) &&
           semantic_handle_slot(ctx, plan, ref_index, b, &y) && x.prefix_len == y.prefix_len &&
           strncmp(x.prefix, y.prefix, x.prefix_len) == 0 && x.position == y.position;
}

/* The type a set_parameter_type of the plan gives the parameter (by id, or by
 * the same operation handle, by name or position), the last one winning */
static bool semantic_retyped(nmo_context_t *ctx,
                             const nmo_edit_plan_t *plan,
                             nmo_object_id_t parameter_id,
                             size_t ref_index,
                             const char *handle_name,
                             nmo_guid_t *out_type_guid)
{
    bool found = false;
    size_t count = plan != NULL ? nmo_edit_plan_count(plan) : 0u;
    for (size_t i = 0; i < count; ++i) {
        const nmo_edit_op_t *op = nmo_edit_plan_get(plan, i);
        if (op == NULL || op->kind != NMO_EDIT_OP_SET_PARAMETER_TYPE) {
            continue;
        }
        const nmo_edit_handle_ref_t *ref = &op->data.set_type.parameter_ref;
        bool same = handle_name != NULL
            ? ref->has_ref && ref->operation_index == ref_index && ref->handle_name != NULL &&
                  semantic_same_handle(ctx, plan, ref_index, ref->handle_name, handle_name)
            : !ref->has_ref && parameter_id != 0u && op->primary_id == parameter_id;
        if (same) {
            *out_type_guid = op->data.set_type.type_guid;
            found = true;
        }
    }
    return found;
}

const nmo_type_descriptor_t *semantic_parameter_type_desc(
    nmo_context_t *ctx,
    const nmo_edit_plan_t *plan,
    nmo_object_repository_t *repo,
    nmo_object_id_t parameter_id)
{
    nmo_guid_t type_guid = NMO_GUID_NULL;
    if (semantic_retyped(ctx, plan, parameter_id, 0u, NULL, &type_guid)) {
        return semantic_type_desc_from_guid(ctx, type_guid);
    }
    const nmo_type_registry_t *registry =
        ctx != NULL ? nmo_context_get_type_registry(ctx) : NULL;
    if (ctx == NULL ||
        !semantic_parameter_type_guid(
            registry, repo, parameter_id, &type_guid) ||
        nmo_guid_is_null(type_guid)) {
        return NULL;
    }

    nmo_type_registry_t *type_registry = nmo_context_get_type_registry(ctx);
    return type_registry != NULL
        ? nmo_type_registry_find_by_guid(type_registry, type_guid)
        : NULL;
}

const nmo_type_descriptor_t *semantic_type_desc_from_guid(
    nmo_context_t *ctx,
    nmo_guid_t type_guid)
{
    if (ctx == NULL || nmo_guid_is_null(type_guid)) {
        return NULL;
    }
    nmo_type_registry_t *type_registry = nmo_context_get_type_registry(ctx);
    return type_registry != NULL
        ? nmo_type_registry_find_by_guid(type_registry, type_guid)
        : NULL;
}

const nmo_type_descriptor_t *semantic_parameter_handle_type_desc(
    nmo_context_t *ctx,
    const nmo_edit_plan_t *plan,
    size_t ref_index,
    const char *handle_name)
{
    const nmo_edit_op_t *ref_op = nmo_edit_plan_get(plan, ref_index);
    if (ref_op == NULL || handle_name == NULL) {
        return NULL;
    }
    nmo_guid_t retyped_guid = NMO_GUID_NULL;
    if (semantic_retyped(ctx, plan, 0u, ref_index, handle_name, &retyped_guid)) {
        return semantic_type_desc_from_guid(ctx, retyped_guid);
    }
    if (ref_op->kind == NMO_EDIT_OP_ADD_PARAMETER &&
        strcmp(handle_name, "parameter") == 0) {
        return semantic_type_desc_from_guid(
            ctx, ref_op->data.add_parameter.type_guid);
    }
    if (ref_op->kind == NMO_EDIT_OP_ADD_NODE) {
        const nmo_behavior_proto_t *proto =
            ctx != NULL
                ? nmo_behavior_registry_find(
                      nmo_context_get_bb_registry(ctx),
                      ref_op->data.add_node.bb_guid)
                : NULL;
        nmo_guid_t type_guid = NMO_GUID_NULL;
        if (proto == NULL) {
            return NULL;
        }
        if (semantic_param_array_handle_type_guid(
                handle_name, "input_param", proto->input_params,
                proto->input_param_count, &type_guid) ||
            semantic_param_array_handle_type_guid(
                handle_name, "input_param_source", proto->input_params,
                proto->input_param_count, &type_guid) ||
            semantic_param_array_handle_type_guid(
                handle_name, "input_param", proto->settings,
                proto->setting_count, &type_guid) ||
            semantic_param_array_handle_type_guid(
                handle_name, "input_param_source", proto->settings,
                proto->setting_count, &type_guid) ||
            semantic_param_array_handle_type_guid(
                handle_name, "output_param", proto->output_params,
                proto->output_param_count, &type_guid) ||
            semantic_param_array_handle_type_guid(
                handle_name, "local_param", proto->local_params,
                proto->local_param_count, &type_guid)) {
            return semantic_type_desc_from_guid(ctx, type_guid);
        }
    }
    return NULL;
}

static nmo_status_t semantic_add_operation_type_risk(
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    const char *code,
    const char *message,
    nmo_object_id_t object_id)
{
    return semantic_add_risk(
        risks,
        risk_count,
        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
        code,
        message,
        object_id);
}

nmo_status_t semantic_add_operation_signature_type_risk(
    nmo_context_t *ctx,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id,
    nmo_guid_t operation_guid,
    const nmo_type_descriptor_t *in1_type,
    bool has_in1,
    const nmo_type_descriptor_t *in2_type,
    bool has_in2,
    const nmo_type_descriptor_t *out_type,
    bool has_out)
{
    if (nmo_guid_is_null(operation_guid) || (!has_in1 && !has_in2 && !has_out)) {
        return NMO_OK;
    }

    nmo_operation_registry_t *operation_registry =
        ctx != NULL ? nmo_context_get_operation_registry(ctx) : NULL;
    nmo_type_registry_t *type_registry =
        ctx != NULL ? nmo_context_get_type_registry(ctx) : NULL;
    if (operation_registry == NULL || type_registry == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    if ((has_in1 && in1_type == NULL) ||
        (has_in2 && in2_type == NULL) ||
        (has_out && out_type == NULL)) {
        return NMO_OK;
    }
    /* an input left empty is of type None, as a signature declares one it does not read */
    const nmo_type_descriptor_t *none = nmo_type_registry_find_by_guid(type_registry, CKPGUID_NONE);
    if (!has_in1) {
        in1_type = none;
    }
    if (!has_in2) {
        in2_type = none;
    }

    const nmo_operation_tree_cell_t *cell = NULL;
    nmo_status_t rc = out_type != NULL
        ? nmo_operation_registry_find_typed(
              operation_registry,
              &operation_guid,
              in1_type,
              in2_type,
              out_type,
              type_registry,
              &cell)
        : nmo_operation_registry_find(
              operation_registry,
              &operation_guid,
              in1_type,
              in2_type,
              type_registry,
              &cell);
    if (rc == NMO_OK) {
        return NMO_OK;
    }
    if (rc == NMO_ERR_NOT_FOUND || rc == NMO_ERR_VALIDATION_FAILED) {
        NMO_RETURN_IF_ERROR(semantic_add_operation_type_risk(
            risks,
            risk_count,
            "operation_type_mismatch",
            "Parameter operation slots are incompatible with the operation signature",
            object_id));
        return semantic_add_operation_type_risk(
            risks,
            risk_count,
            "operation_signature_mismatch",
            "Parameter operation slot count or type GUIDs do not match the operation signature",
            object_id);
    }
    return rc;
}

const nmo_parameteroperation_state_t *semantic_parameteroperation_state(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_object_id_t operation_id)
{
    nmo_object_t *object = repo != NULL
        ? nmo_object_repository_find_by_id(repo, operation_id)
        : NULL;
    return (const nmo_parameteroperation_state_t *)semantic_get_object_state(
        registry, object, NMO_CID_PARAMETEROPERATION,
        CKPGUID_PARAMETEROPERATION);
}

nmo_status_t semantic_add_operation_slot_ref_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t parameter_id)
{
    if (parameter_id == 0u || repo == NULL) {
        return NMO_OK;
    }
    nmo_object_t *object = nmo_object_repository_find_by_id(repo, parameter_id);
    if (object == NULL) {
        return semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "operation_slot_dangling_reference",
            "Parameter operation slot references a missing parameter",
            parameter_id);
    }
    if (!semantic_is_parameter_object(registry, object)) {
        return semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "operation_slot_type_mismatch",
            "Parameter operation slot must reference a parameter object",
            parameter_id);
    }
    return NMO_OK;
}

nmo_status_t semantic_add_data_cell_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t dataarray_id,
    uint32_t row,
    uint32_t col,
    const char *value)
{
    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count, dataarray_id));

    nmo_object_t *object =
        repo != NULL ? nmo_object_repository_find_by_id(repo, dataarray_id)
                     : NULL;
    if (object == NULL) {
        return NMO_OK;
    }
    if (!nmo_type_query_object_is_derived_from_class(
            registry, object, NMO_CID_DATAARRAY)) {
        NMO_RETURN_IF_ERROR(semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "write_site_dataarray_mismatch",
            "Data write-site target is not a CKDataArray",
            dataarray_id));
        return semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "dataarray_type_mismatch",
            "Data cell edit target is not a CKDataArray",
            dataarray_id);
    }

    const nmo_dataarray_state_t *state =
        (const nmo_dataarray_state_t *)
            nmo_type_query_object_get_ancestor_state_by_guid(
                registry, object, CKPGUID_DATAARRAY);
    if (state == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    if (row >= state->row_count || col >= state->column_count ||
        state->rows == NULL || state->column_formats == NULL ||
        col >= state->rows[row].column_count) {
        return semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "data_cell_bounds",
            "Data cell edit is outside the data array shape",
            dataarray_id);
    }

    CK_ARRAYTYPE col_type = state->column_formats[col].type;
    bool value_matches_type = true;
    if (value == NULL) {
        value_matches_type = false;
    } else {
        switch (col_type) {
        case CKARRAYTYPE_INT: {
            int32_t parsed = 0;
            value_matches_type =
                nmo_parse_i32_range_base(
                    value, 0, INT32_MIN, INT32_MAX, &parsed) == NMO_OK;
            break;
        }
        case CKARRAYTYPE_FLOAT: {
            float parsed = 0.0f;
            value_matches_type = nmo_parse_f32(value, &parsed) == NMO_OK;
            break;
        }
        case CKARRAYTYPE_STRING:
            value_matches_type = true;
            break;
        case CKARRAYTYPE_OBJECT:
        case CKARRAYTYPE_PARAMETER: {
            nmo_object_id_t parsed = 0u;
            value_matches_type =
                nmo_parse_object_id(value, &parsed) == NMO_OK;
            if (!value_matches_type) {
                const char *begin = value;
                while (*begin != '\0' && isspace((unsigned char)*begin)) {
                    ++begin;
                }
                if (strncmp(begin, "object:", strlen("object:")) == 0) {
                    begin += strlen("object:");
                } else if (*begin == '#') {
                    ++begin;
                }
                while (*begin != '\0' &&
                       isspace((unsigned char)*begin)) {
                    ++begin;
                }
                const char *end = begin + strlen(begin);
                while (end > begin && isspace((unsigned char)end[-1])) {
                    --end;
                }
                char id_buf[64];
                size_t len = (size_t)(end - begin);
                if (len > 0u && len < sizeof(id_buf)) {
                    memcpy(id_buf, begin, len);
                    id_buf[len] = '\0';
                    value_matches_type =
                        nmo_parse_object_id(id_buf, &parsed) == NMO_OK;
                }
            }
            if (value_matches_type && parsed != 0u) {
                nmo_object_t *referenced =
                    nmo_object_repository_find_by_id(repo, parsed);
                if (referenced == NULL) {
                    return semantic_add_risk(
                        risks,
                        risk_count,
                        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
                        "dangling_data_cell_reference",
                        "Data cell value references a missing object",
                        dataarray_id);
                }
                if (col_type == CKARRAYTYPE_PARAMETER &&
                    !semantic_is_parameter_object(registry, referenced)) {
                    return semantic_add_risk(
                        risks,
                        risk_count,
                        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
                        "data_cell_type_mismatch",
                        "Data cell value is incompatible with the data array column type",
                        dataarray_id);
                }
            }
            break;
        }
        default:
            value_matches_type = false;
            break;
        }
    }

    if (!value_matches_type) {
        NMO_RETURN_IF_ERROR(semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "write_site_column_type_mismatch",
            "Data write-site value is incompatible with the data array column type",
            dataarray_id));
        return semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "data_cell_type_mismatch",
            "Data cell value is incompatible with the data array column type",
            dataarray_id);
    }

    return NMO_OK;
}

nmo_status_t semantic_add_building_block_risk(
    nmo_context_t *ctx,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t parent_behavior_id,
    nmo_guid_t bb_guid)
{
    if (nmo_guid_is_null(bb_guid)) {
        return NMO_OK;
    }

    const nmo_behavior_proto_t *proto =
        ctx != NULL
            ? nmo_behavior_registry_find(
                  nmo_context_get_bb_registry(ctx), bb_guid)
            : NULL;
    if (proto != NULL) {
        return NMO_OK;
    }

    return semantic_add_risk(
        risks,
        risk_count,
        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
        "unknown_bb_signature",
        "Edit operation references an unknown building-block signature",
        parent_behavior_id);
}
