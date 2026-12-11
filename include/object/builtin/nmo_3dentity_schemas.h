/**
 * @file nmo_3dentity_schemas.h
 * @brief CK3dEntity schema definitions header
 */

#ifndef NMO_CK3DENTITY_SCHEMAS_H
#define NMO_CK3DENTITY_SCHEMAS_H

#include "object/builtin/nmo_renderobject_schemas.h"
#include "object/nmo_ref.h"
#include "object/nmo_object_struct_defs.h"
#include "object/nmo_object_type_common.h"
#include "core/nmo_math.h"
#include "nmo_types.h"

#define NMO_3DENTITY_SCHEMAS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_3DENTITY_SCHEMAS_API_TIER NMO_API_TIER_PUBLIC_PROTOCOL

#ifdef __cplusplus
extern "C" {
#endif

/* Forward declarations */
typedef struct nmo_arena nmo_arena_t;
typedef struct nmo_chunk nmo_chunk_t;

typedef struct nmo_type_descriptor nmo_type_descriptor_t;

/** moveable_flags of a new entity: PICKABLE | VISIBLE | RENDERCHANNELS | WORLDALIGNED
 *  (RCK3dEntity::RCK3dEntity). */
#define NMO_3DENTITY_CTOR_MOVEABLE_FLAGS 0x0004000Bu

/**
 * @brief CK3dEntity state structure
 * 
 * Represents the deserialized state of a CK3dEntity object.
 */
typedef struct nmo_3dentity_state {
    nmo_renderobject_state_t base; ///< Parent CKRenderObject state

    /* Transform data */
    float world_matrix[16];    ///< 4x4 world transformation matrix
    uint32_t legacy_matrix_prefix;
    uint32_t entity_flags;     ///< CK_3DENTITY flags
    uint32_t moveable_flags;   ///< VX_MOVEABLE flags

    /* Hierarchy and references */
    nmo_ref_t parent;
    nmo_ref_t place;
    int32_t z_order;

    /* Meshes */
    nmo_ref_t current_mesh;
    uint32_t mesh_count;
    nmo_ref_t *mesh_ids;

    /* Animations */
    uint32_t animation_count;
    nmo_ref_t *animation_ids;

    /* Skin data (optional) */
    nmo_3dentity_skin_t *skin;

    /* Chunk presence tracking for strict round-trip */
    uint8_t has_mesh_chunk;
    uint8_t has_animation_chunk;
    uint8_t has_entityndata_chunk;
    uint8_t has_parent_chunk;
    uint8_t has_flags_chunk;
    uint8_t has_matrix_chunk;
} nmo_3dentity_state_t;

NMO_API nmo_status_t nmo_3dentity_deserialize(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_3dentity_serialize(
    const void *instance,
    nmo_chunk_t *out_chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_DECLARE_OBJECT_SCHEMA(nmo_3dentity_vtable, nmo_register_3dentity_type)

NMO_API nmo_status_t nmo_3dentity_prepare_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_3dentity_remap_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

/**
 * @brief Synchronize CK_3DENTITY_*VALID flags and promote legacy pre-v5 layout
 *        flags when modern fields (z_order or place) require NDATA emission.
 */
NMO_API void nmo_3dentity_sync_flags_and_layout(nmo_3dentity_state_t *state);

/* ============================================================================
 * Inline position accessors
 * ============================================================================ */

/**
 * @brief Set the world position of a 3D entity.
 * Modifies translation components (indices 12,13,14) of world_matrix.
 */
static inline void nmo_3dentity_set_position(
    nmo_3dentity_state_t *state, float x, float y, float z)
{
    if (state) {
        state->world_matrix[12] = x;
        state->world_matrix[13] = y;
        state->world_matrix[14] = z;
    }
}

/**
 * @brief Get the world position of a 3D entity.
 */
static inline void nmo_3dentity_get_position(
    const nmo_3dentity_state_t *state, float *x, float *y, float *z)
{
    if (state) {
        if (x) *x = state->world_matrix[12];
        if (y) *y = state->world_matrix[13];
        if (z) *z = state->world_matrix[14];
    }
}

/**
 * @brief The render priority the engine applies for state->z_order.
 *
 * The state keeps the value the file holds; CKSceneGraphNode::SetPriority
 * limits the priority to 10000 in either direction.
 */
static inline int32_t nmo_3dentity_effective_z_order(const nmo_3dentity_state_t *state)
{
    if (state == NULL) return 0;
    if (state->z_order > 10000) return 10000;
    if (state->z_order < -10000) return -10000;
    return state->z_order;
}

#ifdef __cplusplus
}
#endif

#endif /* NMO_CK3DENTITY_SCHEMAS_H */
