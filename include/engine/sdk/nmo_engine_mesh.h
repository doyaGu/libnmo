/** @file nmo_engine_mesh.h Editing runtime mesh colors, materials and UVs. */

#ifndef NMO_ENGINE_MESH_H
#define NMO_ENGINE_MESH_H

#include "engine/nmo_engine_render.h"
#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_MESH_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_MESH_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Resolve an editable runtime copy of the mesh. */
NMO_API bool nmo_engine_mesh_prepare(nmo_engine_t *engine, nmo_object_id_t mesh);
/** Color a 3D sprite's material or the vertices of the entity's current mesh. */
NMO_API bool nmo_engine_entity_set_prelit_colors(nmo_engine_t *engine, nmo_object_id_t entity,
                                                 uint32_t diffuse, uint32_t specular);
/** Apply a material to all faces when `replaced` is 0, or replace that material. */
NMO_API void nmo_engine_mesh_set_material(nmo_engine_t *engine, nmo_object_id_t mesh,
                                          nmo_object_id_t replaced, nmo_object_id_t material);
NMO_API bool nmo_engine_mesh_set_lighting_mode(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t mode);
NMO_API void nmo_engine_mesh_set_flag(nmo_engine_t *engine, nmo_object_id_t mesh, uint32_t flag,
                                      bool enabled);

NMO_API bool nmo_engine_mesh_has_channel(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel);
NMO_API int32_t nmo_engine_mesh_add_material_channel(nmo_engine_t *engine, nmo_object_id_t mesh,
                                                     nmo_object_id_t material);
NMO_API void nmo_engine_mesh_remove_material_channel(nmo_engine_t *engine, nmo_object_id_t mesh,
                                                     int32_t channel, nmo_object_id_t material);
NMO_API void nmo_engine_mesh_set_channel_active(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel,
                                                bool active);
NMO_API void nmo_engine_mesh_set_channel_blend(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel,
                                               bool source, int32_t blend);
NMO_API void nmo_engine_mesh_set_channel_material(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel,
                                                  nmo_object_id_t material);
/** Publish a group of material-channel edits to render consumers. */
NMO_API void nmo_engine_mesh_channels_changed(nmo_engine_t *engine, nmo_object_id_t mesh);

/** Scroll the base UVs, removing the whole part of the first vertex's UV. */
NMO_API bool nmo_engine_mesh_scroll_uv(nmo_engine_t *engine, nmo_object_id_t mesh,
                                       const nmo_vector2_t *offset);
/** Return the number of editable UV pairs or 0 when the channel has no UVs. -1 selects base UVs. */
NMO_API int32_t nmo_engine_mesh_uv_count(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel);
/** Copy the base UV stream to the caller's buffer. */
NMO_API bool nmo_engine_mesh_read_base_uv(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_vector2_t *uv,
                                          size_t count);
NMO_API void nmo_engine_mesh_copy_uv(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel,
                                     nmo_object_id_t source, int32_t source_channel,
                                     const nmo_vector2_t *tile);
NMO_API void nmo_engine_mesh_sway_uv(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel,
                                     const void *base_uv, size_t size, const nmo_vector2_t *amplitude,
                                     float time, float velocity);

/** Return the number of channels in the mesh object, or -1 when it is absent. */
NMO_API int32_t nmo_engine_mesh_authored_channel_count(const nmo_engine_t *engine, nmo_object_id_t mesh);

typedef nmo_vector2_t (*nmo_engine_uv_amplitude_fn)(nmo_engine_block_t *block);

/**
 * Sway the available UVs saved in a block local, using double-precision phase
 * and trigonometry. Read amplitudes once the destination UV stream is prepared.
 */
NMO_API void nmo_engine_block_sway_saved_uv(nmo_engine_block_t *block, nmo_object_id_t mesh,
    int32_t channel, int base_local, float time, float velocity, nmo_engine_uv_amplitude_fn amplitudes);

typedef enum nmo_engine_uv_mapping {
    NMO_ENGINE_UV_CYLINDRICAL,
    NMO_ENGINE_UV_SPHERICAL,
    NMO_ENGINE_UV_PLANAR,
} nmo_engine_uv_mapping_t;

/** Project the mesh's vertices in the given reference frame. A zero reference means world space. */
NMO_API void nmo_engine_mesh_map_uv(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel,
                                    nmo_object_id_t entity, nmo_object_id_t reference,
                                    const nmo_vector2_t *tile, nmo_engine_uv_mapping_t mapping, bool limit);

typedef struct nmo_engine_uv_projection {
    nmo_matrix_t transform;
    bool perspective;
} nmo_engine_uv_projection_t;

/** Capture the current camera's projection of an entity for subsequent UV writes. */
NMO_API bool nmo_engine_entity_uv_projection(nmo_engine_t *engine, nmo_object_id_t entity,
                                             nmo_engine_uv_projection_t *projection);
NMO_API void nmo_engine_mesh_map_screen_uv(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel,
                                           const nmo_engine_uv_projection_t *projection,
                                           const nmo_rect_t *rect, float rotation);
/** Check whether the faces use exactly one non-default material. */
NMO_API bool nmo_engine_mesh_has_single_material(nmo_engine_t *engine, nmo_object_id_t mesh);
/** Draw the entity's projected mesh in screen space, without perspective correction for its UVs. */
NMO_API void nmo_engine_draw_screen_mapped_mesh(nmo_engine_t *engine, nmo_object_id_t entity,
                                                const nmo_rect_t *rect, float rotation);

NMO_API bool nmo_engine_block_reflect_mesh_uvs(nmo_engine_block_t *block, nmo_object_id_t entity, int camera_input);
NMO_API void nmo_engine_block_map_mesh_uvs(nmo_engine_block_t *block, int32_t channel, bool planar,
    float angle, const float offset[2], const float tile[2]);
NMO_API bool nmo_engine_block_refract_mesh_uvs(nmo_engine_block_t *block, nmo_object_id_t entity,
    nmo_object_id_t camera, int32_t channel, float depth, float factor);
NMO_API void nmo_engine_block_bump_mesh_uvs(nmo_engine_block_t *block, int32_t channel, nmo_vector_t light_position,
    float emboss, bool capture, int base_local);
NMO_API int32_t nmo_engine_block_prepare_cel_shading(nmo_engine_block_t *block, const float color[4],
    int outline_input, int normals_local);
NMO_API void nmo_engine_block_map_cel_shading(nmo_engine_block_t *block, int32_t channel,
    nmo_vector_t light_position, int normals_local);
NMO_API nmo_status_t nmo_engine_block_prepare_anisotropic_mapping(nmo_engine_block_t *block,
    int32_t size, const float color[4], bool metal, int32_t mapping, float scale, int base_local);
NMO_API void nmo_engine_block_map_anisotropic_shading(nmo_engine_block_t *block, nmo_object_id_t camera,
    nmo_object_id_t light, int base_local);
NMO_API void nmo_engine_remove_anisotropic_mapping(nmo_engine_t *engine, nmo_object_id_t entity);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_MESH_H */
