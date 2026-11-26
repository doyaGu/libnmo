#include "physics_provider_legacy.h"
#include "engine/nmo_engine.h"

/* Frozen provider and constraint layouts from 00fe4adf^.
 * Compile this module without including the current physics header. */
typedef struct nmo_engine_physics_constraint {
    int kind;
    nmo_object_id_t object1, object2;
    float anchor[3], anchor2[3], axis[3];
    bool limited;
    float lower, upper;
    float length, constant, damping, global_damping;
} legacy_constraint_t;

struct nmo_engine_physics_object;
struct nmo_engine_physics_buoyancy;

typedef struct nmo_engine_physics_provider {
    void *user_data;
    nmo_status_t (*create_object)(void *, const struct nmo_engine_physics_object *, void **);
    void (*destroy_object)(void *, void *);
    nmo_status_t (*create_constraint)(void *, const legacy_constraint_t *, void *, void *, void **);
    void (*destroy_constraint)(void *, void *);
    void (*push)(void *, void *, const float[3], const float[3]);
    void (*wake_up)(void *, void *);
    void (*set_gravity)(void *, const float[3]);
    void (*reset)(void *);
    void (*simulate)(void *, nmo_engine_t *, float);
    void (*listen)(void *, void *, bool);
    double (*time)(void *);
    void (*delete_surfaces)(void *);
    nmo_status_t (*add_buoyancy)(void *, void *, const struct nmo_engine_physics_buoyancy *);
} legacy_provider_t;

static nmo_status_t create_object(void *data, const struct nmo_engine_physics_object *object, void **out)
{
    (void)object;
    *out = data;
    return NMO_OK;
}

static void destroy_object(void *data, void *handle)
{
    if (handle == data) ((legacy_physics_observation_t *)data)->destroyed++;
}

static nmo_status_t create_constraint(void *data, const legacy_constraint_t *constraint,
                                      void *a, void *b, void **out)
{
    legacy_physics_observation_t *observed = data;
    if (a != data || b != data) return NMO_ERR_INVALID_ARGUMENT;
    observed->limited = constraint->limited;
    observed->lower = constraint->lower;
    observed->upper = constraint->upper;
    *out = NULL;
    return NMO_OK;
}

static void push(void *data, void *handle, const float point[3], const float impulse[3])
{
    (void)point;
    (void)impulse;
    if (handle == data) ((legacy_physics_observation_t *)data)->pushes++;
}

static void wake_up(void *data, void *handle)
{
    if (handle == data) ((legacy_physics_observation_t *)data)->wakes++;
}

static void simulate(void *data, nmo_engine_t *engine, float seconds)
{
    (void)engine;
    if (seconds > 0.0f) ((legacy_physics_observation_t *)data)->steps++;
}

static void delete_surfaces(void *data)
{
    ((legacy_physics_observation_t *)data)->surfaces++;
}

#ifdef _WIN32
__declspec(dllexport)
#endif
const void *nmo_test_legacy_physics_provider(legacy_physics_observation_t *observed, size_t *size)
{
    static legacy_provider_t table;
    table = (legacy_provider_t){.user_data = observed,
        .create_object = create_object, .destroy_object = destroy_object, .create_constraint = create_constraint,
        .push = push, .wake_up = wake_up, .simulate = simulate, .delete_surfaces = delete_surfaces};
    *size = sizeof(table);
    return &table;
}
