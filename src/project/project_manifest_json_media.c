#include "project_manifest_json_internal.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

static const manifest_enum_entry_t MANIFEST_LIGHT_TYPES[] = {
    {"point", VX_LIGHTPOINT},
    {"spot", VX_LIGHTSPOT},
    {"directional", VX_LIGHTDIREC},
};

static const manifest_enum_entry_t MANIFEST_FOG_MODES[] = {
    {"none", VXFOG_NONE},
    {"exp", VXFOG_EXP},
    {"exp2", VXFOG_EXP2},
    {"linear", VXFOG_LINEAR},
};

nmo_status_t manifest_parse_sound(
    yyjson_val *sound,
    const char **out_file,
    bool *out_has_gain,
    float *out_gain,
    bool *out_has_pan,
    float *out_pan,
    bool *out_has_pitch,
    float *out_pitch,
    const char **out_attached,
    bool *out_has_position,
    float out_position[3],
    bool *out_has_direction,
    float out_direction[3])
{
    static const char *const allowed[] = {
        "file", "gain", "pan", "pitch", "attached_object",
        "position", "direction", NULL};
    NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(sound, "sound", allowed));
    if (!out_file || !out_has_gain || !out_gain ||
        !out_has_pan || !out_pan || !out_has_pitch || !out_pitch ||
        !out_attached || !out_has_position || !out_position ||
        !out_has_direction || !out_direction) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "sound output arguments are required");
    }
    *out_file = NULL;
    *out_has_gain = false;
    *out_has_pan = false;
    *out_has_pitch = false;
    *out_attached = NULL;
    *out_has_position = false;
    *out_has_direction = false;

    yyjson_val *file = yyjson_obj_get(sound, "file");
    if (!yyjson_is_str(file) || yyjson_get_str(file)[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest sound.file must be a non-empty string");
    }
    *out_file = yyjson_get_str(file);

    const struct {
        const char *key;
        const char *err;
        bool *has_val;
        float *out_val;
    } float_fields[] = {
        {"gain", "manifest sound.gain must be numeric", out_has_gain, out_gain},
        {"pan", "manifest sound.pan must be numeric", out_has_pan, out_pan},
        {"pitch", "manifest sound.pitch must be numeric", out_has_pitch, out_pitch},
    };
    for (size_t i = 0u; i < sizeof(float_fields) / sizeof(float_fields[0]); ++i) {
        yyjson_val *val = yyjson_obj_get(sound, float_fields[i].key);
        if (val) {
            if (!yyjson_is_num(val)) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                                 "%s", float_fields[i].err);
            }
            *float_fields[i].has_val = true;
            *float_fields[i].out_val = (float)manifest_get_number(val);
        }
    }

    NMO_RETURN_IF_ERROR(manifest_optional_string(
        sound, "attached_object", out_attached));
    yyjson_val *position = yyjson_obj_get(sound, "position");
    if (position) {
        NMO_RETURN_IF_ERROR(manifest_parse_vec3(
            position, "sound.position", out_position));
        *out_has_position = true;
    }
    yyjson_val *direction = yyjson_obj_get(sound, "direction");
    if (direction) {
        NMO_RETURN_IF_ERROR(manifest_parse_vec3(
            direction, "sound.direction", out_direction));
        *out_has_direction = true;
    }
    NMO_RETURN_OK();
}

nmo_status_t manifest_parse_animation(
    yyjson_val *animation,
    const char **out_target,
    CK_OBJECTANIMATION_FORMAT *out_format,
    bool *out_has_root_position,
    float out_root_position[3],
    bool *out_has_flags,
    uint32_t *out_flags,
    bool *out_has_length,
    float *out_length)
{
    static const char *const allowed[] = {
        "target", "format", "root_position", "flags", "length", "controllers",
        "morph_keys", NULL};
    NMO_RETURN_IF_ERROR(
        manifest_reject_unknown_fields(animation, "animation", allowed));
    if (!out_target || !out_format || !out_has_root_position ||
        !out_root_position || !out_has_flags || !out_flags ||
        !out_has_length || !out_length) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "animation output arguments are required");
    }
    *out_target = NULL;
    *out_format = CKOBJANIM_FORMAT_CONTROLLERS;
    *out_has_root_position = false;
    *out_has_flags = false;
    *out_has_length = false;

    NMO_RETURN_IF_ERROR(manifest_required_string(animation, "target", out_target));

    const char *format = NULL;
    NMO_RETURN_IF_ERROR(manifest_required_string(animation, "format", &format));
    if (strcmp(format, "controllers") == 0) {
        *out_format = CKOBJANIM_FORMAT_CONTROLLERS;
    } else if (strcmp(format, "newdata") == 0) {
        *out_format = CKOBJANIM_FORMAT_NEWDATA;
    } else {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest animation.format only supports 'controllers' or 'newdata'");
    }

    yyjson_val *root_position = yyjson_obj_get(animation, "root_position");
    if (root_position) {
        NMO_RETURN_IF_ERROR(manifest_parse_vec3(
            root_position, "animation.root_position", out_root_position));
        *out_has_root_position = true;
    }
    yyjson_val *flags = yyjson_obj_get(animation, "flags");
    if (flags) {
        if (!yyjson_is_uint(flags)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest animation.flags must be an unsigned integer");
        }
        *out_has_flags = true;
        *out_flags = (uint32_t)yyjson_get_uint(flags);
    }
    yyjson_val *length = yyjson_obj_get(animation, "length");
    if (length) {
        if (!yyjson_is_num(length)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest animation.length must be numeric");
        }
        *out_has_length = true;
        *out_length = (float)manifest_get_number(length);
    }
    NMO_RETURN_OK();
}

void manifest_free_animation_controllers(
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

void manifest_free_animation_morph_keys(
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

nmo_status_t manifest_parse_animation_morph_keys(
    yyjson_val *morph_keys_value,
    nmo_objanim_morph_key_t **out_morph_keys,
    size_t *out_morph_key_count)
{
    if (!out_morph_keys || !out_morph_key_count) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "animation morph key outputs are required");
    }
    *out_morph_keys = NULL;
    *out_morph_key_count = 0u;
    if (!morph_keys_value) {
        NMO_RETURN_OK();
    }
    if (!yyjson_is_arr(morph_keys_value)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest animation.morph_keys must be an array");
    }
    size_t morph_key_count = yyjson_arr_size(morph_keys_value);
    if (morph_key_count == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest animation.morph_keys must not be empty");
    }
    if (morph_key_count > SIZE_MAX / sizeof(nmo_objanim_morph_key_t) ||
        morph_key_count > INT32_MAX) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest animation.morph_keys is too large");
    }
    nmo_objanim_morph_key_t *morph_keys =
        (nmo_objanim_morph_key_t *)calloc(morph_key_count, sizeof(*morph_keys));
    if (!morph_keys) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate manifest animation morph keys");
    }
    size_t expected_float_count = 0u;
    size_t key_index;
    size_t key_max;
    yyjson_val *key;
    yyjson_arr_foreach(morph_keys_value, key_index, key_max, key) {
        static const char *const allowed[] = {"time", "data", NULL};
        nmo_status_t status = manifest_reject_unknown_fields(
            key, "animation.morph_keys[]", allowed);
        if (status != NMO_OK) {
            manifest_free_animation_morph_keys(morph_keys, morph_key_count);
            return status;
        }
        yyjson_val *time_value = yyjson_obj_get(key, "time");
        yyjson_val *data_value = yyjson_obj_get(key, "data");
        if (!yyjson_is_num(time_value) || !yyjson_is_arr(data_value)) {
            manifest_free_animation_morph_keys(morph_keys, morph_key_count);
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest animation morph key requires numeric time and data array");
        }
        size_t float_count = yyjson_arr_size(data_value);
        if (float_count == 0u || float_count % 3u != 0u ||
            float_count > UINT32_MAX / sizeof(float) ||
            float_count > SIZE_MAX / sizeof(float)) {
            manifest_free_animation_morph_keys(morph_keys, morph_key_count);
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest animation morph key data is invalid");
        }
        if (key_index > 0u && float_count != expected_float_count) {
            manifest_free_animation_morph_keys(morph_keys, morph_key_count);
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest animation morph key data sizes must match");
        }
        expected_float_count = float_count;
        size_t data_size = float_count * sizeof(float);
        float *data = (float *)malloc(data_size);
        if (!data) {
            manifest_free_animation_morph_keys(morph_keys, morph_key_count);
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate manifest animation morph key data");
        }
        size_t component_index;
        size_t component_max;
        yyjson_val *component;
        yyjson_arr_foreach(data_value, component_index, component_max, component) {
            if (!yyjson_is_num(component)) {
                free(data);
                manifest_free_animation_morph_keys(morph_keys, morph_key_count);
                NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                                 "manifest animation morph key data values must be numeric");
            }
            data[component_index] = (float)manifest_get_number(component);
        }
        morph_keys[key_index].time_step = (float)manifest_get_number(time_value);
        morph_keys[key_index].data_size = (uint32_t)data_size;
        morph_keys[key_index].data = data;
    }
    *out_morph_keys = morph_keys;
    *out_morph_key_count = morph_key_count;
    NMO_RETURN_OK();
}

nmo_status_t manifest_parse_animation_controllers(
    yyjson_val *controllers_value,
    CK_OBJECTANIMATION_FORMAT format,
    nmo_objanim_controller_t **out_controllers,
    size_t *out_controller_count)
{
    if (!out_controllers || !out_controller_count) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "animation controller outputs are required");
    }
    *out_controllers = NULL;
    *out_controller_count = 0u;
    if (!controllers_value) {
        NMO_RETURN_OK();
    }
    if (!yyjson_is_arr(controllers_value)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest animation.controllers must be an array");
    }
    size_t controller_count = yyjson_arr_size(controllers_value);
    if (controller_count == 0u) {
        NMO_RETURN_OK();
    }
    if (controller_count > SIZE_MAX / sizeof(nmo_objanim_controller_t)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest animation.controllers is too large");
    }
    nmo_objanim_controller_t *controllers =
        (nmo_objanim_controller_t *)calloc(controller_count, sizeof(*controllers));
    if (!controllers) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "failed to allocate manifest animation controllers");
    }
    size_t controller_index;
    size_t controller_max;
    yyjson_val *controller;
    yyjson_arr_foreach(controllers_value, controller_index, controller_max, controller) {
        static const char *const allowed[] = {"type", "keys", NULL};
        nmo_status_t status = manifest_reject_unknown_fields(
            controller, "animation.controllers[]", allowed);
        if (status != NMO_OK) {
            manifest_free_animation_controllers(controllers, controller_count);
            return status;
        }
        yyjson_val *type_value = yyjson_obj_get(controller, "type");
        yyjson_val *keys_value = yyjson_obj_get(controller, "keys");
        if (!yyjson_is_uint(type_value) || !yyjson_is_arr(keys_value)) {
            manifest_free_animation_controllers(controllers, controller_count);
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest animation controller requires unsigned type and keys array");
        }
        uint64_t type_u64 = yyjson_get_uint(type_value);
        if (type_u64 > UINT32_MAX) {
            manifest_free_animation_controllers(controllers, controller_count);
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest animation controller type is out of range");
        }
        uint32_t type = (uint32_t)type_u64;
        uint32_t key_size = nmo_objanim_controller_format_key_size(type, format);
        if (key_size == 0u || key_size % sizeof(float) != 0u) {
            manifest_free_animation_controllers(controllers, controller_count);
            NMO_RETURN_ERROR(NMO_ERR_NOT_SUPPORTED, NMO_SEVERITY_ERROR,
                             "unsupported manifest animation controller type");
        }
        size_t key_count = yyjson_arr_size(keys_value);
        size_t floats_per_key = key_size / sizeof(float);
        if (key_count == 0u || key_count > UINT32_MAX ||
            key_count > SIZE_MAX / key_size) {
            manifest_free_animation_controllers(controllers, controller_count);
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest animation controller key count is invalid");
        }
        size_t data_size = key_count * key_size;
        if (data_size > UINT32_MAX) {
            manifest_free_animation_controllers(controllers, controller_count);
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest animation controller data is too large");
        }
        float *data = (float *)malloc(data_size);
        if (!data) {
            manifest_free_animation_controllers(controllers, controller_count);
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "failed to allocate manifest animation controller data");
        }
        size_t key_index;
        size_t key_max;
        yyjson_val *key;
        yyjson_arr_foreach(keys_value, key_index, key_max, key) {
            if (!yyjson_is_arr(key) || yyjson_arr_size(key) != floats_per_key) {
                free(data);
                manifest_free_animation_controllers(controllers, controller_count);
                NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                                 "manifest animation controller key size does not match controller type");
            }
            size_t component_index;
            size_t component_max;
            yyjson_val *component;
            yyjson_arr_foreach(key, component_index, component_max, component) {
                if (!yyjson_is_num(component)) {
                    free(data);
                    manifest_free_animation_controllers(controllers, controller_count);
                    NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                                     "manifest animation controller key values must be numeric");
                }
                data[key_index * floats_per_key + component_index] =
                    (float)manifest_get_number(component);
            }
        }
        controllers[controller_index].type = type;
        controllers[controller_index].key_count = (uint32_t)key_count;
        controllers[controller_index].data_size = (uint32_t)data_size;
        controllers[controller_index].data = data;
    }
    *out_controllers = controllers;
    *out_controller_count = controller_count;
    NMO_RETURN_OK();
}

nmo_status_t manifest_parse_camera(
    yyjson_val *camera,
    float *out_fov,
    float *out_near,
    float *out_far)
{
    static const char *const allowed[] = {"fov", "fov_deg", "near", "far", "target", NULL};
    NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(camera, "camera", allowed));
    if (!out_fov || !out_near || !out_far) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "camera output arguments are required");
    }

    yyjson_val *fov = yyjson_obj_get(camera, "fov");
    yyjson_val *fov_deg = yyjson_obj_get(camera, "fov_deg");
    yyjson_val *near_plane = yyjson_obj_get(camera, "near");
    yyjson_val *far_plane = yyjson_obj_get(camera, "far");
    if ((fov != NULL) == (fov_deg != NULL) ||
        !yyjson_is_num(fov != NULL ? fov : fov_deg) ||
        !yyjson_is_num(near_plane) || !yyjson_is_num(far_plane)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest camera requires numeric near, far, and one of fov "
                         "(radians) or fov_deg (degrees)");
    }
    const double pi = 3.14159265358979323846;
    double angle = fov != NULL ? manifest_get_number(fov)
                               : manifest_get_number(fov_deg) * pi / 180.0;
    if (!(angle > 0.0 && angle < pi)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest camera.%s %g is no field of view: it is between 0 and %s",
                         fov != NULL ? "fov" : "fov_deg",
                         manifest_get_number(fov != NULL ? fov : fov_deg),
                         fov != NULL ? "pi (radians; fov_deg takes degrees)" : "180");
    }
    *out_fov = (float)angle;
    *out_near = (float)manifest_get_number(near_plane);
    *out_far = (float)manifest_get_number(far_plane);
    NMO_RETURN_OK();
}

nmo_status_t manifest_parse_light(
    yyjson_val *light,
    float out_diffuse[4],
    float *out_range,
    VXLIGHT_TYPE *out_type)
{
    static const char *const allowed[] = {"diffuse", "range", "type", "target", NULL};
    NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(light, "light", allowed));
    if (!out_diffuse || !out_range || !out_type) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "light output arguments are required");
    }

    yyjson_val *diffuse = yyjson_obj_get(light, "diffuse");
    yyjson_val *range = yyjson_obj_get(light, "range");
    yyjson_val *type = yyjson_obj_get(light, "type");
    if (!diffuse || (range != NULL && !yyjson_is_num(range)) || !yyjson_is_str(type)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest light requires diffuse and type (range is a number)");
    }
    NMO_RETURN_IF_ERROR(manifest_parse_vec4(diffuse, "light.diffuse", out_diffuse));
    *out_range = range != NULL ? (float)manifest_get_number(range) : 5000.0f;

    const char *type_str = yyjson_get_str(type);
    int parsed_type = 0;
    if (!manifest_lookup_enum(
            type_str, MANIFEST_LIGHT_TYPES,
            sizeof(MANIFEST_LIGHT_TYPES) / sizeof(MANIFEST_LIGHT_TYPES[0]),
            &parsed_type)) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_SUPPORTED, NMO_SEVERITY_ERROR,
                         "unsupported manifest light.type '%s' "
                         "(expected point, spot or directional)",
                         type_str);
    }
    *out_type = (VXLIGHT_TYPE)parsed_type;
    NMO_RETURN_OK();
}

nmo_status_t manifest_parse_scene_environment(
    nmo_project_plan_t *plan,
    uint32_t scene_handle,
    yyjson_val *environment)
{
    static const char *const allowed[] = {
        "background_color", "ambient_light", "fog", NULL};
    if (!environment) {
        NMO_RETURN_OK();
    }
    NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(
        environment, "environment", allowed));

    yyjson_val *background = yyjson_obj_get(environment, "background_color");
    if (background) {
        float color[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        NMO_RETURN_IF_ERROR(manifest_parse_vec4(
            background, "environment.background_color", color));
        NMO_RETURN_IF_ERROR(nmo_project_plan_set_scene_background_color(
            plan, scene_handle, color[0], color[1], color[2], color[3]));
    }

    yyjson_val *ambient = yyjson_obj_get(environment, "ambient_light");
    if (ambient) {
        float color[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        NMO_RETURN_IF_ERROR(manifest_parse_vec4(
            ambient, "environment.ambient_light", color));
        NMO_RETURN_IF_ERROR(nmo_project_plan_set_scene_ambient_light(
            plan, scene_handle, color[0], color[1], color[2], color[3]));
    }

    yyjson_val *fog = yyjson_obj_get(environment, "fog");
    if (fog) {
        static const char *const fog_allowed[] = {
            "mode", "color", "start", "end", "density", NULL};
        NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(
            fog, "environment.fog", fog_allowed));
        yyjson_val *mode_value = yyjson_obj_get(fog, "mode");
        yyjson_val *color_value = yyjson_obj_get(fog, "color");
        yyjson_val *start_value = yyjson_obj_get(fog, "start");
        yyjson_val *end_value = yyjson_obj_get(fog, "end");
        yyjson_val *density_value = yyjson_obj_get(fog, "density");
        if (!yyjson_is_str(mode_value) || !color_value ||
            !yyjson_is_num(start_value) || !yyjson_is_num(end_value) ||
            !yyjson_is_num(density_value)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "manifest environment.fog requires mode, color, start, end, and density");
        }
        const char *mode_str = yyjson_get_str(mode_value);
        int parsed_mode = 0;
        if (!manifest_lookup_enum(
                mode_str, MANIFEST_FOG_MODES,
                sizeof(MANIFEST_FOG_MODES) / sizeof(MANIFEST_FOG_MODES[0]),
                &parsed_mode)) {
            NMO_RETURN_ERROR(NMO_ERR_NOT_SUPPORTED, NMO_SEVERITY_ERROR,
                             "unsupported manifest fog.mode '%s'", mode_str);
        }
        float color[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        NMO_RETURN_IF_ERROR(manifest_parse_vec4(
            color_value, "environment.fog.color", color));
        NMO_RETURN_IF_ERROR(nmo_project_plan_set_scene_fog(
            plan, scene_handle, (VXFOG_MODE)parsed_mode,
            color[0], color[1], color[2], color[3],
            (float)manifest_get_number(start_value),
            (float)manifest_get_number(end_value),
            (float)manifest_get_number(density_value)));
    }
    NMO_RETURN_OK();
}

nmo_status_t manifest_parse_transform(
    yyjson_val *transform,
    bool *out_has_position,
    float out_position[3],
    bool *out_has_rotation,
    float out_rotation[3],
    bool *out_has_scale,
    float out_scale[3],
    bool *out_has_matrix,
    float out_matrix[16])
{
    static const char *const allowed[] = {
        "position", "rotation_euler_deg", "scale", "matrix", NULL};
    NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(transform, "transform", allowed));

    if (!out_has_position || !out_position ||
        !out_has_rotation || !out_rotation ||
        !out_has_scale || !out_scale ||
        !out_has_matrix || !out_matrix) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "transform output arguments are required");
    }
    *out_has_position = false;
    *out_has_rotation = false;
    *out_has_scale = false;
    *out_has_matrix = false;

    yyjson_val *position = yyjson_obj_get(transform, "position");
    yyjson_val *rotation = yyjson_obj_get(transform, "rotation_euler_deg");
    yyjson_val *scale = yyjson_obj_get(transform, "scale");
    yyjson_val *matrix = yyjson_obj_get(transform, "matrix");
    if (!position && !rotation && !scale && !matrix) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest transform requires position, rotation_euler_deg, scale, or matrix");
    }
    if (matrix && (position || rotation || scale)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "manifest transform.matrix cannot be combined with position, rotation_euler_deg, or scale");
    }
    if (matrix) {
        NMO_RETURN_IF_ERROR(manifest_parse_mat4(
            matrix, "transform.matrix", out_matrix));
        *out_has_matrix = true;
        NMO_RETURN_OK();
    }

    yyjson_val *values[] = {position, rotation, scale};
    float *outputs[] = {out_position, out_rotation, out_scale};
    bool *has_outputs[] = {out_has_position, out_has_rotation, out_has_scale};
    const char *names[] = {"position", "rotation_euler_deg", "scale"};
    const char *field_names[] = {
        "transform.position", "transform.rotation_euler_deg", "transform.scale"};
    (void)names;
    for (size_t value_index = 0u; value_index < 3u; ++value_index) {
        yyjson_val *value = values[value_index];
        if (!value) {
            continue;
        }
        NMO_RETURN_IF_ERROR(manifest_parse_vec3(
            value, field_names[value_index], outputs[value_index]));
        *has_outputs[value_index] = true;
    }
    NMO_RETURN_OK();
}
