/** @file nmo_engine_kinematic.h Runtime kinematic chains and position constraints. */

#ifndef NMO_ENGINE_KINEMATIC_H
#define NMO_ENGINE_KINEMATIC_H

#include "core/nmo_math.h"
#include "engine/nmo_engine.h"

#define NMO_ENGINE_KINEMATIC_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_KINEMATIC_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Create a named chain in the owner's runtime module. Return 0 on failure. */
NMO_API nmo_object_id_t nmo_engine_kinematic_create(nmo_engine_t *engine, nmo_object_id_t owner,
    const char *name);
/** Check whether a kinematic chain is available. */
NMO_API bool nmo_engine_kinematic_exists(const nmo_engine_t *engine, nmo_object_id_t chain);
/** Set the chain's start and end effectors. */
NMO_API bool nmo_engine_kinematic_set_effectors(nmo_engine_t *engine, nmo_object_id_t chain,
    nmo_object_id_t start, nmo_object_id_t end);
/** Solve for a world-space end position using the joints between the effectors. */
NMO_API bool nmo_engine_kinematic_set_position(nmo_engine_t *engine, nmo_object_id_t start,
    nmo_object_id_t end, const nmo_vector_t *position);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_KINEMATIC_H */
