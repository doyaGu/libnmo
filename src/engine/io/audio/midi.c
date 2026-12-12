/**
 * @file midi.c
 * @brief The Midi Manager of MidiManager.dll: the input port (MidiInProc,
 *        OpenMidiIn, CloseMidiIn and the manager's frame) and MidiSound's
 *        sequencer states, which the host follows to play the files.
 */

#include "audio_internal.h"
#include "format/nmo_audio.h"
#include "engine/sdk/nmo_engine_midi.h"

#include "object/builtin/nmo_sound_schemas.h"
#include "object/nmo_class_ids.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct eng_midi {
    uint8_t notes[256]; /* a bit a note: 16 channels of 128 */
    nmo_array_t /* eng_midi_message_t */ incoming; /* listFromCallBack */
    nmo_array_t /* eng_midi_message_t */ current;  /* listForBehaviors: this frame's */
    nmo_array_t /* uint8_t */ connections; /* hosts with sparse, stable port indices */
    int32_t desired_port, current_port, device_count, block_refs;
    bool open, input_playing;
    nmo_component_id_t sound_cid;
    nmo_array_t /* nmo_engine_midi_voice_t */ voices;
} eng_midi_t;

static inline eng_midi_t *midi_state(const nmo_engine_t *engine)
{
    return (eng_midi_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_MIDI);
}

static void midi_sound_remove(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)world;
    (void)id;
    nmo_engine_t *engine = (nmo_engine_t *)user;
    eng_midi_sound_t *sound = (eng_midi_sound_t *)data;
    eng_storage_free(engine->world_allocator, sound->file);
    sound->file = NULL;
    sound->id = 0;
}

static void midi_init(nmo_engine_t *engine, void *manager_state)
{
    eng_midi_t *midi = (eng_midi_t *)manager_state;
    const nmo_class_id_t cls = NMO_CID_MIDISOUND;
    const nmo_component_desc_t desc = {
        .kind = NMO_COMPONENT_COLUMN,
        .size = sizeof(eng_midi_sound_t),
        .align = _Alignof(eng_midi_sound_t),
        .classes = &cls,
        .class_count = 1u,
        .hooks = {.user = engine, .remove = midi_sound_remove},
    };
    (void)nmo_world_register_component(engine->world, &desc, &midi->sound_cid);
}

static void free_midi(nmo_engine_t *engine, void *manager_state)
{
    (void)engine;
    eng_midi_t *midi = (eng_midi_t *)manager_state;
    if (midi == NULL) return;
    nmo_array_dispose(&midi->incoming);
    nmo_array_dispose(&midi->current);
    nmo_array_dispose(&midi->connections);
    nmo_array_dispose(&midi->voices);
}

/* ---- The input port ---- */

/* CloseMidiIn: nothing held, nothing received */
static void midi_lifecycle_reset(nmo_engine_t *engine, void *state)
{
    (void)state;
    eng_midi_reset(engine);
}

static void midi_lifecycle_play(nmo_engine_t *engine, void *state)
{
    (void)state;
    eng_midi_play(engine);
}

nmo_status_t eng_register_midi_lifecycle(nmo_engine_t *engine)
{
    static const eng_manager_desc_t manager = {
        .name = "Midi Manager", .guid = NMO_GUID_INIT(0x594154a6, 0),
        .reset = midi_lifecycle_reset, .play = midi_lifecycle_play,
    };
    return eng_add_manager(engine, &manager, NULL);
}

nmo_status_t nmo_engine_register_midi_manager(nmo_engine_t *engine)
{
    return engine != NULL ? eng_register_midi_lifecycle(engine) : NMO_ERR_INVALID_ARGUMENT;
}

static void midi_close(eng_midi_t *midi)
{
    midi->open = false;
    midi->current_port = 0;
    midi->incoming.count = 0;
    midi->current.count = 0;
    memset(midi->notes, 0, sizeof(midi->notes));
}

static bool midi_connected(const eng_midi_t *midi, int32_t port)
{
    if (port < 0) return false;
    return port < midi->device_count || ((size_t)port < midi->connections.count &&
        NMO_ARRAY_DATA(uint8_t, &midi->connections)[port] != 0);
}

/* OpenMidiIn: false when a port is open already or there is no such device */
static bool midi_open(eng_midi_t *midi, int32_t port)
{
    if (midi->open || !midi_connected(midi, port)) {
        return false;
    }
    midi->open = true;
    midi->current_port = port;
    memset(midi->notes, 0, sizeof(midi->notes));
    midi->incoming.count = 0;
    midi->current.count = 0;
    return true;
}

static void midi_update_input(eng_midi_t *midi)
{
    if (midi->open && !midi_connected(midi, midi->current_port)) midi_close(midi);
    if (!midi->open && midi->input_playing) midi_open(midi, midi->desired_port);
}

static void midi_set_note(eng_midi_t *midi, int32_t note, int32_t channel, bool state)
{
    note = note < 0 ? 0 : note > 127 ? 127 : note;
    channel = channel < 0 ? 0 : channel > 15 ? 15 : channel;
    const int32_t byte = (channel << 4) + (note >> 3);
    const uint8_t bit = (uint8_t)(1u << (note & 7));
    midi->notes[byte] = state ? (uint8_t)(midi->notes[byte] | bit) : (uint8_t)(midi->notes[byte] & ~bit);
}

bool eng_midi_note_active(const nmo_engine_t *engine, int32_t note, int32_t channel)
{
    const eng_midi_t *midi = midi_state(engine);
    if (midi == NULL) return false;
    note = note < 0 ? 0 : note > 127 ? 127 : note;
    channel = channel < 0 ? 0 : channel > 15 ? 15 : channel;
    return (midi->notes[(channel << 4) + (note >> 3)] & (1u << (note & 7))) != 0;
}

bool nmo_engine_midi_note_active(const nmo_engine_t *engine, int32_t note, int32_t channel)
{
    return engine != NULL && eng_midi_note_active(engine, note, channel);
}

nmo_status_t nmo_engine_midi_input(nmo_engine_t *engine, uint32_t message, uint32_t time)
{
    eng_midi_t *midi = midi_state(engine);
    if (engine == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (midi == NULL || !midi->open) {
        return NMO_ERR_INVALID_STATE;
    }
    eng_midi_message_t *slot = NULL;
    if (!NMO_ARRAY_PUSH(&midi->incoming, engine->world_allocator, slot)) {
        return NMO_ERR_NOMEM;
    }
    *slot = (eng_midi_message_t){(uint8_t)(message & 0x0Fu), (uint8_t)((message & 0xF0u) >> 4),
                                 (uint8_t)((message >> 8) & 0xFFu), (uint8_t)((message >> 16) & 0xFFu),
                                 time};
    /* Note On with a velocity holds the note; Note Off, or On without one, lets it go */
    if (slot->command == NMO_ENGINE_MIDI_NOTE_ON || slot->command == NMO_ENGINE_MIDI_NOTE_OFF) {
        midi_set_note(midi, slot->note, slot->channel,
                      slot->command == NMO_ENGINE_MIDI_NOTE_ON && slot->attack != 0);
    }
    return NMO_OK;
}

void nmo_engine_set_midi_input_devices(nmo_engine_t *engine, int32_t count)
{
    eng_midi_t *midi = midi_state(engine);
    if (midi != NULL) {
        midi->device_count = count > 0 ? count : 0;
        midi->connections.count = 0;
        midi_update_input(midi);
    }
}

nmo_status_t nmo_engine_set_midi_input_connections(nmo_engine_t *engine,
    const uint8_t *connected, size_t count)
{
    if (engine == NULL || count > INT32_MAX || (count != 0 && connected == NULL))
        return NMO_ERR_INVALID_ARGUMENT;
    eng_midi_t *midi = midi_state(engine);
    if (midi == NULL) return NMO_ERR_INVALID_STATE;
    if (count != 0) {
        if (!NMO_ARRAY_RESERVE(uint8_t, &midi->connections, count, engine->world_allocator))
            return NMO_ERR_NOMEM;
        memcpy(midi->connections.data, connected, count);
    }
    midi->connections.count = count;
    midi->device_count = 0;
    midi_update_input(midi);
    return NMO_OK;
}

int32_t nmo_engine_midi_input_port(const nmo_engine_t *engine)
{
    const eng_midi_t *midi = midi_state(engine);
    return midi != NULL && midi->open ? midi->current_port : -1;
}

void eng_midi_add_block_ref(nmo_engine_t *engine)
{
    eng_midi_t *midi = midi_state(engine);
    if (midi != NULL) midi->block_refs++;
}

void eng_midi_set_desired_port(nmo_engine_t *engine, int32_t port)
{
    eng_midi_t *midi = midi_state(engine);
    if (midi != NULL) midi->desired_port = port;
}

void nmo_engine_midi_add_input_user(nmo_engine_t *engine)
{
    if (engine != NULL) eng_midi_add_block_ref(engine);
}

void nmo_engine_midi_request_input_port(nmo_engine_t *engine, int32_t port)
{
    if (engine != NULL) eng_midi_set_desired_port(engine, port);
}

const eng_midi_message_t *eng_midi_messages(const nmo_engine_t *engine, size_t *out_count)
{
    const eng_midi_t *midi = midi_state(engine);
    if (midi == NULL) {
        *out_count = 0;
        return NULL;
    }
    *out_count = midi->current.count;
    return midi->current.data;
}

bool nmo_engine_midi_frame_message(const nmo_engine_t *engine, size_t index,
    nmo_engine_midi_message_t *message)
{
    const eng_midi_t *midi = midi_state(engine);
    if (midi == NULL || message == NULL || index >= midi->current.count) return false;
    const eng_midi_message_t *entry = &NMO_ARRAY_DATA(eng_midi_message_t, &midi->current)[index];
    *message = (nmo_engine_midi_message_t){entry->channel, entry->command, entry->note, entry->attack,
                                          entry->time};
    return true;
}

/* MidiManager::PreProcess: this frame's messages are those received since the last */
static void midi_pre_process(nmo_engine_t *engine, void *manager_state)
{
    (void)engine;
    eng_midi_t *midi = (eng_midi_t *)manager_state;
    /* listFromCallBack.Swap(listForBehaviors): the behaviors' list was emptied after the last frame */
    nmo_allocator_t *allocator = engine->world_allocator;
    if (!NMO_ARRAY_RESERVE(eng_midi_message_t, &midi->current, 0u, allocator) ||
        !NMO_ARRAY_RESERVE(eng_midi_message_t, &midi->incoming, 0u, allocator)) {
        return;
    }
    (void)nmo_array_swap(&midi->current, &midi->incoming);
    midi->incoming.count = 0;
}

/* MidiManager::PostProcess: the messages dropped; a port asked for opened in place of the open one */
static void midi_post_process(nmo_engine_t *engine, void *manager_state)
{
    (void)engine;
    eng_midi_t *midi = (eng_midi_t *)manager_state;
    midi->current.count = 0;
    if (midi->open && midi->current_port != midi->desired_port) {
        midi_close(midi);
    }
    midi_update_input(midi);
}

void eng_midi_reset(nmo_engine_t *engine)
{
    eng_midi_t *midi = midi_state(engine);
    if (midi != NULL) {
        midi->input_playing = false;
        midi_close(midi);
    }
}

void eng_midi_play(nmo_engine_t *engine)
{
    eng_midi_t *midi = midi_state(engine);
    if (midi == NULL) return;
    midi->input_playing = midi->block_refs > 0;
    midi_update_input(midi);
}

/* ---- Midi sounds ---- */

/* MidiSound::OpenFile: a standard MIDI file ("MThd") through the sound paths opens */
static bool midi_file_opens(nmo_engine_t *engine, const char *name, float *duration)
{
    size_t size = 0;
    unsigned char *bytes =
        name != NULL && name[0] != '\0'
            ? eng_read_path_file(engine, engine->host_allocator, name, 2, &size)
            : NULL;
    bool ok = bytes != NULL && size >= 4 && memcmp(bytes, "MThd", 4) == 0;
    if (ok) *duration = nmo_audio_midi_duration(engine->host_allocator, bytes, size);
    eng_storage_free(engine->host_allocator, bytes);
    return ok;
}

eng_midi_sound_t *eng_midi_sound(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_midi_t *midi = midi_state(engine);
    if (midi == NULL || midi->sound_cid == 0 || id == 0) return NULL;
    eng_midi_sound_t *existing = nmo_world_get_mut(engine->world, id, midi->sound_cid);
    if (existing != NULL && existing->id == id) {
        return existing;
    }
    nmo_world_row_t object_row;
    if (!nmo_world_resolve(engine->world, id, &object_row) || object_row.class_id != NMO_CID_MIDISOUND) {
        return NULL;
    }
    const nmo_midisound_state_t *state = nmo_world_row_get(&object_row, NMO_CID_MIDISOUND);
    /* CKMidiSound::Load: the file the chunk names, else the sound's own */
    const char *name = state == NULL ? NULL
                       : state->has_midi_file_name && state->midi_file_name != NULL ? state->midi_file_name
                                                                                    : state->base.file_name;
    eng_midi_sound_t *sound = nmo_world_get_mut(engine->world, id, midi->sound_cid);
    if (sound == NULL) {
        return NULL;
    }
    char *file = name ? eng_storage_strdup(engine->world_allocator, name) : NULL;
    if (name && !file) {
        return NULL;
    }
    memset(sound, 0, sizeof(*sound));
    sound->id = id;
    sound->file = file;
    float duration = 0;
    bool opened = midi_file_opens(engine, file, &duration);
    sound = nmo_world_get_mut(engine->world, id, midi->sound_cid);
    if (sound != NULL) {
        sound->state = opened ? ENG_MIDI_OPENED : ENG_MIDI_NOFILE;
        sound->duration = duration;
    }
    return sound;
}

void eng_midi_sound_play(eng_midi_sound_t *sound)
{
    if (sound->state == ENG_MIDI_OPENED) {
        sound->state = ENG_MIDI_PLAYING;
        sound->position = 0.0f;
        sound->starts++;
    }
}

void eng_midi_sound_stop(eng_midi_sound_t *sound)
{
    if (sound->state == ENG_MIDI_PLAYING || sound->state == ENG_MIDI_PAUSED) {
        sound->state = ENG_MIDI_OPENED;
        sound->position = 0.0f;
    }
}

void eng_midi_sound_pause(eng_midi_sound_t *sound)
{
    if (sound->state == ENG_MIDI_PLAYING) {
        sound->state = ENG_MIDI_PAUSED;
    }
}

void eng_midi_sound_restart(eng_midi_sound_t *sound)
{
    if (sound->state == ENG_MIDI_PAUSED) {
        sound->state = ENG_MIDI_PLAYING;
    } else if (sound->state == ENG_MIDI_OPENED) {
        eng_midi_sound_play(sound);
    }
}

bool nmo_engine_midi_sound_control(nmo_engine_t *engine, nmo_object_id_t id,
    nmo_engine_midi_sound_action_t action)
{
    eng_midi_sound_t *sound = engine != NULL && id != 0 ? eng_midi_sound(engine, id) : NULL;
    if (sound == NULL) return false;
    switch (action) {
    case NMO_ENGINE_MIDI_PREPARE:
        break;
    case NMO_ENGINE_MIDI_PLAY:
        eng_midi_sound_play(sound);
        break;
    case NMO_ENGINE_MIDI_STOP:
        eng_midi_sound_stop(sound);
        break;
    case NMO_ENGINE_MIDI_PAUSE:
        eng_midi_sound_pause(sound);
        break;
    case NMO_ENGINE_MIDI_RESUME:
        if (sound->state == ENG_MIDI_PAUSED) eng_midi_sound_restart(sound);
        break;
    case NMO_ENGINE_MIDI_TOGGLE_PAUSE:
        if (sound->state == ENG_MIDI_PLAYING) eng_midi_sound_pause(sound);
        else eng_midi_sound_restart(sound);
        break;
    default:
        return false;
    }
    return true;
}

/* The midi sounds move on by the frame time */
static void midi_sounds_begin_frame(nmo_engine_t *engine, void *manager_state)
{
    eng_midi_t *midi = (eng_midi_t *)manager_state;
    if (midi->sound_cid == 0) return;
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world,
                          &(nmo_world_query_desc_t){.class_id = NMO_CID_MIDISOUND, .derived = false},
                          &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            eng_midi_sound_t *sound = nmo_world_get_mut(engine->world, it.ids[i], midi->sound_cid);
            if (sound != NULL && sound->id != 0 && sound->state == ENG_MIDI_PLAYING) {
                sound->position += engine->delta;
                if (sound->duration > 0 && sound->position >= sound->duration)
                    eng_midi_sound_stop(sound);
            }
        }
    }
}

const nmo_engine_midi_voice_t *nmo_engine_midi_voices(nmo_engine_t *engine, size_t *out_count)
{
    eng_midi_t *midi = midi_state(engine);
    if (midi == NULL) {
        if (out_count != NULL) *out_count = 0;
        return NULL;
    }
    midi->voices.count = 0;
    if (midi->sound_cid != 0) {
        nmo_world_iter_t it;
        nmo_world_query_begin(engine->world,
                              &(nmo_world_query_desc_t){.class_id = NMO_CID_MIDISOUND, .derived = false},
                              &it);
        while (nmo_world_query_next(&it)) {
            for (uint32_t i = 0; i < it.count; i++) {
                const eng_midi_sound_t *sound = nmo_world_get(engine->world, it.ids[i], midi->sound_cid);
                nmo_engine_midi_voice_t *voice = NULL;
                if (sound == NULL || sound->id == 0 ||
                    (sound->state != ENG_MIDI_PLAYING && sound->state != ENG_MIDI_PAUSED) ||
                    !NMO_ARRAY_PUSH(&midi->voices, engine->world_allocator, voice)) {
                    continue;
                }
                *voice = (nmo_engine_midi_voice_t){sound->id, sound->file, sound->starts, sound->position,
                                                   sound->state == ENG_MIDI_PAUSED};
            }
        }
    }
    if (out_count != NULL) {
        *out_count = midi->voices.count;
    }
    return midi->voices.data;
}

static const eng_engine_hooks_t midi_engine_hooks = {
    .order = ENG_STAGE_MIDI,
    .begin_frame = midi_sounds_begin_frame,
    .after_pre_process = midi_pre_process,
    .after_post_process = midi_post_process,
};

const eng_manager_desc_t eng_midi_desc = {
    .name = "midi",
    .state_size = sizeof(eng_midi_t),
    .slot = ENG_MANAGER_SLOT_MIDI,
    .init = midi_init,
    .destroy = free_midi,
    .engine_hooks = &midi_engine_hooks,
};
