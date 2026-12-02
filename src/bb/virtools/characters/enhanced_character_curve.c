/**
 * @file enhanced_character_curve.c
 * @brief Follow a curve while preserving character root motion.
 */

#include "../../block_util.h"
#include "characters.h"

#include "core/nmo_math.h"
#include "engine/sdk/nmo_engine_animation.h"
#include "engine/sdk/nmo_engine_character.h"
#include "engine/sdk/nmo_engine_curve.h"
#include "object/nmo_object_enum_defs.h"

static void enhanced_orientation(nmo_engine_block_t *b, nmo_object_id_t actor, nmo_vector_t direction)
{
    nmo_vector_t up = {0, 1, 0}, forward;
    direction.y = 0;
    nmo_vector_normalize(&direction);
    switch (bb_input_int(b, 3, 1)) {
    case 1:
        forward = nmo_vector_cross(&direction, &up);
        break;
    case 2:
        forward = nmo_vector_cross(&up, &direction);
        break;
    case 3:
        nmo_engine_block_set_entity_direction_up(b, actor, 0, &up, &direction, false);
        return;
    case 4:
        up.y = -1;
        nmo_engine_block_set_entity_direction_up(b, actor, 0, &up, &direction, false);
        return;
    case 5:
        forward = direction;
        break;
    case 6:
        forward = (nmo_vector_t){-direction.x, -direction.y, -direction.z};
        break;
    default:
        return; /* The native switch leaves orientation untouched. */
    }
    nmo_engine_block_set_entity_direction_up(b, actor, 0, &forward, &up, false);
}

static int bb_enhanced_character_curve(nmo_engine_block_t *b)
{
    nmo_object_id_t owner = nmo_engine_block_target(b);
    if (!is_character(b, owner)) return NMO_ENGINE_BR_OWNERERROR;
    float height = entity_position(b, owner).y;
    nmo_object_id_t curve = nmo_engine_block_get_input_object(b, 0);
    float length;
    if (nmo_engine_curve_length(nmo_engine_block_engine(b), curve, &length) != NMO_OK)
        return NMO_ENGINE_BR_PARAMETERERROR;
    nmo_object_id_t animation = nmo_engine_block_get_input_object(b, 4);
    nmo_engine_animation_playback_t settings;
    if (!nmo_engine_animation_get_playback(nmo_engine_block_engine(b), animation, &settings))
        animation = 0;
    else if (!nmo_engine_animation_set_playback(nmo_engine_block_engine(b), animation, CKANIMATION_CANBEBREAK,
                                                CKANIMATION_CANBEBREAK, settings.frame_rate))
        return NMO_ENGINE_BR_GENERICERROR;
    const uint32_t mode = CK_TRANSITION_WARPBEST | CK_TRANSITION_LOOPIFEQUAL | CK_TRANSITION_USEVELOCITY;
    bool initial = bb_input_active(b, 0), forward;
    float current, step;
    if (initial) {
        bb_deactivate_input(b, 0);
        step = bb_input_float(b, 1, 0);
        current = length * step;
        float end = bb_input_float(b, 2, 1), total = length * end;
        int32_t ascending = step <= end;
        if (nmo_engine_block_set_local_value(b, 2, &current, sizeof(current)) != NMO_OK ||
            nmo_engine_block_set_local_value(b, 3, &total, sizeof(total)) != NMO_OK ||
            nmo_engine_block_set_local_value(b, 4, &ascending, sizeof(ascending)) != NMO_OK)
            return NMO_ENGINE_BR_GENERICERROR;
    } else if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        if (!nmo_engine_character_set_automatic(nmo_engine_block_engine(b), owner, true))
            return NMO_ENGINE_BR_GENERICERROR;
        nmo_vector_t position = entity_position(b, owner), previous;
        if (nmo_engine_block_get_local_value(b, 1, &previous, sizeof(previous)) != NMO_OK)
            return NMO_ENGINE_BR_PARAMETERERROR;
        nmo_vector_t displacement = {position.x - previous.x, 0, position.z - previous.z};
        forward = bb_local_int(b, 4, 0) != 0;
        current = bb_local_float(b, 2, 0) + (forward ? 1 : -1) * nmo_vector_magnitude(&displacement);
        if (nmo_engine_block_set_local_value(b, 2, &current, sizeof(current)) != NMO_OK)
            return NMO_ENGINE_BR_GENERICERROR;
        float total = bb_local_float(b, 3, 0);
        if (forward ? current >= total : current < total) {
            bb_activate_output(b, 0);
            bb_set_output_float(b, 0, forward ? 1.0f : 0.0f);
            if (!bb_input_int(b, 5, 0)) {
                /* SetNextActiveAnimation(NULL) stops interruptible playback;
                 * its native error return is intentionally ignored. */
                nmo_engine_character_set_next_animation(nmo_engine_block_engine(b), owner, 0, mode, 5);
            }
            return NMO_ENGINE_BR_OK;
        }
        step = current / length;
        bb_set_output_float(b, 0, step);
    } else
        return NMO_ENGINE_BR_OK;
    nmo_vector_t position, ahead;
    if (!curve_position(b, curve, step, &position) || !curve_position(b, curve, step + .01f, &ahead))
        return NMO_ENGINE_BR_PARAMETERERROR;
    nmo_vector_t direction = {ahead.x - position.x, ahead.y - position.y, ahead.z - position.z};
    if (nmo_engine_block_set_local_value(b, 1, &position, sizeof(position)) != NMO_OK)
        return NMO_ENGINE_BR_GENERICERROR;
    if (initial && !nmo_engine_character_align_root(nmo_engine_block_engine(b), owner))
        return NMO_ENGINE_BR_GENERICERROR;
    position.y = height;
    set_entity_position(b, owner, position);
    enhanced_orientation(b, owner, direction);
    nmo_engine_character_set_next_animation(nmo_engine_block_engine(b), owner, animation, mode, 5);
    bb_activate_output(b, 1);
    return NMO_ENGINE_BR_OK;
}

nmo_status_t bb_virtools_register_enhanced_character_curve(nmo_engine_t *engine)
{
    const nmo_engine_block_desc_t block = {NMO_GUID_INIT(0x785e7760, 0x46ea50b5),
                                           "Enhanced Character Curve Follow", bb_enhanced_character_curve, NULL,
                                           NULL};
    return bb_register_blocks(engine, &block, 1);
}
