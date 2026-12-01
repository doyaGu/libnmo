#include "project/nmo_project_plan.h"
#include "project/nmo_asset_plan.h"
#include "project/nmo_scene_authoring.h"
#include "project/nmo_script_authoring.h"

#include <stdlib.h>
#include <string.h>

typedef struct project_scene_record {
    uint32_t handle;
    char *name;
    char *source_path;
    bool startup_active;
    uint32_t active_camera_handle;
    char *active_camera_source_path;
    bool has_background_color;
    float background_color[4];
    bool has_ambient_light;
    float ambient_light[4];
    bool has_fog;
    VXFOG_MODE fog_mode;
    float fog_color[4];
    float fog_start;
    float fog_end;
    float fog_density;
} project_scene_record_t;

typedef struct project_object_record {
    uint32_t handle;
    uint32_t scene_handle;
    uint32_t parent_handle;
    nmo_class_id_t class_id;
    nmo_guid_t type_guid;
    char *name;
    char *source_path;
    uint32_t flags;
    nmo_object_field_edit_t *fields;
    size_t field_count;
    bool has_position;
    float position[3];
    bool has_rotation_euler_deg;
    float rotation_euler_deg[3];
    bool has_scale;
    float scale[3];
    bool has_camera;
    float camera_fov;
    float camera_near;
    float camera_far;
    bool has_camera_target;
    uint32_t camera_target_handle;
    bool has_light;
    float light_diffuse[4];
    float light_range;
    VXLIGHT_TYPE light_type;
    bool has_light_target;
    uint32_t light_target_handle;
    bool has_sound;
    char *sound_file_path;
    char *sound_file_source_path;
    bool has_sound_gain;
    float sound_gain;
    bool has_sound_pan;
    float sound_pan;
    bool has_sound_pitch;
    float sound_pitch;
    bool has_sound_attached_object;
    uint32_t sound_attached_object_handle;
    bool has_sound_position;
    float sound_position[3];
    bool has_sound_direction;
    float sound_direction[3];
    bool has_animation;
    uint32_t animation_target_handle;
    CK_OBJECTANIMATION_FORMAT animation_format;
    bool has_animation_root_position;
    float animation_root_position[3];
    bool has_animation_flags;
    uint32_t animation_flags;
    bool has_animation_length;
    float animation_length;
    nmo_objanim_controller_t *animation_controllers;
    size_t animation_controller_count;
    nmo_objanim_morph_key_t *animation_morph_keys;
    size_t animation_morph_key_count;
} project_object_record_t;

typedef struct project_asset_record {
    uint32_t object_handle;
    uint32_t mesh_of_handle; /* the object whose mesh this one uses, or 0 */
    bool has_primitive_mesh;
    nmo_primitive_mesh_t primitive_mesh;
    bool has_external_mesh;
    char *external_mesh_path;
    char *external_mesh_source_path;
    bool has_material_color;
    float material_color[4];
    bool has_material_diffuse;
    float material_diffuse[4];
    bool has_material_ambient;
    float material_ambient[4];
    bool has_material_specular;
    float material_specular[4];
    bool has_material_emissive;
    float material_emissive[4];
    bool has_material_specular_power;
    float material_specular_power;
    bool has_material_texture;
    char *material_texture_path;
    char *material_texture_source_path;
    bool has_material_texture_slots[4];
    char *material_texture_paths[4];
    char *material_texture_source_paths[4];
    bool material_texture_external;
    bool has_material_texture_format;
    VX_PIXELFORMAT material_texture_format;
    char *shared_material_name;
    bool has_material_render_flags;
    nmo_project_material_render_flags_t material_render_flags;
    nmo_project_material_spec_t *obj_materials;
    size_t obj_material_count;
    size_t obj_material_capacity;
} project_asset_record_t;

typedef struct project_group_record {
    uint32_t handle;
    char *name;
    char *source_path;
    uint32_t *members;
    size_t member_count;
    size_t member_capacity;
} project_group_record_t;

typedef struct project_script_step_record {
    nmo_project_script_step_kind_t kind;
    char *message;
} project_script_step_record_t;

typedef struct project_script_record {
    uint32_t handle;
    uint32_t object_handle;
    char *name;
    bool active;
    project_script_step_record_t *steps;
    size_t step_count;
    size_t step_capacity;
} project_script_record_t;

struct nmo_project_plan {
    char *document_name;
    nmo_project_document_kind_t document_kind;
    project_scene_record_t *scenes;
    size_t scene_count;
    size_t scene_capacity;
    project_object_record_t *objects;
    size_t object_count;
    size_t object_capacity;
    project_asset_record_t *assets;
    size_t asset_count;
    size_t asset_capacity;
    project_script_record_t *scripts;
    size_t script_count;
    size_t script_capacity;
    project_group_record_t *groups;
    size_t group_count;
    size_t group_capacity;
    nmo_project_material_spec_t *shared_materials;
    size_t shared_material_count;
    size_t shared_material_capacity;
    uint32_t next_scene_handle;
    uint32_t next_object_handle;
    uint32_t next_script_handle;
    uint32_t next_group_handle;
};

static char *project_plan_strdup(const char *src)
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

static void project_plan_free_fields(
    nmo_object_field_edit_t *fields,
    size_t field_count)
{
    if (!fields) {
        return;
    }

    for (size_t i = 0; i < field_count; ++i) {
        free((void *)fields[i].field_name);
        free((void *)fields[i].value_str);
    }
    free(fields);
}

static nmo_status_t project_plan_clone_fields(
    const nmo_object_field_edit_t *src_fields,
    size_t field_count,
    nmo_object_field_edit_t **out_fields)
{
    if (!out_fields) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "out_fields is required");
    }
    *out_fields = NULL;

    if (field_count == 0u) {
        NMO_RETURN_OK();
    }
    if (!src_fields) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "field array is required when field_count is non-zero");
    }

    nmo_object_field_edit_t *fields =
        (nmo_object_field_edit_t *)calloc(field_count, sizeof(*fields));
    if (!fields) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project object field edits");
    }

    for (size_t i = 0; i < field_count; ++i) {
        if (!src_fields[i].field_name || !src_fields[i].value_str) {
            project_plan_free_fields(fields, field_count);
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "field edits require field_name and value_str");
        }

        fields[i].field_name = project_plan_strdup(src_fields[i].field_name);
        fields[i].value_str = project_plan_strdup(src_fields[i].value_str);
        if (!fields[i].field_name || !fields[i].value_str) {
            project_plan_free_fields(fields, field_count);
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to clone project object field edit");
        }
    }

    *out_fields = fields;
    NMO_RETURN_OK();
}

static void project_plan_free_animation_controllers(
    nmo_objanim_controller_t *controllers,
    size_t controller_count)
{
    if (!controllers) {
        return;
    }
    for (size_t i = 0u; i < controller_count; ++i) {
        free(controllers[i].data);
    }
    free(controllers);
}

static nmo_status_t project_plan_clone_animation_controllers(
    const nmo_objanim_controller_t *src_controllers,
    size_t controller_count,
    nmo_objanim_controller_t **out_controllers)
{
    if (!out_controllers) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "out_controllers is required");
    }
    *out_controllers = NULL;
    if (controller_count == 0u) {
        if (src_controllers != NULL) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "animation controllers must be NULL when count is zero");
        }
        NMO_RETURN_OK();
    }
    if (!src_controllers || controller_count > SIZE_MAX / sizeof(*src_controllers)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "animation controller array is invalid");
    }

    nmo_objanim_controller_t *controllers =
        (nmo_objanim_controller_t *)calloc(controller_count, sizeof(*controllers));
    if (!controllers) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project animation controllers");
    }
    for (size_t i = 0u; i < controller_count; ++i) {
        const nmo_objanim_controller_t *src = &src_controllers[i];
        if (src->type == 0u || src->key_count == 0u ||
            src->data_size == 0u || src->data == NULL) {
            project_plan_free_animation_controllers(controllers, controller_count);
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "animation controller payload is invalid");
        }
        void *data = malloc(src->data_size);
        if (!data) {
            project_plan_free_animation_controllers(controllers, controller_count);
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate project animation controller data");
        }
        memcpy(data, src->data, src->data_size);
        controllers[i].type = src->type;
        controllers[i].key_count = src->key_count;
        controllers[i].data_size = src->data_size;
        controllers[i].data = data;
    }
    *out_controllers = controllers;
    NMO_RETURN_OK();
}

static void project_plan_free_animation_morph_keys(
    nmo_objanim_morph_key_t *morph_keys,
    size_t morph_key_count)
{
    if (!morph_keys) {
        return;
    }
    for (size_t i = 0u; i < morph_key_count; ++i) {
        free(morph_keys[i].data);
    }
    free(morph_keys);
}

static nmo_status_t project_plan_clone_animation_morph_keys(
    const nmo_objanim_morph_key_t *src_morph_keys,
    size_t morph_key_count,
    nmo_objanim_morph_key_t **out_morph_keys)
{
    if (!out_morph_keys) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "out_morph_keys is required");
    }
    *out_morph_keys = NULL;
    if (morph_key_count == 0u) {
        if (src_morph_keys != NULL) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "animation morph keys must be NULL when count is zero");
        }
        NMO_RETURN_OK();
    }
    if (!src_morph_keys || morph_key_count > SIZE_MAX / sizeof(*src_morph_keys)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "animation morph key array is invalid");
    }

    nmo_objanim_morph_key_t *morph_keys =
        (nmo_objanim_morph_key_t *)calloc(morph_key_count, sizeof(*morph_keys));
    if (!morph_keys) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project animation morph keys");
    }
    for (size_t i = 0u; i < morph_key_count; ++i) {
        const nmo_objanim_morph_key_t *src = &src_morph_keys[i];
        if (src->data_size == 0u || src->data == NULL) {
            project_plan_free_animation_morph_keys(morph_keys, morph_key_count);
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "animation morph key payload is invalid");
        }
        void *data = malloc(src->data_size);
        if (!data) {
            project_plan_free_animation_morph_keys(morph_keys, morph_key_count);
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate project animation morph key data");
        }
        memcpy(data, src->data, src->data_size);
        morph_keys[i].time_step = src->time_step;
        morph_keys[i].data_size = src->data_size;
        morph_keys[i].data = data;
    }
    *out_morph_keys = morph_keys;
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

static nmo_status_t project_plan_append_material_spec(
    nmo_project_material_spec_t **items,
    size_t *count,
    size_t *capacity,
    const nmo_project_material_spec_t *spec);

static void project_plan_free_material_specs(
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
        }
    }
    free(specs);
}

static void project_plan_free_assets(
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
        }
        project_plan_free_material_specs(
            assets[i].obj_materials,
            assets[i].obj_material_count);
    }
    free(assets);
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
    nmo_status_t status = nmo_project_plan_create(&clone);
    if (status != NMO_OK) {
        return status;
    }

    if (plan->document_name) {
        clone->document_name = project_plan_strdup(plan->document_name);
        if (!clone->document_name) {
            nmo_project_plan_destroy(clone);
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to clone document name");
        }
    }
    clone->document_kind = plan->document_kind;
    clone->next_scene_handle = plan->next_scene_handle;
    clone->next_object_handle = plan->next_object_handle;
    clone->next_script_handle = plan->next_script_handle;
    if (plan->scene_count > 0u) {
        clone->scenes = (project_scene_record_t *)calloc(
            plan->scene_count,
            sizeof(*clone->scenes));
        if (!clone->scenes) {
            nmo_project_plan_destroy(clone);
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to clone project scenes");
        }

        clone->scene_capacity = plan->scene_count;
        for (size_t i = 0; i < plan->scene_count; ++i) {
            clone->scenes[i].handle = plan->scenes[i].handle;
            clone->scenes[i].startup_active = plan->scenes[i].startup_active;
            clone->scenes[i].active_camera_handle =
                plan->scenes[i].active_camera_handle;
            clone->scenes[i].has_background_color =
                plan->scenes[i].has_background_color;
            memcpy(clone->scenes[i].background_color,
                   plan->scenes[i].background_color,
                   sizeof(clone->scenes[i].background_color));
            clone->scenes[i].has_ambient_light =
                plan->scenes[i].has_ambient_light;
            memcpy(clone->scenes[i].ambient_light,
                   plan->scenes[i].ambient_light,
                   sizeof(clone->scenes[i].ambient_light));
            clone->scenes[i].has_fog = plan->scenes[i].has_fog;
            clone->scenes[i].fog_mode = plan->scenes[i].fog_mode;
            memcpy(clone->scenes[i].fog_color,
                   plan->scenes[i].fog_color,
                   sizeof(clone->scenes[i].fog_color));
            clone->scenes[i].fog_start = plan->scenes[i].fog_start;
            clone->scenes[i].fog_end = plan->scenes[i].fog_end;
            clone->scenes[i].fog_density = plan->scenes[i].fog_density;
            clone->scene_count++;
            clone->scenes[i].name = project_plan_strdup(plan->scenes[i].name);
            if (plan->scenes[i].name && !clone->scenes[i].name) {
                nmo_project_plan_destroy(clone);
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "failed to clone project scene name");
            }
            clone->scenes[i].source_path =
                project_plan_strdup(plan->scenes[i].source_path);
            if (plan->scenes[i].source_path &&
                !clone->scenes[i].source_path) {
                nmo_project_plan_destroy(clone);
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "failed to clone project scene source path");
            }
            clone->scenes[i].active_camera_source_path =
                project_plan_strdup(plan->scenes[i].active_camera_source_path);
            if (plan->scenes[i].active_camera_source_path &&
                !clone->scenes[i].active_camera_source_path) {
                nmo_project_plan_destroy(clone);
                NMO_RETURN_ERROR(
                    NMO_ERR_NOMEM,
                    NMO_SEVERITY_ERROR,
                    "failed to clone project scene active camera source path");
            }
        }
    }
    if (plan->object_count > 0u) {
        clone->objects = (project_object_record_t *)calloc(
            plan->object_count,
            sizeof(*clone->objects));
        if (!clone->objects) {
            nmo_project_plan_destroy(clone);
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to clone project objects");
        }

        clone->object_capacity = plan->object_count;
        for (size_t i = 0; i < plan->object_count; ++i) {
            clone->objects[i] = plan->objects[i];
            clone->objects[i].name = NULL;
            clone->objects[i].source_path = NULL;
            clone->objects[i].sound_file_path = NULL;
            clone->objects[i].sound_file_source_path = NULL;
            clone->objects[i].fields = NULL;
            clone->objects[i].field_count = 0u;
            clone->objects[i].animation_controllers = NULL;
            clone->objects[i].animation_controller_count = 0u;
            clone->objects[i].animation_morph_keys = NULL;
            clone->objects[i].animation_morph_key_count = 0u;
            clone->object_count++;
            clone->objects[i].name = project_plan_strdup(plan->objects[i].name);
            if (plan->objects[i].name && !clone->objects[i].name) {
                nmo_project_plan_destroy(clone);
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "failed to clone project object name");
            }
            clone->objects[i].source_path =
                project_plan_strdup(plan->objects[i].source_path);
            if (plan->objects[i].source_path &&
                !clone->objects[i].source_path) {
                nmo_project_plan_destroy(clone);
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "failed to clone project object source path");
            }
            clone->objects[i].sound_file_path =
                project_plan_strdup(plan->objects[i].sound_file_path);
            if (plan->objects[i].sound_file_path &&
                !clone->objects[i].sound_file_path) {
                nmo_project_plan_destroy(clone);
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "failed to clone project sound file path");
            }
            clone->objects[i].sound_file_source_path =
                project_plan_strdup(plan->objects[i].sound_file_source_path);
            if (plan->objects[i].sound_file_source_path &&
                !clone->objects[i].sound_file_source_path) {
                nmo_project_plan_destroy(clone);
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "failed to clone project sound source path");
            }
            status = project_plan_clone_fields(
                plan->objects[i].fields,
                plan->objects[i].field_count,
                &clone->objects[i].fields);
            if (status != NMO_OK) {
                nmo_project_plan_destroy(clone);
                return status;
            }
            clone->objects[i].field_count = plan->objects[i].field_count;
            status = project_plan_clone_animation_controllers(
                plan->objects[i].animation_controllers,
                plan->objects[i].animation_controller_count,
                &clone->objects[i].animation_controllers);
            if (status != NMO_OK) {
                nmo_project_plan_destroy(clone);
                return status;
            }
            clone->objects[i].animation_controller_count =
                plan->objects[i].animation_controller_count;
            status = project_plan_clone_animation_morph_keys(
                plan->objects[i].animation_morph_keys,
                plan->objects[i].animation_morph_key_count,
                &clone->objects[i].animation_morph_keys);
            if (status != NMO_OK) {
                nmo_project_plan_destroy(clone);
                return status;
            }
            clone->objects[i].animation_morph_key_count =
                plan->objects[i].animation_morph_key_count;
        }
    }
    if (plan->asset_count > 0u) {
        clone->assets = (project_asset_record_t *)calloc(
            plan->asset_count,
            sizeof(*clone->assets));
        if (!clone->assets) {
            nmo_project_plan_destroy(clone);
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to clone project assets");
        }
        clone->asset_capacity = plan->asset_count;
        for (size_t i = 0u; i < plan->asset_count; ++i) {
            clone->assets[i] = plan->assets[i];
            clone->assets[i].shared_material_name = NULL;
            clone->assets[i].external_mesh_path = NULL;
            clone->assets[i].external_mesh_source_path = NULL;
            clone->assets[i].material_texture_path = NULL;
            clone->assets[i].material_texture_source_path = NULL;
            for (size_t slot = 0u; slot < 4u; ++slot) {
                clone->assets[i].material_texture_paths[slot] = NULL;
                clone->assets[i].material_texture_source_paths[slot] = NULL;
            }
            clone->assets[i].obj_materials = NULL;
            clone->assets[i].obj_material_count = 0u;
            clone->assets[i].obj_material_capacity = 0u;
            clone->asset_count++;
            clone->assets[i].shared_material_name =
                project_plan_strdup(plan->assets[i].shared_material_name);
            if (plan->assets[i].shared_material_name &&
                !clone->assets[i].shared_material_name) {
                nmo_project_plan_destroy(clone);
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "failed to clone project shared material name");
            }
            clone->assets[i].external_mesh_path =
                project_plan_strdup(plan->assets[i].external_mesh_path);
            if (plan->assets[i].external_mesh_path &&
                !clone->assets[i].external_mesh_path) {
                nmo_project_plan_destroy(clone);
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "failed to clone project external mesh path");
            }
            clone->assets[i].external_mesh_source_path =
                project_plan_strdup(plan->assets[i].external_mesh_source_path);
            if (plan->assets[i].external_mesh_source_path &&
                !clone->assets[i].external_mesh_source_path) {
                nmo_project_plan_destroy(clone);
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "failed to clone project external mesh source path");
            }
            clone->assets[i].material_texture_path =
                project_plan_strdup(plan->assets[i].material_texture_path);
            if (plan->assets[i].material_texture_path &&
                !clone->assets[i].material_texture_path) {
                nmo_project_plan_destroy(clone);
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "failed to clone project material texture path");
            }
            clone->assets[i].material_texture_source_path =
                project_plan_strdup(plan->assets[i].material_texture_source_path);
            if (plan->assets[i].material_texture_source_path &&
                !clone->assets[i].material_texture_source_path) {
                nmo_project_plan_destroy(clone);
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "failed to clone project material texture source path");
            }
            for (size_t slot = 0u; slot < 4u; ++slot) {
                clone->assets[i].material_texture_paths[slot] =
                    project_plan_strdup(plan->assets[i].material_texture_paths[slot]);
                if (plan->assets[i].material_texture_paths[slot] &&
                    !clone->assets[i].material_texture_paths[slot]) {
                    nmo_project_plan_destroy(clone);
                    NMO_RETURN_ERROR(
                        NMO_ERR_NOMEM,
                        NMO_SEVERITY_ERROR,
                        "failed to clone project material texture slot path");
                }
                clone->assets[i].material_texture_source_paths[slot] =
                    project_plan_strdup(
                        plan->assets[i].material_texture_source_paths[slot]);
                if (plan->assets[i].material_texture_source_paths[slot] &&
                    !clone->assets[i].material_texture_source_paths[slot]) {
                    nmo_project_plan_destroy(clone);
                    NMO_RETURN_ERROR(
                        NMO_ERR_NOMEM,
                        NMO_SEVERITY_ERROR,
                        "failed to clone project material texture slot source path");
                }
            }
            if (plan->assets[i].obj_material_count > 0u) {
                clone->assets[i].obj_materials =
                    (nmo_project_material_spec_t *)calloc(
                        plan->assets[i].obj_material_count,
                        sizeof(*clone->assets[i].obj_materials));
                if (!clone->assets[i].obj_materials) {
                    nmo_project_plan_destroy(clone);
                    NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                     "failed to clone project OBJ materials");
                }
                clone->assets[i].obj_material_capacity =
                    plan->assets[i].obj_material_count;
                for (size_t j = 0u; j < plan->assets[i].obj_material_count; ++j) {
                    const nmo_project_material_spec_t *src =
                        &plan->assets[i].obj_materials[j];
                    nmo_project_material_spec_t *dst =
                        &clone->assets[i].obj_materials[j];
                    *dst = *src;
                    dst->obj_material_name = NULL;
                    dst->texture_path = NULL;
                    dst->source_path = NULL;
                    dst->texture_source_path = NULL;
                    for (size_t slot = 0u; slot < 4u; ++slot) {
                        dst->texture_paths[slot] = NULL;
                        dst->texture_source_paths[slot] = NULL;
                    }
                    clone->assets[i].obj_material_count++;
                    dst->obj_material_name =
                        project_plan_strdup(src->obj_material_name);
                    if (src->obj_material_name && !dst->obj_material_name) {
                        nmo_project_plan_destroy(clone);
                        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                         "failed to clone project OBJ material name");
                    }
                    dst->texture_path = project_plan_strdup(src->texture_path);
                    if (src->texture_path && !dst->texture_path) {
                        nmo_project_plan_destroy(clone);
                        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                         "failed to clone project OBJ material texture path");
                    }
                    dst->source_path = project_plan_strdup(src->source_path);
                    if (src->source_path && !dst->source_path) {
                        nmo_project_plan_destroy(clone);
                        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                         "failed to clone project OBJ material source path");
                    }
                    dst->texture_source_path =
                        project_plan_strdup(src->texture_source_path);
                    if (src->texture_source_path && !dst->texture_source_path) {
                        nmo_project_plan_destroy(clone);
                        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                         "failed to clone project OBJ material texture source path");
                    }
                    for (size_t slot = 0u; slot < 4u; ++slot) {
                        dst->texture_paths[slot] =
                            project_plan_strdup(src->texture_paths[slot]);
                        if (src->texture_paths[slot] &&
                            !dst->texture_paths[slot]) {
                            nmo_project_plan_destroy(clone);
                            NMO_RETURN_ERROR(
                                NMO_ERR_NOMEM,
                                NMO_SEVERITY_ERROR,
                                "failed to clone project OBJ material texture slot path");
                        }
                        dst->texture_source_paths[slot] =
                            project_plan_strdup(src->texture_source_paths[slot]);
                        if (src->texture_source_paths[slot] &&
                            !dst->texture_source_paths[slot]) {
                            nmo_project_plan_destroy(clone);
                            NMO_RETURN_ERROR(
                                NMO_ERR_NOMEM,
                                NMO_SEVERITY_ERROR,
                                "failed to clone project OBJ material texture slot source path");
                        }
                    }
                }
            }
        }
    }
    if (plan->script_count > 0u) {
        clone->scripts = (project_script_record_t *)calloc(
            plan->script_count,
            sizeof(*clone->scripts));
        if (!clone->scripts) {
            nmo_project_plan_destroy(clone);
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to clone project scripts");
        }
        clone->script_capacity = plan->script_count;
        for (size_t i = 0u; i < plan->script_count; ++i) {
            const project_script_record_t *src = &plan->scripts[i];
            project_script_record_t *dst = &clone->scripts[i];
            clone->script_count++;
            dst->handle = src->handle;
            dst->object_handle = src->object_handle;
            dst->active = src->active;
            dst->name = project_plan_strdup(src->name);
            if (src->name && !dst->name) {
                nmo_project_plan_destroy(clone);
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "failed to clone project script name");
            }
            if (src->step_count > 0u) {
                dst->steps = (project_script_step_record_t *)calloc(
                    src->step_count,
                    sizeof(*dst->steps));
                if (!dst->steps) {
                    nmo_project_plan_destroy(clone);
                    NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                     "failed to clone project script steps");
                }
                dst->step_capacity = src->step_count;
                for (size_t j = 0u; j < src->step_count; ++j) {
                    dst->step_count++;
                    dst->steps[j].kind = src->steps[j].kind;
                    dst->steps[j].message =
                        project_plan_strdup(src->steps[j].message);
                    if (src->steps[j].message && !dst->steps[j].message) {
                        nmo_project_plan_destroy(clone);
                        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                         "failed to clone project script step");
                    }
                }
            }
        }
    }
    for (size_t i = 0u; i < plan->shared_material_count; ++i) {
        status = project_plan_append_material_spec(
            &clone->shared_materials,
            &clone->shared_material_count,
            &clone->shared_material_capacity,
            &plan->shared_materials[i]);
        if (status != NMO_OK) {
            nmo_project_plan_destroy(clone);
            return status;
        }
    }
    clone->next_group_handle = plan->next_group_handle;
    if (plan->group_count > 0u) {
        clone->groups = (project_group_record_t *)calloc(
            plan->group_count,
            sizeof(*clone->groups));
        if (!clone->groups) {
            nmo_project_plan_destroy(clone);
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to clone project groups");
        }
        clone->group_capacity = plan->group_count;
        for (size_t i = 0u; i < plan->group_count; ++i) {
            const project_group_record_t *src = &plan->groups[i];
            project_group_record_t *dst = &clone->groups[i];
            clone->group_count++;
            dst->handle = src->handle;
            dst->name = project_plan_strdup(src->name);
            if (src->name && !dst->name) {
                nmo_project_plan_destroy(clone);
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "failed to clone project group name");
            }
            dst->source_path = project_plan_strdup(src->source_path);
            if (src->source_path && !dst->source_path) {
                nmo_project_plan_destroy(clone);
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "failed to clone project group name");
            }
            if (src->member_count > 0u) {
                if (src->member_count > SIZE_MAX / sizeof(*dst->members)) {
                    nmo_project_plan_destroy(clone);
                    NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                     "project group member count overflow");
                }
                dst->members = (uint32_t *)malloc(
                    src->member_count * sizeof(*dst->members));
                if (!dst->members) {
                    nmo_project_plan_destroy(clone);
                    NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                     "failed to clone project group members");
                }
                memcpy(dst->members,
                       src->members,
                       src->member_count * sizeof(*dst->members));
                dst->member_count = src->member_count;
                dst->member_capacity = src->member_count;
            }
        }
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

    char *copy = project_plan_strdup(name);
    if (name && !copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate document name");
    }

    free(plan->document_name);
    plan->document_name = copy;
    NMO_RETURN_OK();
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

    out_scene->handle = plan->scenes[index].handle;
    out_scene->name = plan->scenes[index].name;
    out_scene->source_path = plan->scenes[index].source_path;
    out_scene->startup_active = plan->scenes[index].startup_active;
    out_scene->active_camera_handle = plan->scenes[index].active_camera_handle;
    out_scene->active_camera_source_path =
        plan->scenes[index].active_camera_source_path;
    out_scene->has_background_color = plan->scenes[index].has_background_color;
    memcpy(out_scene->background_color,
           plan->scenes[index].background_color,
           sizeof(out_scene->background_color));
    out_scene->has_ambient_light = plan->scenes[index].has_ambient_light;
    memcpy(out_scene->ambient_light,
           plan->scenes[index].ambient_light,
           sizeof(out_scene->ambient_light));
    out_scene->has_fog = plan->scenes[index].has_fog;
    out_scene->fog_mode = plan->scenes[index].fog_mode;
    memcpy(out_scene->fog_color,
           plan->scenes[index].fog_color,
           sizeof(out_scene->fog_color));
    out_scene->fog_start = plan->scenes[index].fog_start;
    out_scene->fog_end = plan->scenes[index].fog_end;
    out_scene->fog_density = plan->scenes[index].fog_density;
    NMO_RETURN_OK();
}

size_t nmo_project_plan_object_count(const nmo_project_plan_t *plan)
{
    return plan ? plan->object_count : 0u;
}

nmo_status_t nmo_project_plan_get_object(
    const nmo_project_plan_t *plan,
    size_t index,
    nmo_project_object_desc_t *out_object)
{
    if (!plan || !out_object) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and out_object are required");
    }
    if (index >= plan->object_count) {
        NMO_RETURN_ERROR(NMO_ERR_OUT_OF_BOUNDS, NMO_SEVERITY_ERROR,
                         "object index out of bounds");
    }

    out_object->handle = plan->objects[index].handle;
    out_object->scene_handle = plan->objects[index].scene_handle;
    out_object->parent_handle = plan->objects[index].parent_handle;
    out_object->class_id = plan->objects[index].class_id;
    out_object->type_guid = plan->objects[index].type_guid;
    out_object->name = plan->objects[index].name;
    out_object->source_path = plan->objects[index].source_path;
    out_object->flags = plan->objects[index].flags;
    out_object->fields = plan->objects[index].fields;
    out_object->field_count = plan->objects[index].field_count;
    out_object->has_position = plan->objects[index].has_position;
    memcpy(out_object->position,
           plan->objects[index].position,
           sizeof(out_object->position));
    out_object->has_rotation_euler_deg =
        plan->objects[index].has_rotation_euler_deg;
    memcpy(out_object->rotation_euler_deg,
           plan->objects[index].rotation_euler_deg,
           sizeof(out_object->rotation_euler_deg));
    out_object->has_scale = plan->objects[index].has_scale;
    memcpy(out_object->scale,
           plan->objects[index].scale,
           sizeof(out_object->scale));
    out_object->has_camera = plan->objects[index].has_camera;
    out_object->camera_fov = plan->objects[index].camera_fov;
    out_object->camera_near = plan->objects[index].camera_near;
    out_object->camera_far = plan->objects[index].camera_far;
    out_object->has_camera_target = plan->objects[index].has_camera_target;
    out_object->camera_target_handle =
        plan->objects[index].camera_target_handle;
    out_object->has_light = plan->objects[index].has_light;
    memcpy(out_object->light_diffuse,
           plan->objects[index].light_diffuse,
           sizeof(out_object->light_diffuse));
    out_object->light_range = plan->objects[index].light_range;
    out_object->light_type = plan->objects[index].light_type;
    out_object->has_light_target = plan->objects[index].has_light_target;
    out_object->light_target_handle = plan->objects[index].light_target_handle;
    out_object->has_sound = plan->objects[index].has_sound;
    out_object->sound_file_path = plan->objects[index].sound_file_path;
    out_object->sound_file_source_path =
        plan->objects[index].sound_file_source_path;
    out_object->has_sound_gain = plan->objects[index].has_sound_gain;
    out_object->sound_gain = plan->objects[index].sound_gain;
    out_object->has_sound_pan = plan->objects[index].has_sound_pan;
    out_object->sound_pan = plan->objects[index].sound_pan;
    out_object->has_sound_pitch = plan->objects[index].has_sound_pitch;
    out_object->sound_pitch = plan->objects[index].sound_pitch;
    out_object->has_sound_attached_object =
        plan->objects[index].has_sound_attached_object;
    out_object->sound_attached_object_handle =
        plan->objects[index].sound_attached_object_handle;
    out_object->has_sound_position = plan->objects[index].has_sound_position;
    memcpy(out_object->sound_position,
           plan->objects[index].sound_position,
           sizeof(out_object->sound_position));
    out_object->has_sound_direction = plan->objects[index].has_sound_direction;
    memcpy(out_object->sound_direction,
           plan->objects[index].sound_direction,
           sizeof(out_object->sound_direction));
    out_object->has_animation = plan->objects[index].has_animation;
    out_object->animation_target_handle =
        plan->objects[index].animation_target_handle;
    out_object->animation_format = plan->objects[index].animation_format;
    out_object->has_animation_root_position =
        plan->objects[index].has_animation_root_position;
    memcpy(out_object->animation_root_position,
           plan->objects[index].animation_root_position,
           sizeof(out_object->animation_root_position));
    out_object->has_animation_flags =
        plan->objects[index].has_animation_flags;
    out_object->animation_flags = plan->objects[index].animation_flags;
    out_object->has_animation_length =
        plan->objects[index].has_animation_length;
    out_object->animation_length = plan->objects[index].animation_length;
    out_object->animation_controller_count =
        plan->objects[index].animation_controller_count;
    out_object->animation_controllers =
        plan->objects[index].animation_controllers;
    out_object->animation_morph_key_count =
        plan->objects[index].animation_morph_key_count;
    out_object->animation_morph_keys =
        plan->objects[index].animation_morph_keys;
    NMO_RETURN_OK();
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

    if (plan->scene_count == plan->scene_capacity) {
        size_t new_capacity = plan->scene_capacity ? plan->scene_capacity * 2u : 4u;
        project_scene_record_t *new_scenes =
            (project_scene_record_t *)realloc(
                plan->scenes,
                new_capacity * sizeof(*new_scenes));
        if (!new_scenes) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate project scene");
        }
        memset(new_scenes + plan->scene_capacity,
               0,
               (new_capacity - plan->scene_capacity) * sizeof(*new_scenes));
        plan->scenes = new_scenes;
        plan->scene_capacity = new_capacity;
    }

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

    char *source_copy = NULL;
    if (source_path) {
        source_copy = project_plan_strdup(source_path);
        if (!source_copy) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate project scene source path");
        }
    }
    for (size_t i = 0u; i < plan->scene_count; ++i) {
        if (plan->scenes[i].handle == scene_handle) {
            free(plan->scenes[i].source_path);
            plan->scenes[i].source_path = source_copy;
            NMO_RETURN_OK();
        }
    }

    free(source_copy);
    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "scene handle not found");
}

static project_group_record_t *project_plan_find_group(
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

    if (plan->group_count == plan->group_capacity) {
        size_t new_capacity = plan->group_capacity ? plan->group_capacity * 2u : 8u;
        project_group_record_t *new_groups =
            (project_group_record_t *)realloc(
                plan->groups,
                new_capacity * sizeof(*new_groups));
        if (!new_groups) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate project group");
        }
        memset(new_groups + plan->group_capacity,
               0,
               (new_capacity - plan->group_capacity) * sizeof(*new_groups));
        plan->groups = new_groups;
        plan->group_capacity = new_capacity;
    }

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

    if (group->member_count == group->member_capacity) {
        size_t new_capacity = group->member_capacity ? group->member_capacity * 2u : 8u;
        uint32_t *new_members = (uint32_t *)realloc(
            group->members,
            new_capacity * sizeof(*new_members));
        if (!new_members) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate project group member");
        }
        group->members = new_members;
        group->member_capacity = new_capacity;
    }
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

    char *source_copy = NULL;
    if (source_path) {
        source_copy = project_plan_strdup(source_path);
        if (!source_copy) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate project group source path");
        }
    }
    free(group->source_path);
    group->source_path = source_copy;
    NMO_RETURN_OK();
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

nmo_status_t nmo_project_plan_set_scene_active_camera_source_path(
    nmo_project_plan_t *plan,
    uint32_t scene_handle,
    const char *source_path)
{
    if (!plan || scene_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and scene handle are required");
    }

    char *source_copy = NULL;
    if (source_path) {
        source_copy = project_plan_strdup(source_path);
        if (!source_copy) {
            NMO_RETURN_ERROR(
                NMO_ERR_NOMEM,
                NMO_SEVERITY_ERROR,
                "failed to allocate project scene active camera source path");
        }
    }
    for (size_t i = 0u; i < plan->scene_count; ++i) {
        if (plan->scenes[i].handle == scene_handle) {
            free(plan->scenes[i].active_camera_source_path);
            plan->scenes[i].active_camera_source_path = source_copy;
            NMO_RETURN_OK();
        }
    }

    free(source_copy);
    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "scene handle not found");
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
    for (size_t i = 0u; i < plan->scene_count; ++i) {
        if (plan->scenes[i].handle == scene_handle) {
            plan->scenes[i].startup_active = startup_active;
            NMO_RETURN_OK();
        }
    }
    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "scene handle not found");
}

static bool project_plan_has_object_handle(
    const nmo_project_plan_t *plan,
    uint32_t object_handle)
{
    if (!plan || object_handle == 0u) {
        return false;
    }
    for (size_t i = 0; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            return true;
        }
    }
    return false;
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
    for (size_t i = 0u; i < plan->scene_count; ++i) {
        if (plan->scenes[i].handle == scene_handle) {
            plan->scenes[i].active_camera_handle = camera_handle;
            NMO_RETURN_OK();
        }
    }
    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "scene handle not found");
}

static project_scene_record_t *project_plan_find_scene(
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

static nmo_status_t project_plan_find_or_add_asset(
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

    for (size_t i = 0; i < plan->asset_count; ++i) {
        if (plan->assets[i].object_handle == object_handle) {
            *out_asset = &plan->assets[i];
            NMO_RETURN_OK();
        }
    }

    if (plan->asset_count == plan->asset_capacity) {
        size_t new_capacity = plan->asset_capacity ? plan->asset_capacity * 2u : 4u;
        project_asset_record_t *new_assets =
            (project_asset_record_t *)realloc(
                plan->assets,
                new_capacity * sizeof(*new_assets));
        if (!new_assets) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate project asset");
        }
        memset(new_assets + plan->asset_capacity,
               0,
               (new_capacity - plan->asset_capacity) * sizeof(*new_assets));
        plan->assets = new_assets;
        plan->asset_capacity = new_capacity;
    }

    project_asset_record_t *asset = &plan->assets[plan->asset_count++];
    memset(asset, 0, sizeof(*asset));
    asset->object_handle = object_handle;
    *out_asset = asset;
    NMO_RETURN_OK();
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

    if (plan->script_count == plan->script_capacity) {
        size_t new_capacity = plan->script_capacity ? plan->script_capacity * 2u : 4u;
        project_script_record_t *new_scripts =
            (project_script_record_t *)realloc(
                plan->scripts,
                new_capacity * sizeof(*new_scripts));
        if (!new_scripts) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate project script");
        }
        memset(new_scripts + plan->script_capacity,
               0,
               (new_capacity - plan->script_capacity) * sizeof(*new_scripts));
        plan->scripts = new_scripts;
        plan->script_capacity = new_capacity;
    }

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

    if (script->step_count == script->step_capacity) {
        size_t new_capacity = script->step_capacity ? script->step_capacity * 2u : 4u;
        project_script_step_record_t *new_steps =
            (project_script_step_record_t *)realloc(
                script->steps,
                new_capacity * sizeof(*new_steps));
        if (!new_steps) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate project script step");
        }
        memset(new_steps + script->step_capacity,
               0,
               (new_capacity - script->step_capacity) * sizeof(*new_steps));
        script->steps = new_steps;
        script->step_capacity = new_capacity;
    }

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

nmo_status_t nmo_project_plan_script_add_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan,
        script_handle,
        NMO_PROJECT_SCRIPT_STEP_DEBUG_OUTPUT,
        message);
}

nmo_status_t nmo_project_plan_script_add_on_start_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan,
        script_handle,
        NMO_PROJECT_SCRIPT_STEP_ON_START_DEBUG_OUTPUT,
        message);
}

nmo_status_t nmo_project_plan_script_add_scene_on_start_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan,
        script_handle,
        NMO_PROJECT_SCRIPT_STEP_SCENE_ON_START_DEBUG_OUTPUT,
        message);
}

nmo_status_t nmo_project_plan_script_add_timer_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan,
        script_handle,
        NMO_PROJECT_SCRIPT_STEP_TIMER_DEBUG_OUTPUT,
        message);
}

nmo_status_t nmo_project_plan_script_add_input_key_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan,
        script_handle,
        NMO_PROJECT_SCRIPT_STEP_INPUT_KEY_DEBUG_OUTPUT,
        message);
}

nmo_status_t nmo_project_plan_script_add_object_trigger_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan,
        script_handle,
        NMO_PROJECT_SCRIPT_STEP_OBJECT_TRIGGER_DEBUG_OUTPUT,
        message);
}

nmo_status_t nmo_project_plan_script_add_scene_start_then_timer_debug_output(
    nmo_project_plan_t *plan,
    uint32_t script_handle,
    const char *message)
{
    return project_plan_script_add_step(
        plan,
        script_handle,
        NMO_PROJECT_SCRIPT_STEP_SCENE_START_THEN_TIMER_DEBUG_OUTPUT,
        message);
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

nmo_status_t nmo_project_plan_set_material_ambient(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float r,
    float g,
    float b,
    float a)
{
    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));
    asset->has_material_ambient = true;
    asset->material_ambient[0] = r;
    asset->material_ambient[1] = g;
    asset->material_ambient[2] = b;
    asset->material_ambient[3] = a;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_material_specular(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float r,
    float g,
    float b,
    float a)
{
    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));
    asset->has_material_specular = true;
    asset->material_specular[0] = r;
    asset->material_specular[1] = g;
    asset->material_specular[2] = b;
    asset->material_specular[3] = a;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_material_emissive(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float r,
    float g,
    float b,
    float a)
{
    project_asset_record_t *asset = NULL;
    NMO_RETURN_IF_ERROR(project_plan_find_or_add_asset(plan, object_handle, &asset));
    asset->has_material_emissive = true;
    asset->material_emissive[0] = r;
    asset->material_emissive[1] = g;
    asset->material_emissive[2] = b;
    asset->material_emissive[3] = a;
    NMO_RETURN_OK();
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

    char *path_copy = project_plan_strdup(path);
    if (!path_copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate external mesh path");
    }

    project_asset_record_t *asset = NULL;
    nmo_status_t status = project_plan_find_or_add_asset(plan, object_handle, &asset);
    if (status != NMO_OK) {
        free(path_copy);
        return status;
    }

    free(asset->external_mesh_path);
    asset->external_mesh_path = path_copy;
    asset->has_external_mesh = true;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_external_mesh_source_path(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const char *source_path)
{
    char *source_copy = NULL;
    if (source_path) {
        source_copy = project_plan_strdup(source_path);
        if (!source_copy) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate external mesh source path");
        }
    }

    project_asset_record_t *asset = NULL;
    nmo_status_t status = project_plan_find_or_add_asset(plan, object_handle, &asset);
    if (status != NMO_OK) {
        free(source_copy);
        return status;
    }

    free(asset->external_mesh_source_path);
    asset->external_mesh_source_path = source_copy;
    NMO_RETURN_OK();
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

    char *path_copy = project_plan_strdup(path);
    char *alias_copy = slot == 0u ? project_plan_strdup(path) : NULL;
    if (!path_copy || (slot == 0u && !alias_copy)) {
        free(path_copy);
        free(alias_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate material texture path");
    }

    project_asset_record_t *asset = NULL;
    nmo_status_t status = project_plan_find_or_add_asset(plan, object_handle, &asset);
    if (status != NMO_OK) {
        free(path_copy);
        free(alias_copy);
        return status;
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
    char *name_copy = project_plan_strdup(material_name);
    if (!name_copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate shared material name");
    }
    project_asset_record_t *asset = NULL;
    nmo_status_t status = project_plan_find_or_add_asset(plan, object_handle, &asset);
    if (status != NMO_OK) {
        free(name_copy);
        return status;
    }
    free(asset->shared_material_name);
    asset->shared_material_name = name_copy;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_material_texture_source_path(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const char *source_path)
{
    return nmo_project_plan_set_material_texture_slot_source_path(
        plan,
        object_handle,
        0u,
        source_path);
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

    project_asset_record_t *asset = NULL;
    nmo_status_t status = project_plan_find_or_add_asset(plan, object_handle, &asset);
    if (status != NMO_OK) {
        free(source_copy);
        free(alias_copy);
        return status;
    }

    free(asset->material_texture_source_paths[slot]);
    asset->material_texture_source_paths[slot] = source_copy;
    if (slot == 0u) {
        free(asset->material_texture_source_path);
        asset->material_texture_source_path = alias_copy;
    }
    NMO_RETURN_OK();
}

static const project_asset_record_t *project_plan_find_asset_const(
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

/* Copy a checked material spec, with its strings, to the end of an array. */
static nmo_status_t project_plan_append_material_spec(
    nmo_project_material_spec_t **items,
    size_t *count,
    size_t *capacity,
    const nmo_project_material_spec_t *spec)
{
    if (*count == *capacity) {
        size_t new_capacity =
            *capacity ? *capacity * 2u : 4u;
        nmo_project_material_spec_t *new_materials =
            (nmo_project_material_spec_t *)realloc(
                *items,
                new_capacity * sizeof(*new_materials));
        if (!new_materials) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate project OBJ material");
        }
        memset(new_materials + *capacity,
               0,
               (new_capacity - *capacity) * sizeof(*new_materials));
        *items = new_materials;
        *capacity = new_capacity;
    }

    char *name_copy = project_plan_strdup(spec->obj_material_name);
    if (!name_copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project OBJ material name");
    }
    char *texture_copy = NULL;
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
    if (has_slots[0]) {
        texture_copy = project_plan_strdup(slot_paths[0]);
        if (!texture_copy) {
            free(name_copy);
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate project OBJ material texture path");
        }
    }
    char *texture_slot_copies[4] = {0};
    for (size_t slot = 0u; slot < 4u; ++slot) {
        if (!has_slots[slot]) {
            continue;
        }
        texture_slot_copies[slot] = project_plan_strdup(slot_paths[slot]);
        if (!texture_slot_copies[slot]) {
            free(name_copy);
            free(texture_copy);
            for (size_t cleanup = 0u; cleanup < slot; ++cleanup) {
                free(texture_slot_copies[cleanup]);
            }
            NMO_RETURN_ERROR(
                NMO_ERR_NOMEM,
                NMO_SEVERITY_ERROR,
                "failed to allocate project OBJ material texture slot path");
        }
    }
    char *source_copy = project_plan_strdup(spec->source_path);
    if (spec->source_path && !source_copy) {
        free(name_copy);
        free(texture_copy);
        for (size_t slot = 0u; slot < 4u; ++slot) {
            free(texture_slot_copies[slot]);
        }
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project OBJ material source path");
    }
    char *texture_source_copy = project_plan_strdup(spec->texture_source_path);
    if (spec->texture_source_path && !texture_source_copy) {
        free(name_copy);
        free(texture_copy);
        for (size_t slot = 0u; slot < 4u; ++slot) {
            free(texture_slot_copies[slot]);
        }
        free(source_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project OBJ material texture source path");
    }
    char *texture_source_slot_copies[4] = {0};
    for (size_t slot = 0u; slot < 4u; ++slot) {
        texture_source_slot_copies[slot] =
            project_plan_strdup(spec->texture_source_paths[slot]);
        if (spec->texture_source_paths[slot] &&
            !texture_source_slot_copies[slot]) {
            free(name_copy);
            free(texture_copy);
            free(source_copy);
            free(texture_source_copy);
            for (size_t cleanup = 0u; cleanup < 4u; ++cleanup) {
                free(texture_slot_copies[cleanup]);
                free(texture_source_slot_copies[cleanup]);
            }
            NMO_RETURN_ERROR(
                NMO_ERR_NOMEM,
                NMO_SEVERITY_ERROR,
                "failed to allocate project OBJ material texture slot source path");
        }
    }

    nmo_project_material_spec_t *dst =
        &(*items)[(*count)++];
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

nmo_status_t nmo_project_plan_set_shared_material_texture(
    nmo_project_plan_t *plan,
    size_t index,
    const char *path)
{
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
    char *alias_copy = project_plan_strdup(path);
    if (!path_copy || !alias_copy) {
        free(path_copy);
        free(alias_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate shared material texture path");
    }
    free((void *)spec->texture_paths[0]);
    free((void *)spec->texture_path);
    spec->texture_paths[0] = path_copy;
    spec->texture_path = alias_copy;
    spec->has_texture_slots[0] = true;
    spec->has_texture = true;
    NMO_RETURN_OK();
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
        plan,
        object_handle,
        index,
        0u,
        path);
}

nmo_status_t nmo_project_plan_set_obj_material_texture_slot(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    size_t index,
    uint32_t slot,
    const char *path)
{
    return project_plan_set_obj_material_texture_slot(
        plan,
        object_handle,
        index,
        slot,
        path);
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

    char *source_copy = project_plan_strdup(source_path);
    if (source_path && !source_copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate OBJ material source path");
    }
    char *texture_source_copy = project_plan_strdup(texture_source_path);
    char *texture_slot_source_copy = project_plan_strdup(texture_source_path);
    if (texture_source_path && (!texture_source_copy || !texture_slot_source_copy)) {
        free(source_copy);
        free(texture_source_copy);
        free(texture_slot_source_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate OBJ material texture source path");
    }
    free((void *)asset->obj_materials[index].source_path);
    free((void *)asset->obj_materials[index].texture_source_path);
    free((void *)asset->obj_materials[index].texture_source_paths[0]);
    asset->obj_materials[index].source_path = source_copy;
    asset->obj_materials[index].texture_source_path = texture_source_copy;
    asset->obj_materials[index].texture_source_paths[0] = texture_slot_source_copy;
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
    memcpy(out_asset->material_color, asset->material_color, sizeof(out_asset->material_color));
    out_asset->has_material_diffuse = asset->has_material_diffuse;
    memcpy(out_asset->material_diffuse,
           asset->material_diffuse,
           sizeof(out_asset->material_diffuse));
    out_asset->has_material_ambient = asset->has_material_ambient;
    memcpy(out_asset->material_ambient,
           asset->material_ambient,
           sizeof(out_asset->material_ambient));
    out_asset->has_material_specular = asset->has_material_specular;
    memcpy(out_asset->material_specular,
           asset->material_specular,
           sizeof(out_asset->material_specular));
    out_asset->has_material_emissive = asset->has_material_emissive;
    memcpy(out_asset->material_emissive,
           asset->material_emissive,
           sizeof(out_asset->material_emissive));
    out_asset->has_material_specular_power =
        asset->has_material_specular_power;
    out_asset->material_specular_power = asset->material_specular_power;
    out_asset->has_material_texture = asset->has_material_texture;
    out_asset->material_texture_path = asset->material_texture_path;
    out_asset->material_texture_source_path = asset->material_texture_source_path;
    memcpy(out_asset->has_material_texture_slots,
           asset->has_material_texture_slots,
           sizeof(out_asset->has_material_texture_slots));
    memcpy((void *)out_asset->material_texture_paths,
           asset->material_texture_paths,
           sizeof(out_asset->material_texture_paths));
    memcpy((void *)out_asset->material_texture_source_paths,
           asset->material_texture_source_paths,
           sizeof(out_asset->material_texture_source_paths));
    out_asset->material_texture_external = asset->material_texture_external;
    out_asset->has_material_texture_format = asset->has_material_texture_format;
    out_asset->material_texture_format = asset->material_texture_format;
    out_asset->shared_material_name = asset->shared_material_name;
    out_asset->has_material_render_flags = asset->has_material_render_flags;
    out_asset->material_render_flags = asset->material_render_flags;
    NMO_RETURN_OK();
}

const char *nmo_project_plan_scene_name(
    const nmo_project_plan_t *plan,
    uint32_t scene_handle)
{
    if (!plan || scene_handle == 0u) {
        return NULL;
    }

    for (size_t i = 0; i < plan->scene_count; ++i) {
        if (plan->scenes[i].handle == scene_handle) {
            return plan->scenes[i].name;
        }
    }

    return NULL;
}

nmo_status_t nmo_project_plan_add_object(
    nmo_project_plan_t *plan,
    const nmo_project_object_spec_t *spec,
    uint32_t *out_object_handle)
{
    if (!plan || !spec || !spec->name || spec->name[0] == '\0' ||
        spec->class_id == 0u || spec->class_id == NMO_CLASS_ID_INVALID) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan, object class, and non-empty object name are required");
    }

    if (plan->object_count == plan->object_capacity) {
        size_t new_capacity = plan->object_capacity ? plan->object_capacity * 2u : 4u;
        project_object_record_t *new_objects =
            (project_object_record_t *)realloc(
                plan->objects,
                new_capacity * sizeof(*new_objects));
        if (!new_objects) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate project object");
        }
        memset(new_objects + plan->object_capacity,
               0,
               (new_capacity - plan->object_capacity) * sizeof(*new_objects));
        plan->objects = new_objects;
        plan->object_capacity = new_capacity;
    }

    char *name_copy = project_plan_strdup(spec->name);
    if (!name_copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project object name");
    }

    nmo_object_field_edit_t *fields_copy = NULL;
    nmo_status_t status = project_plan_clone_fields(
        spec->fields,
        spec->field_count,
        &fields_copy);
    if (status != NMO_OK) {
        free(name_copy);
        return status;
    }
    nmo_objanim_controller_t *controllers_copy = NULL;
    status = project_plan_clone_animation_controllers(
        spec->animation_controllers,
        spec->animation_controller_count,
        &controllers_copy);
    if (status != NMO_OK) {
        project_plan_free_fields(fields_copy, spec->field_count);
        free(name_copy);
        return status;
    }
    nmo_objanim_morph_key_t *morph_keys_copy = NULL;
    status = project_plan_clone_animation_morph_keys(
        spec->animation_morph_keys,
        spec->animation_morph_key_count,
        &morph_keys_copy);
    if (status != NMO_OK) {
        project_plan_free_animation_controllers(
            controllers_copy,
            spec->animation_controller_count);
        project_plan_free_fields(fields_copy, spec->field_count);
        free(name_copy);
        return status;
    }
    char *sound_file_copy = project_plan_strdup(spec->sound_file_path);
    if (spec->sound_file_path && !sound_file_copy) {
        project_plan_free_animation_morph_keys(
            morph_keys_copy,
            spec->animation_morph_key_count);
        project_plan_free_animation_controllers(
            controllers_copy,
            spec->animation_controller_count);
        project_plan_free_fields(fields_copy, spec->field_count);
        free(name_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project sound file path");
    }
    char *sound_source_copy =
        project_plan_strdup(spec->sound_file_source_path);
    if (spec->sound_file_source_path && !sound_source_copy) {
        project_plan_free_animation_morph_keys(
            morph_keys_copy,
            spec->animation_morph_key_count);
        project_plan_free_animation_controllers(
            controllers_copy,
            spec->animation_controller_count);
        free(sound_file_copy);
        project_plan_free_fields(fields_copy, spec->field_count);
        free(name_copy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project sound source path");
    }

    uint32_t handle = plan->next_object_handle++;
    project_object_record_t *object = &plan->objects[plan->object_count++];
    object->handle = handle;
    object->scene_handle = spec->scene_handle;
    object->parent_handle = spec->parent_handle;
    object->class_id = spec->class_id;
    object->type_guid = spec->type_guid;
    object->name = name_copy;
    object->flags = spec->flags;
    object->fields = fields_copy;
    object->field_count = spec->field_count;
    object->sound_file_path = sound_file_copy;
    object->sound_file_source_path = sound_source_copy;
    object->has_position = spec->has_position;
    memcpy(object->position, spec->position, sizeof(object->position));
    object->has_rotation_euler_deg = spec->has_rotation_euler_deg;
    memcpy(object->rotation_euler_deg,
           spec->rotation_euler_deg,
           sizeof(object->rotation_euler_deg));
    object->has_scale = spec->has_scale;
    memcpy(object->scale, spec->scale, sizeof(object->scale));
    object->has_camera = spec->has_camera;
    object->camera_fov = spec->camera_fov;
    object->camera_near = spec->camera_near;
    object->camera_far = spec->camera_far;
    object->has_camera_target = spec->has_camera_target;
    object->camera_target_handle = spec->camera_target_handle;
    object->has_light = spec->has_light;
    memcpy(object->light_diffuse,
           spec->light_diffuse,
           sizeof(object->light_diffuse));
    object->light_range = spec->light_range;
    object->light_type = spec->light_type;
    object->has_light_target = spec->has_light_target;
    object->light_target_handle = spec->light_target_handle;
    object->has_sound = spec->has_sound;
    object->has_sound_gain = spec->has_sound_gain;
    object->sound_gain = spec->sound_gain;
    object->has_sound_pan = spec->has_sound_pan;
    object->sound_pan = spec->sound_pan;
    object->has_sound_pitch = spec->has_sound_pitch;
    object->sound_pitch = spec->sound_pitch;
    object->has_sound_attached_object = spec->has_sound_attached_object;
    object->sound_attached_object_handle = spec->sound_attached_object_handle;
    object->has_sound_position = spec->has_sound_position;
    memcpy(object->sound_position,
           spec->sound_position,
           sizeof(object->sound_position));
    object->has_sound_direction = spec->has_sound_direction;
    memcpy(object->sound_direction,
           spec->sound_direction,
           sizeof(object->sound_direction));
    object->has_animation = spec->has_animation;
    object->animation_target_handle = spec->animation_target_handle;
    object->animation_format = spec->animation_format;
    object->has_animation_root_position =
        spec->has_animation_root_position;
    memcpy(object->animation_root_position,
           spec->animation_root_position,
           sizeof(object->animation_root_position));
    object->has_animation_flags = spec->has_animation_flags;
    object->animation_flags = spec->animation_flags;
    object->has_animation_length = spec->has_animation_length;
    object->animation_length = spec->animation_length;
    object->animation_controllers = controllers_copy;
    object->animation_controller_count = spec->animation_controller_count;
    object->animation_morph_keys = morph_keys_copy;
    object->animation_morph_key_count = spec->animation_morph_key_count;
    if (out_object_handle) {
        *out_object_handle = handle;
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_object_parent(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    uint32_t parent_handle)
{
    if (!plan || object_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and object handle are required");
    }

    project_object_record_t *object = NULL;
    bool parent_found = (parent_handle == 0u);
    for (size_t i = 0u; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            object = &plan->objects[i];
        }
        if (parent_handle != 0u && plan->objects[i].handle == parent_handle) {
            parent_found = true;
        }
    }
    if (!object) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "object handle not found");
    }
    if (!parent_found) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "parent object handle not found");
    }

    object->parent_handle = parent_handle;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_object_source_path(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const char *source_path)
{
    if (!plan || object_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and object handle are required");
    }

    char *source_copy = NULL;
    if (source_path) {
        source_copy = project_plan_strdup(source_path);
        if (!source_copy) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate project object source path");
        }
    }
    for (size_t i = 0u; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            free(plan->objects[i].source_path);
            plan->objects[i].source_path = source_copy;
            NMO_RETURN_OK();
        }
    }

    free(source_copy);
    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "object handle not found");
}

nmo_status_t nmo_project_plan_set_object_position(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float x,
    float y,
    float z)
{
    if (!plan || object_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and object handle are required");
    }

    for (size_t i = 0u; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            plan->objects[i].has_position = true;
            plan->objects[i].position[0] = x;
            plan->objects[i].position[1] = y;
            plan->objects[i].position[2] = z;
            NMO_RETURN_OK();
        }
    }

    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "object handle not found");
}

nmo_status_t nmo_project_plan_set_object_rotation_euler_deg(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float x,
    float y,
    float z)
{
    if (!plan || object_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and object handle are required");
    }

    for (size_t i = 0u; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            plan->objects[i].has_rotation_euler_deg = true;
            plan->objects[i].rotation_euler_deg[0] = x;
            plan->objects[i].rotation_euler_deg[1] = y;
            plan->objects[i].rotation_euler_deg[2] = z;
            NMO_RETURN_OK();
        }
    }

    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "object handle not found");
}

nmo_status_t nmo_project_plan_set_object_scale(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float x,
    float y,
    float z)
{
    if (!plan || object_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and object handle are required");
    }

    for (size_t i = 0u; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            plan->objects[i].has_scale = true;
            plan->objects[i].scale[0] = x;
            plan->objects[i].scale[1] = y;
            plan->objects[i].scale[2] = z;
            NMO_RETURN_OK();
        }
    }

    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "object handle not found");
}

nmo_status_t nmo_project_plan_set_camera_settings(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float fov,
    float near_plane,
    float far_plane)
{
    if (!plan || object_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and object handle are required");
    }

    for (size_t i = 0u; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            plan->objects[i].has_camera = true;
            plan->objects[i].camera_fov = fov;
            plan->objects[i].camera_near = near_plane;
            plan->objects[i].camera_far = far_plane;
            NMO_RETURN_OK();
        }
    }

    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "object handle not found");
}

nmo_status_t nmo_project_plan_set_light_settings(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float diffuse_r,
    float diffuse_g,
    float diffuse_b,
    float diffuse_a,
    float range,
    VXLIGHT_TYPE type)
{
    if (!plan || object_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and object handle are required");
    }
    if (type < VX_LIGHTPOINT || type > VX_LIGHTDIREC) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "unsupported light type (CKLight stores point, spot and directional)");
    }

    for (size_t i = 0u; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            plan->objects[i].has_light = true;
            plan->objects[i].light_diffuse[0] = diffuse_r;
            plan->objects[i].light_diffuse[1] = diffuse_g;
            plan->objects[i].light_diffuse[2] = diffuse_b;
            plan->objects[i].light_diffuse[3] = diffuse_a;
            plan->objects[i].light_range = range;
            plan->objects[i].light_type = type;
            NMO_RETURN_OK();
        }
    }

    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "object handle not found");
}

nmo_status_t nmo_project_plan_set_camera_target(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    uint32_t target_handle)
{
    if (!plan || object_handle == 0u || target_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan, camera handle, and target handle are required");
    }
    if (!project_plan_has_object_handle(plan, target_handle)) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "camera target handle not found");
    }
    for (size_t i = 0u; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            plan->objects[i].has_camera_target = true;
            plan->objects[i].camera_target_handle = target_handle;
            NMO_RETURN_OK();
        }
    }
    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "object handle not found");
}

nmo_status_t nmo_project_plan_set_light_target(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    uint32_t target_handle)
{
    if (!plan || object_handle == 0u || target_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan, light handle, and target handle are required");
    }
    if (!project_plan_has_object_handle(plan, target_handle)) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "light target handle not found");
    }
    for (size_t i = 0u; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            plan->objects[i].has_light_target = true;
            plan->objects[i].light_target_handle = target_handle;
            NMO_RETURN_OK();
        }
    }
    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "object handle not found");
}

nmo_status_t nmo_project_plan_set_wavesound_file(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const char *file_path)
{
    if (!plan || object_handle == 0u || !file_path || file_path[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan, object handle, and sound file path are required");
    }
    char *copy = project_plan_strdup(file_path);
    if (!copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project sound file path");
    }
    for (size_t i = 0u; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            free(plan->objects[i].sound_file_path);
            plan->objects[i].sound_file_path = copy;
            plan->objects[i].has_sound = true;
            NMO_RETURN_OK();
        }
    }
    free(copy);
    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "object handle not found");
}

nmo_status_t nmo_project_plan_set_wavesound_file_source_path(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const char *source_path)
{
    if (!plan || object_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and object handle are required");
    }
    char *copy = project_plan_strdup(source_path);
    if (source_path && !copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project sound source path");
    }
    for (size_t i = 0u; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            free(plan->objects[i].sound_file_source_path);
            plan->objects[i].sound_file_source_path = copy;
            NMO_RETURN_OK();
        }
    }
    free(copy);
    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "object handle not found");
}

nmo_status_t nmo_project_plan_set_wavesound_playback(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    bool has_gain,
    float gain,
    bool has_pan,
    float pan,
    bool has_pitch,
    float pitch)
{
    if (!plan || object_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and object handle are required");
    }
    for (size_t i = 0u; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            plan->objects[i].has_sound = true;
            plan->objects[i].has_sound_gain = has_gain;
            plan->objects[i].sound_gain = gain;
            plan->objects[i].has_sound_pan = has_pan;
            plan->objects[i].sound_pan = pan;
            plan->objects[i].has_sound_pitch = has_pitch;
            plan->objects[i].sound_pitch = pitch;
            NMO_RETURN_OK();
        }
    }
    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "object handle not found");
}

nmo_status_t nmo_project_plan_set_wavesound_attached_object(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    uint32_t attached_object_handle)
{
    if (!plan || object_handle == 0u || attached_object_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan, sound handle, and attached object handle are required");
    }
    if (!project_plan_has_object_handle(plan, attached_object_handle)) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "attached object handle not found");
    }
    for (size_t i = 0u; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            plan->objects[i].has_sound = true;
            plan->objects[i].has_sound_attached_object = true;
            plan->objects[i].sound_attached_object_handle =
                attached_object_handle;
            NMO_RETURN_OK();
        }
    }
    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "object handle not found");
}

nmo_status_t nmo_project_plan_set_wavesound_spatial(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    bool has_position,
    float position_x,
    float position_y,
    float position_z,
    bool has_direction,
    float direction_x,
    float direction_y,
    float direction_z)
{
    if (!plan || object_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and object handle are required");
    }
    for (size_t i = 0u; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            plan->objects[i].has_sound = true;
            plan->objects[i].has_sound_position = has_position;
            plan->objects[i].sound_position[0] = position_x;
            plan->objects[i].sound_position[1] = position_y;
            plan->objects[i].sound_position[2] = position_z;
            plan->objects[i].has_sound_direction = has_direction;
            plan->objects[i].sound_direction[0] = direction_x;
            plan->objects[i].sound_direction[1] = direction_y;
            plan->objects[i].sound_direction[2] = direction_z;
            NMO_RETURN_OK();
        }
    }
    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "object handle not found");
}

nmo_status_t nmo_project_plan_set_object_animation(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    uint32_t target_handle,
    CK_OBJECTANIMATION_FORMAT format,
    bool has_root_position,
    float root_x,
    float root_y,
    float root_z,
    bool has_flags,
    uint32_t flags,
    bool has_length,
    float length)
{
    if (!plan || object_handle == 0u || target_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan, animation handle, and target handle are required");
    }
    if (!project_plan_has_object_handle(plan, target_handle)) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "animation target handle not found");
    }
    for (size_t i = 0u; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            plan->objects[i].has_animation = true;
            plan->objects[i].animation_target_handle = target_handle;
            plan->objects[i].animation_format = format;
            plan->objects[i].has_animation_root_position = has_root_position;
            plan->objects[i].animation_root_position[0] = root_x;
            plan->objects[i].animation_root_position[1] = root_y;
            plan->objects[i].animation_root_position[2] = root_z;
            plan->objects[i].has_animation_flags = has_flags;
            plan->objects[i].animation_flags = flags;
            plan->objects[i].has_animation_length = has_length;
            plan->objects[i].animation_length = length;
            NMO_RETURN_OK();
        }
    }
    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "object handle not found");
}

nmo_status_t nmo_project_plan_set_object_animation_controllers(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const nmo_objanim_controller_t *controllers,
    size_t controller_count)
{
    if (!plan || object_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and object handle are required");
    }
    nmo_objanim_controller_t *controllers_copy = NULL;
    nmo_status_t status = project_plan_clone_animation_controllers(
        controllers,
        controller_count,
        &controllers_copy);
    if (status != NMO_OK) {
        return status;
    }
    for (size_t i = 0u; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            project_plan_free_animation_controllers(
                plan->objects[i].animation_controllers,
                plan->objects[i].animation_controller_count);
            plan->objects[i].animation_controllers = controllers_copy;
            plan->objects[i].animation_controller_count = controller_count;
            NMO_RETURN_OK();
        }
    }
    project_plan_free_animation_controllers(controllers_copy, controller_count);
    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "project object handle was not found");
}

nmo_status_t nmo_project_plan_set_object_animation_morph_keys(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const nmo_objanim_morph_key_t *morph_keys,
    size_t morph_key_count)
{
    if (!plan || object_handle == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "plan and object handle are required");
    }
    nmo_objanim_morph_key_t *morph_keys_copy = NULL;
    nmo_status_t status = project_plan_clone_animation_morph_keys(
        morph_keys,
        morph_key_count,
        &morph_keys_copy);
    if (status != NMO_OK) {
        return status;
    }
    for (size_t i = 0u; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            project_plan_free_animation_morph_keys(
                plan->objects[i].animation_morph_keys,
                plan->objects[i].animation_morph_key_count);
            plan->objects[i].animation_morph_keys = morph_keys_copy;
            plan->objects[i].animation_morph_key_count = morph_key_count;
            NMO_RETURN_OK();
        }
    }
    project_plan_free_animation_morph_keys(morph_keys_copy, morph_key_count);
    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                     "project object handle was not found");
}
