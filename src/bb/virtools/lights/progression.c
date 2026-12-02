/**
 * @file progression.c
 * @brief Light Color Progression and its legacy timing modes.
 */

#include "../../block_util.h"
#include "lights.h"

#include "engine/sdk/nmo_engine_light.h"
#include "type/nmo_param_guids.h"

/* Sample the curve before advancing time. Keep the start color's alpha in all modes. */
typedef enum { FLASH_TIME, FLASH_TIME_INT, FLASH_STEPS } flash_mode_t;

static int light_color_progression(nmo_engine_block_t *b, flash_mode_t mode)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t light = nmo_engine_block_target(b);
    if (!nmo_engine_light_get(engine, light, NULL)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    float elapsed = 0.0f;
    int32_t steps = 0;
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        nmo_engine_block_set_local_value(b, 0, &elapsed, sizeof(elapsed));
    } else {
        if (mode == FLASH_STEPS) {
            steps = bb_local_int(b, 0, 0);
        } else {
            elapsed = bb_local_float(b, 0, 0.0f);
        }
        bb_deactivate_input(b, 1);
    }
    size_t curve_size = 0;
    const void *curve = nmo_engine_block_input_data(b, 1, &curve_size);
    float color[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, 2, color, sizeof(color));
    bool more;
    if (mode == FLASH_STEPS) {
        int32_t count = bb_input_int(b, 0, 0);
        float y = nmo_engine_curve_y(curve, curve_size, (float)steps / (float)count);
        for (int i = 0; i < 3; i++) {
            color[i] *= y;
        }
        nmo_engine_light_write(engine, light, NMO_ENGINE_LIGHT_COLOR, color, sizeof(color));
        steps++;
        more = steps < count;
        if (more) {
            bb_set_local_int(b, 0, steps);
        }
    } else {
        float duration = mode == FLASH_TIME ? bb_input_float(b, 0, 0.0f) : (float)bb_input_int(b, 0, 0);
        float end[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        nmo_engine_block_get_input_value(b, 3, end, sizeof(end));
        float y = nmo_engine_curve_y(curve, curve_size, elapsed / duration);
        for (int i = 0; i < 3; i++) {
            color[i] += (end[i] - color[i]) * y;
        }
        nmo_engine_light_write(engine, light, NMO_ENGINE_LIGHT_COLOR, color, sizeof(color));
        float delta = nmo_engine_block_delta_time(b);
        elapsed += mode == FLASH_TIME ? delta : (float)(int64_t)delta;
        more = elapsed < duration;
        if (more) {
            nmo_engine_block_set_local_value(b, 0, &elapsed, sizeof(elapsed));
        }
    }
    bb_activate_output(b, more ? 1 : 0);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, light, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_light_color_progression(nmo_engine_block_t *b) { return light_color_progression(b, FLASH_TIME); }

static int bb_light_color_progression_int(nmo_engine_block_t *b) { return light_color_progression(b, FLASH_TIME_INT); }

static int bb_light_color_progression_steps(nmo_engine_block_t *b) { return light_color_progression(b, FLASH_STEPS); }

static int cb_light_color_progression(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_LOAD) {
        return NMO_ENGINE_BR_OK;
    }
    if (bb_local_int(b, 1, 1) == 0) {
        nmo_engine_block_set_function(b, bb_light_color_progression_steps);
    } else if (nmo_engine_block_version(b) < 0x00010005u &&
               !nmo_guid_equals(nmo_engine_block_input_parameter_type(b, 0), CKPGUID_TIME)) {
        nmo_engine_block_set_function(b, bb_light_color_progression_int);
    } else {
        nmo_engine_block_set_function(b, bb_light_color_progression);
    }
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t progression_blocks[] = {
    {NMO_GUID_INIT(0x20171e01, 0x234a1b62), "Light Color Progression", bb_light_color_progression,
     cb_light_color_progression, NULL},
};

nmo_status_t bb_virtools_register_light_progression(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, progression_blocks, sizeof(progression_blocks) / sizeof(progression_blocks[0]));
}
