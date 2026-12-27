/** @file nmo_engine_grid_path.h Grid route search, recovery and character following. */

#ifndef NMO_ENGINE_GRID_PATH_H
#define NMO_ENGINE_GRID_PATH_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_GRID_PATH_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_GRID_PATH_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_engine_grid_path_request {
    nmo_vector_t start, goal;
    nmo_object_id_t goal_reference;
    int32_t obstacle_layer, obstacle_threshold;
    float slowing_factor;
    bool use_linkers, avoid_linker_obstacles;
    float heuristic_weight;
    int32_t heuristic;
    bool diagonal, optimize;
} nmo_engine_grid_path_request_t;

typedef enum nmo_engine_grid_path_status {
    NMO_ENGINE_GRID_PATH_NONE,
    NMO_ENGINE_GRID_PATH_SEARCHING,
    NMO_ENGINE_GRID_PATH_FOUND,
    NMO_ENGINE_GRID_PATH_NOT_FOUND,
} nmo_engine_grid_path_status_t;

typedef enum nmo_engine_grid_path_form {
    NMO_ENGINE_GRID_PATH_FOLLOW_ID = 1,
    NMO_ENGINE_GRID_PATH_ARRAY,
    NMO_ENGINE_GRID_PATH_CURVE,
} nmo_engine_grid_path_form_t;

NMO_API nmo_status_t nmo_engine_grid_path_register(nmo_engine_t *engine);
NMO_API bool nmo_engine_grid_path_available(nmo_engine_t *engine);
/** Rebuild the route graph using the given layer types. */
NMO_API bool nmo_engine_grid_path_build(nmo_engine_t *engine, const int32_t *layers, int32_t count);
/** Begin a search for a target. The path manager advances it before behavior execution. */
NMO_API bool nmo_engine_grid_path_start(nmo_engine_t *engine, nmo_object_id_t target,
                                        const nmo_engine_grid_path_request_t *request);
NMO_API nmo_engine_grid_path_status_t nmo_engine_grid_path_status(nmo_engine_t *engine,
                                                                  nmo_object_id_t target);
NMO_API void nmo_engine_grid_path_cancel(nmo_engine_t *engine, nmo_object_id_t target);
/** Consume a found route. An array or curve form may reuse the object in `value`.
 * Reused vector cells and their destinations must support fixed-width plain
 * copies. Conflicting writes to a shared parameter leave the route available.
 * On success `value` holds the path ID or object ID and `cost` excludes the search's starting cost. */
NMO_API bool nmo_engine_grid_path_take(nmo_engine_t *engine, nmo_object_id_t target,
                                       nmo_engine_grid_path_form_t form, uint32_t *value, float *cost);
/** Consume a route into the solver's path and cost outputs together. Both
 * outputs and their connections must support fixed-width plain copies.
 * On failure the search remains available for retry or cancellation. */
NMO_API bool nmo_engine_grid_path_publish(nmo_engine_block_t *block, nmo_object_id_t target,
                                          nmo_engine_grid_path_form_t form);

typedef struct nmo_engine_grid_follow_settings {
    int32_t direction;
    float min_distance_factor, limit_angle, fuzziness;
    bool pingpong;
    float max_blocked_ms, distance_blocked;
    float teleporter_enter_ms, teleporter_travel_ms, teleporter_exit_ms;
} nmo_engine_grid_follow_settings_t;

/** Behavior events emitted during route following. */
typedef enum nmo_engine_grid_follow_event {
    NMO_ENGINE_GRID_FOLLOW_EVENT_COLLISION,
    NMO_ENGINE_GRID_FOLLOW_EVENT_AVOIDANCE,
    NMO_ENGINE_GRID_FOLLOW_EVENT_ENTERING_TELEPORTER,
    NMO_ENGINE_GRID_FOLLOW_EVENT_TRAVELING_TELEPORTER,
    NMO_ENGINE_GRID_FOLLOW_EVENT_EXITING_TELEPORTER,
} nmo_engine_grid_follow_event_t;

typedef void (*nmo_engine_grid_follow_event_fn)(nmo_engine_block_t *block,
                                                nmo_engine_grid_follow_event_t event,
                                                nmo_object_id_t entity);

typedef enum nmo_engine_grid_follow_status {
    NMO_ENGINE_GRID_FOLLOW_WAITING,
    NMO_ENGINE_GRID_FOLLOW_FINISHED,
    NMO_ENGINE_GRID_FOLLOW_TIMED_OUT,
} nmo_engine_grid_follow_status_t;

/** Take a route by ID and bind the behavior event callback for manager-frame notifications. */
NMO_API bool nmo_engine_grid_follow_start(nmo_engine_block_t *block, nmo_object_id_t target, int32_t path_id,
                                          const nmo_engine_grid_follow_settings_t *settings,
                                          nmo_engine_grid_follow_event_fn on_event);
/** Change an existing follower's pause state. Resume succeeds only for a paused follower. */
NMO_API bool nmo_engine_grid_follow_set_paused(nmo_engine_t *engine, int32_t path_id, bool paused);
NMO_API void nmo_engine_grid_follow_cancel(nmo_engine_t *engine, int32_t path_id);
NMO_API nmo_engine_grid_follow_status_t nmo_engine_grid_follow_status(nmo_engine_t *engine, int32_t path_id);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_GRID_PATH_H */
