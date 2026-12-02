/** @file manager.c TT Interface Manager lifetime, GameInfo, installed arrays and display lists. */

#include "interface_manager.h"

#include "core/nmo_allocator.h"
#include "engine/nmo_engine_render.h"
#include "engine/sdk/nmo_engine_array.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "object/nmo_object_enum_defs.h"

#include <stdio.h>
#include <string.h>

#define TT_INTERFACE_MANAGER_GUID NMO_GUID_INIT(0x30c945aa, 0x3b8f7426)

typedef struct tt_game_info {
    int32_t handle;
    char game_name[TT_GAME_INFO_NAME_SIZE];
    char level_name[TT_GAME_INFO_NAME_SIZE];
    char registry_path[512];
    int32_t fields[TT_LEVEL_ID + 1];
} tt_game_info_t;

/* A saved first row can outlive the array's CMO. Keep text and parameter bytes by value. */
typedef struct tt_installed_cell {
    int32_t type;
    uint32_t value;
    char *text;
    void *data;
    size_t size;
    nmo_guid_t parameter_type;
} tt_installed_cell_t;

typedef struct tt_installed_array {
    char cmo[125];
    char name[125];
    tt_installed_cell_t *elements;
    size_t element_count;
    size_t element_capacity;
} tt_installed_array_t;

typedef struct tt_interface_state {
    tt_game_info_t *game_info;
    int32_t game_infos_made;
    char cmo_name[512];
    bool task_switch;
    bool rookie;
    tt_installed_array_t *arrays;
    size_t array_count;
    size_t array_capacity;
} tt_interface_state_t;

static void *world_alloc_zeroed(nmo_allocator_t *storage, size_t size, size_t alignment)
{
    void *ptr = nmo_alloc(storage, size, alignment);
    if (ptr != NULL) {
        memset(ptr, 0, size);
    }
    return ptr;
}

static char *world_strdup_n(nmo_allocator_t *storage, const char *text, size_t length)
{
    char *copy = (char *)nmo_alloc(storage, length + 1u, _Alignof(char));
    if (copy == NULL) {
        return NULL;
    }
    if (length > 0) {
        memcpy(copy, text, length);
    }
    copy[length] = '\0';
    return copy;
}

static bool push_element(nmo_allocator_t *storage, tt_installed_array_t *nemo,
                         tt_installed_cell_t **out_cell)
{
    if (nemo->element_count == nemo->element_capacity) {
        size_t next_cap = nemo->element_capacity > 0 ? nemo->element_capacity * 2u : 8u;
        tt_installed_cell_t *grown = (tt_installed_cell_t *)nmo_alloc(
            storage, next_cap * sizeof(*grown), _Alignof(tt_installed_cell_t));
        if (grown == NULL) {
            return false;
        }
        if (nemo->element_count > 0) {
            memcpy(grown, nemo->elements, nemo->element_count * sizeof(*grown));
        }
        nmo_free(storage, nemo->elements);
        nemo->elements = grown;
        nemo->element_capacity = next_cap;
    }
    *out_cell = &nemo->elements[nemo->element_count++];
    return true;
}

static bool push_array(nmo_allocator_t *storage, tt_interface_state_t *state,
                       tt_installed_array_t **out_slot)
{
    if (state->array_count == state->array_capacity) {
        size_t next_cap = state->array_capacity > 0 ? state->array_capacity * 2u : 4u;
        tt_installed_array_t *grown = (tt_installed_array_t *)nmo_alloc(
            storage, next_cap * sizeof(*grown), _Alignof(tt_installed_array_t));
        if (grown == NULL) {
            return false;
        }
        if (state->array_count > 0) {
            memcpy(grown, state->arrays, state->array_count * sizeof(*grown));
        }
        nmo_free(storage, state->arrays);
        state->arrays = grown;
        state->array_capacity = next_cap;
    }
    *out_slot = &state->arrays[state->array_count++];
    return true;
}

static void free_installed_array(nmo_allocator_t *storage, tt_installed_array_t *nemo)
{
    for (size_t i = 0; i < nemo->element_count; i++) {
        nmo_free(storage, nemo->elements[i].text);
        nmo_free(storage, nemo->elements[i].data);
    }
    nmo_free(storage, nemo->elements);
}

static void tt_interface_destroy(nmo_engine_t *runtime, void *state)
{
    tt_interface_state_t *manager = (tt_interface_state_t *)state;
    nmo_allocator_t *storage = nmo_engine_world_allocator(runtime);
    nmo_free(storage, manager->game_info);
    for (size_t i = 0; i < manager->array_count; i++) {
        free_installed_array(storage, &manager->arrays[i]);
    }
    nmo_free(storage, manager->arrays);
}

static const nmo_engine_manager_service_t tt_interface_service = {
    .guid = TT_INTERFACE_MANAGER_GUID,
};

static const nmo_engine_manager_desc_t tt_interface_manager_desc = {
    .name = "TT Interface Manager",
    .guid = TT_INTERFACE_MANAGER_GUID,
    .state_size = sizeof(tt_interface_state_t),
    .destroy = tt_interface_destroy,
    .service = &tt_interface_service,
};

static tt_interface_state_t *active_interface_state(const nmo_engine_t *runtime)
{
    void *state = NULL;
    const nmo_engine_manager_service_t *service =
        nmo_engine_active_manager_service(runtime, tt_interface_manager_desc.guid, &state);
    return service == &tt_interface_service ? (tt_interface_state_t *)state : NULL;
}

nmo_status_t tt_interface_register_manager(nmo_engine_t *runtime)
{
    if (active_interface_state(runtime) != NULL) {
        return NMO_OK;
    }
    void *state = NULL;
    nmo_status_t status = nmo_engine_register_manager(runtime, &tt_interface_manager_desc, NULL, &state);
    if (status == NMO_OK && state != NULL) {
        ((tt_interface_state_t *)state)->task_switch = true;
    }
    return status;
}

nmo_status_t tt_interface_load_cmo_request(nmo_engine_t *runtime, const char *name)
{
    tt_interface_state_t *state = active_interface_state(runtime);
    if (state == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    if (state->game_info == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    strncpy(state->cmo_name, name != NULL ? name : "", sizeof(state->cmo_name) - 1u);
    state->cmo_name[sizeof(state->cmo_name) - 1u] = '\0';
    nmo_engine_post_player_message(runtime, NMO_ENGINE_PLAYER_CMO_LOAD, 0, 0, state->cmo_name);
    return NMO_OK;
}

void tt_interface_set_task_switch(nmo_engine_t *runtime, bool enabled)
{
    tt_interface_state_t *state = active_interface_state(runtime);
    if (state != NULL) {
        state->task_switch = enabled;
    }
}

void tt_interface_set_rookie_flag(nmo_engine_t *runtime, bool enabled)
{
    tt_interface_state_t *state = active_interface_state(runtime);
    if (state != NULL) {
        state->rookie = enabled;
    }
}

bool tt_interface_get_rookie_flag(const nmo_engine_t *runtime)
{
    const tt_interface_state_t *state = active_interface_state(runtime);
    return state != NULL && state->rookie;
}

static tt_game_info_t *current_game_info(const nmo_engine_t *runtime)
{
    const tt_interface_state_t *state = active_interface_state(runtime);
    return state != NULL ? state->game_info : NULL;
}

static tt_game_info_t *find_game_info(const nmo_engine_t *runtime, int32_t handle)
{
    tt_game_info_t *info = current_game_info(runtime);
    return info != NULL && info->handle == handle ? info : NULL;
}

static bool game_info_field_valid(tt_game_info_field_t field)
{
    return (unsigned)field <= TT_LEVEL_ID;
}

nmo_status_t tt_game_info_create(nmo_engine_t *runtime, const char *registry_path,
                                 int32_t *out_handle)
{
    tt_interface_state_t *state = active_interface_state(runtime);
    if (state == NULL || out_handle == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_handle = 0;
    if (state->game_info != NULL) {
        return NMO_OK;
    }
    nmo_allocator_t *storage = nmo_engine_world_allocator(runtime);
    tt_game_info_t *info = (tt_game_info_t *)world_alloc_zeroed(
        storage, sizeof(*info), _Alignof(tt_game_info_t));
    if (info == NULL) {
        return NMO_ERR_NOMEM;
    }
    if (registry_path == NULL) {
        registry_path = nmo_engine_default_registry_path(runtime);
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

int32_t tt_game_info_handle(const nmo_engine_t *runtime)
{
    const tt_game_info_t *info = current_game_info(runtime);
    return info != NULL ? info->handle : 0;
}

bool tt_game_info_delete(nmo_engine_t *runtime, int32_t handle)
{
    tt_interface_state_t *state = active_interface_state(runtime);
    if (state == NULL || handle != tt_game_info_handle(runtime)) {
        return false;
    }
    nmo_free(nmo_engine_world_allocator(runtime), state->game_info);
    state->game_info = NULL;
    return true;
}

bool tt_game_info_read_field(const nmo_engine_t *runtime, int32_t handle,
                             tt_game_info_field_t field, int32_t *out)
{
    const tt_game_info_t *info = find_game_info(runtime, handle);
    if (info == NULL || out == NULL || !game_info_field_valid(field)) {
        return false;
    }
    *out = info->fields[field];
    return true;
}

void tt_game_info_write_field(nmo_engine_t *runtime, int32_t handle,
                              tt_game_info_field_t field, int32_t value)
{
    tt_game_info_t *info = find_game_info(runtime, handle);
    if (info != NULL && game_info_field_valid(field)) {
        info->fields[field] = value;
    }
}

bool tt_game_info_read_name(const nmo_engine_t *runtime, int32_t handle, bool level,
                            void *out, size_t size)
{
    const tt_game_info_t *info = find_game_info(runtime, handle);
    if (info == NULL || out == NULL || size == 0 || size > sizeof(info->game_name)) {
        return false;
    }
    memcpy(out, level ? info->level_name : info->game_name, size);
    return true;
}

void tt_game_info_write_name(nmo_engine_t *runtime, int32_t handle, bool level,
                             const void *bytes, size_t size)
{
    tt_game_info_t *info = find_game_info(runtime, handle);
    if (info != NULL && bytes != NULL) {
        memcpy(level ? info->level_name : info->game_name, bytes,
               size < sizeof(info->game_name) ? size : sizeof(info->game_name));
    }
}

nmo_status_t tt_game_info_registry_key(const nmo_engine_t *runtime, const char *suffix,
                                       char *out, size_t size)
{
    const tt_game_info_t *info = current_game_info(runtime);
    if (info == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (out == NULL || size == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    int length = snprintf(out, size, "%s%s", info->registry_path, suffix != NULL ? suffix : "");
    return length >= 0 && (size_t)length < size ? NMO_OK : NMO_ERR_BUFFER_OVERRUN;
}

static tt_installed_array_t *find_installed_array(nmo_engine_t *runtime,
                                                  tt_interface_state_t *state,
                                                  const char *cmo, nmo_object_id_t array)
{
    const char *name = nmo_engine_object_name(runtime, array);
    for (size_t i = 0; i < state->array_count; i++) {
        tt_installed_array_t *nemo = &state->arrays[i];
        if (strncmp(nemo->cmo, cmo, sizeof(nemo->cmo) - 1) == 0 &&
            strncmp(nemo->name, name != NULL ? name : "", sizeof(nemo->name) - 1) == 0) {
            return nemo;
        }
    }
    return NULL;
}

static bool store_cell(nmo_engine_t *runtime, tt_installed_cell_t *element,
                       const nmo_engine_cell_t *cell, size_t text_capacity)
{
    nmo_allocator_t *storage = nmo_engine_world_allocator(runtime);
    char *text = NULL;
    void *data = NULL;
    if (cell->type == CKARRAYTYPE_STRING) {
        const char *value = cell->text != NULL ? cell->text : "";
        size_t length = strlen(value);
        if (length >= text_capacity) {
            length = text_capacity - 1;
        }
        text = world_strdup_n(storage, value, length);
        if (text == NULL) {
            return false;
        }
    } else if (cell->type == CKARRAYTYPE_PARAMETER && cell->size > 0) {
        data = world_alloc_zeroed(storage, cell->size, _Alignof(uint64_t));
        if (data == NULL) {
            return false;
        }
        memcpy(data, cell->data, cell->size);
    }
    nmo_free(storage, element->text);
    nmo_free(storage, element->data);
    *element = (tt_installed_cell_t){cell->type, cell->value, text, data,
                                     data != NULL ? cell->size : 0, cell->parameter_type};
    return true;
}

static bool add_installed_array(nmo_engine_t *runtime, tt_interface_state_t *state,
                                const char *cmo, nmo_object_id_t array)
{
    nmo_allocator_t *storage = nmo_engine_world_allocator(runtime);
    const char *name = nmo_engine_object_name(runtime, array);
    tt_installed_array_t nemo = {0};
    strncpy(nemo.cmo, cmo, sizeof(nemo.cmo) - 1);
    if (name != NULL) {
        strncpy(nemo.name, name, sizeof(nemo.name) - 1);
    }
    bool ok = true;
    int32_t columns = nmo_engine_array_row_count(runtime, array) > 0
                          ? nmo_engine_array_column_count(runtime, array) : 0;
    for (int32_t c = 0; ok && c < columns; c++) {
        nmo_engine_cell_t cell = {0};
        tt_installed_cell_t *element = NULL;
        ok = nmo_engine_array_get_cell(runtime, array, 0, c, &cell) == NMO_OK &&
             push_element(storage, &nemo, &element);
        if (ok) {
            *element = (tt_installed_cell_t){0};
            ok = store_cell(runtime, element, &cell, 512);
        }
    }
    tt_installed_array_t *slot = NULL;
    if (!ok || !push_array(storage, state, &slot)) {
        free_installed_array(storage, &nemo);
        return false;
    }
    *slot = nemo;
    return true;
}

static void read_installed_array(nmo_engine_t *runtime, const tt_installed_array_t *nemo,
                                 nmo_object_id_t array)
{
    if (nmo_engine_array_row_count(runtime, array) < 1 ||
        nmo_engine_array_column_count(runtime, array) != (int32_t)nemo->element_count) {
        return;
    }
    for (int32_t c = 0; c < (int32_t)nemo->element_count; c++) {
        int32_t type = nmo_engine_array_column_type(runtime, array, c);
        if (type == 0) {
            break;
        }
        const tt_installed_cell_t *element = &nemo->elements[c];
        if (element->type == type) {
            nmo_engine_cell_t cell = {type, element->value, element->text, element->data,
                                      element->size, element->parameter_type};
            if (type == CKARRAYTYPE_STRING) {
                if (cell.text != NULL && cell.text[0] != '\0') {
                    nmo_engine_array_set_cell_text(runtime, array, 0, c, cell.text);
                }
            } else {
                nmo_engine_array_set_cell(runtime, array, 0, c, &cell);
            }
        }
    }
}

static void write_installed_array(nmo_engine_t *runtime, tt_installed_array_t *nemo,
                                  nmo_object_id_t array)
{
    if (nmo_engine_array_row_count(runtime, array) < 1 ||
        nmo_engine_array_column_count(runtime, array) != (int32_t)nemo->element_count) {
        return;
    }
    int32_t column = 0;
    for (size_t i = 0; i < nemo->element_count; i++) {
        tt_installed_cell_t *element = &nemo->elements[i];
        if (element->type != nmo_engine_array_column_type(runtime, array, column)) {
            continue;
        }
        nmo_engine_cell_t cell = {0};
        if (nmo_engine_array_get_cell(runtime, array, 0, column, &cell) == NMO_OK) {
            store_cell(runtime, element, &cell, 128);
        }
        column++;
    }
}

nmo_status_t tt_interface_install_array_entry(nmo_engine_t *runtime, nmo_object_id_t array,
                                              const char *cmo)
{
    tt_interface_state_t *state = active_interface_state(runtime);
    if (state == NULL || cmo == NULL || !nmo_engine_array_exists(runtime, array)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (find_installed_array(runtime, state, cmo, array) != NULL) {
        return NMO_ERR_ALREADY_EXISTS;
    }
    return add_installed_array(runtime, state, cmo, array) ? NMO_OK : NMO_ERR_NOMEM;
}

nmo_status_t tt_interface_uninstall_array_entry(nmo_engine_t *runtime, nmo_object_id_t array,
                                                const char *cmo)
{
    tt_interface_state_t *state = active_interface_state(runtime);
    if (state == NULL || cmo == NULL || !nmo_engine_array_exists(runtime, array)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    tt_installed_array_t *nemo = find_installed_array(runtime, state, cmo, array);
    if (nemo == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    size_t index = (size_t)(nemo - state->arrays);
    free_installed_array(nmo_engine_world_allocator(runtime), nemo);
    memmove(nemo, nemo + 1, (state->array_count - index - 1) * sizeof(*nemo));
    state->array_count--;
    return NMO_OK;
}

nmo_status_t tt_interface_read_array_entry(nmo_engine_t *runtime, nmo_object_id_t array,
                                           const char *cmo)
{
    tt_interface_state_t *state = active_interface_state(runtime);
    if (state == NULL || cmo == NULL || !nmo_engine_array_exists(runtime, array)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    const tt_installed_array_t *nemo = find_installed_array(runtime, state, cmo, array);
    if (nemo == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    read_installed_array(runtime, nemo, array);
    return NMO_OK;
}

nmo_status_t tt_interface_write_array_entry(nmo_engine_t *runtime, nmo_object_id_t array,
                                            const char *cmo)
{
    tt_interface_state_t *state = active_interface_state(runtime);
    if (state == NULL || cmo == NULL || !nmo_engine_array_exists(runtime, array)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    tt_installed_array_t *nemo = find_installed_array(runtime, state, cmo, array);
    if (nemo == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    write_installed_array(runtime, nemo, array);
    return NMO_OK;
}

static bool empty_array(nmo_engine_t *runtime, nmo_object_id_t array)
{
    if (!nmo_engine_array_exists(runtime, array)) {
        return false;
    }
    nmo_engine_array_clear(runtime, array);
    while (nmo_engine_array_column_count(runtime, array) > 0) {
        nmo_engine_array_remove_column(runtime, array, 0);
    }
    return true;
}

static void set_int_cell(nmo_engine_t *runtime, nmo_object_id_t array, int32_t row, int32_t column,
                         int32_t value)
{
    nmo_engine_cell_t cell = {.type = CKARRAYTYPE_INT, .value = (uint32_t)value};
    nmo_engine_array_set_cell(runtime, array, row, column, &cell);
}

static void set_text_cell(nmo_engine_t *runtime, nmo_object_id_t array, int32_t row,
                          int32_t column, const char *text)
{
    nmo_engine_cell_t cell = {.type = CKARRAYTYPE_STRING, .text = text};
    nmo_engine_array_set_cell(runtime, array, row, column, &cell);
}

bool tt_interface_drivers(nmo_engine_t *runtime, nmo_object_id_t drivers)
{
    if (!empty_array(runtime, drivers)) {
        return false;
    }
    nmo_engine_array_insert_column(runtime, drivers, -1, CKARRAYTYPE_STRING, NMO_GUID_NULL);
    nmo_engine_array_insert_column(runtime, drivers, 0, CKARRAYTYPE_STRING, NMO_GUID_NULL);
    nmo_engine_array_insert_column(runtime, drivers, 1, CKARRAYTYPE_INT, NMO_GUID_NULL);
    nmo_engine_array_insert_row(runtime, drivers, -1, NULL);
    set_text_cell(runtime, drivers, 0, 0, "libnmo");
    set_int_cell(runtime, drivers, 0, 1, 0);
    set_text_cell(runtime, drivers, 0, 2, "No rendering");
    return true;
}

bool tt_interface_screen_modes(nmo_engine_t *runtime, int32_t driver, nmo_object_id_t modes)
{
    if (!empty_array(runtime, modes)) {
        return false;
    }
    nmo_engine_array_insert_column(runtime, modes, -1, CKARRAYTYPE_INT, NMO_GUID_NULL);
    for (int32_t c = 0; c < 3; c++) {
        nmo_engine_array_insert_column(runtime, modes, c, CKARRAYTYPE_INT, NMO_GUID_NULL);
    }
    if (driver != 0) {
        return false;
    }
    const int32_t count = nmo_engine_screen_mode_count();
    for (int32_t i = 0; i < count; i++) {
        int32_t width = 0, height = 0, bpp = 0;
        nmo_engine_screen_mode_info(i, &width, &height, &bpp);
        nmo_engine_array_insert_row(runtime, modes, -1, NULL);
        set_int_cell(runtime, modes, i, 0, i);
        set_int_cell(runtime, modes, i, 1, width);
        set_int_cell(runtime, modes, i, 2, height);
        set_int_cell(runtime, modes, i, 3, bpp);
    }
    return true;
}

bool tt_interface_request_mode(nmo_engine_t *runtime, int32_t driver, int32_t mode)
{
    if (runtime == NULL || driver != 0 || mode < 0 || mode >= nmo_engine_screen_mode_count()) {
        return false;
    }
    const nmo_engine_player_message_t command = {NMO_ENGINE_PLAYER_SCREEN_MODE_CHANGE, mode, driver, NULL};
    return nmo_engine_send_player_command(runtime, &command);
}
