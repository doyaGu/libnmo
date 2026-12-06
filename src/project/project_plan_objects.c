#include "project_plan_internal.h"

#include <stdlib.h>
#include <string.h>

void project_plan_free_fields(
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

nmo_status_t project_plan_clone_fields(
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

void project_plan_free_animation_controllers(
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

nmo_status_t project_plan_clone_animation_controllers(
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

void project_plan_free_animation_morph_keys(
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

nmo_status_t project_plan_clone_animation_morph_keys(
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

project_object_record_t *project_plan_find_object(
    nmo_project_plan_t *plan,
    uint32_t object_handle)
{
    if (!plan || object_handle == 0u) {
        return NULL;
    }
    for (size_t i = 0u; i < plan->object_count; ++i) {
        if (plan->objects[i].handle == object_handle) {
            return &plan->objects[i];
        }
    }
    return NULL;
}

bool project_plan_has_object_handle(
    const nmo_project_plan_t *plan,
    uint32_t object_handle)
{
    return project_plan_find_object((nmo_project_plan_t *)plan, object_handle) != NULL;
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

    const project_object_record_t *src = &plan->objects[index];
    out_object->handle = src->handle;
    out_object->scene_handle = src->scene_handle;
    out_object->parent_handle = src->parent_handle;
    out_object->class_id = src->class_id;
    out_object->type_guid = src->type_guid;
    out_object->name = src->name;
    out_object->source_path = src->source_path;
    out_object->flags = src->flags;
    out_object->fields = src->fields;
    out_object->field_count = src->field_count;
    out_object->has_position = src->has_position;
    memcpy(out_object->position, src->position, sizeof(out_object->position));
    out_object->has_rotation_euler_deg = src->has_rotation_euler_deg;
    memcpy(out_object->rotation_euler_deg,
           src->rotation_euler_deg,
           sizeof(out_object->rotation_euler_deg));
    out_object->has_scale = src->has_scale;
    memcpy(out_object->scale, src->scale, sizeof(out_object->scale));
    out_object->has_world_matrix = src->has_world_matrix;
    memcpy(out_object->world_matrix,
           src->world_matrix,
           sizeof(out_object->world_matrix));
    out_object->has_camera = src->has_camera;
    out_object->camera_fov = src->camera_fov;
    out_object->camera_near = src->camera_near;
    out_object->camera_far = src->camera_far;
    out_object->has_camera_target = src->has_camera_target;
    out_object->camera_target_handle = src->camera_target_handle;
    out_object->has_light = src->has_light;
    memcpy(out_object->light_diffuse,
           src->light_diffuse,
           sizeof(out_object->light_diffuse));
    out_object->light_range = src->light_range;
    out_object->light_type = src->light_type;
    out_object->has_light_target = src->has_light_target;
    out_object->light_target_handle = src->light_target_handle;
    out_object->has_sound = src->has_sound;
    out_object->sound_file_path = src->sound_file_path;
    out_object->sound_file_source_path = src->sound_file_source_path;
    out_object->has_sound_gain = src->has_sound_gain;
    out_object->sound_gain = src->sound_gain;
    out_object->has_sound_pan = src->has_sound_pan;
    out_object->sound_pan = src->sound_pan;
    out_object->has_sound_pitch = src->has_sound_pitch;
    out_object->sound_pitch = src->sound_pitch;
    out_object->has_sound_attached_object = src->has_sound_attached_object;
    out_object->sound_attached_object_handle = src->sound_attached_object_handle;
    out_object->has_sound_position = src->has_sound_position;
    memcpy(out_object->sound_position,
           src->sound_position,
           sizeof(out_object->sound_position));
    out_object->has_sound_direction = src->has_sound_direction;
    memcpy(out_object->sound_direction,
           src->sound_direction,
           sizeof(out_object->sound_direction));
    out_object->has_animation = src->has_animation;
    out_object->animation_target_handle = src->animation_target_handle;
    out_object->animation_format = src->animation_format;
    out_object->has_animation_root_position = src->has_animation_root_position;
    memcpy(out_object->animation_root_position,
           src->animation_root_position,
           sizeof(out_object->animation_root_position));
    out_object->has_animation_flags = src->has_animation_flags;
    out_object->animation_flags = src->animation_flags;
    out_object->has_animation_length = src->has_animation_length;
    out_object->animation_length = src->animation_length;
    out_object->animation_controller_count = src->animation_controller_count;
    out_object->animation_controllers = src->animation_controllers;
    out_object->animation_morph_key_count = src->animation_morph_key_count;
    out_object->animation_morph_keys = src->animation_morph_keys;
    NMO_RETURN_OK();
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

    NMO_RETURN_IF_ERROR(project_plan_grow_array(
        (void **)&plan->objects, &plan->object_capacity, plan->object_count,
        sizeof(*plan->objects), 4u, "failed to allocate project object"));

    char *name_copy = project_plan_strdup(spec->name);
    if (!name_copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate project object name");
    }

    nmo_object_field_edit_t *fields_copy = NULL;
    nmo_objanim_controller_t *controllers_copy = NULL;
    nmo_objanim_morph_key_t *morph_keys_copy = NULL;
    char *sound_file_copy = NULL;
    char *sound_source_copy = NULL;

    nmo_status_t status = project_plan_clone_fields(
        spec->fields, spec->field_count, &fields_copy);
    if (status == NMO_OK) {
        status = project_plan_clone_animation_controllers(
            spec->animation_controllers, spec->animation_controller_count,
            &controllers_copy);
    }
    if (status == NMO_OK) {
        status = project_plan_clone_animation_morph_keys(
            spec->animation_morph_keys, spec->animation_morph_key_count,
            &morph_keys_copy);
    }
    if (status == NMO_OK) {
        status = project_plan_dup_opt_string(
            spec->sound_file_path, &sound_file_copy,
            "failed to allocate project sound file path");
    }
    if (status == NMO_OK) {
        status = project_plan_dup_opt_string(
            spec->sound_file_source_path, &sound_source_copy,
            "failed to allocate project sound source path");
    }
    if (status != NMO_OK) {
        free(sound_source_copy);
        free(sound_file_copy);
        project_plan_free_animation_morph_keys(
            morph_keys_copy, spec->animation_morph_key_count);
        project_plan_free_animation_controllers(
            controllers_copy, spec->animation_controller_count);
        project_plan_free_fields(fields_copy, spec->field_count);
        free(name_copy);
        return status;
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
    object->has_world_matrix = spec->has_world_matrix;
    memcpy(object->world_matrix,
           spec->world_matrix,
           sizeof(object->world_matrix));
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
    object->has_animation_root_position = spec->has_animation_root_position;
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

static project_object_record_t *project_plan_require_object(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    nmo_status_t *out_status)
{
    if (!plan || object_handle == 0u) {
        *out_status = NMO_ERR_INVALID_ARGUMENT;
        return NULL;
    }
    project_object_record_t *object = project_plan_find_object(plan, object_handle);
    if (!object) {
        *out_status = NMO_ERR_NOT_FOUND;
        return NULL;
    }
    *out_status = NMO_OK;
    return object;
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

    project_object_record_t *object = project_plan_find_object(plan, object_handle);
    if (!object) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "object handle not found");
    }
    if (parent_handle != 0u && !project_plan_has_object_handle(plan, parent_handle)) {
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
    nmo_status_t status = NMO_OK;
    project_object_record_t *object =
        project_plan_require_object(plan, object_handle, &status);
    if (!object) {
        NMO_RETURN_ERROR(status, NMO_SEVERITY_ERROR,
                         status == NMO_ERR_INVALID_ARGUMENT
                             ? "plan and object handle are required"
                             : "object handle not found");
    }
    return project_plan_replace_string(
        &object->source_path, source_path,
        "failed to allocate project object source path");
}

nmo_status_t nmo_project_plan_set_object_position(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float x,
    float y,
    float z)
{
    nmo_status_t status = NMO_OK;
    project_object_record_t *object =
        project_plan_require_object(plan, object_handle, &status);
    if (!object) {
        NMO_RETURN_ERROR(status, NMO_SEVERITY_ERROR,
                         status == NMO_ERR_INVALID_ARGUMENT
                             ? "plan and object handle are required"
                             : "object handle not found");
    }
    object->has_position = true;
    object->position[0] = x;
    object->position[1] = y;
    object->position[2] = z;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_object_rotation_euler_deg(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float x,
    float y,
    float z)
{
    nmo_status_t status = NMO_OK;
    project_object_record_t *object =
        project_plan_require_object(plan, object_handle, &status);
    if (!object) {
        NMO_RETURN_ERROR(status, NMO_SEVERITY_ERROR,
                         status == NMO_ERR_INVALID_ARGUMENT
                             ? "plan and object handle are required"
                             : "object handle not found");
    }
    object->has_rotation_euler_deg = true;
    object->rotation_euler_deg[0] = x;
    object->rotation_euler_deg[1] = y;
    object->rotation_euler_deg[2] = z;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_object_scale(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float x,
    float y,
    float z)
{
    nmo_status_t status = NMO_OK;
    project_object_record_t *object =
        project_plan_require_object(plan, object_handle, &status);
    if (!object) {
        NMO_RETURN_ERROR(status, NMO_SEVERITY_ERROR,
                         status == NMO_ERR_INVALID_ARGUMENT
                             ? "plan and object handle are required"
                             : "object handle not found");
    }
    object->has_scale = true;
    object->scale[0] = x;
    object->scale[1] = y;
    object->scale[2] = z;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_object_world_matrix(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const float matrix[16])
{
    if (!matrix) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "world matrix is required");
    }
    nmo_status_t status = NMO_OK;
    project_object_record_t *object =
        project_plan_require_object(plan, object_handle, &status);
    if (!object) {
        NMO_RETURN_ERROR(status, NMO_SEVERITY_ERROR,
                         status == NMO_ERR_INVALID_ARGUMENT
                             ? "plan and object handle are required"
                             : "object handle not found");
    }
    object->has_world_matrix = true;
    memcpy(object->world_matrix, matrix, sizeof(object->world_matrix));
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_camera_settings(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    float fov,
    float near_plane,
    float far_plane)
{
    nmo_status_t status = NMO_OK;
    project_object_record_t *object =
        project_plan_require_object(plan, object_handle, &status);
    if (!object) {
        NMO_RETURN_ERROR(status, NMO_SEVERITY_ERROR,
                         status == NMO_ERR_INVALID_ARGUMENT
                             ? "plan and object handle are required"
                             : "object handle not found");
    }
    object->has_camera = true;
    object->camera_fov = fov;
    object->camera_near = near_plane;
    object->camera_far = far_plane;
    NMO_RETURN_OK();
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

    project_object_record_t *object = project_plan_find_object(plan, object_handle);
    if (!object) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "object handle not found");
    }
    object->has_light = true;
    object->light_diffuse[0] = diffuse_r;
    object->light_diffuse[1] = diffuse_g;
    object->light_diffuse[2] = diffuse_b;
    object->light_diffuse[3] = diffuse_a;
    object->light_range = range;
    object->light_type = type;
    NMO_RETURN_OK();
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
    project_object_record_t *object = project_plan_find_object(plan, object_handle);
    if (!object) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "object handle not found");
    }
    object->has_camera_target = true;
    object->camera_target_handle = target_handle;
    NMO_RETURN_OK();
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
    project_object_record_t *object = project_plan_find_object(plan, object_handle);
    if (!object) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "object handle not found");
    }
    object->has_light_target = true;
    object->light_target_handle = target_handle;
    NMO_RETURN_OK();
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
    project_object_record_t *object = project_plan_find_object(plan, object_handle);
    if (!object) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "object handle not found");
    }
    NMO_RETURN_IF_ERROR(project_plan_replace_string(
        &object->sound_file_path, file_path,
        "failed to allocate project sound file path"));
    object->has_sound = true;
    NMO_RETURN_OK();
}

nmo_status_t nmo_project_plan_set_wavesound_file_source_path(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    const char *source_path)
{
    nmo_status_t status = NMO_OK;
    project_object_record_t *object =
        project_plan_require_object(plan, object_handle, &status);
    if (!object) {
        NMO_RETURN_ERROR(status, NMO_SEVERITY_ERROR,
                         status == NMO_ERR_INVALID_ARGUMENT
                             ? "plan and object handle are required"
                             : "object handle not found");
    }
    return project_plan_replace_string(
        &object->sound_file_source_path, source_path,
        "failed to allocate project sound source path");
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
    nmo_status_t status = NMO_OK;
    project_object_record_t *object =
        project_plan_require_object(plan, object_handle, &status);
    if (!object) {
        NMO_RETURN_ERROR(status, NMO_SEVERITY_ERROR,
                         status == NMO_ERR_INVALID_ARGUMENT
                             ? "plan and object handle are required"
                             : "object handle not found");
    }
    object->has_sound = true;
    object->has_sound_gain = has_gain;
    object->sound_gain = gain;
    object->has_sound_pan = has_pan;
    object->sound_pan = pan;
    object->has_sound_pitch = has_pitch;
    object->sound_pitch = pitch;
    NMO_RETURN_OK();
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
    project_object_record_t *object = project_plan_find_object(plan, object_handle);
    if (!object) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "object handle not found");
    }
    object->has_sound = true;
    object->has_sound_attached_object = true;
    object->sound_attached_object_handle = attached_object_handle;
    NMO_RETURN_OK();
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
    nmo_status_t status = NMO_OK;
    project_object_record_t *object =
        project_plan_require_object(plan, object_handle, &status);
    if (!object) {
        NMO_RETURN_ERROR(status, NMO_SEVERITY_ERROR,
                         status == NMO_ERR_INVALID_ARGUMENT
                             ? "plan and object handle are required"
                             : "object handle not found");
    }
    object->has_sound = true;
    object->has_sound_position = has_position;
    object->sound_position[0] = position_x;
    object->sound_position[1] = position_y;
    object->sound_position[2] = position_z;
    object->has_sound_direction = has_direction;
    object->sound_direction[0] = direction_x;
    object->sound_direction[1] = direction_y;
    object->sound_direction[2] = direction_z;
    NMO_RETURN_OK();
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
    project_object_record_t *object = project_plan_find_object(plan, object_handle);
    if (!object) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "object handle not found");
    }
    object->has_animation = true;
    object->animation_target_handle = target_handle;
    object->animation_format = format;
    object->has_animation_root_position = has_root_position;
    object->animation_root_position[0] = root_x;
    object->animation_root_position[1] = root_y;
    object->animation_root_position[2] = root_z;
    object->has_animation_flags = has_flags;
    object->animation_flags = flags;
    object->has_animation_length = has_length;
    object->animation_length = length;
    NMO_RETURN_OK();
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
    NMO_RETURN_IF_ERROR(project_plan_clone_animation_controllers(
        controllers, controller_count, &controllers_copy));
    project_object_record_t *object = project_plan_find_object(plan, object_handle);
    if (!object) {
        project_plan_free_animation_controllers(controllers_copy, controller_count);
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "project object handle was not found");
    }
    project_plan_free_animation_controllers(
        object->animation_controllers, object->animation_controller_count);
    object->animation_controllers = controllers_copy;
    object->animation_controller_count = controller_count;
    NMO_RETURN_OK();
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
    NMO_RETURN_IF_ERROR(project_plan_clone_animation_morph_keys(
        morph_keys, morph_key_count, &morph_keys_copy));
    project_object_record_t *object = project_plan_find_object(plan, object_handle);
    if (!object) {
        project_plan_free_animation_morph_keys(morph_keys_copy, morph_key_count);
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "project object handle was not found");
    }
    project_plan_free_animation_morph_keys(
        object->animation_morph_keys, object->animation_morph_key_count);
    object->animation_morph_keys = morph_keys_copy;
    object->animation_morph_key_count = morph_key_count;
    NMO_RETURN_OK();
}
