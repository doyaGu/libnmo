/** @file nmo_engine_character.h Character playback and pose controls. */

#ifndef NMO_ENGINE_CHARACTER_H
#define NMO_ENGINE_CHARACTER_H

#include "engine/nmo_engine.h"

#define NMO_ENGINE_CHARACTER_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_CHARACTER_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Add the animation to the character's collection. */
NMO_API nmo_status_t nmo_engine_character_add_animation(nmo_engine_t *engine, nmo_object_id_t character,
    nmo_object_id_t animation);
/** Add an animation and bind its channels to matching body part names. */
NMO_API nmo_status_t nmo_engine_character_bind_animation(nmo_engine_t *engine, nmo_object_id_t character,
    nmo_object_id_t animation);
/** Share matching animation keys with compatible characters in group order. */
NMO_API nmo_status_t nmo_engine_character_share_animation_keys(nmo_engine_t *engine,
    nmo_object_id_t character, nmo_object_id_t group, uint32_t *shared);
/** Return the character's active primary animation, or 0. */
NMO_API nmo_object_id_t nmo_engine_character_active_animation(nmo_engine_t *engine, nmo_object_id_t character);
/** Check whether the animation plays as the character's primary or secondary animation. */
NMO_API bool nmo_engine_character_uses_animation(nmo_engine_t *engine, nmo_object_id_t character,
    nmo_object_id_t animation);
/** Enable or disable frame-driven playback. */
NMO_API bool nmo_engine_character_set_automatic(nmo_engine_t *engine, nmo_object_id_t character,
    bool automatic);
/** Stop frame-driven playback. */
NMO_API void nmo_engine_character_stop_automatic(nmo_engine_t *engine, nmo_object_id_t character);
/** Set the next primary animation with the requested transition mode and warp length. */
NMO_API nmo_status_t nmo_engine_character_set_next_animation(nmo_engine_t *engine,
    nmo_object_id_t character, nmo_object_id_t animation, uint32_t mode, float length);
/** Play a secondary animation from the given frame, with optional warp and repeat. */
NMO_API nmo_status_t nmo_engine_character_play_secondary(nmo_engine_t *engine, nmo_object_id_t character,
    nmo_object_id_t animation, float frame, uint32_t mode, float length, uint32_t loops);
/** Stop a secondary animation with an optional warp. */
NMO_API nmo_status_t nmo_engine_character_stop_secondary(nmo_engine_t *engine, nmo_object_id_t character,
    nmo_object_id_t animation, bool warp, float length);
/** Align the character to its root body part. */
NMO_API bool nmo_engine_character_align_root(nmo_engine_t *engine, nmo_object_id_t character);
/** Set the character's animation LOD factor. */
NMO_API bool nmo_engine_character_set_animation_lod(nmo_engine_t *engine, nmo_object_id_t character,
    float lod);
/** Set the object used as the character's floor reference. */
NMO_API bool nmo_engine_character_set_floor_reference(nmo_engine_t *engine, nmo_object_id_t character,
    nmo_object_id_t floor);
/** Move the character vertically to a tagged floor, preferring one above the reference point. */
NMO_API void nmo_engine_character_move_to_floor(nmo_engine_t *engine, nmo_object_id_t character,
    float offset);
#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_CHARACTER_H */
