/**
 * @file manager.c
 * @brief Listener setup and global sound fades from Sounds.dll.
 */

#include "../../block_util.h"
#include "sounds.h"

#include "engine/sdk/nmo_engine_sound.h"

typedef struct sound_fade {
    bool increasing;
    bool finished;
} sound_fade_t;

static float fade_gain(nmo_engine_block_t *block, void *data)
{
    sound_fade_t *fade = data;
    float delay = (float)bb_input_int(block, 0, 1000);
    if (delay < 0.0f) delay = 0.0f;
    float elapsed = 0.0f;
    if (bb_input_active(block, 0)) {
        bb_deactivate_input(block, 0);
    } else {
        elapsed = bb_output_float(block, 0) + nmo_engine_block_delta_time(block);
        if (elapsed > delay) elapsed = delay;
    }
    bb_set_output_float(block, 0, elapsed);
    fade->finished = elapsed == delay;
    const float progress = delay > 0.0f ? elapsed / delay : 1.0f;
    return fade->increasing ? progress : 1.0f - progress;
}

static int fade_global_gain(nmo_engine_block_t *block, bool increasing)
{
    sound_fade_t fade = {.increasing = increasing};
    if (!nmo_engine_block_update_sound_gain(block, fade_gain, &fade)) return NMO_ENGINE_BR_OK;
    if (!fade.finished) return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    bb_activate_output(block, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_fade_in(nmo_engine_block_t *block)
{
    return fade_global_gain(block, true);
}

static int bb_fade_out(nmo_engine_block_t *block)
{
    return fade_global_gain(block, false);
}

static int bb_set_listener(nmo_engine_block_t *block)
{
    nmo_engine_t *rt = nmo_engine_block_engine(block);
    nmo_engine_sound_manager_handle_t manager;
    if (!nmo_engine_sound_manager_capture(rt, &manager)) return NMO_ENGINE_BR_OK;
    nmo_object_id_t listener = nmo_engine_block_get_input_object(block, 0);
    if (nmo_engine_set_sound_manager_listener(&manager, listener)) {
        bb_deactivate_input(block, 0);
        bb_activate_output(block, 0);
    }
    return NMO_ENGINE_BR_OK;
}

static bool read_sound_factor(nmo_engine_block_t *block, int input, float *value)
{
    return input >= 0 && nmo_engine_block_get_input_value(block, input, value, sizeof(*value)) == NMO_OK;
}

static int bb_sound_manager_setup(nmo_engine_block_t *block)
{
    nmo_engine_t *rt = nmo_engine_block_engine(block);
    nmo_engine_sound_manager_handle_t manager;
    if (!nmo_engine_sound_manager_capture(rt, &manager)) return NMO_ENGINE_BR_OK;

    nmo_engine_sound_listener_settings_t settings = {0};
    uint32_t mask = 0;
    if (read_sound_factor(block, 0, &settings.distance_factor)) mask |= NMO_ENGINE_SOUND_LISTENER_DISTANCE;
    if (read_sound_factor(block, 1, &settings.rolloff_factor)) mask |= NMO_ENGINE_SOUND_LISTENER_ROLLOFF;
    float tone = 1.0f;
    if (read_sound_factor(block, 2, &tone)) nmo_engine_set_sound_manager_source_tone(rt, &manager, tone);
    if (read_sound_factor(block, 3, &settings.global_gain)) mask |= NMO_ENGINE_SOUND_LISTENER_GAIN;
    if (read_sound_factor(block, 4, &settings.doppler_factor)) mask |= NMO_ENGINE_SOUND_LISTENER_DOPPLER;
    if (nmo_engine_update_sound_manager_listener(&manager, mask, &settings)) {
        bb_deactivate_input(block, 0);
        bb_activate_output(block, 0);
    }
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t manager_blocks[] = {
    {NMO_GUID_INIT(0x742215ea, 0x08a06c46), "Fade In", bb_fade_in, NULL, NULL},
    {NMO_GUID_INIT(0x1b82338f, 0x5a656975), "Fade Out", bb_fade_out, NULL, NULL},
    {NMO_GUID_INIT(0x28cd6341, 0x0cad5793), "Set Listener", bb_set_listener, NULL, NULL},
    {NMO_GUID_INIT(0x04c05c6a, 0x6454792b), "Sound Manager Setup", bb_sound_manager_setup, NULL, NULL},
};

nmo_status_t bb_virtools_register_sound_manager(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, manager_blocks, sizeof(manager_blocks) / sizeof(manager_blocks[0]));
}
