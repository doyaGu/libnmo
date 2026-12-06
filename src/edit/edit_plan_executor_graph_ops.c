/**
 * @file edit_plan_executor_graph_ops.c
 * @brief Execution handlers for graph, node, IO, control-link, and interface ops.
 */

#include "edit_plan_executor_internal.h"

#include <stdlib.h>

/* Give a copy its original's layout, naming the copies the plan's other
 * copy_interface steps pair (subtrees copied together), whichever step comes
 * first: those whose copies exist by now */
static nmo_status_t edit_apply_copy_interface(
    const edit_apply_env_t *env,
    nmo_object_id_t target_id,
    nmo_object_id_t source_id)
{
    size_t count = env->plan != NULL ? nmo_edit_plan_count(env->plan) : 0u;
    nmo_object_id_t *others = count > 0u
        ? (nmo_object_id_t *)calloc(count * 2u, sizeof(*others))
        : NULL;
    if (count > 0u && others == NULL) {
        return NMO_ERR_NOMEM;
    }
    size_t other_count = 0u;
    for (size_t i = 0u; i < count; ++i) {
        const nmo_edit_op_t *other = nmo_edit_plan_get(env->plan, i);
        if (i == env->op_index || other == NULL ||
            other->kind != NMO_EDIT_OP_COPY_INTERFACE) {
            continue;
        }
        nmo_object_id_t other_target = other->primary_id;
        nmo_object_id_t other_source = other->data.copy_value.source_id;
        const nmo_edit_handle_ref_t *refs[2] = {
            &other->data.copy_value.target_ref,
            &other->data.copy_value.source_ref,
        };
        nmo_object_id_t *ids[2] = {&other_target, &other_source};
        bool resolved = true;
        for (size_t k = 0u; k < 2u && resolved; ++k) {
            if (refs[k]->has_ref) {
                /* only what a step already run made */
                resolved = refs[k]->operation_index < env->op_index &&
                    edit_report_resolve_operation_handle(
                        env->report,
                        refs[k]->operation_index,
                        refs[k]->handle_name,
                        ids[k]) == NMO_OK;
            }
        }
        if (resolved && other_target != 0u && other_source != 0u) {
            others[2u * other_count] = other_target;
            others[2u * other_count + 1u] = other_source;
            other_count++;
        }
    }
    nmo_status_t status = nmo_script_edit_copy_interface_ex(
        env->tx, target_id, source_id, others, other_count);
    free(others);
    return status;
}

static nmo_status_t edit_apply_graph_copy_op(const edit_apply_env_t *env)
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
    if (op->kind == NMO_EDIT_OP_COPY_INTERFACE) {
        return edit_apply_copy_interface(env, target_id, source_id);
    }
    if (op->kind == NMO_EDIT_OP_MOVE_NODE) {
        return nmo_script_edit_move_node(env->tx, target_id, source_id);
    }
    return nmo_script_edit_copy_attributes(env->tx, target_id, source_id);
}

static nmo_status_t edit_apply_set_attributes(const edit_apply_env_t *env)
{
    const nmo_edit_op_t *op = env->op;
    nmo_object_id_t target_id = 0u;
    NMO_RETURN_IF_ERROR(edit_apply_resolve_ref(
        env, op->primary_id, &op->data.set_attributes.target_ref, &target_id));
    if (env->out_result_id != NULL) {
        *env->out_result_id = target_id;
    }
    return nmo_script_edit_set_attributes(
        env->tx, target_id, &op->data.set_attributes.attributes);
}

/* Give a copy of a subtree of another file its original's layouts, naming
 * the copies the plan's other set_interface steps run by now pair too
 * (subtrees copied together) */
static nmo_status_t edit_apply_set_interface(const edit_apply_env_t *env)
{
    const nmo_edit_op_t *op = env->op;
    nmo_object_id_t target_id = 0u;
    NMO_RETURN_IF_ERROR(edit_apply_resolve_ref(
        env, op->primary_id, &op->data.set_interface.node_ref, &target_id));
    if (env->out_result_id != NULL) {
        *env->out_result_id = target_id;
    }
    nmo_script_edit_layout_copy_t *others = env->op_index > 0u
        ? (nmo_script_edit_layout_copy_t *)calloc(env->op_index, sizeof(*others))
        : NULL;
    if (env->op_index > 0u && others == NULL) {
        return NMO_ERR_NOMEM;
    }
    size_t other_count = 0u;
    for (size_t i = 0u; i < env->op_index; ++i) {
        const nmo_edit_op_t *other = nmo_edit_plan_get(env->plan, i);
        if (other == NULL || other->kind != NMO_EDIT_OP_SET_INTERFACE) {
            continue;
        }
        nmo_object_id_t other_target = other->primary_id;
        const nmo_edit_handle_ref_t *ref = &other->data.set_interface.node_ref;
        if (ref->has_ref &&
            edit_report_resolve_operation_handle(
                env->report,
                ref->operation_index,
                ref->handle_name,
                &other_target) != NMO_OK) {
            continue;
        }
        if (other_target != 0u) {
            others[other_count].target_id = other_target;
            others[other_count].labels = other->data.set_interface.labels;
            others[other_count].label_count = other->data.set_interface.label_count;
            other_count++;
        }
    }
    nmo_status_t status = nmo_script_edit_set_interface(
        env->tx,
        target_id,
        op->data.set_interface.layouts,
        op->data.set_interface.layout_size,
        op->data.set_interface.labels,
        op->data.set_interface.label_count,
        others,
        other_count);
    free(others);
    return status;
}

static nmo_status_t edit_apply_add_graph(const edit_apply_env_t *env)
{
    const nmo_edit_op_t *op = env->op;
    nmo_object_id_t parent_id = 0u;
    NMO_RETURN_IF_ERROR(edit_apply_resolve_ref(
        env,
        op->data.add_node.parent_behavior_id,
        &op->data.add_node.parent_ref,
        &parent_id));
    return nmo_script_edit_add_graph(
        env->tx, parent_id, op->data.add_node.name, env->out_result_id);
}

static nmo_status_t edit_apply_add_node(const edit_apply_env_t *env)
{
    nmo_script_edit_tx_t *tx = env->tx;
    const nmo_edit_op_t *op = env->op;
    nmo_object_id_t *out_result_id = env->out_result_id;
    nmo_object_id_t parent_id = 0u;
    NMO_RETURN_IF_ERROR(edit_apply_resolve_ref(
        env,
        op->data.add_node.parent_behavior_id,
        &op->data.add_node.parent_ref,
        &parent_id));

    nmo_script_edit_add_node_options_t options = {
        .manager_entry = op->data.add_node.has_options
            ? op->data.add_node.options.manager_entry
            : nmo_manager_entry_options_default(),
        .no_defaults =
            op->data.add_node.has_options && op->data.add_node.options.no_defaults,
        .plain_settings =
            op->data.add_node.has_options && op->data.add_node.options.plain_settings,
        .exact_structure =
            op->data.add_node.has_options && op->data.add_node.options.exact_structure,
    };
    /* the inputs later steps give a value: their defaults are not looked up */
    const nmo_behavior_proto_t *proto = options.exact_structure
        ? NULL
        : nmo_behavior_registry_find(
              nmo_context_get_bb_registry(
                  nmo_document_get_context(nmo_script_edit_document(tx))),
              op->data.add_node.bb_guid);
    bool *given = NULL;
    if (proto != NULL && proto->input_param_count > 0u) {
        given = (bool *)calloc(proto->input_param_count, sizeof(*given));
        if (given == NULL) {
            return NMO_ERR_NOMEM;
        }
        for (uint32_t i = 0u; i < proto->input_param_count; ++i) {
            given[i] = edit_plan_gives_node_input(
                env->plan, env->op_index, proto, i);
        }
        options.given_inputs = given;
        options.given_input_count = proto->input_param_count;
    }
    nmo_status_t status = nmo_script_edit_add_node_ex(
        tx,
        parent_id,
        op->data.add_node.bb_guid,
        op->data.add_node.name,
        &options,
        out_result_id);
    free(given);
    return status;
}

static nmo_status_t edit_apply_remove_node(const edit_apply_env_t *env)
{
    nmo_script_edit_tx_t *tx = env->tx;
    const nmo_edit_op_t *op = env->op;
    nmo_edit_report_t *report = env->report;

    NMO_RETURN_IF_ERROR(edit_report_note_behavior_owned_deleted_objects(
        tx, report, NMO_EDIT_OP_REMOVE_NODE, op->data.remove_node.node_id));
    NMO_RETURN_IF_ERROR(edit_report_note_behavior_io_detach_impacts(
        tx, report, NMO_EDIT_OP_REMOVE_NODE, op->data.remove_node.node_id));
    NMO_RETURN_IF_ERROR(edit_report_note_behavior_parameter_detach_impacts(
        tx, report, NMO_EDIT_OP_REMOVE_NODE, op->data.remove_node.node_id));
    return nmo_script_edit_remove_node(
        tx,
        op->data.remove_node.parent_behavior_id,
        op->data.remove_node.node_id,
        op->data.remove_node.delete_flags);
}

static nmo_status_t edit_apply_add_io(const edit_apply_env_t *env)
{
    const nmo_edit_op_t *op = env->op;
    nmo_object_id_t behavior_id = 0u;
    NMO_RETURN_IF_ERROR(edit_apply_resolve_ref(
        env, op->data.add_io.behavior_id, &op->data.add_io.behavior_ref, &behavior_id));
    return nmo_script_edit_add_io(
        env->tx,
        behavior_id,
        op->data.add_io.kind,
        op->data.add_io.name,
        env->out_result_id);
}

static nmo_status_t edit_apply_rename_io(const edit_apply_env_t *env)
{
    return nmo_script_edit_rename_io(
        env->tx, env->op->data.rename_io.io_id, env->op->data.rename_io.name);
}

static nmo_status_t edit_apply_remove_io(const edit_apply_env_t *env)
{
    const nmo_edit_op_t *op = env->op;
    nmo_object_id_t io_id = 0u;
    NMO_RETURN_IF_ERROR(edit_apply_resolve_ref(
        env, op->data.remove_io.io_id, &op->data.remove_io.io_ref, &io_id));
    if (op->data.remove_io.detach_links) {
        NMO_RETURN_IF_ERROR(edit_report_note_io_detach_impacts(
            env->tx, env->report, NMO_EDIT_OP_REMOVE_IO, io_id));
    }
    return nmo_script_edit_remove_io(
        env->tx, io_id, op->data.remove_io.detach_links);
}

static nmo_status_t edit_apply_add_behavior_link(const edit_apply_env_t *env)
{
    nmo_script_edit_tx_t *tx = env->tx;
    const nmo_edit_op_t *op = env->op;
    nmo_edit_report_t *report = env->report;

    nmo_object_id_t from_io_id = op->data.add_link.from_io_id;
    nmo_object_id_t to_io_id = op->data.add_link.to_io_id;
    edit_executor_handle_slot_t slots[] = {
        {
            .ref = &op->data.add_link.from_io_ref,
            .id = &from_io_id,
            .diagnostic_code = "handle_not_found",
            .diagnostic_message =
                "Referenced edit operation output IO handle was not found",
        },
        {
            .ref = &op->data.add_link.to_io_ref,
            .id = &to_io_id,
            .diagnostic_code = "handle_not_found",
            .diagnostic_message =
                "Referenced edit operation input IO handle was not found",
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
        op->data.add_link.parent_behavior_id,
        &op->data.add_link.parent_ref,
        &parent_id));
    nmo_status_t rc = nmo_script_edit_add_behavior_link(
        tx,
        parent_id,
        from_io_id,
        to_io_id,
        op->data.add_link.activation_delay,
        env->out_result_id);
    if (rc != NMO_OK) {
        return rc;
    }
    return edit_report_note_control_link_endpoints(
        report, NMO_EDIT_OP_ADD_BEHAVIOR_LINK, from_io_id, to_io_id);
}

static nmo_status_t edit_apply_record_control_link_change(
    nmo_script_edit_tx_t *tx,
    nmo_edit_report_t *report,
    nmo_object_id_t link_id,
    nmo_edit_op_kind_t cause,
    nmo_object_id_t before_from_io_id,
    nmo_object_id_t before_to_io_id,
    uint32_t before_activation_delay)
{
    nmo_object_id_t after_from_io_id = 0u;
    nmo_object_id_t after_to_io_id = 0u;
    uint32_t after_activation_delay = 0u;
    edit_plan_get_behavior_link_endpoints(
        tx,
        link_id,
        &after_from_io_id,
        &after_to_io_id,
        &after_activation_delay);
    NMO_RETURN_IF_ERROR(nmo_edit_report_add_changed_object(
        report, link_id, cause, "primary"));
    edit_report_set_control_link_before(
        report->changed_objects,
        report->changed_object_count,
        link_id,
        cause,
        "primary",
        before_from_io_id,
        before_to_io_id,
        before_activation_delay);
    edit_report_set_control_link_after(
        report->changed_objects,
        report->changed_object_count,
        link_id,
        cause,
        "primary",
        after_from_io_id,
        after_to_io_id,
        after_activation_delay);
    return NMO_OK;
}

static nmo_status_t edit_apply_rewire_behavior_link(const edit_apply_env_t *env)
{
    nmo_script_edit_tx_t *tx = env->tx;
    const nmo_edit_op_t *op = env->op;
    nmo_edit_report_t *report = env->report;
    nmo_object_id_t from_io_id = 0u;
    nmo_object_id_t to_io_id = 0u;
    NMO_RETURN_IF_ERROR(edit_apply_resolve_ref(
        env, op->data.rewire_link.from_io_id, &op->data.rewire_link.from_io_ref,
        &from_io_id));
    NMO_RETURN_IF_ERROR(edit_apply_resolve_ref(
        env, op->data.rewire_link.to_io_id, &op->data.rewire_link.to_io_ref,
        &to_io_id));

    nmo_object_id_t before_from_io_id = 0u;
    nmo_object_id_t before_to_io_id = 0u;
    uint32_t before_activation_delay = 0u;
    edit_plan_get_behavior_link_endpoints(
        tx,
        op->data.rewire_link.link_id,
        &before_from_io_id,
        &before_to_io_id,
        &before_activation_delay);
    nmo_status_t rc = nmo_script_edit_rewire_behavior_link(
        tx, op->data.rewire_link.link_id, from_io_id, to_io_id);
    if (rc != NMO_OK) {
        return rc;
    }
    NMO_RETURN_IF_ERROR(edit_apply_record_control_link_change(
        tx,
        report,
        op->data.rewire_link.link_id,
        NMO_EDIT_OP_REWIRE_BEHAVIOR_LINK,
        before_from_io_id,
        before_to_io_id,
        before_activation_delay));
    return edit_report_note_control_link_endpoints(
        report, NMO_EDIT_OP_REWIRE_BEHAVIOR_LINK, from_io_id, to_io_id);
}

static nmo_status_t edit_apply_set_behavior_link_delay(
    const edit_apply_env_t *env)
{
    nmo_script_edit_tx_t *tx = env->tx;
    const nmo_edit_op_t *op = env->op;

    nmo_object_id_t before_from_io_id = 0u;
    nmo_object_id_t before_to_io_id = 0u;
    uint32_t before_activation_delay = 0u;
    edit_plan_get_behavior_link_endpoints(
        tx,
        op->data.set_link_delay.link_id,
        &before_from_io_id,
        &before_to_io_id,
        &before_activation_delay);
    nmo_status_t rc = nmo_script_edit_set_behavior_link_delay(
        tx,
        op->data.set_link_delay.link_id,
        op->data.set_link_delay.activation_delay);
    if (rc != NMO_OK) {
        return rc;
    }
    return edit_apply_record_control_link_change(
        tx,
        env->report,
        op->data.set_link_delay.link_id,
        NMO_EDIT_OP_SET_BEHAVIOR_LINK_DELAY,
        before_from_io_id,
        before_to_io_id,
        before_activation_delay);
}

static nmo_status_t edit_apply_remove_behavior_link(const edit_apply_env_t *env)
{
    nmo_script_edit_tx_t *tx = env->tx;
    const nmo_edit_op_t *op = env->op;
    nmo_edit_report_t *report = env->report;

    nmo_object_id_t from_io_id = 0u;
    nmo_object_id_t to_io_id = 0u;
    uint32_t activation_delay = 0u;
    edit_plan_get_behavior_link_endpoints(
        tx,
        op->data.remove_link.link_id,
        &from_io_id,
        &to_io_id,
        &activation_delay);
    NMO_RETURN_IF_ERROR(nmo_edit_report_add_deleted_object(
        report,
        op->data.remove_link.link_id,
        NMO_EDIT_OP_REMOVE_BEHAVIOR_LINK,
        "primary"));
    edit_report_set_control_link_before(
        report->deleted_objects,
        report->deleted_object_count,
        op->data.remove_link.link_id,
        NMO_EDIT_OP_REMOVE_BEHAVIOR_LINK,
        "primary",
        from_io_id,
        to_io_id,
        activation_delay);
    nmo_status_t rc = nmo_script_edit_remove_behavior_link(
        tx,
        op->data.remove_link.parent_behavior_id,
        op->data.remove_link.link_id);
    if (rc != NMO_OK) {
        return rc;
    }
    return edit_report_note_control_link_endpoints(
        report, NMO_EDIT_OP_REMOVE_BEHAVIOR_LINK, from_io_id, to_io_id);
}

static nmo_status_t edit_apply_interface_policy(const edit_apply_env_t *env)
{
    nmo_script_edit_tx_t *tx = env->tx;
    const nmo_edit_op_t *op = env->op;
    nmo_edit_report_t *report = env->report;

    const nmo_behavior_state_t *before_state = edit_plan_get_behavior_state(
        tx, op->data.interface_policy.behavior_id);
    nmo_behavior_state_t before_state_copy;
    const nmo_behavior_state_t *before_snapshot = NULL;
    if (before_state != NULL) {
        before_state_copy = *before_state;
        before_snapshot = &before_state_copy;
    }
    nmo_status_t rc = nmo_script_edit_apply_interface_policy(
        tx, op->data.interface_policy.behavior_id, op->data.interface_policy.mode);
    if (rc != NMO_OK || report == NULL) {
        return rc;
    }
    NMO_RETURN_IF_ERROR(nmo_edit_report_add_changed_object(
        report,
        op->data.interface_policy.behavior_id,
        NMO_EDIT_OP_INTERFACE_POLICY,
        "primary"));
    edit_report_set_interface_before(
        report->changed_objects,
        report->changed_object_count,
        op->data.interface_policy.behavior_id,
        NMO_EDIT_OP_INTERFACE_POLICY,
        "primary",
        before_snapshot);
    edit_report_set_interface_after(
        report->changed_objects,
        report->changed_object_count,
        op->data.interface_policy.behavior_id,
        NMO_EDIT_OP_INTERFACE_POLICY,
        "primary",
        edit_plan_get_behavior_state(
            tx, op->data.interface_policy.behavior_id));
    return NMO_OK;
}

nmo_status_t edit_executor_apply_graph_op(
    const edit_apply_env_t *env,
    bool *out_handled)
{
    *out_handled = true;
    switch (env->op->kind) {
    case NMO_EDIT_OP_SET_ATTRIBUTES:
        return edit_apply_set_attributes(env);
    case NMO_EDIT_OP_SET_INTERFACE:
        return edit_apply_set_interface(env);
    case NMO_EDIT_OP_ADD_NODE:
        return edit_apply_add_node(env);
    case NMO_EDIT_OP_ADD_GRAPH:
        return edit_apply_add_graph(env);
    case NMO_EDIT_OP_COPY_ATTRIBUTES:
    case NMO_EDIT_OP_COPY_INTERFACE:
    case NMO_EDIT_OP_MOVE_NODE:
        return edit_apply_graph_copy_op(env);
    case NMO_EDIT_OP_REMOVE_NODE:
        return edit_apply_remove_node(env);
    case NMO_EDIT_OP_ADD_IO:
        return edit_apply_add_io(env);
    case NMO_EDIT_OP_RENAME_IO:
        return edit_apply_rename_io(env);
    case NMO_EDIT_OP_REMOVE_IO:
        return edit_apply_remove_io(env);
    case NMO_EDIT_OP_ADD_BEHAVIOR_LINK:
        return edit_apply_add_behavior_link(env);
    case NMO_EDIT_OP_REWIRE_BEHAVIOR_LINK:
        return edit_apply_rewire_behavior_link(env);
    case NMO_EDIT_OP_SET_BEHAVIOR_LINK_DELAY:
        return edit_apply_set_behavior_link_delay(env);
    case NMO_EDIT_OP_REMOVE_BEHAVIOR_LINK:
        return edit_apply_remove_behavior_link(env);
    case NMO_EDIT_OP_INTERFACE_POLICY:
        return edit_apply_interface_policy(env);
    default:
        *out_handled = false;
        return NMO_OK;
    }
}
