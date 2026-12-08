#include "project_executor_internal.h"

#include "document/nmo_document.h"
#include "document/nmo_document_file_state.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_save.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_context.h"
#include "object/nmo_mesh_optimize.h"
#include "object/nmo_object_edit.h"

#include <stdlib.h>
#include <string.h>
#include "../platform/platform.h"

static nmo_status_t project_report_validate_and_populate(
    const nmo_project_plan_t *plan,
    nmo_project_report_t *report)
{
    nmo_status_t status = nmo_project_validate_plan(plan, &report->validation);
    if (status != NMO_OK) {
        return status;
    }
    if (!report->validation.ok) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    status = project_report_populate_diff(report, plan);
    if (status != NMO_OK) {
        nmo_allocator_t fallback;
        nmo_allocator_t *alloc = project_report_allocator(report, &fallback);
        project_report_dispose_diffs(report);
        project_report_evidence_dispose(alloc, &report->evidence);
    }
    return status;
}

nmo_status_t nmo_project_executor_execute_dry_run(
    const nmo_project_plan_t *plan,
    nmo_project_report_t *report)
{
    if (!plan || !report) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and report are required");
    }

    NMO_RETURN_IF_ERROR(project_report_reset_for_execute(report));
    report->dry_run = true;
    nmo_status_t status = project_report_validate_and_populate(plan, report);
    if (status != NMO_OK) {
        return status;
    }
    report->ok = true;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_executor_execute_to_file(
    const nmo_project_plan_t *plan,
    const char *output_path,
    nmo_project_report_t *report)
{
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    if (!ctx) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to create project execution context");
    }
    nmo_status_t status =
        nmo_project_executor_execute_to_file_in(ctx, plan, output_path, report);
    nmo_context_release(ctx);
    return status;
}

nmo_status_t nmo_project_executor_execute_to_file_in(
    nmo_context_t *ctx,
    const nmo_project_plan_t *plan,
    const char *output_path,
    nmo_project_report_t *report)
{
    return nmo_project_executor_execute_to_file_ex(
        ctx, plan, output_path, NULL, NULL, NULL, report);
}

nmo_status_t nmo_project_executor_execute_to_file_ex(
    nmo_context_t *ctx,
    const nmo_project_plan_t *plan,
    const char *output_path,
    const nmo_save_options_t *save_options,
    const nmo_document_optimize_options_t *optimize_options,
    nmo_document_optimize_stats_t *out_optimize_stats,
    nmo_project_report_t *report)
{
    if (out_optimize_stats != NULL) {
        memset(out_optimize_stats, 0, sizeof(*out_optimize_stats));
    }
    if (!ctx || !plan || !output_path || !report) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "context, plan, output_path, and report are required");
    }

    NMO_RETURN_IF_ERROR(project_report_reset_for_execute(report));
    {
        nmo_allocator_t fallback;
        nmo_allocator_t *alloc = project_report_allocator(report, &fallback);
        report->output_path = project_executor_strdup(alloc, output_path);
    }
    if (!report->output_path) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to copy project output path");
    }

    nmo_status_t status = project_report_validate_and_populate(plan, report);
    if (status != NMO_OK) {
        return status;
    }

    nmo_context_retain(ctx); /* released with the rest below */

    const nmo_file_info_t generated_info = {.file_version = 8u};
    nmo_document_t *document = nmo_document_create(
        ctx, &(nmo_document_desc_t){.file_info = &generated_info});
    if (!document) {
        project_report_clear_rolled_back_results(report);
        nmo_context_release(ctx);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to create generated document");
    }

    nmo_document_edit_t *edit = NULL;
    status = nmo_document_edit_begin(document, "project generation", &edit);
    if (status != NMO_OK) {
        nmo_last_error_saved_t *error = nmo_last_error_save();
        project_report_clear_rolled_back_results(report);
        nmo_document_release(document);
        nmo_context_release(ctx);
        nmo_last_error_restore(error);
        return status;
    }

    const bool is_objects =
        nmo_project_plan_document_kind(plan) == NMO_PROJECT_DOCUMENT_OBJECTS;
    nmo_object_id_t level_id = 0;
    if (!is_objects) {
        nmo_object_id_t root_id = 0;
        nmo_object_create_desc_t root = {
            .class_id = NMO_CID_OBJECT,
            .name = nmo_project_plan_document_name(plan),
            .type_guid = NMO_GUID_NULL,
        };
        status = nmo_object_edit_create(edit, &root, &root_id);
        if (status != NMO_OK) {
            nmo_last_error_saved_t *error = nmo_last_error_save();
            nmo_document_edit_rollback(edit);
            project_report_clear_rolled_back_results(report);
            nmo_document_release(document);
            nmo_context_release(ctx);
            nmo_last_error_restore(error);
            return status;
        }

        /* CKLevel: what a player loads and launches, through its own scene */
        status = nmo_object_edit_create(
            edit,
            &(nmo_object_create_desc_t){
                .class_id = NMO_CID_LEVEL,
                .name = nmo_project_plan_document_name(plan),
                .type_guid = NMO_GUID_NULL,
            },
            &level_id);
    }

    nmo_project_runtime_object_t *objects = NULL;
    size_t object_count = 0u;
    if (status == NMO_OK) {
        status = nmo_project_author_scenes(
            edit, plan, level_id, &objects, &object_count);
    }
    if (status != NMO_OK) {
        nmo_last_error_saved_t *error = nmo_last_error_save();
        nmo_document_edit_rollback(edit);
        project_report_clear_rolled_back_results(report);
        nmo_document_release(document);
        nmo_context_release(ctx);
        nmo_last_error_restore(error);
        return status;
    }
    project_report_set_generated_object_ids(report, objects, object_count);

    status = nmo_project_author_assets(edit, plan, objects, object_count);
    if (status == NMO_OK) {
        status = nmo_project_author_groups(edit, plan, objects, object_count);
    }
    if (status != NMO_OK) {
        nmo_last_error_saved_t *error = nmo_last_error_save();
        nmo_document_edit_rollback(edit);
        free(objects);
        project_report_clear_rolled_back_results(report);
        nmo_document_release(document);
        nmo_context_release(ctx);
        nmo_last_error_restore(error);
        return status;
    }

    status = nmo_document_edit_commit(edit);
    if (status != NMO_OK) {
        nmo_last_error_saved_t *error = nmo_last_error_save();
        free(objects);
        project_report_clear_rolled_back_results(report);
        nmo_document_release(document);
        nmo_context_release(ctx);
        nmo_last_error_restore(error);
        return status;
    }

    status = nmo_project_author_scripts(document, plan, objects, object_count);
    free(objects);
    objects = NULL;
    if (status == NMO_OK && optimize_options != NULL) {
        status = nmo_document_optimize_meshes(
            document, optimize_options, out_optimize_stats);
    }
    if (status != NMO_OK) {
        nmo_last_error_saved_t *error = nmo_last_error_save();
        project_report_clear_rolled_back_results(report);
        nmo_document_release(document);
        nmo_context_release(ctx);
        nmo_last_error_restore(error);
        return status;
    }

    nmo_allocator_t fallback;
    nmo_allocator_t *ctx_alloc = nmo_context_get_allocator(ctx);
    if (!ctx_alloc) {
        fallback = nmo_allocator_default();
        ctx_alloc = &fallback;
    }
    size_t output_len = strlen(output_path);
    char *temp_path = (char *)nmo_alloc(ctx_alloc, output_len + 5u, 0u);
    if (!temp_path) {
        project_report_clear_rolled_back_results(report);
        nmo_document_release(document);
        nmo_context_release(ctx);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project temp output path");
    }
    memcpy(temp_path, output_path, output_len);
    memcpy(temp_path + output_len, ".tmp", 5u);

    (void)nmo_platform_remove(temp_path);
    status = nmo_document_save_file(document, temp_path, save_options);
    if (status == NMO_OK) {
        nmo_document_t *loaded = NULL;
        status = nmo_document_load_file(ctx, temp_path, NULL, &loaded);
        nmo_document_release(loaded);
    }
    report->evidence.post_load_checked = true;
    report->evidence.post_load_ok = status == NMO_OK;
    report->evidence.post_save_validate_checked = true;
    report->evidence.post_save_validate_ok = status == NMO_OK;
    if (status == NMO_OK) {
        if (nmo_platform_replace(temp_path, output_path, false) != 0) {
            status = NMO_ERR_CANT_WRITE_FILE;
            NMO_SET_LAST_ERROR(status, NMO_SEVERITY_ERROR,
                               "failed to publish generated project output: %s",
                               output_path);
        }
    }
    if (status != NMO_OK) {
        nmo_last_error_saved_t *error = nmo_last_error_save();
        (void)nmo_platform_remove(temp_path);
        project_report_clear_rolled_back_results(report);
        nmo_free(ctx_alloc, temp_path);
        nmo_document_release(document);
        nmo_context_release(ctx);
        nmo_last_error_restore(error);
        return status;
    }
    nmo_free(ctx_alloc, temp_path);
    nmo_document_release(document);
    nmo_context_release(ctx);

    report->ok = true;
    NMO_RETURN_OK();
}
