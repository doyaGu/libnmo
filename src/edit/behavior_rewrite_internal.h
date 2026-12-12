/**
 * @file behavior_rewrite_internal.h
 * @brief Internal declarations shared by the behavior rewrite translation units.
 */

#ifndef NMO_BEHAVIOR_REWRITE_INTERNAL_H
#define NMO_BEHAVIOR_REWRITE_INTERNAL_H

#include "edit/nmo_behavior_edit.h"

#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_behaviorlink_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "object/nmo_statesave_ids.h"
#include "../document/document_internal.h"

bool rewrite_is_behavior_object(
    nmo_context_t *ctx,
    const nmo_object_t *object);

nmo_behavior_state_t *rewrite_behavior_state(
    nmo_context_t *ctx,
    nmo_object_t *object);

bool rewrite_behavior_state_is_leaf_bb(const nmo_behavior_state_t *state);

bool rewrite_fold_report_is_single_anchor_only(
    const nmo_behavior_fold_report_t *report);

bool rewrite_fold_report_is_closed_graph_anchor(
    const nmo_behavior_fold_report_t *report);

bool rewrite_fold_selection_has_unselected_child(
    nmo_context_t *ctx,
    nmo_object_repository_t *repo,
    const nmo_behavior_fold_report_t *report,
    nmo_object_id_t *out_missing_id);

uint32_t rewrite_fold_port_index(const nmo_behavior_fold_report_t *report,
                                 bool parameter, bool input, size_t edge);
uint32_t rewrite_fold_mapped_new_index(
    const nmo_behavior_fold_map_t *maps,
    size_t map_count,
    uint32_t old_index);

nmo_status_t rewrite_fold_anchor_io_at(
    nmo_context_t *ctx,
    nmo_object_repository_t *repo,
    nmo_object_id_t anchor_id,
    bool input,
    uint32_t index,
    nmo_object_id_t *out_io_id);

nmo_status_t rewrite_fold_anchor_parameter_at(
    nmo_context_t *ctx,
    nmo_object_repository_t *repo,
    nmo_object_id_t anchor_id,
    bool input,
    uint32_t index,
    nmo_object_id_t *out_parameter_id);

void rewrite_fold_report_reject(nmo_behavior_fold_report_t *report,
                                const char *code,
                                const char *message);

void rewrite_fold_report_reset_reject(nmo_behavior_fold_report_t *report,
                                      const char *code,
                                      const char *message);

void rewrite_fold_report_mark_writable(nmo_behavior_fold_report_t *report);

nmo_status_t rewrite_fold_analyze_document(
    nmo_context_t *ctx,
    nmo_document_t *document,
    const nmo_behavior_fold_desc_t *desc,
    nmo_behavior_fold_report_t *report);

#endif /* NMO_BEHAVIOR_REWRITE_INTERNAL_H */
