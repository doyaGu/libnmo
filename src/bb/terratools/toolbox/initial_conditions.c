/** @file initial_conditions.c TT Toolbox scene initial-condition blocks. */

#include "blocks.h"
#include "engine/sdk/nmo_engine_scene.h"

static int apply_initial_condition(nmo_engine_block_t *block, bool save)
{
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);

    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t target = nmo_engine_block_target(block);
    if (target == 0) return NMO_ENGINE_BR_OWNERERROR;
    if (!nmo_engine_scene_exists(engine, 0)) return NMO_ENGINE_BR_GENERICERROR;

    if (save) nmo_engine_save_initial_condition(engine, target);
    else nmo_engine_restore_initial_condition(engine, target);

    /* The DLL enumerates the contiguous 3D entity classes before reading the hierarchy pin. */
    int32_t type = nmo_engine_object_class(engine, target);
    if (type >= NMO_CID_3DENTITY && type <= NMO_CID_CURVE) {
        uint8_t hierarchy = 0;
        nmo_engine_block_get_input_value(block, 0, &hierarchy, sizeof(hierarchy));
        if (hierarchy != 0) nmo_engine_apply_descendant_initial_conditions(engine, target, save);
    }
    nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, target, 0);
    return NMO_ENGINE_BR_OK;
}

int tt_toolbox_restore_initial_condition(nmo_engine_block_t *block)
{
    return apply_initial_condition(block, false);
}

int tt_toolbox_save_initial_condition(nmo_engine_block_t *block)
{
    return apply_initial_condition(block, true);
}
