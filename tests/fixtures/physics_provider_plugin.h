#ifndef NMO_TEST_PHYSICS_PROVIDER_PLUGIN_H
#define NMO_TEST_PHYSICS_PROVIDER_PLUGIN_H

#include "bb/nmo_bb_physics.h"

typedef struct physics_provider_fixture {
    char events[32];
    size_t event_count;
    void *world, *surface;
    unsigned bodies, constraints, subscriptions;
    bool bad_handle;
    unsigned world_pushes, core_pushes;
    float push_point[3], world_impulse[3], angular_impulse_z;
    float automatic_center_y;
    bool core_point_available;
    unsigned core_point_queries;
    bool trace_frame_phases;
    void (*request_shutdown)(nmo_engine_t *);
} physics_provider_fixture_t;

typedef void (*init_physics_provider_fn)(physics_provider_fixture_t *, nmo_engine_physics_provider_t *,
                                         nmo_engine_physics_world_lifecycle_t *,
                                         nmo_engine_physics_provider_extensions_t *);

#endif
