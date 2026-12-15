/**
 * @file playback.c
 * @brief Wave playback, instances and gain, pitch and panning controls.
 */

#include "../../block_util.h"
#include "sounds.h"

#include "engine/sdk/nmo_engine_sound.h"
#include "type/nmo_object_guids.h"

/* Play takes priority over Pause or Resume, which takes priority over Stop. */
static int bb_wave_player(nmo_engine_block_t *block)
{
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t sound = nmo_engine_block_target(block);
    if (!nmo_engine_sound_get_settings(engine, sound, NULL)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    if (bb_input_active(block, 0)) {
        bb_deactivate_input(block, 0);
        bool loop = bb_input_int(block, 2, 0) != 0;
        nmo_engine_block_play_sound(block, sound, loop, bb_input_float(block, 0, 0.0f));
        bb_activate_output(block, 0);
        return loop ? NMO_ENGINE_BR_OK : NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    if (nmo_engine_block_input_count(block) > 2 && bb_input_active(block, 2)) {
        bb_deactivate_input(block, 2);
        bb_activate_output(block, 2);
        if (nmo_engine_sound_pause(engine, sound)) {
            return NMO_ENGINE_BR_OK;
        }
        if (nmo_engine_sound_resume(engine, sound)) {
            return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
        }
    }
    if (bb_input_active(block, 1)) {
        bb_deactivate_input(block, 1);
        float fade_out = bb_input_float(block, 1, 0.0f);
        nmo_engine_sound_stop(engine, sound, fade_out);
        if (fade_out == 0.0f) {
            bb_activate_output(block, 1);
            return NMO_ENGINE_BR_OK;
        }
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    if (!nmo_engine_sound_is_playing(engine, sound)) {
        bb_activate_output(block, 1);
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* The legacy player reads the sound from input 0 and pulses Out immediately. */
static int bb_wave_player_old(nmo_engine_block_t *block)
{
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t sound = nmo_engine_block_get_input_object(block, 0);
    if (!nmo_engine_sound_get_settings(engine, sound, NULL)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    if (bb_input_active(block, 0)) {
        bb_deactivate_input(block, 0);
        nmo_engine_block_play_sound(block, sound, bb_input_int(block, 3, 0) != 0, bb_input_float(block, 1, 0.0f));
    } else if (bb_input_active(block, 1)) {
        bb_deactivate_input(block, 1);
        nmo_engine_sound_stop(engine, sound, bb_input_float(block, 2, 0.0f));
    }
    bb_activate_output(block, 0);
    return NMO_ENGINE_BR_OK;
}

static int cb_wave_player(nmo_engine_block_t *block, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD &&
        nmo_guid_equals(nmo_engine_block_input_parameter_type(block, 0), CKPGUID_WAVESOUND)) {
        nmo_engine_block_set_function(block, bb_wave_player_old);
    }
    return NMO_ENGINE_BR_OK;
}

/* Legacy layouts take the sound as their first parameter input. */
static int sound_control(nmo_engine_block_t *block, bool legacy, nmo_engine_sound_control_t control)
{
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t sound = legacy ? nmo_engine_block_get_input_object(block, 0)
                                  : nmo_engine_block_target(block);
    /* A directly bound float has no demand effects. Avoid fetching a full
       settings record just for a default that the input will overwrite. */
    float value;
    if (nmo_engine_block_try_read_inputs(block, legacy ? 1 : 0, 1, sizeof(value), &value)) {
        if (!nmo_engine_sound_try_set_control(engine, sound, control, value)) return NMO_ENGINE_BR_OK;
    } else {
        /* Validate the target before running an operation. It can replace
           or destroy the sound, so the write must resolve the ID again. */
        nmo_engine_sound_settings_t settings;
        if (!nmo_engine_sound_get_settings(engine, sound, &settings)) return NMO_ENGINE_BR_OK;
        const float fallback = control == NMO_ENGINE_SOUND_GAIN ? 1.0f
            : control == NMO_ENGINE_SOUND_PITCH ? settings.pitch : 0.0f;
        value = bb_input_float(block, legacy ? 1 : 0, fallback);
        nmo_engine_sound_set_control(engine, sound, control, value);
    }
    nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, sound, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_volume_control(nmo_engine_block_t *block)
{
    return sound_control(block, false, NMO_ENGINE_SOUND_GAIN);
}

static int bb_volume_control_old(nmo_engine_block_t *block)
{
    return sound_control(block, true, NMO_ENGINE_SOUND_GAIN);
}

static int bb_pitch_control(nmo_engine_block_t *block)
{
    return sound_control(block, false, NMO_ENGINE_SOUND_PITCH);
}

static int bb_pitch_control_old(nmo_engine_block_t *block)
{
    return sound_control(block, true, NMO_ENGINE_SOUND_PITCH);
}

static int bb_panning_control(nmo_engine_block_t *block)
{
    return sound_control(block, false, NMO_ENGINE_SOUND_PAN);
}

static int bb_panning_control_old(nmo_engine_block_t *block)
{
    return sound_control(block, true, NMO_ENGINE_SOUND_PAN);
}

/* The parameter type distinguishes the old layout at load time. */
static bool sound_input_first(nmo_engine_block_t *block, uint32_t message)
{
    return message == NMO_ENGINE_MSG_LOAD &&
           nmo_guid_equals(nmo_engine_block_input_parameter_type(block, 0), CKPGUID_WAVESOUND);
}

static int cb_volume_control(nmo_engine_block_t *block, uint32_t message)
{
    if (sound_input_first(block, message)) {
        nmo_engine_block_set_function(block, bb_volume_control_old);
    }
    return NMO_ENGINE_BR_OK;
}

static int cb_pitch_control(nmo_engine_block_t *block, uint32_t message)
{
    if (sound_input_first(block, message)) {
        nmo_engine_block_set_function(block, bb_pitch_control_old);
    }
    return NMO_ENGINE_BR_OK;
}

static int cb_panning_control(nmo_engine_block_t *block, uint32_t message)
{
    if (sound_input_first(block, message)) {
        nmo_engine_block_set_function(block, bb_panning_control_old);
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_play_sound_instance(nmo_engine_block_t *block)
{
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    nmo_object_id_t sound = nmo_engine_block_target(block);
    if (!nmo_engine_sound_get_settings(nmo_engine_block_engine(block), sound, NULL)) return NMO_ENGINE_BR_OK;

    /* The placement inputs are evaluated before the attempt to create an instance. */
    nmo_engine_sound_placement_t placement;
    placement.background = bb_input_int(block, 0, 0) != 0;
    placement.attached = nmo_engine_block_get_input_object(block, 1);
    placement.position = (nmo_vector_t){0};
    nmo_engine_block_get_input_value(block, 2, &placement.position, sizeof(placement.position));
    placement.direction = (nmo_vector_t){.z = 1.0f};
    nmo_engine_block_get_input_value(block, 3, &placement.direction, sizeof(placement.direction));
    const float min_delay = bb_input_float(block, 4, 0.0f);
    nmo_engine_t *rt = nmo_engine_block_engine(block);
    uint32_t key = 0;
    const bool has_sound = nmo_engine_play_sound_instance(rt, sound, min_delay, &placement, &key);
    nmo_engine_sound_manager_handle_t manager;
    if (!nmo_engine_sound_manager_capture(rt, &manager)) return NMO_ENGINE_BR_OK;
    float gain = 1.0f;
    nmo_engine_block_get_input_value(block, 5, &gain, sizeof(gain));
    nmo_engine_set_sound_manager_instance_gain(rt, &manager, key, gain);
    if (has_sound) nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, sound, 0);
    return NMO_ENGINE_BR_OK;
}

#define GUID_VOLUME_CONTROL NMO_GUID_INIT(0x33613f21, 0x776b185b)
#define GUID_PITCH_CONTROL NMO_GUID_INIT(0x7b7c731e, 0x175b27a3)
#define GUID_PANNING_CONTROL NMO_GUID_INIT(0x6a5f17af, 0x63480864)

static const nmo_engine_block_desc_t playback_blocks[] = {
    {NMO_GUID_INIT(0x5bde0e45, 0x2e2107d5), "Wave Player", bb_wave_player, cb_wave_player, NULL},
    {GUID_VOLUME_CONTROL, "Volume Control", bb_volume_control, cb_volume_control,
     NULL},
    {GUID_PITCH_CONTROL, "Pitch Control", bb_pitch_control, cb_pitch_control, NULL},
    {GUID_PANNING_CONTROL, "Panning Control", bb_panning_control, cb_panning_control,
     NULL},
    {NMO_GUID_INIT(0x00283a35, 0x38ef6b48), "Play Sound Instance", bb_play_sound_instance, NULL, NULL},
};

nmo_status_t bb_virtools_register_sound_playback(nmo_engine_t *engine)
{
    static const bb_intrinsic_t known[] = {
        {bb_volume_control, NMO_ENGINE_INTRINSIC_SOUND_GAIN, 0},
        {bb_pitch_control, NMO_ENGINE_INTRINSIC_SOUND_PITCH, 0},
        {bb_panning_control, NMO_ENGINE_INTRINSIC_SOUND_PAN, 0},
    };
    return bb_register_intrinsics(engine, playback_blocks, sizeof(playback_blocks) / sizeof(playback_blocks[0]),
                                  known, sizeof(known) / sizeof(known[0]));
}

nmo_status_t bb_virtools_configure_sound_callbacks(nmo_engine_t *engine)
{
    nmo_status_t status = NMO_OK;
    /* Volume, pitch and panning controls subscribe only to LOAD. */
    static const nmo_guid_t load_only[] = {GUID_VOLUME_CONTROL, GUID_PITCH_CONTROL, GUID_PANNING_CONTROL};
    for (size_t i = 0; status == NMO_OK && i < sizeof(load_only) / sizeof(*load_only); ++i) {
        status = nmo_engine_configure_block_callback(engine, load_only[i], NMO_ENGINE_CB_LOAD, NULL);
    }
    return status;
}
