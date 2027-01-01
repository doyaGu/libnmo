/**
 * @file io/audio/audio.h
 * @brief Sounds in time (the sound manager): the wave sounds, their
 *        instances and the WAV data they name. Nothing plays: a host plays
 *        the voices the engine lists (src/engine/audio/).
 */

#ifndef ENG_IO_AUDIO_AUDIO_H
#define ENG_IO_AUDIO_AUDIO_H

#include "../../kernel/base/base.h"
#include "../../kernel/object/manager.h"
#include "../../kernel/entity3d/transform.h"
#include "engine/sdk/nmo_engine_sound.h"
#include "object/builtin/nmo_sound_schemas.h"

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

typedef struct eng_sound_manager_ref {
    const eng_sound_manager_interface_t *service;
    void *state;
} eng_sound_manager_ref_t;

/* A CKWaveSound's playback as the module keeps it; its settings (gain, pitch, pan, priority,
   type, loop, cones, distances, position) are the world's CKWaveSound (eng_sound_state) */
typedef struct eng_sound {
    nmo_object_id_t id;
    eng_sound_manager_ref_t manager; /* CKWaveSound caches its manager when created. */
    float length;     /* ms its wave plays: the file's duration, or what Sound Load's wave gives */
    float position;   /* ms since it started */
    float fade_left;  /* ms of fade out before it stops; 0 when not stopping */
    float fade_out;   /* the fade out's whole length */
    float fade_in;    /* ms of the fade in, from fade_start */
    float fade_start; /* the position the last Play was at */
    float equalization; /* CKWaveSound's 2D EQ, which no file holds */
    uint32_t source_generation;
    uint32_t starts;
    bool playing;
    bool paused;
    float old_place[3]; /* m_OldPosition: the world position the last frame's update left */
    float velocity[3];  /* what the sound manager set as the source's velocity */
} eng_sound_t;

typedef nmo_engine_sound_placement_t eng_sound_placement_t;

/* An instance of a sound (CKWaveSound::PlayMinion): it plays once, then goes */
typedef struct eng_sound_instance {
    uint32_t key;
    nmo_object_id_t sound;
    char *file; /* owned overflow, never points into the resizable array */
    char short_file[64];
    bool inline_file;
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
    nmo_array_t /* eng_wave_t */ entries;
    struct eng_wave_cache *parent;
    size_t references;
    size_t bytes;
    nmo_allocator_t allocator;
} eng_wave_cache_t;

bool eng_wave_cache_retain(eng_wave_cache_t *cache);
void eng_wave_cache_release(eng_wave_cache_t *cache);

/* The sound manager's state is managed via ENG_MANAGER_SLOT_SOUNDS in sound.c. */

nmo_status_t eng_register_sound_lifecycle(nmo_engine_t *engine);
/* The engine's state of sound `id`; NULL when `id` is no CKWaveSound. */
eng_sound_t *eng_sound(nmo_engine_t *engine, nmo_object_id_t id);
/* The world's CKWaveSound of `id`, its settings, to read; NULL for none (or a destroyed one) */
const nmo_wavesound_state_t *eng_sound_state(const nmo_engine_t *engine, nmo_object_id_t id);
/* The same, to write; a sound whose settings change saves them (its DATA2 section) */
nmo_wavesound_state_t *eng_sound_state_mut(nmo_engine_t *engine, nmo_object_id_t id);
/* CKWaveSound::GetPitch: the state's, 1 for none above 0 */
float eng_sound_pitch(const nmo_wavesound_state_t *state);
/* CKWaveSound::GetType: its type bits, a background sound for none */
uint32_t eng_sound_type(const nmo_wavesound_state_t *state);
/* The wave file the sound plays (CKSound's file name, else an older wave sound's); NULL for none.
   The world's, until the name changes. */
const char *eng_sound_file(const nmo_engine_t *engine, nmo_object_id_t id);
/* The object PositionSound attached the sound to; 0 for the world */
nmo_object_id_t eng_sound_attached(const nmo_engine_t *engine, nmo_object_id_t id);
bool eng_sound_set_attached(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t entity);
/* A state flag (CK_WAVESOUND_LOOPED, ...) on or off */
bool eng_sound_set_flag(nmo_engine_t *engine, nmo_object_id_t id, uint32_t flag, bool on);
/* CKWaveSound::Copy keeps the original's manager across a manager switch. */
bool eng_copy_sound_manager(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy);
/* The sound's own manager supplies its listener, even when another manager is active. */
nmo_object_id_t eng_wave_listener(const nmo_engine_t *engine, const eng_sound_t *sound);
/* The samples a second the WAV file `name` names records (CKWaveFormat::nSamplesPerSec); 0 when none */
uint32_t eng_wave_sample_rate(nmo_engine_t *engine, const char *name);

/* CKWaveSound::Play: a sound still playing or paused goes on from where it is (unless it could be
   restarted), any other starts over; its gain rises from 0 over `fade_in` ms. */
void eng_sound_play(nmo_engine_block_t *b, eng_sound_t *sound, bool loop, float fade_in);
/* CKWaveSound::Stop: now, or once the fade out is over. */
void eng_sound_stop(eng_sound_t *sound, float fade_out);
/* The WAV data cache a checkpoint pins */
eng_wave_cache_t *eng_audio_wave_cache(const nmo_engine_t *engine);
/* Room for one more sound, so that creating a CKWaveSound cannot fail after the object exists */
bool eng_audio_reserve_sound(nmo_engine_t *engine);
/* Whether the built-in stock sound provider is currently active, and active instance count. */
bool eng_audio_has_active_provider(const nmo_engine_t *engine);
size_t eng_audio_instance_count(const nmo_engine_t *engine);

/* The module's manager, which src/engine/modules.c adds to every engine */
NMO_ENGINE_DATA_API extern const eng_manager_desc_t eng_sounds_desc;

/* The module's object kind, which src/engine/modules.c adds to every engine */
extern const eng_object_kind_t eng_sound_kind;

#endif /* ENG_IO_AUDIO_AUDIO_H */
