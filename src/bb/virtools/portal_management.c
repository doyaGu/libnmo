#include "../block_util.h"
#include "3dtransfo.h"

#include "engine/sdk/nmo_engine_portal.h"

static nmo_object_id_t portal_transparent_group(nmo_engine_block_t *block)
{
    return nmo_engine_block_get_input_object(block, 2);
}

static void portal_write_places(nmo_engine_block_t *block, nmo_engine_portal_output_t which,
                                const nmo_object_id_t *ids, size_t count, bool notify)
{
    int pos = 0;
    switch (which) {
    case NMO_ENGINE_PORTAL_OUTPUT_CURRENT:
        pos = 0;
        break;
    case NMO_ENGINE_PORTAL_OUTPUT_RENDERED:
        pos = 1;
        break;
    case NMO_ENGINE_PORTAL_OUTPUT_TRANSPARENT:
        pos = 2;
        break;
    default:
        return;
    }
    nmo_engine_portal_write_output(block, pos, ids, count, notify);
}

static const nmo_engine_portal_callbacks_t portal_callbacks = {
    .transparent_group = portal_transparent_group,
    .write_places = portal_write_places,
};

static int bb_portal_management(nmo_engine_block_t *block)
{
    nmo_object_id_t cameras = nmo_engine_block_get_input_object(block, 0);
    int32_t depth = bb_input_int(block, 1, 0);
    if (nmo_engine_portal_manager_bind(block, cameras, depth, &portal_callbacks) != NMO_OK) {
        return NMO_ENGINE_BR_GENERICERROR;
    }

    nmo_engine_t *engine = nmo_engine_block_engine(block);
    if (bb_input_active(block, 0)) {
        bb_deactivate_input(block, 0);
        bb_activate_output(block, 0);
        nmo_engine_portal_manager_set_enabled(engine, true, bb_local_int(block, 0, 0) != 0);
    }
    if (bb_input_active(block, 1)) {
        bb_deactivate_input(block, 1);
        bb_activate_output(block, 1);
        nmo_engine_portal_manager_set_enabled(engine, false, false);
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

nmo_status_t bb_virtools_register_portal_management(nmo_engine_t *engine)
{
    nmo_status_t status = nmo_engine_portal_manager_register(engine);
    static const nmo_engine_block_desc_t block = {
        NMO_GUID_INIT(0x55041717, 0x30817370), "Portal Management",
        bb_portal_management, NULL, NULL,
    };
    return status == NMO_OK ? bb_register_blocks(engine, &block, 1) : status;
}
