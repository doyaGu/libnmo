/** @file nmo_engine_render_effects.h Render effects and their runtime inputs. */

#ifndef NMO_ENGINE_RENDER_EFFECTS_H
#define NMO_ENGINE_RENDER_EFFECTS_H

#include "engine/sdk/nmo_engine_block.h"
#include "core/nmo_math.h"

#define NMO_ENGINE_RENDER_EFFECTS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_RENDER_EFFECTS_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/* Parameters that must be read at specific points in rendering are read via
   caller-supplied callbacks. Active parameter reads can publish values and
   affect subsequent draws. */
typedef struct nmo_engine_screen_filter_params {
    float tint[4];
    nmo_object_id_t texture;
    float additional_color[4];
    int32_t source_blend;
    int32_t dest_blend;
    bool nearest;
} nmo_engine_screen_filter_params_t;

typedef nmo_engine_screen_filter_params_t (*nmo_engine_screen_filter_read_fn)(nmo_engine_block_t *block);

typedef struct nmo_engine_progress_bar_params {
    nmo_object_id_t empty;
    nmo_object_id_t full;
    int32_t x;
    int32_t y;
    float fraction;
} nmo_engine_progress_bar_params_t;

typedef nmo_engine_progress_bar_params_t (*nmo_engine_progress_bar_read_fn)(nmo_engine_block_t *block);

typedef struct nmo_engine_sprite_score_params {
    int32_t x;
    int32_t y;
    int32_t score;
    nmo_object_id_t digits[10];
} nmo_engine_sprite_score_params_t;

typedef nmo_engine_sprite_score_params_t (*nmo_engine_sprite_score_read_fn)(nmo_engine_block_t *block);

typedef nmo_object_id_t (*nmo_engine_background_blur_read_fn)(nmo_engine_block_t *block);

typedef struct nmo_engine_curve_params {
    nmo_object_id_t material;
    float size[2];
    float texture_scale[2];
    float offset;
    nmo_vector_t up;
    bool lighting;
    int32_t tessellation;
    int32_t mode;
} nmo_engine_curve_params_t;

typedef nmo_engine_curve_params_t (*nmo_engine_curve_read_fn)(nmo_engine_block_t *block);

typedef struct nmo_engine_object_info_box_params {
    bool local;
    bool hierarchical;
} nmo_engine_object_info_box_params_t;

typedef struct nmo_engine_object_info_normals_params {
    float color[4];
    float size;
    nmo_object_id_t material;
} nmo_engine_object_info_normals_params_t;

typedef struct nmo_engine_object_info_callbacks {
    bool (*show_box)(nmo_engine_block_t *block);
    nmo_engine_object_info_box_params_t (*read_box)(nmo_engine_block_t *block);
    void (*read_box_color)(nmo_engine_block_t *block, float color[4]);
    bool (*show_normals)(nmo_engine_block_t *block, bool faces);
    nmo_engine_object_info_normals_params_t (*read_normals)(nmo_engine_block_t *block, bool faces);
    bool (*show_sphere)(nmo_engine_block_t *block);
    void (*read_sphere_color)(nmo_engine_block_t *block, float color[4]);
} nmo_engine_object_info_callbacks_t;

typedef float (*nmo_engine_marks_depth_bias_fn)(nmo_engine_block_t *block);

typedef struct nmo_engine_vertex_sprites_config {
    nmo_object_id_t material;
    bool vertex_color;
    bool vertex_weight;
} nmo_engine_vertex_sprites_config_t;

typedef struct nmo_engine_vertex_sprites_callbacks {
    nmo_engine_vertex_sprites_config_t (*read_config)(nmo_engine_block_t *block);
    float (*read_size)(nmo_engine_block_t *block);
    bool (*read_fog)(nmo_engine_block_t *block);
} nmo_engine_vertex_sprites_callbacks_t;

typedef struct nmo_engine_reflection_params {
    int32_t group;
    nmo_vector_t normal;
    bool masked;
} nmo_engine_reflection_params_t;

typedef nmo_engine_reflection_params_t (*nmo_engine_reflection_read_fn)(nmo_engine_block_t *block);

typedef struct nmo_engine_planar_shadow_params {
    bool masked;
    int32_t group;
    nmo_object_id_t light;
    float color[4];
    nmo_vector_t normal;
} nmo_engine_planar_shadow_params_t;

typedef nmo_engine_planar_shadow_params_t (*nmo_engine_planar_shadow_read_fn)(nmo_engine_block_t *block);

typedef struct nmo_engine_render_effect_callbacks {
    nmo_engine_screen_filter_read_fn screen_filter;
    nmo_engine_progress_bar_read_fn progress_bar;
    nmo_engine_sprite_score_read_fn sprite_score;
    nmo_engine_background_blur_read_fn background_blur;
    nmo_engine_curve_read_fn curve;
    nmo_engine_object_info_callbacks_t object_info;
    nmo_engine_marks_depth_bias_fn marks_depth_bias;
    nmo_engine_vertex_sprites_callbacks_t vertex_sprites;
    nmo_engine_reflection_read_fn reflection;
    nmo_engine_planar_shadow_read_fn planar_shadow;
} nmo_engine_render_effect_callbacks_t;

typedef struct nmo_engine_trail_state {
    nmo_object_id_t entity;
    int32_t first_vertex;
    int32_t second_vertex;
} nmo_engine_trail_state_t;

typedef struct nmo_engine_projected_shadow_params {
    nmo_object_id_t light;
    float min_distance;
    float max_distance;
    bool soft;
} nmo_engine_projected_shadow_params_t;

typedef struct nmo_engine_lens_flare_params {
    float multiplier[2];
    nmo_object_id_t texture;
} nmo_engine_lens_flare_params_t;

typedef nmo_engine_lens_flare_params_t (*nmo_engine_lens_flare_read_fn)(nmo_engine_block_t *block);

typedef struct nmo_engine_stencil_volume_params {
    float range;
    bool show_volumes;
    bool penetrate;
} nmo_engine_stencil_volume_params_t;

typedef struct nmo_engine_stencil_volume_callbacks {
    nmo_object_id_t (*read_material)(nmo_engine_block_t *block);
    nmo_engine_stencil_volume_params_t (*read_params)(nmo_engine_block_t *block);
    void (*write_occluders)(nmo_engine_block_t *block, int32_t occluders);
} nmo_engine_stencil_volume_callbacks_t;

typedef struct nmo_engine_projected_decal_params {
    nmo_object_id_t camera;
    nmo_object_id_t material;
    float offset;
    bool cull;
    bool prelit;
    bool whole;
    bool make_uvs;
    bool dynamic;
} nmo_engine_projected_decal_params_t;

typedef struct nmo_engine_surface_mark {
    nmo_vector_t point, normal;
    nmo_object_id_t reference, material;
    float color[4], uv[4];
    float size, lifespan, fade_time, offset;
    bool band, end_band;
} nmo_engine_surface_mark_t;

typedef struct nmo_engine_texture_view {
    nmo_object_id_t camera, background_texture;
    uint32_t background_color, render_options;
    bool cube_faces, explicit_camera, face_by_face;
} nmo_engine_texture_view_t;

/**
 * Register the render stages and bind the static-const reader callbacks.
 * Register before invoking the effect operations. Block handles are borrowed
 * for each call. Queued effects follow the lifetime of the engine.
 * Keep the callback vtable loaded for the lifetime of the engine and its checkpoints.
 */
NMO_API nmo_status_t nmo_engine_render_effects_register(nmo_engine_t *engine, const nmo_engine_render_effect_callbacks_t *callbacks);
NMO_API void nmo_engine_block_show_filter(nmo_engine_block_t *block, bool drawn);
NMO_API void nmo_engine_block_show_progress(nmo_engine_block_t *block, bool drawn);
NMO_API void nmo_engine_block_show_score(nmo_engine_block_t *block, bool drawn);
NMO_API void nmo_engine_block_queue_curve(nmo_engine_block_t *block, nmo_object_id_t target, bool drawn);
NMO_API void nmo_engine_block_queue_object_info(nmo_engine_block_t *block);
NMO_API void nmo_engine_block_queue_marks(nmo_engine_block_t *block);
NMO_API void nmo_engine_block_show_background_blur(nmo_engine_block_t *block, bool on);
NMO_API bool nmo_engine_block_prepare_floor_shadow(nmo_engine_block_t *block);
NMO_API void nmo_engine_block_remove_floor_shadow(nmo_engine_block_t *block);
NMO_API void nmo_engine_block_floor_shadow_texture(nmo_engine_block_t *block, nmo_object_id_t texture);
NMO_API void nmo_engine_block_place_floor_shadow(nmo_engine_block_t *block, nmo_object_id_t owner, float depth, float distance);
NMO_API bool nmo_engine_trail_can_create(nmo_engine_t *engine, nmo_object_id_t owner);
NMO_API bool nmo_engine_trail_create(nmo_engine_t *engine, nmo_object_id_t owner,
    const float color[4], nmo_engine_trail_state_t *out_state);
NMO_API void nmo_engine_trail_reset(nmo_engine_t *engine, nmo_object_id_t owner,
    const nmo_engine_trail_state_t *state);
NMO_API bool nmo_engine_trail_can_update(nmo_engine_t *engine, nmo_object_id_t owner,
    const nmo_engine_trail_state_t *state, bool *out_has_material);
NMO_API void nmo_engine_trail_update(nmo_engine_t *engine, nmo_object_id_t owner,
    const nmo_engine_trail_state_t *state, float width, float length,
    const float color[4], nmo_object_id_t texture);
NMO_API bool nmo_engine_block_prepare_marks(nmo_engine_block_t *block);
NMO_API void nmo_engine_block_clear_marks(nmo_engine_block_t *block);
NMO_API void nmo_engine_block_resize_marks(nmo_engine_block_t *block, int32_t capacity);
NMO_API void nmo_engine_block_draw_marks_after_entity(nmo_engine_block_t *block, nmo_object_id_t entity);
NMO_API void nmo_engine_block_add_mark(nmo_engine_block_t *block, const nmo_engine_surface_mark_t *mark);
NMO_API void nmo_engine_block_draw_vertex_sprites(nmo_engine_block_t *block, nmo_object_id_t target, bool draw);
NMO_API nmo_object_id_t nmo_engine_vertex_sprite_material_create(nmo_engine_t *engine);
NMO_API bool nmo_engine_block_prepare_motion_trail(nmo_engine_block_t *block, nmo_object_id_t target);
NMO_API void nmo_engine_block_draw_motion_trail(nmo_engine_block_t *block, nmo_object_id_t target, bool draw);
NMO_API void nmo_engine_block_sample_motion_trail(nmo_engine_block_t *block, nmo_object_id_t target, int32_t n);
NMO_API void nmo_engine_block_queue_reflection(nmo_engine_block_t *block, nmo_object_id_t target);
NMO_API void nmo_engine_block_queue_planar_shadow(nmo_engine_block_t *block, nmo_object_id_t target, bool masked);
NMO_API bool nmo_engine_queue_texture_view(nmo_engine_t *engine, nmo_object_id_t target, const nmo_engine_texture_view_t *view);
NMO_API bool nmo_engine_block_prepare_projected_shadow(nmo_engine_block_t *block, int32_t resolution);
NMO_API void nmo_engine_block_remove_projected_shadow(nmo_engine_block_t *block);
NMO_API bool nmo_engine_projected_shadow_has_receivers(const nmo_engine_t *engine);
NMO_API void nmo_engine_block_update_projected_shadow(nmo_engine_block_t *block, nmo_object_id_t target,
    const nmo_engine_projected_shadow_params_t *params);
NMO_API int32_t nmo_engine_sprite3d_select_angle(nmo_engine_t *engine, nmo_object_id_t sprite_id, int32_t count, bool mirror);
NMO_API void nmo_engine_object_set_transparency(nmo_engine_t *engine, nmo_object_id_t id, int32_t source,
                                        int32_t dest, float alpha, bool hierarchy);
NMO_API bool nmo_engine_texture_exists(nmo_engine_t *engine, nmo_object_id_t target);

NMO_API nmo_object_id_t nmo_engine_texture_view_camera(const nmo_engine_t *engine, nmo_object_id_t requested);
NMO_API uint32_t nmo_engine_texture_view_options(const nmo_engine_t *engine);

/** Install the main-scene queue for material replacements, flares and stencil volumes. */
NMO_API nmo_status_t nmo_engine_register_scene_draw_queue(nmo_engine_t *engine);
/** Queue a replacement for the selected entity (0 for mesh-wide) and its mesh. */
NMO_API bool nmo_engine_queue_material_replacement(nmo_engine_t *engine, nmo_object_id_t entity,
    nmo_object_id_t mesh, nmo_object_id_t from_material, nmo_object_id_t to_material);
NMO_API void nmo_engine_block_queue_lens_flare(nmo_engine_block_t *block, nmo_engine_lens_flare_read_fn read);
NMO_API void nmo_engine_block_load_lens_flare(nmo_engine_block_t *block, nmo_object_id_t array);
NMO_API void nmo_engine_block_queue_stencil_volume(nmo_engine_block_t *block,
    const nmo_engine_stencil_volume_callbacks_t *callbacks);
/** Bake the target fog plane into the group's mesh channels. Returns the behavior result. */
NMO_API int nmo_engine_apply_volumetric_fog(nmo_engine_t *engine, nmo_object_id_t target,
    nmo_object_id_t material, float density, nmo_object_id_t group);
/** Clip the target mesh to the input camera and publish the projected decal. Returns the created entity ID or 0. */
NMO_API nmo_object_id_t nmo_engine_create_projected_decal(nmo_engine_t *engine, nmo_object_id_t target,
    const nmo_engine_projected_decal_params_t *params);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_RENDER_EFFECTS_H */
