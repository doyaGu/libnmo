/** @file characters.h Internal registration and entity access for Characters.dll. */

#ifndef NMO_BB_VIRTOOLS_CHARACTERS_H
#define NMO_BB_VIRTOOLS_CHARACTERS_H

#include "../../block_util.h"
#include "core/nmo_math.h"
#include "object/nmo_class_ids.h"

nmo_status_t bb_virtools_register_characters(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_share_animation(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_character_goto(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_character_curve(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_enhanced_character_curve(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_character_controller(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_ik_position(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_unlimited_controller(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_animation_sync(nmo_engine_t *engine);

static inline nmo_object_id_t live_entity(nmo_engine_block_t *block, nmo_object_id_t id)
{
    nmo_engine_entity_handle_t handle;
    return nmo_engine_entity_handle(nmo_engine_block_engine(block), id, &handle) ? id : 0;
}

static inline bool is_character(nmo_engine_block_t *block, nmo_object_id_t id)
{
    return live_entity(block, id) != 0 &&
           nmo_engine_object_class(nmo_engine_block_engine(block), id) == NMO_CID_CHARACTER;
}

static inline nmo_object_id_t input_entity(nmo_engine_block_t *block, int pin)
{
    return live_entity(block, nmo_engine_block_get_input_object(block, pin));
}

static inline nmo_vector_t entity_position(nmo_engine_block_t *block, nmo_object_id_t id)
{
    float position[3] = {0};
    nmo_engine_block_entity_position(block, id, 0, position);
    return (nmo_vector_t){position[0], position[1], position[2]};
}

static inline void set_entity_position(nmo_engine_block_t *block, nmo_object_id_t id, nmo_vector_t position)
{
    const float xyz[3] = {position.x, position.y, position.z};
    nmo_engine_block_set_entity_position(block, id, 0, xyz, false);
}

static inline nmo_vector_t input_vector(nmo_engine_block_t *block, int pin, float x, float y, float z)
{
    float values[3];
    bb_input_vector(block, pin, x, y, z, values);
    return (nmo_vector_t){values[0], values[1], values[2]};
}

static inline bool curve_position(nmo_engine_block_t *block, nmo_object_id_t curve, float step,
                                  nmo_vector_t *out)
{
    float values[3];
    if (!nmo_engine_curve_position(nmo_engine_block_engine(block), curve, step, values)) return false;
    *out = (nmo_vector_t){values[0], values[1], values[2]};
    return true;
}

#endif /* NMO_BB_VIRTOOLS_CHARACTERS_H */
