/** @file nmo_engine_lightmap.h Runtime lightmap baking and display. */

#ifndef NMO_ENGINE_LIGHTMAP_H
#define NMO_ENGINE_LIGHTMAP_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_LIGHTMAP_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_LIGHTMAP_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

NMO_API nmo_status_t nmo_engine_register_lightmap_manager(nmo_engine_t *engine);
/** Allocate the block's lightmap state if needed. */
NMO_API bool nmo_engine_block_prepare_lightmap(nmo_engine_block_t *block);
/** Replace the generated maps. Evaluate and collect each group in receiver, occluder, light order. */
NMO_API void nmo_engine_block_bake_lightmap(nmo_engine_block_t *block,
    float density, float threshold, int32_t samples, int32_t blur);
/** Restore saved maps from the block's chunk local. */
NMO_API void nmo_engine_block_load_lightmap(nmo_engine_block_t *block, int chunk_local);
/** Draw the prepared maps after their entities this frame. */
NMO_API void nmo_engine_block_draw_lightmap(nmo_engine_block_t *block, bool show_polygons, int opacity_input);
/** Make mesh objects with a lightmap channel and release the temporary maps. */
NMO_API void nmo_engine_block_materialize_lightmap(nmo_engine_block_t *block);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_LIGHTMAP_H */
