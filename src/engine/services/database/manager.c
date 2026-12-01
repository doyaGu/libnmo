/** @file manager.c Database lifetime, file settings and ordered array registration. */

#include "database_internal.h"

#include <string.h>

#define TT_DATABASE_MANAGER_GUID NMO_GUID_INIT(0x4db6188e, 0x287e1410)

void nmo_engine_database_clear(nmo_engine_database_t *database)
{
    if (database == NULL) {
        return;
    }
    nmo_allocator_t *storage = database->engine->world_allocator;
    eng_storage_free(storage, database->file);
    database->file = NULL;
    for (size_t i = 0; i < database->arrays.count; i++) {
        eng_storage_free(storage, database->arrays.data[i]);
    }
    eng_storage_free(storage, database->arrays.data);
    database->arrays.data = NULL;
    database->arrays.count = database->arrays.capacity = 0;
}

static void database_destroy(nmo_engine_t *engine, void *state)
{
    (void)engine;
    nmo_engine_database_clear(state);
}

static const eng_manager_interface_t database_interface = {.guid = TT_DATABASE_MANAGER_GUID};
static const eng_manager_desc_t database_manager = {
    .name = "TT Database Manager",
    .guid = TT_DATABASE_MANAGER_GUID,
    .state_size = sizeof(nmo_engine_database_t),
    .slot = ENG_MANAGER_SLOT_TT_DATABASE,
    .destroy = database_destroy,
    .service = &database_interface,
};

nmo_status_t nmo_engine_database_register_manager(nmo_engine_t *engine)
{
    bool added = eng_manager_slot_state(engine, ENG_MANAGER_SLOT_TT_DATABASE) != NULL;
    void *state = NULL;
    nmo_status_t status = eng_add_manager(engine, &database_manager, &state);
    if (!added && state != NULL) {
        nmo_engine_database_t *database = state;
        database->engine = engine;
        database->crypted = status == NMO_OK;
    }
    return status;
}

nmo_engine_database_t *nmo_engine_database_active(nmo_engine_t *engine)
{
    void *state = NULL;
    const eng_manager_interface_t *service =
        eng_active_manager_interface(engine, database_manager.guid, &state);
    return service == &database_interface ? state : NULL;
}

nmo_status_t nmo_engine_database_set_file(nmo_engine_database_t *database,
                                         const char *name, bool scrambled)
{
    if (database == NULL || name == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (name[0] != '\0') {
        nmo_allocator_t *storage = database->engine->world_allocator;
        char *copy = eng_storage_strdup(storage, name);
        if (copy == NULL) {
            return NMO_ERR_NOMEM;
        }
        eng_storage_free(storage, database->file);
        database->file = copy;
        database->crypted = scrambled;
    }
    return NMO_OK;
}

nmo_status_t nmo_engine_database_register_array(nmo_engine_database_t *database, const char *name)
{
    if (database == NULL || name == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    for (size_t i = 0; i < database->arrays.count; i++) {
        if (strcmp(database->arrays.data[i], name) == 0) {
            return NMO_ERR_ALREADY_EXISTS;
        }
    }
    nmo_engine_t *engine = database->engine;
    char *copy = eng_storage_strdup(engine->world_allocator, name);
    char **slot = NULL;
    if (copy == NULL || !ENG_RUNTIME_PUSH(engine, database->arrays, slot)) {
        eng_storage_free(engine->world_allocator, copy);
        return NMO_ERR_NOMEM;
    }
    *slot = copy;
    return NMO_OK;
}
