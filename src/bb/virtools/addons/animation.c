/** @file animation.c Animation Recorder building block. */

#include "../../block_util.h"
#include "addons.h"
#include "engine/sdk/nmo_engine_animation.h"

int bb_addons_animation_recorder(nmo_engine_block_t *block)
{
    bool grouped = bb_local_int(block, 1, 0) != 0;
    nmo_object_id_t input = nmo_engine_block_get_input_object(block, 0);
    if (input == 0) return NMO_ENGINE_BR_OK;

    if (bb_input_active(block, 0)) {
        bb_deactivate_input(block, 0);
        bb_activate_output(block, 0);
        if (!nmo_engine_block_begin_animation_recording(block, input, grouped, 1)) return NMO_ENGINE_BR_OK;
    }
    if (!nmo_engine_block_has_animation_recording(block)) return NMO_ENGINE_BR_OK;

    if (bb_input_active(block, 1)) {
        bb_deactivate_input(block, 1);
        if (nmo_engine_block_finish_animation_recording(block, grouped, 0)) bb_activate_output(block, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_sample_animation_recording(block, input, grouped, 2);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}
