/** @file motor_sound.c Motor sound bands, settings and gains. */
#include "../../kernel/graph/toolbox.h"
#include "audio.h"
#include "engine/sdk/nmo_engine_sound.h"

#include <math.h>
#include <stdlib.h>

float nmo_engine_linear_volume(float x)
{
    float linear = 0.0f;
    if (x > 1.0f) {
        linear = 1.0f;
    } else if ((double)x > 0.01) { /* against the double 0.01 */
        linear = (float)(pow(50.0, (double)x) * 0.02);
    }
    return linear;
}

/* fscanf with a format of text, white space and %f: the floats read go to `out` in order up
   to the first thing that does not match, and `*text` moves past what matched. */
static void motor_scan(const char **text, const char *format, float *const *out)
{
    const char *s = *text;
    int n = 0;
    for (const char *f = format; *f != '\0'; f++) {
        if (*f == ' ' || *f == '\n') {
            while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') {
                s++;
            }
        } else if (f[0] == '%' && f[1] == 'f') {
            f++;
            while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') {
                s++;
            }
            char *end = NULL;
            double value = strtod(s, &end);
            if (end == s) {
                break;
            }
            *out[n++] = (float)value;
            s = end;
        } else if (*s == *f) {
            s++;
        } else {
            break;
        }
    }
    *text = s;
}

bool nmo_engine_load_motor_settings(nmo_engine_t *engine, const char *name)
{
    if (eng_toolbox_state(engine) == NULL) return false;
    size_t size = 0;
    unsigned char *data = name != NULL ? eng_read_file(engine, name, &size) : NULL;
    char *text = data != NULL ? (char *)malloc(size + 1u) : NULL;
    if (text == NULL) {
        free(data);
        return false;
    }
    memcpy(text, data, size);
    text[size] = '\0';
    free(data);
    toolbox_state_t *tt = eng_toolbox_state(engine);
    const char *p = text;
    float *volume[1] = {&tt->motor_volume};
    motor_scan(&p, "Volume:%f\n", volume);
    for (int i = 0; i < 3; i++) {
        motor_band_t *band = &tt->motor_bands[i];
        float *fields[6] = {&band->pitch_max, &band->pitch_min, &band->speed_max,
                            &band->speed_min, &band->fade_in, &band->fade_out};
        motor_scan(&p, "PitchMax:%f PitchMin:%f vMax:%f vMin:%f vFadeIn:%f vFadeOut:%f\n", fields);
    }
    free(text);
    return true;
}

/* The DLL's line through (x_b, b) and (x_a, a), at x */
static float motor_map(float x, float a, float b, float x_a, float x_b)
{
    return (float)(((double)a - b) / ((double)x_a - x_b) * ((double)x - x_b) + b);
}

static bool motor_sound_playing(const eng_sound_t *sound)
{
    return sound->playing && !sound->paused;
}

/* One sound of TT_MotorSound at `speed`: its pitch and volume (0 when out of its band) */
static void motor_sound_band(nmo_engine_block_t *b, eng_sound_t *sound, const motor_band_t *band,
                             float speed, float *pitch, float *volume)
{
    toolbox_state_t *tt = eng_toolbox_state(b->engine);
    if (speed < band->speed_min || speed >= band->speed_max) {
        if (motor_sound_playing(sound)) {
            eng_sound_stop(sound, 0.0f);
        }
        return;
    }
    *pitch = motor_map(speed, band->pitch_max, band->pitch_min, band->speed_max, band->speed_min);
    nmo_wavesound_state_t *state = eng_sound_state_mut(b->engine, sound->id);
    if (state != NULL) state->pitch = *pitch;
    if (speed < band->fade_in) {
        *volume = motor_map(speed, 0.0f, 1.0f, band->speed_min, band->fade_in);
    } else if (speed <= band->fade_out) {
        *volume = 1.0f;
    } else {
        *volume = motor_map(speed, 0.0f, 1.0f, band->speed_max, band->fade_out);
    }
    state = eng_sound_state_mut(b->engine, sound->id);
    if (state != NULL) state->gain = (float)((double)tt->motor_volume * tt->motor_global_volume * *volume);
    if (!motor_sound_playing(sound)) {
        eng_sound_play(b, sound, state != NULL && (state->state_flags & CK_WAVESOUND_LOOPED) != 0, 0.0f);
    }
}

void nmo_engine_block_read_motor_gain(nmo_engine_block_t *block, int input)
{
    toolbox_state_t *state = eng_toolbox_state(block->engine);
    if (state != NULL) {
        nmo_engine_block_get_input_value(block, input, &state->motor_global_volume, sizeof(float));
    }
}

void nmo_engine_block_start_motor_sounds(nmo_engine_block_t *block, const nmo_object_id_t ids[3])
{
    for (int i = 0; i < 3; i++) {
        nmo_wavesound_state_t *state = eng_sound(block->engine, ids[i]) != NULL
            ? eng_sound_state_mut(block->engine, ids[i]) : NULL;
        if (state != NULL) {
            state->state_flags |= CK_WAVESOUND_LOOPED;
            state->gain = 0.0f;
        }
    }
    for (int i = 0; i < 3; i++) {
        nmo_engine_block_play_sound(block, ids[i], true, 0.0f);
    }
}

void nmo_engine_block_update_motor_sounds(nmo_engine_block_t *block, const nmo_object_id_t ids[3],
    float speed, float pitch[3], float volume[3])
{
    const toolbox_state_t *state = eng_toolbox_state(block->engine);
    if (state == NULL) return;
    for (int i = 0; i < 3; i++) {
        eng_sound_t *sound = eng_sound(block->engine, ids[i]);
        if (sound != NULL) {
            motor_sound_band(block, sound, &state->motor_bands[i], speed, &pitch[i], &volume[i]);
        }
    }
}
