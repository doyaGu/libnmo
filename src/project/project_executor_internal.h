/**
 * @file project_executor_internal.h
 * @brief Internal declarations shared across project report and executor units.
 */

#ifndef NMO_PROJECT_EXECUTOR_INTERNAL_H
#define NMO_PROJECT_EXECUTOR_INTERNAL_H

#include "project/nmo_project_executor.h"
#include "project_internal.h"

#include "core/nmo_allocator_util.h"
#include "project/nmo_asset_plan.h"
#include "project/nmo_project_plan.h"
#include "project/nmo_script_authoring.h"

#include <stdbool.h>
#include <stddef.h>

nmo_allocator_t *project_report_allocator(
    const nmo_project_report_t *report,
    nmo_allocator_t *fallback);
char *project_executor_strdup(nmo_allocator_t *alloc, const char *src);
void *project_report_grow_array(
    nmo_allocator_t *alloc,
    void *ptr,
    size_t count,
    size_t elem_size,
    size_t *out_next_count);
void project_report_dispose_diffs(nmo_project_report_t *report);
void project_report_evidence_dispose(
    nmo_allocator_t *alloc,
    nmo_project_report_evidence_t *evidence);
bool project_report_created_contains(
    const nmo_project_report_diff_t *diff,
    const char *name);
bool project_report_get_object_by_handle(
    const nmo_project_plan_t *plan,
    uint32_t handle,
    nmo_project_object_desc_t *out_object);
void project_report_set_generated_object_ids(
    nmo_project_report_t *report,
    const nmo_project_runtime_object_t *objects,
    size_t object_count);
nmo_status_t project_report_reset_for_execute(nmo_project_report_t *report);
void project_report_clear_rolled_back_results(nmo_project_report_t *report);
nmo_status_t project_report_populate_diff(
    nmo_project_report_t *report,
    const nmo_project_plan_t *plan);

#endif /* NMO_PROJECT_EXECUTOR_INTERNAL_H */
