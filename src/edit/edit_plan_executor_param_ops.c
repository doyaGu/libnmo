/**
 * @file edit_plan_executor_param_ops.c
 * @brief Execution handlers for parameter, parameter-operation, and data-cell ops.
 */

#include "edit_plan_executor_internal.h"

static nmo_status_t edit_apply_resolve_param_slot(
    const edit_apply_env_t *env,
    const edit_plan_handle_ref_t *ref,
    nmo_object_id_t *id,
    const char *diagnostic_message,
    bool resolve_source,
    bool source_requires_ref)
{
    edit_executor_handle_slot_t slot = {
        .ref = ref,
        .id = id,
        .diagnostic_code = "handle_not_found",
        .diagnostic_message = diagnostic_message,
        .resolve_input_parameter_source = resolve_source,
        .source_requires_ref = source_requires_ref,
    };
    return edit_executor_resolve_handle_slots(
        env->tx,
        env->report,
        &slot,
        1u,
        env->out_diagnostic_code,
        env->out_diagnostic_message);
}

static nmo_status_t edit_apply_set_parameter_value(const edit_apply_env_t *env)
{
    const nmo_edit_op_t *op = env->op;
    nmo_object_id_t parameter_id = op->primary_id;
    NMO_RETURN_IF_ERROR(edit_apply_resolve_param_slot(
        env,
        &op->data.set_value.parameter_ref,
        &parameter_id,
        "Referenced edit operation handle was not found",
        true,
        false));
    if (env->out_result_id != NULL) {
        *env->out_result_id = parameter_id;
    }
    nmo_status_t write_rc = nmo_object_edit_set_parameter_value_ex(
        env->edit,
        parameter_id,
        op->data.set_value.value,
        op->data.set_value.has_options ? &op->data.set_value.options : NULL);
    if (write_rc == NMO_OK) {
        nmo_script_edit_mark(env->tx, NMO_DOCUMENT_EDIT_OBJECT_STATE |
                                      NMO_DOCUMENT_EDIT_REFERENCES);
    }
    return write_rc;
}

static nmo_status_t edit_apply_set_parameter_type(const edit_apply_env_t *env)
{
    const nmo_edit_op_t *op = env->op;
    nmo_object_id_t parameter_id = op->primary_id;
    /* the input itself */
    NMO_RETURN_IF_ERROR(edit_apply_resolve_param_slot(
        env,
        &op->data.set_type.parameter_ref,
        &parameter_id,
        "Referenced edit operation handle was not found",
        false,
        false));
    if (env->out_result_id != NULL) {
        *env->out_result_id = parameter_id;
    }
    return nmo_script_edit_set_parameter_type(
        env->tx, parameter_id, op->data.set_type.type_guid);
}

static nmo_status_t edit_apply_set_parameter_bytes(const edit_apply_env_t *env)
{
    const nmo_edit_op_t *op = env->op;
    nmo_object_id_t parameter_id = op->primary_id;
    NMO_RETURN_IF_ERROR(edit_apply_resolve_param_slot(
        env,
        &op->data.set_bytes.parameter_ref,
        &parameter_id,
        "Referenced edit operation parameter handle was not found",
        true,
        true));
    if (env->out_result_id != NULL) {
        *env->out_result_id = parameter_id;
    }
    if (op->kind == NMO_EDIT_OP_SET_PARAMETER_SUBCHUNK) {
        return nmo_script_edit_set_parameter_subchunk(
            env->tx,
            parameter_id,
            op->data.set_bytes.bytes,
            op->data.set_bytes.byte_count);
    }
    return nmo_object_edit_set_parameter_bytes_ex(
        env->edit,
        parameter_id,
        op->data.set_bytes.bytes,
        op->data.set_bytes.byte_count,
        op->data.set_bytes.has_options ? &op->data.set_bytes.options : NULL);
}

static nmo_status_t edit_apply_param_copy_op(const edit_apply_env_t *env)
{
    const nmo_edit_op_t *op = env->op;
    nmo_object_id_t target_id = 0u;
    nmo_object_id_t source_id = 0u;
    NMO_RETURN_IF_ERROR(edit_apply_resolve_ref(
        env, op->primary_id, &op->data.copy_value.target_ref, &target_id));
    NMO_RETURN_IF_ERROR(edit_apply_resolve_ref(
        env, op->data.copy_value.source_id, &op->data.copy_value.source_ref, &source_id));
    if (env->out_result_id != NULL) {
        *env->out_result_id = target_id;
    }
    if (op->kind == NMO_EDIT_OP_LIST_PARAMETER) {
        return nmo_script_edit_list_parameter(env->tx, target_id, source_id);
    }
    if (op->kind == NMO_EDIT_OP_SET_PARAMETER_OBJECT) {
        return nmo_script_edit_set_parameter_object(env->tx, target_id, source_id);
    }
    return nmo_script_edit_copy_parameter_value(env->tx, target_id, source_id);
}

static nmo_status_t edit_apply_add_parameter(const edit_apply_env_t *env)
{
    const nmo_edit_op_t *op = env->op;
    nmo_object_id_t owner_id = op->data.add_parameter.owner_behavior_id;
    NMO_RETURN_IF_ERROR(edit_apply_resolve_param_slot(
        env,
        &op->data.add_parameter.owner_ref,
        &owner_id,
        "Referenced edit operation owner handle was not found",
        false,
        false));
    return nmo_script_edit_add_parameter(
        env->tx,
        owner_id,
        op->data.add_parameter.kind,
        op->data.add_parameter.type_guid,
        op->data.add_parameter.name,
        env->out_result_id);
}

static nmo_status_t edit_apply_record_parameter_edge_change(
    nmo_edit_report_t *report,
    nmo_object_id_t target_id,
    nmo_edit_op_kind_t cause,
    nmo_object_id_t before_source_id,
    nmo_object_id_t after_source_id,
    nmo_object_id_t noted_source_id)
{
    NMO_RETURN_IF_ERROR(nmo_edit_report_add_changed_object(
        report, target_id, cause, "primary"));
    edit_report_set_parameter_edge_before(
        report->changed_objects,
        report->changed_object_count,
        target_id,
        cause,
        "primary",
        before_source_id,
        target_id);
    edit_report_set_parameter_edge_after(
        report->changed_objects,
        report->changed_object_count,
        target_id,
        cause,
        "primary",
        after_source_id,
        target_id);
    return edit_report_note_parameter_edge_source(report, cause, noted_source_id);
}

static nmo_status_t edit_apply_connect_parameter(const edit_apply_env_t *env)
{
    nmo_script_edit_tx_t *tx = env->tx;
    const nmo_edit_op_t *op = env->op;
    nmo_object_id_t target_parameter_id =
        op->data.connect_parameter.target_parameter_id;
    nmo_object_id_t source_parameter_id =
        op->data.connect_parameter.source_parameter_id;
    edit_executor_handle_slot_t slots[] = {
        {
            .ref = &op->data.connect_parameter.target_parameter_ref,
            .id = &target_parameter_id,
            .diagnostic_code = "handle_not_found",
            .diagnostic_message =
                "Referenced edit operation parameter handle was not found",
        },
        {
            .ref = &op->data.connect_parameter.source_parameter_ref,
            .id = &source_parameter_id,
            .diagnostic_code = "handle_not_found",
            .diagnostic_message =
                "Referenced edit operation source parameter handle was not found",
        },
    };
    NMO_RETURN_IF_ERROR(edit_executor_resolve_handle_slots(
        tx,
        env->report,
        slots,
        sizeof(slots) / sizeof(slots[0]),
        env->out_diagnostic_code,
        env->out_diagnostic_message));
    nmo_object_id_t before_source_id =
        edit_plan_get_parameterin_source(tx, target_parameter_id);
    nmo_status_t rc = nmo_script_edit_connect_parameter(
        tx, source_parameter_id, target_parameter_id);
    if (rc != NMO_OK) {
        return rc;
    }
    if (env->out_result_id != NULL) {
        *env->out_result_id = target_parameter_id;
    }
    nmo_object_id_t after_source_id =
        edit_plan_get_parameterin_source(tx, target_parameter_id);
    return edit_apply_record_parameter_edge_change(
        env->report,
        target_parameter_id,
        NMO_EDIT_OP_CONNECT_PARAMETER,
        before_source_id,
        after_source_id,
        source_parameter_id);
}

static nmo_status_t edit_apply_disconnect_parameter(
    const edit_apply_env_t *env)
{
    nmo_script_edit_tx_t *tx = env->tx;
    const nmo_edit_op_t *op = env->op;
    nmo_object_id_t target_id =
        op->data.disconnect_parameter.target_parameter_id;
    /* the input itself */
    NMO_RETURN_IF_ERROR(edit_apply_resolve_param_slot(
        env,
        &op->data.disconnect_parameter.target_parameter_ref,
        &target_id,
        "Referenced edit operation handle was not found",
        false,
        false));

    nmo_object_id_t old_source_id =
        edit_plan_get_parameterin_source(tx, target_id);
    nmo_status_t rc = nmo_script_edit_disconnect_parameter(tx, target_id);
    if (rc != NMO_OK) {
        return rc;
    }
    nmo_object_id_t after_source_id =
        edit_plan_get_parameterin_source(tx, target_id);
    return edit_apply_record_parameter_edge_change(
        env->report,
        target_id,
        NMO_EDIT_OP_DISCONNECT_PARAMETER,
        old_source_id,
        after_source_id,
        old_source_id);
}

static nmo_status_t edit_apply_remove_parameter(const edit_apply_env_t *env)
{
    nmo_script_edit_tx_t *tx = env->tx;
    const nmo_edit_op_t *op = env->op;
    nmo_edit_report_t *report = env->report;
    nmo_object_id_t parameter_id = 0u;
    NMO_RETURN_IF_ERROR(edit_apply_resolve_ref(
        env,
        op->data.remove_parameter.parameter_id,
        &op->data.remove_parameter.parameter_ref,
        &parameter_id));

    nmo_object_id_t old_source_id =
        edit_plan_get_parameterin_source(tx, parameter_id);
    NMO_RETURN_IF_ERROR(edit_report_note_parameter_detach_impacts(
        tx, report, NMO_EDIT_OP_REMOVE_PARAMETER, parameter_id));
    nmo_status_t rc = nmo_script_edit_remove_parameter(
        tx, parameter_id, op->data.remove_parameter.detach);
    if (rc != NMO_OK) {
        return rc;
    }
    return edit_report_note_parameter_edge_source(
        report, NMO_EDIT_OP_REMOVE_PARAMETER, old_source_id);
}

static nmo_status_t edit_apply_add_operation(const edit_apply_env_t *env)
{
    nmo_script_edit_tx_t *tx = env->tx;
    const nmo_edit_op_t *op = env->op;
    nmo_edit_report_t *report = env->report;

    nmo_object_id_t in1_parameter_id = op->data.add_operation.in1_parameter_id;
    nmo_object_id_t in2_parameter_id = op->data.add_operation.in2_parameter_id;
    nmo_object_id_t out_parameter_id = op->data.add_operation.out_parameter_id;
    edit_executor_handle_slot_t slots[] = {
        {
            .ref = &op->data.add_operation.in1_parameter_ref,
            .id = &in1_parameter_id,
            .diagnostic_code = "handle_not_found",
            .diagnostic_message =
                "Referenced edit operation input parameter handle was not found",
        },
        {
            .ref = &op->data.add_operation.in2_parameter_ref,
            .id = &in2_parameter_id,
            .diagnostic_code = "handle_not_found",
            .diagnostic_message =
                "Referenced edit operation input parameter handle was not found",
        },
        {
            .ref = &op->data.add_operation.out_parameter_ref,
            .id = &out_parameter_id,
            .diagnostic_code = "handle_not_found",
            .diagnostic_message =
                "Referenced edit operation output parameter handle was not found",
        },
    };
    NMO_RETURN_IF_ERROR(edit_executor_resolve_handle_slots(
        tx,
        report,
        slots,
        sizeof(slots) / sizeof(slots[0]),
        env->out_diagnostic_code,
        env->out_diagnostic_message));
    nmo_object_id_t parent_id = 0u;
    NMO_RETURN_IF_ERROR(edit_apply_resolve_ref(
        env,
        op->data.add_operation.parent_behavior_id,
        &op->data.add_operation.parent_ref,
        &parent_id));
    nmo_status_t rc = nmo_script_edit_add_operation_ex(
        tx,
        parent_id,
        op->data.add_operation.operation_guid,
        op->data.add_operation.result_type_guid,
        op->data.add_operation.in1_type_guid,
        op->data.add_operation.in2_type_guid,
        in1_parameter_id,
        in2_parameter_id,
        out_parameter_id,
        env->out_result_id);
    if (rc != NMO_OK) {
        return rc;
    }
    return edit_report_note_operation_slot_parameters(
        report,
        NMO_EDIT_OP_ADD_OPERATION,
        in1_parameter_id,
        in2_parameter_id,
        out_parameter_id);
}

static const nmo_parameteroperation_state_t *edit_apply_snapshot_operation(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t operation_id,
    nmo_parameteroperation_state_t *storage)
{
    const nmo_parameteroperation_state_t *state =
        edit_plan_get_operation_state(tx, operation_id);
    if (state == NULL) {
        return NULL;
    }
    *storage = *state;
    return storage;
}

static nmo_status_t edit_apply_rewire_operation(const edit_apply_env_t *env)
{
    nmo_script_edit_tx_t *tx = env->tx;
    const nmo_edit_op_t *op = env->op;
    nmo_edit_report_t *report = env->report;

    nmo_parameteroperation_state_t before_state_copy;
    const nmo_parameteroperation_state_t *before_snapshot =
        edit_apply_snapshot_operation(
            tx, op->data.rewire_operation.operation_id, &before_state_copy);
    nmo_object_id_t in1_parameter_id =
        op->data.rewire_operation.in1_parameter_id;
    nmo_object_id_t in2_parameter_id =
        op->data.rewire_operation.in2_parameter_id;
    nmo_object_id_t out_parameter_id =
        op->data.rewire_operation.out_parameter_id;
    edit_executor_handle_slot_t slots[] = {
        {
            .ref = &op->data.rewire_operation.in1_parameter_ref,
            .id = &in1_parameter_id,
            .diagnostic_code = "missing_in1_handle",
            .diagnostic_message = "Failed to resolve in1 parameter handle",
        },
        {
            .ref = &op->data.rewire_operation.in2_parameter_ref,
            .id = &in2_parameter_id,
            .diagnostic_code = "missing_in2_handle",
            .diagnostic_message = "Failed to resolve in2 parameter handle",
        },
        {
            .ref = &op->data.rewire_operation.out_parameter_ref,
            .id = &out_parameter_id,
            .diagnostic_code = "missing_out_handle",
            .diagnostic_message = "Failed to resolve out parameter handle",
        },
    };
    NMO_RETURN_IF_ERROR(edit_executor_resolve_handle_slots(
        tx,
        report,
        slots,
        sizeof(slots) / sizeof(slots[0]),
        env->out_diagnostic_code,
        env->out_diagnostic_message));
    nmo_status_t rc = nmo_script_edit_rewire_operation(
        tx,
        op->data.rewire_operation.operation_id,
        op->data.rewire_operation.slot_flags,
        in1_parameter_id,
        in2_parameter_id,
        out_parameter_id);
    if (rc != NMO_OK || report == NULL) {
        return rc;
    }
    NMO_RETURN_IF_ERROR(nmo_edit_report_add_changed_object(
        report,
        op->data.rewire_operation.operation_id,
        NMO_EDIT_OP_REWIRE_OPERATION,
        "primary"));
    edit_report_set_operation_slot_before(
        report->changed_objects,
        report->changed_object_count,
        op->data.rewire_operation.operation_id,
        NMO_EDIT_OP_REWIRE_OPERATION,
        "primary",
        before_snapshot);
    edit_report_set_operation_slot_after(
        report->changed_objects,
        report->changed_object_count,
        op->data.rewire_operation.operation_id,
        NMO_EDIT_OP_REWIRE_OPERATION,
        "primary",
        edit_plan_get_operation_state(
            tx, op->data.rewire_operation.operation_id));
    return edit_report_note_operation_slot_parameters(
        report,
        NMO_EDIT_OP_REWIRE_OPERATION,
        (op->data.rewire_operation.slot_flags &
         NMO_SCRIPT_EDIT_OP_SLOT_IN1) != 0u ? in1_parameter_id : 0u,
        (op->data.rewire_operation.slot_flags &
         NMO_SCRIPT_EDIT_OP_SLOT_IN2) != 0u ? in2_parameter_id : 0u,
        (op->data.rewire_operation.slot_flags &
         NMO_SCRIPT_EDIT_OP_SLOT_OUT) != 0u ? out_parameter_id : 0u);
}

static nmo_status_t edit_apply_remove_operation(const edit_apply_env_t *env)
{
    nmo_script_edit_tx_t *tx = env->tx;
    const nmo_edit_op_t *op = env->op;
    nmo_edit_report_t *report = env->report;

    nmo_parameteroperation_state_t before_state_copy;
    const nmo_parameteroperation_state_t *before_snapshot =
        edit_apply_snapshot_operation(
            tx, op->data.remove_operation.operation_id, &before_state_copy);
    nmo_object_id_t in1_parameter_id = 0u;
    nmo_object_id_t in2_parameter_id = 0u;
    nmo_object_id_t out_parameter_id = 0u;
    edit_plan_get_parameter_operation_slots(
        tx,
        op->data.remove_operation.operation_id,
        &in1_parameter_id,
        &in2_parameter_id,
        &out_parameter_id);
    nmo_status_t rc = nmo_script_edit_remove_operation(
        tx, op->data.remove_operation.operation_id);
    if (rc != NMO_OK) {
        return rc;
    }
    NMO_RETURN_IF_ERROR(edit_report_note_operation_slot_deleted_objects(
        tx, report, NMO_EDIT_OP_REMOVE_OPERATION, before_snapshot));
    NMO_RETURN_IF_ERROR(nmo_edit_report_add_deleted_object(
        report,
        op->data.remove_operation.operation_id,
        NMO_EDIT_OP_REMOVE_OPERATION,
        "primary"));
    edit_report_set_operation_slot_before(
        report->deleted_objects,
        report->deleted_object_count,
        op->data.remove_operation.operation_id,
        NMO_EDIT_OP_REMOVE_OPERATION,
        "primary",
        before_snapshot);
    return edit_report_note_operation_slot_parameters(
        report,
        NMO_EDIT_OP_REMOVE_OPERATION,
        in1_parameter_id,
        in2_parameter_id,
        out_parameter_id);
}

static nmo_status_t edit_apply_set_data_cell(const edit_apply_env_t *env)
{
    nmo_script_edit_tx_t *tx = env->tx;
    const nmo_edit_op_t *op = env->op;
    nmo_edit_report_t *report = env->report;

    uint32_t before_type = 0u;
    const nmo_dataarray_cell_t *before_cell = edit_plan_get_data_cell(
        tx,
        op->data.data_cell.dataarray_id,
        op->data.data_cell.row,
        op->data.data_cell.col,
        &before_type);
    nmo_dataarray_cell_t before_cell_copy;
    const nmo_dataarray_cell_t *before_snapshot = NULL;
    if (before_cell != NULL) {
        before_cell_copy = *before_cell;
        before_snapshot = &before_cell_copy;
    }
    nmo_status_t rc = nmo_object_edit_set_dataarray_cell(
        env->edit,
        op->data.data_cell.dataarray_id,
        op->data.data_cell.row,
        op->data.data_cell.col,
        op->data.data_cell.value);
    if (rc != NMO_OK) {
        return rc;
    }
    NMO_RETURN_IF_ERROR(nmo_edit_report_add_changed_object(
        report,
        op->data.data_cell.dataarray_id,
        NMO_EDIT_OP_SET_DATA_CELL,
        "data_cell"));
    edit_report_set_data_cell_before(
        report->changed_objects,
        report->changed_object_count,
        op->data.data_cell.dataarray_id,
        NMO_EDIT_OP_SET_DATA_CELL,
        "data_cell",
        op->data.data_cell.row,
        op->data.data_cell.col,
        before_type,
        before_snapshot);
    uint32_t after_type = 0u;
    const nmo_dataarray_cell_t *after_cell = edit_plan_get_data_cell(
        tx,
        op->data.data_cell.dataarray_id,
        op->data.data_cell.row,
        op->data.data_cell.col,
        &after_type);
    edit_report_set_data_cell_after(
        report->changed_objects,
        report->changed_object_count,
        op->data.data_cell.dataarray_id,
        NMO_EDIT_OP_SET_DATA_CELL,
        "data_cell",
        op->data.data_cell.row,
        op->data.data_cell.col,
        after_type,
        after_cell);
    return NMO_OK;
}

nmo_status_t edit_executor_apply_param_op(
    const edit_apply_env_t *env,
    bool *out_handled)
{
    *out_handled = true;
    switch (env->op->kind) {
    case NMO_EDIT_OP_SET_PARAMETER_VALUE:
        return edit_apply_set_parameter_value(env);
    case NMO_EDIT_OP_SET_PARAMETER_BYTES:
    case NMO_EDIT_OP_SET_PARAMETER_SUBCHUNK:
        return edit_apply_set_parameter_bytes(env);
    case NMO_EDIT_OP_SET_PARAMETER_TYPE:
        return edit_apply_set_parameter_type(env);
    case NMO_EDIT_OP_COPY_PARAMETER_VALUE:
    case NMO_EDIT_OP_LIST_PARAMETER:
    case NMO_EDIT_OP_SET_PARAMETER_OBJECT:
        return edit_apply_param_copy_op(env);
    case NMO_EDIT_OP_ADD_PARAMETER:
        return edit_apply_add_parameter(env);
    case NMO_EDIT_OP_CONNECT_PARAMETER:
        return edit_apply_connect_parameter(env);
    case NMO_EDIT_OP_DISCONNECT_PARAMETER:
        return edit_apply_disconnect_parameter(env);
    case NMO_EDIT_OP_REMOVE_PARAMETER:
        return edit_apply_remove_parameter(env);
    case NMO_EDIT_OP_ADD_OPERATION:
        return edit_apply_add_operation(env);
    case NMO_EDIT_OP_REWIRE_OPERATION:
        return edit_apply_rewire_operation(env);
    case NMO_EDIT_OP_REMOVE_OPERATION:
        return edit_apply_remove_operation(env);
    case NMO_EDIT_OP_SET_DATA_CELL:
        return edit_apply_set_data_cell(env);
    default:
        *out_handled = false;
        return NMO_OK;
    }
}
