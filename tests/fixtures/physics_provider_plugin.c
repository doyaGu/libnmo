#include "physics_provider_plugin.h"

#include <stdlib.h>

typedef struct provider_handle {
    physics_provider_fixture_t *owner;
    void *subscription;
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
    (void)desc;
    physics_provider_fixture_t *fixture = data;
    if (fixture->surface == NULL) fixture->surface = malloc(1);
    if (fixture->surface == NULL) return NMO_ERR_NOMEM;
    return create_handle(fixture, out, &fixture->bodies);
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

#ifdef _WIN32
__declspec(dllexport)
#endif
void nmo_test_init_physics_provider(physics_provider_fixture_t *fixture, nmo_engine_physics_provider_t *provider,
                                    nmo_engine_physics_world_lifecycle_t *lifecycle)
{
    *provider = (nmo_engine_physics_provider_t){
        .user_data = fixture, .create_object = create_body, .destroy_object = destroy_body,
        .create_constraint = create_constraint, .destroy_constraint = destroy_constraint,
        .listen = listen_body, .delete_surfaces = delete_surfaces,
    };
    *lifecycle = (nmo_engine_physics_world_lifecycle_t){close_world, open_world};
}
