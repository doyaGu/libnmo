#include "semantic_validator_internal.h"

#include <stdlib.h>
#include <string.h>

static nmo_status_t semantic_add_boundary_delay_risks(
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    const nmo_behavior_boundary_control_edge_t *edges,
    size_t edge_count)
{
    for (size_t i = 0; i < edge_count; ++i) {
        if (edges[i].activation_delay == 0 &&
            edges[i].initial_activation_delay == 0) {
            continue;
        }
        NMO_RETURN_IF_ERROR(semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_WARN,
            "activation_delay",
            "Boundary control link preserves activation delay",
            edges[i].link_id));
    }
    return NMO_OK;
}

static nmo_status_t semantic_add_boundary_shared_parameter_risks(
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    const nmo_behavior_boundary_parameter_edge_t *edges,
    size_t edge_count)
{
    for (size_t i = 0; i < edge_count; ++i) {
        if (!edges[i].shared) {
            continue;
        }
        nmo_object_id_t object_id = edges[i].target_parameter_id != 0
            ? edges[i].target_parameter_id
            : edges[i].source_parameter_id;
        NMO_RETURN_IF_ERROR(semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_WARN,
            "shared_parameter",
            "Boundary parameter edge uses shared parameter semantics",
            object_id));
    }
    return NMO_OK;
}

static bool semantic_behavior_has_message_semantics(
    nmo_context_t *ctx,
    const nmo_behavior_state_t *state)
{
    if (state == NULL) {
        return false;
    }

    const uint32_t message_flags =
        CKBEHAVIOR_WAITSFORMESSAGE |
        CKBEHAVIOR_MESSAGESENDER |
        CKBEHAVIOR_MESSAGERECEIVER;
    if ((state->flags & message_flags) != 0u) {
        return true;
    }

    if ((state->flags & CKBEHAVIOR_BUILDINGBLOCK) == 0u || ctx == NULL) {
        return false;
    }

    const nmo_behavior_proto_t *proto = nmo_behavior_registry_find(
        nmo_context_get_bb_registry(ctx), state->block_guid);
    return proto != NULL && proto->category != NULL &&
           strcmp(proto->category, "Logics/Message") == 0;
}

static nmo_status_t semantic_add_message_flow_risks(
    nmo_context_t *ctx,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    const nmo_object_id_t *node_ids,
    size_t node_count)
{
    if (repo == NULL || node_ids == NULL) {
        return NMO_OK;
    }
    const nmo_type_registry_t *registry =
        ctx != NULL ? nmo_context_get_type_registry(ctx) : NULL;
    for (size_t i = 0; i < node_count; ++i) {
        nmo_object_t *object =
            nmo_object_repository_find_by_id(repo, node_ids[i]);
        const nmo_behavior_state_t *state =
            (const nmo_behavior_state_t *)semantic_get_object_state(
                registry, object, NMO_CID_BEHAVIOR, CKPGUID_BEHAVIOR);
        if (!semantic_behavior_has_message_semantics(ctx, state)) {
            continue;
        }
        NMO_RETURN_IF_ERROR(semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_WARN,
            "message_flow",
            "Selected behavior participates in message send/wait flow",
            node_ids[i]));
    }
    return NMO_OK;
}

static nmo_object_id_t semantic_probe_candidate_object_id(
    const nmo_probe_selector_candidate_t *candidate)
{
    if (candidate == NULL) {
        return 0u;
    }
    if (candidate->link_id != 0u) {
        return candidate->link_id;
    }
    if (candidate->operation_id != 0u) {
        return candidate->operation_id;
    }
    return candidate->node_id;
}

static nmo_object_id_t semantic_probe_analysis_object_id(
    const nmo_probe_selector_result_t *analysis)
{
    if (analysis == NULL) {
        return 0u;
    }
    if (analysis->selected_link_id != 0u) {
        return analysis->selected_link_id;
    }
    if (analysis->selected_operation_id != 0u) {
        return analysis->selected_operation_id;
    }
    if (analysis->selected_node_id != 0u) {
        return analysis->selected_node_id;
    }
    if (analysis->candidate_count > 0u) {
        return semantic_probe_candidate_object_id(&analysis->candidates[0]);
    }
    return 0u;
}

static bool semantic_probe_rejection_is_cross_boundary(const char *code)
{
    return code != NULL &&
           (strcmp(code, "cross_boundary") == 0 ||
            strcmp(code, "cross_boundary_probe_link") == 0);
}

static bool semantic_probe_rejection_is_type_mismatch(const char *code)
{
    return code != NULL && strcmp(code, "type_mismatch") == 0;
}

static nmo_status_t semantic_validate_probe_safe_insertion_metadata(
    const nmo_probe_selector_result_t *analysis)
{
    if (analysis == NULL || !analysis->safe_insertion.selected) {
        return NMO_OK;
    }

    const nmo_probe_safe_insertion_t *safe = &analysis->safe_insertion;
    if (analysis->selected_node_id != 0u &&
        safe->selected_node_id != 0u &&
        analysis->selected_node_id != safe->selected_node_id) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (analysis->selected_link_id != 0u &&
        safe->selected_link_id != 0u &&
        analysis->selected_link_id != safe->selected_link_id) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (analysis->selected_operation_id != 0u &&
        safe->selected_operation_id != 0u &&
        analysis->selected_operation_id != safe->selected_operation_id) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return NMO_OK;
}

static nmo_status_t semantic_add_probe_analysis_risks(
    const nmo_probe_selector_result_t *analysis,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count)
{
    if (analysis == NULL) {
        return NMO_OK;
    }
    NMO_RETURN_IF_ERROR(
        semantic_validate_probe_safe_insertion_metadata(analysis));
    if (analysis->status == NMO_PROBE_SELECTOR_STATUS_UNSAFE) {
        NMO_RETURN_IF_ERROR(semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "probe_insertion_unsafe",
            analysis->message[0] != '\0'
                ? analysis->message
                : "Probe insertion selector was unsafe",
            semantic_probe_analysis_object_id(analysis)));
    }
    if (semantic_probe_rejection_is_cross_boundary(analysis->rejection_code)) {
        NMO_RETURN_IF_ERROR(semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "write_site_cross_boundary",
            "Probe write-site candidate crosses a behavior boundary",
            semantic_probe_analysis_object_id(analysis)));
    }
    if (semantic_probe_rejection_is_type_mismatch(analysis->rejection_code)) {
        NMO_RETURN_IF_ERROR(semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "write_site_column_type_mismatch",
            "Probe write-site value type does not match the data array column type",
            semantic_probe_analysis_object_id(analysis)));
    }
    for (size_t i = 0; i < analysis->candidate_count; ++i) {
        const nmo_probe_selector_candidate_t *candidate =
            &analysis->candidates[i];
        if (semantic_probe_rejection_is_cross_boundary(
                candidate->rejection_code)) {
            NMO_RETURN_IF_ERROR(semantic_add_risk(
                risks,
                risk_count,
                NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
                "write_site_cross_boundary",
                "Probe write-site candidate crosses a behavior boundary",
                semantic_probe_candidate_object_id(candidate)));
        }
        if (semantic_probe_rejection_is_type_mismatch(
                candidate->rejection_code)) {
            NMO_RETURN_IF_ERROR(semantic_add_risk(
                risks,
                risk_count,
                NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
                "write_site_column_type_mismatch",
                "Probe write-site value type does not match the data array column type",
                semantic_probe_candidate_object_id(candidate)));
        }
    }
    return NMO_OK;
}

nmo_status_t nmo_semantic_validate_boundary(
    nmo_document_t *document,
    const nmo_behavior_boundary_t *boundary,
    const nmo_object_id_t *node_ids,
    size_t node_count,
    nmo_behavior_semantic_risk_t **out_risks,
    size_t *out_risk_count)
{
    if (document == NULL || boundary == NULL ||
        out_risks == NULL || out_risk_count == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_context_t *ctx = nmo_document_get_context(document);
    nmo_object_repository_t *repo =
        nmo_document_internal_repository(document);
    if (repo == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    nmo_status_t rc = NMO_OK;

    if (boundary->broken_links > 0u || boundary->missing_nodes > 0u) {
        rc = semantic_add_risk(
            &risks,
            &risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "dangling_boundary",
            "Boundary contains broken links or missing nodes",
            boundary->behavior_id);
        if (rc != NMO_OK) {
            goto fail;
        }
    }

    rc = semantic_add_boundary_delay_risks(
        &risks, &risk_count,
        boundary->control_in, boundary->control_in_count);
    if (rc != NMO_OK) {
        goto fail;
    }
    rc = semantic_add_boundary_delay_risks(
        &risks, &risk_count,
        boundary->control_out, boundary->control_out_count);
    if (rc != NMO_OK) {
        goto fail;
    }
    rc = semantic_add_boundary_shared_parameter_risks(
        &risks, &risk_count,
        boundary->parameter_in, boundary->parameter_in_count);
    if (rc != NMO_OK) {
        goto fail;
    }
    rc = semantic_add_boundary_shared_parameter_risks(
        &risks, &risk_count,
        boundary->parameter_out, boundary->parameter_out_count);
    if (rc != NMO_OK) {
        goto fail;
    }
    rc = semantic_add_message_flow_risks(
        ctx, repo, &risks, &risk_count, node_ids, node_count);
    if (rc != NMO_OK) {
        goto fail;
    }

    *out_risks = risks;
    *out_risk_count = risk_count;
    return NMO_OK;

fail:
    free(risks);
    return rc;
}

nmo_status_t nmo_semantic_validate_edit_plan(
    nmo_document_t *document,
    const nmo_edit_plan_t *plan,
    nmo_behavior_semantic_risk_t **out_risks,
    size_t *out_risk_count)
{
    if (document == NULL || plan == NULL ||
        out_risks == NULL || out_risk_count == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    nmo_status_t rc = NMO_OK;
    nmo_context_t *ctx = nmo_document_get_context(document);
    nmo_object_repository_t *repo =
        nmo_document_internal_repository(document);
    const nmo_type_registry_t *registry =
        nmo_document_internal_type_registry(document);
    if (repo == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    for (size_t i = 0; i < nmo_edit_plan_count(plan); ++i) {
        const nmo_edit_op_t *op = nmo_edit_plan_get(plan, i);
        if (op == NULL) {
            continue;
        }
        rc = semantic_validate_basic_edit_op(
            document, ctx, repo, plan, i, op, &risks, &risk_count);
        if (rc != NMO_OK) {
            goto fail;
        }
        if (op->kind == NMO_EDIT_OP_FOLD) {
            nmo_behavior_fold_report_t fold_report = {0};
            rc = nmo_behavior_edit_fold_analyze(
                document, &op->data.fold.desc, &fold_report);
            if (rc == NMO_OK && fold_report.semantic_risk_count > 0u) {
                size_t old_count = risk_count;
                nmo_behavior_semantic_risk_t *next =
                    (nmo_behavior_semantic_risk_t *)realloc(
                        risks,
                        (risk_count + fold_report.semantic_risk_count) *
                            sizeof(*risks));
                if (next == NULL) {
                    nmo_behavior_edit_fold_report_free(&fold_report);
                    rc = NMO_ERR_NOMEM;
                    goto fail;
                }
                risks = next;
                memcpy(risks + old_count,
                       fold_report.semantic_risks,
                       fold_report.semantic_risk_count *
                           sizeof(*fold_report.semantic_risks));
                risk_count += fold_report.semantic_risk_count;
            }
            nmo_behavior_edit_fold_report_free(&fold_report);
            if (rc != NMO_OK) {
                goto fail;
            }
        } else if (op->kind == NMO_EDIT_OP_REPLACE_BB) {
            nmo_behavior_boundary_t boundary = {0};
            nmo_object_id_t node_id = op->data.replace_bb.desc.behavior_id;
            nmo_object_t *target = nmo_object_repository_find_by_id(repo, node_id);
            if (target != NULL &&
                !nmo_type_query_object_is_derived_from_class(
                    registry, target, NMO_CID_BEHAVIOR)) {
                continue;
            }
            if (!nmo_behavior_boundary_build(
                    document, node_id, UINT32_MAX, &boundary)) {
                rc = NMO_ERR_INVALID_STATE;
                goto fail;
            }
            nmo_behavior_semantic_risk_t *op_risks = NULL;
            size_t op_risk_count = 0u;
            rc = nmo_semantic_validate_boundary(
                document, &boundary, &node_id, 1u,
                &op_risks, &op_risk_count);
            nmo_behavior_boundary_free(&boundary);
            if (rc != NMO_OK) {
                free(op_risks);
                goto fail;
            }
            if (op_risk_count > 0u) {
                size_t old_count = risk_count;
                nmo_behavior_semantic_risk_t *next =
                    (nmo_behavior_semantic_risk_t *)realloc(
                        risks,
                        (risk_count + op_risk_count) * sizeof(*risks));
                if (next == NULL) {
                    free(op_risks);
                    rc = NMO_ERR_NOMEM;
                    goto fail;
                }
                risks = next;
                memcpy(risks + old_count,
                       op_risks,
                       op_risk_count * sizeof(*op_risks));
                risk_count += op_risk_count;
            }
            free(op_risks);
        }
    }

    rc = semantic_add_probe_analysis_risks(
        nmo_edit_plan_get_probe_selector_analysis(plan),
        &risks,
        &risk_count);
    if (rc != NMO_OK) {
        goto fail;
    }

    *out_risks = risks;
    *out_risk_count = risk_count;
    return NMO_OK;

fail:
    free(risks);
    return rc;
}

void nmo_semantic_risks_free(nmo_behavior_semantic_risk_t *risks)
{
    free(risks);
}

nmo_status_t nmo_behavior_edit_collect_semantic_risks(
    nmo_document_t *document,
    const nmo_behavior_boundary_t *boundary,
    const nmo_object_id_t *node_ids,
    size_t node_count,
    nmo_behavior_semantic_risk_t **out_risks,
    size_t *out_risk_count)
{
    return nmo_semantic_validate_boundary(
        document, boundary, node_ids, node_count,
        out_risks, out_risk_count);
}

void nmo_behavior_edit_semantic_risks_free(
    nmo_behavior_semantic_risk_t *risks)
{
    nmo_semantic_risks_free(risks);
}
