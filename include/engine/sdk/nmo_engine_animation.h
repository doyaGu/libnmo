/** @file nmo_engine_animation.h Live animation playback and blending. */

#ifndef NMO_ENGINE_ANIMATION_PUBLIC_H
#define NMO_ENGINE_ANIMATION_PUBLIC_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_ANIMATION_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_ANIMATION_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_engine_animation_playback {
    uint32_t flags;
    float frame_rate, length;
} nmo_engine_animation_playback_t;

/** Check whether an animation is available. */
NMO_API bool nmo_engine_animation_exists(const nmo_engine_t *engine, nmo_object_id_t animation);
/** Read the animation's character attachment. Return 0 when absent. */
NMO_API nmo_object_id_t nmo_engine_animation_character(const nmo_engine_t *engine, nmo_object_id_t animation);
/** Read the animation's live playback settings and length in frames. */
NMO_API bool nmo_engine_animation_get_playback(const nmo_engine_t *engine, nmo_object_id_t animation,
    nmo_engine_animation_playback_t *out);
/** Set selected playback flags and the frame rate. */
NMO_API bool nmo_engine_animation_set_playback(nmo_engine_t *engine, nmo_object_id_t animation,
    uint32_t mask, uint32_t flags, float frame_rate);
/** Read the animation's current absolute frame. */
NMO_API bool nmo_engine_animation_frame(nmo_engine_t *engine, nmo_object_id_t animation, float *frame);
/** Read the animation's current normalized position. */
NMO_API bool nmo_engine_animation_step(nmo_engine_t *engine, nmo_object_id_t animation, float *step);
/** Apply an absolute animation frame. */
NMO_API bool nmo_engine_animation_set_frame(nmo_engine_t *engine, nmo_object_id_t animation, float frame);
/** Find the channel of a keyed animation linked to the entity. Return 0 when absent. */
NMO_API nmo_object_id_t nmo_engine_keyed_animation_part(nmo_engine_t *engine,
    nmo_object_id_t animation, nmo_object_id_t entity);
/** Apply an absolute frame to an object animation, optionally overriding exclusion. */
NMO_API bool nmo_engine_object_animation_set_frame(nmo_engine_t *engine, nmo_object_id_t animation,
    float frame, bool force);
/** Change the interpolation factor of a merged animation. */
NMO_API bool nmo_engine_animation_set_merge_factor(nmo_engine_t *engine, nmo_object_id_t animation,
    float factor);
/** Build a blended keyed animation from the union or intersection of the source channels. */
NMO_API nmo_object_id_t nmo_engine_keyed_animation_merge(nmo_engine_t *engine,
    nmo_object_id_t first, nmo_object_id_t second, bool intersection);
/** Set whether animation affects an entity, with optional propagation to descendants. */
NMO_API bool nmo_engine_entity_ignore_animations(nmo_engine_t *engine, nmo_object_id_t entity,
    bool ignore, bool hierarchy);

/** Apply a normalized step to an object animation, keyed animation or animation. */
NMO_API bool nmo_engine_animation_set_step(nmo_engine_t *engine, nmo_object_id_t animation,
                                           float step);
/** Apply a normalized step to a single object animation. */
NMO_API bool nmo_engine_object_animation_set_step(nmo_engine_t *engine,
                                                  nmo_object_id_t animation, float step);
/** Reset the characters linked to a keyed animation's body parts. */
NMO_API void nmo_engine_animation_reset_characters(nmo_engine_t *engine,
    nmo_object_id_t animation, bool stop_automatic);

/** Start a transform recording. The name is read after preparing local state. */
NMO_API bool nmo_engine_block_begin_animation_recording(nmo_engine_block_t *block, nmo_object_id_t input,
    bool grouped, int name_input);
NMO_API bool nmo_engine_block_has_animation_recording(nmo_engine_block_t *block);
/** Publish the recorded animation and close the recording. */
NMO_API bool nmo_engine_block_finish_animation_recording(nmo_engine_block_t *block, bool grouped, int result_output);
/** Advance the key interval and, when due, sample the entities' local transforms. */
NMO_API void nmo_engine_block_sample_animation_recording(nmo_engine_block_t *block, nmo_object_id_t input,
    bool grouped, int step_input);

#ifdef __cplusplus
}
#endif

#endif
