#ifndef NMO_TEST_PHYSICS_PROVIDER_PLUGIN_H
#define NMO_TEST_PHYSICS_PROVIDER_PLUGIN_H

#include "bb/nmo_bb_physics.h"

typedef struct physics_provider_fixture {
    char events[32];
    size_t event_count;
    void *world, *surface;
    unsigned bodies, constraints, subscriptions;
    bool bad_handle;
} physics_provider_fixture_t;

typedef void (*init_physics_provider_fn)(physics_provider_fixture_t *, nmo_engine_physics_provider_t *,
                                         nmo_engine_physics_world_lifecycle_t *);

#endif
