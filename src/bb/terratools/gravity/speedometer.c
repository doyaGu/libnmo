/** @file speedometer.c World-space speed and relative range outputs. */

#include "gravity.h"

#include <math.h>

int tt_gravity_speedometer(nmo_engine_block_t *b)
{
    nmo_object_id_t entity = nmo_engine_block_target(b);
    if (!gravity_has_entity(b, entity)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bool relative = bb_local_int(b, 1, 0) != 0;
    int32_t frames = bb_local_int(b, 2, 1);
    float delta = nmo_engine_block_delta_time(b);
    if (frames > 1) {
        delta *= (float)frames;
    }
    if (delta <= 0.0f) delta = 1.0f;
    nmo_vector_t last = {0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_local_value(b, 0, &last, sizeof(last));
    nmo_vector_t pos = gravity_position(b, entity, 0);
    float dx = pos.x - last.x, dy = pos.y - last.y, dz = pos.z - last.z;
    float speed = sqrtf(dx * dx + dy * dy + dz * dz) * 1000.0f / delta;
    nmo_engine_block_set_output_value(b, 0, &speed, sizeof(speed));
    if (relative) {
        float min = bb_input_float(b, 0, 0.0f), max = bb_input_float(b, 1, 0.0f);
        float range = max - min;
        speed = range != 0.0f ? (speed - min) / range : 0.0f;
        if (speed > 1.0f) speed = 1.0f;
        else if (speed < 0.0f) speed = 0.0f;
        nmo_engine_block_set_output_value(b, 1, &speed, sizeof(speed));
    }
    nmo_engine_block_set_local_value(b, 0, &pos, sizeof(pos));
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}
