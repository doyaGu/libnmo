/** @file collisions.h Shared Collisions block helpers and registration. */

#ifndef NMO_BB_VIRTOOLS_COLLISIONS_H
#define NMO_BB_VIRTOOLS_COLLISIONS_H

#include "../../block_util.h"
#include "core/nmo_math.h"

static inline nmo_vector_t collision_input_vector(nmo_engine_block_t *block, int pin, float x, float y,
                                                  float z)
{
    nmo_vector_t value = {x, y, z};
    nmo_engine_block_get_input_value(block, pin, &value, sizeof(value));
    return value;
}

static inline nmo_object_id_t collision_entity(const nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_engine_entity_handle_t handle;
    return nmo_engine_entity_handle(engine, id, &handle) ? id : 0;
}

static inline nmo_object_id_t collision_target_entity(nmo_engine_block_t *block)
{
    nmo_object_id_t id = nmo_engine_block_target(block);
    return collision_entity(nmo_engine_block_engine(block), id);
}

static inline nmo_object_id_t collision_input_entity(nmo_engine_block_t *block, int pin)
{
    nmo_object_id_t id = nmo_engine_block_get_input_object(block, pin);
    return collision_entity(nmo_engine_block_engine(block), id);
}

static inline bool collision_position(nmo_engine_block_t *block, nmo_object_id_t entity, nmo_vector_t *value)
{
    float xyz[3];
    if (nmo_engine_block_entity_position(block, entity, 0, xyz) != NMO_OK) {
        return false;
    }
    *value = (nmo_vector_t){xyz[0], xyz[1], xyz[2]};
    return true;
}

nmo_status_t bb_virtools_register_collisions(nmo_engine_t *engine);

nmo_status_t bb_virtools_register_collision_intersections(nmo_engine_t *engine);

nmo_status_t bb_virtools_register_collision_floors(nmo_engine_t *engine);

nmo_status_t bb_virtools_register_collision_obstacles(nmo_engine_t *engine);

nmo_status_t bb_virtools_register_collision_character(nmo_engine_t *engine);

nmo_status_t bb_virtools_register_collision_motion(nmo_engine_t *engine);

nmo_status_t bb_virtools_register_collision_paths(nmo_engine_t *engine);

#endif /* NMO_BB_VIRTOOLS_COLLISIONS_H */
