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
/** Read mip count, then min and mag filters, when the material has a texture. */
NMO_API void nmo_engine_block_set_mip_filters(nmo_engine_block_t *block, nmo_object_id_t material,
    int mip_count, int min_filter, int mag_filter);

/** Add, remove or retype an effect parameter, retaining the reachable shared inputs. */
NMO_API int nmo_engine_block_edit_material_effect(nmo_engine_block_t *block, int32_t effect, uint32_t position);
/** Reset texture generation and apply the selected effect's parameters. */
NMO_API void nmo_engine_block_apply_material_effect(nmo_engine_block_t *block, nmo_object_id_t target,
    int effect_input, int effect_parameter);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_MATERIAL_H */
