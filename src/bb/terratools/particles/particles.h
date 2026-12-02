/** @file particles.h TT particle emitter registration and block functions. */

#ifndef NMO_BB_TT_PARTICLES_H
#define NMO_BB_TT_PARTICLES_H

#include "../../block_util.h"
#include "engine/sdk/nmo_engine_particles.h"

nmo_status_t bb_tt_register_particles(nmo_engine_t *engine);
nmo_engine_particle_shape_t tt_particle_shape(nmo_guid_t prototype);
int tt_particle_system(nmo_engine_block_t *block);
int tt_particle_system_callback(nmo_engine_block_t *block, uint32_t message);

#endif /* NMO_BB_TT_PARTICLES_H */
