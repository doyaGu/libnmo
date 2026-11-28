/** @file nmo_engine_scene_effects.h Scene effects scheduled around the render traversal. */

#ifndef NMO_ENGINE_SCENE_EFFECTS_H
#define NMO_ENGINE_SCENE_EFFECTS_H

#include "engine/nmo_engine_block.h"

#define NMO_ENGINE_SCENE_EFFECTS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_SCENE_EFFECTS_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Install deferred floor projections and prism skies before using their block interfaces. */
NMO_API nmo_status_t nmo_engine_scene_effects_register(nmo_engine_t *engine);

typedef struct nmo_engine_floor_shadow_inputs {
    int texture, zoom, max_height;
} nmo_engine_floor_shadow_inputs_t;

/** Replace the block's floor shadow and remove the previous floor channels. */
NMO_API bool nmo_engine_block_create_rendered_floor_shadow(nmo_engine_block_t *block,
    const char *material_name);
NMO_API void nmo_engine_block_clear_rendered_floor_shadow(nmo_engine_block_t *block);
/** Refresh the shadow during rendering of the next frame. Inputs are resolved during the draw. */
NMO_API void nmo_engine_block_request_floor_shadow(nmo_engine_block_t *block, nmo_object_id_t target,
    nmo_engine_floor_shadow_inputs_t inputs);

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

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_SCENE_EFFECTS_H */
