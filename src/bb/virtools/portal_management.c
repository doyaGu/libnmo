#include "../block_util.h"
#include "3dtransfo.h"

#include "engine/sdk/nmo_engine_portal.h"

static int bb_portal_management(nmo_engine_block_t *block)
{
    const nmo_engine_portal_ports_t ports = {
        .cameras_input = 0, .depth_input = 1, .transparent_input = 2,
        .current_output = 0, .rendered_output = 1, .transparent_output = 2,
    };
    if (nmo_engine_portal_manager_bind(block, &ports) != NMO_OK) {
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
