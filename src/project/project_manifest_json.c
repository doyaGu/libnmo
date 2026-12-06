#include "project_manifest_json_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char *manifest_strdup(const char *src)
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

void nmo_project_manifest_init(nmo_project_manifest_t *manifest)
{
    if (!manifest) {
        return;
    }
    manifest->plan = NULL;
    manifest->output_path = NULL;
}

void nmo_project_manifest_dispose(nmo_project_manifest_t *manifest)
{
    if (!manifest) {
        return;
    }
    nmo_project_plan_destroy(manifest->plan);
    free(manifest->output_path);
    nmo_project_manifest_init(manifest);
}

static bool manifest_key_allowed(const char *key, const char *const *allowed)
{
    if (!key || !allowed) {
        return false;
    }
    for (size_t i = 0u; allowed[i] != NULL; ++i) {
        if (strcmp(key, allowed[i]) == 0) {
            return true;
        }
    }
    return false;
}

nmo_status_t manifest_reject_unknown_fields(
    yyjson_val *obj,
    const char *context_name,
    const char *const *allowed)
{
    if (!yyjson_is_obj(obj)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest %s must be an object", context_name);
    }

    size_t idx = 0u;
    size_t max = 0u;
    yyjson_val *key = NULL;
    yyjson_val *val = NULL;
    yyjson_obj_foreach(obj, idx, max, key, val) {
        (void)val;
        const char *name = yyjson_get_str(key);
        if (!manifest_key_allowed(name, allowed)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "unknown manifest field '%s' in %s",
                             name ? name : "(null)",
                             context_name);
        }
    }
    NMO_RETURN_OK();
}

nmo_status_t manifest_required_string(
    yyjson_val *obj,
    const char *field,
    const char **out_value)
{
    if (!obj || !field || !out_value) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "manifest string lookup requires arguments");
    }
    yyjson_val *value = yyjson_obj_get(obj, field);
    if (!yyjson_is_str(value) || yyjson_get_str(value)[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest field '%s' must be a non-empty string", field);
    }
    *out_value = yyjson_get_str(value);
    NMO_RETURN_OK();
}

nmo_status_t manifest_optional_string(
    yyjson_val *obj,
    const char *field,
    const char **out_value)
{
    if (!obj || !field || !out_value) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "manifest string lookup requires arguments");
    }
    *out_value = NULL;
    yyjson_val *value = yyjson_obj_get(obj, field);
    if (!value) {
        NMO_RETURN_OK();
    }
    if (!yyjson_is_str(value)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest field '%s' must be a string", field);
    }
    *out_value = yyjson_get_str(value);
    NMO_RETURN_OK();
}

double manifest_get_number(yyjson_val *value)
{
    if (yyjson_is_real(value)) {
        return yyjson_get_real(value);
    }
    if (yyjson_is_sint(value)) {
        return (double)yyjson_get_sint(value);
    }
    return (double)yyjson_get_uint(value);
}

bool manifest_lookup_enum(
    const char *value,
    const manifest_enum_entry_t *entries,
    size_t count,
    int *out_value)
{
    if (!value || !entries || !out_value) {
        return false;
    }
    for (size_t i = 0u; i < count; ++i) {
        if (strcmp(value, entries[i].name) == 0) {
            *out_value = entries[i].value;
            return true;
        }
    }
    return false;
}

static nmo_status_t manifest_parse_float_array(
    yyjson_val *value,
    const char *field_name,
    size_t expected_count,
    const char *count_word,
    float *out_values)
{
    if (!yyjson_is_arr(value) || yyjson_arr_size(value) != expected_count) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest %s must contain %s numbers",
                         field_name, count_word);
    }

    for (size_t i = 0u; i < expected_count; ++i) {
        yyjson_val *item = yyjson_arr_get(value, i);
        if (!yyjson_is_num(item)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest %s values must be numbers", field_name);
        }
        out_values[i] = (float)manifest_get_number(item);
    }
    NMO_RETURN_OK();
}

nmo_status_t manifest_parse_vec3(
    yyjson_val *value,
    const char *field_name,
    float out_values[3])
{
    return manifest_parse_float_array(value, field_name, 3u, "three", out_values);
}

nmo_status_t manifest_parse_vec4(
    yyjson_val *value,
    const char *field_name,
    float out_values[4])
{
    return manifest_parse_float_array(value, field_name, 4u, "four", out_values);
}

nmo_status_t manifest_parse_mat4(
    yyjson_val *value,
    const char *field_name,
    float out_values[16])
{
    NMO_RETURN_IF_ERROR(
        manifest_parse_float_array(value, field_name, 16u, "sixteen", out_values));
    for (size_t i = 0u; i < 16u; ++i) {
        if (!isfinite(out_values[i])) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest %s values must be finite numbers", field_name);
        }
    }
    NMO_RETURN_OK();
}

static nmo_status_t manifest_parse_scene(
    manifest_parse_ctx_t *ctx,
    yyjson_val *scene,
    size_t scene_index)
{
    static const char *const allowed[] = {
        "name", "objects", "active_camera", "startup_active", "environment", NULL};
    const char *name = NULL;
    uint32_t scene_handle = 0u;
    NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(scene, "scene", allowed));
    NMO_RETURN_IF_ERROR(manifest_required_string(scene, "name", &name));
    NMO_RETURN_IF_ERROR(nmo_project_plan_add_scene(ctx->plan, name, &scene_handle));
    char scene_source_path[64];
    snprintf(scene_source_path,
             sizeof(scene_source_path),
             "scenes[%zu]",
             scene_index);
    NMO_RETURN_IF_ERROR(nmo_project_plan_set_scene_source_path(
        ctx->plan,
        scene_handle,
        scene_source_path));
    NMO_RETURN_IF_ERROR(manifest_parse_scene_environment(
        ctx->plan,
        scene_handle,
        yyjson_obj_get(scene, "environment")));

    yyjson_val *objects = yyjson_obj_get(scene, "objects");
    if (!objects) {
        NMO_RETURN_OK();
    }
    if (!yyjson_is_arr(objects)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest scene.objects must be an array");
    }

    size_t idx = 0u;
    size_t max = 0u;
    yyjson_val *object = NULL;
    size_t object_start = ctx->object_count;
    yyjson_arr_foreach(objects, idx, max, object) {
        NMO_RETURN_IF_ERROR(manifest_parse_object_declare(
            ctx,
            object,
            scene_handle,
            scene_index,
            idx));
    }

    idx = 0u;
    max = 0u;
    object = NULL;
    yyjson_arr_foreach(objects, idx, max, object) {
        NMO_RETURN_IF_ERROR(manifest_parse_object_details(
            ctx,
            object,
            ctx->object_handles[object_start + idx],
            scene_index,
            idx));
    }

    const char *active_camera_ref = NULL;
    NMO_RETURN_IF_ERROR(manifest_optional_string(
        scene,
        "active_camera",
        &active_camera_ref));
    if (active_camera_ref) {
        uint32_t active_camera_handle = 0u;
        NMO_RETURN_IF_ERROR(manifest_resolve_object_ref(
            ctx,
            active_camera_ref,
            &active_camera_handle));
        NMO_RETURN_IF_ERROR(nmo_project_plan_set_scene_active_camera(
            ctx->plan,
            scene_handle,
            active_camera_handle));
        char active_camera_source_path[96];
        snprintf(active_camera_source_path,
                 sizeof(active_camera_source_path),
                 "scenes[%zu].active_camera",
                 scene_index);
        NMO_RETURN_IF_ERROR(
            nmo_project_plan_set_scene_active_camera_source_path(
                ctx->plan,
                scene_handle,
                active_camera_source_path));
    }

    yyjson_val *startup_active = yyjson_obj_get(scene, "startup_active");
    if (startup_active) {
        if (!yyjson_is_bool(startup_active)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest scene.startup_active must be a boolean");
        }
        NMO_RETURN_IF_ERROR(nmo_project_plan_set_scene_startup_active(
            ctx->plan,
            scene_handle,
            yyjson_get_bool(startup_active)));
    }
    NMO_RETURN_OK();
}

static nmo_status_t manifest_parse_root(
    manifest_parse_ctx_t *ctx,
    yyjson_val *root,
    nmo_project_manifest_t *out_manifest)
{
    static const char *const root_allowed[] = {
        "version", "output", "document", "materials", "scenes", "groups", NULL};
    static const char *const document_allowed[] = {"name", "kind", NULL};
    NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(root, "root", root_allowed));

    yyjson_val *version = yyjson_obj_get(root, "version");
    if (!yyjson_is_uint(version) || yyjson_get_uint(version) != 1u) {
        NMO_RETURN_ERROR(NMO_ERR_UNSUPPORTED_VERSION, NMO_SEVERITY_ERROR,
                         "manifest version must be 1");
    }

    const char *output_path = NULL;
    NMO_RETURN_IF_ERROR(manifest_optional_string(root, "output", &output_path));
    if (output_path) {
        out_manifest->output_path = manifest_strdup(output_path);
        if (!out_manifest->output_path) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate manifest output path");
        }
    }

    yyjson_val *document = yyjson_obj_get(root, "document");
    NMO_RETURN_IF_ERROR(
        manifest_reject_unknown_fields(document, "document", document_allowed));
    const char *document_name = NULL;
    NMO_RETURN_IF_ERROR(manifest_required_string(document, "name", &document_name));
    NMO_RETURN_IF_ERROR(nmo_project_plan_set_document_name(ctx->plan, document_name));
    const char *document_kind = NULL;
    NMO_RETURN_IF_ERROR(manifest_optional_string(document, "kind", &document_kind));
    if (document_kind) {
        if (strcmp(document_kind, "composition") == 0) {
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_document_kind(
                ctx->plan, NMO_PROJECT_DOCUMENT_COMPOSITION));
        } else if (strcmp(document_kind, "objects") == 0) {
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_document_kind(
                ctx->plan, NMO_PROJECT_DOCUMENT_OBJECTS));
        } else {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest document.kind must be 'composition' or 'objects'");
        }
    }

    NMO_RETURN_IF_ERROR(manifest_parse_shared_materials(
        ctx,
        yyjson_obj_get(root, "materials")));
    yyjson_val *groups = yyjson_obj_get(root, "groups");
    NMO_RETURN_IF_ERROR(manifest_declare_groups(ctx, groups));

    yyjson_val *scenes = yyjson_obj_get(root, "scenes");
    if (scenes && !yyjson_is_arr(scenes)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest scenes must be an array");
    }
    size_t idx = 0u;
    size_t max = 0u;
    yyjson_val *scene = NULL;
    yyjson_arr_foreach(scenes, idx, max, scene) {
        NMO_RETURN_IF_ERROR(manifest_parse_scene(ctx, scene, idx));
    }
    return manifest_parse_group_members(ctx, groups);
}

nmo_status_t nmo_project_manifest_json_read_manifest(
    const char *json,
    size_t json_size,
    nmo_project_manifest_t *out_manifest)
{
    if (!json || json_size == 0u || !out_manifest) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "json data and out_manifest are required");
    }

    nmo_project_manifest_init(out_manifest);
    yyjson_doc *doc = yyjson_read(json, json_size, 0);
    if (!doc) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "failed to parse project manifest JSON");
    }

    nmo_status_t status = nmo_project_plan_create(&out_manifest->plan);
    manifest_parse_ctx_t ctx = {0};
    if (status == NMO_OK) {
        ctx.context = nmo_context_create(&(nmo_context_desc_t){0});
        if (!ctx.context) {
            status = NMO_ERR_NOMEM;
        }
    }
    if (status == NMO_OK) {
        ctx.plan = out_manifest->plan;
        yyjson_val *root = yyjson_doc_get_root(doc);
        status = manifest_parse_root(&ctx, root, out_manifest);
    }

    char error_message[1024] = {0};
    nmo_error_code_t error_code = NMO_OK;
    nmo_severity_t error_severity = NMO_SEVERITY_ERROR;
    if (status != NMO_OK) {
        error_code = nmo_last_error_code();
        error_severity = nmo_last_error_severity();
        nmo_last_error_message_copy(error_message, sizeof(error_message));
    }

    if (ctx.context) {
        nmo_context_release(ctx.context);
    }
    free(ctx.object_ids);
    free(ctx.object_names);
    free(ctx.object_handles);
    yyjson_doc_free(doc);
    if (status != NMO_OK) {
        nmo_project_manifest_dispose(out_manifest);
        if (error_message[0] != '\0') {
            nmo_last_error_setf(
                error_code != NMO_OK ? error_code : (nmo_error_code_t)status,
                error_severity,
                __FILE__,
                __LINE__,
                "%s",
                error_message);
        }
        return status;
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_manifest_json_read(
    const char *json,
    size_t json_size,
    nmo_project_plan_t **out_plan)
{
    if (!out_plan) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "out_plan is required");
    }
    *out_plan = NULL;

    nmo_project_manifest_t manifest;
    nmo_project_manifest_init(&manifest);
    nmo_status_t status =
        nmo_project_manifest_json_read_manifest(json, json_size, &manifest);
    if (status != NMO_OK) {
        return status;
    }

    *out_plan = manifest.plan;
    manifest.plan = NULL;
    nmo_project_manifest_dispose(&manifest);
    NMO_RETURN_OK();
}
