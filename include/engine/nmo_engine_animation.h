#ifndef NMO_ENGINE_ANIMATION_PUBLIC_H
#define NMO_ENGINE_ANIMATION_PUBLIC_H

#include "engine/nmo_engine.h"

#define NMO_ENGINE_ANIMATION_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_ANIMATION_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Apply a normalized step to an object animation, keyed animation or animation. */
NMO_API bool nmo_engine_animation_set_step(nmo_engine_t *engine, nmo_object_id_t animation,
                                           float step);
/** Apply a normalized step to a single object animation. */
NMO_API bool nmo_engine_object_animation_set_step(nmo_engine_t *engine,
                                                  nmo_object_id_t animation, float step);
/** Reset the characters linked to a keyed animation's body parts. */
NMO_API void nmo_engine_animation_reset_characters(nmo_engine_t *engine,
    nmo_object_id_t animation, bool stop_automatic);

#ifdef __cplusplus
}
#endif

#endif
