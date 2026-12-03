/**
 * @file edit_plan_report_impacts.c
 * @brief Edit report before/after snapshots and entity impact collectors.
 */

#include "edit_plan_internal.h"

#include <stdio.h>

static void edit_report_set_control_link_snapshot(
    nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role,
    bool after,
    nmo_object_id_t from_io_id,
    nmo_object_id_t to_io_id,
    uint32_t activation_delay)
{
    nmo_edit_object_impact_t *impact =
        edit_report_find_impact(items, count, id, cause, role);
    if (impact == NULL) {
        return;
    }
    if (after) {
        impact->has_control_link_after = true;
        impact->after_from_io_id = from_io_id;
        impact->after_to_io_id = to_io_id;
        impact->after_activation_delay = activation_delay;
    } else {
        impact->has_control_link_before = true;
        impact->before_from_io_id = from_io_id;
        impact->before_to_io_id = to_io_id;
        impact->before_activation_delay = activation_delay;
    }
}

void edit_report_set_control_link_after(
    nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role,
    nmo_object_id_t from_io_id,
    nmo_object_id_t to_io_id,
    uint32_t activation_delay)
{
    edit_report_set_control_link_snapshot(
        items, count, id, cause, role, true,
        from_io_id, to_io_id, activation_delay);
}

void edit_report_set_control_link_before(
    nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role,
    nmo_object_id_t from_io_id,
    nmo_object_id_t to_io_id,
    uint32_t activation_delay)
{
    edit_report_set_control_link_snapshot(
        items, count, id, cause, role, false,
        from_io_id, to_io_id, activation_delay);
}

static void edit_report_set_parameter_edge_snapshot(
    nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role,
    bool after,
    nmo_object_id_t source_parameter_id,
    nmo_object_id_t target_parameter_id)
{
    nmo_edit_object_impact_t *impact =
        edit_report_find_impact(items, count, id, cause, role);
    if (impact == NULL) {
        return;
    }
    if (after) {
        impact->has_parameter_edge_after = true;
        impact->after_source_parameter_id = source_parameter_id;
        impact->after_target_parameter_id = target_parameter_id;
    } else {
        impact->has_parameter_edge_before = true;
        impact->before_source_parameter_id = source_parameter_id;
        impact->before_target_parameter_id = target_parameter_id;
    }
}

void edit_report_set_parameter_edge_before(
    nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role,
    nmo_object_id_t source_parameter_id,
    nmo_object_id_t target_parameter_id)
{
    edit_report_set_parameter_edge_snapshot(
        items, count, id, cause, role, false,
        source_parameter_id, target_parameter_id);
}

void edit_report_set_parameter_edge_after(
    nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role,
    nmo_object_id_t source_parameter_id,
    nmo_object_id_t target_parameter_id)
{
    edit_report_set_parameter_edge_snapshot(
        items, count, id, cause, role, true,
        source_parameter_id, target_parameter_id);
}

static void edit_report_set_operation_slot_snapshot(
    nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role,
    bool after,
    const nmo_parameteroperation_state_t *state)
{
    nmo_edit_object_impact_t *impact =
        edit_report_find_impact(items, count, id, cause, role);
    if (impact == NULL || state == NULL) {
        return;
    }
    const nmo_object_id_t in1_id =
        state->has_in1 ? nmo_parameteroperation_in1_id(state) : 0u;
    const nmo_object_id_t in2_id =
        state->has_in2 ? nmo_parameteroperation_in2_id(state) : 0u;
    const nmo_object_id_t out_id =
        state->has_out ? nmo_parameteroperation_out_id(state) : 0u;
    if (after) {
        impact->has_operation_slot_after = true;
        impact->after_operation_guid = state->operation_guid;
        impact->after_in1_parameter_id = in1_id;
        impact->after_has_in1_parameter = in1_id != 0u;
        impact->after_in2_parameter_id = in2_id;
        impact->after_has_in2_parameter = in2_id != 0u;
        impact->after_out_parameter_id = out_id;
        impact->after_has_out_parameter = out_id != 0u;
    } else {
        impact->has_operation_slot_before = true;
        impact->before_operation_guid = state->operation_guid;
        impact->before_in1_parameter_id = in1_id;
        impact->before_has_in1_parameter = in1_id != 0u;
        impact->before_in2_parameter_id = in2_id;
        impact->before_has_in2_parameter = in2_id != 0u;
        impact->before_out_parameter_id = out_id;
        impact->before_has_out_parameter = out_id != 0u;
    }
}

void edit_report_set_operation_slot_before(
    nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role,
    const nmo_parameteroperation_state_t *state)
{
    edit_report_set_operation_slot_snapshot(
        items, count, id, cause, role, false, state);
}

void edit_report_set_operation_slot_after(
    nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role,
    const nmo_parameteroperation_state_t *state)
{
    edit_report_set_operation_slot_snapshot(
        items, count, id, cause, role, true, state);
}

static void edit_plan_format_data_cell_value(
    const nmo_dataarray_cell_t *cell,
    uint32_t type,
    char *buffer,
    size_t buffer_size)
{
    if (buffer == NULL || buffer_size == 0u) {
        return;
    }
    buffer[0] = '\0';
    if (cell == NULL) {
        return;
    }
    switch ((CK_ARRAYTYPE)type) {
    case CKARRAYTYPE_INT:
        snprintf(buffer, buffer_size, "%d", cell->int_value);
        break;
    case CKARRAYTYPE_FLOAT:
        snprintf(buffer, buffer_size, "%.9g", (double)cell->float_value);
        break;
    case CKARRAYTYPE_STRING:
        snprintf(buffer, buffer_size, "%s",
                 cell->string_value ? cell->string_value : "");
        break;
    case CKARRAYTYPE_OBJECT:
        snprintf(buffer, buffer_size, "%u",
                 nmo_ref_serialized_id(&cell->object_ref));
        break;
    case CKARRAYTYPE_PARAMETER:
        snprintf(buffer, buffer_size, "%u",
                 nmo_ref_serialized_id(&cell->parameter.ref));
        break;
    default:
        break;
    }
}

static void edit_report_set_interface_snapshot(
    nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role,
    bool after,
    const nmo_behavior_state_t *state)
{
    nmo_edit_object_impact_t *impact =
        edit_report_find_impact(items, count, id, cause, role);
    if (impact == NULL || state == NULL) {
        return;
    }
    const bool has_chunk = state->interface_chunk != NULL;
    const bool has_data = state->interface_data != NULL;
    const uint32_t version =
        state->interface_data != NULL ? state->interface_data->version : 0u;
    const uint32_t sub_count =
        state->interface_data != NULL ? (uint32_t)state->interface_data->sub_count : 0u;
    if (after) {
        impact->has_interface_after = true;
        impact->after_interface_behavior_id = id;
        impact->after_has_interface = state->has_interface;
        impact->after_has_interface_chunk = has_chunk;
        impact->after_has_interface_data = has_data;
        impact->after_interface_ids_are_runtime =
            state->interface_ids_are_runtime;
        impact->after_interface_version = version;
        impact->after_interface_sub_count = sub_count;
    } else {
        impact->has_interface_before = true;
        impact->before_interface_behavior_id = id;
        impact->before_has_interface = state->has_interface;
        impact->before_has_interface_chunk = has_chunk;
        impact->before_has_interface_data = has_data;
        impact->before_interface_ids_are_runtime =
            state->interface_ids_are_runtime;
        impact->before_interface_version = version;
        impact->before_interface_sub_count = sub_count;
    }
}

void edit_report_set_interface_before(
    nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role,
    const nmo_behavior_state_t *state)
{
    edit_report_set_interface_snapshot(
        items, count, id, cause, role, false, state);
}

void edit_report_set_interface_after(
    nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role,
    const nmo_behavior_state_t *state)
{
    edit_report_set_interface_snapshot(
        items, count, id, cause, role, true, state);
}

static void edit_report_set_data_cell_snapshot(
    nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role,
    bool after,
    uint32_t row,
    uint32_t col,
    uint32_t type,
    const nmo_dataarray_cell_t *cell)
{
    nmo_edit_object_impact_t *impact =
        edit_report_find_impact(items, count, id, cause, role);
    if (impact == NULL || cell == NULL) {
        return;
    }
    if (after) {
        impact->has_data_cell_after = true;
        impact->after_data_cell_row = row;
        impact->after_data_cell_col = col;
        impact->after_data_cell_type = type;
        edit_plan_format_data_cell_value(
            cell, type, impact->after_data_cell_value,
            sizeof(impact->after_data_cell_value));
    } else {
        impact->has_data_cell_before = true;
        impact->before_data_cell_row = row;
        impact->before_data_cell_col = col;
        impact->before_data_cell_type = type;
        edit_plan_format_data_cell_value(
            cell, type, impact->before_data_cell_value,
            sizeof(impact->before_data_cell_value));
    }
}

void edit_report_set_data_cell_before(
    nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role,
    uint32_t row,
    uint32_t col,
    uint32_t type,
    const nmo_dataarray_cell_t *cell)
{
    edit_report_set_data_cell_snapshot(
        items, count, id, cause, role, false, row, col, type, cell);
}

void edit_report_set_data_cell_after(
    nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role,
    uint32_t row,
    uint32_t col,
    uint32_t type,
    const nmo_dataarray_cell_t *cell)
{
    edit_report_set_data_cell_snapshot(
        items, count, id, cause, role, true, row, col, type, cell);
}

void edit_report_set_manager_entry_after(
    nmo_edit_object_impact_t *items,
    size_t count,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role,
    nmo_guid_t manager_guid,
    nmo_manager_entry_schema_t schema,
    const char *key,
    const char *category,
    nmo_guid_t type_guid,
    uint32_t entry_index,
    uint32_t entry_value,
    uint32_t compatible_class_id,
    uint32_t flags,
    bool created,
    bool manager_chunk_changed)
{
    nmo_edit_object_impact_t *impact =
        edit_report_find_impact(items, count, id, cause, role);
    if (impact == NULL) {
        return;
    }
    impact->has_manager_entry_after = true;
    impact->after_manager_guid = manager_guid;
    impact->after_manager_entry_schema = schema;
    if (key != NULL) {
        snprintf(impact->after_manager_entry_key,
                 sizeof(impact->after_manager_entry_key),
                 "%s",
                 key);
    }
    if (category != NULL) {
        snprintf(impact->after_manager_entry_category,
                 sizeof(impact->after_manager_entry_category),
                 "%s",
                 category);
    }
    impact->after_manager_entry_type_guid = type_guid;
    impact->after_manager_entry_index = entry_index;
    impact->after_manager_entry_value = entry_value;
    impact->after_manager_entry_compatible_class_id = compatible_class_id;
    impact->after_manager_entry_flags = flags;
    impact->after_manager_entry_created = created;
    impact->after_manager_chunk_changed = manager_chunk_changed;
}

nmo_status_t edit_report_note_manager_entry_after(
    nmo_edit_report_t *report,
    nmo_edit_op_kind_t cause,
    const char *key,
    uint32_t entry_index,
    bool created,
    bool manager_chunk_changed)
{
    if (report == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_status_t rc = nmo_edit_report_add_changed_object(
        report, NMO_EDIT_MANAGER_ENTRY_IMPACT_ID, cause, "manager_entry");
    if (rc != NMO_OK) {
        return rc;
    }
    edit_report_set_manager_entry_after(
        report->changed_objects,
        report->changed_object_count,
        NMO_EDIT_MANAGER_ENTRY_IMPACT_ID,
        cause,
        "manager_entry",
        NMO_MANAGER_GUID_MESSAGE,
        NMO_MANAGER_ENTRY_SCHEMA_MESSAGE,
        key,
        NULL,
        (nmo_guid_t){0},
        entry_index,
        entry_index,
        0u,
        0u,
        created,
        manager_chunk_changed);
    return NMO_OK;
}

nmo_status_t edit_report_note_created_objects(
    nmo_edit_report_t *report,
    const nmo_object_id_t *ids,
    size_t count,
    nmo_edit_op_kind_t cause,
    const char *role)
{
    if (report == NULL || ids == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    for (size_t i = 0; i < count; ++i) {
        NMO_RETURN_IF_ERROR(nmo_edit_report_add_created_object(
            report, ids[i], cause, role));
    }
    return NMO_OK;
}

static nmo_status_t edit_report_add_changed_ids(
    nmo_edit_report_t *report,
    const nmo_object_id_t *ids,
    size_t count,
    nmo_edit_op_kind_t cause,
    const char *role)
{
    if (report == NULL) {
        return NMO_OK;
    }
    for (size_t i = 0; i < count; ++i) {
        if (ids[i] != 0u) {
            NMO_RETURN_IF_ERROR(nmo_edit_report_add_changed_object(
                report, ids[i], cause, role));
        }
    }
    return NMO_OK;
}

nmo_status_t edit_report_note_operation_slot_parameters(
    nmo_edit_report_t *report,
    nmo_edit_op_kind_t cause,
    nmo_object_id_t in1_parameter_id,
    nmo_object_id_t in2_parameter_id,
    nmo_object_id_t out_parameter_id)
{
    const nmo_object_id_t ids[] = {
        in1_parameter_id,
        in2_parameter_id,
        out_parameter_id,
    };
    return edit_report_add_changed_ids(
        report, ids, sizeof(ids) / sizeof(ids[0]), cause,
        "operation_slot_parameter");
}

nmo_status_t edit_report_note_control_link_endpoints(
    nmo_edit_report_t *report,
    nmo_edit_op_kind_t cause,
    nmo_object_id_t from_io_id,
    nmo_object_id_t to_io_id)
{
    const nmo_object_id_t ids[] = {from_io_id, to_io_id};
    return edit_report_add_changed_ids(
        report, ids, sizeof(ids) / sizeof(ids[0]), cause,
        "control_link_endpoint");
}

nmo_status_t edit_report_note_io_detach_impacts(
    nmo_script_edit_tx_t *tx,
    nmo_edit_report_t *report,
    nmo_edit_op_kind_t cause,
    nmo_object_id_t io_id)
{
    if (tx == NULL || report == NULL || io_id == 0u) {
        return NMO_OK;
    }

    nmo_object_repository_t *repo =
        nmo_document_internal_repository(nmo_script_edit_document(tx));
    const nmo_type_registry_t *registry =
        nmo_document_internal_type_registry(nmo_script_edit_document(tx));
    if (repo == NULL || registry == NULL) {
        return NMO_OK;
    }

    const size_t object_count = nmo_object_repository_get_count(repo);
    for (size_t i = 0u; i < object_count; ++i) {
        nmo_object_t *behavior_obj = nmo_object_repository_get_by_index(repo, i);
        nmo_behavior_state_t *behavior_state = (nmo_behavior_state_t *)
            edit_plan_get_typed_object_state(
                registry,
                behavior_obj,
                NMO_CID_BEHAVIOR,
                CKPGUID_BEHAVIOR);
        for (size_t j = 0u; behavior_state != NULL &&
                            j < behavior_state->sub_behavior_links.count; ++j) {
            nmo_object_id_t link_id = nmo_behavior_ref_array_get_id(
                &behavior_state->sub_behavior_links, j);
            if (link_id == 0u) {
                continue;
            }
            nmo_object_t *link_obj =
                nmo_object_repository_find_by_id(repo, link_id);
            const nmo_behaviorlink_state_t *link_state =
                (const nmo_behaviorlink_state_t *)
                    edit_plan_get_typed_object_state(
                        registry,
                        link_obj,
                        NMO_CID_BEHAVIORLINK,
                        CKPGUID_BEHAVIORLINK);
            if (link_state == NULL ||
                (nmo_behaviorlink_in_io_id(link_state) != io_id &&
                 nmo_behaviorlink_out_io_id(link_state) != io_id)) {
                continue;
            }
            NMO_RETURN_IF_ERROR(nmo_edit_report_add_deleted_object(
                report,
                link_id,
                cause,
                "detached_control_link"));
            NMO_RETURN_IF_ERROR(edit_report_note_control_link_endpoints(
                report,
                cause,
                nmo_behaviorlink_in_io_id(link_state),
                nmo_behaviorlink_out_io_id(link_state)));
        }
    }

    return NMO_OK;
}

nmo_status_t edit_report_note_parameter_edge_source(
    nmo_edit_report_t *report,
    nmo_edit_op_kind_t cause,
    nmo_object_id_t source_parameter_id)
{
    if (report == NULL || source_parameter_id == 0u) {
        return NMO_OK;
    }
    return nmo_edit_report_add_changed_object(
        report,
        source_parameter_id,
        cause,
        "parameter_edge_source");
}

nmo_status_t edit_report_note_parameter_detach_impacts(
    nmo_script_edit_tx_t *tx,
    nmo_edit_report_t *report,
    nmo_edit_op_kind_t cause,
    nmo_object_id_t parameter_id)
{
    if (tx == NULL || report == NULL || parameter_id == 0u) {
        return NMO_OK;
    }

    nmo_object_repository_t *repo =
        nmo_document_internal_repository(nmo_script_edit_document(tx));
    const nmo_type_registry_t *registry =
        nmo_document_internal_type_registry(nmo_script_edit_document(tx));
    if (repo == NULL || registry == NULL) {
        return NMO_OK;
    }

    const size_t object_count = nmo_object_repository_get_count(repo);
    for (size_t i = 0; i < object_count; ++i) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        if (object == NULL) {
            continue;
        }

        void *connection_state = NULL;
        switch (edit_plan_get_parameter_connection_state(
            registry, object, &connection_state)) {
        case NMO_CID_PARAMETERIN: {
            const nmo_parameterin_state_t *state =
                (const nmo_parameterin_state_t *)connection_state;
            if (nmo_parameterin_source_id(state) == parameter_id) {
                NMO_RETURN_IF_ERROR(nmo_edit_report_add_changed_object(
                    report,
                    nmo_object_get_id(object),
                    cause,
                    "parameter_edge_target"));
            }
            break;
        }
        case NMO_CID_PARAMETEROPERATION: {
            const nmo_parameteroperation_state_t *state =
                (const nmo_parameteroperation_state_t *)connection_state;

            if ((state->has_in1 && nmo_parameteroperation_in1_id(state) == parameter_id) ||
                (state->has_in2 && nmo_parameteroperation_in2_id(state) == parameter_id) ||
                (state->has_out && nmo_parameteroperation_out_id(state) == parameter_id)) {
                NMO_RETURN_IF_ERROR(nmo_edit_report_add_changed_object(
                    report,
                    nmo_object_get_id(object),
                    cause,
                    "operation_slot_owner"));
            }
            break;
        }
        default:
            break;
        }
    }

    return NMO_OK;
}

nmo_status_t edit_report_note_operation_slot_deleted_objects(
    nmo_script_edit_tx_t *tx,
    nmo_edit_report_t *report,
    nmo_edit_op_kind_t cause,
    const nmo_parameteroperation_state_t *operation)
{
    if (tx == NULL || report == NULL || operation == NULL) {
        return NMO_OK;
    }

    const nmo_object_id_t slot_ids[] = {
        nmo_parameteroperation_in1_id(operation),
        nmo_parameteroperation_in2_id(operation),
        nmo_parameteroperation_out_id(operation),
    };
    const nmo_class_id_t slot_classes[] = {
        NMO_CID_PARAMETERIN,
        NMO_CID_PARAMETERIN,
        NMO_CID_PARAMETEROUT,
    };
    const nmo_guid_t slot_guids[] = {
        CKPGUID_PARAMETERIN,
        CKPGUID_PARAMETERIN,
        CKPGUID_PARAMETEROUT,
    };
    for (size_t i = 0u; i < sizeof(slot_ids) / sizeof(slot_ids[0]); ++i) {
        if (slot_ids[i] == 0u ||
            edit_plan_get_object_state(
                tx, slot_ids[i], slot_classes[i], slot_guids[i]) == NULL) {
            continue;
        }
        NMO_RETURN_IF_ERROR(nmo_edit_report_add_deleted_object(
            report, slot_ids[i], cause, "operation_slot"));
    }
    return NMO_OK;
}

nmo_status_t edit_report_note_behavior_owned_deleted_objects(
    nmo_script_edit_tx_t *tx,
    nmo_edit_report_t *report,
    nmo_edit_op_kind_t cause,
    nmo_object_id_t behavior_id)
{
    if (tx == NULL || report == NULL || behavior_id == 0u) {
        return NMO_OK;
    }

    const nmo_behavior_state_t *state =
        edit_plan_get_behavior_state(tx, behavior_id);
    if (state == NULL) {
        return NMO_OK;
    }

    for (size_t i = 0u; i < state->operations.count; ++i) {
        const nmo_object_id_t operation_id =
            nmo_behavior_ref_array_get_id(&state->operations, i);
        const nmo_parameteroperation_state_t *operation =
            edit_plan_get_operation_state(tx, operation_id);
        if (operation == NULL) {
            continue;
        }

        NMO_RETURN_IF_ERROR(edit_report_note_operation_slot_deleted_objects(
            tx, report, cause, operation));
    }

    const nmo_object_id_t target_parameter_id =
        nmo_behavior_target_parameter_id(state);
    if (target_parameter_id != 0u) {
        NMO_RETURN_IF_ERROR(nmo_edit_report_add_deleted_object(
            report,
            target_parameter_id,
            cause,
            "target_parameter"));
    }

    const struct {
        const nmo_array_t *array;
        const char *role;
    } owned_arrays[] = {
        { &state->inputs, "owned_io" },
        { &state->outputs, "owned_io" },
        { &state->in_parameters, "owned_parameter" },
        { &state->out_parameters, "owned_parameter" },
        { &state->local_parameters, "owned_parameter" },
        { &state->operations, "owned_operation" },
        { &state->sub_behavior_links, "owned_link" },
    };

    for (size_t i = 0u; i < sizeof(owned_arrays) / sizeof(owned_arrays[0]); ++i) {
        const nmo_array_t *array = owned_arrays[i].array;
        for (size_t j = 0u; array != NULL && j < array->count; ++j) {
            nmo_object_id_t id = nmo_behavior_ref_array_get_id(array, j);
            if (id == 0u) {
                continue;
            }
            NMO_RETURN_IF_ERROR(nmo_edit_report_add_deleted_object(
                report,
                id,
                cause,
                owned_arrays[i].role));
        }
    }

    for (size_t i = 0u; i < state->sub_behaviors.count; ++i) {
        nmo_object_id_t sub_id = nmo_behavior_ref_array_get_id(
            &state->sub_behaviors, i);
        if (sub_id == 0u) {
            continue;
        }
        NMO_RETURN_IF_ERROR(nmo_edit_report_add_deleted_object(
            report,
            sub_id,
            cause,
            "owned_node"));
        NMO_RETURN_IF_ERROR(edit_report_note_behavior_owned_deleted_objects(
            tx,
            report,
            cause,
            sub_id));
    }

    return NMO_OK;
}

nmo_status_t edit_report_note_behavior_io_detach_impacts(
    nmo_script_edit_tx_t *tx,
    nmo_edit_report_t *report,
    nmo_edit_op_kind_t cause,
    nmo_object_id_t behavior_id)
{
    if (tx == NULL || report == NULL || behavior_id == 0u) {
        return NMO_OK;
    }

    const nmo_behavior_state_t *state =
        edit_plan_get_behavior_state(tx, behavior_id);
    if (state == NULL) {
        return NMO_OK;
    }

    const nmo_array_t *io_arrays[] = {
        &state->inputs,
        &state->outputs,
    };
    for (size_t i = 0u; i < sizeof(io_arrays) / sizeof(io_arrays[0]); ++i) {
        const nmo_array_t *array = io_arrays[i];
        for (size_t j = 0u; array != NULL && j < array->count; ++j) {
            nmo_object_id_t id = nmo_behavior_ref_array_get_id(array, j);
            if (id == 0u) {
                continue;
            }
            NMO_RETURN_IF_ERROR(edit_report_note_io_detach_impacts(
                tx, report, cause, id));
        }
    }

    return NMO_OK;
}

nmo_status_t edit_report_note_behavior_parameter_detach_impacts(
    nmo_script_edit_tx_t *tx,
    nmo_edit_report_t *report,
    nmo_edit_op_kind_t cause,
    nmo_object_id_t behavior_id)
{
    if (tx == NULL || report == NULL || behavior_id == 0u) {
        return NMO_OK;
    }

    const nmo_behavior_state_t *state =
        edit_plan_get_behavior_state(tx, behavior_id);
    if (state == NULL) {
        return NMO_OK;
    }

    const nmo_array_t *param_arrays[] = {
        &state->in_parameters,
        &state->out_parameters,
        &state->local_parameters,
    };
    for (size_t i = 0u; i < sizeof(param_arrays) / sizeof(param_arrays[0]); ++i) {
        const nmo_array_t *array = param_arrays[i];
        for (size_t j = 0u; array != NULL && j < array->count; ++j) {
            nmo_object_id_t id = nmo_behavior_ref_array_get_id(array, j);
            if (id == 0u) {
                continue;
            }
            nmo_object_id_t source_id =
                edit_plan_get_parameterin_source(tx, id);
            NMO_RETURN_IF_ERROR(edit_report_note_parameter_edge_source(
                report, cause, source_id));
            NMO_RETURN_IF_ERROR(edit_report_note_parameter_detach_impacts(
                tx, report, cause, id));
        }
    }

    const nmo_object_id_t target_parameter_id =
        nmo_behavior_target_parameter_id(state);
    if (target_parameter_id != 0u) {
        nmo_object_id_t source_id =
            edit_plan_get_parameterin_source(tx, target_parameter_id);
        NMO_RETURN_IF_ERROR(edit_report_note_parameter_edge_source(
            report, cause, source_id));
        NMO_RETURN_IF_ERROR(edit_report_note_parameter_detach_impacts(
            tx, report, cause, target_parameter_id));
    }

    return NMO_OK;
}

static nmo_status_t edit_report_note_fold_parameter_edge(
    nmo_edit_report_t *report,
    nmo_object_id_t source_parameter_id,
    nmo_object_id_t target_parameter_id)
{
    NMO_RETURN_IF_ERROR(nmo_edit_report_add_changed_object(
        report,
        source_parameter_id,
        NMO_EDIT_OP_FOLD,
        "boundary_parameter_source"));
    return nmo_edit_report_add_changed_object(
        report,
        target_parameter_id,
        NMO_EDIT_OP_FOLD,
        "boundary_parameter_target");
}

nmo_status_t edit_report_note_fold_impact(
    nmo_edit_report_t *report,
    const nmo_behavior_fold_report_t *fold_report,
    nmo_object_id_t parent_id)
{
    if (report == NULL || fold_report == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    NMO_RETURN_IF_ERROR(nmo_edit_report_add_changed_object(
        report, parent_id, NMO_EDIT_OP_FOLD, "parent"));
    NMO_RETURN_IF_ERROR(nmo_edit_report_add_changed_object(
        report, fold_report->anchor_id, NMO_EDIT_OP_FOLD, "anchor"));

    for (size_t i = 0; i < fold_report->selected_node_count; ++i) {
        NMO_RETURN_IF_ERROR(nmo_edit_report_add_changed_object(
            report,
            fold_report->selected_nodes[i],
            NMO_EDIT_OP_FOLD,
            "selected_node"));
    }
    for (size_t i = 0; i < fold_report->nodes_to_delete_count; ++i) {
        NMO_RETURN_IF_ERROR(nmo_edit_report_add_deleted_object(
            report,
            fold_report->nodes_to_delete[i],
            NMO_EDIT_OP_FOLD,
            "folded_node"));
    }
    for (size_t i = 0; i < fold_report->control_links_to_delete_count; ++i) {
        NMO_RETURN_IF_ERROR(nmo_edit_report_add_deleted_object(
            report,
            fold_report->control_links_to_delete[i].link_id,
            NMO_EDIT_OP_FOLD,
            "folded_control_link"));
    }

    const nmo_behavior_boundary_t *boundary = &fold_report->boundary;
    for (size_t i = 0; i < boundary->control_in_count; ++i) {
        NMO_RETURN_IF_ERROR(nmo_edit_report_add_changed_object(
            report,
            boundary->control_in[i].link_id,
            NMO_EDIT_OP_FOLD,
            "boundary_control_link"));
    }
    for (size_t i = 0; i < boundary->control_out_count; ++i) {
        NMO_RETURN_IF_ERROR(nmo_edit_report_add_changed_object(
            report,
            boundary->control_out[i].link_id,
            NMO_EDIT_OP_FOLD,
            "boundary_control_link"));
    }
    for (size_t i = 0; i < boundary->parameter_in_count; ++i) {
        NMO_RETURN_IF_ERROR(edit_report_note_fold_parameter_edge(
            report,
            boundary->parameter_in[i].source_parameter_id,
            boundary->parameter_in[i].target_parameter_id));
    }
    for (size_t i = 0; i < boundary->parameter_out_count; ++i) {
        NMO_RETURN_IF_ERROR(edit_report_note_fold_parameter_edge(
            report,
            boundary->parameter_out[i].source_parameter_id,
            boundary->parameter_out[i].target_parameter_id));
    }
    return NMO_OK;
}
