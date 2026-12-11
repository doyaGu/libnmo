/**
 * @file nmo_light_schemas.h
 * @brief CKLight schema definitions header
 * 
 * Based on reverse engineering analysis from CK2_3D.dll:
 * - RCKLight::Load at 0x1001B50E (678 bytes)
 * - RCKLight::Save at 0x1001B389 (389 bytes)
 * - CKLightData structure (104 bytes)
 * 
 */

#ifndef NMO_CKLIGHT_SCHEMAS_H
#define NMO_CKLIGHT_SCHEMAS_H

#include "core/nmo_color.h"
#include "object/nmo_object_enum_defs.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/nmo_object_struct_defs.h"
#include "object/nmo_object_type_common.h"
#include "nmo_types.h"

#define NMO_LIGHT_SCHEMAS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_LIGHT_SCHEMAS_API_TIER NMO_API_TIER_PUBLIC_PROTOCOL

#ifdef __cplusplus
extern "C" {
#endif

/* Forward declarations */
typedef struct nmo_arena nmo_arena_t;
typedef struct nmo_chunk nmo_chunk_t;

typedef struct nmo_type_descriptor nmo_type_descriptor_t;

/**
 * @brief RCKLight state structure
 * 
 * Represents the deserialized state of an RCKLight object.
 * Size: RCK3dEntity (424B) + CKLightData (104B) + flags (4B) + power (4B) = 536 bytes
 */
/** Bits of nmo_light_state_t::flags (RCKLight::Active, SetSpecularFlag). */
#define NMO_LIGHT_FLAG_ACTIVE    0x100u
#define NMO_LIGHT_FLAG_SPECULAR  0x200u

typedef struct nmo_light_state {
    nmo_3dentity_state_t entity;  ///< Parent CK3dEntity state
    
    // Light data (104 bytes)
    nmo_light_data_t light_data;
    
    // Flags (4 bytes at 0x210)
    uint32_t flags;                  ///< NMO_LIGHT_FLAG_ACTIVE, NMO_LIGHT_FLAG_SPECULAR and entity-level bits
    
    // Power multiplier (4 bytes at 0x214)
    float light_power;               ///< Intensity multiplier (default 1.0)

    /* Chunk presence tracking */
    uint8_t has_light_data_chunk;
    uint8_t has_light_power_chunk;
    uint8_t light_data_is_legacy;
    float legacy_diffuse_alpha;

    /* What the LIGHTDATA section held where the engine alters it on load (an
     * unknown type becomes a point light) or on save (the alpha of the diffuse
     * colour becomes 0xFF). Written back while the field they stand for is
     * unchanged. */
    uint8_t has_raw_light_data;
    uint32_t raw_type_dword;
    uint32_t raw_diffuse_argb;
} nmo_light_state_t;

NMO_API nmo_status_t nmo_light_deserialize(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_light_serialize(
    const void *instance,
    nmo_chunk_t *out_chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_DECLARE_OBJECT_SCHEMA(nmo_light_vtable, nmo_register_light_type)

/**
 * @brief Reset the spot cone angles and falloff to the constructor defaults.
 *
 * CK writes these three values only for spot lights and a reload of any other
 * light type holds the defaults, so a light that stops being a spot must not
 * keep its cones. The file layout for a non-spot light rejects non-default ones.
 */
NMO_API void nmo_light_apply_nonspot_defaults(nmo_light_state_t *state);

NMO_API nmo_status_t nmo_light_prepare_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_light_remap_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

#ifdef __cplusplus
}
#endif

#endif /* NMO_CKLIGHT_SCHEMAS_H */
