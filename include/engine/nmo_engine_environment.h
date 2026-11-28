/** @file nmo_engine_environment.h Background, ambient light and fog settings. */

#ifndef NMO_ENGINE_ENVIRONMENT_H
#define NMO_ENGINE_ENVIRONMENT_H

#include "engine/nmo_engine.h"

#define NMO_ENGINE_ENVIRONMENT_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_ENVIRONMENT_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Set the background color as packed ARGB. */
NMO_API void nmo_engine_render_set_background_color(nmo_engine_t *engine, uint32_t argb);
/** Set the background texture. Pass 0 to remove it. */
NMO_API void nmo_engine_render_set_background_texture(nmo_engine_t *engine, nmo_object_id_t texture);
/** Copy a material's current diffuse color and texture to the background. */
NMO_API bool nmo_engine_render_set_background_material(nmo_engine_t *engine, nmo_object_id_t material);
/** Set the ambient light as packed ARGB. */
NMO_API void nmo_engine_render_set_ambient_light(nmo_engine_t *engine, uint32_t argb);
/** Set the fog mode and its start and end distances. */
NMO_API void nmo_engine_render_set_fog_range(nmo_engine_t *engine, int32_t mode, float start, float end);
/** Set the fog density and packed ARGB color. */
NMO_API void nmo_engine_render_set_fog_appearance(nmo_engine_t *engine, float density, uint32_t argb);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_ENVIRONMENT_H */
