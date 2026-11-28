/** @file planes.c Visuals blocks for projected shadows and reflections. */

#include "visuals.h"

int visuals_planar_reflection(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (visuals_is_entity(b, target)) {
        nmo_engine_block_queue_reflection(b, target);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int visuals_planar_shadow(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (visuals_is_entity(b, target)) {
        nmo_engine_block_queue_planar_shadow(b, target, bb_local_int(b, 0, 1) != 0);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}
