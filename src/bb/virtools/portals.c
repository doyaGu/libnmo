#include "../block_util.h"
#include "3dtransfo.h"

#include "engine/sdk/nmo_engine_portal.h"
#include "object/nmo_class_ids.h"

static nmo_object_id_t place_input(nmo_engine_block_t *block, int pos)
{
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t id = nmo_engine_block_get_input_object(block, pos);
    nmo_engine_entity_handle_t place;
    return nmo_engine_entity_handle(engine, id, &place) &&
           nmo_engine_object_is_derived_from(engine, id, NMO_CID_PLACE) ? id : 0;
}

static int bb_set_portal(nmo_engine_block_t *block)
{
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t portal = nmo_engine_block_target(block);
    if (!nmo_engine_portal_mark(engine, portal)) return NMO_ENGINE_BR_OWNERERROR;

    nmo_object_id_t first = place_input(block, 0);
    nmo_object_id_t second = place_input(block, 1);
    if (first == second) return NMO_ENGINE_BR_PARAMETERERROR;
    if (first != 0) nmo_engine_portal_link(engine, first, second, portal);
    if (bb_input_int(block, 2, 0) != 0) {
        if (first == 0 || second == 0) return NMO_ENGINE_BR_PARAMETERERROR;
        nmo_engine_portal_fit(engine, portal, first, second);
    }
    return NMO_ENGINE_BR_OK;
}

nmo_status_t bb_virtools_register_portals(nmo_engine_t *engine)
{
    static const nmo_engine_block_desc_t block = {NMO_GUID_INIT(0x465c4732,0x30996468),"Set Portal",bb_set_portal,NULL,NULL};
    nmo_status_t status = bb_register_blocks(engine, &block, 1);
    return status == NMO_OK ? bb_virtools_register_portal_management(engine) : status;
}
