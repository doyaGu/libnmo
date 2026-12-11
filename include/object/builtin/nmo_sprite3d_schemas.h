/**
 * @file nmo_sprite3d_schemas.h
 * @brief CKSprite3D schema definitions
 */

#ifndef NMO_CKSPRITE3D_SCHEMAS_H
#define NMO_CKSPRITE3D_SCHEMAS_H

#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/nmo_ref.h"
#include "object/nmo_object_type_common.h"
#include "core/nmo_math.h"
#include "nmo_types.h"

#define NMO_SPRITE3D_SCHEMAS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_SPRITE3D_SCHEMAS_API_TIER NMO_API_TIER_PUBLIC_PROTOCOL

#ifdef __cplusplus
extern "C" {
#endif

/* Forward declarations */
typedef struct nmo_arena nmo_arena_t;
typedef struct nmo_chunk nmo_chunk_t;

typedef struct nmo_type_descriptor nmo_type_descriptor_t;

/**
 * @brief CKSprite3D state
 */
typedef struct nmo_sprite3d_state {
    nmo_3dentity_state_t base;

    uint8_t has_data;
    uint32_t mode;
    /* CKSprite3D's local box in x and y (its z is 0). SetSize lays the size
       around the offset, from (offset - 1) * size / 2 to (offset + 1) * size / 2,
       so a negative size keeps its sign. The file stores half the box's extent. */
    nmo_vector2_t box_min;
    nmo_vector2_t box_max;
    nmo_vector2_t offset;
    nmo_rect_t uv_rect;
    nmo_ref_t material;

    /* The half size the SPRITE3DDATA section held. Half the box's extent can
       differ from it in the last bit, so it is written back while the box is
       the one it gives at the current offset. */
    uint8_t has_raw_half_size;
    nmo_vector2_t raw_half_size;
} nmo_sprite3d_state_t;

/** RCKSprite3D::SetSize: the box takes `size` around the current offset. */
NMO_API void nmo_sprite3d_state_set_size(nmo_sprite3d_state_t *state, nmo_vector2_t size);

/** RCKSprite3D::SetOffset: the box keeps its size around the new offset. */
NMO_API void nmo_sprite3d_state_set_offset(nmo_sprite3d_state_t *state, nmo_vector2_t offset);

/** RCKSprite3D::GetSize: the box's extent. */
NMO_API nmo_vector2_t nmo_sprite3d_state_size(const nmo_sprite3d_state_t *state);

NMO_API nmo_status_t nmo_sprite3d_deserialize(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_sprite3d_serialize(
    const void *instance,
    nmo_chunk_t *out_chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_sprite3d_prepare_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_sprite3d_remap_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_DECLARE_OBJECT_SCHEMA(nmo_sprite3d_vtable, nmo_register_sprite3d_type)

#ifdef __cplusplus
}
#endif

#endif /* NMO_CKSPRITE3D_SCHEMAS_H */
