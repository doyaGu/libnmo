/**
 * @file project_plan_internal.h
 * @brief Internal structures and helpers shared across project plan units.
 */

#ifndef NMO_PROJECT_PLAN_INTERNAL_H
#define NMO_PROJECT_PLAN_INTERNAL_H

#include "project/nmo_project_plan.h"
#include "project/nmo_asset_plan.h"
#include "project/nmo_scene_authoring.h"
#include "project/nmo_script_authoring.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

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

/* Shared memory & container helpers (project_plan.c) */
char *project_plan_strdup(const char *src);
nmo_status_t project_plan_dup_opt_string(
    const char *src,
    char **out_dst,
    const char *err_msg);
nmo_status_t project_plan_replace_string(
    char **slot,
    const char *value,
    const char *err_msg);
nmo_status_t project_plan_grow_array(
    void **items,
    size_t *capacity,
    size_t count,
    size_t elem_size,
    size_t initial_capacity,
    const char *err_msg);
project_scene_record_t *project_plan_find_scene(
    nmo_project_plan_t *plan,
    uint32_t scene_handle);
project_group_record_t *project_plan_find_group(
    nmo_project_plan_t *plan,
    uint32_t group_handle);

/* Objects & scripts (project_plan_objects.c) */
void project_plan_free_fields(
    nmo_object_field_edit_t *fields,
    size_t field_count);
nmo_status_t project_plan_clone_fields(
    const nmo_object_field_edit_t *src_fields,
    size_t field_count,
    nmo_object_field_edit_t **out_fields);
void project_plan_free_animation_controllers(
    nmo_objanim_controller_t *controllers,
    size_t controller_count);
nmo_status_t project_plan_clone_animation_controllers(
    const nmo_objanim_controller_t *src_controllers,
    size_t controller_count,
    nmo_objanim_controller_t **out_controllers);
void project_plan_free_animation_morph_keys(
    nmo_objanim_morph_key_t *morph_keys,
    size_t morph_key_count);
nmo_status_t project_plan_clone_animation_morph_keys(
    const nmo_objanim_morph_key_t *src_morph_keys,
    size_t morph_key_count,
    nmo_objanim_morph_key_t **out_morph_keys);
void project_plan_free_script_steps(
    project_script_step_record_t *steps,
    size_t step_count);
project_object_record_t *project_plan_find_object(
    nmo_project_plan_t *plan,
    uint32_t object_handle);
bool project_plan_has_object_handle(
    const nmo_project_plan_t *plan,
    uint32_t object_handle);
project_script_record_t *project_plan_find_script(
    nmo_project_plan_t *plan,
    uint32_t script_handle);
const project_script_record_t *project_plan_find_script_const(
    const nmo_project_plan_t *plan,
    uint32_t script_handle);

/* Assets & materials (project_plan_assets.c) */
void project_plan_free_material_specs(
    nmo_project_material_spec_t *specs,
    size_t count);
void project_plan_free_assets(
    project_asset_record_t *assets,
    size_t asset_count);
nmo_status_t project_plan_find_or_add_asset(
    nmo_project_plan_t *plan,
    uint32_t object_handle,
    project_asset_record_t **out_asset);
const project_asset_record_t *project_plan_find_asset_const(
    const nmo_project_plan_t *plan,
    uint32_t object_handle);
nmo_status_t project_plan_clone_material_spec(
    const nmo_project_material_spec_t *src,
    nmo_project_material_spec_t *dst);
nmo_status_t project_plan_append_material_spec(
    nmo_project_material_spec_t **items,
    size_t *count,
    size_t *capacity,
    const nmo_project_material_spec_t *spec);

#endif /* NMO_PROJECT_PLAN_INTERNAL_H */
