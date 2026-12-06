#include "project_plan_internal.h"

#include <stdlib.h>
#include <string.h>

void project_plan_free_material_specs(
    nmo_project_material_spec_t *specs,
    size_t count)
{
    if (!specs) {
        return;
    }
    for (size_t j = 0u; j < count; ++j) {
        free((void *)specs[j].obj_material_name);
        free((void *)specs[j].texture_path);
        free((void *)specs[j].source_path);
        free((void *)specs[j].texture_source_path);
        for (size_t slot = 0u; slot < 4u; ++slot) {
            free((void *)specs[j].texture_paths[slot]);
            free((void *)specs[j].texture_source_paths[slot]);
            free((void *)specs[j].texture_names[slot]);
        }
    }
    free(specs);
}

void project_plan_free_assets(
    project_asset_record_t *assets,
    size_t asset_count)
{
    if (!assets) {
        return;
    }
    for (size_t i = 0u; i < asset_count; ++i) {
        free(assets[i].external_mesh_path);
        free(assets[i].external_mesh_source_path);
        free(assets[i].material_texture_path);
        free(assets[i].material_texture_source_path);
        free(assets[i].shared_material_name);
        for (size_t slot = 0u; slot < 4u; ++slot) {
            free(assets[i].material_texture_paths[slot]);
            free(assets[i].material_texture_source_paths[slot]);
            free(assets[i].material_texture_names[slot]);
        }
        project_plan_free_material_specs(
            assets[i].obj_materials,
            assets[i].obj_material_count);
    }
    free(assets);
}

nmo_status_t project_plan_find_or_add_asset(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    project_asset_record_t **out_asset)
{
    if (!plan || object_handle == 0u || !out_asset) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan, object handle, and out_asset are required");
    }
    *out_asset = NULL;
    if (!project_plan_has_object_handle(plan, object_handle)) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "asset target object handle not found");
    }

    for (size_t i = 0u; i < plan->asset_count; ++i) {
        if (plan->assets[i].object_handle == object_handle) {
            *out_asset = &plan->assets[i];
            NMO_RETURN_OK();
        }
    }

    NMO_RETURN_IF_ERROR(project_plan_grow_array(
        (void **)&plan->assets, &plan->asset_capacity, plan->asset_count,
        sizeof(*plan->assets), 4u, "failed to allocate project asset"));

    project_asset_record_t *asset = &plan->assets[plan->asset_count++];
    memset(asset, 0, sizeof(*asset));
    asset->object_handle = object_handle;
    *out_asset = asset;
    NMO_RETURN_OK();
}

const project_asset_record_t *project_plan_find_asset_const(
    const nmo_project_plan_t *plan,
    uint32_t object_handle)
{
    if (!plan || object_handle == 0u) {
        return NULL;
    }
    for (size_t i = 0u; i < plan->asset_count; ++i) {
        if (plan->assets[i].object_handle == object_handle) {
            return &plan->assets[i];
        }
    }
    return NULL;
}

nmo_status_t project_plan_clone_material_spec(
    const nmo_project_material_spec_t *src,
    nmo_project_material_spec_t *dst)
{
    *dst = *src;
    dst->obj_material_name = NULL;
    dst->texture_path = NULL;
    dst->source_path = NULL;
    dst->texture_source_path = NULL;
    for (size_t slot = 0u; slot < 4u; ++slot) {
        dst->texture_paths[slot] = NULL;
        dst->texture_source_paths[slot] = NULL;
        dst->texture_names[slot] = NULL;
    }

    NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
        src->obj_material_name, (char **)&dst->obj_material_name,
        "failed to clone project OBJ material name"));
    NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
        src->texture_path, (char **)&dst->texture_path,
        "failed to clone project OBJ material texture path"));
    NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
        src->source_path, (char **)&dst->source_path,
        "failed to clone project OBJ material source path"));
    NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
        src->texture_source_path, (char **)&dst->texture_source_path,
        "failed to clone project OBJ material texture source path"));
    for (size_t slot = 0u; slot < 4u; ++slot) {
        NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
            src->texture_paths[slot], (char **)&dst->texture_paths[slot],
            "failed to clone project OBJ material texture slot path"));
        NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
            src->texture_source_paths[slot],
            (char **)&dst->texture_source_paths[slot],
            "failed to clone project OBJ material texture slot source path"));
        NMO_RETURN_IF_ERROR(project_plan_dup_opt_string(
            src->texture_names[slot],
            (char **)&dst->texture_names[slot],
            "failed to clone project OBJ material texture slot name"));
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_primitive_mesh(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    nmo_primitive_mesh_t primitive)
{
    if (primitive != NMO_PRIMITIVE_CUBE) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "unsupported primitive mesh");
    }

    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));
    asset->has_primitive_mesh = true;
    asset->primitive_mesh = primitive;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_object_mesh_of(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    uint32_t of_object_handle)
{
    if (of_object_handle == 0u || of_object_handle == object_handle) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "an object uses the mesh of another object");
    }
    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));
    if (asset->has_primitive_mesh || asset->has_external_mesh) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "an object has a mesh of its own or uses another's, not both");
    }
    asset->mesh_of_handle = of_object_handle;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_material_color(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float r,
    float g,
    float b,
    float a)
{
    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));
    asset->has_material_color = true;
    asset->material_color[0] = r;
    asset->material_color[1] = g;
    asset->material_color[2] = b;
    asset->material_color[3] = a;
    asset->has_material_diffuse = true;
    asset->material_diffuse[0] = r;
    asset->material_diffuse[1] = g;
    asset->material_diffuse[2] = b;
    asset->material_diffuse[3] = a;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_material_diffuse(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float r,
    float g,
    float b,
    float a)
{
    return nmo_project_plan_set_material_color(plan, object_handle, r, g, b, a);
}

static nmo_status_t project_plan_set_material_channel4(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    size_t flag_offset,
    size_t vec_offset,
    float r,
    float g,
    float b,
    float a)
{
    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));
    *(bool *)((char *)asset + flag_offset) = true;
    float *vec = (float *)((char *)asset + vec_offset);
    vec[0] = r;
    vec[1] = g;
    vec[2] = b;
    vec[3] = a;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_material_ambient(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float r,
    float g,
    float b,
    float a)
{
    return project_plan_set_material_channel4(
        plan, object_handle,
        offsetof(project_asset_record_t, has_material_ambient),
        offsetof(project_asset_record_t, material_ambient),
        r, g, b, a);
}

nmo_status_t nmo_project_plan_set_material_specular(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float r,
    float g,
    float b,
    float a)
{
    return project_plan_set_material_channel4(
        plan, object_handle,
        offsetof(project_asset_record_t, has_material_specular),
        offsetof(project_asset_record_t, material_specular),
        r, g, b, a);
}

nmo_status_t nmo_project_plan_set_material_emissive(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float r,
    float g,
    float b,
    float a)
{
    return project_plan_set_material_channel4(
        plan, object_handle,
        offsetof(project_asset_record_t, has_material_emissive),
        offsetof(project_asset_record_t, material_emissive),
        r, g, b, a);
}

nmo_status_t nmo_project_plan_set_material_specular_power(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float power)
{
    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));
    asset->has_material_specular_power = true;
    asset->material_specular_power = power;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_material_render_flags(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const nmo_project_material_render_flags_t *flags)
{
    if (!flags) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "material render flags are required");
    }
    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));
    asset->has_material_render_flags = true;
    asset->material_render_flags = *flags;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_external_mesh(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const char *path)
{
    if (!path || path[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "external mesh path is required");
    }

    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));
    NMO_RETURN_IF_ERROR(project_plan_replace_string(
        &asset->external_mesh_path, path,
        "failed to allocate external mesh path"));
    asset->has_external_mesh = true;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_external_mesh_source_path(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const char *source_path)
{
    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));
    return project_plan_replace_string(
        &asset->external_mesh_source_path, source_path,
        "failed to allocate external mesh source path");
}

static nmo_status_t project_plan_set_asset_texture_slot(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    uint32_t slot,
    const char *path)
{
    if (slot >= 4u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "material texture slot must be in range 0..3");
    }
    if (!path || path[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "material texture path is required");
    }

    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));

    char *path_copy = project_plan_strdup(path);
    char *alias_copy = slot == 0u ? project_plan_strdup(path) : NULL;
    if (!path_copy || (slot == 0u && !alias_copy)) {
        free(path_copy);
        free(alias_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate material texture path");
    }

    free(asset->material_texture_paths[slot]);
    asset->material_texture_paths[slot] = path_copy;
    asset->has_material_texture_slots[slot] = true;
    if (slot == 0u) {
        free(asset->material_texture_path);
        asset->material_texture_path = alias_copy;
    }
    asset->has_material_texture = true;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_material_texture(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const char *path)
{
    return project_plan_set_asset_texture_slot(plan, object_handle, 0u, path);
}

nmo_status_t nmo_project_plan_set_material_texture_slot(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    uint32_t slot,
    const char *path)
{
    return project_plan_set_asset_texture_slot(plan, object_handle, slot, path);
}

nmo_status_t nmo_project_plan_set_material_texture_slot_name(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    uint32_t slot,
    const char *name)
{
    if (slot >= 4u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "material texture slot must be in range 0..3");
    }
    if (name && name[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "material texture name must not be empty");
    }
    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));
    return project_plan_replace_string(
        &asset->material_texture_names[slot], name,
        "failed to allocate material texture name");
}

nmo_status_t nmo_project_plan_set_material_texture_external(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    bool external)
{
    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));
    asset->material_texture_external = external;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_material_texture_format(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    VX_PIXELFORMAT format)
{
    if (format <= UNKNOWN_PF) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "texture format must be a known pixel format");
    }
    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));
    asset->has_material_texture_format = true;
    asset->material_texture_format = format;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_object_shared_material(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const char *material_name)
{
    if (!material_name || material_name[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "shared material name is required");
    }
    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));
    return project_plan_replace_string(
        &asset->shared_material_name, material_name,
        "failed to allocate shared material name");
}

nmo_status_t nmo_project_plan_set_material_texture_source_path(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const char *source_path)
{
    return nmo_project_plan_set_material_texture_slot_source_path(
        plan, object_handle, 0u, source_path);
}

nmo_status_t nmo_project_plan_set_material_texture_slot_source_path(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    uint32_t slot,
    const char *source_path)
{
    if (slot >= 4u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "material texture slot must be in range 0..3");
    }

    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));

    char *source_copy = NULL;
    char *alias_copy = NULL;
    if (source_path) {
        source_copy = project_plan_strdup(source_path);
        alias_copy = slot == 0u ? project_plan_strdup(source_path) : NULL;
        if (!source_copy || (slot == 0u && !alias_copy)) {
            free(source_copy);
            free(alias_copy);
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate material texture source path");
        }
    }

    free(asset->material_texture_source_paths[slot]);
    asset->material_texture_source_paths[slot] = source_copy;
    if (slot == 0u) {
        free(asset->material_texture_source_path);
        asset->material_texture_source_path = alias_copy;
    }
    NMO_RETURN_OK();
}

static nmo_status_t project_plan_check_material_spec(
    const nmo_project_material_spec_t *spec)
{
    if (!spec || !spec->obj_material_name || spec->obj_material_name[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "OBJ material name is required");
    }
    bool has_any_texture = spec->has_texture;
    for (size_t slot = 0u; slot < 4u; ++slot) {
        has_any_texture = has_any_texture || spec->has_texture_slots[slot];
        if (spec->has_texture_slots[slot] &&
            (!spec->texture_paths[slot] || spec->texture_paths[slot][0] == '\0')) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "OBJ material texture slot path is required");
        }
    }
    bool has_any_channel =
        spec->has_color ||
        spec->has_diffuse ||
        spec->has_ambient ||
        spec->has_specular ||
        spec->has_emissive ||
        spec->has_specular_power ||
        spec->has_render_flags;
    if (!has_any_channel && !has_any_texture) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "OBJ material requires color channel or texture");
    }
    if (spec->has_texture &&
        (!spec->texture_path || spec->texture_path[0] == '\0')) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "OBJ material texture path is required");
    }

    NMO_RETURN_OK();
}

nmo_status_t project_plan_append_material_spec(
    nmo_project_material_spec_t **items,
    size_t *count,
    size_t *capacity,
    const nmo_project_material_spec_t *spec)
{
    NMO_RETURN_IF_ERROR(project_plan_grow_array(
        (void **)items, capacity, *count, sizeof(**items), 4u,
        "failed to allocate project OBJ material"));

    char *name_copy = project_plan_strdup(spec->obj_material_name);
    if (!name_copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project OBJ material name");
    }

    const char *slot_paths[4] = {0};
    bool has_slots[4] = {false, false, false, false};
    for (size_t slot = 0u; slot < 4u; ++slot) {
        has_slots[slot] = spec->has_texture_slots[slot];
        slot_paths[slot] = spec->texture_paths[slot];
    }
    if (spec->has_texture) {
        has_slots[0] = true;
        slot_paths[0] = spec->texture_path;
    }

    char *texture_copy = NULL;
    char *texture_slot_copies[4] = {0};
    char *source_copy = NULL;
    char *texture_source_copy = NULL;
    char *texture_source_slot_copies[4] = {0};
    char *texture_name_slot_copies[4] = {0};

    nmo_status_t status = NMO_OK;
    if (has_slots[0]) {
        status = project_plan_dup_opt_string(
            slot_paths[0], &texture_copy,
            "failed to allocate project OBJ material texture path");
    }
    for (size_t slot = 0u; status == NMO_OK && slot < 4u; ++slot) {
        if (has_slots[slot]) {
            status = project_plan_dup_opt_string(
                slot_paths[slot], &texture_slot_copies[slot],
                "failed to allocate project OBJ material texture slot path");
        }
    }
    if (status == NMO_OK) {
        status = project_plan_dup_opt_string(
            spec->source_path, &source_copy,
            "failed to allocate project OBJ material source path");
    }
    if (status == NMO_OK) {
        status = project_plan_dup_opt_string(
            spec->texture_source_path, &texture_source_copy,
            "failed to allocate project OBJ material texture source path");
    }
    for (size_t slot = 0u; status == NMO_OK && slot < 4u; ++slot) {
        status = project_plan_dup_opt_string(
            spec->texture_source_paths[slot],
            &texture_source_slot_copies[slot],
            "failed to allocate project OBJ material texture slot source path");
    }
    for (size_t slot = 0u; status == NMO_OK && slot < 4u; ++slot) {
        status = project_plan_dup_opt_string(
            spec->texture_names[slot],
            &texture_name_slot_copies[slot],
            "failed to allocate project OBJ material texture slot name");
    }

    if (status != NMO_OK) {
        free(name_copy);
        free(texture_copy);
        free(source_copy);
        free(texture_source_copy);
        for (size_t slot = 0u; slot < 4u; ++slot) {
            free(texture_slot_copies[slot]);
            free(texture_source_slot_copies[slot]);
            free(texture_name_slot_copies[slot]);
        }
        return status;
    }

    nmo_project_material_spec_t *dst = &(*items)[(*count)++];
    *dst = *spec;
    if (dst->has_color && !dst->has_diffuse) {
        dst->has_diffuse = true;
        memcpy(dst->diffuse, dst->color, sizeof(dst->diffuse));
    }
    dst->obj_material_name = name_copy;
    dst->texture_path = texture_copy;
    dst->source_path = source_copy;
    dst->texture_source_path = texture_source_copy;
    dst->has_texture = has_slots[0];
    for (size_t slot = 0u; slot < 4u; ++slot) {
        dst->has_texture_slots[slot] = has_slots[slot];
        dst->texture_paths[slot] = texture_slot_copies[slot];
        dst->texture_source_paths[slot] = texture_source_slot_copies[slot];
        dst->texture_names[slot] = texture_name_slot_copies[slot];
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_add_obj_material(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const nmo_project_material_spec_t *spec)
{
    NMO_RETURN_IF_ERROR(project_plan_check_material_spec(spec));
    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));
    return project_plan_append_material_spec(
        &asset->obj_materials,
        &asset->obj_material_count,
        &asset->obj_material_capacity,
        spec);
}

nmo_status_t nmo_project_plan_add_shared_material(
    nmo_project_plan_t *plan,
    const nmo_project_material_spec_t *spec)
{
    if (!plan) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan is required");
    }
    NMO_RETURN_IF_ERROR(project_plan_check_material_spec(spec));
    return project_plan_append_material_spec(
        &plan->shared_materials,
        &plan->shared_material_count,
        &plan->shared_material_capacity,
        spec);
}

size_t nmo_project_plan_shared_material_count(const nmo_project_plan_t *plan)
{
    return plan ? plan->shared_material_count : 0u;
}

nmo_status_t nmo_project_plan_get_shared_material(
    const nmo_project_plan_t *plan,
    size_t index,
    nmo_project_material_spec_t *out_spec)
{
    if (!plan || !out_spec) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and out_spec are required");
    }
    if (index >= plan->shared_material_count) {
        NMO_RETURN_ERROR(NMO_ERR_OUT_OF_BOUNDS, NMO_SEVERITY_ERROR,
                         "shared material index out of bounds");
    }
    *out_spec = plan->shared_materials[index];
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_shared_material_texture_slot(
    nmo_project_plan_t *plan,
    size_t index,
    uint32_t slot,
    const char *path)
{
    if (slot >= 4u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "shared material texture slot must be in range 0..3");
    }
    if (!plan || !path || path[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and shared material texture path are required");
    }
    if (index >= plan->shared_material_count) {
        NMO_RETURN_ERROR(NMO_ERR_OUT_OF_BOUNDS, NMO_SEVERITY_ERROR,
                         "shared material index out of bounds");
    }
    nmo_project_material_spec_t *spec = &plan->shared_materials[index];
    char *path_copy = project_plan_strdup(path);
    char *alias_copy = slot == 0u ? project_plan_strdup(path) : NULL;
    if (!path_copy || (slot == 0u && !alias_copy)) {
        free(path_copy);
        free(alias_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate shared material texture path");
    }
    free((void *)spec->texture_paths[slot]);
    spec->texture_paths[slot] = path_copy;
    spec->has_texture_slots[slot] = true;
    if (slot == 0u) {
        free((void *)spec->texture_path);
        spec->texture_path = alias_copy;
        spec->has_texture = true;
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_shared_material_texture(
    nmo_project_plan_t *plan,
    size_t index,
    const char *path)
{
    return nmo_project_plan_set_shared_material_texture_slot(
        plan, index, 0u, path);
}

size_t nmo_project_plan_obj_material_count(
    const nmo_project_plan_t *plan,
    uint32_t object_handle)
{
    const project_asset_record_t *asset =
        project_plan_find_asset_const(plan, object_handle);
    return asset ? asset->obj_material_count : 0u;
}

nmo_status_t nmo_project_plan_get_obj_material(
    const nmo_project_plan_t *plan,
    uint32_t object_handle,
    size_t index,
    nmo_project_material_spec_t *out_spec)
{
    if (!out_spec) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "out_spec is required");
    }
    const project_asset_record_t *asset =
        project_plan_find_asset_const(plan, object_handle);
    if (!asset) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "asset target object handle not found");
    }
    if (index >= asset->obj_material_count) {
        NMO_RETURN_ERROR(NMO_ERR_OUT_OF_BOUNDS, NMO_SEVERITY_ERROR,
                         "OBJ material index out of bounds");
    }
    *out_spec = asset->obj_materials[index];
    NMO_RETURN_OK();
}

static nmo_status_t project_plan_set_obj_material_texture_slot(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    size_t index,
    uint32_t slot,
    const char *path)
{
    if (slot >= 4u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "OBJ material texture slot must be in range 0..3");
    }
    if (!path || path[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "OBJ material texture path is required");
    }
    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));
    if (index >= asset->obj_material_count) {
        NMO_RETURN_ERROR(NMO_ERR_OUT_OF_BOUNDS, NMO_SEVERITY_ERROR,
                         "OBJ material index out of bounds");
    }

    char *path_copy = project_plan_strdup(path);
    char *alias_copy = slot == 0u ? project_plan_strdup(path) : NULL;
    if (!path_copy || (slot == 0u && !alias_copy)) {
        free(path_copy);
        free(alias_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate OBJ material texture path");
    }
    free((void *)asset->obj_materials[index].texture_paths[slot]);
    asset->obj_materials[index].texture_paths[slot] = path_copy;
    asset->obj_materials[index].has_texture_slots[slot] = true;
    if (slot == 0u) {
        free((void *)asset->obj_materials[index].texture_path);
        asset->obj_materials[index].texture_path = alias_copy;
    }
    asset->obj_materials[index].has_texture = true;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_obj_material_texture(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    size_t index,
    const char *path)
{
    return project_plan_set_obj_material_texture_slot(
        plan, object_handle, index, 0u, path);
}

nmo_status_t nmo_project_plan_set_obj_material_texture_slot(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    size_t index,
    uint32_t slot,
    const char *path)
{
    return project_plan_set_obj_material_texture_slot(
        plan, object_handle, index, slot, path);
}

nmo_status_t nmo_project_plan_set_obj_material_source_paths(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    size_t index,
    const char *source_path,
    const char *texture_source_path)
{
    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));
    if (index >= asset->obj_material_count) {
        NMO_RETURN_ERROR(NMO_ERR_OUT_OF_BOUNDS, NMO_SEVERITY_ERROR,
                         "OBJ material index out of bounds");
    }

    char *source_copy = NULL;
    char *texture_source_copy = NULL;
    char *texture_slot_source_copy = NULL;
    nmo_status_t status = project_plan_dup_opt_string(
        source_path, &source_copy,
        "failed to allocate OBJ material source path");
    if (status == NMO_OK) {
        status = project_plan_dup_opt_string(
            texture_source_path, &texture_source_copy,
            "failed to allocate OBJ material texture source path");
    }
    if (status == NMO_OK) {
        status = project_plan_dup_opt_string(
            texture_source_path, &texture_slot_source_copy,
            "failed to allocate OBJ material texture source path");
    }
    if (status != NMO_OK) {
        free(source_copy);
        free(texture_source_copy);
        free(texture_slot_source_copy);
        return status;
    }

    free((void *)asset->obj_materials[index].source_path);
    free((void *)asset->obj_materials[index].texture_source_path);
    free((void *)asset->obj_materials[index].texture_source_paths[0]);
    asset->obj_materials[index].source_path = source_copy;
    asset->obj_materials[index].texture_source_path = texture_source_copy;
    asset->obj_materials[index].texture_source_paths[0] =
        texture_slot_source_copy;
    NMO_RETURN_OK();
}

size_t nmo_project_plan_asset_count(const nmo_project_plan_t *plan)
{
    return plan ? plan->asset_count : 0u;
}

nmo_status_t nmo_project_plan_get_asset(
    const nmo_project_plan_t *plan,
    size_t index,
    nmo_project_asset_desc_t *out_asset)
{
    if (!plan || !out_asset) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and out_asset are required");
    }
    if (index >= plan->asset_count) {
        NMO_RETURN_ERROR(NMO_ERR_OUT_OF_BOUNDS, NMO_SEVERITY_ERROR,
                         "asset index out of bounds");
    }

    const project_asset_record_t *asset = &plan->assets[index];
    out_asset->object_handle = asset->object_handle;
    out_asset->mesh_of_handle = asset->mesh_of_handle;
    out_asset->has_primitive_mesh = asset->has_primitive_mesh;
    out_asset->primitive_mesh = asset->primitive_mesh;
    out_asset->has_external_mesh = asset->has_external_mesh;
    out_asset->external_mesh_path = asset->external_mesh_path;
    out_asset->external_mesh_source_path = asset->external_mesh_source_path;
    out_asset->has_material_color = asset->has_material_color;
    memcpy(out_asset->material_color, asset->material_color,
           sizeof(out_asset->material_color));
    out_asset->has_material_diffuse = asset->has_material_diffuse;
    memcpy(out_asset->material_diffuse, asset->material_diffuse,
           sizeof(out_asset->material_diffuse));
    out_asset->has_material_ambient = asset->has_material_ambient;
    memcpy(out_asset->material_ambient, asset->material_ambient,
           sizeof(out_asset->material_ambient));
    out_asset->has_material_specular = asset->has_material_specular;
    memcpy(out_asset->material_specular, asset->material_specular,
           sizeof(out_asset->material_specular));
    out_asset->has_material_emissive = asset->has_material_emissive;
    memcpy(out_asset->material_emissive, asset->material_emissive,
           sizeof(out_asset->material_emissive));
    out_asset->has_material_specular_power = asset->has_material_specular_power;
    out_asset->material_specular_power = asset->material_specular_power;
    out_asset->has_material_texture = asset->has_material_texture;
    out_asset->material_texture_path = asset->material_texture_path;
    out_asset->material_texture_source_path =
        asset->material_texture_source_path;
    memcpy(out_asset->has_material_texture_slots,
           asset->has_material_texture_slots,
           sizeof(out_asset->has_material_texture_slots));
    memcpy((void *)out_asset->material_texture_paths,
           asset->material_texture_paths,
           sizeof(out_asset->material_texture_paths));
    memcpy((void *)out_asset->material_texture_source_paths,
           asset->material_texture_source_paths,
           sizeof(out_asset->material_texture_source_paths));
    memcpy((void *)out_asset->material_texture_names,
           asset->material_texture_names,
           sizeof(out_asset->material_texture_names));
    out_asset->material_texture_external = asset->material_texture_external;
    out_asset->has_material_texture_format = asset->has_material_texture_format;
    out_asset->material_texture_format = asset->material_texture_format;
    out_asset->shared_material_name = asset->shared_material_name;
    out_asset->has_material_render_flags = asset->has_material_render_flags;
    out_asset->material_render_flags = asset->material_render_flags;
    NMO_RETURN_OK();
}
