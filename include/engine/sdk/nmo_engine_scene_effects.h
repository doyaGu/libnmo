/** @file nmo_engine_scene_effects.h Scene effects scheduled around the render traversal. */

#ifndef NMO_ENGINE_SCENE_EFFECTS_H
#define NMO_ENGINE_SCENE_EFFECTS_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_SCENE_EFFECTS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_SCENE_EFFECTS_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Install deferred floor projections and prism skies before using their block interfaces. */
NMO_API nmo_status_t nmo_engine_scene_effects_register(nmo_engine_t *engine);

typedef struct nmo_engine_floor_shadow_params {
    nmo_object_id_t texture;
    float zoom, max_height;
} nmo_engine_floor_shadow_params_t;

typedef nmo_engine_floor_shadow_params_t (*nmo_engine_floor_shadow_read_fn)(nmo_engine_block_t *block);

/** Replace the block's floor shadow and remove the previous floor channels. */
NMO_API bool nmo_engine_block_create_rendered_floor_shadow(nmo_engine_block_t *block,
    const char *material_name);
NMO_API void nmo_engine_block_clear_rendered_floor_shadow(nmo_engine_block_t *block);
/**
 * Refresh the shadow during rendering of the next frame.
 * Keep the callback loaded while the engine or its checkpoints can invoke it.
 */
NMO_API void nmo_engine_block_request_floor_shadow(nmo_engine_block_t *block, nmo_object_id_t target,
    nmo_engine_floor_shadow_read_fn read);

typedef struct nmo_engine_floor_projection nmo_engine_floor_projection_t;
typedef void (*nmo_engine_floor_projection_draw_fn)(nmo_engine_block_t *block);
typedef void (*nmo_engine_floor_projection_point_fn)(nmo_engine_block_t *block, int index,
    const nmo_vector_t *point);

typedef struct nmo_engine_floor_projection_previous {
    nmo_object_id_t material, first_floor;
} nmo_engine_floor_projection_previous_t;

typedef struct nmo_engine_floor_projection_view {
    nmo_vector_t light_offset;
    nmo_vector2_t size;
    int32_t source_blend, dest_blend;
} nmo_engine_floor_projection_view_t;

/** Borrow the block's region-owned projection state for the current call. */
NMO_API nmo_engine_floor_projection_t *nmo_engine_block_floor_projection(nmo_engine_block_t *block);
/**
 * Set up the material and register the callback in block initialization order.
 * Keep the callback loaded while the engine or its checkpoints can invoke it.
 */
NMO_API nmo_engine_floor_projection_t *nmo_engine_block_prepare_floor_projection(nmo_engine_block_t *block,
    const char *material_name, nmo_engine_floor_projection_draw_fn draw, bool reset);
/** Queue one pre-render call for the next frame, or withdraw the pending call. */
NMO_API void nmo_engine_block_request_floor_projection(nmo_engine_block_t *block,
    nmo_engine_floor_projection_t *projection, bool enabled);
NMO_API void nmo_engine_floor_projection_clear(nmo_engine_t *engine, nmo_engine_floor_projection_t *projection);
/** Capture the previous first receiver before active reads or flow changes. */
NMO_API nmo_engine_floor_projection_previous_t nmo_engine_floor_projection_previous(nmo_engine_t *engine,
    const nmo_engine_floor_projection_t *projection);
NMO_API void nmo_engine_floor_projection_clear_first(nmo_engine_t *engine,
    nmo_engine_floor_projection_previous_t previous);
NMO_API void nmo_engine_floor_projection_set_texture(nmo_engine_t *engine,
    nmo_engine_floor_projection_t *projection, nmo_object_id_t texture);
/** Project onto visible floors; publish the center and four corners inline for each floor. */
NMO_API void nmo_engine_block_project_floor_shadow(nmo_engine_block_t *block,
    nmo_engine_floor_projection_t *projection, nmo_object_id_t target,
    nmo_engine_floor_projection_previous_t previous, const nmo_engine_floor_projection_view_t *view,
    nmo_engine_floor_projection_point_fn publish);

NMO_API void nmo_engine_set_antialiasing(nmo_engine_t *engine, bool enabled);
NMO_API void nmo_engine_clip_scene_visibility(nmo_engine_t *engine, nmo_object_id_t camera);
NMO_API void nmo_engine_show_scene_entities(nmo_engine_t *engine);
/** Register the scene stencil shadow volumes manager if not already installed. */
NMO_API nmo_status_t nmo_engine_stencil_shadows_register(nmo_engine_t *engine);

typedef struct nmo_engine_shadow_plane_params {
    nmo_object_id_t texture;
    int32_t source_blend, dest_blend;
} nmo_engine_shadow_plane_params_t;

typedef nmo_engine_shadow_plane_params_t (*nmo_engine_shadow_plane_read_fn)(nmo_engine_block_t *block);

/** Enable the floor-shadow pre-render callback using the shadow-plane block's reader and local corners. */
NMO_API void nmo_engine_block_show_shadow_plane(nmo_engine_block_t *block, nmo_object_id_t entity, bool show,
    nmo_engine_shadow_plane_read_fn read);
NMO_API bool nmo_engine_project_shadow_plane(nmo_engine_t *engine, nmo_object_id_t entity,
    nmo_object_id_t light, const float size[2], float corners[12]);

#define NMO_ENGINE_SHADOW_MAP_WORDS 115

typedef struct nmo_engine_shadow_mapping_state {
    uint32_t words[NMO_ENGINE_SHADOW_MAP_WORDS];
} nmo_engine_shadow_mapping_state_t;

typedef struct nmo_engine_shadow_mapping_params {
    nmo_object_id_t light, texture;
    float size[2];
    int32_t source_blend, dest_blend;
} nmo_engine_shadow_mapping_params_t;

NMO_API void nmo_engine_prepare_shadow_mapping(nmo_engine_t *engine, nmo_engine_shadow_mapping_state_t *state);
NMO_API void nmo_engine_remove_shadow_mapping(nmo_engine_t *engine, const nmo_engine_shadow_mapping_state_t *state);
NMO_API void nmo_engine_update_shadow_mapping(nmo_engine_t *engine, nmo_object_id_t entity,
    const nmo_engine_shadow_mapping_params_t *params, nmo_engine_shadow_mapping_state_t *state);

typedef struct nmo_engine_toolbox_lens_flare_params {
    float multiplier[2];
    nmo_object_id_t texture;
} nmo_engine_toolbox_lens_flare_params_t;

typedef struct nmo_engine_toolbox_lens_flare_blend {
    int32_t source_blend, dest_blend;
} nmo_engine_toolbox_lens_flare_blend_t;

typedef struct nmo_engine_toolbox_lens_flare_callbacks {
    nmo_engine_toolbox_lens_flare_params_t (*read_params)(nmo_engine_block_t *block);
    nmo_engine_toolbox_lens_flare_blend_t (*read_blend)(nmo_engine_block_t *block);
} nmo_engine_toolbox_lens_flare_callbacks_t;

NMO_API void nmo_engine_block_prepare_lens_flare(nmo_engine_block_t *block);
NMO_API void nmo_engine_block_show_lens_flare(nmo_engine_block_t *block, nmo_object_id_t entity, bool show,
    const nmo_engine_toolbox_lens_flare_callbacks_t *callbacks);
NMO_API void nmo_engine_block_read_lens_flares(nmo_engine_block_t *block, nmo_object_id_t array);

typedef struct nmo_engine_stencil_shadow_state {
    nmo_object_id_t sprite, material;
    int32_t caster_count;
} nmo_engine_stencil_shadow_state_t;

NMO_API int32_t nmo_engine_block_queue_stencil_shadow(nmo_engine_block_t *block, nmo_object_id_t light,
    float out_light_matrix[16]);
NMO_API bool nmo_engine_block_prepare_stencil_shadow(nmo_engine_block_t *block, const float color[4],
    nmo_engine_stencil_shadow_state_t *out_state);
NMO_API void nmo_engine_block_update_stencil_shadow(nmo_engine_block_t *block, nmo_object_id_t light,
    int32_t light_type, bool include_fixed);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_SCENE_EFFECTS_H */
