#include "physics_provider_plugin.h"

#include <stdlib.h>
#include <string.h>

typedef struct provider_handle {
    physics_provider_fixture_t *owner;
    void *subscription;
    float center[3];
} provider_handle_t;

static void note(physics_provider_fixture_t *fixture, char event)
{
    if (fixture->event_count + 1 < sizeof(fixture->events)) {
        fixture->events[fixture->event_count++] = event;
        fixture->events[fixture->event_count] = '\0';
    }
}

static void open_world(void *data)
{
    physics_provider_fixture_t *fixture = data;
    fixture->world = malloc(1);
    note(fixture, 'O');
}

static void close_world(void *data)
{
    physics_provider_fixture_t *fixture = data;
    free(fixture->world);
    fixture->world = NULL;
    note(fixture, 'X');
}

static nmo_status_t create_handle(physics_provider_fixture_t *fixture, void **out, unsigned *count)
{
    provider_handle_t *handle = calloc(1, sizeof(*handle));
    if (handle == NULL) return NMO_ERR_NOMEM;
    handle->owner = fixture;
    *out = handle;
    (*count)++;
    return NMO_OK;
}

static nmo_status_t create_body(void *data, const nmo_engine_physics_object_t *desc, void **out)
{
    physics_provider_fixture_t *fixture = data;
    if (fixture->surface == NULL) fixture->surface = malloc(1);
    if (fixture->surface == NULL) return NMO_ERR_NOMEM;
    nmo_status_t status = create_handle(fixture, out, &fixture->bodies);
    if (status == NMO_OK) {
        /* The impulse fixture simulates with identity rotation. */
        provider_handle_t *body = *out;
        if (desc->automatic_mass_center) {
            body->center[1] = fixture->automatic_center_y;
        } else {
            memcpy(body->center, desc->shift_mass_center, sizeof(body->center));
        }
    }
    return status;
}

static provider_handle_t *owned_handle(physics_provider_fixture_t *fixture, void *value)
{
    provider_handle_t *handle = value;
    if (handle != NULL && handle->owner == fixture) return handle;
    fixture->bad_handle = true;
    return NULL;
}

static nmo_status_t create_constraint(void *data, const nmo_engine_physics_constraint_t *desc,
                                      void *first, void *second, void **out)
{
    (void)desc;
    (void)second;
    physics_provider_fixture_t *fixture = data;
    if (owned_handle(fixture, first) == NULL) return NMO_ERR_INVALID_ARGUMENT;
    return create_handle(fixture, out, &fixture->constraints);
}

static void record_impulse(physics_provider_fixture_t *fixture, const float point[3],
                           const float impulse[3], float angular_z)
{
    memcpy(fixture->push_point, point, sizeof(fixture->push_point));
    memcpy(fixture->world_impulse, impulse, sizeof(fixture->world_impulse));
    fixture->angular_impulse_z = angular_z;
}

static void push(void *data, void *value, const float point[3], const float impulse[3])
{
    physics_provider_fixture_t *fixture = data;
    provider_handle_t *body = owned_handle(fixture, value);
    if (body == NULL) return;
    fixture->world_pushes++;
    float angular_z = (point[0] - body->center[0]) * impulse[1] -
                      (point[1] - body->center[1]) * impulse[0];
    record_impulse(fixture, point, impulse, angular_z);
}

static void push_core(void *data, void *value, const float point[3],
                      const float local[3], const float world[3])
{
    physics_provider_fixture_t *fixture = data;
    if (owned_handle(fixture, value) == NULL) return;
    fixture->core_pushes++;
    record_impulse(fixture, point, world, point[0] * local[1] - point[1] * local[0]);
}

static bool core_point_to_world(void *data, void *value, const float core[3], float world[3])
{
    physics_provider_fixture_t *fixture = data;
    provider_handle_t *body = owned_handle(fixture, value);
    if (body == NULL) return false;
    fixture->core_point_queries++;
    for (int i = 0; i < 3; i++) world[i] = core[i] + body->center[i];
    return fixture->core_point_available;
}

static void listen_body(void *data, void *value, bool listen)
{
    physics_provider_fixture_t *fixture = data;
    provider_handle_t *handle = owned_handle(fixture, value);
    if (handle == NULL) return;
    if (listen && handle->subscription == NULL) {
        handle->subscription = malloc(1);
        if (handle->subscription != NULL) fixture->subscriptions++;
    } else if (!listen && handle->subscription != NULL) {
        free(handle->subscription);
        handle->subscription = NULL;
        fixture->subscriptions--;
        note(fixture, 'l');
    }
}

static void destroy_body(void *data, void *value)
{
    physics_provider_fixture_t *fixture = data;
    provider_handle_t *handle = owned_handle(fixture, value);
    if (handle == NULL) return;
    if (handle->subscription != NULL) fixture->bad_handle = true;
    free(handle->subscription);
    free(handle);
    fixture->bodies--;
    note(fixture, 'b');
}

static void destroy_constraint(void *data, void *value)
{
    physics_provider_fixture_t *fixture = data;
    provider_handle_t *handle = owned_handle(fixture, value);
    if (handle == NULL) return;
    free(handle);
    fixture->constraints--;
    note(fixture, 'c');
}

static void delete_surfaces(void *data)
{
    physics_provider_fixture_t *fixture = data;
    free(fixture->surface);
    fixture->surface = NULL;
    note(fixture, 's');
}

static void simulate_frame(void *data, nmo_engine_t *engine, float seconds)
{
    (void)engine;
    (void)seconds;
    note(data, 'S');
}

static double frame_time(void *data)
{
    note(data, 'T');
    return 0.0;
}

static void publish_frame(void *data, nmo_engine_t *engine)
{
    physics_provider_fixture_t *fixture = data;
    note(fixture, 'P');
    if (fixture->request_shutdown != NULL) {
        fixture->request_shutdown(engine);
        note(fixture, 'R');
    }
}

#ifdef _WIN32
__declspec(dllexport)
#endif
void nmo_test_init_physics_provider(physics_provider_fixture_t *fixture, nmo_engine_physics_provider_t *provider,
                                    nmo_engine_physics_world_lifecycle_t *lifecycle,
                                    nmo_engine_physics_provider_extensions_t *extensions)
{
    *provider = (nmo_engine_physics_provider_t){
        .user_data = fixture, .create_object = create_body, .destroy_object = destroy_body,
        .create_constraint = create_constraint, .destroy_constraint = destroy_constraint,
        .push = push,
        .listen = listen_body, .delete_surfaces = delete_surfaces,
        .simulate = fixture->trace_frame_phases ? simulate_frame : NULL,
        .time = fixture->trace_frame_phases ? frame_time : NULL,
    };
    *lifecycle = (nmo_engine_physics_world_lifecycle_t){close_world, open_world};
    *extensions = (nmo_engine_physics_provider_extensions_t){
        .struct_size = sizeof(*extensions), .push_core = push_core,
        .core_point_to_world = core_point_to_world,
        .publish_poses = fixture->trace_frame_phases ? publish_frame : NULL,
    };
}
