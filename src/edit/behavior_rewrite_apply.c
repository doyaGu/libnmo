/**
 * @file behavior_rewrite_apply.c
 * @brief Behavior graph fold: in-edit anchor transformation, boundary rewiring, and drivers.
 */

#include "behavior_rewrite_internal.h"
#include "script_edit_internal.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static nmo_status_t rewrite_fold_transform_anchor_in_tx(
    nmo_context_t *ctx,
    nmo_script_edit_tx_t *tx,
    const nmo_behavior_fold_desc_t *desc,
    nmo_behavior_fold_report_t *report,
    bool clear_graph_state) {
    nmo_document_t *document = nmo_script_edit_document(tx);
    nmo_document_edit_t *edit = nmo_script_edit_document_edit(tx);
    if (!document || !edit) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_object_t *anchor =
        repo ? nmo_object_repository_find_by_id(repo, report->anchor_id)
             : NULL;
    if (!anchor || !rewrite_is_behavior_object(ctx, anchor)) {
        rewrite_fold_report_reject(report, "anchor_not_found",
                                   "Fold anchor behavior was not found");
        return NMO_ERR_NOT_FOUND;
    }
    nmo_behavior_state_t *state = rewrite_behavior_state(ctx, anchor);
    if (!state) {
        rewrite_fold_report_reject(report, "anchor_invalid",
                                   "Fold anchor behavior state is unavailable");
        return NMO_ERR_INVALID_STATE;
    }

    nmo_status_t rc = script_edit_make_building_block(
        edit, state, desc->block_guid, desc->block_version, clear_graph_state);
    if (rc != NMO_OK) {
        rewrite_fold_report_reject(report, "snapshot_failed",
                                   "Failed to snapshot fold anchor");
        return rc;
    }

    if (desc->name && desc->name[0] != '\0') {
        rc = nmo_script_edit_rename_node(tx, report->anchor_id, desc->name);
        if (rc != NMO_OK) {
            rewrite_fold_report_reject(report, "rename_failed",
                                       "Failed to rename fold anchor");
            return rc;
        }
    }
    if (desc->interface_mode != NMO_BEHAVIOR_FOLD_INTERFACE_PRESERVE) {
        return nmo_script_edit_apply_interface_policy(tx, report->anchor_id,
            (nmo_script_edit_interface_mode_t)desc->interface_mode);
    }
    return NMO_OK;
}

static nmo_status_t rewrite_fold_expand_ports(nmo_script_edit_tx_t *tx, nmo_context_t *ctx,
                                              const nmo_behavior_fold_report_t *report)
{
    nmo_object_repository_t *repo = nmo_document_internal_repository(nmo_script_edit_document(tx));
    const nmo_behavior_boundary_t *boundary = &report->boundary;
    const size_t counts[] = {boundary->control_in_count, boundary->control_out_count,
                             boundary->parameter_in_count, boundary->parameter_out_count};
    for (unsigned group = 0; group < 4; ++group) {
        const bool input = !(group & 1), param = group >= 2;
        for (size_t port = 0; port < counts[group]; ++port) {
            nmo_object_id_t id;
            nmo_status_t rc = param
                ? rewrite_fold_anchor_parameter_at(ctx, repo, report->anchor_id, input, (uint32_t)port, &id)
                : rewrite_fold_anchor_io_at(ctx, repo, report->anchor_id, input, (uint32_t)port, &id);
            if (rc == NMO_OK) continue;
            if (rc != NMO_ERR_NOT_FOUND) return rc;
            size_t edge = 0;
            while (edge < counts[group] && rewrite_fold_port_index(report, param, input, edge) != port)
                ++edge;
            if (edge == counts[group]) return NMO_ERR_INVALID_ARGUMENT;
            char name[48];
            snprintf(name, sizeof(name), "%s %zu", input ? "Input" : "Output", port + 1);
            if (param) {
                const nmo_behavior_boundary_parameter_edge_t *edges =
                    input ? boundary->parameter_in : boundary->parameter_out;
                NMO_RETURN_IF_ERROR(nmo_script_edit_add_parameter(tx, report->anchor_id,
                    input ? NMO_SCRIPT_EDIT_PARAM_IN : NMO_SCRIPT_EDIT_PARAM_OUT,
                    edges[edge].type_guid, name, &id));
            } else {
                NMO_RETURN_IF_ERROR(nmo_script_edit_add_io(tx, report->anchor_id,
                    input ? NMO_SCRIPT_EDIT_IO_INPUT : NMO_SCRIPT_EDIT_IO_OUTPUT, name, &id));
            }
        }
    }
    return NMO_OK;
}

static nmo_status_t rewrite_fold_rewire_control_link(
    nmo_script_edit_tx_t *tx,
    nmo_behavior_fold_report_t *report,
    nmo_object_id_t link_id,
    nmo_object_id_t from_io_id,
    nmo_object_id_t to_io_id) {
    nmo_status_t rc =
        nmo_script_edit_rewire_behavior_link(tx, link_id, from_io_id, to_io_id);
    if (rc == NMO_ERR_NOT_FOUND) {
        rewrite_fold_report_reject(report, "control_link_missing",
                                   "Boundary control link was not found");
    } else if (rc != NMO_OK) {
        rewrite_fold_report_reject(report, "control_rewire_failed",
                                   "Failed to rewire boundary control link");
    }
    return rc;
}

static nmo_status_t rewrite_fold_rewire_control_boundary_in_tx(
    nmo_script_edit_tx_t *tx,
    nmo_context_t *ctx,
    nmo_behavior_fold_report_t *report) {
    nmo_document_t *document = nmo_script_edit_document(tx);
    if (!document || !report) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (report->boundary.control_in_count == 0 &&
        report->boundary.control_out_count == 0) {
        return NMO_OK;
    }

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    if (!repo) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_status_t rc = NMO_OK;
    for (size_t i = 0; i < report->boundary.control_in_count; ++i) {
        const nmo_behavior_boundary_control_edge_t *edge =
            &report->boundary.control_in[i];
        uint32_t new_index = rewrite_fold_mapped_new_index(
            report->input_maps, report->input_map_count, (uint32_t)i);
        nmo_object_id_t new_io_id = 0;
        rc = rewrite_fold_anchor_io_at(ctx, repo, report->anchor_id,
                                       true, new_index, &new_io_id);
        if (rc != NMO_OK) {
            rewrite_fold_report_reject(
                report, "input_map_target_missing",
                "Fold input map does not resolve to an anchor input");
            return rc;
        }
        /* The anchor input becomes the link target. */
        rc = rewrite_fold_rewire_control_link(tx, report, edge->link_id,
                                              0, new_io_id);
        if (rc != NMO_OK) {
            return rc;
        }
    }

    for (size_t i = 0; i < report->boundary.control_out_count; ++i) {
        const nmo_behavior_boundary_control_edge_t *edge =
            &report->boundary.control_out[i];
        uint32_t new_index = rewrite_fold_mapped_new_index(
            report->output_maps, report->output_map_count, (uint32_t)i);
        nmo_object_id_t new_io_id = 0;
        rc = rewrite_fold_anchor_io_at(ctx, repo, report->anchor_id,
                                       false, new_index, &new_io_id);
        if (rc != NMO_OK) {
            rewrite_fold_report_reject(
                report, "output_map_target_missing",
                "Fold output map does not resolve to an anchor output");
            return rc;
        }
        /* The anchor output becomes the link source. */
        rc = rewrite_fold_rewire_control_link(tx, report, edge->link_id,
                                              new_io_id, 0);
        if (rc != NMO_OK) {
            return rc;
        }
    }
    return NMO_OK;
}

static nmo_status_t rewrite_fold_connect_parameter(
    nmo_script_edit_tx_t *tx,
    nmo_behavior_fold_report_t *report,
    nmo_object_id_t source_parameter_id,
    nmo_object_id_t target_parameter_id) {
    /* Keep an unchanged connection as is: files may connect parameters
     * of different types, which connect_parameter rejects. */
    nmo_document_t *document = nmo_script_edit_document(tx);
    const nmo_parameterin_state_t *target =
        script_edit_find_parameterin_state_in_repo(
            nmo_document_internal_type_registry(document),
            nmo_document_internal_repository(document),
            target_parameter_id, NULL);
    if (target && nmo_parameterin_source_id(target) == source_parameter_id) {
        return NMO_OK;
    }
    nmo_status_t rc = nmo_script_edit_connect_parameter(
        tx, source_parameter_id, target_parameter_id);
    if (rc == NMO_ERR_NOT_FOUND) {
        rewrite_fold_report_reject(report, "parameter_target_missing",
                                   "Boundary parameter was not found");
    } else if (rc != NMO_OK) {
        rewrite_fold_report_reject(report, "parameter_rewire_failed",
                                   "Failed to rewire boundary parameter");
    }
    return rc;
}

static nmo_status_t rewrite_fold_check_destination(
    nmo_behavior_fold_report_t *report,
    nmo_status_t rc) {
    if (rc != NMO_OK) {
        rewrite_fold_report_reject(
            report, "parameter_destination_failed",
            "Failed to update fold parameter destinations");
    }
    return rc;
}

static nmo_status_t rewrite_fold_rewire_parameter_boundary_in_tx(
    nmo_script_edit_tx_t *tx,
    nmo_context_t *ctx,
    nmo_behavior_fold_report_t *report) {
    nmo_document_t *document = nmo_script_edit_document(tx);
    if (!document || !report) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (report->boundary.parameter_in_count == 0 &&
        report->boundary.parameter_out_count == 0) {
        return NMO_OK;
    }

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    if (!repo) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_status_t rc = NMO_OK;
    for (size_t i = 0; i < report->boundary.parameter_in_count; ++i) {
        const nmo_behavior_boundary_parameter_edge_t *edge =
            &report->boundary.parameter_in[i];
        uint32_t new_index = rewrite_fold_port_index(report, true, true, i);
        nmo_object_id_t new_parameter_id = 0;
        rc = rewrite_fold_anchor_parameter_at(
            ctx, repo, report->anchor_id, true, new_index,
            &new_parameter_id);
        if (rc != NMO_OK) {
            rewrite_fold_report_reject(
                report, "parameter_map_target_missing",
                "Fold parameter map does not resolve to an anchor input "
                "parameter");
            return rc;
        }

        /* The anchor input takes over the outside source. */
        rc = rewrite_fold_connect_parameter(
            tx, report, edge->source_parameter_id, new_parameter_id);
        if (rc != NMO_OK) {
            return rc;
        }
        rc = rewrite_fold_check_destination(
            report, script_edit_add_parameter_destination(
                        tx, edge->source_parameter_id, new_parameter_id));
        if (rc != NMO_OK) {
            return rc;
        }
        rc = rewrite_fold_check_destination(
            report, script_edit_remove_parameter_destination(
                        tx, edge->source_parameter_id,
                        edge->target_parameter_id));
        if (rc != NMO_OK) {
            return rc;
        }
    }

    for (size_t i = 0; i < report->boundary.parameter_out_count; ++i) {
        const nmo_behavior_boundary_parameter_edge_t *edge =
            &report->boundary.parameter_out[i];
        uint32_t new_index = rewrite_fold_port_index(report, true, false, i);
        nmo_object_id_t new_parameter_id = 0;
        rc = rewrite_fold_anchor_parameter_at(
            ctx, repo, report->anchor_id, false, new_index,
            &new_parameter_id);
        if (rc != NMO_OK) {
            rewrite_fold_report_reject(
                report, "parameter_map_target_missing",
                "Fold parameter map does not resolve to an anchor output "
                "parameter");
            return rc;
        }

        /* The outside target now reads from the anchor output. */
        rc = rewrite_fold_connect_parameter(
            tx, report, new_parameter_id, edge->target_parameter_id);
        if (rc != NMO_OK) {
            return rc;
        }
        rc = rewrite_fold_check_destination(
            report, script_edit_add_parameter_destination(
                        tx, new_parameter_id, edge->target_parameter_id));
        if (rc != NMO_OK) {
            return rc;
        }
        if (edge->source_parameter_id != new_parameter_id) {
            rc = rewrite_fold_check_destination(
                report, script_edit_remove_parameter_destination(
                            tx, edge->source_parameter_id,
                            edge->target_parameter_id));
            if (rc != NMO_OK) {
                return rc;
            }
        }
    }
    return NMO_OK;
}

static nmo_status_t rewrite_add_unique_delete_id(nmo_object_id_t **ids,
                                                 size_t *count,
                                                 size_t *capacity,
                                                 nmo_object_id_t id) {
    if (!ids || !count || !capacity || id == 0) {
        return NMO_OK;
    }
    for (size_t i = 0; i < *count; ++i) {
        if ((*ids)[i] == id) {
            return NMO_OK;
        }
    }
    if (*count == *capacity) {
        size_t next_capacity = *capacity ? *capacity * 2u : 16u;
        nmo_object_id_t *next =
            (nmo_object_id_t *)realloc(*ids, next_capacity * sizeof(**ids));
        if (!next) {
            return NMO_ERR_NOMEM;
        }
        *ids = next;
        *capacity = next_capacity;
    }
    (*ids)[(*count)++] = id;
    return NMO_OK;
}

static nmo_status_t rewrite_add_array_delete_ids(nmo_object_id_t **ids,
                                                 size_t *count,
                                                 size_t *capacity,
                                                 const nmo_array_t *array,
                                                 nmo_object_id_t keep_id) {
    if (!array || array->count == 0 || !array->data) {
        return NMO_OK;
    }
    for (size_t i = 0; i < array->count; ++i) {
        nmo_object_id_t id = nmo_behavior_ref_array_get_id(array, i);
        if (id == 0 || id == keep_id) {
            continue;
        }
        nmo_status_t rc = rewrite_add_unique_delete_id(ids, count, capacity, id);
        if (rc != NMO_OK) {
            return rc;
        }
    }
    return NMO_OK;
}

static nmo_status_t rewrite_fold_collect_delete_ids(
    nmo_context_t *ctx,
    nmo_object_repository_t *repo,
    const nmo_behavior_fold_report_t *report,
    nmo_object_id_t **out_ids,
    size_t *out_count) {
    if (!ctx || !repo || !report || !out_ids || !out_count) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_ids = NULL;
    *out_count = 0;

    nmo_object_id_t *ids = NULL;
    size_t count = 0;
    size_t capacity = 0;

    for (size_t i = 0; i < report->nodes_to_delete_count; ++i) {
        nmo_status_t rc = rewrite_add_unique_delete_id(
            &ids, &count, &capacity, report->nodes_to_delete[i]);
        if (rc != NMO_OK) {
            free(ids);
            return rc;
        }
    }
    for (size_t i = 0; i < report->control_links_to_delete_count; ++i) {
        nmo_status_t rc = rewrite_add_unique_delete_id(
            &ids, &count, &capacity,
            report->control_links_to_delete[i].link_id);
        if (rc != NMO_OK) {
            free(ids);
            return rc;
        }
    }

    for (size_t i = 0; i < report->selected_node_count; ++i) {
        nmo_object_id_t behavior_id = report->selected_nodes[i];
        nmo_object_t *object =
            nmo_object_repository_find_by_id(repo, behavior_id);
        if (!object || !rewrite_is_behavior_object(ctx, object)) {
            continue;
        }
        const nmo_behavior_state_t *state = rewrite_behavior_state(ctx, object);
        if (!state) {
            continue;
        }
        const nmo_array_t *arrays[] = {
            &state->local_parameters,
            &state->sub_behavior_links,
            &state->operations,
            &state->inputs,
            &state->outputs,
            &state->in_parameters,
            &state->out_parameters,
        };
        size_t array_count = (behavior_id != report->anchor_id) ? 7u : 3u;
        for (size_t a = 0; a < array_count; ++a) {
            nmo_status_t rc = rewrite_add_array_delete_ids(
                &ids, &count, &capacity, arrays[a], report->anchor_id);
            if (rc != NMO_OK) {
                free(ids);
                return rc;
            }
        }
    }

    *out_ids = ids;
    *out_count = count;
    return NMO_OK;
}

static nmo_status_t rewrite_fold_apply_script_tx(
    nmo_script_edit_tx_t *tx,
    nmo_context_t *ctx,
    nmo_document_t *document,
    const nmo_behavior_fold_desc_t *desc,
    nmo_behavior_fold_report_t *report) {
    nmo_status_t rc = rewrite_fold_analyze_document(ctx, document, desc, report);
    if (rc != NMO_OK) {
        return rc;
    }
    if (!report->preserve_boundary) {
        rewrite_fold_report_reject(
            report, "preserve_boundary_required",
            "Behavior fold write requires preserve-boundary");
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_object_id_t missing_child_id = 0;
    if (rewrite_fold_selection_has_unselected_child(
            ctx, nmo_document_internal_repository(document), report,
            &missing_child_id)) {
        (void)missing_child_id;
        rewrite_fold_report_reject(
            report, "selection_not_closed",
            "Selected graph fold must include child behavior from every "
            "selected graph or script");
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (rewrite_fold_report_is_single_anchor_only(report)) {
        nmo_object_repository_t *repo =
            nmo_document_internal_repository(document);
        nmo_object_t *anchor =
            repo ? nmo_object_repository_find_by_id(repo, report->anchor_id)
                 : NULL;
        if (!anchor || !rewrite_is_behavior_object(ctx, anchor)) {
            rewrite_fold_report_reject(report, "anchor_not_found",
                                       "Fold anchor behavior was not found");
            return NMO_ERR_NOT_FOUND;
        }
        nmo_behavior_state_t *state = rewrite_behavior_state(ctx, anchor);
        if (!rewrite_behavior_state_is_leaf_bb(state)) {
            rewrite_fold_report_reject(
                report, "anchor_not_leaf",
                "Single-node fold requires a leaf BB anchor");
            return NMO_ERR_INVALID_ARGUMENT;
        }
        rc = rewrite_fold_transform_anchor_in_tx(
            ctx, tx, desc, report, false);
        if (rc != NMO_OK) {
            return rc;
        }
        rewrite_fold_report_mark_writable(report);
        return NMO_OK;
    }
    if (rewrite_fold_report_is_closed_graph_anchor(report) &&
        report->can_write) {
        if (report->expand_ports)
            NMO_RETURN_IF_ERROR(rewrite_fold_expand_ports(tx, ctx, report));
        rc = rewrite_fold_rewire_control_boundary_in_tx(tx, ctx, report);
        if (rc != NMO_OK) {
            return rc;
        }
        rc = rewrite_fold_rewire_parameter_boundary_in_tx(tx, ctx, report);
        if (rc != NMO_OK) {
            return rc;
        }

        nmo_object_id_t *delete_ids = NULL;
        size_t delete_count = 0;
        rc = rewrite_fold_collect_delete_ids(
            ctx, nmo_document_internal_repository(document), report,
            &delete_ids, &delete_count);
        if (rc != NMO_OK) {
            rewrite_fold_report_reject(report, "delete_plan_failed",
                                       "Failed to build fold delete set");
            return rc;
        }
        rc = nmo_script_edit_defer_destroy_objects(
            tx, delete_ids, delete_count);
        free(delete_ids);
        if (rc != NMO_OK) {
            rewrite_fold_report_reject(report, "delete_failed",
                                       "Failed to defer folded graph objects");
            return rc;
        }

        rc = rewrite_fold_transform_anchor_in_tx(
            ctx, tx, desc, report, true);
        if (rc != NMO_OK) {
            return rc;
        }

        rewrite_fold_report_mark_writable(report);
        return NMO_OK;
    }
    if (!report->can_write) {
        if (report->write_blocker_count > 0) {
            rewrite_fold_report_reject(report,
                                       report->write_blockers[0].code,
                                       report->write_blockers[0].message);
        } else {
            rewrite_fold_report_reject(
                report, "unsupported",
                "Behavior fold write mode is not supported");
        }
        return NMO_ERR_INVALID_STATE;
    }

    rewrite_fold_report_reject(report, "unsupported",
                               "Behavior fold write mode is not supported");
    return NMO_ERR_NOT_IMPLEMENTED;
}

/* Document-level fold: one script edit transaction around the shared
 * transactional implementation, so every mutation path goes through
 * nmo_script_edit. */
static nmo_status_t rewrite_fold_apply_document(
    nmo_context_t *ctx,
    nmo_document_t *document,
    const nmo_behavior_fold_desc_t *desc,
    nmo_behavior_fold_report_t *report) {
    nmo_script_edit_tx_t *tx = NULL;
    nmo_status_t rc = nmo_script_edit_begin(document, "behavior fold", &tx);
    if (rc != NMO_OK) {
        rewrite_fold_report_reset_reject(
            report, "edit_begin_failed",
            "Failed to begin behavior fold edit");
        return rc;
    }
    rc = rewrite_fold_apply_script_tx(
        tx, ctx, nmo_script_edit_document(tx), desc, report);
    if (rc != NMO_OK) {
        nmo_script_edit_rollback(tx);
        return rc;
    }
    rc = nmo_script_edit_commit(tx);
    if (rc != NMO_OK) {
        rewrite_fold_report_reject(report, "commit_failed",
                                   "Failed to commit behavior fold");
    }
    return rc;
}

NMO_API nmo_status_t nmo_behavior_edit_fold_apply(
    nmo_document_t *document,
    const nmo_behavior_fold_desc_t *desc,
    nmo_behavior_fold_report_t *report) {
    nmo_context_t *ctx = nmo_document_get_context(document);
    if (!document || !ctx) {
        rewrite_fold_report_reset_reject(
            report, "invalid_argument",
            "Invalid behavior fold analysis arguments");
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return rewrite_fold_apply_document(ctx, document, desc, report);
}

NMO_API nmo_status_t nmo_behavior_edit_fold(
    nmo_document_t *document,
    const nmo_behavior_fold_desc_t *desc,
    nmo_behavior_fold_report_t *report) {
    return nmo_behavior_edit_fold_apply(document, desc, report);
}

NMO_API nmo_status_t nmo_behavior_edit_fold_in_script_tx(
    nmo_script_edit_tx_t *tx,
    const nmo_behavior_fold_desc_t *desc,
    nmo_behavior_fold_report_t *report) {
    nmo_document_t *document = nmo_script_edit_document(tx);
    nmo_document_edit_t *edit = nmo_script_edit_document_edit(tx);
    nmo_context_t *ctx = nmo_document_get_context(document);
    if (!tx || !document || !edit || !ctx) {
        rewrite_fold_report_reset_reject(
            report, "invalid_argument",
            "Invalid behavior fold transaction arguments");
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return rewrite_fold_apply_script_tx(tx, ctx, document, desc, report);
}
