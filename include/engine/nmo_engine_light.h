/** @file nmo_engine_light.h Live light settings and target attachments. */

#ifndef NMO_ENGINE_LIGHT_H
#define NMO_ENGINE_LIGHT_H

#include "core/nmo_color.h"
#include "engine/nmo_engine.h"

#define NMO_ENGINE_LIGHT_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_LIGHT_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_engine_light_settings {
    nmo_color_t color;
    float attenuation[3];
    float range;
    float inner_cone, outer_cone, falloff;
    int32_t type;
    bool specular;
    nmo_object_id_t target;
} nmo_engine_light_settings_t;

/** Read live settings before render-time power scaling. A null output checks availability. */
NMO_API bool nmo_engine_light_get(nmo_engine_t *engine, nmo_object_id_t light,
    nmo_engine_light_settings_t *out);

typedef enum nmo_engine_light_property {
    NMO_ENGINE_LIGHT_COLOR,
    NMO_ENGINE_LIGHT_CONSTANT_ATTENUATION,
    NMO_ENGINE_LIGHT_LINEAR_ATTENUATION,
    NMO_ENGINE_LIGHT_QUADRATIC_ATTENUATION,
    NMO_ENGINE_LIGHT_RANGE,
    NMO_ENGINE_LIGHT_INNER_CONE,
    NMO_ENGINE_LIGHT_OUTER_CONE,
    NMO_ENGINE_LIGHT_FALLOFF,
    NMO_ENGINE_LIGHT_TYPE,
    NMO_ENGINE_LIGHT_SPECULAR
} nmo_engine_light_property_t;

/**
 * Copy up to one property's worth of bytes, keeping any unwritten suffix.
 * Use nmo_color_t for color, int32_t for type and specular, and float for
 * the remaining properties. A nonzero specular value enables it.
 */
NMO_API bool nmo_engine_light_write(nmo_engine_t *engine, nmo_object_id_t light,
    nmo_engine_light_property_t property, const void *value, size_t size);

/** Change a target light's attachment and its target's flags. Pass 0 to detach it. */
NMO_API bool nmo_engine_light_set_target(nmo_engine_t *engine, nmo_object_id_t light,
    nmo_object_id_t target);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_LIGHT_H */
