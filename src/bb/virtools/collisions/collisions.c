/** @file collisions.c Collisions.dll registration in catalogue order. */

#include "collisions.h"
#include "engine/sdk/nmo_engine_collision.h"

nmo_status_t bb_virtools_register_collisions(nmo_engine_t *engine)
{
    nmo_status_t status = nmo_engine_collision_register(engine);
    if (status == NMO_OK) {
        status = bb_virtools_register_collision_intersections(engine);
    }
    if (status == NMO_OK) {
        status = bb_virtools_register_collision_floors(engine);
    }
    if (status == NMO_OK) {
        status = bb_virtools_register_collision_obstacles(engine);
    }
    if (status == NMO_OK) {
        status = bb_virtools_register_collision_motion(engine);
    }
    if (status == NMO_OK) {
        status = bb_virtools_register_collision_paths(engine);
    }
    if (status == NMO_OK) {
        status = bb_virtools_register_collision_character(engine);
    }
    return status;
}
