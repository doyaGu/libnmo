/** @file manager.c Interface manager lifetime and player state. */

#include "interface_internal.h"

#include <string.h>

static void interface_destroy(nmo_engine_t *engine, void *state)
{
    interface_state_t *manager = state;
    eng_storage_free(engine->world_allocator, manager->game_info);
    eng_interface_free_arrays(engine, manager);
}

static const eng_manager_desc_t interface_manager = {
    .name = "TT Interface Manager",
    .state_size = sizeof(interface_state_t),
    .slot = ENG_MANAGER_SLOT_TT_INTERFACE,
    .destroy = interface_destroy,
};

nmo_status_t nmo_engine_interface_register(nmo_engine_t *engine)
{
    if (eng_interface_state(engine) != NULL) {
        return NMO_OK;
    }
    void *state = NULL;
    nmo_status_t status = eng_add_manager(engine, &interface_manager, &state);
    if (status == NMO_OK) {
        ((interface_state_t *)state)->task_switch = true;
    }
    return status;
}

interface_state_t *eng_interface_state(const nmo_engine_t *engine)
{
    return eng_manager_slot_state(engine, ENG_MANAGER_SLOT_TT_INTERFACE);
}

nmo_status_t nmo_engine_interface_load_cmo(nmo_engine_t *engine, const char *name)
{
    interface_state_t *state = eng_interface_state(engine);
    if (state == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    if (state->game_info == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    strncpy(state->cmo_name, name != NULL ? name : "", sizeof(state->cmo_name) - 1u);
    state->cmo_name[sizeof(state->cmo_name) - 1u] = '\0';
    nmo_engine_post_player_message(engine, NMO_ENGINE_PLAYER_CMO_LOAD, 0, 0, state->cmo_name);
    return NMO_OK;
}

void nmo_engine_interface_set_task_switch(nmo_engine_t *engine, bool enabled)
{
    interface_state_t *state = eng_interface_state(engine);
    if (state != NULL) {
        state->task_switch = enabled;
    }
}

void nmo_engine_interface_set_rookie(nmo_engine_t *engine, bool enabled)
{
    interface_state_t *state = eng_interface_state(engine);
    if (state != NULL) {
        state->rookie = enabled;
    }
}

bool nmo_engine_interface_is_rookie(const nmo_engine_t *engine)
{
    const interface_state_t *state = eng_interface_state(engine);
    return state != NULL && state->rookie;
}
