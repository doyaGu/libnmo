/** @file nmo_bb_physics.h Physics_RT building block registration. */

#ifndef NMO_BB_PHYSICS_H
#define NMO_BB_PHYSICS_H

#include "engine/nmo_engine_physics.h"

#define NMO_BB_PHYSICS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_BB_PHYSICS_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Register Physics_RT's blocks and add the physics manager to the engine. */
NMO_API nmo_status_t nmo_bb_physics_register(nmo_engine_t *engine);

#ifdef __cplusplus
}
#endif

#endif /* NMO_BB_PHYSICS_H */
