/**
 * @file project_manifest_json_internal.h
 * @brief Internal helpers and sub-parsers for project manifest JSON decoding.
 */

#ifndef NMO_PROJECT_MANIFEST_JSON_INTERNAL_H
#define NMO_PROJECT_MANIFEST_JSON_INTERNAL_H

#include "project/nmo_project_manifest_json.h"

#include "object/nmo_class_ids.h"
#include "project/nmo_asset_plan.h"
#include "project/nmo_scene_authoring.h"
#include "project/nmo_script_authoring.h"
#include "object/nmo_context.h"
#include "type/nmo_type_query.h"
#include "yyjson.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct manifest_parse_ctx {
    nmo_context_t *context;
    nmo_project_plan_t *plan;
    const char **object_ids;
    const char **object_names;
    uint32_t *object_handles;
    size_t object_count;
    size_t object_capacity;
} manifest_parse_ctx_t;

typedef struct manifest_enum_entry {
    const char *name;
    int value;
} manifest_enum_entry_t;

/* Core JSON primitives (project_manifest_json.c) */
char *manifest_strdup(const char *src);
nmo_status_t manifest_reject_unknown_fields(
    yyjson_val *obj,
    const char *context_name,
    const char *const *allowed);
nmo_status_t manifest_required_string(
    yyjson_val *obj,
    const char *field,
    const char **out_value);
nmo_status_t manifest_optional_string(
    yyjson_val *obj,
    const char *field,
    const char **out_value);
double manifest_get_number(yyjson_val *value);
bool manifest_lookup_enum(
    const char *value,
    const manifest_enum_entry_t *entries,
    size_t count,
    int *out_value);
nmo_status_t manifest_parse_vec3(
    yyjson_val *value,
    const char *field_name,
    float out_values[3]);
nmo_status_t manifest_parse_vec4(
    yyjson_val *value,
    const char *field_name,
    float out_values[4]);
nmo_status_t manifest_parse_mat4(
    yyjson_val *value,
    const char *field_name,
    float out_values[16]);

/* Materials & meshes (project_manifest_json_materials.c) */
nmo_status_t manifest_parse_material_spec(
    yyjson_val *material,
    const char *context,
    bool require_name,
    nmo_project_material_spec_t *out_spec,
    bool *out_used_singular_texture,
    size_t out_texture_indices[4]);
nmo_status_t manifest_parse_mesh(
    yyjson_val *mesh,
    bool *out_has_primitive,
    nmo_primitive_mesh_t *out_primitive,
    const char **out_obj_path);
nmo_status_t manifest_parse_shared_materials(
    manifest_parse_ctx_t *ctx,
    yyjson_val *materials);

/* Media, scene environment & spatial components (project_manifest_json_media.c) */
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
    float out_direction[3]);
nmo_status_t manifest_parse_animation(
    yyjson_val *animation,
    const char **out_target,
    CK_OBJECTANIMATION_FORMAT *out_format,
    bool *out_has_root_position,
    float out_root_position[3],
    bool *out_has_flags,
    uint32_t *out_flags,
    bool *out_has_length,
    float *out_length);
void manifest_free_animation_controllers(
    nmo_objanim_controller_t *controllers,
    size_t controller_count);
void manifest_free_animation_morph_keys(
    nmo_objanim_morph_key_t *morph_keys,
    size_t morph_key_count);
nmo_status_t manifest_parse_animation_morph_keys(
    yyjson_val *morph_keys_value,
    nmo_objanim_morph_key_t **out_morph_keys,
    size_t *out_morph_key_count);
nmo_status_t manifest_parse_animation_controllers(
    yyjson_val *controllers_value,
    CK_OBJECTANIMATION_FORMAT format,
    nmo_objanim_controller_t **out_controllers,
    size_t *out_controller_count);
nmo_status_t manifest_parse_camera(
    yyjson_val *camera,
    float *out_fov,
    float *out_near,
    float *out_far);
nmo_status_t manifest_parse_light(
    yyjson_val *light,
    float out_diffuse[4],
    float *out_range,
    VXLIGHT_TYPE *out_type);
nmo_status_t manifest_parse_scene_environment(
    nmo_project_plan_t *plan,
    uint32_t scene_handle,
    yyjson_val *environment);
nmo_status_t manifest_parse_transform(
    yyjson_val *transform,
    bool *out_has_position,
    float out_position[3],
    bool *out_has_rotation,
    float out_rotation[3],
    bool *out_has_scale,
    float out_scale[3],
    bool *out_has_matrix,
    float out_matrix[16]);

/* Objects, scripts & groups (project_manifest_json_objects.c) */
nmo_status_t manifest_resolve_object_ref(
    const manifest_parse_ctx_t *ctx,
    const char *ref,
    uint32_t *out_handle);
nmo_status_t manifest_declare_groups(
    manifest_parse_ctx_t *ctx,
    yyjson_val *groups);
nmo_status_t manifest_parse_group_members(
    manifest_parse_ctx_t *ctx,
    yyjson_val *groups);
nmo_status_t manifest_parse_object_declare(
    manifest_parse_ctx_t *ctx,
    yyjson_val *object,
    uint32_t scene_handle,
    size_t scene_index,
    size_t object_index);
nmo_status_t manifest_parse_object_details(
    manifest_parse_ctx_t *ctx,
    yyjson_val *object,
    uint32_t object_handle,
    size_t scene_index,
    size_t object_index);

#endif /* NMO_PROJECT_MANIFEST_JSON_INTERNAL_H */
