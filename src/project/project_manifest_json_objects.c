#include "project_manifest_json_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const manifest_enum_entry_t MANIFEST_SCRIPT_TEMPLATES[] = {
    {"on_start_debug_output", NMO_PROJECT_SCRIPT_STEP_ON_START_DEBUG_OUTPUT},
    {"scene_on_start_debug_output", NMO_PROJECT_SCRIPT_STEP_SCENE_ON_START_DEBUG_OUTPUT},
    {"timer_debug_output", NMO_PROJECT_SCRIPT_STEP_TIMER_DEBUG_OUTPUT},
    {"input_key_debug_output", NMO_PROJECT_SCRIPT_STEP_INPUT_KEY_DEBUG_OUTPUT},
    {"object_trigger_debug_output", NMO_PROJECT_SCRIPT_STEP_OBJECT_TRIGGER_DEBUG_OUTPUT},
    {"scene_start_then_timer_debug_output",
     NMO_PROJECT_SCRIPT_STEP_SCENE_START_THEN_TIMER_DEBUG_OUTPUT},
};

static nmo_status_t manifest_register_object(
    manifest_parse_ctx_t *ctx,
    const char *id,
    const char *name,
    uint32_t handle)
{
    if (!ctx || !name || handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "object registration requires arguments");
    }
    if (id) {
        for (size_t i = 0u; i < ctx->object_count; ++i) {
            if (ctx->object_ids[i] && strcmp(ctx->object_ids[i], id) == 0) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                                 "manifest object id '%s' is duplicated", id);
            }
        }
    }
    if (ctx->object_count == ctx->object_capacity) {
        size_t new_capacity = ctx->object_capacity ? ctx->object_capacity * 2u : 8u;
        const char **new_ids = (const char **)calloc(new_capacity, sizeof(*new_ids));
        const char **new_names = (const char **)calloc(new_capacity, sizeof(*new_names));
        uint32_t *new_handles = (uint32_t *)calloc(new_capacity, sizeof(*new_handles));
        if (!new_ids || !new_names || !new_handles) {
            free(new_ids);
            free(new_names);
            free(new_handles);
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate manifest object map");
        }
        if (ctx->object_count > 0u) {
            memcpy(new_ids, ctx->object_ids, ctx->object_count * sizeof(*new_ids));
            memcpy(new_names, ctx->object_names, ctx->object_count * sizeof(*new_names));
            memcpy(new_handles, ctx->object_handles, ctx->object_count * sizeof(*new_handles));
        }
        free(ctx->object_ids);
        free(ctx->object_names);
        free(ctx->object_handles);
        ctx->object_ids = new_ids;
        ctx->object_names = new_names;
        ctx->object_handles = new_handles;
        ctx->object_capacity = new_capacity;
    }
    ctx->object_ids[ctx->object_count] = id;
    ctx->object_names[ctx->object_count] = name;
    ctx->object_handles[ctx->object_count] = handle;
    ctx->object_count++;
    NMO_RETURN_OK();
}

nmo_status_t manifest_resolve_object_ref(
    const manifest_parse_ctx_t *ctx,
    const char *ref,
    uint32_t *out_handle)
{
    if (!ctx || !ref || !out_handle) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "object reference lookup requires arguments");
    }
    *out_handle = 0u;

    for (size_t i = 0u; i < ctx->object_count; ++i) {
        if (ctx->object_ids[i] && strcmp(ctx->object_ids[i], ref) == 0) {
            *out_handle = ctx->object_handles[i];
            NMO_RETURN_OK();
        }
    }

    size_t match_count = 0u;
    uint32_t match_handle = 0u;
    for (size_t i = 0u; i < ctx->object_count; ++i) {
        if (strcmp(ctx->object_names[i], ref) == 0) {
            match_count++;
            match_handle = ctx->object_handles[i];
        }
    }
    if (match_count == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "manifest object reference '%s' was not found", ref);
    }
    if (match_count > 1u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest object reference '%s' is ambiguous", ref);
    }

    *out_handle = match_handle;
    NMO_RETURN_OK();
}

static nmo_status_t manifest_count_fields(
    yyjson_val *fields,
    size_t *out_count)
{
    if (!out_count) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "out_count is required");
    }
    *out_count = 0u;
    if (!fields) {
        NMO_RETURN_OK();
    }
    if (!yyjson_is_obj(fields)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest object.fields must be an object");
    }

    size_t idx = 0u;
    size_t max = 0u;
    yyjson_val *key = NULL;
    yyjson_val *val = NULL;
    yyjson_obj_foreach(fields, idx, max, key, val) {
        if (!yyjson_is_str(key) || !yyjson_is_str(val)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest object fields must map strings to strings");
        }
        (*out_count)++;
    }
    NMO_RETURN_OK();
}

static nmo_status_t manifest_fill_fields(
    yyjson_val *fields,
    nmo_object_field_edit_t *out_fields)
{
    if (!fields || !out_fields) {
        NMO_RETURN_OK();
    }

    size_t idx = 0u;
    size_t max = 0u;
    size_t out_index = 0u;
    yyjson_val *key = NULL;
    yyjson_val *val = NULL;
    yyjson_obj_foreach(fields, idx, max, key, val) {
        out_fields[out_index].field_name = yyjson_get_str(key);
        out_fields[out_index].value_str = yyjson_get_str(val);
        out_index++;
    }
    NMO_RETURN_OK();
}

static nmo_status_t manifest_dispatch_script_template(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    nmo_project_script_step_kind_t kind,
    const char *message)
{
    switch (kind) {
    case NMO_PROJECT_SCRIPT_STEP_SCENE_ON_START_DEBUG_OUTPUT:
        return nmo_project_plan_script_add_scene_on_start_debug_output(
            plan, script_handle, message);
    case NMO_PROJECT_SCRIPT_STEP_TIMER_DEBUG_OUTPUT:
        return nmo_project_plan_script_add_timer_debug_output(
            plan, script_handle, message);
    case NMO_PROJECT_SCRIPT_STEP_INPUT_KEY_DEBUG_OUTPUT:
        return nmo_project_plan_script_add_input_key_debug_output(
            plan, script_handle, message);
    case NMO_PROJECT_SCRIPT_STEP_OBJECT_TRIGGER_DEBUG_OUTPUT:
        return nmo_project_plan_script_add_object_trigger_debug_output(
            plan, script_handle, message);
    case NMO_PROJECT_SCRIPT_STEP_SCENE_START_THEN_TIMER_DEBUG_OUTPUT:
        return nmo_project_plan_script_add_scene_start_then_timer_debug_output(
            plan, script_handle, message);
    default:
        return nmo_project_plan_script_add_on_start_debug_output(
            plan, script_handle, message);
    }
}

static nmo_status_t manifest_parse_scripts(
    manifest_parse_ctx_t *ctx,
    yyjson_val *scripts,
    uint32_t object_handle)
{
    if (!scripts) {
        NMO_RETURN_OK();
    }
    if (!yyjson_is_arr(scripts)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest object.scripts must be an array");
    }

    size_t script_index = 0u;
    size_t script_max = 0u;
    yyjson_val *script_obj = NULL;
    yyjson_arr_foreach(scripts, script_index, script_max, script_obj) {
        static const char *const allowed[] = {
            "name", "active", "debug_output", "template", "message", "graph", NULL};
        const char *name = NULL;
        uint32_t script_handle = 0u;
        NMO_RETURN_IF_ERROR(
            manifest_reject_unknown_fields(script_obj, "script", allowed));
        NMO_RETURN_IF_ERROR(manifest_required_string(script_obj, "name", &name));
        yyjson_val *active_val = yyjson_obj_get(script_obj, "active");
        if (active_val && !yyjson_is_bool(active_val)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest script.active must be a boolean");
        }
        NMO_RETURN_IF_ERROR(nmo_project_plan_add_object_script(
            ctx->plan, object_handle, name, &script_handle));
        if (active_val) {
            NMO_RETURN_IF_ERROR(nmo_project_plan_script_set_active(
                ctx->plan, script_handle, yyjson_get_bool(active_val)));
        }

        const char *template_name = NULL;
        NMO_RETURN_IF_ERROR(manifest_optional_string(
            script_obj, "template", &template_name));
        if (!template_name && yyjson_obj_get(script_obj, "message")) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest script.message requires a template");
        }
        if (template_name) {
            const char *message = NULL;
            int template_kind = 0;
            if (!manifest_lookup_enum(
                    template_name, MANIFEST_SCRIPT_TEMPLATES,
                    sizeof(MANIFEST_SCRIPT_TEMPLATES) /
                        sizeof(MANIFEST_SCRIPT_TEMPLATES[0]),
                    &template_kind)) {
                NMO_RETURN_ERROR(NMO_ERR_NOT_SUPPORTED, NMO_SEVERITY_ERROR,
                                 "unsupported manifest script template '%s'",
                                 template_name);
            }
            NMO_RETURN_IF_ERROR(manifest_required_string(
                script_obj, "message", &message));
            NMO_RETURN_IF_ERROR(manifest_dispatch_script_template(
                ctx->plan, script_handle,
                (nmo_project_script_step_kind_t)template_kind, message));
        }

        yyjson_val *graph = yyjson_obj_get(script_obj, "graph");
        if (graph) {
            if (!yyjson_is_obj(graph))
                NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                                 "manifest script.graph must be an object");
            char *json = yyjson_val_write(graph, 0, NULL);
            if (!json) return NMO_ERR_NOMEM;
            nmo_status_t rc = nmo_project_plan_script_add_graph(ctx->plan, script_handle, json);
            free(json);
            if (rc != NMO_OK) return rc;
        }

        yyjson_val *debug = yyjson_obj_get(script_obj, "debug_output");
        if (!debug) {
            continue;
        }
        if (!yyjson_is_arr(debug)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest script.debug_output must be an array");
        }
        size_t debug_index = 0u;
        size_t debug_max = 0u;
        yyjson_val *message = NULL;
        yyjson_arr_foreach(debug, debug_index, debug_max, message) {
            if (!yyjson_is_str(message)) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                                 "manifest debug_output entries must be strings");
            }
            NMO_RETURN_IF_ERROR(nmo_project_plan_script_add_debug_output(
                ctx->plan, script_handle, yyjson_get_str(message)));
        }
    }
    NMO_RETURN_OK();
}

static nmo_status_t manifest_find_group(
    const manifest_parse_ctx_t *ctx,
    const char *name,
    uint32_t *out_handle)
{
    *out_handle = 0u;
    size_t group_count = nmo_project_plan_group_count(ctx->plan);
    for (size_t i = 0u; i < group_count; ++i) {
        nmo_project_group_desc_t group = {0};
        NMO_RETURN_IF_ERROR(nmo_project_plan_get_group(ctx->plan, i, &group));
        if (strcmp(group.name, name) == 0) {
            *out_handle = group.handle;
            break;
        }
    }
    NMO_RETURN_OK();
}

/* object.groups: names of the groups the object joins, made on first use. */
static nmo_status_t manifest_parse_object_groups(
    manifest_parse_ctx_t *ctx,
    yyjson_val *groups,
    uint32_t object_handle)
{
    if (!groups) {
        NMO_RETURN_OK();
    }
    if (!yyjson_is_arr(groups)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest object.groups must be an array");
    }
    size_t idx = 0u;
    size_t max = 0u;
    yyjson_val *item = NULL;
    yyjson_arr_foreach(groups, idx, max, item) {
        const char *name = yyjson_get_str(item);
        if (!name || name[0] == '\0') {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest object.groups entries must be non-empty strings");
        }
        uint32_t group_handle = 0u;
        NMO_RETURN_IF_ERROR(manifest_find_group(ctx, name, &group_handle));
        if (group_handle == 0u) {
            NMO_RETURN_IF_ERROR(nmo_project_plan_add_group(ctx->plan, name, &group_handle));
        }
        NMO_RETURN_IF_ERROR(nmo_project_plan_add_group_member(
            ctx->plan, group_handle, object_handle));
    }
    NMO_RETURN_OK();
}

/* Root groups are made before the scenes, so they keep the manifest's order. */
nmo_status_t manifest_declare_groups(
    manifest_parse_ctx_t *ctx,
    yyjson_val *groups)
{
    static const char *const allowed[] = {"name", "objects", NULL};
    if (!groups) {
        NMO_RETURN_OK();
    }
    if (!yyjson_is_arr(groups)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest groups must be an array");
    }
    size_t idx = 0u;
    size_t max = 0u;
    yyjson_val *group = NULL;
    yyjson_arr_foreach(groups, idx, max, group) {
        const char *name = NULL;
        NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(group, "group", allowed));
        NMO_RETURN_IF_ERROR(manifest_required_string(group, "name", &name));
        uint32_t group_handle = 0u;
        NMO_RETURN_IF_ERROR(manifest_find_group(ctx, name, &group_handle));
        if (group_handle != 0u) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest group '%s' is duplicated", name);
        }
        NMO_RETURN_IF_ERROR(nmo_project_plan_add_group(ctx->plan, name, &group_handle));
        char source_path[32];
        snprintf(source_path, sizeof(source_path), "groups[%zu]", idx);
        NMO_RETURN_IF_ERROR(nmo_project_plan_set_group_source_path(
            ctx->plan, group_handle, source_path));
    }
    NMO_RETURN_OK();
}

/* group.objects, once every object is known. */
nmo_status_t manifest_parse_group_members(
    manifest_parse_ctx_t *ctx,
    yyjson_val *groups)
{
    if (!groups) {
        NMO_RETURN_OK();
    }
    size_t idx = 0u;
    size_t max = 0u;
    yyjson_val *group = NULL;
    yyjson_arr_foreach(groups, idx, max, group) {
        yyjson_val *objects = yyjson_obj_get(group, "objects");
        if (!objects) {
            continue;
        }
        if (!yyjson_is_arr(objects)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest group.objects must be an array");
        }
        uint32_t group_handle = 0u;
        NMO_RETURN_IF_ERROR(manifest_find_group(
            ctx, yyjson_get_str(yyjson_obj_get(group, "name")), &group_handle));
        size_t member_idx = 0u;
        size_t member_max = 0u;
        yyjson_val *member = NULL;
        yyjson_arr_foreach(objects, member_idx, member_max, member) {
            const char *ref = yyjson_get_str(member);
            if (!ref) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                                 "manifest group.objects entries must be strings");
            }
            uint32_t object_handle = 0u;
            NMO_RETURN_IF_ERROR(manifest_resolve_object_ref(ctx, ref, &object_handle));
            NMO_RETURN_IF_ERROR(nmo_project_plan_add_group_member(
                ctx->plan, group_handle, object_handle));
        }
    }
    NMO_RETURN_OK();
}

nmo_status_t manifest_parse_object_declare(
    manifest_parse_ctx_t *ctx,
    yyjson_val *object,
    uint32_t scene_handle,
    size_t scene_index,
    size_t object_index)
{
    static const char *const allowed[] = {
        "id", "name", "class", "parent", "fields", "mesh", "material", "materials",
        "transform", "camera", "light", "sound", "animation", "scripts", "groups",
        "visible", NULL};
    const char *id = NULL;
    const char *name = NULL;
    const char *class_name = NULL;
    nmo_object_field_edit_t *fields = NULL;
    size_t field_count = 0u;
    uint32_t object_handle = 0u;

    NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(object, "object", allowed));
    NMO_RETURN_IF_ERROR(manifest_optional_string(object, "id", &id));
    if (id && id[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest object.id must be a non-empty string");
    }
    NMO_RETURN_IF_ERROR(manifest_required_string(object, "name", &name));
    NMO_RETURN_IF_ERROR(manifest_required_string(object, "class", &class_name));

    nmo_class_id_t class_id = nmo_type_query_class_id_from_name(
        nmo_context_get_type_registry(ctx->context), class_name);
    yyjson_val *visible = yyjson_obj_get(object, "visible");
    if (visible && !yyjson_is_bool(visible)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest object.visible must be a boolean");
    }
    uint32_t flags = NMO_PROJECT_OBJECT_FLAG_ACTIVE;
    if (visible && !yyjson_get_bool(visible)) {
        flags |= NMO_PROJECT_OBJECT_FLAG_HIDDEN;
    }
    if (class_id == 0 || class_id == NMO_CLASS_ID_INVALID) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "manifest object class '%s' is not registered", class_name);
    }

    yyjson_val *fields_obj = yyjson_obj_get(object, "fields");
    NMO_RETURN_IF_ERROR(manifest_count_fields(fields_obj, &field_count));
    if (field_count > 0u) {
        fields = (nmo_object_field_edit_t *)calloc(field_count, sizeof(*fields));
        if (!fields) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate manifest object fields");
        }
        nmo_status_t field_status = manifest_fill_fields(fields_obj, fields);
        if (field_status != NMO_OK) {
            free(fields);
            return field_status;
        }
    }

    nmo_status_t status = nmo_project_plan_add_object(
        ctx->plan,
        &(nmo_project_object_spec_t){
            .scene_handle = scene_handle,
            .class_id = class_id,
            .name = name,
            .flags = flags,
            .fields = fields,
            .field_count = field_count,
        },
        &object_handle);
    free(fields);
    if (status != NMO_OK) {
        return status;
    }
    NMO_RETURN_IF_ERROR(manifest_register_object(ctx, id, name, object_handle));
    char source_path[96];
    snprintf(source_path, sizeof(source_path),
             "scenes[%zu].objects[%zu]", scene_index, object_index);
    return nmo_project_plan_set_object_source_path(
        ctx->plan, object_handle, source_path);
}

static nmo_status_t manifest_apply_object_mesh(
    manifest_parse_ctx_t *ctx,
    yyjson_val *object,
    uint32_t object_handle,
    size_t scene_index,
    size_t object_index)
{
    yyjson_val *mesh = yyjson_obj_get(object, "mesh");
    if (!mesh) {
        return NMO_OK;
    }
    yyjson_val *mesh_of = yyjson_obj_get(mesh, "of");
    if (mesh_of != NULL) {
        NMO_RETURN_IF_ERROR(manifest_parse_mesh(mesh, &(bool){false},
                                                &(nmo_primitive_mesh_t){NMO_PRIMITIVE_CUBE},
                                                &(const char *){NULL}));
        if (!yyjson_is_str(mesh_of)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest mesh.of must name an object (its id or name)");
        }
        if (yyjson_obj_get(object, "material") != NULL ||
            yyjson_obj_get(object, "materials") != NULL) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest object with mesh.of takes that mesh's materials: "
                             "give the material to the object '%s'",
                             yyjson_get_str(mesh_of));
        }
        uint32_t of_handle = 0u;
        NMO_RETURN_IF_ERROR(manifest_resolve_object_ref(
            ctx, yyjson_get_str(mesh_of), &of_handle));
        return nmo_project_plan_set_object_mesh_of(
            ctx->plan, object_handle, of_handle);
    }

    bool has_primitive = false;
    nmo_primitive_mesh_t primitive = NMO_PRIMITIVE_CUBE;
    const char *obj_path = NULL;
    NMO_RETURN_IF_ERROR(manifest_parse_mesh(
        mesh, &has_primitive, &primitive, &obj_path));
    if (has_primitive) {
        return nmo_project_plan_set_primitive_mesh(
            ctx->plan, object_handle, primitive);
    }
    NMO_RETURN_IF_ERROR(nmo_project_plan_set_external_mesh(
        ctx->plan, object_handle, obj_path));
    char source_path[128];
    snprintf(source_path, sizeof(source_path),
             "scenes[%zu].objects[%zu].mesh.obj", scene_index, object_index);
    return nmo_project_plan_set_external_mesh_source_path(
        ctx->plan, object_handle, source_path);
}

static nmo_status_t manifest_apply_object_materials(
    manifest_parse_ctx_t *ctx,
    yyjson_val *object,
    uint32_t object_handle,
    size_t scene_index,
    size_t object_index)
{
    yyjson_val *material = yyjson_obj_get(object, "material");
    if (yyjson_is_str(material)) {
        NMO_RETURN_IF_ERROR(nmo_project_plan_set_object_shared_material(
            ctx->plan, object_handle, yyjson_get_str(material)));
    } else if (material) {
        nmo_project_material_spec_t spec = {0};
        size_t texture_indices[4] = {0};
        bool used_singular = false;
        NMO_RETURN_IF_ERROR(manifest_parse_material_spec(
            material, "material", false, &spec, &used_singular, texture_indices));
        if (spec.has_color || spec.has_diffuse) {
            const float *c = spec.has_color ? spec.color : spec.diffuse;
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_material_color(
                ctx->plan, object_handle, c[0], c[1], c[2], c[3]));
        }
        if (spec.has_ambient) {
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_material_ambient(
                ctx->plan, object_handle, spec.ambient[0], spec.ambient[1],
                spec.ambient[2], spec.ambient[3]));
        }
        if (spec.has_specular) {
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_material_specular(
                ctx->plan, object_handle, spec.specular[0], spec.specular[1],
                spec.specular[2], spec.specular[3]));
        }
        if (spec.has_emissive) {
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_material_emissive(
                ctx->plan, object_handle, spec.emissive[0], spec.emissive[1],
                spec.emissive[2], spec.emissive[3]));
        }
        if (spec.has_specular_power) {
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_material_specular_power(
                ctx->plan, object_handle, spec.specular_power));
        }
        if (spec.has_render_flags) {
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_material_render_flags(
                ctx->plan, object_handle, &spec.render_flags));
        }
        if (spec.texture_external) {
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_material_texture_external(
                ctx->plan, object_handle, true));
        }
        if (spec.has_texture_format) {
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_material_texture_format(
                ctx->plan, object_handle, spec.texture_format));
        }
        for (size_t slot = 0u; slot < 4u; ++slot) {
            if (!spec.has_texture_slots[slot]) {
                continue;
            }
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_material_texture_slot(
                ctx->plan, object_handle, (uint32_t)slot,
                spec.texture_paths[slot]));
            if (spec.texture_names[slot]) {
                NMO_RETURN_IF_ERROR(nmo_project_plan_set_material_texture_slot_name(
                    ctx->plan, object_handle, (uint32_t)slot,
                    spec.texture_names[slot]));
            }
            char source_path[144];
            if (slot == 0u && used_singular) {
                snprintf(source_path, sizeof(source_path),
                         "scenes[%zu].objects[%zu].material.texture",
                         scene_index, object_index);
            } else {
                snprintf(source_path, sizeof(source_path),
                         "scenes[%zu].objects[%zu].material.textures[%zu].path",
                         scene_index, object_index, texture_indices[slot]);
            }
            NMO_RETURN_IF_ERROR(
                nmo_project_plan_set_material_texture_slot_source_path(
                    ctx->plan, object_handle, (uint32_t)slot, source_path));
        }
    }

    yyjson_val *materials = yyjson_obj_get(object, "materials");
    if (!materials) {
        return NMO_OK;
    }
    if (!yyjson_is_arr(materials)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest materials must be an array");
    }
    size_t idx = 0u;
    size_t max = 0u;
    yyjson_val *item = NULL;
    yyjson_arr_foreach(materials, idx, max, item) {
        nmo_project_material_spec_t spec = {0};
        size_t texture_indices[4] = {0};
        bool has_texture_shorthand = false;
        NMO_RETURN_IF_ERROR(manifest_parse_material_spec(
            item, "materials[]", true, &spec,
            &has_texture_shorthand, texture_indices));
        size_t material_plan_index =
            nmo_project_plan_obj_material_count(ctx->plan, object_handle);
        char material_source_path[128];
        char texture_source_paths[4][144];
        snprintf(material_source_path, sizeof(material_source_path),
                 "scenes[%zu].objects[%zu].materials[%zu]",
                 scene_index, object_index, idx);
        spec.source_path = material_source_path;
        const char *texture_source = NULL;
        for (size_t slot = 0u; slot < 4u; ++slot) {
            if (!spec.has_texture_slots[slot]) {
                continue;
            }
            if (slot == 0u && has_texture_shorthand) {
                snprintf(texture_source_paths[slot],
                         sizeof(texture_source_paths[slot]),
                         "scenes[%zu].objects[%zu].materials[%zu].texture",
                         scene_index, object_index, idx);
                texture_source = texture_source_paths[slot];
            } else {
                snprintf(texture_source_paths[slot],
                         sizeof(texture_source_paths[slot]),
                         "scenes[%zu].objects[%zu].materials[%zu].textures[%zu].path",
                         scene_index, object_index, idx, texture_indices[slot]);
            }
            spec.texture_source_paths[slot] = texture_source_paths[slot];
        }
        spec.texture_source_path = texture_source;
        NMO_RETURN_IF_ERROR(nmo_project_plan_add_obj_material(
            ctx->plan, object_handle, &spec));
        NMO_RETURN_IF_ERROR(nmo_project_plan_set_obj_material_source_paths(
            ctx->plan, object_handle, material_plan_index,
            material_source_path, texture_source));
    }
    return NMO_OK;
}

static nmo_status_t manifest_apply_object_spatial(
    manifest_parse_ctx_t *ctx,
    yyjson_val *object,
    uint32_t object_handle)
{
    yyjson_val *transform = yyjson_obj_get(object, "transform");
    if (transform) {
        bool has_position = false;
        float position[3] = {0.0f, 0.0f, 0.0f};
        bool has_rotation = false;
        float rotation[3] = {0.0f, 0.0f, 0.0f};
        bool has_scale = false;
        float scale[3] = {0.0f, 0.0f, 0.0f};
        bool has_matrix = false;
        float matrix[16] = {0.0f};
        NMO_RETURN_IF_ERROR(manifest_parse_transform(
            transform, &has_position, position,
            &has_rotation, rotation, &has_scale, scale,
            &has_matrix, matrix));
        if (has_matrix) {
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_object_world_matrix(
                ctx->plan, object_handle, matrix));
        }
        if (has_position) {
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_object_position(
                ctx->plan, object_handle, position[0], position[1], position[2]));
        }
        if (has_rotation) {
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_object_rotation_euler_deg(
                ctx->plan, object_handle, rotation[0], rotation[1], rotation[2]));
        }
        if (has_scale) {
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_object_scale(
                ctx->plan, object_handle, scale[0], scale[1], scale[2]));
        }
    }

    yyjson_val *camera = yyjson_obj_get(object, "camera");
    if (camera) {
        float fov = 0.0f;
        float near_plane = 0.0f;
        float far_plane = 0.0f;
        NMO_RETURN_IF_ERROR(manifest_parse_camera(
            camera, &fov, &near_plane, &far_plane));
        NMO_RETURN_IF_ERROR(nmo_project_plan_set_camera_settings(
            ctx->plan, object_handle, fov, near_plane, far_plane));
        const char *target_ref = NULL;
        NMO_RETURN_IF_ERROR(manifest_optional_string(camera, "target", &target_ref));
        if (target_ref) {
            uint32_t target_handle = 0u;
            NMO_RETURN_IF_ERROR(manifest_resolve_object_ref(
                ctx, target_ref, &target_handle));
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_camera_target(
                ctx->plan, object_handle, target_handle));
        }
    }

    yyjson_val *light = yyjson_obj_get(object, "light");
    if (light) {
        float diffuse[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        float range = 0.0f;
        VXLIGHT_TYPE type = VX_LIGHTPOINT;
        NMO_RETURN_IF_ERROR(manifest_parse_light(
            light, diffuse, &range, &type));
        NMO_RETURN_IF_ERROR(nmo_project_plan_set_light_settings(
            ctx->plan, object_handle,
            diffuse[0], diffuse[1], diffuse[2], diffuse[3], range, type));
        const char *target_ref = NULL;
        NMO_RETURN_IF_ERROR(manifest_optional_string(light, "target", &target_ref));
        if (target_ref) {
            uint32_t target_handle = 0u;
            NMO_RETURN_IF_ERROR(manifest_resolve_object_ref(
                ctx, target_ref, &target_handle));
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_light_target(
                ctx->plan, object_handle, target_handle));
        }
    }
    return NMO_OK;
}

static nmo_status_t manifest_apply_object_media(
    manifest_parse_ctx_t *ctx,
    yyjson_val *object,
    uint32_t object_handle,
    size_t scene_index,
    size_t object_index)
{
    yyjson_val *sound = yyjson_obj_get(object, "sound");
    if (sound) {
        const char *file = NULL;
        bool has_gain = false;
        float gain = 0.0f;
        bool has_pan = false;
        float pan = 0.0f;
        bool has_pitch = false;
        float pitch = 0.0f;
        const char *attached_ref = NULL;
        bool has_position = false;
        float position[3] = {0.0f, 0.0f, 0.0f};
        bool has_direction = false;
        float direction[3] = {0.0f, 0.0f, 0.0f};
        NMO_RETURN_IF_ERROR(manifest_parse_sound(
            sound, &file, &has_gain, &gain, &has_pan, &pan,
            &has_pitch, &pitch, &attached_ref,
            &has_position, position, &has_direction, direction));
        NMO_RETURN_IF_ERROR(nmo_project_plan_set_wavesound_file(
            ctx->plan, object_handle, file));
        char source_path[128];
        snprintf(source_path, sizeof(source_path),
                 "scenes[%zu].objects[%zu].sound.file",
                 scene_index, object_index);
        NMO_RETURN_IF_ERROR(nmo_project_plan_set_wavesound_file_source_path(
            ctx->plan, object_handle, source_path));
        NMO_RETURN_IF_ERROR(nmo_project_plan_set_wavesound_playback(
            ctx->plan, object_handle,
            has_gain, gain, has_pan, pan, has_pitch, pitch));
        if (attached_ref) {
            uint32_t attached_handle = 0u;
            NMO_RETURN_IF_ERROR(manifest_resolve_object_ref(
                ctx, attached_ref, &attached_handle));
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_wavesound_attached_object(
                ctx->plan, object_handle, attached_handle));
        }
        if (has_position || has_direction) {
            NMO_RETURN_IF_ERROR(nmo_project_plan_set_wavesound_spatial(
                ctx->plan, object_handle,
                has_position, position[0], position[1], position[2],
                has_direction, direction[0], direction[1], direction[2]));
        }
    }

    yyjson_val *animation = yyjson_obj_get(object, "animation");
    if (animation) {
        const char *target_ref = NULL;
        CK_OBJECTANIMATION_FORMAT format = CKOBJANIM_FORMAT_CONTROLLERS;
        bool has_root_position = false;
        float root_position[3] = {0.0f, 0.0f, 0.0f};
        bool has_flags = false;
        uint32_t flags = 0u;
        bool has_length = false;
        float length = 0.0f;
        uint32_t target_handle = 0u;
        nmo_objanim_controller_t *controllers = NULL;
        size_t controller_count = 0u;
        nmo_objanim_morph_key_t *morph_keys = NULL;
        size_t morph_key_count = 0u;
        NMO_RETURN_IF_ERROR(manifest_parse_animation(
            animation, &target_ref, &format,
            &has_root_position, root_position,
            &has_flags, &flags, &has_length, &length));
        NMO_RETURN_IF_ERROR(manifest_parse_animation_controllers(
            yyjson_obj_get(animation, "controllers"), format,
            &controllers, &controller_count));
        nmo_status_t animation_status = manifest_parse_animation_morph_keys(
            yyjson_obj_get(animation, "morph_keys"),
            &morph_keys, &morph_key_count);
        if (animation_status != NMO_OK) {
            manifest_free_animation_controllers(controllers, controller_count);
            return animation_status;
        }
        if (morph_key_count > 0u && format != CKOBJANIM_FORMAT_NEWDATA) {
            manifest_free_animation_morph_keys(morph_keys, morph_key_count);
            manifest_free_animation_controllers(controllers, controller_count);
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest animation.morph_keys requires format 'newdata'");
        }
        animation_status = manifest_resolve_object_ref(
            ctx, target_ref, &target_handle);
        if (animation_status == NMO_OK) {
            animation_status = nmo_project_plan_set_object_animation(
                ctx->plan, object_handle, target_handle, format,
                has_root_position,
                root_position[0], root_position[1], root_position[2],
                has_flags, flags, has_length, length);
        }
        if (animation_status == NMO_OK) {
            animation_status = nmo_project_plan_set_object_animation_controllers(
                ctx->plan, object_handle, controllers, controller_count);
        }
        if (animation_status == NMO_OK) {
            animation_status = nmo_project_plan_set_object_animation_morph_keys(
                ctx->plan, object_handle, morph_keys, morph_key_count);
        }
        manifest_free_animation_morph_keys(morph_keys, morph_key_count);
        manifest_free_animation_controllers(controllers, controller_count);
        if (animation_status != NMO_OK) {
            return animation_status;
        }
    }
    return NMO_OK;
}

nmo_status_t manifest_parse_object_details(
    manifest_parse_ctx_t *ctx,
    yyjson_val *object,
    uint32_t object_handle,
    size_t scene_index,
    size_t object_index)
{
    static const char *const allowed[] = {
        "id", "name", "class", "parent", "fields", "mesh", "material", "materials",
        "transform", "camera", "light", "sound", "animation", "scripts", "groups",
        "visible", NULL};
    const char *parent_ref = NULL;

    NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(object, "object", allowed));
    NMO_RETURN_IF_ERROR(manifest_optional_string(object, "parent", &parent_ref));
    if (parent_ref) {
        uint32_t parent_handle = 0u;
        NMO_RETURN_IF_ERROR(manifest_resolve_object_ref(
            ctx, parent_ref, &parent_handle));
        NMO_RETURN_IF_ERROR(nmo_project_plan_set_object_parent(
            ctx->plan, object_handle, parent_handle));
    }

    NMO_RETURN_IF_ERROR(manifest_apply_object_mesh(
        ctx, object, object_handle, scene_index, object_index));
    NMO_RETURN_IF_ERROR(manifest_apply_object_materials(
        ctx, object, object_handle, scene_index, object_index));
    NMO_RETURN_IF_ERROR(manifest_apply_object_spatial(ctx, object, object_handle));
    NMO_RETURN_IF_ERROR(manifest_apply_object_media(
        ctx, object, object_handle, scene_index, object_index));
    NMO_RETURN_IF_ERROR(manifest_parse_scripts(
        ctx, yyjson_obj_get(object, "scripts"), object_handle));
    return manifest_parse_object_groups(
        ctx, yyjson_obj_get(object, "groups"), object_handle);
}
