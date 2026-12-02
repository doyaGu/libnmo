/** @file nmo_engine_sky.h Camera-centered sky meshes and rendering. */

#ifndef NMO_ENGINE_SKY_H
#define NMO_ENGINE_SKY_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_SKY_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_SKY_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef enum nmo_engine_sky_kind {
    NMO_ENGINE_SKY_TEXTURED,
    NMO_ENGINE_SKY_CLOUDS,
    NMO_ENGINE_SKY_CUBEMAP
} nmo_engine_sky_kind_t;

typedef struct nmo_engine_sky_blend {
    int32_t source, destination;
} nmo_engine_sky_blend_t;

/** Install the sky renderer in manager order. */
NMO_API nmo_status_t nmo_engine_sky_register(nmo_engine_t *engine);
/**
 * Create or replace the block's sky. The sky starts hidden and disabled.
 * Return NMO_ERR_NOMEM when the sky entry cannot be reserved, or
 * NMO_ERR_INVALID_STATE when its mesh cannot be registered.
 */
NMO_API nmo_status_t nmo_engine_block_create_sky(nmo_engine_block_t *block,
    nmo_engine_sky_kind_t kind, const char *mesh_name);
/** Create one clamped face material and assign its texture. */
NMO_API void nmo_engine_block_create_sky_face(nmo_engine_block_t *block, int face,
    const char *name, nmo_object_id_t texture);
/** Return a sky cube face's live material ID, or 0 when absent or a cubemap sky. */
NMO_API nmo_object_id_t nmo_engine_block_sky_face_material(const nmo_engine_block_t *block, int face);
/** Refresh the six face textures in order. A null blend leaves the blend factors unchanged. */
NMO_API void nmo_engine_block_update_sky_textures(nmo_engine_block_t *block,
    const nmo_object_id_t textures[6], const nmo_engine_sky_blend_t *blend);
/** True when the block has a cubemap sky with a live mesh. */
NMO_API bool nmo_engine_block_has_sky_cubemap_mesh(const nmo_engine_block_t *block);
/** Assign a material to the cube map mesh's single slot. */
NMO_API void nmo_engine_block_set_sky_material(nmo_engine_block_t *block, nmo_object_id_t material);

/** Set projection widening, capped at 1. Return false when the sky is absent. */
NMO_API bool nmo_engine_block_set_sky_distortion(nmo_engine_block_t *block, float distortion);
/** Use the entity's orientation when present. Pass 0 for world axes. */
NMO_API void nmo_engine_block_set_sky_orientation(nmo_engine_block_t *block, nmo_object_id_t entity);
/** Set the uniform scale used when the sky has no orientation entity. */
NMO_API void nmo_engine_block_set_sky_scale(nmo_engine_block_t *block, float scale);
/** Set the cube map's sky mapping for its draw only. */
NMO_API void nmo_engine_block_set_sky_mapping(nmo_engine_block_t *block, bool enabled);
/** Update packed vertex and specular colors, invalidating the mesh only when they change. */
NMO_API void nmo_engine_block_set_sky_colors(nmo_engine_block_t *block, uint32_t argb,
    uint32_t specular);

/** Enable and show a sky, or disable and hide it. */
NMO_API void nmo_engine_block_set_sky_enabled(nmo_engine_block_t *block, bool enabled);
/** Show or hide a sky without changing whether it is enabled. */
NMO_API void nmo_engine_block_show_sky(nmo_engine_block_t *block, bool shown);
/** Show the sky again if it remains enabled. */
NMO_API void nmo_engine_block_refresh_sky_visibility(nmo_engine_block_t *block);

typedef struct nmo_engine_sky_prism_geometry {
    int32_t sides;
    bool top, bottom, square_sides;
    float radius, side_height, y;
} nmo_engine_sky_prism_geometry_t;

/** Reserve the prism before reading its active geometry inputs. */
NMO_API bool nmo_engine_block_reserve_sky_prism(nmo_engine_block_t *block);
NMO_API void nmo_engine_block_set_sky_prism_distortion(nmo_engine_block_t *block, float distortion);
NMO_API void nmo_engine_block_set_sky_prism_orientation(nmo_engine_block_t *block, nmo_object_id_t orientation);
NMO_API void nmo_engine_block_build_sky_prism(nmo_engine_block_t *block, const char *name,
    const nmo_engine_sky_prism_geometry_t *geometry);
/** True when the block has a prism sky with a live mesh. */
NMO_API bool nmo_engine_block_has_sky_prism_mesh(const nmo_engine_block_t *block);
/** Number of material groups on the prism sky mesh, or 0 when absent. */
NMO_API int32_t nmo_engine_block_sky_prism_material_count(const nmo_engine_block_t *block);
/** Assign one material group on the prism sky mesh. */
NMO_API bool nmo_engine_block_set_sky_prism_material(nmo_engine_block_t *block, int32_t index,
    nmo_object_id_t material);
/** Assign materials in face order. False when the prism cannot be drawn. */
NMO_API bool nmo_engine_block_update_sky_prism_materials(nmo_engine_block_t *block,
    const nmo_object_id_t *materials, int32_t count);
NMO_API void nmo_engine_block_color_sky_prism(nmo_engine_block_t *block, uint32_t color);
NMO_API void nmo_engine_block_show_sky_prism(nmo_engine_block_t *block, bool shown);
NMO_API void nmo_engine_block_forget_sky_prism(nmo_engine_block_t *block);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_SKY_H */
