/** @file nmo_engine_material.h Runtime material properties. */

#ifndef NMO_ENGINE_MATERIAL_H
#define NMO_ENGINE_MATERIAL_H

#include "engine/sdk/nmo_engine_block.h"
#include "engine/nmo_engine_render.h"

#define NMO_ENGINE_MATERIAL_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_MATERIAL_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef enum nmo_engine_material_property {
    NMO_ENGINE_MATERIAL_ALPHA_TEST,
    NMO_ENGINE_MATERIAL_ALPHA_FUNC,
    NMO_ENGINE_MATERIAL_ALPHA_REF,
    NMO_ENGINE_MATERIAL_ALPHA_BLEND,
    NMO_ENGINE_MATERIAL_SOURCE_BLEND,
    NMO_ENGINE_MATERIAL_DEST_BLEND,
    NMO_ENGINE_MATERIAL_TEXTURE_BLEND,
    NMO_ENGINE_MATERIAL_ADDRESS_MODE,
    NMO_ENGINE_MATERIAL_Z_WRITE,
    NMO_ENGINE_MATERIAL_Z_FUNC,
    NMO_ENGINE_MATERIAL_TWO_SIDED,
    NMO_ENGINE_MATERIAL_FILL_MODE,
    NMO_ENGINE_MATERIAL_SHADE_MODE,
    NMO_ENGINE_MATERIAL_MAG_FILTER,
    NMO_ENGINE_MATERIAL_MIN_FILTER,
} nmo_engine_material_property_t;

typedef enum nmo_engine_material_color {
    NMO_ENGINE_MATERIAL_DIFFUSE,
    NMO_ENGINE_MATERIAL_AMBIENT,
    NMO_ENGINE_MATERIAL_SPECULAR,
    NMO_ENGINE_MATERIAL_EMISSIVE,
} nmo_engine_material_color_t;

/** Resolve a writable material, initializing its live settings if necessary. */
NMO_API bool nmo_engine_material_prepare(nmo_engine_t *engine, nmo_object_id_t material);
/** Set a single integer, enum or flag property. */
NMO_API void nmo_engine_material_set_property(nmo_engine_t *engine, nmo_object_id_t material,
                                              nmo_engine_material_property_t property, int32_t value);
/** Set a single color. For diffuse color, `keep_alpha` preserves the live alpha. */
NMO_API void nmo_engine_material_set_color(nmo_engine_t *engine, nmo_object_id_t material,
                                           nmo_engine_material_color_t channel, const nmo_color_t *color,
                                           bool keep_alpha);
/** Set the material's specular power. */
NMO_API void nmo_engine_material_set_power(nmo_engine_t *engine, nmo_object_id_t material, float power);

NMO_API bool nmo_engine_material_copy_values(nmo_engine_t *engine, nmo_object_id_t target, nmo_object_id_t source);
/** Set the material's texture (its first slot); return false if the material or texture reference is invalid. */
NMO_API bool nmo_engine_material_set_texture(nmo_engine_t *engine, nmo_object_id_t material,
                                             nmo_object_id_t texture);
/** Set mipmap level count and min/mag filters when the material has a texture. */
NMO_API void nmo_engine_material_set_mip_filters(nmo_engine_t *engine, nmo_object_id_t material,
    int32_t mip_count, int32_t min_filter, int32_t mag_filter);

typedef struct nmo_engine_material_effect_port {
    nmo_guid_t type;
    const char *name;
} nmo_engine_material_effect_port_t;

/** Look up the parameter port specification for a material effect index. */
NMO_API bool nmo_engine_material_effect_port(const nmo_engine_t *engine, int32_t effect,
                                             nmo_engine_material_effect_port_t *out_port);
/** Set the material's texture generation mode and optional referential (0 for none). */
NMO_API bool nmo_engine_material_set_texgen(nmo_engine_t *engine, nmo_object_id_t material,
                                            int32_t generation, nmo_object_id_t referential);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_MATERIAL_H */
