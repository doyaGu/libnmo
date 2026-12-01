/** @file arrays.c Save and restore first rows across CMO loads. */

#include "interface_internal.h"

#include "object/nmo_object_enum_defs.h"

#include <string.h>

static void free_array(nmo_engine_t *engine, installed_array_t *nemo)
{
    for (size_t i = 0; i < nemo->elements.count; i++) {
        eng_storage_free(engine->world_allocator, nemo->elements.data[i].text);
        eng_storage_free(engine->world_allocator, nemo->elements.data[i].data);
    }
    eng_storage_free(engine->world_allocator, nemo->elements.data);
}

/* CNemoArrayList::Find: the array kept for that CMO and the array's name; NULL for none */
static installed_array_t *find_array(nmo_engine_t *engine, interface_state_t *state,
                                     const char *cmo, nmo_object_id_t array)
{
    const char *name = nmo_engine_object_name(engine, array);
    for (size_t i = 0; i < state->arrays.count; i++) {
        installed_array_t *nemo = &state->arrays.data[i];
        if (strncmp(nemo->cmo, cmo, sizeof(nemo->cmo) - 1) == 0 &&
            strncmp(nemo->name, name != NULL ? name : "", sizeof(nemo->name) - 1) == 0) {
            return nemo;
        }
    }
    return NULL;
}

/* An element takes a cell's value (CNemoElement::SetValue / SetString) */
static bool store_cell(nmo_engine_t *engine, installed_cell_t *element, const nmo_engine_cell_t *cell, size_t text_capacity)
{
    char *text = NULL;
    void *data = NULL;
    if (cell->type == CKARRAYTYPE_STRING) {
        const char *value = cell->text != NULL ? cell->text : "";
        size_t length = strlen(value);
        if (length >= text_capacity) length = text_capacity - 1;
        text = eng_storage_text(engine->world_allocator, value, length);
        if (text == NULL) {
            return false;
        }
    } else if (cell->type == CKARRAYTYPE_PARAMETER && cell->size > 0) {
        data = eng_storage_calloc(engine->world_allocator, 1, cell->size);
        if (data == NULL) {
            return false;
        }
        memcpy(data, cell->data, cell->size);
    }
    eng_storage_free(engine->world_allocator, element->text);
    eng_storage_free(engine->world_allocator, element->data);
    *element = (installed_cell_t){cell->type, cell->value, text, data,
                                    data != NULL ? cell->size : 0, cell->parameter_type};
    return true;
}

/* CNemoArray's constructor: the array's first row, one element a column (none without rows) */
static bool add_array(nmo_engine_t *engine, interface_state_t *state,
                      const char *cmo, nmo_object_id_t array)
{
    const char *name = nmo_engine_object_name(engine, array);
    installed_array_t nemo = {0};
    strncpy(nemo.cmo, cmo, sizeof(nemo.cmo) - 1);
    if (name != NULL) strncpy(nemo.name, name, sizeof(nemo.name) - 1);
    bool ok = true;
    int32_t columns = nmo_engine_array_row_count(engine, array) > 0
                          ? nmo_engine_array_column_count(engine, array) : 0;
    for (int32_t c = 0; ok && c < columns; c++) {
        nmo_engine_cell_t cell = {0};
        installed_cell_t *element = NULL;
        ok = nmo_engine_array_get_cell(engine, array, 0, c, &cell) == NMO_OK &&
             ENG_RUNTIME_PUSH(engine, nemo.elements, element);
        if (ok) {
            *element = (installed_cell_t){0};
            ok = store_cell(engine, element, &cell, 512);
        }
    }
    installed_array_t *slot = NULL;
    if (!ok || !ENG_RUNTIME_PUSH(engine, state->arrays, slot)) {
        free_array(engine, &nemo);
        return false;
    }
    *slot = nemo;
    return true;
}

/* CNemoArray::Read: the kept values into the first row, column by column while the types agree,
   up to a column without a type; only when the array has a row and as many columns */
static void read_array(nmo_engine_t *engine, const installed_array_t *nemo, nmo_object_id_t array)
{
    if (nmo_engine_array_row_count(engine, array) < 1 ||
        nmo_engine_array_column_count(engine, array) != (int32_t)nemo->elements.count) {
        return;
    }
    for (int32_t c = 0; c < (int32_t)nemo->elements.count; c++) {
        int32_t type = nmo_engine_array_column_type(engine, array, c);
        if (type == 0) {
            break;
        }
        const installed_cell_t *element = &nemo->elements.data[c];
        if (element->type == type) {
            nmo_engine_cell_t cell = {type, element->value, element->text, element->data,
                                      element->size, element->parameter_type};
            if (type == CKARRAYTYPE_STRING) {
                if (cell.text != NULL && cell.text[0] != '\0')
                    nmo_engine_array_set_cell_text(engine, array, 0, c, cell.text);
            } else {
                nmo_engine_array_set_cell(engine, array, 0, c, &cell);
            }
        }
    }
}

/* CNemoArray::Write: the first row into the kept values, likewise; as in the DLL, a type that
   does not agree keeps the column, so the next value is compared with it again */
static void write_array(nmo_engine_t *engine, installed_array_t *nemo, nmo_object_id_t array)
{
    if (nmo_engine_array_row_count(engine, array) < 1 ||
        nmo_engine_array_column_count(engine, array) != (int32_t)nemo->elements.count) {
        return;
    }
    int32_t column = 0;
    for (size_t i = 0; i < nemo->elements.count; i++) {
        installed_cell_t *element = &nemo->elements.data[i];
        if (element->type != nmo_engine_array_column_type(engine, array, column)) {
            continue;
        }
        nmo_engine_cell_t cell = {0};
        if (nmo_engine_array_get_cell(engine, array, 0, column, &cell) == NMO_OK) {
            store_cell(engine, element, &cell, 128);
        }
        column++;
    }
}

void eng_interface_free_arrays(nmo_engine_t *engine, interface_state_t *state)
{
    for (size_t i = 0; i < state->arrays.count; i++) {
        free_array(engine, &state->arrays.data[i]);
    }
    eng_storage_free(engine->world_allocator, state->arrays.data);
}

nmo_status_t nmo_engine_interface_install_array(nmo_engine_t *engine, nmo_object_id_t array,
                                                const char *cmo)
{
    interface_state_t *state = eng_interface_state(engine);
    if (state == NULL || cmo == NULL || !nmo_engine_array_exists(engine, array)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (find_array(engine, state, cmo, array) != NULL) {
        return NMO_ERR_ALREADY_EXISTS;
    }
    return add_array(engine, state, cmo, array) ? NMO_OK : NMO_ERR_NOMEM;
}

nmo_status_t nmo_engine_interface_uninstall_array(nmo_engine_t *engine, nmo_object_id_t array,
                                                  const char *cmo)
{
    interface_state_t *state = eng_interface_state(engine);
    if (state == NULL || cmo == NULL || !nmo_engine_array_exists(engine, array)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    installed_array_t *nemo = find_array(engine, state, cmo, array);
    if (nemo == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    size_t index = (size_t)(nemo - state->arrays.data);
    free_array(engine, nemo);
    memmove(nemo, nemo + 1, (state->arrays.count - index - 1) * sizeof(*nemo));
    state->arrays.count--;
    return NMO_OK;
}

nmo_status_t nmo_engine_interface_read_array(nmo_engine_t *engine, nmo_object_id_t array,
                                             const char *cmo)
{
    interface_state_t *state = eng_interface_state(engine);
    if (state == NULL || cmo == NULL || !nmo_engine_array_exists(engine, array)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    const installed_array_t *nemo = find_array(engine, state, cmo, array);
    if (nemo == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    read_array(engine, nemo, array);
    return NMO_OK;
}

nmo_status_t nmo_engine_interface_write_array(nmo_engine_t *engine, nmo_object_id_t array,
                                              const char *cmo)
{
    interface_state_t *state = eng_interface_state(engine);
    if (state == NULL || cmo == NULL || !nmo_engine_array_exists(engine, array)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    installed_array_t *nemo = find_array(engine, state, cmo, array);
    if (nemo == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    write_array(engine, nemo, array);
    return NMO_OK;
}
