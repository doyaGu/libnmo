/** @file nmo_engine_midi.h MIDI input and sound controls for behaviors. */

#ifndef NMO_PUBLIC_ENGINE_MIDI_H
#define NMO_PUBLIC_ENGINE_MIDI_H

#include "engine/nmo_engine.h"

#define NMO_ENGINE_MIDI_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_MIDI_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

#define NMO_ENGINE_MIDI_NOTE_OFF 8u
#define NMO_ENGINE_MIDI_NOTE_ON 9u

typedef struct nmo_engine_midi_message {
    uint8_t channel, command, note, velocity;
    uint32_t time;
} nmo_engine_midi_message_t;

/** Register the MIDI manager's engine lifecycle callbacks. */
NMO_API nmo_status_t nmo_engine_register_midi_manager(nmo_engine_t *engine);
/** Record that a loaded behavior uses the MIDI input port. */
NMO_API void nmo_engine_midi_add_input_user(nmo_engine_t *engine);
/** Request a port change at the end of the frame. */
NMO_API void nmo_engine_midi_request_input_port(nmo_engine_t *engine, int32_t port);
/** Check for a held note, clamping the note and channel to their MIDI ranges. */
NMO_API bool nmo_engine_midi_note_active(const nmo_engine_t *engine, int32_t note, int32_t channel);
/** Copy a message from the current frame in arrival order. Return false past the last message. */
NMO_API bool nmo_engine_midi_frame_message(const nmo_engine_t *engine, size_t index,
                                           nmo_engine_midi_message_t *message);

typedef enum nmo_engine_midi_sound_action {
    NMO_ENGINE_MIDI_PREPARE,
    NMO_ENGINE_MIDI_PLAY,
    NMO_ENGINE_MIDI_STOP,
    NMO_ENGINE_MIDI_PAUSE,
    NMO_ENGINE_MIDI_RESUME,
    NMO_ENGINE_MIDI_TOGGLE_PAUSE,
} nmo_engine_midi_sound_action_t;

/** Prepare or control a MIDI sound. Return false if no sound can be resolved.
 * RESUME applies to paused playback. TOGGLE_PAUSE can also start an idle sound. */
NMO_API bool nmo_engine_midi_sound_control(nmo_engine_t *engine, nmo_object_id_t sound,
                                           nmo_engine_midi_sound_action_t action);

#ifdef __cplusplus
}
#endif

#endif /* NMO_PUBLIC_ENGINE_MIDI_H */
