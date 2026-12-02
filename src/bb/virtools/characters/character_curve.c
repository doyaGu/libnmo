/**
 * @file character_curve.c
 * @brief Follow a curve while preserving character root motion.
 */

#include "../../block_util.h"
#include "characters.h"

#include "core/nmo_math.h"
#include "engine/sdk/nmo_engine_animation.h"
#include "engine/sdk/nmo_engine_character.h"
#include "engine/sdk/nmo_engine_curve.h"
#include "object/nmo_object_enum_defs.h"

static int curve_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_LOAD && message != NMO_ENGINE_MSG_RESET) return NMO_ENGINE_BR_OK;
    int32_t type = nmo_engine_register_message_type(nmo_engine_block_engine(b), "Joy_Up");
    return type >= 0 && nmo_engine_block_set_local_value(b, 0, &type, sizeof(type)) == NMO_OK
               ? NMO_ENGINE_BR_OK
               : NMO_ENGINE_BR_GENERICERROR;
}

static void curve_orientation(nmo_engine_block_t *b, nmo_object_id_t actor, nmo_vector_t direction,
                              const nmo_vector_t *axis)
{
    const nmo_vector_t up = {0, 1, 0};
    direction.y = 0;
    nmo_vector_normalize(&direction);
    /* The original tests these independently, including compound vectors. */
    if (axis->z == 1) nmo_engine_block_set_entity_direction_up(b, actor, 0, &direction, &up, false);
    if (axis->z == -1) {
        direction = (nmo_vector_t){-direction.x, -direction.y, -direction.z};
        nmo_engine_block_set_entity_direction_up(b, actor, 0, &direction, &up, false);
    }
    if (axis->x == 1) {
        nmo_vector_t right = nmo_vector_cross(&direction, &up);
        nmo_engine_block_set_entity_direction_up(b, actor, 0, &right, &up, false);
    }
    if (axis->x == -1) {
        nmo_vector_t right = nmo_vector_cross(&up, &direction);
        nmo_engine_block_set_entity_direction_up(b, actor, 0, &right, &up, false);
    }
}

static int bb_character_curve(nmo_engine_block_t *b)
{
    nmo_object_id_t owner = nmo_engine_block_target(b);
    if (!is_character(b, owner)) return NMO_ENGINE_BR_OWNERERROR;
    bool initial = bb_input_active(b, 0);
    if (!initial && !bb_input_active(b, 1)) return NMO_ENGINE_BR_OK;
    bb_deactivate_input(b, initial ? 0 : 1);
    nmo_object_id_t curve = nmo_engine_block_get_input_object(b, 0);
    if (live_entity(b, curve) == 0 ||
        !nmo_engine_object_is_derived_from(nmo_engine_block_engine(b), curve, NMO_CID_CURVE)) {
        if (initial) bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    float length;
    if (nmo_engine_curve_length(nmo_engine_block_engine(b), curve, &length) != NMO_OK)
        return NMO_ENGINE_BR_PARAMETERERROR;
    nmo_vector_t axis = input_vector(b, 2, 1, 0, 0), previous = {0.0f, 0.0f, 0.0f}, position, ahead;
    float travelled = 0.0f, step = 0.0f;
    if (initial) {
        step = bb_input_float(b, 1, 0);
        travelled = length * step;
        if (nmo_engine_block_set_local_value(b, 2, &travelled, sizeof(travelled)) != NMO_OK)
            return NMO_ENGINE_BR_GENERICERROR;
        bb_set_output_float(b, 0, step);
    } else {
        if (nmo_engine_block_get_local_value(b, 1, &previous, sizeof(previous)) != NMO_OK)
            return NMO_ENGINE_BR_PARAMETERERROR;
        travelled = bb_local_float(b, 2, 0);
    }
    if (!nmo_engine_character_align_root(nmo_engine_block_engine(b), owner)) return NMO_ENGINE_BR_GENERICERROR;
    position = entity_position(b, owner);
    float height = position.y;
    if (!initial) {
        nmo_vector_t displacement = {position.x - previous.x, 0, position.z - previous.z};
        travelled += nmo_vector_magnitude(&displacement);
        step = travelled / length;
        if (nmo_engine_block_set_local_value(b, 2, &travelled, sizeof(travelled)) != NMO_OK)
            return NMO_ENGINE_BR_GENERICERROR;
        bb_set_output_float(b, 0, step);
    }
    if (!curve_position(b, curve, step, &position) || !curve_position(b, curve, step + .01f, &ahead))
        return NMO_ENGINE_BR_PARAMETERERROR;
    nmo_vector_t direction = {ahead.x - position.x, ahead.y - position.y, ahead.z - position.z};
    /* Initial Pos keeps character height; Loop In stores the sampled curve Y. */
    if (initial) position.y = height;
    if (nmo_engine_block_set_local_value(b, 1, &position, sizeof(position)) != NMO_OK)
        return NMO_ENGINE_BR_GENERICERROR;
    if (!initial && !nmo_engine_character_align_root(nmo_engine_block_engine(b), owner))
        return NMO_ENGINE_BR_GENERICERROR;
    position.y = height;
    if (initial || travelled < length) {
        set_entity_position(b, owner, position);
        curve_orientation(b, owner, direction, &axis);
    }
    if (nmo_engine_block_send_message(b, bb_local_int(b, 0, 0), owner, owner) != NMO_OK)
        return NMO_ENGINE_BR_GENERICERROR;
    if (!initial && travelled >= length) {
        bb_activate_output(b, 0);
        bb_set_output_float(b, 0, 1);
    } else
        bb_activate_output(b, 1);
    return NMO_ENGINE_BR_OK;
}

nmo_status_t bb_virtools_register_character_curve(nmo_engine_t *engine)
{
    const nmo_engine_block_desc_t block = {NMO_GUID_INIT(0x4212cabd, 0xeafbcda6), "Character Curve Follow",
                                           bb_character_curve, curve_callback, NULL};
    nmo_status_t status = bb_register_blocks(engine, &block, 1);
    return status == NMO_OK ? bb_virtools_register_enhanced_character_curve(engine) : status;
}
