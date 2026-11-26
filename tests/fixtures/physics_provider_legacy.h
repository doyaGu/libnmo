#ifndef NMO_TEST_PHYSICS_PROVIDER_LEGACY_H
#define NMO_TEST_PHYSICS_PROVIDER_LEGACY_H

#include <stdbool.h>
#include <stddef.h>

typedef struct legacy_physics_observation {
    unsigned wakes, pushes, steps, destroyed, surfaces;
    bool limited;
    float lower, upper;
} legacy_physics_observation_t;

typedef const void *(*legacy_physics_provider_fn)(legacy_physics_observation_t *, size_t *);

#endif
