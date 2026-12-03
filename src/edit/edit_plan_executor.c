/**
 * @file edit_plan_executor.c
 * @brief Edit plan executor: handle resolution, rewrite dispatch, and transaction driver.
 */

#include "edit_plan_executor_internal.h"

#include <stdlib.h>

nmo_edit_executor_options_t nmo_edit_executor_options_default(void)
{
    nmo_edit_executor_options_t options = {0};
    options.validation_flags =
        NMO_SCRIPT_EDIT_VALIDATE_ROUNDTRIP_READY |
        NMO_SCRIPT_EDIT_VALIDATE_REFERENCES |
        NMO_SCRIPT_EDIT_VALIDATE_BEHAVIOR_INDEX |
        NMO_SCRIPT_EDIT_VALIDATE_INTERFACE;
    return options;
}

static void edit_executor_set_diagnostic(
    const char **out_diagnostic_code,
    const char **out_diagnostic_message,
    const char *diagnostic_code,
    const char *diagnostic_message)
{
    if (out_diagnostic_code != NULL) {
        *out_diagnostic_code = diagnostic_code;
    }
    if (out_diagnostic_message != NULL) {
        *out_diagnostic_message = diagnostic_message;
    }
}

static nmo_status_t edit_executor_resolve_handle_ref(
    const nmo_edit_report_t *report,
    edit_plan_handle_ref_t ref,
    nmo_object_id_t *in_out_id,
    const char *diagnostic_code,
    const char *diagnostic_message,
    const char **out_diagnostic_code,
    const char **out_diagnostic_message)
{
    if (!ref.has_ref) {
        return NMO_OK;
    }
    nmo_status_t rc = edit_report_resolve_operation_handle(
        report, ref.operation_index, ref.handle_name, in_out_id);
    if (rc != NMO_OK) {
        edit_executor_set_diagnostic(
            out_diagnostic_code,
            out_diagnostic_message,
            diagnostic_code,
            diagnostic_message);
    }
    return rc;
}

static nmo_status_t edit_executor_resolve_input_parameter_source(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t *parameter_id)
{
    if (tx == NULL || parameter_id == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (edit_plan_get_object_state(
            tx,
            *parameter_id,
            NMO_CID_PARAMETERIN,
            CKPGUID_PARAMETERIN) != NULL) {
        return nmo_script_edit_ensure_input_parameter_source(
            tx, *parameter_id, parameter_id);
    }
    return NMO_OK;
}

nmo_status_t edit_executor_resolve_handle_slots(
    nmo_script_edit_tx_t *tx,
    const nmo_edit_report_t *report,
    const edit_executor_handle_slot_t *slots,
    size_t slot_count,
    const char **out_diagnostic_code,
    const char **out_diagnostic_message)
{
    if (slot_count == 0u) {
        return NMO_OK;
    }
    if (slots == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    for (size_t i = 0; i < slot_count; ++i) {
        const edit_executor_handle_slot_t *slot = &slots[i];
        if (slot->id == NULL) {
            return NMO_ERR_INVALID_ARGUMENT;
        }

        bool has_ref = slot->ref != NULL && slot->ref->has_ref;
        if (has_ref) {
            nmo_status_t rc = edit_executor_resolve_handle_ref(
                report,
                *slot->ref,
                slot->id,
                slot->diagnostic_code,
                slot->diagnostic_message,
                out_diagnostic_code,
                out_diagnostic_message);
            if (rc != NMO_OK) {
                return rc;
            }
        }

        if (slot->resolve_input_parameter_source &&
            (has_ref || !slot->source_requires_ref)) {
            nmo_status_t rc =
                edit_executor_resolve_input_parameter_source(tx, slot->id);
            if (rc != NMO_OK) {
                return rc;
            }
        }
    }
    return NMO_OK;
}

/* The id of the object an op names by id or by a handle of an earlier operation */
nmo_status_t edit_apply_resolve_ref(
    const edit_apply_env_t *env,
    nmo_object_id_t id,
    const nmo_edit_handle_ref_t *ref,
    nmo_object_id_t *out_id)
{
    *out_id = id;
    edit_executor_handle_slot_t slot = {
        .ref = ref,
        .id = out_id,
        .diagnostic_code = "handle_not_found",
        .diagnostic_message = "Referenced edit operation handle was not found",
    };
    return edit_executor_resolve_handle_slots(
        env->tx,
        env->report,
        &slot,
        1u,
        env->out_diagnostic_code,
        env->out_diagnostic_message);
}

static nmo_status_t edit_apply_replace_bb(const edit_apply_env_t *env)
{
    nmo_script_edit_tx_t *tx = env->tx;
    const nmo_edit_op_t *op = env->op;
    nmo_object_id_t *out_result_id = env->out_result_id;
    nmo_edit_report_t *report = env->report;
    const char **out_diagnostic_code = env->out_diagnostic_code;
    const char **out_diagnostic_message = env->out_diagnostic_message;

    nmo_behavior_replace_report_t replace_report = {0};
    nmo_status_t rc = nmo_behavior_edit_replace_bb_in_script_tx(
        tx, &op->data.replace_bb.desc, &replace_report);
    if (out_diagnostic_code != NULL) {
        *out_diagnostic_code = replace_report.diagnostic_code;
    }
    if (out_diagnostic_message != NULL) {
        *out_diagnostic_message = replace_report.diagnostic_message;
    }
    if (rc == NMO_OK && out_result_id != NULL) {
        *out_result_id = op->data.replace_bb.desc.behavior_id;
    }
    if (rc == NMO_OK && report != NULL) {
        rc = nmo_edit_report_merge_semantic_risks(
            report,
            replace_report.semantic_risks,
            replace_report.semantic_risk_count);
    }
    free(replace_report.semantic_risks);
    return rc;
}

static nmo_status_t edit_apply_fold(const edit_apply_env_t *env)
{
    nmo_script_edit_tx_t *tx = env->tx;
    const nmo_edit_op_t *op = env->op;
    nmo_object_id_t *out_result_id = env->out_result_id;
    nmo_edit_report_t *report = env->report;
    const char **out_diagnostic_code = env->out_diagnostic_code;
    const char **out_diagnostic_message = env->out_diagnostic_message;

    nmo_behavior_fold_report_t fold_report = {0};
    nmo_status_t rc = env->dry_run
        ? nmo_behavior_edit_fold_analyze(
              nmo_script_edit_document(tx),
              &op->data.fold.desc,
              &fold_report)
        : nmo_behavior_edit_fold_in_script_tx(
              tx, &op->data.fold.desc, &fold_report);
    if (out_diagnostic_code != NULL) {
        *out_diagnostic_code = fold_report.diagnostic_code;
    }
    if (out_diagnostic_message != NULL) {
        *out_diagnostic_message = fold_report.diagnostic_message;
    }
    if (rc == NMO_OK && out_result_id != NULL) {
        *out_result_id = fold_report.anchor_id != 0u
            ? fold_report.anchor_id
            : op->data.fold.desc.anchor_id;
    }
    if (rc == NMO_OK && report != NULL) {
        rc = nmo_edit_report_merge_semantic_risks(
            report, fold_report.semantic_risks, fold_report.semantic_risk_count);
        if (rc == NMO_OK) {
            rc = edit_report_note_fold_impact(
                report, &fold_report, op->data.fold.desc.parent_id);
        }
    }
    nmo_behavior_edit_fold_report_free(&fold_report);
    return rc;
}

static nmo_status_t edit_executor_apply_op(
    nmo_script_edit_tx_t *tx,
    const nmo_edit_plan_t *plan,
    size_t op_index,
    const nmo_edit_op_t *op,
    nmo_object_id_t *out_result_id,
    bool dry_run,
    nmo_edit_report_t *report,
    const char **out_diagnostic_code,
    const char **out_diagnostic_message)
{
    if (tx == NULL || op == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (out_result_id != NULL) {
        *out_result_id = 0;
    }
    nmo_document_edit_t *edit = nmo_script_edit_document_edit(tx);
    if (edit == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    const edit_apply_env_t env = {
        .tx = tx,
        .plan = plan,
        .op_index = op_index,
        .op = op,
        .out_result_id = out_result_id,
        .dry_run = dry_run,
        .report = report,
        .out_diagnostic_code = out_diagnostic_code,
        .out_diagnostic_message = out_diagnostic_message,
        .edit = edit,
    };

    if (op->kind == NMO_EDIT_OP_REPLACE_BB) {
        return edit_apply_replace_bb(&env);
    }
    if (op->kind == NMO_EDIT_OP_FOLD) {
        return edit_apply_fold(&env);
    }
    bool handled = false;
    nmo_status_t rc = edit_executor_apply_graph_op(&env, &handled);
    if (handled) {
        return rc;
    }
    rc = edit_executor_apply_param_op(&env, &handled);
    if (handled) {
        return rc;
    }
    return NMO_ERR_NOT_SUPPORTED;
}

static nmo_object_id_t edit_op_deleted_id(const nmo_edit_op_t *op)
{
    switch (op->kind) {
    case NMO_EDIT_OP_REMOVE_NODE:
        return op->data.remove_node.node_id;
    case NMO_EDIT_OP_REMOVE_IO:
        return op->data.remove_io.io_id;
    case NMO_EDIT_OP_REMOVE_BEHAVIOR_LINK:
        return op->data.remove_link.link_id;
    case NMO_EDIT_OP_REMOVE_PARAMETER:
        return op->data.remove_parameter.parameter_id;
    case NMO_EDIT_OP_REMOVE_OPERATION:
        return op->data.remove_operation.operation_id;
    default:
        return 0;
    }
}

static nmo_object_id_t edit_op_changed_id(const nmo_edit_op_t *op)
{
    switch (op->kind) {
    case NMO_EDIT_OP_ADD_NODE:
    case NMO_EDIT_OP_ADD_GRAPH:
        return op->data.add_node.parent_behavior_id;
    case NMO_EDIT_OP_REMOVE_NODE:
        return op->data.remove_node.parent_behavior_id;
    case NMO_EDIT_OP_ADD_IO:
        return op->data.add_io.behavior_id;
    case NMO_EDIT_OP_ADD_BEHAVIOR_LINK:
        return op->data.add_link.parent_behavior_id;
    case NMO_EDIT_OP_REMOVE_BEHAVIOR_LINK:
        return op->data.remove_link.parent_behavior_id;
    case NMO_EDIT_OP_ADD_PARAMETER:
        return op->data.add_parameter.owner_behavior_id;
    case NMO_EDIT_OP_CONNECT_PARAMETER:
        return op->data.connect_parameter.target_parameter_id;
    case NMO_EDIT_OP_ADD_OPERATION:
        return op->data.add_operation.parent_behavior_id;
    case NMO_EDIT_OP_INTERFACE_POLICY:
        return op->data.interface_policy.behavior_id;
    default:
        return op->primary_id;
    }
}

static nmo_status_t edit_executor_validate(
    nmo_script_edit_tx_t *tx,
    nmo_edit_report_t *report,
    uint32_t validation_flags)
{
    const struct {
        uint32_t flag;
        nmo_status_t *field;
    } checks[] = {
        {NMO_SCRIPT_EDIT_VALIDATE_ROUNDTRIP_READY, &report->validation.roundtrip_status},
        {NMO_SCRIPT_EDIT_VALIDATE_REFERENCES, &report->validation.reference_status},
        {NMO_SCRIPT_EDIT_VALIDATE_BEHAVIOR_INDEX, &report->validation.behavior_index_status},
        {NMO_SCRIPT_EDIT_VALIDATE_INTERFACE, &report->validation.interface_status},
    };
    for (size_t i = 0u; i < sizeof(checks) / sizeof(checks[0]); ++i) {
        if ((validation_flags & checks[i].flag) == 0u) {
            continue;
        }
        *checks[i].field = nmo_script_edit_validate(tx, checks[i].flag);
        if (*checks[i].field != NMO_OK) {
            report->validation.final_status = *checks[i].field;
            return report->validation.final_status;
        }
    }
    report->validation.final_status = NMO_OK;
    return NMO_OK;
}

static nmo_status_t edit_executor_validate_semantics(
    nmo_script_edit_tx_t *tx,
    const nmo_edit_plan_t *plan,
    nmo_edit_report_t *report,
    bool allow_rewrite_analysis_failure)
{
    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    nmo_status_t rc = nmo_semantic_validate_edit_plan(
        nmo_script_edit_document(tx), plan, &risks, &risk_count);
    if (rc != NMO_OK) {
        /* the report says why the plan was rejected */
        (void)nmo_edit_report_merge_semantic_risks(report, risks, risk_count);
        nmo_semantic_risks_free(risks);
        if (allow_rewrite_analysis_failure &&
            (rc == NMO_ERR_INVALID_STATE || rc == NMO_ERR_NOT_FOUND ||
             rc == NMO_ERR_VALIDATION_FAILED)) {
            return NMO_OK;
        }
        return rc;
    }
    rc = nmo_edit_report_merge_semantic_risks(report, risks, risk_count);
    nmo_semantic_risks_free(risks);
    return rc;
}

static bool edit_plan_contains_rewrite_op(const nmo_edit_plan_t *plan)
{
    if (plan == NULL) {
        return false;
    }
    for (size_t i = 0; i < plan->count; ++i) {
        if (plan->ops[i].kind == NMO_EDIT_OP_FOLD ||
            plan->ops[i].kind == NMO_EDIT_OP_REPLACE_BB) {
            return true;
        }
    }
    return false;
}

static void edit_executor_set_attribute_or_message_impact(
    nmo_edit_report_t *report,
    nmo_object_id_t impact_id,
    nmo_edit_op_kind_t cause,
    const char *role,
    bool is_attribute,
    const char *key,
    const char *category,
    nmo_guid_t type_guid,
    uint32_t index,
    uint32_t compatible_class_id,
    uint32_t flags,
    bool created)
{
    edit_report_set_manager_entry_after(
        report->changed_objects,
        report->changed_object_count,
        impact_id,
        cause,
        role,
        is_attribute ? NMO_MANAGER_GUID_ATTRIBUTE : NMO_MANAGER_GUID_MESSAGE,
        is_attribute ? NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE
                     : NMO_MANAGER_ENTRY_SCHEMA_MESSAGE,
        key,
        is_attribute ? category : NULL,
        is_attribute ? type_guid : (nmo_guid_t){0},
        index,
        index,
        is_attribute ? compatible_class_id : 0u,
        is_attribute ? flags : 0u,
        created,
        created);
}

static nmo_status_t edit_executor_record_step_impacts(
    nmo_script_edit_tx_t *tx,
    nmo_edit_report_t *report,
    const nmo_edit_op_t *op,
    size_t op_index,
    nmo_object_id_t result_id,
    size_t created_start,
    size_t changed_start,
    const nmo_script_edit_report_t *tx_report_after,
    const edit_plan_manager_snapshot_t *manager_before,
    const edit_plan_manager_snapshot_t *manager_after)
{
    const char *created_manager_key = NULL;
    uint32_t created_manager_index = 0u;
    bool created_manager_entry = edit_plan_find_created_message_entry(
        manager_before,
        manager_after,
        &created_manager_key,
        &created_manager_index);
    nmo_guid_t created_attribute_type_guid = {0};
    const char *created_attribute_category = NULL;
    uint32_t created_attribute_index = 0u;
    uint32_t created_attribute_compatible_class_id = 0u;
    uint32_t created_attribute_flags = 0u;
    bool created_attribute_entry = edit_plan_find_created_attribute_entry(
        manager_before,
        manager_after,
        &created_manager_key,
        &created_attribute_category,
        &created_attribute_type_guid,
        &created_attribute_index,
        &created_attribute_compatible_class_id,
        &created_attribute_flags);
    const nmo_manager_entry_options_t *manager_entry_options =
        edit_plan_op_manager_entry(op);
    if (!created_attribute_entry && manager_entry_options != NULL &&
        manager_entry_options->policy == NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING &&
        manager_entry_options->schema == NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE &&
        manager_entry_options->key != NULL &&
        manager_entry_options->key[0] != '\0' &&
        manager_entry_options->create.enabled) {
        created_attribute_entry = true;
        created_manager_key = manager_entry_options->key;
        created_attribute_category = manager_entry_options->create.category;
        created_attribute_type_guid =
            manager_entry_options->create.attribute_type_guid;
        created_attribute_index =
            edit_plan_get_parameter_manager_value(tx, result_id);
        created_attribute_compatible_class_id =
            manager_entry_options->create.compatible_class_id;
        created_attribute_flags = manager_entry_options->create.flags;
    }
    if (created_attribute_entry) {
        created_manager_index = created_attribute_index;
    }

    if (result_id != 0u && nmo_edit_op_kind_creates_result(op->kind)) {
        NMO_RETURN_IF_ERROR(nmo_edit_report_add_operation_handle(
            report,
            op_index,
            nmo_edit_op_kind_result_handle(op->kind),
            result_id));
        if (op->kind == NMO_EDIT_OP_ADD_OPERATION) {
            NMO_RETURN_IF_ERROR(edit_report_add_operation_slot_handles(
                tx, report, op_index, result_id));
        } else if (op->kind == NMO_EDIT_OP_ADD_NODE) {
            NMO_RETURN_IF_ERROR(edit_report_add_node_child_handles(
                tx, report, op_index, result_id));
        }
    }

    bool noted_created_objects = false;
    if (tx_report_after &&
        tx_report_after->created_object_ids &&
        tx_report_after->created_object_id_count > created_start) {
        NMO_RETURN_IF_ERROR(edit_report_note_created_objects(
            report,
            tx_report_after->created_object_ids + created_start,
            tx_report_after->created_object_id_count - created_start,
            op->kind,
            "created"));
        noted_created_objects = true;
    }
    if (nmo_edit_op_kind_creates_result(op->kind) && !noted_created_objects) {
        NMO_RETURN_IF_ERROR(nmo_edit_report_add_created_object(
            report, result_id, op->kind, "created"));
    }

    if (op->kind == NMO_EDIT_OP_ADD_BEHAVIOR_LINK && result_id != 0u) {
        nmo_object_id_t after_from_io_id = 0u;
        nmo_object_id_t after_to_io_id = 0u;
        uint32_t after_activation_delay = 0u;
        edit_plan_get_behavior_link_endpoints(
            tx, result_id, &after_from_io_id, &after_to_io_id,
            &after_activation_delay);
        edit_report_set_control_link_after(
            report->created_objects,
            report->created_object_count,
            result_id,
            op->kind,
            "created",
            after_from_io_id,
            after_to_io_id,
            after_activation_delay);
    }
    if (op->kind == NMO_EDIT_OP_ADD_OPERATION && result_id != 0u) {
        edit_report_set_operation_slot_after(
            report->created_objects,
            report->created_object_count,
            result_id,
            op->kind,
            "created",
            edit_plan_get_operation_state(tx, result_id));
    }

    if (tx_report_after &&
        tx_report_after->changed_object_ids &&
        tx_report_after->changed_object_id_count > changed_start) {
        nmo_object_id_t primary_changed_id = edit_op_changed_id(op);
        if (primary_changed_id == 0u && result_id != 0u) {
            primary_changed_id = result_id;
        }
        const nmo_object_id_t *changed_ids =
            tx_report_after->changed_object_ids + changed_start;
        size_t changed_count =
            tx_report_after->changed_object_id_count - changed_start;
        for (size_t changed_i = 0u; changed_i < changed_count; ++changed_i) {
            if (changed_ids[changed_i] == primary_changed_id) {
                continue;
            }
            const char *changed_role =
                changed_ids[changed_i] == NMO_EDIT_MANAGER_ENTRY_IMPACT_ID
                    ? "manager_entry"
                    : "changed";
            NMO_RETURN_IF_ERROR(nmo_edit_report_add_changed_object(
                report, changed_ids[changed_i], op->kind, changed_role));
            if (changed_ids[changed_i] == NMO_EDIT_MANAGER_ENTRY_IMPACT_ID) {
                const bool any_created =
                    created_manager_entry || created_attribute_entry;
                edit_executor_set_attribute_or_message_impact(
                    report,
                    changed_ids[changed_i],
                    op->kind,
                    changed_role,
                    created_attribute_entry,
                    any_created ? created_manager_key : NULL,
                    created_attribute_category,
                    created_attribute_type_guid,
                    any_created ? created_manager_index : 0u,
                    created_attribute_compatible_class_id,
                    created_attribute_flags,
                    any_created);
            }
        }
    }

    if (created_manager_entry || created_attribute_entry) {
        NMO_RETURN_IF_ERROR(edit_report_note_manager_entry_after(
            report,
            op->kind,
            created_manager_key,
            created_manager_index,
            true,
            true));
        if (created_attribute_entry) {
            edit_executor_set_attribute_or_message_impact(
                report,
                NMO_EDIT_MANAGER_ENTRY_IMPACT_ID,
                op->kind,
                "manager_entry",
                true,
                created_manager_key,
                created_attribute_category,
                created_attribute_type_guid,
                created_attribute_index,
                created_attribute_compatible_class_id,
                created_attribute_flags,
                true);
        }
    }

    nmo_object_id_t deleted_id = edit_op_deleted_id(op);
    if (deleted_id != 0u &&
        edit_report_find_impact(
            report->deleted_objects,
            report->deleted_object_count,
            deleted_id,
            op->kind,
            "primary") == NULL) {
        (void)nmo_edit_report_add_deleted_object(
            report, deleted_id, op->kind, "primary");
    }
    nmo_object_id_t changed_id = edit_op_changed_id(op);
    if (changed_id == 0u && result_id != 0u) {
        changed_id = result_id;
    }
    (void)nmo_edit_report_add_changed_object(
        report, changed_id, op->kind, "primary");
    return NMO_OK;
}

nmo_status_t nmo_edit_executor_execute(
    nmo_document_t *document,
    const nmo_edit_plan_t *plan,
    const nmo_edit_executor_options_t *options,
    nmo_edit_report_t *report)
{
    if (document == NULL || plan == NULL || report == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_script_edit_tx_t *tx = NULL;
    nmo_status_t rc = nmo_script_edit_begin(document, "edit plan", &tx);
    if (rc != NMO_OK) {
        report->status = rc;
        return rc;
    }

    nmo_edit_executor_options_t effective =
        options != NULL ? *options : nmo_edit_executor_options_default();
    rc = nmo_edit_executor_execute_transaction(tx, plan, &effective, report);
    if (rc != NMO_OK) {
        nmo_script_edit_rollback(tx);
        return rc;
    }

    if (effective.dry_run) {
        nmo_script_edit_rollback(tx);
        report->ok = true;
        report->status = NMO_OK;
        return NMO_OK;
    }

    rc = nmo_script_edit_commit(tx);
    report->ok = rc == NMO_OK;
    report->status = rc;
    return rc;
}

nmo_status_t nmo_edit_executor_execute_transaction(
    nmo_script_edit_tx_t *tx,
    const nmo_edit_plan_t *plan,
    const nmo_edit_executor_options_t *options,
    nmo_edit_report_t *report)
{
    if (tx == NULL || plan == NULL || report == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_edit_executor_options_t effective =
        options != NULL ? *options : nmo_edit_executor_options_default();
    NMO_RETURN_IF_ERROR(edit_report_prepare(report, plan, effective.dry_run));

    const bool has_rewrite_ops = edit_plan_contains_rewrite_op(plan);
    nmo_status_t rc = edit_executor_validate_semantics(
        tx, plan, report, has_rewrite_ops);
    if (rc != NMO_OK) {
        report->ok = false;
        report->status = rc;
        return rc;
    }

    for (size_t i = 0u; i < plan->count; ++i) {
        const nmo_edit_op_t *op = &plan->ops[i];
        const nmo_script_edit_report_t *tx_report_before =
            nmo_script_edit_report(tx);
        size_t created_start = tx_report_before
            ? tx_report_before->created_object_id_count
            : 0u;
        size_t changed_start = tx_report_before
            ? tx_report_before->changed_object_id_count
            : 0u;
        edit_plan_manager_snapshot_t manager_before = {0};
        edit_plan_manager_snapshot_t manager_after = {0};
        rc = edit_plan_read_manager_snapshot(
            nmo_script_edit_document(tx), &manager_before);
        if (rc != NMO_OK) {
            report->ok = false;
            report->status = rc;
            return rc;
        }
        nmo_object_id_t result_id = 0u;
        const char *diagnostic_code = NULL;
        const char *diagnostic_message = NULL;
        nmo_status_t op_rc = edit_executor_apply_op(
            tx,
            plan,
            i,
            op,
            &result_id,
            effective.dry_run,
            report,
            &diagnostic_code,
            &diagnostic_message);
        const nmo_script_edit_report_t *tx_report_after =
            nmo_script_edit_report(tx);
        report->operations[i] = (nmo_edit_operation_result_t){
            .kind = op->kind,
            .primary_id = op->primary_id,
            .result_id = result_id,
            .status = op_rc,
        };
        nmo_status_t step_rc = edit_report_set_operation_diagnostic(
            report, i, diagnostic_code, diagnostic_message);
        if (step_rc == NMO_OK) {
            step_rc = op_rc;
        }
        if (step_rc == NMO_OK) {
            step_rc = edit_plan_read_manager_snapshot(
                nmo_script_edit_document(tx), &manager_after);
        }
        if (step_rc == NMO_OK) {
            step_rc = edit_executor_record_step_impacts(
                tx,
                report,
                op,
                i,
                result_id,
                created_start,
                changed_start,
                tx_report_after,
                &manager_before,
                &manager_after);
        }
        edit_plan_manager_snapshot_dispose(&manager_after);
        edit_plan_manager_snapshot_dispose(&manager_before);
        if (step_rc != NMO_OK) {
            report->ok = false;
            report->status = step_rc;
            return step_rc;
        }
    }

    rc = edit_executor_validate_semantics(tx, plan, report, has_rewrite_ops);
    if (rc != NMO_OK) {
        report->ok = false;
        report->status = rc;
        return rc;
    }

    rc = edit_executor_validate(tx, report, effective.validation_flags);
    if (rc != NMO_OK) {
        report->ok = false;
        report->status = rc;
        return rc;
    }

    report->ok = true;
    report->status = NMO_OK;
    return NMO_OK;
}
