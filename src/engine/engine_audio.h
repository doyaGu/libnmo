/**
 * @file engine_audio.h
 * @brief Sounds in time (the sound manager): the wave sounds, their
 *        instances and the WAV data they name. Nothing plays: a host plays
 *        the voices the engine lists (src/engine/audio/).
 */

#ifndef NMO_ENGINE_AUDIO_H
#define NMO_ENGINE_AUDIO_H

#include "engine_base.h"
#include "engine_manager.h"
#include "engine_transform.h"
#include "engine/nmo_engine_sound.h"
struct eng_range;
struct eng_sound_manager_interface;

typedef struct eng_sound_manager_ref {
    const struct eng_sound_manager_interface *service;
    void *state;
} eng_sound_manager_ref_t;

/* A sound as the engine plays it: no audio, its position in time and its settings. */
typedef struct eng_sound {
    nmo_object_id_t id;
    eng_sound_manager_ref_t manager; /* CKWaveSound caches its manager when created. */
    char *file;       /* the wave file it names (Sound Load's, else the file's); NULL for none */
    float length;     /* ms, as the file records it; 0 when it does not */
    float position;   /* ms since it started */
    float fade_left;  /* ms of fade out before it stops; 0 when not stopping */
    float fade_out;   /* the fade out's whole length */
    float fade_in;    /* ms of the fade in, from the start */
    float gain, pitch, pan, equalization;
    uint32_t source_generation;
    uint32_t starts;
    bool playing;
    bool paused;
    bool loop;
    bool no_duplicate;
    /* CKWaveSound's 3D settings */
    uint32_t type;               /* CK_WAVESOUND_TYPE */
    float priority;
    float cone[3];               /* inside and outside angles (degrees), outside gain */
    float min_distance, max_distance;
    bool mute_after_max;
    nmo_object_id_t attached;    /* PositionSound's object; 0 for the world */
    float place[3], heading[3]; /* PositionSound's position and direction, in the attached object's space */
    float old_place[3]; /* m_OldPosition: the world position the last frame's update left */
    float velocity[3];  /* what the sound manager set as the source's velocity */
} eng_sound_t;

typedef nmo_engine_sound_placement_t eng_sound_placement_t;

/* An instance of a sound (CKWaveSound::PlayMinion): it plays once, then goes */
typedef struct eng_sound_instance {
    uint32_t key;
    nmo_object_id_t sound;
    char *file;
    uint32_t source_generation;
    float started_at, position, length;
    float gain, pitch, pan, equalization, priority;
    float cone[3], min_distance, max_distance;
    bool mute_after_max;
    eng_sound_placement_t placement;
} eng_sound_instance_t;

#define ENG_SOUND_MANAGER_GUID NMO_GUID_INIT(0xdce135f6, 0)

enum {
    ENG_LISTENER_DISTANCE = 0x00100000,
    ENG_LISTENER_DOPPLER = 0x00200000,
    ENG_LISTENER_ROLLOFF = 0x00400000,
    ENG_LISTENER_GAIN = 0x01000000,
};

typedef struct eng_listener_settings {
    float distance_factor, doppler_factor, global_gain;
    float rolloff_factor;        /* CK_LISTENERSETTINGS' roll off; the engine attenuates no sound by it */
    nmo_object_id_t listener;    /* 0: the render context's camera */
} eng_listener_settings_t;

typedef struct eng_sound_manager_interface {
    eng_manager_interface_t base;
    const eng_listener_settings_t *(*settings)(const void *state);
    void (*update_listener)(void *state, unsigned mask, const eng_listener_settings_t *values);
    void (*set_listener)(void *state, nmo_object_id_t listener);
    /* The instance key is zero when PlayMinion produced no source. */
    void (*set_instance_gain)(nmo_engine_t *engine, void *state, uint32_t key, float gain);
    /* Apply tone to one existing WaveSound source. */
    void (*set_source_tone)(nmo_engine_t *engine, void *state, nmo_object_id_t sound, float tone);
} eng_sound_manager_interface_t;

/* A WAV file's PCM data and format (WAVEFORMATEX), read once */
typedef struct eng_wave {
    char *name;
    bool valid;
    uint16_t channels, bits_per_sample, block_align;
    uint32_t sample_rate, bytes_per_second;
    uint8_t *data;
    size_t size;
} eng_wave_t;

/* Images pin a cache version. A miss in a pinned version creates a private
 * layer, so successful and failed loads both follow the frame that saw them. */
typedef struct eng_wave_cache {
    ENG_VEC(eng_wave_t) entries;
    struct eng_wave_cache *parent;
    size_t references;
} eng_wave_cache_t;

bool eng_wave_cache_retain(eng_wave_cache_t *cache);
void eng_wave_cache_release(eng_wave_cache_t *cache);

/* The sound manager's state: the sounds, their instances, the voices a host plays */
typedef struct eng_audio {
    eng_wave_cache_t *waves;
    ENG_VEC(eng_sound_t) sounds;
    ENG_VEC(eng_sound_instance_t) instances;
    bool instances_paused;
    bool sound_provider_active;
    uint32_t instance_keys;
    ENG_VEC(nmo_engine_voice_t) voices;
    float *voice_tones;  /* indexed by voices, allocated when requested */
    size_t voice_tones_capacity;
} eng_audio_t;

/* The sounds move on by the frame time (the sound manager's frame). */
void eng_sounds_begin_frame(nmo_engine_t *engine);
nmo_status_t eng_register_sound_lifecycle(nmo_engine_t *engine);
/* DX7SoundManager::PostProcess: CKWaveSound::UpdatePosition of each playing sound but a background one */
void eng_sounds_end_frame(nmo_engine_t *engine);
void eng_free_sounds(nmo_engine_t *engine);
void eng_sound_forget_object(nmo_engine_t *engine, nmo_object_id_t id);
/* Capture the selected manager as wave objects enter the engine. */
nmo_status_t eng_load_sounds(nmo_engine_t *engine, const struct eng_range *range);
/* The engine's state of sound `id`; NULL when `id` is no CKWaveSound. */
eng_sound_t *eng_sound(nmo_engine_t *engine, nmo_object_id_t id);
/* CKWaveSound::Copy keeps the original's manager across a manager switch. */
bool eng_copy_sound_manager(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy);
/* The copy values of a wave sound (subsystem copy_values) */
bool eng_sounds_copy_values(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy);
/* The sound's own manager supplies its listener, even when another manager is active. */
nmo_object_id_t eng_wave_listener(const nmo_engine_t *engine, const eng_sound_t *sound);
/* The samples a second the WAV file `name` names records (CKWaveFormat::nSamplesPerSec); 0 when none */
uint32_t eng_wave_sample_rate(nmo_engine_t *engine, const char *name);

/* CKWaveSound::Play: from the start, its gain rising from 0 over `fade_in` ms. */
void eng_sound_play(nmo_engine_block_t *b, eng_sound_t *sound, bool loop, float fade_in);
/* CKWaveSound::Stop: now, or once the fade out is over. */
void eng_sound_stop(eng_sound_t *sound, float fade_out);
/* The WAV data cache a checkpoint pins */
eng_wave_cache_t *eng_audio_wave_cache(const nmo_engine_t *engine);
/* Room for one more sound, so that creating a CKWaveSound cannot fail after the object exists */
bool eng_audio_reserve_sound(nmo_engine_t *engine);

#endif /* NMO_ENGINE_AUDIO_H */
