/** @file game_info.c Game and level properties and the GameInfo registry path. */

#include "interface_internal.h"

#include <stdio.h>
#include <string.h>

static game_info_t *current_game_info(const nmo_engine_t *engine)
{
    const interface_state_t *state = eng_interface_state(engine);
    return state != NULL ? state->game_info : NULL;
}

static game_info_t *find_game_info(const nmo_engine_t *engine, int32_t handle)
{
    game_info_t *info = current_game_info(engine);
    return info != NULL && info->handle == handle ? info : NULL;
}

static bool game_info_field_valid(nmo_engine_game_info_field_t field)
{
    return (unsigned)field <= NMO_ENGINE_LEVEL_ID;
}

nmo_status_t nmo_engine_game_info_create(nmo_engine_t *engine, const char *registry_path,
                                         int32_t *out_handle)
{
    interface_state_t *state = eng_interface_state(engine);
    if (state == NULL || out_handle == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_handle = 0;
    if (state->game_info != NULL) {
        return NMO_OK;
    }
    game_info_t *info = eng_storage_calloc(engine->world_allocator, 1, sizeof(*info));
    if (info == NULL) {
        return NMO_ERR_NOMEM;
    }
    if (registry_path == NULL) {
        registry_path = eng_host_default_registry_path(engine);
        if (registry_path[0] == '\0') {
            registry_path = "\"Software\\\\Virtools\\\\Settings\"";
        }
    }
    snprintf(info->registry_path, sizeof(info->registry_path), "%.*s",
             (int)sizeof(info->registry_path) - 1, registry_path);
    info->handle = ++state->game_infos_made;
    state->game_info = info;
    *out_handle = info->handle;
    return NMO_OK;
}

int32_t nmo_engine_game_info_handle(const nmo_engine_t *engine)
{
    const game_info_t *info = current_game_info(engine);
    return info != NULL ? info->handle : 0;
}

bool nmo_engine_game_info_delete(nmo_engine_t *engine, int32_t handle)
{
    interface_state_t *state = eng_interface_state(engine);
    if (state == NULL || handle != nmo_engine_game_info_handle(engine)) {
        return false;
    }
    eng_storage_free(engine->world_allocator, state->game_info);
    state->game_info = NULL;
    return true;
}

bool nmo_engine_game_info_read_field(const nmo_engine_t *engine, int32_t handle,
    nmo_engine_game_info_field_t field, int32_t *out)
{
    const game_info_t *info = find_game_info(engine, handle);
    if (info == NULL || out == NULL || !game_info_field_valid(field)) {
        return false;
    }
    *out = info->fields[field];
    return true;
}

void nmo_engine_game_info_write_field(nmo_engine_t *engine, int32_t handle,
    nmo_engine_game_info_field_t field, int32_t value)
{
    game_info_t *info = find_game_info(engine, handle);
    if (info != NULL && game_info_field_valid(field)) {
        info->fields[field] = value;
    }
}

bool nmo_engine_game_info_read_name(const nmo_engine_t *engine, int32_t handle, bool level,
                                    void *out, size_t size)
{
    const game_info_t *info = find_game_info(engine, handle);
    if (info == NULL || out == NULL || size == 0 || size > sizeof(info->game_name)) {
        return false;
    }
    memcpy(out, level ? info->level_name : info->game_name, size);
    return true;
}

void nmo_engine_game_info_write_name(nmo_engine_t *engine, int32_t handle, bool level,
                                     const void *bytes, size_t size)
{
    game_info_t *info = find_game_info(engine, handle);
    if (info != NULL && bytes != NULL) {
        memcpy(level ? info->level_name : info->game_name, bytes,
               size < sizeof(info->game_name) ? size : sizeof(info->game_name));
    }
}

nmo_status_t nmo_engine_game_info_registry_key(const nmo_engine_t *engine, const char *suffix,
                                              char *out, size_t size)
{
    const game_info_t *info = current_game_info(engine);
    if (info == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (out == NULL || size == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    int length = snprintf(out, size, "%s%s", info->registry_path, suffix != NULL ? suffix : "");
    return length >= 0 && (size_t)length < size ? NMO_OK : NMO_ERR_BUFFER_OVERRUN;
}
