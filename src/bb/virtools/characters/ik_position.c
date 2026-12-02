/**
 * @file ik_position.c
 * @brief IK Position port timing and goal interpolation.
 */

#include "../../block_util.h"
#include "characters.h"

#include "engine/sdk/nmo_engine_kinematic.h"

static int ik_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_LOAD) return NMO_ENGINE_BR_OK;
    nmo_object_id_t chain =
        nmo_engine_kinematic_create(nmo_engine_block_engine(b), nmo_engine_block_id(b), "IKPosChain");
    if (chain == 0) return NMO_ENGINE_BR_GENERICERROR;
    if (nmo_engine_block_set_local_value(b, 0, &chain, sizeof(chain)) != NMO_OK) {
        nmo_engine_destroy_object(nmo_engine_block_engine(b), chain);
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_ik_position(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t chain = (nmo_object_id_t)bb_local_int(b, 0, 0);
    if (!nmo_engine_kinematic_exists(nmo_engine_block_engine(b), chain)) return NMO_ENGINE_BR_PARAMETERERROR;
    nmo_object_id_t start = nmo_engine_block_get_input_object(b, 0),
                    end = nmo_engine_block_get_input_object(b, 1);
    if (live_entity(b, start) == 0 ||
        nmo_engine_object_class(nmo_engine_block_engine(b), start) != NMO_CID_BODYPART)
        return NMO_ENGINE_BR_PARAMETERERROR;
    if (!nmo_engine_kinematic_set_effectors(nmo_engine_block_engine(b), chain, start, end))
        return NMO_ENGINE_BR_GENERICERROR;
    nmo_object_id_t last = live_entity(b, end), target = input_entity(b, 2);
    if (last == 0 || nmo_engine_object_class(nmo_engine_block_engine(b), end) != NMO_CID_BODYPART ||
        target == 0)
        return NMO_ENGINE_BR_PARAMETERERROR;
    int32_t latency = bb_input_int(b, 3, 5);
    if (latency == 0) latency = 1;
    nmo_vector_t goal = entity_position(b, target), here = entity_position(b, last);
    goal =
        (nmo_vector_t){here.x + (goal.x - here.x) / (float)latency, here.y + (goal.y - here.y) / (float)latency,
                       here.z + (goal.z - here.z) / (float)latency};
    /* Native forwards neither the chain's failure nor a continuous activation. */
    nmo_engine_kinematic_set_position(nmo_engine_block_engine(b), start, end, &goal);
    return NMO_ENGINE_BR_OK;
}

nmo_status_t bb_virtools_register_ik_position(nmo_engine_t *engine)
{
    const nmo_engine_block_desc_t block = {NMO_GUID_INIT(0xbefc4a32, 0x893ecad4), "IK Position", bb_ik_position,
                                           ik_callback, NULL};
    return bb_register_blocks(engine, &block, 1);
}
