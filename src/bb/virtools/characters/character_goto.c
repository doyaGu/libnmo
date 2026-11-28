/**
 * @file character_goto.c
 * @brief Steer a controller with self-addressed Joy messages.
 */

#include "../../block_util.h"
#include "characters.h"

#include <math.h>

static int goto_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_LOAD && message != NMO_ENGINE_MSG_RESET) return NMO_ENGINE_BR_OK;
    const char *names[] = {"Joy_Up", "Joy_Down", "Joy_Left", "Joy_Right"};
    int32_t types[4];
    for (size_t i = 0; i < 4; i++) {
        types[i] = nmo_engine_register_message_type(nmo_engine_block_engine(b), names[i]);
        if (types[i] < 0) return NMO_ENGINE_BR_GENERICERROR;
    }
    return nmo_engine_block_set_local_value(b, 0, types, sizeof(types)) == NMO_OK ? NMO_ENGINE_BR_OK
                                                                                  : NMO_ENGINE_BR_GENERICERROR;
}

static int bb_character_goto(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_deactivate_input(b, 1);
    nmo_object_id_t owner = nmo_engine_block_target(b);
    if (!is_character(b, owner)) return NMO_ENGINE_BR_OWNERERROR;
    nmo_object_id_t root = live_entity(b, nmo_engine_character_root(nmo_engine_block_engine(b), owner));
    nmo_object_id_t target = input_entity(b, 0);
    if (root == 0 || target == 0) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    int32_t messages[4];
    if (nmo_engine_block_get_local_value(b, 0, messages, sizeof(messages)) != NMO_OK)
        return NMO_ENGINE_BR_PARAMETERERROR;
    nmo_vector_t here = entity_position(b, root), there = entity_position(b, target);
    nmo_vector_t delta = {there.x - here.x, 0, there.z - here.z};
    /* The native block narrows the squared horizontal distance before sqrt. */
    float distance = sqrtf(delta.x * delta.x + delta.z * delta.z);
    nmo_vector_t side, forward, axes[3] = {0};
    const int32_t mode = bb_input_int(b, 2, 1);
    nmo_engine_block_entity_orientation(b, owner, axes);
    switch (mode) {
    case 1:
        side = axes[2];
        forward = axes[0];
        side = (nmo_vector_t){-side.x, -side.y, -side.z};
        break;
    case 2:
        side = axes[2];
        forward = axes[0];
        forward = (nmo_vector_t){-forward.x, -forward.y, -forward.z};
        break;
    case 3:
        forward = axes[1];
        side = axes[0];
        break;
    case 4:
        forward = axes[1];
        side = axes[0];
        forward = (nmo_vector_t){-forward.x, -forward.y, -forward.z};
        side = (nmo_vector_t){-side.x, -side.y, -side.z};
        break;
    case 5:
        forward = axes[2];
        side = axes[0];
        break;
    case 6:
        forward = axes[2];
        side = axes[0];
        forward = (nmo_vector_t){-forward.x, -forward.y, -forward.z};
        side = (nmo_vector_t){-side.x, -side.y, -side.z};
        break;
    default:
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    side.y = forward.y = 0;
    float reciprocal = 1 / distance;
    delta.x *= reciprocal;
    delta.y *= reciprocal;
    delta.z *= reciprocal;
    bool reverse = bb_input_int(b, 4, 0) != 0;
    if (reverse) forward = (nmo_vector_t){-forward.x, -forward.y, -forward.z};
    float front = forward.x * delta.x + forward.y * delta.y + forward.z * delta.z;
    float lateral = side.x * delta.x + side.y * delta.y + side.z * delta.z;
    float limit = cosf(bb_input_float(b, 3, 1.22f));
    if (limit >= .98f) limit = .98f;
    float minimum = bb_input_float(b, 1, 12);
    if (distance > minimum && front > limit &&
        nmo_engine_block_send_message(b, messages[reverse ? 1 : 0], owner, owner) != NMO_OK)
        return NMO_ENGINE_BR_GENERICERROR;
    if (front <= .98f &&
        nmo_engine_block_send_message(b, messages[lateral < 0 ? 2 : 3], owner, owner) != NMO_OK)
        return NMO_ENGINE_BR_GENERICERROR;
    bb_activate_output(b, distance <= minimum ? 0 : 2);
    return NMO_ENGINE_BR_OK;
}

nmo_status_t bb_virtools_register_character_goto(nmo_engine_t *engine)
{
    const nmo_engine_block_desc_t block = {NMO_GUID_INIT(0x11223344, 0xaabbccdd), "Character Go To",
                                           bb_character_goto, goto_callback, NULL};
    return bb_register_blocks(engine, &block, 1);
}
