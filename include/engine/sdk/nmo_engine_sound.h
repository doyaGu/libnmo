/** @file nmo_engine_sound.h Wave sound playback, placement and listener controls. */

#ifndef NMO_ENGINE_SOUND_H
#define NMO_ENGINE_SOUND_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_SOUND_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_SOUND_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_engine_sound_settings {
    float pitch, priority;
    float cone[3]; /* Inner angle, outer angle and outside gain. Angles are in degrees. */
    uint32_t type;
    bool looped;
} nmo_engine_sound_settings_t;

/** Read wave sound settings. A null output checks whether the sound is available. */
NMO_API bool nmo_engine_sound_get_settings(nmo_engine_t *engine, nmo_object_id_t sound,
    nmo_engine_sound_settings_t *out);
/** Stop the wave sound and replace its file if the named wave can be opened. */
NMO_API bool nmo_engine_sound_load(nmo_engine_t *engine, nmo_object_id_t sound, const char *name);
/** Start a wave sound from the beginning and report a block effect if it starts. */
NMO_API void nmo_engine_block_play_sound(nmo_engine_block_t *block, nmo_object_id_t sound,
    bool loop, float fade_in);
/** Stop playback immediately or after the given fade in milliseconds. */
NMO_API void nmo_engine_sound_stop(nmo_engine_t *engine, nmo_object_id_t sound, float fade_out);
/** Pause a playing sound. Return true if its state changed. */
NMO_API bool nmo_engine_sound_pause(nmo_engine_t *engine, nmo_object_id_t sound);
/** Clear the sound's paused flag. Return true if its state changed. */
NMO_API bool nmo_engine_sound_resume(nmo_engine_t *engine, nmo_object_id_t sound);

typedef enum nmo_engine_sound_control {
    NMO_ENGINE_SOUND_GAIN,
    NMO_ENGINE_SOUND_PITCH,
    NMO_ENGINE_SOUND_PAN,
    NMO_ENGINE_SOUND_PRIORITY
} nmo_engine_sound_control_t;

/** Read one wave sound control without altering playback. */
NMO_API bool nmo_engine_sound_read_control(nmo_engine_t *engine, nmo_object_id_t sound,
    nmo_engine_sound_control_t control, float *value);
/** Assign one control and report whether a live wave sound accepted it. */
NMO_API bool nmo_engine_sound_try_set_control(nmo_engine_t *engine, nmo_object_id_t sound,
    nmo_engine_sound_control_t control, float value);
/** Set a playback control on a wave sound, including when it is stopped. */
NMO_API void nmo_engine_sound_set_control(nmo_engine_t *engine, nmo_object_id_t sound,
    nmo_engine_sound_control_t control, float value);
/** Attach the sound to an entity. Pass 0 for world space. */
NMO_API void nmo_engine_sound_attach(nmo_engine_t *engine, nmo_object_id_t sound, nmo_object_id_t entity);
/** Set the sound's position and direction in its attachment's space. */
NMO_API void nmo_engine_sound_set_pose(nmo_engine_t *engine, nmo_object_id_t sound,
    const float position[3], const float direction[3]);
/** Set the cone angles in degrees and the gain outside the cone. */
NMO_API void nmo_engine_sound_set_cone(nmo_engine_t *engine, nmo_object_id_t sound,
    float inner, float outer, float outside_gain);
/** Set the distance at which attenuation begins. */
NMO_API void nmo_engine_sound_set_min_distance(nmo_engine_t *engine, nmo_object_id_t sound, float distance);
/** Set the distance limit and whether the wave sound is muted beyond it. */
NMO_API void nmo_engine_sound_set_max_distance(nmo_engine_t *engine, nmo_object_id_t sound,
    float distance, bool mute_after_max);
/** Set the supported wave sound type bits. */
NMO_API void nmo_engine_sound_set_type(nmo_engine_t *engine, nmo_object_id_t sound, uint32_t type);

typedef struct nmo_engine_sound_placement {
    bool background;
    nmo_object_id_t attached;
    nmo_vector_t position, direction;
} nmo_engine_sound_placement_t;

typedef struct nmo_engine_sound_manager_handle {
    const void *service;
    void *state;
} nmo_engine_sound_manager_handle_t;

/** Capture the sound manager currently active before evaluating block inputs. */
NMO_API bool nmo_engine_sound_manager_capture(const nmo_engine_t *engine,
    nmo_engine_sound_manager_handle_t *out);
/** Start a wave sound instance without touching block ports. Return true if the sound exists. */
NMO_API bool nmo_engine_play_sound_instance(nmo_engine_t *engine, nmo_object_id_t sound,
    float min_delay, const nmo_engine_sound_placement_t *placement, uint32_t *out_instance_key);
NMO_API void nmo_engine_set_sound_manager_instance_gain(nmo_engine_t *engine,
    const nmo_engine_sound_manager_handle_t *manager, uint32_t instance_key, float gain);
NMO_API bool nmo_engine_set_sound_manager_listener(const nmo_engine_sound_manager_handle_t *manager,
    nmo_object_id_t listener);
NMO_API void nmo_engine_set_sound_manager_source_tone(nmo_engine_t *engine,
    const nmo_engine_sound_manager_handle_t *manager, float tone);

enum {
    NMO_ENGINE_SOUND_LISTENER_GAIN = 1u << 0,
    NMO_ENGINE_SOUND_LISTENER_ROLLOFF = 1u << 1,
    NMO_ENGINE_SOUND_LISTENER_DOPPLER = 1u << 2,
    NMO_ENGINE_SOUND_LISTENER_DISTANCE = 1u << 3,
};

typedef struct nmo_engine_sound_listener_settings {
    float global_gain;
    float rolloff_factor;
    float doppler_factor;
    float distance_factor;
} nmo_engine_sound_listener_settings_t;

NMO_API bool nmo_engine_update_sound_manager_listener(
    const nmo_engine_sound_manager_handle_t *manager, uint32_t mask,
    const nmo_engine_sound_listener_settings_t *settings);

typedef float (*nmo_engine_sound_gain_fn)(nmo_engine_block_t *block, void *data);

/**
 * Compute gain synchronously and send it to the manager selected at entry.
 * Return false and skip the callback when no manager is active.
 */
NMO_API bool nmo_engine_block_update_sound_gain(nmo_engine_block_t *block,
    nmo_engine_sound_gain_fn gain, void *data);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_SOUND_H */
