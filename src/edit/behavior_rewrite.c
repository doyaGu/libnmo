/**
 * @file behavior_rewrite.c
 * @brief Behavior graph fold: analysis, write-blocker checks, and the fold drivers.
 */

#include "behavior_rewrite_internal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

bool rewrite_is_behavior_object(
    nmo_context_t *ctx,
    const nmo_object_t *object) {
    const nmo_type_registry_t *registry =
        ctx ? nmo_context_get_type_registry(ctx) : NULL;
    return nmo_type_query_object_is_derived_from_class(
        registry, object, NMO_CID_BEHAVIOR);
}

nmo_behavior_state_t *rewrite_behavior_state(
    nmo_context_t *ctx,
    nmo_object_t *object) {
    const nmo_type_registry_t *registry =
        ctx ? nmo_context_get_type_registry(ctx) : NULL;
    return (nmo_behavior_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, object, CKPGUID_BEHAVIOR);
}

static nmo_status_t rewrite_fold_add_semantic_risks(
    nmo_document_t *document,
    nmo_behavior_fold_report_t *report) {
    if (!report) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return nmo_behavior_edit_collect_semantic_risks(
        document, &report->boundary,
        report->selected_nodes, report->selected_node_count,
        &report->semantic_risks, &report->semantic_risk_count);
}

static bool rewrite_id_in_set(const nmo_object_id_t *ids,
                              size_t count,
                              nmo_object_id_t id) {
    if (!ids || id == 0) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        if (ids[i] == id) {
            return true;
        }
    }
    return false;
}

static nmo_status_t rewrite_copy_array(void **out_items,
                                       size_t *out_count,
                                       const void *items,
                                       size_t count,
                                       size_t elem_size) {
    if (!out_items || !out_count || (!items && count > 0)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_items = NULL;
    *out_count = 0;
    if (count == 0) {
        return NMO_OK;
    }

    void *copy = malloc(count * elem_size);
    if (!copy) {
        return NMO_ERR_NOMEM;
    }
    memcpy(copy, items, count * elem_size);
    *out_items = copy;
    *out_count = count;
    return NMO_OK;
}

static nmo_status_t rewrite_build_nodes_to_delete(
    nmo_behavior_fold_report_t *report,
    const nmo_behavior_fold_desc_t *desc) {
    if (!report || !desc || desc->node_count == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    size_t delete_count = desc->node_count > 0 ? desc->node_count - 1 : 0;
    if (delete_count == 0) {
        return NMO_OK;
    }

    report->nodes_to_delete =
        (nmo_object_id_t *)malloc(delete_count *
                                  sizeof(*report->nodes_to_delete));
    if (!report->nodes_to_delete) {
        return NMO_ERR_NOMEM;
    }

    size_t out = 0;
    for (size_t i = 0; i < desc->node_count; ++i) {
        if (desc->node_ids[i] != report->representative_id) {
            report->nodes_to_delete[out++] = desc->node_ids[i];
        }
    }
    report->nodes_to_delete_count = out;
    return NMO_OK;
}

static nmo_status_t rewrite_add_delete_control_link(
    nmo_behavior_fold_report_t *report,
    const nmo_behavior_graph_edge_t *edge) {
    if (!report || !edge) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    size_t new_count = report->control_links_to_delete_count + 1;
    nmo_behavior_boundary_control_edge_t *new_edges =
        (nmo_behavior_boundary_control_edge_t *)realloc(
            report->control_links_to_delete,
            new_count * sizeof(*new_edges));
    if (!new_edges) {
        return NMO_ERR_NOMEM;
    }

    new_edges[report->control_links_to_delete_count] =
        (nmo_behavior_boundary_control_edge_t){
            .link_id = edge->link_id,
            .source_owner_id = edge->from_id,
            .source_io_id = edge->in_io_id,
            .target_owner_id = edge->to_id,
            .target_io_id = edge->out_io_id,
            .activation_delay = edge->activation_delay,
            .initial_activation_delay = edge->initial_activation_delay,
        };
    report->control_links_to_delete = new_edges;
    report->control_links_to_delete_count = new_count;
    return NMO_OK;
}

static nmo_status_t rewrite_build_delete_control_links(
    nmo_context_t *ctx,
    nmo_document_t *document,
    const nmo_behavior_fold_desc_t *desc,
    nmo_behavior_fold_report_t *report) {
    nmo_behavior_graph_t graph = {0};
    nmo_status_t rc = NMO_OK;

    if (!ctx || !document || !desc || !report) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (!nmo_behavior_graph_build(document, desc->parent_id,
                                  UINT32_MAX, &graph)) {
        return NMO_ERR_INVALID_STATE;
    }

    for (size_t i = 0; i < graph.edge_count; ++i) {
        const nmo_behavior_graph_edge_t *edge = &graph.edges[i];
        if (!edge->kind || strcmp(edge->kind, "behavior_link") != 0) {
            continue;
        }

        bool source_internal = rewrite_id_in_set(desc->node_ids,
                                                 desc->node_count,
                                                 edge->from_id);
        bool target_internal = rewrite_id_in_set(desc->node_ids,
                                                 desc->node_count,
                                                 edge->to_id);
        if (source_internal && target_internal) {
            rc = rewrite_add_delete_control_link(report, edge);
            if (rc != NMO_OK) {
                break;
            }
        }
    }

    nmo_behavior_graph_free(&graph);
    return rc;
}

static nmo_status_t rewrite_fold_validate_map_indices(
    nmo_behavior_fold_report_t *report,
    const nmo_behavior_fold_map_t *maps,
    size_t map_count,
    size_t boundary_count,
    const char *code,
    const char *message) {
    if (!report || !maps || map_count == 0) {
        return NMO_OK;
    }

    for (size_t i = 0; i < map_count; ++i) {
        if ((size_t)maps[i].old_index >= boundary_count) {
            rewrite_fold_report_reject(report, code, message);
            return NMO_ERR_INVALID_ARGUMENT;
        }
        for (size_t j = i + 1; j < map_count; ++j) {
            if (maps[i].old_index == maps[j].old_index) {
                rewrite_fold_report_reject(report, code, message);
                return NMO_ERR_INVALID_ARGUMENT;
            }
        }
    }
    return NMO_OK;
}

static nmo_status_t rewrite_fold_validate_map_targets(
    nmo_behavior_fold_report_t *report,
    const nmo_behavior_fold_map_t *maps,
    size_t map_count,
    uint32_t old_index_base,
    size_t boundary_count,
    const char *code,
    const char *message) {
    if (!report || !maps || map_count == 0 || boundary_count <= 1u) {
        return NMO_OK;
    }

    uint32_t old_index_limit = old_index_base + (uint32_t)boundary_count;
    for (size_t i = 0; i < map_count; ++i) {
        if (maps[i].old_index < old_index_base ||
            maps[i].old_index >= old_index_limit) {
            continue;
        }
        for (size_t j = i + 1; j < map_count; ++j) {
            if (maps[j].old_index < old_index_base ||
                maps[j].old_index >= old_index_limit) {
                continue;
            }
            if (maps[i].new_index == maps[j].new_index) {
                rewrite_fold_report_reject(report, code, message);
                return NMO_ERR_INVALID_ARGUMENT;
            }
        }
    }
    return NMO_OK;
}

static nmo_status_t rewrite_fold_validate_map_group(
    nmo_behavior_fold_report_t *report,
    const nmo_behavior_fold_map_t *maps,
    size_t map_count,
    size_t edge_count,
    const char *req_code,
    const char *req_msg,
    const char *invalid_code,
    const char *index_msg,
    uint32_t target_base,
    size_t target_count,
    const char *target_msg) {
    if (edge_count > 1u && map_count < edge_count) {
        rewrite_fold_report_reject(report, req_code, req_msg);
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_status_t rc = rewrite_fold_validate_map_indices(
        report, maps, map_count, edge_count, invalid_code, index_msg);
    if (rc != NMO_OK) {
        return rc;
    }
    return rewrite_fold_validate_map_targets(
        report, maps, map_count, target_base, target_count,
        invalid_code, target_msg);
}

static nmo_status_t rewrite_fold_validate_explicit_maps(
    nmo_behavior_fold_report_t *report) {
    if (!report || !report->preserve_boundary) {
        return NMO_OK;
    }

    nmo_status_t rc = rewrite_fold_validate_map_group(
        report, report->input_maps, report->input_map_count,
        report->boundary.control_in_count,
        "input_map_required",
        "preserve-boundary has multiple boundary control inputs; "
        "provide --map-input for each input edge",
        "input_map_invalid",
        "preserve-boundary input maps must reference existing boundary "
        "control input edges exactly once",
        0u, report->boundary.control_in_count,
        "preserve-boundary input maps must target distinct anchor "
        "control inputs");
    if (rc != NMO_OK) {
        return rc;
    }

    rc = rewrite_fold_validate_map_group(
        report, report->output_maps, report->output_map_count,
        report->boundary.control_out_count,
        "output_map_required",
        "preserve-boundary has multiple boundary control outputs; "
        "provide --map-output for each output edge",
        "output_map_invalid",
        "preserve-boundary output maps must reference existing boundary "
        "control output edges exactly once",
        0u, report->boundary.control_out_count,
        "preserve-boundary output maps must target distinct anchor "
        "control outputs");
    if (rc != NMO_OK) {
        return rc;
    }

    size_t parameter_edge_count = report->boundary.parameter_in_count +
                                  report->boundary.parameter_out_count;
    rc = rewrite_fold_validate_map_group(
        report, report->parameter_maps, report->parameter_map_count,
        parameter_edge_count,
        "parameter_map_required",
        "preserve-boundary has multiple boundary parameter edges; "
        "provide --map-param for each parameter edge",
        "parameter_map_invalid",
        "preserve-boundary parameter maps must reference existing boundary "
        "parameter edges exactly once",
        0u, report->boundary.parameter_in_count,
        "preserve-boundary parameter input maps must target distinct "
        "anchor input parameters");
    if (rc != NMO_OK) {
        return rc;
    }
    return rewrite_fold_validate_map_targets(
        report, report->parameter_maps, report->parameter_map_count,
        (uint32_t)report->boundary.parameter_in_count,
        report->boundary.parameter_out_count,
        "parameter_map_invalid",
        "preserve-boundary parameter output maps must target distinct "
        "anchor output parameters");
}

bool rewrite_fold_report_is_single_anchor_only(
    const nmo_behavior_fold_report_t *report) {
    return report &&
           report->selected_node_count == 1 &&
           report->nodes_to_delete_count == 0 &&
           report->control_links_to_delete_count == 0 &&
           report->boundary.parameter_in_count == 0 &&
           report->boundary.parameter_out_count == 0;
}

bool rewrite_fold_report_is_closed_graph_anchor(
    const nmo_behavior_fold_report_t *report) {
    return report &&
           report->selected_node_count > 1 &&
           report->nodes_to_delete_count > 0;
}

bool rewrite_behavior_state_is_leaf_bb(
    const nmo_behavior_state_t *state) {
    return state &&
           (state->flags & CKBEHAVIOR_BUILDINGBLOCK) != 0u &&
           (state->flags & CKBEHAVIOR_SCRIPT) == 0u &&
           state->sub_behaviors.count == 0 &&
           state->sub_behavior_links.count == 0 &&
           state->operations.count == 0;
}

void rewrite_fold_report_mark_writable(nmo_behavior_fold_report_t *report) {
    if (!report) {
        return;
    }
    free(report->write_blockers);
    report->write_blockers = NULL;
    report->write_blocker_count = 0;
    report->analysis_only = false;
    report->can_write = true;
}

static bool rewrite_fold_boundary_targets_are_writable(
    nmo_context_t *ctx,
    nmo_object_repository_t *repo,
    const nmo_behavior_fold_report_t *report);

static bool rewrite_fold_report_supports_single_anchor_write(
    nmo_context_t *ctx,
    nmo_object_repository_t *repo,
    const nmo_behavior_fold_report_t *report) {
    if (!rewrite_fold_report_is_single_anchor_only(report)) {
        return false;
    }
    nmo_object_t *anchor =
        repo ? nmo_object_repository_find_by_id(repo, report->anchor_id)
             : NULL;
    if (!anchor || !rewrite_is_behavior_object(ctx, anchor)) {
        return false;
    }
    return rewrite_behavior_state_is_leaf_bb(
        (const nmo_behavior_state_t *)rewrite_behavior_state(ctx, anchor));
}

static bool rewrite_fold_report_supports_closed_graph_write(
    nmo_context_t *ctx,
    nmo_object_repository_t *repo,
    const nmo_behavior_fold_report_t *report) {
    if (!rewrite_fold_report_is_closed_graph_anchor(report)) {
        return false;
    }
    nmo_object_t *anchor =
        repo ? nmo_object_repository_find_by_id(repo, report->anchor_id)
             : NULL;
    if (!anchor || !rewrite_is_behavior_object(ctx, anchor)) {
        return false;
    }
    const nmo_behavior_state_t *state = rewrite_behavior_state(ctx, anchor);
    if (!state ||
        (state->sub_behaviors.count == 0 &&
         !rewrite_behavior_state_is_leaf_bb(state))) {
        return false;
    }
    for (size_t i = 0; i < report->boundary.parameter_in_count; ++i) {
        uint32_t new_index = rewrite_fold_mapped_new_index(
            report->parameter_maps, report->parameter_map_count, (uint32_t)i);
        if ((size_t)new_index >= state->in_parameters.count) {
            return false;
        }
    }
    for (size_t i = 0; i < report->boundary.parameter_out_count; ++i) {
        uint32_t new_index = rewrite_fold_mapped_new_index(
            report->parameter_maps, report->parameter_map_count, (uint32_t)i);
        if ((size_t)new_index >= state->out_parameters.count) {
            return false;
        }
    }
    if (!rewrite_fold_boundary_targets_are_writable(ctx, repo, report)) {
        return false;
    }
    nmo_object_id_t missing_child_id = 0;
    return !rewrite_fold_selection_has_unselected_child(ctx, repo, report,
                                                        &missing_child_id);
}

static bool rewrite_selected_behavior_has_unselected_child(
    nmo_context_t *ctx,
    nmo_object_repository_t *repo,
    const nmo_behavior_state_t *state,
    const nmo_object_id_t *selected_ids,
    size_t selected_count,
    nmo_object_id_t *out_missing_id) {
    if (!state || state->sub_behaviors.count == 0) {
        return false;
    }

    for (size_t i = 0; i < state->sub_behaviors.count; ++i) {
        nmo_object_id_t child_id = nmo_behavior_ref_array_get_id(
            &state->sub_behaviors, i);
        if (child_id == 0) continue;
        if (!rewrite_id_in_set(selected_ids, selected_count, child_id)) {
            if (out_missing_id) {
                *out_missing_id = child_id;
            }
            return true;
        }

        nmo_object_t *child =
            repo ? nmo_object_repository_find_by_id(repo, child_id)
                 : NULL;
        if (!child || !rewrite_is_behavior_object(ctx, child)) {
            continue;
        }
        const nmo_behavior_state_t *child_state =
            rewrite_behavior_state(ctx, child);
        if (rewrite_selected_behavior_has_unselected_child(
                ctx, repo, child_state, selected_ids, selected_count,
                out_missing_id)) {
            return true;
        }
    }
    return false;
}

bool rewrite_fold_selection_has_unselected_child(
    nmo_context_t *ctx,
    nmo_object_repository_t *repo,
    const nmo_behavior_fold_report_t *report,
    nmo_object_id_t *out_missing_id) {
    if (!report || !report->selected_nodes) {
        return false;
    }
    for (size_t i = 0; i < report->selected_node_count; ++i) {
        nmo_object_t *object = repo
            ? nmo_object_repository_find_by_id(repo, report->selected_nodes[i])
            : NULL;
        if (!object || !rewrite_is_behavior_object(ctx, object)) {
            continue;
        }
        const nmo_behavior_state_t *state =
            rewrite_behavior_state(ctx, object);
        if (rewrite_selected_behavior_has_unselected_child(
                ctx, repo, state, report->selected_nodes,
                report->selected_node_count, out_missing_id)) {
            return true;
        }
    }
    return false;
}

uint32_t rewrite_fold_mapped_new_index(
    const nmo_behavior_fold_map_t *maps,
    size_t map_count,
    uint32_t old_index) {
    for (size_t i = 0; maps && i < map_count; ++i) {
        if (maps[i].old_index == old_index) {
            return maps[i].new_index;
        }
    }
    return old_index;
}

static nmo_status_t rewrite_fold_anchor_ref_at(
    nmo_context_t *ctx,
    nmo_object_repository_t *repo,
    nmo_object_id_t anchor_id,
    bool is_parameter,
    bool input,
    uint32_t index,
    nmo_object_id_t *out_id) {
    if (!repo || !out_id) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_id = 0;
    nmo_object_t *anchor = nmo_object_repository_find_by_id(repo, anchor_id);
    if (!anchor || !rewrite_is_behavior_object(ctx, anchor)) {
        return NMO_ERR_NOT_FOUND;
    }
    const nmo_behavior_state_t *state = rewrite_behavior_state(ctx, anchor);
    if (!state) {
        return NMO_ERR_INVALID_STATE;
    }
    const nmo_array_t *refs = is_parameter
        ? (input ? &state->in_parameters : &state->out_parameters)
        : (input ? &state->inputs : &state->outputs);
    if (index >= refs->count || !refs->data) {
        return NMO_ERR_NOT_FOUND;
    }

    *out_id = nmo_behavior_ref_array_get_id(refs, index);
    return *out_id != 0 ? NMO_OK : NMO_ERR_NOT_FOUND;
}

nmo_status_t rewrite_fold_anchor_io_at(
    nmo_context_t *ctx,
    nmo_object_repository_t *repo,
    nmo_object_id_t anchor_id,
    bool input,
    uint32_t index,
    nmo_object_id_t *out_io_id) {
    return rewrite_fold_anchor_ref_at(
        ctx, repo, anchor_id, false, input, index, out_io_id);
}

nmo_status_t rewrite_fold_anchor_parameter_at(
    nmo_context_t *ctx,
    nmo_object_repository_t *repo,
    nmo_object_id_t anchor_id,
    bool input,
    uint32_t index,
    nmo_object_id_t *out_parameter_id) {
    return rewrite_fold_anchor_ref_at(
        ctx, repo, anchor_id, true, input, index, out_parameter_id);
}

static bool rewrite_fold_boundary_targets_are_writable(
    nmo_context_t *ctx,
    nmo_object_repository_t *repo,
    const nmo_behavior_fold_report_t *report) {
    if (!ctx || !repo || !report || !report->preserve_boundary) {
        return true;
    }

    for (size_t i = 0; i < report->boundary.control_in_count; ++i) {
        uint32_t new_index = rewrite_fold_mapped_new_index(
            report->input_maps, report->input_map_count, (uint32_t)i);
        nmo_object_id_t io_id = 0;
        if (rewrite_fold_anchor_io_at(
                ctx, repo, report->anchor_id, true, new_index, &io_id) !=
            NMO_OK) {
            return false;
        }
    }

    for (size_t i = 0; i < report->boundary.control_out_count; ++i) {
        uint32_t new_index = rewrite_fold_mapped_new_index(
            report->output_maps, report->output_map_count, (uint32_t)i);
        nmo_object_id_t io_id = 0;
        if (rewrite_fold_anchor_io_at(
                ctx, repo, report->anchor_id, false, new_index, &io_id) !=
            NMO_OK) {
            return false;
        }
    }

    for (size_t i = 0; i < report->boundary.parameter_in_count; ++i) {
        uint32_t new_index = rewrite_fold_mapped_new_index(
            report->parameter_maps, report->parameter_map_count,
            (uint32_t)i);
        nmo_object_id_t parameter_id = 0;
        if (rewrite_fold_anchor_parameter_at(
                ctx, repo, report->anchor_id, true, new_index,
                &parameter_id) != NMO_OK) {
            return false;
        }
    }

    for (size_t i = 0; i < report->boundary.parameter_out_count; ++i) {
        uint32_t old_index = (uint32_t)report->boundary.parameter_in_count +
                             (uint32_t)i;
        uint32_t new_index = rewrite_fold_mapped_new_index(
            report->parameter_maps, report->parameter_map_count, old_index);
        nmo_object_id_t parameter_id = 0;
        if (rewrite_fold_anchor_parameter_at(
                ctx, repo, report->anchor_id, false, new_index,
                &parameter_id) != NMO_OK) {
            return false;
        }
    }

    return true;
}

void rewrite_fold_report_reject(nmo_behavior_fold_report_t *report,
                                const char *code,
                                const char *message) {
    if (!report) {
        return;
    }
    report->rejected = true;
    report->diagnostic_code = code;
    report->diagnostic_message = message;
}

void rewrite_fold_report_reset_reject(nmo_behavior_fold_report_t *report,
                                      const char *code,
                                      const char *message) {
    if (!report) {
        return;
    }
    memset(report, 0, sizeof(*report));
    rewrite_fold_report_reject(report, code, message);
}

static nmo_status_t rewrite_fold_add_write_blocker(
    nmo_behavior_fold_report_t *report,
    const char *code,
    const char *message) {
    if (!report || !code || !message) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    size_t new_count = report->write_blocker_count + 1;
    nmo_behavior_fold_write_blocker_t *new_blockers =
        (nmo_behavior_fold_write_blocker_t *)realloc(
            report->write_blockers, new_count * sizeof(*new_blockers));
    if (!new_blockers) {
        return NMO_ERR_NOMEM;
    }

    new_blockers[report->write_blocker_count] =
        (nmo_behavior_fold_write_blocker_t){
            .code = code,
            .message = message,
        };
    report->write_blockers = new_blockers;
    report->write_blocker_count = new_count;
    return NMO_OK;
}

nmo_status_t rewrite_fold_analyze_document(
    nmo_context_t *ctx,
    nmo_document_t *document,
    const nmo_behavior_fold_desc_t *desc,
    nmo_behavior_fold_report_t *report) {
    nmo_object_repository_t *repo = NULL;
    if (report) {
        memset(report, 0, sizeof(*report));
    }
    if (!ctx || !document || !desc || !report || desc->parent_id == 0 ||
        !desc->node_ids || desc->node_count == 0 ||
        nmo_guid_is_null(desc->block_guid)) {
        rewrite_fold_report_reject(report, "invalid_argument",
                                   "Invalid behavior fold analysis arguments");
        return NMO_ERR_INVALID_ARGUMENT;
    }
    repo = nmo_document_internal_repository(document);
    if (!repo) {
        rewrite_fold_report_reject(report, "invalid_state",
                                   "Behavior fold repository is unavailable");
        return NMO_ERR_INVALID_STATE;
    }

    report->analysis_only = true;
    report->can_write = false;
    nmo_object_id_t anchor_id =
        desc->anchor_id != 0 ? desc->anchor_id : desc->node_ids[0];
    report->parent_id = desc->parent_id;
    report->anchor_id = anchor_id;
    report->representative_id = anchor_id;
    report->target_guid = desc->block_guid;
    report->target_name = desc->name;
    report->target_version =
        desc->block_version != 0 ? desc->block_version : 65536u;
    report->preserve_boundary = desc->preserve_boundary;
    report->preserve_links = desc->preserve_boundary || desc->preserve_links;
    report->preserve_params = desc->preserve_boundary || desc->preserve_params;
    report->interface_mode = desc->interface_mode;

    if (rewrite_id_in_set(desc->node_ids, desc->node_count,
                          desc->parent_id)) {
        rewrite_fold_report_reject(
            report, "parent_selected",
            "Selected fold nodes must not include the parent behavior");
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (desc->anchor_id != 0 &&
        !rewrite_id_in_set(desc->node_ids, desc->node_count,
                           desc->anchor_id)) {
        rewrite_fold_report_reject(
            report, "anchor_not_selected",
            "Fold anchor must be one of the selected nodes");
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_status_t rc = rewrite_copy_array(
        (void **)&report->selected_nodes, &report->selected_node_count,
        desc->node_ids, desc->node_count, sizeof(*desc->node_ids));
    if (rc != NMO_OK) {
        rewrite_fold_report_reject(report, "out_of_memory",
                                   "Failed to copy selected fold nodes");
        goto fail;
    }

    rc = rewrite_copy_array(
        (void **)&report->input_maps, &report->input_map_count,
        desc->input_maps, desc->input_map_count, sizeof(*desc->input_maps));
    if (rc != NMO_OK) {
        rewrite_fold_report_reject(report, "out_of_memory",
                                   "Failed to copy fold input maps");
        goto fail;
    }

    rc = rewrite_copy_array(
        (void **)&report->output_maps, &report->output_map_count,
        desc->output_maps, desc->output_map_count, sizeof(*desc->output_maps));
    if (rc != NMO_OK) {
        rewrite_fold_report_reject(report, "out_of_memory",
                                   "Failed to copy fold output maps");
        goto fail;
    }

    rc = rewrite_copy_array(
        (void **)&report->parameter_maps, &report->parameter_map_count,
        desc->parameter_maps, desc->parameter_map_count,
        sizeof(*desc->parameter_maps));
    if (rc != NMO_OK) {
        rewrite_fold_report_reject(report, "out_of_memory",
                                   "Failed to copy fold parameter maps");
        goto fail;
    }

    rc = rewrite_fold_add_write_blocker(
        report, "analysis_only",
        "Behavior fold write mode is not implemented yet");
    if (rc != NMO_OK) {
        rewrite_fold_report_reject(report, "out_of_memory",
                                   "Failed to record fold write blocker");
        goto fail;
    }

    rc = rewrite_build_nodes_to_delete(report, desc);
    if (rc != NMO_OK) {
        rewrite_fold_report_reject(report, "out_of_memory",
                                   "Failed to build fold delete node plan");
        goto fail;
    }

    if (!nmo_behavior_boundary_build_for_nodes(document,
                                               desc->parent_id,
                                               desc->node_ids,
                                               desc->node_count,
                                               &report->boundary)) {
        nmo_error_code_t code = nmo_last_error_code();
        rewrite_fold_report_reject(report, "boundary_failed",
                                   "Failed to build selected fold boundary");
        rc = (code == NMO_ERR_INVALID_ARGUMENT || code == NMO_ERR_NOT_FOUND)
            ? code
            : NMO_ERR_INVALID_STATE;
        goto fail;
    }

    rc = rewrite_fold_add_semantic_risks(document, report);
    if (rc != NMO_OK) {
        rewrite_fold_report_reject(report, "out_of_memory",
                                   "Failed to build fold semantic risks");
        goto fail;
    }

    rc = rewrite_fold_validate_explicit_maps(report);
    if (rc != NMO_OK) {
        return rc;
    }

    rc = rewrite_build_delete_control_links(ctx, document, desc, report);
    if (rc != NMO_OK) {
        rewrite_fold_report_reject(report, "control_plan_failed",
                                   "Failed to build fold control plan");
        goto fail;
    }

    if (rewrite_fold_report_supports_single_anchor_write(ctx, repo, report) ||
        rewrite_fold_report_supports_closed_graph_write(ctx, repo, report)) {
        rewrite_fold_report_mark_writable(report);
    }

    return NMO_OK;

fail:
    nmo_behavior_edit_fold_report_free(report);
    return rc;
}

NMO_API void nmo_behavior_edit_fold_report_free(
    nmo_behavior_fold_report_t *report) {
    if (!report) {
        return;
    }
    free(report->selected_nodes);
    free(report->nodes_to_delete);
    free(report->input_maps);
    free(report->output_maps);
    free(report->parameter_maps);
    free(report->control_links_to_delete);
    free(report->write_blockers);
    free(report->semantic_risks);
    nmo_behavior_boundary_free(&report->boundary);
    memset(report, 0, sizeof(*report));
}

NMO_API nmo_status_t nmo_behavior_edit_fold_analyze(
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
    return rewrite_fold_analyze_document(ctx, document, desc, report);
}
