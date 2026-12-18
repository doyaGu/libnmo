/** @file audio_internal.h What the engine's sound and MIDI files share. */

#ifndef ENG_IO_AUDIO_AUDIO_INTERNAL_H
#define ENG_IO_AUDIO_AUDIO_INTERNAL_H

#include "../../engine_internal.h"
#include "audio.h"
#include "audio_midi.h"

typedef struct eng_audio {
    eng_wave_cache_t *waves;
    nmo_component_id_t sound_cid;
    nmo_array_t /* eng_sound_instance_t */ instances;
    bool instances_paused;
    bool sound_provider_active;
    uint32_t instance_keys;
    nmo_array_t /* nmo_engine_voice_t */ voices;
    char *voice_names;
    size_t voice_names_capacity;
    float *voice_tones;  /* indexed by voices, allocated when requested */
    size_t voice_tones_capacity;
} eng_audio_t;

static inline eng_audio_t *eng_audio_state(const nmo_engine_t *engine)
{
    return (eng_audio_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_SOUNDS);
}

/* The PCM data and format of the WAV file `name` names (through the file resolver), read the
   first time it is asked for; NULL when it is no readable WAV file */
const eng_wave_t *eng_wave(nmo_engine_t *engine, const char *name);
/* The active provider that implements the Sound Manager interface. */
eng_sound_manager_ref_t eng_sound_manager(const nmo_engine_t *engine);
const eng_listener_settings_t *eng_sound_listener_settings(const nmo_engine_t *engine);
/* CKWaveSound::PlayMinion: return the new instance's key, or zero without a source. */
uint32_t eng_sound_play_instance(nmo_engine_t *engine, const eng_sound_t *sound,
                                  float min_delay, const eng_sound_placement_t *placement);
/* Sound Load: the sound plays `name` from now on. */
void eng_sound_set_file(nmo_engine_t *engine, eng_sound_t *sound, const char *name);
/*
 * The length in ms of the WAV file `name` names (its data over the average
 * bytes a second its format records), as the wave reader gives it; -1 when
 * it is no WAV file.
 */
float eng_wave_length(nmo_engine_t *engine, const char *name);

nmo_status_t eng_register_midi_lifecycle(nmo_engine_t *engine);
/* MidiManager::OnCKReset (the port closed) and OnCKPlay (opened when a block uses it) */
void eng_midi_reset(nmo_engine_t *engine);
void eng_midi_play(nmo_engine_t *engine);
/* MidiManager::AddMidiBBref: a block that uses the input port loaded */
void eng_midi_add_block_ref(nmo_engine_t *engine);
/* Set Midi Input Port: the port to open (at the next frame's end) */
void eng_midi_set_desired_port(nmo_engine_t *engine, int32_t port);
/* This frame's messages */
const eng_midi_message_t *eng_midi_messages(const nmo_engine_t *engine, size_t *out_count);
/* The engine's state of midi sound `id`, made the first time; NULL when `id` is no CKMidiSound */
eng_midi_sound_t *eng_midi_sound(nmo_engine_t *engine, nmo_object_id_t id);
/* MidiSound::Start (from the start; nothing while playing or paused), Stop, Pause, Restart */
void eng_midi_sound_play(eng_midi_sound_t *sound);
void eng_midi_sound_stop(eng_midi_sound_t *sound);
void eng_midi_sound_pause(eng_midi_sound_t *sound);
void eng_midi_sound_restart(eng_midi_sound_t *sound);

#endif /* ENG_IO_AUDIO_AUDIO_INTERNAL_H */
