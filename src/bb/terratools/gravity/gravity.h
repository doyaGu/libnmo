/** @file gravity.h TT Gravity block entry points and entity helpers. */

#ifndef NMO_BB_TT_GRAVITY_H
#define NMO_BB_TT_GRAVITY_H

#include "../../block_util.h"

static inline bool gravity_has_entity(nmo_engine_block_t *block, nmo_object_id_t entity)
{
    nmo_engine_entity_handle_t handle;
    return nmo_engine_entity_handle(nmo_engine_block_engine(block), entity, &handle);
}

static inline nmo_vector_t gravity_position(nmo_engine_block_t *block, nmo_object_id_t entity,
                                          nmo_object_id_t reference)
{
    float xyz[3] = {0};
    nmo_engine_block_entity_position(block, entity, reference, xyz);
    return (nmo_vector_t){xyz[0], xyz[1], xyz[2]};
}

static inline void gravity_set_position(nmo_engine_block_t *block, nmo_object_id_t entity,
                                        const nmo_vector_t *position, nmo_object_id_t reference)
{
    const float xyz[3] = {position->x, position->y, position->z};
    nmo_engine_block_set_entity_position(block, entity, reference, xyz, false);
}

nmo_status_t bb_tt_register_gravity(nmo_engine_t *engine);

int tt_gravity_get_sound_properties(nmo_engine_block_t *block);
int tt_gravity_proximity_volume_control(nmo_engine_block_t *block);
int tt_gravity_speedometer(nmo_engine_block_t *block);
int tt_gravity_extra(nmo_engine_block_t *block);
int tt_gravity_extra_callback(nmo_engine_block_t *block, uint32_t message);
int tt_gravity_texture_sine(nmo_engine_block_t *block);
int tt_gravity_sky(nmo_engine_block_t *block);
int tt_gravity_sky_callback(nmo_engine_block_t *block, uint32_t message);
int tt_gravity_simple_shadow(nmo_engine_block_t *block);
int tt_gravity_simple_shadow_callback(nmo_engine_block_t *block, uint32_t message);
int tt_gravity_real_shadow_mapping(nmo_engine_block_t *block);
int tt_gravity_real_shadow_mapping_callback(nmo_engine_block_t *block, uint32_t message);

#endif /* NMO_BB_TT_GRAVITY_H */
