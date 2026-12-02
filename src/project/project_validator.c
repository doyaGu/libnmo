#include "project_validator_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../platform/platform.h"

static char *project_validation_strdup(const char *src)
{
    if (!src) {
        return NULL;
    }

    size_t len = strlen(src);
    char *copy = (char *)malloc(len + 1u);
    if (!copy) {
        return NULL;
    }
    memcpy(copy, src, len + 1u);
    return copy;
}

static void project_validation_clear(nmo_project_validation_report_t *report)
{
    if (!report) {
        return;
    }

    for (size_t i = 0; i < report->issue_count; ++i) {
        free(report->issues[i].code);
        free(report->issues[i].message);
        free(report->issues[i].subject_kind);
        free(report->issues[i].subject_name);
        free(report->issues[i].source_path);
    }
    free(report->issues);
    report->issues = NULL;
    report->issue_count = 0u;
    report->issue_capacity = 0u;
    report->ok = false;
}

nmo_status_t project_validation_add_issue(
    nmo_project_validation_report_t *report,
    const char *code,
    const char *message)
{
    return project_validation_add_issue_ex(
        report, code, message, NULL, NULL, NULL);
}

nmo_status_t project_validation_add_issue_ex(
    nmo_project_validation_report_t *report,
    const char *code,
    const char *message,
    const char *subject_kind,
    const char *subject_name,
    const char *source_path)
{
    if (!report || !code) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "validation report and issue code are required");
    }

    if (report->issue_count == report->issue_capacity) {
        size_t new_capacity = report->issue_capacity ? report->issue_capacity * 2u : 4u;
        nmo_project_validation_issue_t *new_issues =
            (nmo_project_validation_issue_t *)realloc(
                report->issues,
                new_capacity * sizeof(*new_issues));
        if (!new_issues) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate project validation issue");
        }
        memset(new_issues + report->issue_capacity,
               0,
               (new_capacity - report->issue_capacity) * sizeof(*new_issues));
        report->issues = new_issues;
        report->issue_capacity = new_capacity;
    }

    nmo_project_validation_issue_t *issue = &report->issues[report->issue_count];
    issue->code = project_validation_strdup(code);
    issue->message = project_validation_strdup(message ? message : code);
    issue->subject_kind = project_validation_strdup(subject_kind);
    issue->subject_name = project_validation_strdup(subject_name);
    issue->source_path = project_validation_strdup(source_path);
    if (!issue->code || !issue->message ||
        (subject_kind && !issue->subject_kind) ||
        (subject_name && !issue->subject_name) ||
        (source_path && !issue->source_path)) {
        free(issue->code);
        free(issue->message);
        free(issue->subject_kind);
        free(issue->subject_name);
        free(issue->source_path);
        memset(issue, 0, sizeof(*issue));
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to copy project validation issue");
    }

    report->issue_count++;
    NMO_RETURN_OK();
}

void nmo_project_validation_report_init(nmo_project_validation_report_t *report)
{
    if (!report) {
        return;
    }
    memset(report, 0, sizeof(*report));
}

void nmo_project_validation_report_dispose(nmo_project_validation_report_t *report)
{
    if (!report) {
        return;
    }
    project_validation_clear(report);
}

bool nmo_project_validation_contains(
    const nmo_project_validation_report_t *report,
    const char *code)
{
    if (!report || !code) {
        return false;
    }

    for (size_t i = 0; i < report->issue_count; ++i) {
        if (report->issues[i].code && strcmp(report->issues[i].code, code) == 0) {
            return true;
        }
    }

    return false;
}

bool project_validation_has_scene_handle(
    const nmo_project_plan_t *plan,
    uint32_t handle)
{
    size_t scene_count = nmo_project_plan_scene_count(plan);
    for (size_t i = 0; i < scene_count; ++i) {
        nmo_project_scene_desc_t scene = {0};
        if (nmo_project_plan_get_scene(plan, i, &scene) == NMO_OK &&
            scene.handle == handle) {
            return true;
        }
    }
    return false;
}

bool project_validation_has_object_handle(
    const nmo_project_plan_t *plan,
    uint32_t handle)
{
    return project_validation_get_object_by_handle(plan, handle, NULL);
}

bool project_validation_get_object_by_handle(
    const nmo_project_plan_t *plan,
    uint32_t handle,
    nmo_project_object_desc_t *out_object)
{
    size_t object_count = nmo_project_plan_object_count(plan);
    for (size_t i = 0; i < object_count; ++i) {
        nmo_project_object_desc_t object = {0};
        if (nmo_project_plan_get_object(plan, i, &object) == NMO_OK &&
            object.handle == handle) {
            if (out_object) {
                *out_object = object;
            }
            return true;
        }
    }
    return false;
}

bool project_validation_file_exists(const char *path)
{
    if (!path || path[0] == '\0') {
        return false;
    }
    FILE *file = nmo_platform_fopen(path, "rb");
    if (!file) {
        return false;
    }
    fclose(file);
    return true;
}

nmo_status_t project_validation_read_file(
    const char *path,
    uint8_t **out_data,
    size_t *out_size)
{
    if (!path || !out_data || !out_size) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "file read arguments are required");
    }
    *out_data = NULL;
    *out_size = 0u;

    FILE *fp = nmo_platform_fopen(path, "rb");
    if (!fp) {
        NMO_RETURN_ERROR(NMO_ERR_CANT_OPEN_FILE, NMO_SEVERITY_ERROR,
                         "failed to open project asset file");
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        NMO_RETURN_ERROR(NMO_ERR_CANT_READ_FILE, NMO_SEVERITY_ERROR,
                         "failed to seek project asset file");
    }
    long size = ftell(fp);
    if (size < 0) {
        fclose(fp);
        NMO_RETURN_ERROR(NMO_ERR_CANT_READ_FILE, NMO_SEVERITY_ERROR,
                         "failed to size project asset file");
    }
    rewind(fp);
    uint8_t *data = (uint8_t *)malloc((size_t)size + 1u);
    if (!data) {
        fclose(fp);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project asset file buffer");
    }
    if ((size_t)size > 0u &&
        fread(data, 1u, (size_t)size, fp) != (size_t)size) {
        free(data);
        fclose(fp);
        NMO_RETURN_ERROR(NMO_ERR_CANT_READ_FILE, NMO_SEVERITY_ERROR,
                         "failed to read project asset file");
    }
    fclose(fp);
    data[size] = 0u;
    *out_data = data;
    *out_size = (size_t)size;
    NMO_RETURN_OK();
}

static nmo_status_t project_validation_check_duplicate_scenes(
    const nmo_project_plan_t *plan,
    nmo_project_validation_report_t *report)
{
    const bool is_objects =
        nmo_project_plan_document_kind(plan) == NMO_PROJECT_DOCUMENT_OBJECTS;
    size_t scene_count = nmo_project_plan_scene_count(plan);
    for (size_t i = 0; i < scene_count; ++i) {
        nmo_project_scene_desc_t lhs = {0};
        NMO_RETURN_IF_ERROR(nmo_project_plan_get_scene(plan, i, &lhs));
        if (is_objects &&
            (lhs.active_camera_handle != 0u ||
             lhs.startup_active ||
             lhs.has_background_color ||
             lhs.has_ambient_light ||
             lhs.has_fog)) {
            NMO_RETURN_IF_ERROR(project_validation_add_issue_ex(
                report,
                "objects_document_scene_settings",
                "Object library document cannot configure scene camera, startup state, or environment",
                "scene",
                lhs.name,
                lhs.source_path));
        }
        for (size_t j = i + 1u; j < scene_count; ++j) {
            nmo_project_scene_desc_t rhs = {0};
            NMO_RETURN_IF_ERROR(nmo_project_plan_get_scene(plan, j, &rhs));
            if (lhs.handle == rhs.handle) {
                NMO_RETURN_IF_ERROR(project_validation_add_issue(
                    report,
                    "duplicate_scene_handle",
                    "Project scene handles must be unique"));
            }
        }
        if (lhs.active_camera_handle != 0u) {
            nmo_project_object_desc_t camera = {0};
            if (!project_validation_get_object_by_handle(
                    plan, lhs.active_camera_handle, &camera)) {
                NMO_RETURN_IF_ERROR(project_validation_add_issue_ex(
                    report,
                    "missing_active_camera",
                    "Project scene active camera references a missing object",
                    "scene", lhs.name, lhs.active_camera_source_path));
            } else {
                if (camera.scene_handle != lhs.handle) {
                    NMO_RETURN_IF_ERROR(project_validation_add_issue_ex(
                        report,
                        "active_camera_outside_scene",
                        "Project scene active camera must belong to the scene",
                        "scene", lhs.name, lhs.active_camera_source_path));
                }
                if (!project_validation_class_is_camera(camera.class_id)) {
                    NMO_RETURN_IF_ERROR(project_validation_add_issue_ex(
                        report,
                        "invalid_active_camera_class",
                        "Project scene active camera must be camera-compatible",
                        "scene", lhs.name, lhs.active_camera_source_path));
                }
            }
        }
    }
    NMO_RETURN_OK();
}

static nmo_status_t project_validation_check_scripts(
    const nmo_project_plan_t *plan,
    nmo_project_validation_report_t *report)
{
    size_t script_count = nmo_project_plan_script_count(plan);
    for (size_t i = 0u; i < script_count; ++i) {
        nmo_project_script_desc_t script = {0};
        NMO_RETURN_IF_ERROR(nmo_project_plan_get_script(plan, i, &script));

        if (script.object_handle == 0u ||
            !project_validation_has_object_handle(plan, script.object_handle)) {
            NMO_RETURN_IF_ERROR(project_validation_add_issue(
                report,
                "missing_script_object",
                "Project script references a missing object handle"));
        }
        if (!script.name || script.name[0] == '\0') {
            NMO_RETURN_IF_ERROR(project_validation_add_issue(
                report,
                "missing_script_name",
                "Project script requires a non-empty name"));
        }
        for (size_t step_index = 0u; step_index < script.step_count; ++step_index) {
            nmo_project_script_step_desc_t step = {0};
            NMO_RETURN_IF_ERROR(nmo_project_plan_get_script_step(
                plan, script.handle, step_index, &step));
            if (step.kind != NMO_PROJECT_SCRIPT_STEP_DEBUG_OUTPUT &&
                step.kind != NMO_PROJECT_SCRIPT_STEP_ON_START_DEBUG_OUTPUT &&
                step.kind !=
                    NMO_PROJECT_SCRIPT_STEP_SCENE_ON_START_DEBUG_OUTPUT &&
                step.kind != NMO_PROJECT_SCRIPT_STEP_TIMER_DEBUG_OUTPUT &&
                step.kind != NMO_PROJECT_SCRIPT_STEP_INPUT_KEY_DEBUG_OUTPUT &&
                step.kind !=
                    NMO_PROJECT_SCRIPT_STEP_OBJECT_TRIGGER_DEBUG_OUTPUT &&
                step.kind !=
                    NMO_PROJECT_SCRIPT_STEP_SCENE_START_THEN_TIMER_DEBUG_OUTPUT) {
                NMO_RETURN_IF_ERROR(project_validation_add_issue(
                    report,
                    "unsupported_script_template",
                    "Project script step kind is not supported"));
            }
        }

        for (size_t j = i + 1u; j < script_count; ++j) {
            nmo_project_script_desc_t other = {0};
            NMO_RETURN_IF_ERROR(nmo_project_plan_get_script(plan, j, &other));
            if (script.handle == other.handle) {
                NMO_RETURN_IF_ERROR(project_validation_add_issue(
                    report,
                    "duplicate_script_handle",
                    "Project script handles must be unique"));
            }
        }
    }
    NMO_RETURN_OK();
}

static nmo_status_t project_validation_check_groups(
    const nmo_project_plan_t *plan,
    nmo_project_validation_report_t *report)
{
    size_t group_count = nmo_project_plan_group_count(plan);
    for (size_t i = 0u; i < group_count; ++i) {
        nmo_project_group_desc_t group = {0};
        NMO_RETURN_IF_ERROR(nmo_project_plan_get_group(plan, i, &group));

        for (size_t m = 0u; m < group.member_count; ++m) {
            if (!project_validation_has_object_handle(plan, group.member_handles[m])) {
                NMO_RETURN_IF_ERROR(project_validation_add_issue_ex(
                    report,
                    "missing_group_member",
                    "Project group references a missing object handle",
                    "group", group.name, group.source_path));
            }
        }
        /* Games find their groups by name, so two of the same name would
           leave one of them unreachable. */
        for (size_t j = i + 1u; j < group_count; ++j) {
            nmo_project_group_desc_t other = {0};
            NMO_RETURN_IF_ERROR(nmo_project_plan_get_group(plan, j, &other));
            if (group.name && other.name && strcmp(group.name, other.name) == 0) {
                NMO_RETURN_IF_ERROR(project_validation_add_issue_ex(
                    report,
                    "duplicate_group_name",
                    "Project group names must be unique",
                    "group", other.name, other.source_path));
            }
        }
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_validate_plan(
    const nmo_project_plan_t *plan,
    nmo_project_validation_report_t *report)
{
    if (!plan || !report) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and validation report are required");
    }

    project_validation_clear(report);

    const char *document_name = nmo_project_plan_document_name(plan);
    if (!document_name || document_name[0] == '\0') {
        NMO_RETURN_IF_ERROR(project_validation_add_issue(
            report,
            "missing_document_name",
            "Project plan requires a document name"));
    }

    NMO_RETURN_IF_ERROR(project_validation_check_duplicate_scenes(plan, report));
    NMO_RETURN_IF_ERROR(project_validation_check_objects(plan, report));
    NMO_RETURN_IF_ERROR(project_validation_check_assets(plan, report));
    NMO_RETURN_IF_ERROR(project_validation_check_scripts(plan, report));
    NMO_RETURN_IF_ERROR(project_validation_check_groups(plan, report));
    NMO_RETURN_IF_ERROR(project_validation_check_shared_materials(plan, report));

    report->ok = report->issue_count == 0u;
    NMO_RETURN_OK();
}
