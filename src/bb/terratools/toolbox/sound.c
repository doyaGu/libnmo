/** @file sound.c TT Toolbox sound blocks. */

#include "blocks.h"
#include "engine/sdk/nmo_engine_sound.h"

/*
 * TT_LinearVolume: a volume in [0, 1] made linear, 0.02 * 50^x: 1 above 1,
 * 0 at 0.01 or below (and for a NaN, as the x87 compares it).
 */
int tt_toolbox_linear_volume(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    float x = 0.0f;
    nmo_engine_block_get_input_value(b, 0, &x, sizeof(x));
    float linear = nmo_engine_linear_volume(x);
    nmo_engine_block_set_output_value(b, 0, &linear, sizeof(linear));
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_LoadMotorSettings: the motor settings every TT_MotorSound uses, from
 * SettingsFile: a Volume line, then a line of pitches, speeds and fades for
 * each sound (Loading Finished). A value the file does not have stays as it
 * was. Error when the file is missing, or empty, which reads the same here.
 */
int tt_toolbox_load_motor_settings(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    const char *name = bb_input_c_string(b, 0);
    bool loaded = nmo_engine_load_motor_settings(engine, name);
    if (!loaded && nmo_engine_debug_mode(engine)) {
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, 0, 0);
    }
    bb_activate_output(b, loaded ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

static void motor_sounds_stop(nmo_engine_block_t *b)
{
    for (int i = 1; i <= 3; i++) {
        nmo_engine_sound_stop(nmo_engine_block_engine(b), nmo_engine_block_get_input_object(b, i), 0.0f);
    }
}

/*
 * TT_MotorSound: three looping sounds an engine's Speed plays through, each
 * in its band of the motor settings, its pitch rising over the band and its
 * volume (Volume x GlobalVolume x its fade) fading at the ends; out of its
 * band a sound stops. The first frame after the script is activated starts
 * all three, silent. Start Playing each frame; Stop stops them (End
 * Playing), as does the script's deactivation.
 */
int tt_toolbox_motor_sound(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        motor_sounds_stop(b);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 0);
    bool first = bb_local_int(b, 0, 0) != 0;
    float speed = bb_input_float(b, 0, 0.0f);
    nmo_engine_block_read_motor_gain(b, 4);
    nmo_object_id_t sounds[3];
    for (int i = 0; i < 3; i++) {
        sounds[i] = nmo_engine_block_get_input_object(b, i + 1);
        if (!nmo_engine_sound_get_settings(engine, sounds[i], NULL)) {
            return NMO_ENGINE_BR_PARAMETERERROR;
        }
    }
    if (first) {
        nmo_engine_block_start_motor_sounds(b, sounds);
        bb_set_local_int(b, 0, 0);
    }
    float pitch[3] = {0}, volume[3] = {0};
    nmo_engine_block_update_motor_sounds(b, sounds, speed, pitch, volume);
    for (int i = 0; i < 3; i++) {
        nmo_engine_block_set_output_value(b, 2 * i, &pitch[i], sizeof(float));
        nmo_engine_block_set_output_value(b, 2 * i + 1, &volume[i], sizeof(float));
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* Activating the script makes the next frame the first; deactivating it stops the sounds. */
int tt_toolbox_motor_sound_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_ACTIVATESCRIPT) {
        bb_set_local_int(b, 0, 1);
    } else if (message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        motor_sounds_stop(b);
    }
    return NMO_ENGINE_BR_OK;
}
