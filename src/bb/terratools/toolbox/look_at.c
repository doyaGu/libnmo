/** @file look_at.c TT Toolbox axis-constrained orientation. */

#include "blocks.h"

/* The hierarchy pin is evaluated in order. The DLL still passes false to its orientation helper. */
int tt_toolbox_look_at(nmo_engine_block_t *block)
{
    nmo_object_id_t entity = toolbox_target_entity(block);
    if (entity == 0) return NMO_ENGINE_BR_OWNERERROR;

    nmo_vector_t point = toolbox_input_vector(block, 0, 0.0f, 0.0f, 0.0f);
    nmo_object_id_t reference = toolbox_input_entity(block, 1);
    float speed = bb_input_float(block, 2, 1.0f);
    (void)bb_input_int(block, 3, 1);
    bool lock_x = bb_input_int(block, 4, 1) != 0;
    bool lock_y = bb_input_int(block, 5, 1) != 0;
    bool lock_z = bb_input_int(block, 6, 1) != 0;

    nmo_engine_t *engine = nmo_engine_block_engine(block);
    float position[3] = {0};
    nmo_engine_block_entity_position(block, entity, 0, position);
    nmo_engine_entity_transform_point(engine, reference, &point, false, &point);
    if (bb_local_int(block, 0, 0) != 0) {
        speed = (speed * nmo_engine_block_delta_time(block)) * 0.07f;
    }
    if (speed > 1.0f) speed = 1.0f;

    nmo_vector_t direction = {point.x - position[0], point.y - position[1], point.z - position[2]};
    if (direction.x != 0.0f || direction.y != 0.0f || direction.z != 0.0f) {
        if (lock_x) direction.x = 0.0f;
        if (lock_y) direction.y = 0.0f;
        if (lock_z) direction.z = 0.0f;
        nmo_vector_normalize(&direction);
        int32_t axis = bb_local_int(block, 1, 5);
        float roll = bb_local_float(block, 2, 0.0f);
        const nmo_vector_t up = {0.0f, 1.0f, 0.0f};
        nmo_engine_block_orient_entity(block, entity, direction, axis, roll, up, speed, false);
    }

    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    return NMO_ENGINE_BR_OK;
}
