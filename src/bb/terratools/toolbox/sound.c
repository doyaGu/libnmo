/** @file sound.c TT Toolbox sound blocks and motor sound bands. */

#include "blocks.h"
#include "engine/sdk/nmo_engine_sound.h"

#include <math.h>

static float linear_volume(float x)
{
    float linear = 0.0f;
    if (x > 1.0f) {
        linear = 1.0f;
    } else if ((double)x > 0.01) { /* against the double 0.01 */
        linear = (float)(pow(50.0, (double)x) * 0.02);
    }
    return linear;
}

static float motor_map(float x, float a, float b, float x_a, float x_b)
{
    return (float)(((double)a - b) / ((double)x_a - x_b) * ((double)x - x_b) + b);
}

static void motor_sound_band(nmo_engine_block_t *b, nmo_object_id_t sound_id,
                             const tt_motor_band_t *band, float motor_volume,
                             float global_volume, float speed, float *pitch, float *volume)
{
    nmo_engine_t *rt = nmo_engine_block_engine(b);
    if (speed < band->speed_min || speed >= band->speed_max) {
        if (nmo_engine_sound_is_playing(rt, sound_id)) {
            nmo_engine_sound_stop(rt, sound_id, 0.0f);
        }
        return;
    }
    *pitch = motor_map(speed, band->pitch_max, band->pitch_min, band->speed_max, band->speed_min);
    nmo_engine_sound_set_control(rt, sound_id, NMO_ENGINE_SOUND_PITCH, *pitch);
    if (speed < band->fade_in) {
        *volume = motor_map(speed, 0.0f, 1.0f, band->speed_min, band->fade_in);
    } else if (speed <= band->fade_out) {
        *volume = 1.0f;
    } else {
        *volume = motor_map(speed, 0.0f, 1.0f, band->speed_max, band->fade_out);
    }
    nmo_engine_sound_set_control(
        rt, sound_id, NMO_ENGINE_SOUND_GAIN, (float)((double)motor_volume * global_volume * *volume));
    if (!nmo_engine_sound_is_playing(rt, sound_id)) {
        nmo_engine_sound_settings_t settings = {0};
        bool looped = nmo_engine_sound_get_settings(rt, sound_id, &settings) && settings.looped;
        nmo_engine_block_play_sound(b, sound_id, looped, 0.0f);
    }
}

/*
 * TT_LinearVolume: a volume in [0, 1] made linear, 0.02 * 50^x: 1 above 1,
 * 0 at 0.01 or below (and for a NaN, as the x87 compares it).
 */
int tt_toolbox_linear_volume(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    float x = 0.0f;
    nmo_engine_block_get_input_value(b, 0, &x, sizeof(x));
    float linear = linear_volume(x);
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
    bool loaded = tt_toolbox_load_motor_config(engine, name);
    if (!loaded && tt_toolbox_debug_mode(engine)) {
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
    float gain = 0.0f;
    if (nmo_engine_block_get_input_value(b, 4, &gain, sizeof(gain)) == NMO_OK) {
        tt_toolbox_set_motor_global_volume(engine, gain);
    }
    nmo_object_id_t sounds[3];
    for (int i = 0; i < 3; i++) {
        sounds[i] = nmo_engine_block_get_input_object(b, i + 1);
        if (!nmo_engine_sound_get_settings(engine, sounds[i], NULL)) {
            return NMO_ENGINE_BR_PARAMETERERROR;
        }
    }
    if (first) {
        for (int i = 0; i < 3; i++) {
            nmo_engine_sound_set_control(engine, sounds[i], NMO_ENGINE_SOUND_GAIN, 0.0f);
        }
        for (int i = 0; i < 3; i++) {
            nmo_engine_block_play_sound(b, sounds[i], true, 0.0f);
        }
        bb_set_local_int(b, 0, 0);
    }
    float pitch[3] = {0}, volume[3] = {0};
    float motor_volume = 1.0f, global_volume = 1.0f;
    tt_motor_band_t bands[3];
    if (tt_toolbox_read_motor_config(engine, &motor_volume, &global_volume, bands)) {
        for (int i = 0; i < 3; i++) {
            motor_sound_band(b, sounds[i], &bands[i], motor_volume, global_volume, speed,
                             &pitch[i], &volume[i]);
        }
    }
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
