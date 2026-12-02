/** @file nmo_engine_nodal_path.h Runtime node networks, route extraction and navigation. */

#ifndef NMO_ENGINE_NODAL_PATH_H
#define NMO_ENGINE_NODAL_PATH_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_NODAL_PATH_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_NODAL_PATH_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

NMO_API bool nmo_engine_nodal_exists(nmo_engine_t *engine, nmo_object_id_t network);
/** Replace the network using the graph stored in a parameter's saved state chunk. */
NMO_API void nmo_engine_nodal_load(nmo_engine_t *engine, nmo_object_id_t network, nmo_object_id_t parameter);
NMO_API void nmo_engine_nodal_reset(nmo_engine_t *engine, nmo_object_id_t network);
NMO_API void nmo_engine_nodal_refresh(nmo_engine_t *engine, nmo_object_id_t network);
NMO_API void nmo_engine_nodal_set_link(nmo_engine_t *engine, nmo_object_id_t network, nmo_object_id_t from,
                                       nmo_object_id_t to, bool active);
NMO_API void nmo_engine_nodal_set_node(nmo_engine_t *engine, nmo_object_id_t network, nmo_object_id_t node,
                                       bool active);
NMO_API void nmo_engine_nodal_release_node(nmo_engine_t *engine, nmo_object_id_t network,
                                           nmo_object_id_t node);
/** Replace the result group's contents. Return false if the network, endpoints or result ID are missing. */
NMO_API bool nmo_engine_nodal_route(nmo_engine_t *engine, nmo_object_id_t network, nmo_object_id_t from,
                                    nmo_object_id_t to, nmo_object_id_t result);
NMO_API bool nmo_engine_nodal_curve(nmo_engine_t *engine, nmo_object_id_t route, nmo_object_id_t curve);
NMO_API nmo_object_id_t nmo_engine_nodal_nearest(nmo_engine_t *engine, nmo_object_id_t network,
                                                 nmo_object_id_t entity);
NMO_API nmo_object_id_t nmo_engine_nodal_nearest_reachable(nmo_engine_t *engine, nmo_object_id_t network,
                                                           const nmo_vector_t *position,
                                                           nmo_object_id_t goal);

/** Read the position and identity used to drive a character along a route. */
NMO_API nmo_object_id_t nmo_engine_nodal_driver(nmo_engine_t *engine, nmo_object_id_t character,
                                                nmo_vector_t *position);
typedef struct nmo_engine_nodal_travel {
    nmo_object_id_t character, previous, next, goal;
    nmo_vector_t position;
    float guard_distance;
    bool mark_occupation;
} nmo_engine_nodal_travel_t;

typedef struct nmo_engine_nodal_leg {
    nmo_object_id_t next;
    nmo_vector_t displacement;
    float distance;
    bool next_changed;
} nmo_engine_nodal_leg_t;
typedef enum nmo_engine_nodal_progress {
    NMO_ENGINE_NODAL_MOVING,
    NMO_ENGINE_NODAL_REACHED,
    NMO_ENGINE_NODAL_WAITING,
    NMO_ENGINE_NODAL_BLOCKED,
    NMO_ENGINE_NODAL_INVALID,
} nmo_engine_nodal_progress_t;
typedef void (*nmo_engine_nodal_visit_fn)(void *user, nmo_object_id_t node);

/** Advance route occupation and link state. Notify after visiting a new node, before selecting the next link.
 */
NMO_API nmo_engine_nodal_progress_t nmo_engine_nodal_advance(nmo_engine_t *engine, nmo_object_id_t network,
                                                             const nmo_engine_nodal_travel_t *travel,
                                                             nmo_engine_nodal_leg_t *leg,
                                                             nmo_engine_nodal_visit_fn visit, void *user);

typedef struct nmo_engine_nodal_heading {
    nmo_vector_t up;
    float ahead, side;
} nmo_engine_nodal_heading_t;
NMO_API bool nmo_engine_nodal_heading(nmo_engine_t *engine, nmo_object_id_t character, int32_t direction,
                                      const nmo_engine_nodal_leg_t *leg, nmo_engine_nodal_heading_t *heading);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_NODAL_PATH_H */
