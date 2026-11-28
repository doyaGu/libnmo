/** @file geometry.c Visuals blocks for diagnostic geometry. */

#include "visuals.h"

int visuals_render_curve(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_object_id_t target = nmo_engine_block_target(b);
    bool entity = visuals_is_entity(b, target);
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        if (entity) {
            nmo_engine_block_queue_curve(b, target, false);
        }
        return NMO_ENGINE_BR_OK;
    }
    if (!entity) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_queue_curve(b, target, true);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int visuals_show_object_information(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (visuals_is_entity(b, target)) {
        nmo_engine_block_queue_object_info(b);
    }
    return NMO_ENGINE_BR_OK;
}
