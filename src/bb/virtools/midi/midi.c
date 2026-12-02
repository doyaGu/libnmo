/**
 * @file midi.c
 * @brief MidiManager.dll's blocks: Read Midi, Midi Event, Switch On Midi
 *        and Set Midi Input Port on the Midi Manager's input port, and Midi
 *        Player on CKMidiSounds.
 */

#include "../../block_util.h"

#include "engine/sdk/nmo_engine_midi.h"

/* MidiManager::AddMidiBBref at CKM_BEHAVIORLOAD (the blocks that read the input port) */
static int cb_midi_input(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD) {
        nmo_engine_midi_add_input_user(nmo_engine_block_engine(b));
    }
    return NMO_ENGINE_BR_OK;
}

static bool is_note_message(const nmo_engine_midi_message_t *message)
{
    return message->command == NMO_ENGINE_MIDI_NOTE_ON || message->command == NMO_ENGINE_MIDI_NOTE_OFF;
}

/*
 * Read Midi: the first message this frame on Channel. Without Ask For All
 * Commands (local 0), a Note On with a velocity gives Note and Attack and
 * activates Activated; another Note On or a Note Off activates Deactivated.
 * With it, any message gives Note, Attack and Command through the one
 * output. Active until Off.
 */
static int bb_read_midi(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
    }
    const int32_t channel = bb_input_int(b, 0, 0);
    const bool all = bb_local_int(b, 0, 0) != 0;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_engine_midi_message_t message;
    for (size_t i = 0; nmo_engine_midi_frame_message(engine, i, &message); ++i) {
        if (message.channel != channel || (!all && !is_note_message(&message))) continue;
        bb_set_output_int(b, 0, message.note);
        bb_set_output_int(b, 1, message.velocity);
        if (all) bb_set_output_int(b, 2, message.command);
        const bool activated = message.command == NMO_ENGINE_MIDI_NOTE_ON && message.velocity != 0;
        bb_activate_output(b, all || activated ? 0 : 1);
        break;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/*
 * Midi Event: Activated once every note (the inputs after Channel) is held
 * on Channel, Deactivated once one is let go; local 0 says whether they all
 * were (On clears it). Active until Off.
 */
static int bb_midi_event(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    bool held = false;
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_set_local_int(b, 0, 0);
    } else {
        held = bb_local_int(b, 0, 0) != 0;
    }
    const int32_t channel = bb_input_int(b, 0, 0);
    const int count = nmo_engine_block_input_parameter_count(b);
    int a = 1;
    for (; a < count; a++) {
        if (!nmo_engine_midi_note_active(nmo_engine_block_engine(b), bb_input_int(b, a, 0), channel)) {
            break;
        }
    }
    if (a == count) {
        if (!held) {
            bb_activate_output(b, 0);
            bb_set_local_int(b, 0, 1);
        }
    } else if (held) {
        bb_activate_output(b, 1);
        bb_set_local_int(b, 0, 0);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/*
 * Switch On Midi: output a - 1 for each held note of input a (after
 * Channel); a Note On or Off of that note this frame sets output parameter
 * a (Attack a) to its velocity. Active until Off.
 */
static int bb_switch_on_midi(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
    }
    const int32_t channel = bb_input_int(b, 0, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    const int count = nmo_engine_block_input_parameter_count(b);
    for (int a = 1; a < count; ++a) {
        const int32_t note = bb_input_int(b, a, 0);
        if (nmo_engine_midi_note_active(engine, note, channel)) bb_activate_output(b, a - 1);
        nmo_engine_midi_message_t message;
        for (size_t i = 0; nmo_engine_midi_frame_message(engine, i, &message); ++i) {
            if (message.channel == channel && is_note_message(&message) && note == message.note) {
                bb_set_output_int(b, a, message.velocity);
            }
        }
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* Set Midi Input Port: the port the manager opens in place of the open one at the frame's end */
static int bb_set_midi_input_port(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_midi_request_input_port(nmo_engine_block_engine(b), bb_input_int(b, 0, 0));
    return NMO_ENGINE_BR_OK;
}

/* The block's midi sound: its first input parameter in old files, else its target */
static nmo_object_id_t player_sound(nmo_engine_block_t *b)
{
    return nmo_engine_block_input_parameter_count(b) > 0 ? nmo_engine_block_get_input_object(b, 0)
                                                         : nmo_engine_block_target(b);
}

/*
 * Midi Player: Play starts the sound from its start (not while it plays or
 * is paused), Stop stops it, Pause/Resume pauses it while it plays and
 * otherwise resumes it (or starts it); each input's output follows. Without
 * a sound, the inputs stay active.
 */
static int bb_midi_player(nmo_engine_block_t *b)
{
    static const nmo_engine_midi_sound_action_t actions[] = {
        NMO_ENGINE_MIDI_PLAY,
        NMO_ENGINE_MIDI_STOP,
        NMO_ENGINE_MIDI_TOGGLE_PAUSE,
    };
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    for (int i = 0; i < 3; ++i) {
        if (bb_input_active(b, i) && nmo_engine_midi_sound_control(engine, player_sound(b), actions[i])) {
            bb_deactivate_input(b, i);
            bb_activate_output(b, i);
        }
    }
    return NMO_ENGINE_BR_OK;
}

/* MidiPlayerCB: a reset stops the sound, a pause pauses it, a resume resumes it when paused */
static int cb_midi_player(nmo_engine_block_t *b, uint32_t message)
{
    nmo_engine_midi_sound_action_t action = NMO_ENGINE_MIDI_PREPARE;
    switch (message) {
    case NMO_ENGINE_MSG_RESET:
        action = NMO_ENGINE_MIDI_STOP;
        break;
    case NMO_ENGINE_MSG_PAUSE:
        action = NMO_ENGINE_MIDI_PAUSE;
        break;
    case NMO_ENGINE_MSG_RESUME:
        action = NMO_ENGINE_MIDI_RESUME;
        break;
    }
    nmo_engine_midi_sound_control(nmo_engine_block_engine(b), player_sound(b), action);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t midi_blocks[] = {
    {NMO_GUID_INIT(0x408c50ed, 0x68ba5988), "Read Midi", bb_read_midi, cb_midi_input, NULL},
    {NMO_GUID_INIT(0x7c652f90, 0x64404377), "Midi Event", bb_midi_event, cb_midi_input, NULL},
    {NMO_GUID_INIT(0x624b1bec, 0x509400a8), "Switch On Midi", bb_switch_on_midi, cb_midi_input, NULL},
    {NMO_GUID_INIT(0x42d96c11, 0x64242546), "Set Midi Input Port", bb_set_midi_input_port, cb_midi_input,
     NULL},
    {NMO_GUID_INIT(0x843cb43a, 0xa12dac48), "Midi Player", bb_midi_player, cb_midi_player, NULL},
};

nmo_status_t bb_virtools_register_midi(nmo_engine_t *engine)
{
    nmo_status_t status = nmo_engine_register_midi_manager(engine);
    return status == NMO_OK
               ? bb_register_blocks(engine, midi_blocks, sizeof(midi_blocks) / sizeof(midi_blocks[0]))
               : status;
}
