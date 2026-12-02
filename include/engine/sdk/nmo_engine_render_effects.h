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

/* Parameters that must be read at specific points in rendering are mapped by the
   caller. Active parameter reads can publish values and affect subsequent draws. */
typedef struct nmo_engine_screen_filter_ports {
    int tint;
    int texture;
    int additional_color;
    int source_blend;
    int dest_blend;
    int filter;
} nmo_engine_screen_filter_ports_t;

typedef struct nmo_engine_progress_bar_ports {
    int empty;
    int full;
    int x;
    int y;
    int fraction;
} nmo_engine_progress_bar_ports_t;

typedef struct nmo_engine_sprite_score_ports {
    int x;
    int y;
    int score;
    int first_digit;
} nmo_engine_sprite_score_ports_t;

typedef struct nmo_engine_background_blur_ports {
    int material;
} nmo_engine_background_blur_ports_t;

typedef struct nmo_engine_curve_ports {
    int material;
    int size;
    int texture_scale;
    int offset;
    int up;
    int lighting;
    int tessellation;
    int mode;
} nmo_engine_curve_ports_t;

typedef struct nmo_engine_object_info_ports {
    int local_box;
    int hierarchical_box;
    int box_color;
    int box;
    int vertex_normals;
    int face_normals;
    int sphere;
    int vertex_color;
    int face_color;
    int vertex_size;
    int face_size;
    int vertex_material;
    int face_material;
    int sphere_color;
} nmo_engine_object_info_ports_t;

typedef struct nmo_engine_trail_ports {
    int trail_entity;
    int first_vertex;
    int second_vertex;
    int active;
    int color;
    int texture;
} nmo_engine_trail_ports_t;

typedef struct nmo_engine_marks_ports {
    int depth_bias;
} nmo_engine_marks_ports_t;

typedef struct nmo_engine_vertex_sprites_ports {
    int material;
    int vertex_color;
    int vertex_weight;
    int size;
    int fog;
} nmo_engine_vertex_sprites_ports_t;

typedef struct nmo_engine_reflection_ports {
    int group;
    int normal;
    int masked;
} nmo_engine_reflection_ports_t;

typedef struct nmo_engine_planar_shadow_ports {
    int masked;
    int group;
    int light;
    int color;
    int normal;
} nmo_engine_planar_shadow_ports_t;

typedef struct nmo_engine_projected_shadow_ports {
    int light;
    int min_distance;
    int max_distance;
    int soft;
    int resolution;
} nmo_engine_projected_shadow_ports_t;

typedef struct nmo_engine_render_effect_ports {
    nmo_engine_screen_filter_ports_t screen_filter;
    nmo_engine_progress_bar_ports_t progress_bar;
    nmo_engine_sprite_score_ports_t sprite_score;
    nmo_engine_background_blur_ports_t background_blur;
    nmo_engine_curve_ports_t curve;
    nmo_engine_object_info_ports_t object_info;
    nmo_engine_trail_ports_t trail;
    nmo_engine_marks_ports_t marks;
    nmo_engine_vertex_sprites_ports_t vertex_sprites;
    nmo_engine_reflection_ports_t reflection;
    nmo_engine_planar_shadow_ports_t planar_shadow;
    nmo_engine_projected_shadow_ports_t projected_shadow;
} nmo_engine_render_effect_ports_t;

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
 * Register the render stages and copy the port layout into the engine.
 * Register before invoking the effect operations. Block handles are borrowed
 * for each call. Queued effects follow the lifetime of the engine.
 */
NMO_API nmo_status_t nmo_engine_render_effects_register(nmo_engine_t *engine, const nmo_engine_render_effect_ports_t *ports);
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
NMO_API void nmo_engine_block_trail_update(nmo_engine_block_t *block, float width, float length, const float color[4]);
NMO_API void nmo_engine_block_trail_reset(nmo_engine_block_t *block);
NMO_API void nmo_engine_block_trail_create(nmo_engine_block_t *block);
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
NMO_API bool nmo_engine_block_prepare_projected_shadow(nmo_engine_block_t *block);
NMO_API void nmo_engine_block_remove_projected_shadow(nmo_engine_block_t *block);
NMO_API void nmo_engine_block_update_projected_shadow(nmo_engine_block_t *block, nmo_object_id_t target);
NMO_API int32_t nmo_engine_sprite3d_select_angle(nmo_engine_t *engine, nmo_object_id_t sprite_id, int32_t count, bool mirror);
NMO_API void nmo_engine_object_set_transparency(nmo_engine_t *engine, nmo_object_id_t id, int32_t source,
                                        int32_t dest, float alpha, bool hierarchy);
NMO_API bool nmo_engine_texture_exists(nmo_engine_t *engine, nmo_object_id_t target);

NMO_API nmo_object_id_t nmo_engine_texture_view_camera(const nmo_engine_t *engine, nmo_object_id_t requested);
NMO_API uint32_t nmo_engine_texture_view_options(const nmo_engine_t *engine);

/** Install the main-scene queue for material replacements, flares and stencil volumes. */
NMO_API nmo_status_t nmo_engine_register_scene_draw_queue(nmo_engine_t *engine);
/** Queue a replacement for the selected entity or its mesh. False if the entity is absent. */
NMO_API bool nmo_engine_block_queue_material_replacement(nmo_engine_block_t *block, nmo_object_id_t entity);
NMO_API void nmo_engine_block_queue_lens_flare(nmo_engine_block_t *block);
NMO_API void nmo_engine_block_load_lens_flare(nmo_engine_block_t *block, nmo_object_id_t array);
NMO_API void nmo_engine_block_queue_stencil_volume(nmo_engine_block_t *block);
/** Bake the target fog plane into the group's mesh channels. Returns the behavior result. */
NMO_API int nmo_engine_block_apply_volumetric_fog(nmo_engine_block_t *block, nmo_object_id_t target);
/** Clip the target mesh to the input camera and publish the projected decal. */
NMO_API void nmo_engine_block_create_projected_decal(nmo_engine_block_t *block);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_RENDER_EFFECTS_H */
