/** @file sound.c Wave sound properties and proximity gain. */

#include "gravity.h"
#include "engine/sdk/nmo_engine_sound.h"

#include <math.h>

int tt_gravity_get_sound_properties(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t sound = nmo_engine_block_target(b);
    static const nmo_engine_sound_control_t controls[] = {
        NMO_ENGINE_SOUND_GAIN, NMO_ENGINE_SOUND_PITCH, NMO_ENGINE_SOUND_PAN,
    };
    for (int i = 0; i < 3; i++) {
        float value;
        if (!nmo_engine_sound_read_control(engine, sound, controls[i], &value)) {
            return NMO_ENGINE_BR_PARAMETERERROR;
        }
        nmo_engine_block_set_output_value(b, i, &value, sizeof(value));
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

int tt_gravity_proximity_volume_control(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t on = 0;
    if (nmo_engine_block_is_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        nmo_engine_block_set_local_value(b, 0, &on, sizeof(on));
    } else if (nmo_engine_block_is_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        on = 1;
        nmo_engine_block_set_local_value(b, 0, &on, sizeof(on));
    } else {
        on = bb_local_int(b, 0, 0) & 0xFF;
    }
    nmo_object_id_t object1 = nmo_engine_block_get_input_object(b, 0);
    nmo_object_id_t object2 = nmo_engine_block_get_input_object(b, 1);
    if (!gravity_has_entity(b, object1) || !gravity_has_entity(b, object2)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_vector_t pos = gravity_position(b, object2, object1);
    float distance = pos.z * pos.z + pos.y * pos.y + pos.x * pos.x;
    float near_distance = bb_input_float(b, 2, 0.0f), far_distance = bb_input_float(b, 3, 10.0f);
    near_distance *= near_distance;
    far_distance *= far_distance;
    float range = far_distance - near_distance;
    float x;
    if (range > 0.0f) {
        x = distance < far_distance
                ? (distance > near_distance ? 1.0f - (distance - near_distance) / range : 1.0f)
                : 0.0f;
    } else {
        x = distance <= near_distance ? 1.0f : 0.0f;
    }
    nmo_object_id_t sound = nmo_engine_block_get_input_object(b, 4);
    if (!nmo_engine_sound_get_settings(engine, sound, NULL)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    /* CalcGain */
    float gain = x > 1.0f ? 1.0f : x >= 0.0f ? (float)(pow(50.0, (double)x) * 0.02) : 0.0f;
    nmo_engine_sound_set_control(engine, sound, NMO_ENGINE_SOUND_GAIN, gain);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, sound, 0);
    if (on != 0) {
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    bb_activate_output(b, 1);
    return NMO_ENGINE_BR_OK;
}
