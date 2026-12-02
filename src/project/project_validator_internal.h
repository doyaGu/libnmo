/**
 * @file project_validator_internal.h
 * @brief Internal helpers shared between project validator translation units.
 */

#ifndef NMO_PROJECT_VALIDATOR_INTERNAL_H
#define NMO_PROJECT_VALIDATOR_INTERNAL_H

#include "project/nmo_project_validator.h"

#include "object/nmo_class_ids.h"
#include "project/nmo_asset_plan.h"
#include "project/nmo_project_plan.h"
#include "project/nmo_script_authoring.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

nmo_status_t project_validation_add_issue(
    nmo_project_validation_report_t *report,
    const char *code,
    const char *message);
nmo_status_t project_validation_add_issue_ex(
    nmo_project_validation_report_t *report,
    const char *code,
    const char *message,
    const char *subject_kind,
    const char *subject_name,
    const char *source_path);
bool project_validation_has_scene_handle(
    const nmo_project_plan_t *plan,
    uint32_t handle);
bool project_validation_has_object_handle(
    const nmo_project_plan_t *plan,
    uint32_t handle);
bool project_validation_get_object_by_handle(
    const nmo_project_plan_t *plan,
    uint32_t handle,
    nmo_project_object_desc_t *out_object);
bool project_validation_file_exists(const char *path);
nmo_status_t project_validation_read_file(
    const char *path,
    uint8_t **out_data,
    size_t *out_size);
bool project_validation_class_is_camera(nmo_class_id_t class_id);

nmo_status_t project_validation_check_objects(
    const nmo_project_plan_t *plan,
    nmo_project_validation_report_t *report);
nmo_status_t project_validation_check_assets(
    const nmo_project_plan_t *plan,
    nmo_project_validation_report_t *report);
nmo_status_t project_validation_check_shared_materials(
    const nmo_project_plan_t *plan,
    nmo_project_validation_report_t *report);

#endif /* NMO_PROJECT_VALIDATOR_INTERNAL_H */
