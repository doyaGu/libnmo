#include "project_plan_internal.h"
#include "project_internal.h"

#include <stdlib.h>
#include <string.h>

static void project_plan_free_script_steps(
    project_script_step_record_t *steps,
    size_t step_count);

char *project_plan_strdup(const char *src)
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

nmo_status_t project_plan_dup_opt_string(
    const char *src,
    char **out_dst,
    const char *err_msg)
{
    *out_dst = NULL;
    if (!src) {
        NMO_RETURN_OK();
    }
    char *copy = project_plan_strdup(src);
    if (!copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "%s", err_msg);
    }
    *out_dst = copy;
    NMO_RETURN_OK();
}

nmo_status_t project_plan_replace_string(
    char **slot,
    const char *value,
    const char *err_msg)
{
    char *copy = NULL;
    NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(value, &copy, err_msg));
    free(*slot);
    *slot = copy;
    NMO_RETURN_OK();
}

nmo_status_t project_plan_grow_array(
    void **items,
    size_t *capacity,
    size_t count,
    size_t elem_size,
    size_t initial_capacity,
    const char *err_msg)
{
    if (count < *capacity) {
        NMO_RETURN_OK();
    }
    size_t new_capacity = *capacity ? *capacity * 2u : initial_capacity;
    if (new_capacity > SIZE_MAX / elem_size) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "%s", err_msg);
    }
    void *new_items = realloc(*items, new_capacity * elem_size);
    if (!new_items) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "%s", err_msg);
    }
    memset((char *)new_items + (*capacity * elem_size),
           0,
           (new_capacity - *capacity) * elem_size);
    *items = new_items;
    *capacity = new_capacity;
    NMO_RETURN_OK();
}

static nmo_status_t project_plan_clone_scenes(
    const nmo_project_plan_t *src,
    nmo_project_plan_t *dst)
{
    if (src->scene_count == 0u) {
        NMO_RETURN_OK();
    }
    dst->scenes = (project_scene_record_t *)calloc(
        src->scene_count, sizeof(*dst->scenes));
    if (!dst->scenes) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to clone project scenes");
    }
    dst->scene_capacity = src->scene_count;
    for (size_t i = 0u; i < src->scene_count; ++i) {
        const project_scene_record_t *s = &src->scenes[i];
        project_scene_record_t *d = &dst->scenes[i];
        *d = *s;
        d->name = NULL;
        d->source_path = NULL;
        d->active_camera_source_path = NULL;
        dst->scene_count++;
        NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
            s->name, &d->name, "failed to clone project scene name"));
        NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
            s->source_path, &d->source_path,
            "failed to clone project scene source path"));
        NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
            s->active_camera_source_path, &d->active_camera_source_path,
            "failed to clone project scene active camera source path"));
    }
    NMO_RETURN_OK();
}

static nmo_status_t project_plan_clone_objects(
    const nmo_project_plan_t *src,
    nmo_project_plan_t *dst)
{
    if (src->object_count == 0u) {
        NMO_RETURN_OK();
    }
    dst->objects = (project_object_record_t *)calloc(
        src->object_count, sizeof(*dst->objects));
    if (!dst->objects) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to clone project objects");
    }
    dst->object_capacity = src->object_count;
    for (size_t i = 0u; i < src->object_count; ++i) {
        const project_object_record_t *s = &src->objects[i];
        project_object_record_t *d = &dst->objects[i];
        *d = *s;
        d->name = NULL;
        d->source_path = NULL;
        d->sound_file_path = NULL;
        d->sound_file_source_path = NULL;
        d->fields = NULL;
        d->field_count = 0u;
        d->animation_controllers = NULL;
        d->animation_controller_count = 0u;
        d->animation_morph_keys = NULL;
        d->animation_morph_key_count = 0u;
        dst->object_count++;

        NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
            s->name, &d->name, "failed to clone project object name"));
        NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
            s->source_path, &d->source_path,
            "failed to clone project object source path"));
        NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
            s->sound_file_path, &d->sound_file_path,
            "failed to clone project sound file path"));
        NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
            s->sound_file_source_path, &d->sound_file_source_path,
            "failed to clone project sound source path"));
        NMO_RETURN_IF_ERROR(project_plan_clone_fields(
            s->fields, s->field_count, &d->fields));
        d->field_count = s->field_count;
        NMO_RETURN_IF_ERROR(project_plan_clone_animation_controllers(
            s->animation_controllers, s->animation_controller_count,
            &d->animation_controllers));
        d->animation_controller_count = s->animation_controller_count;
        NMO_RETURN_IF_ERROR(project_plan_clone_animation_morph_keys(
            s->animation_morph_keys, s->animation_morph_key_count,
            &d->animation_morph_keys));
        d->animation_morph_key_count = s->animation_morph_key_count;
    }
    NMO_RETURN_OK();
}

static nmo_status_t project_plan_clone_assets(
    const nmo_project_plan_t *src,
    nmo_project_plan_t *dst)
{
    if (src->asset_count == 0u) {
        NMO_RETURN_OK();
    }
    dst->assets = (project_asset_record_t *)calloc(
        src->asset_count, sizeof(*dst->assets));
    if (!dst->assets) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to clone project assets");
    }
    dst->asset_capacity = src->asset_count;
    for (size_t i = 0u; i < src->asset_count; ++i) {
        const project_asset_record_t *s = &src->assets[i];
        project_asset_record_t *d = &dst->assets[i];
        *d = *s;
        d->shared_material_name = NULL;
        d->external_mesh_path = NULL;
        d->external_mesh_source_path = NULL;
        d->material_texture_path = NULL;
        d->material_texture_source_path = NULL;
        for (size_t slot = 0u; slot < 4u; ++slot) {
            d->material_texture_paths[slot] = NULL;
            d->material_texture_source_paths[slot] = NULL;
            d->material_texture_names[slot] = NULL;
        }
        d->obj_materials = NULL;
        d->obj_material_count = 0u;
        d->obj_material_capacity = 0u;
        dst->asset_count++;

        NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
            s->shared_material_name, &d->shared_material_name,
            "failed to clone project shared material name"));
        NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
            s->external_mesh_path, &d->external_mesh_path,
            "failed to clone project external mesh path"));
        NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
            s->external_mesh_source_path, &d->external_mesh_source_path,
            "failed to clone project external mesh source path"));
        NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
            s->material_texture_path, &d->material_texture_path,
            "failed to clone project material texture path"));
        NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
            s->material_texture_source_path, &d->material_texture_source_path,
            "failed to clone project material texture source path"));
        for (size_t slot = 0u; slot < 4u; ++slot) {
            NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
                s->material_texture_paths[slot],
                &d->material_texture_paths[slot],
                "failed to clone project material texture slot path"));
            NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
                s->material_texture_source_paths[slot],
                &d->material_texture_source_paths[slot],
                "failed to clone project material texture slot source path"));
            NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
                s->material_texture_names[slot],
                &d->material_texture_names[slot],
                "failed to clone project material texture slot name"));
        }
        if (s->obj_material_count > 0u) {
            d->obj_materials = (nmo_project_material_spec_t *)calloc(
                s->obj_material_count, sizeof(*d->obj_materials));
            if (!d->obj_materials) {
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "failed to clone project OBJ materials");
            }
            d->obj_material_capacity = s->obj_material_count;
            for (size_t j = 0u; j < s->obj_material_count; ++j) {
                nmo_project_material_spec_t *md = &d->obj_materials[j];
                d->obj_material_count++;
                NMO_RETURN_IF_ERROR(project_plan_clone_material_spec(
                    &s->obj_materials[j], md));
            }
        }
    }
    NMO_RETURN_OK();
}

static nmo_status_t project_plan_clone_scripts(
    const nmo_project_plan_t *src,
    nmo_project_plan_t *dst)
{
    if (src->script_count == 0u) {
        NMO_RETURN_OK();
    }
    dst->scripts = (project_script_record_t *)calloc(
        src->script_count, sizeof(*dst->scripts));
    if (!dst->scripts) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to clone project scripts");
    }
    dst->script_capacity = src->script_count;
    for (size_t i = 0u; i < src->script_count; ++i) {
        const project_script_record_t *s = &src->scripts[i];
        project_script_record_t *d = &dst->scripts[i];
        dst->script_count++;
        d->handle = s->handle;
        d->object_handle = s->object_handle;
        d->active = s->active;
        NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
            s->name, &d->name, "failed to clone project script name"));
        if (s->step_count > 0u) {
            d->steps = (project_script_step_record_t *)calloc(
                s->step_count, sizeof(*d->steps));
            if (!d->steps) {
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "failed to clone project script steps");
            }
            d->step_capacity = s->step_count;
            for (size_t j = 0u; j < s->step_count; ++j) {
                d->step_count++;
                d->steps[j].kind = s->steps[j].kind;
                NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
                    s->steps[j].message, &d->steps[j].message,
                    "failed to clone project script step"));
            }
        }
    }
    NMO_RETURN_OK();
}

static nmo_status_t project_plan_clone_groups(
    const nmo_project_plan_t *src,
    nmo_project_plan_t *dst)
{
    if (src->group_count == 0u) {
        NMO_RETURN_OK();
    }
    dst->groups = (project_group_record_t *)calloc(
        src->group_count, sizeof(*dst->groups));
    if (!dst->groups) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to clone project groups");
    }
    dst->group_capacity = src->group_count;
    for (size_t i = 0u; i < src->group_count; ++i) {
        const project_group_record_t *s = &src->groups[i];
        project_group_record_t *d = &dst->groups[i];
        dst->group_count++;
        d->handle = s->handle;
        NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
            s->name, &d->name, "failed to clone project group name"));
        NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
            s->source_path, &d->source_path,
            "failed to clone project group name"));
        if (s->member_count > 0u) {
            if (s->member_count > SIZE_MAX / sizeof(*d->members)) {
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "project group member count overflow");
            }
            d->members = (uint32_t *)malloc(
                s->member_count * sizeof(*d->members));
            if (!d->members) {
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "failed to clone project group members");
            }
            memcpy(d->members, s->members,
                   s->member_count * sizeof(*d->members));
            d->member_count = s->member_count;
            d->member_capacity = s->member_count;
        }
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_create(nmo_project_plan_t **out_plan)
{
    if (!out_plan) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "out_plan is required");
    }

    nmo_project_plan_t *plan = (nmo_project_plan_t *)calloc(1, sizeof(*plan));
    if (!plan) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project plan");
    }

    plan->next_scene_handle = 1u;
    plan->next_object_handle = 1u;
    plan->next_script_handle = 1u;
    plan->next_group_handle = 1u;
    *out_plan = plan;
    NMO_RETURN_OK();
}

void nmo_project_plan_destroy(nmo_project_plan_t *plan)
{
    if (!plan) {
        return;
    }

    free(plan->document_name);
    for (size_t i = 0; i < plan->scene_count; ++i) {
        free(plan->scenes[i].name);
        free(plan->scenes[i].source_path);
        free(plan->scenes[i].active_camera_source_path);
    }
    for (size_t i = 0; i < plan->object_count; ++i) {
        free(plan->objects[i].name);
        free(plan->objects[i].source_path);
        free(plan->objects[i].sound_file_path);
        free(plan->objects[i].sound_file_source_path);
        project_plan_free_animation_controllers(
            plan->objects[i].animation_controllers,
            plan->objects[i].animation_controller_count);
        project_plan_free_animation_morph_keys(
            plan->objects[i].animation_morph_keys,
            plan->objects[i].animation_morph_key_count);
        project_plan_free_fields(
            plan->objects[i].fields,
            plan->objects[i].field_count);
    }
    for (size_t i = 0; i < plan->script_count; ++i) {
        free(plan->scripts[i].name);
        project_plan_free_script_steps(
            plan->scripts[i].steps,
            plan->scripts[i].step_count);
    }
    for (size_t i = 0; i < plan->group_count; ++i) {
        free(plan->groups[i].name);
        free(plan->groups[i].source_path);
        free(plan->groups[i].members);
    }
    free(plan->scenes);
    free(plan->objects);
    project_plan_free_assets(plan->assets, plan->asset_count);
    free(plan->scripts);
    free(plan->groups);
    project_plan_free_material_specs(
        plan->shared_materials,
        plan->shared_material_count);
    free(plan);
}

nmo_status_t nmo_project_plan_clone(
    const nmo_project_plan_t *plan,
    nmo_project_plan_t **out_clone)
{
    if (!plan || !out_clone) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and out_clone are required");
    }

    nmo_project_plan_t *clone = NULL;
    NMO_RETURN_IF_ERROR(nmo_project_plan_create(&clone));

    nmo_status_t status = project_plan_dup_opt_string(
        plan->document_name, &clone->document_name,
        "failed to clone document name");
    if (status == NMO_OK) {
        clone->document_kind = plan->document_kind;
        clone->next_scene_handle = plan->next_scene_handle;
        clone->next_object_handle = plan->next_object_handle;
        clone->next_script_handle = plan->next_script_handle;
        clone->next_group_handle = plan->next_group_handle;
        status = project_plan_clone_scenes(plan, clone);
    }
    if (status == NMO_OK) {
        status = project_plan_clone_objects(plan, clone);
    }
    if (status == NMO_OK) {
        status = project_plan_clone_assets(plan, clone);
    }
    if (status == NMO_OK) {
        status = project_plan_clone_scripts(plan, clone);
    }
    for (size_t i = 0u; status == NMO_OK && i < plan->shared_material_count; ++i) {
        status = project_plan_append_material_spec(
            &clone->shared_materials,
            &clone->shared_material_count,
            &clone->shared_material_capacity,
            &plan->shared_materials[i]);
    }
    if (status == NMO_OK) {
        status = project_plan_clone_groups(plan, clone);
    }
    if (status != NMO_OK) {
        nmo_project_plan_destroy(clone);
        return status;
    }

    *out_clone = clone;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_document_name(
    nmo_project_plan_t *plan,
    const char *name)
{
    if (!plan) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan is required");
    }
    return project_plan_replace_string(
        &plan->document_name, name, "failed to allocate document name");
}

const char *nmo_project_plan_document_name(const nmo_project_plan_t *plan)
{
    return plan ? plan->document_name : NULL;
}

nmo_status_t nmo_project_plan_set_document_kind(
    nmo_project_plan_t *plan,
    nmo_project_document_kind_t kind)
{
    if (!plan) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan is required");
    }
    if (kind != NMO_PROJECT_DOCUMENT_COMPOSITION &&
        kind != NMO_PROJECT_DOCUMENT_OBJECTS) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "unsupported project document kind");
    }
    plan->document_kind = kind;
    NMO_RETURN_OK();
}

nmo_project_document_kind_t nmo_project_plan_document_kind(
    const nmo_project_plan_t *plan)
{
    return plan ? plan->document_kind : NMO_PROJECT_DOCUMENT_COMPOSITION;
}

size_t nmo_project_plan_scene_count(const nmo_project_plan_t *plan)
{
    return plan ? plan->scene_count : 0u;
}

nmo_status_t nmo_project_plan_get_scene(
    const nmo_project_plan_t *plan,
    size_t index,
    nmo_project_scene_desc_t *out_scene)
{
    if (!plan || !out_scene) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and out_scene are required");
    }
    if (index >= plan->scene_count) {
        NMO_RETURN_ERROR(NMO_ERR_OUT_OF_BOUNDS, NMO_SEVERITY_ERROR,
                         "scene index out of bounds");
    }

    const project_scene_record_t *src = &plan->scenes[index];
    out_scene->handle = src->handle;
    out_scene->name = src->name;
    out_scene->source_path = src->source_path;
    out_scene->startup_active = src->startup_active;
    out_scene->active_camera_handle = src->active_camera_handle;
    out_scene->active_camera_source_path = src->active_camera_source_path;
    out_scene->has_background_color = src->has_background_color;
    memcpy(out_scene->background_color,
           src->background_color,
           sizeof(out_scene->background_color));
    out_scene->has_ambient_light = src->has_ambient_light;
    memcpy(out_scene->ambient_light,
           src->ambient_light,
           sizeof(out_scene->ambient_light));
    out_scene->has_fog = src->has_fog;
    out_scene->fog_mode = src->fog_mode;
    memcpy(out_scene->fog_color,
           src->fog_color,
           sizeof(out_scene->fog_color));
    out_scene->fog_start = src->fog_start;
    out_scene->fog_end = src->fog_end;
    out_scene->fog_density = src->fog_density;
    NMO_RETURN_OK();
}

const char *nmo_project_plan_scene_name(
    const nmo_project_plan_t *plan,
    uint32_t scene_handle)
{
    project_scene_record_t *scene =
        project_plan_find_scene((nmo_project_plan_t *)plan, scene_handle);
    return scene ? scene->name : NULL;
}

project_scene_record_t *project_plan_find_scene(
    nmo_project_plan_t *plan,
    uint32_t scene_handle)
{
    if (!plan || scene_handle == 0u) {
        return NULL;
    }
    for (size_t i = 0u; i < plan->scene_count; ++i) {
        if (plan->scenes[i].handle == scene_handle) {
            return &plan->scenes[i];
        }
    }
    return NULL;
}

nmo_status_t nmo_project_plan_add_scene(
    nmo_project_plan_t *plan,
    const char *name,
    uint32_t *out_scene_handle)
{
    if (!plan || !name || name[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and non-empty scene name are required");
    }

    NMO_RETURN_IF_ERROR(project_plan_grow_array(
        (void **)&plan->scenes, &plan->scene_capacity, plan->scene_count,
        sizeof(*plan->scenes), 4u, "failed to allocate project scene"));

    char *name_copy = project_plan_strdup(name);
    if (!name_copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project scene name");
    }

    uint32_t handle = plan->next_scene_handle++;
    project_scene_record_t *scene = &plan->scenes[plan->scene_count++];
    scene->handle = handle;
    scene->name = name_copy;

    if (out_scene_handle) {
        *out_scene_handle = handle;
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_scene_source_path(
    nmo_project_plan_t *plan,
    uint32_t scene_handle,
    const char *source_path)
{
    if (!plan || scene_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and scene handle are required");
    }
    project_scene_record_t *scene = project_plan_find_scene(plan, scene_handle);
    if (!scene) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "scene handle not found");
    }
    return project_plan_replace_string(
        &scene->source_path, source_path,
        "failed to allocate project scene source path");
}

nmo_status_t nmo_project_plan_set_scene_active_camera_source_path(
    nmo_project_plan_t *plan,
    uint32_t scene_handle,
    const char *source_path)
{
    if (!plan || scene_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and scene handle are required");
    }
    project_scene_record_t *scene = project_plan_find_scene(plan, scene_handle);
    if (!scene) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "scene handle not found");
    }
    return project_plan_replace_string(
        &scene->active_camera_source_path, source_path,
        "failed to allocate project scene active camera source path");
}

nmo_status_t nmo_project_plan_set_scene_startup_active(
    nmo_project_plan_t *plan,
    uint32_t scene_handle,
    bool startup_active)
{
    if (!plan || scene_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and scene handle are required");
    }
    project_scene_record_t *scene = project_plan_find_scene(plan, scene_handle);
    if (!scene) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "scene handle not found");
    }
    scene->startup_active = startup_active;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_scene_active_camera(
    nmo_project_plan_t *plan,
    uint32_t scene_handle,
    uint32_t camera_handle)
{
    if (!plan || scene_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and scene handle are required");
    }
    if (camera_handle != 0u && !project_plan_has_object_handle(plan, camera_handle)) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "active camera object handle not found");
    }
    project_scene_record_t *scene = project_plan_find_scene(plan, scene_handle);
    if (!scene) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "scene handle not found");
    }
    scene->active_camera_handle = camera_handle;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_scene_background_color(
    nmo_project_plan_t *plan,
    uint32_t scene_handle,
    float r,
    float g,
    float b,
    float a)
{
    project_scene_record_t *scene = project_plan_find_scene(plan, scene_handle);
    if (!scene) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "scene handle not found");
    }
    scene->has_background_color = true;
    scene->background_color[0] = r;
    scene->background_color[1] = g;
    scene->background_color[2] = b;
    scene->background_color[3] = a;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_scene_ambient_light(
    nmo_project_plan_t *plan,
    uint32_t scene_handle,
    float r,
    float g,
    float b,
    float a)
{
    project_scene_record_t *scene = project_plan_find_scene(plan, scene_handle);
    if (!scene) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "scene handle not found");
    }
    scene->has_ambient_light = true;
    scene->ambient_light[0] = r;
    scene->ambient_light[1] = g;
    scene->ambient_light[2] = b;
    scene->ambient_light[3] = a;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_scene_fog(
    nmo_project_plan_t *plan,
    uint32_t scene_handle,
    VXFOG_MODE mode,
    float r,
    float g,
    float b,
    float a,
    float start,
    float end,
    float density)
{
    if (mode != VXFOG_NONE &&
        mode != VXFOG_EXP &&
        mode != VXFOG_EXP2 &&
        mode != VXFOG_LINEAR) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "unsupported fog mode");
    }
    project_scene_record_t *scene = project_plan_find_scene(plan, scene_handle);
    if (!scene) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "scene handle not found");
    }
    scene->has_fog = true;
    scene->fog_mode = mode;
    scene->fog_color[0] = r;
    scene->fog_color[1] = g;
    scene->fog_color[2] = b;
    scene->fog_color[3] = a;
    scene->fog_start = start;
    scene->fog_end = end;
    scene->fog_density = density;
    NMO_RETURN_OK();
}

project_group_record_t *project_plan_find_group(
    nmo_project_plan_t *plan,
    uint32_t group_handle)
{
    for (size_t i = 0u; i < plan->group_count; ++i) {
        if (plan->groups[i].handle == group_handle) {
            return &plan->groups[i];
        }
    }
    return NULL;
}

nmo_status_t nmo_project_plan_add_group(
    nmo_project_plan_t *plan,
    const char *name,
    uint32_t *out_group_handle)
{
    if (!plan || !name || name[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and non-empty group name are required");
    }

    NMO_RETURN_IF_ERROR(project_plan_grow_array(
        (void **)&plan->groups, &plan->group_capacity, plan->group_count,
        sizeof(*plan->groups), 8u, "failed to allocate project group"));

    char *name_copy = project_plan_strdup(name);
    if (!name_copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project group name");
    }

    uint32_t handle = plan->next_group_handle++;
    project_group_record_t *group = &plan->groups[plan->group_count++];
    group->handle = handle;
    group->name = name_copy;

    if (out_group_handle) {
        *out_group_handle = handle;
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_add_group_member(
    nmo_project_plan_t *plan,
    uint32_t group_handle,
    uint32_t object_handle)
{
    if (!plan || group_handle == 0u || object_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan, group handle, and object handle are required");
    }
    project_group_record_t *group = project_plan_find_group(plan, group_handle);
    if (!group) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "group handle not found");
    }
    for (size_t i = 0u; i < group->member_count; ++i) {
        if (group->members[i] == object_handle) {
            NMO_RETURN_OK();
        }
    }

    NMO_RETURN_IF_ERROR(project_plan_grow_array(
        (void **)&group->members, &group->member_capacity, group->member_count,
        sizeof(*group->members), 8u, "failed to allocate project group member"));
    group->members[group->member_count++] = object_handle;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_group_source_path(
    nmo_project_plan_t *plan,
    uint32_t group_handle,
    const char *source_path)
{
    if (!plan || group_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and group handle are required");
    }
    project_group_record_t *group = project_plan_find_group(plan, group_handle);
    if (!group) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "group handle not found");
    }
    return project_plan_replace_string(
        &group->source_path, source_path,
        "failed to allocate project group source path");
}

size_t nmo_project_plan_group_count(const nmo_project_plan_t *plan)
{
    return plan ? plan->group_count : 0u;
}

nmo_status_t nmo_project_plan_get_group(
    const nmo_project_plan_t *plan,
    size_t index,
    nmo_project_group_desc_t *out_group)
{
    if (!plan || !out_group) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and out_group are required");
    }
    if (index >= plan->group_count) {
        NMO_RETURN_ERROR(NMO_ERR_OUT_OF_BOUNDS, NMO_SEVERITY_ERROR,
                         "group index out of bounds");
    }

    const project_group_record_t *group = &plan->groups[index];
    out_group->handle = group->handle;
    out_group->name = group->name;
    out_group->source_path = group->source_path;
    out_group->member_handles = group->members;
    out_group->member_count = group->member_count;
    NMO_RETURN_OK();
}

static void project_plan_free_script_steps(
    project_script_step_record_t *steps,
    size_t step_count)
{
    if (!steps) {
        return;
    }

    for (size_t i = 0u; i < step_count; ++i) {
        free(steps[i].message);
    }
    free(steps);
}

static project_script_record_t *project_plan_find_script(
    nmo_project_plan_t *plan,
    uint32_t script_handle)
{
    if (!plan || script_handle == 0u) {
        return NULL;
    }

    for (size_t i = 0u; i < plan->script_count; ++i) {
        if (plan->scripts[i].handle == script_handle) {
            return &plan->scripts[i];
        }
    }
    return NULL;
}

static const project_script_record_t *project_plan_find_script_const(
    const nmo_project_plan_t *plan,
    uint32_t script_handle)
{
    return project_plan_find_script((nmo_project_plan_t *)plan, script_handle);
}


nmo_status_t nmo_project_plan_add_object_script(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const char *name,
    uint32_t *out_script_handle)
{
    if (!plan || object_handle == 0u || !name || name[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan, object handle, and non-empty script name are required");
    }
    if (!project_plan_has_object_handle(plan, object_handle)) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "script target object handle not found");
    }

    NMO_RETURN_IF_ERROR(project_plan_grow_array(
        (void **)&plan->scripts, &plan->script_capacity, plan->script_count,
        sizeof(*plan->scripts), 4u, "failed to allocate project script"));

    char *name_copy = project_plan_strdup(name);
    if (!name_copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project script name");
    }

    uint32_t handle = plan->next_script_handle++;
    project_script_record_t *script = &plan->scripts[plan->script_count++];
    script->handle = handle;
    script->object_handle = object_handle;
    script->name = name_copy;
    script->active = true;

    if (out_script_handle) {
        *out_script_handle = handle;
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_script_set_active(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    bool active)
{
    if (!plan || script_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and script handle are required");
    }
    project_script_record_t *script = project_plan_find_script(plan, script_handle);
    if (!script) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "project script handle not found");
    }
    script->active = active;
    NMO_RETURN_OK();
}

size_t nmo_project_plan_script_count(const nmo_project_plan_t *plan)
{
    return plan ? plan->script_count : 0u;
}

nmo_status_t nmo_project_plan_get_script(
    const nmo_project_plan_t *plan,
    size_t index,
    nmo_project_script_desc_t *out_script)
{
    if (!plan || !out_script) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and out_script are required");
    }
    if (index >= plan->script_count) {
        NMO_RETURN_ERROR(NMO_ERR_OUT_OF_BOUNDS, NMO_SEVERITY_ERROR,
                         "script index out of bounds");
    }

    const project_script_record_t *script = &plan->scripts[index];
    out_script->handle = script->handle;
    out_script->object_handle = script->object_handle;
    out_script->name = script->name;
    out_script->active = script->active;
    out_script->step_count = script->step_count;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_get_script_step(
    const nmo_project_plan_t *plan,
    uint32_t script_handle,
    size_t index,
    nmo_project_script_step_desc_t *out_step)
{
    if (!plan || !out_step) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and out_step are required");
    }

    const project_script_record_t *script =
        project_plan_find_script_const(plan, script_handle);
    if (!script) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "script handle not found");
    }
    if (index >= script->step_count) {
        NMO_RETURN_ERROR(NMO_ERR_OUT_OF_BOUNDS, NMO_SEVERITY_ERROR,
                         "script step index out of bounds");
    }

    out_step->kind = script->steps[index].kind;
    out_step->message = script->steps[index].message;
    NMO_RETURN_OK();
}

static nmo_status_t project_plan_script_add_step(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    nmo_project_script_step_kind_t kind,
    const char *message)
{
    if (!plan || script_handle == 0u || !message) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan, script handle, and message are required");
    }

    project_script_record_t *script =
        project_plan_find_script(plan, script_handle);
    if (!script) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "script handle not found");
    }

    NMO_RETURN_IF_ERROR(project_plan_grow_array(
        (void **)&script->steps, &script->step_capacity, script->step_count,
        sizeof(*script->steps), 4u, "failed to allocate project script step"));

    char *message_copy = project_plan_strdup(message);
    if (!message_copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project script message");
    }

    project_script_step_record_t *step = &script->steps[script->step_count++];
    step->kind = kind;
    step->message = message_copy;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_script_add_graph(
    nmo_project_plan_t *plan, uint32_t script_handle, const char *graph_json)
{
    NMO_RETURN_IF_ERROR(project_script_check_graph(graph_json));
    return project_plan_script_add_step(plan, script_handle, NMO_PROJECT_SCRIPT_STEP_GRAPH,
                                        graph_json);
}

nmo_status_t nmo_project_plan_script_add_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan, script_handle, NMO_PROJECT_SCRIPT_STEP_DEBUG_OUTPUT, message);
}

nmo_status_t nmo_project_plan_script_add_on_start_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan, script_handle, NMO_PROJECT_SCRIPT_STEP_ON_START_DEBUG_OUTPUT,
        message);
}

nmo_status_t nmo_project_plan_script_add_scene_on_start_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan, script_handle,
        NMO_PROJECT_SCRIPT_STEP_SCENE_ON_START_DEBUG_OUTPUT, message);
}

nmo_status_t nmo_project_plan_script_add_timer_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan, script_handle, NMO_PROJECT_SCRIPT_STEP_TIMER_DEBUG_OUTPUT,
        message);
}

nmo_status_t nmo_project_plan_script_add_input_key_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan, script_handle, NMO_PROJECT_SCRIPT_STEP_INPUT_KEY_DEBUG_OUTPUT,
        message);
}

nmo_status_t nmo_project_plan_script_add_object_trigger_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan, script_handle,
        NMO_PROJECT_SCRIPT_STEP_OBJECT_TRIGGER_DEBUG_OUTPUT, message);
}

nmo_status_t nmo_project_plan_script_add_scene_start_then_timer_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan, script_handle,
        NMO_PROJECT_SCRIPT_STEP_SCENE_START_THEN_TIMER_DEBUG_OUTPUT, message);
}
