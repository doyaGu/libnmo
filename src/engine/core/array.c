/**
 * @file array.c
 * @brief Runtime copies of the document's data arrays, and its groups.
 *
 * Follows CKDataArray: an INT, FLOAT or OBJECT element holds 32 bits, a
 * STRING element its own string, and a PARAMETER element a parameter of the
 * column's type, here its value bytes.
 */

#include "../engine_internal.h"
#include "engine/nmo_engine_array.h"

#include "format/nmo_object.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_ref.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_guids.h"
#include "../../core/allocator_util.h"
#include "../../runtime/runtime_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

size_t eng_type_size(const nmo_engine_t *engine, nmo_guid_t type)
{
    const nmo_type_descriptor_t *desc = nmo_type_registry_find_by_guid(engine->types, type);
    return desc != NULL ? desc->size : 0u;
}

static void eng_cell_clear(nmo_allocator_t *storage, eng_cell_t *cell)
{
    eng_storage_free(storage, cell->text);
    eng_storage_free(storage, cell->data);
    memset(cell, 0, sizeof(*cell));
}

static void eng_cell_retire(nmo_engine_t *engine, const eng_column_t *column, eng_cell_t *cell)
{
    if (cell->owns_parameter && eng_live_value_parameter(engine, cell->parameter) != NULL) {
        if (engine->dynamic.defer) {
            size_t index = engine->dynamic.retired_values.count++;
            engine->dynamic.retired_values.data[index] = (eng_retired_parameter_value_t){
                .temporary = true, .parameter = cell->parameter};
        } else {
            eng_destroy_object_now(engine, cell->parameter);
        }
    } else if (column->type == CKARRAYTYPE_PARAMETER && cell->parameter == 0) {
        eng_retire_parameter_storage(engine, cell->param_type, cell->data, cell->size, true);
        cell->data = NULL;
    }
    eng_cell_clear(engine->region_storage, cell);
}

/* An empty cell of `column`: zero, no string, or a zeroed value of the parameter type. */
static bool eng_cell_init(const nmo_engine_t *engine, const eng_column_t *column, eng_cell_t *cell)
{
    memset(cell, 0, sizeof(*cell));
    if (column->type != CKARRAYTYPE_PARAMETER) {
        return true;
    }
    cell->param_type = column->param_type;
    size_t size = eng_type_size(engine, column->param_type);
    if (size > 0) {
        cell->data = eng_storage_calloc(engine->region_storage, 1, size);
        if (cell->data == NULL) {
            return false;
        }
        cell->size = (uint32_t)size;
    }
    return true;
}

static bool eng_array_reserve(eng_array_t *array, size_t rows)
{
    if (rows <= array->row_capacity || array->column_count == 0) {
        return true;
    }
    if (SIZE_MAX / array->column_count < sizeof(*array->cells)) return false;
    size_t row_bytes = (size_t)array->column_count * sizeof(*array->cells);
    return eng_storage_reserve(array->storage, (void **)&array->cells, &array->row_capacity,
                               rows, row_bytes);
}

static inline eng_cell_t *eng_array_cell(const eng_array_t *array, size_t row, size_t column)
{
    return &array->cells[row * array->column_count + column];
}

/* A cell's value from the file. */
static bool eng_cell_load(nmo_engine_t *engine, const eng_module_t *module,
                          const eng_column_t *column, const nmo_dataarray_cell_t *saved,
                          eng_cell_t *cell)
{
    if (column->type == CKARRAYTYPE_PARAMETER && module != NULL) {
        nmo_object_id_t id = eng_module_id(module, nmo_ref_runtime_id(&saved->parameter.ref));
        if (id != 0) {
            nmo_status_t status = eng_load_parameter_object(engine, id);
            if (status == NMO_ERR_NOMEM) return false;
            if (status == NMO_OK) {
                *cell = (eng_cell_t){.parameter = id};
                return true;
            }
        }
    }
    if (!eng_cell_init(engine, column, cell)) {
        return false;
    }
    switch (column->type) {
    case CKARRAYTYPE_INT:
        cell->value = (uint32_t)saved->int_value;
        return true;
    case CKARRAYTYPE_FLOAT:
        memcpy(&cell->value, &saved->float_value, sizeof(cell->value));
        return true;
    case CKARRAYTYPE_OBJECT:
        cell->value = (uint32_t)eng_module_id(module, nmo_ref_runtime_id(&saved->object_ref));
        return true;
    case CKARRAYTYPE_STRING:
        cell->text = eng_storage_strdup(engine->region_storage, saved->string_value);
        return saved->string_value == NULL || cell->text != NULL;
    default:
        return true;
    }
}

/* A borrowed view for comparison and queries. The cell never owns the
 * referenced parameter's buffer. */
static eng_cell_t eng_cell_view(const nmo_engine_t *engine, const eng_cell_t *cell)
{
    eng_cell_t view = *cell;
    if (cell->parameter != 0) {
        const eng_param_t *value = eng_live_value_parameter(engine, cell->parameter);
        if (value != NULL) {
            view.data = value->data;
            view.size = value->size;
            view.param_type = value->type;
        }
    }
    return view;
}

nmo_status_t eng_array_from_state(nmo_engine_t *engine, const eng_module_t *module,
                                   nmo_object_id_t id, const nmo_dataarray_state_t *state,
                                   eng_array_t *array)
{
    memset(array, 0, sizeof(*array));
    array->storage = engine->region_storage;
    array->id = id;
    array->key_column = state->key_column;
    array->sorted = state->order != 0;
    array->sort_column = (int32_t)state->column_index;
    array->column_count = state->column_count;
    if (array->column_count == 0) {
        return NMO_OK;
    }
    array->columns = eng_storage_calloc(array->storage, array->column_count, sizeof(eng_column_t));
    if (array->columns == NULL || !eng_array_reserve(array, state->row_count)) {
        return NMO_ERR_NOMEM;
    }
    if (array->cells != NULL) {
        memset(array->cells, 0, array->row_capacity * array->column_count * sizeof(*array->cells));
    }
    for (uint32_t c = 0; c < array->column_count; c++) {
        array->columns[c].type = (int32_t)state->column_formats[c].type;
        array->columns[c].param_type = state->column_formats[c].parameter_type_guid;
        const char *name = state->column_formats[c].name;
        array->columns[c].name = eng_storage_strdup(array->storage, name);
        if (name != NULL && array->columns[c].name == NULL) return NMO_ERR_NOMEM;
    }
    for (uint32_t r = 0; r < state->row_count; r++) {
        const nmo_dataarray_row_t *row = &state->rows[r];
        for (uint32_t c = 0; c < array->column_count; c++) {
            eng_cell_t *cell = eng_array_cell(array, r, c);
            bool ok = c < row->column_count
                          ? eng_cell_load(engine, module, &array->columns[c], &row->cells[c], cell)
                          : eng_cell_init(engine, &array->columns[c], cell);
            if (!ok) {
                array->row_count = r + 1u; /* the cells so far are freed with the array */
                return NMO_ERR_NOMEM;
            }
        }
        array->row_count = r + 1u;
    }
    return NMO_OK;
}

static nmo_status_t eng_load_array(nmo_engine_t *engine, const eng_module_t *module,
                                   nmo_object_id_t id, const nmo_dataarray_state_t *state)
{
    eng_array_t *array = NULL;
    if (!ENG_RUNTIME_PUSH(engine, engine->arrays, array) ||
        !eng_map_put(&engine->array_map, id, (int32_t)(engine->arrays.count - 1u))) {
        return NMO_ERR_NOMEM;
    }
    return eng_array_from_state(engine, module, id, state, array);
}

nmo_status_t eng_load_arrays(nmo_engine_t *engine, const eng_range_t *range)
{
    int32_t module = range->module;
    nmo_object_repository_t *repo = engine->modules.data[module].repo;
    size_t count = repo != NULL ? nmo_object_repository_get_count(repo) : 0u;
    for (size_t i = 0; i < count; i++) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        if (object == NULL || nmo_object_get_class_id(object) != NMO_CID_DATAARRAY ||
            nmo_object_get_id(object) < range->first || nmo_object_get_id(object) > range->last) {
            continue;
        }
        const nmo_dataarray_state_t *state =
            (const nmo_dataarray_state_t *)nmo_object_get_state(object);
        if (state == NULL) {
            continue;
        }
        /* The arrays vector may move: pass the module by index, read it here */
        const eng_module_t *owner = &engine->modules.data[module];
        nmo_status_t status =
            eng_load_array(engine, owner, eng_module_id(owner, nmo_object_get_id(object)), state);
        if (status != NMO_OK) {
            return status;
        }
    }
    return NMO_OK;
}

/* `source`'s columns, cells and order into `dest` (which holds nothing); false when out of memory */
bool eng_array_clone(nmo_engine_t *engine, eng_array_t *dest, const eng_array_t *source,
                     bool copy_parameters)
{
    size_t cell_count = source->row_count * source->column_count;
    eng_array_t copy = {
        .storage = engine->region_storage,
        .column_count = source->column_count, .row_count = source->row_count,
        .row_capacity = source->row_count, .key_column = source->key_column,
        .sorted = source->sorted, .sort_column = source->sort_column,
    };
    copy.columns = copy.column_count != 0 ? eng_storage_calloc(copy.storage, copy.column_count, sizeof(*copy.columns)) : NULL;
    copy.cells = cell_count != 0 ? eng_storage_calloc(copy.storage, cell_count, sizeof(*copy.cells)) : NULL;
    if ((copy.column_count != 0 && copy.columns == NULL) || (cell_count != 0 && copy.cells == NULL)) {
        eng_storage_free(copy.storage, copy.columns);
        eng_storage_free(copy.storage, copy.cells);
        return false;
    }
    for (uint32_t c = 0; c < copy.column_count; c++) {
        const eng_column_t *column = &source->columns[c];
        copy.columns[c].type = column->type;
        copy.columns[c].param_type = column->param_type;
        copy.columns[c].name = eng_storage_strdup(engine->region_storage, column->name);
        if (column->name != NULL && copy.columns[c].name == NULL) goto failed;
    }
    for (size_t c = 0; c < cell_count; c++) {
        eng_cell_t cell = eng_cell_view(engine, &source->cells[c]);
        copy.cells[c].value = cell.value;
        copy.cells[c].param_type = cell.param_type;
        copy.cells[c].text = eng_storage_strdup(engine->region_storage, cell.text);
        if (cell.text != NULL && copy.cells[c].text == NULL) goto failed;
        if (cell.data != NULL && cell.size != 0) {
            copy.cells[c].data = eng_storage_calloc(copy.storage, 1, cell.size);
            if (copy.cells[c].data == NULL) goto failed;
            copy.cells[c].size = cell.size;
            if (copy_parameters) {
                nmo_object_id_t source_parameter = source->cells[c].parameter;
                if (eng_live_value_parameter(engine, source_parameter) == NULL) source_parameter = 0;
                eng_param_copy_bytes(engine, 0, copy.cells[c].data, copy.cells[c].size,
                                     source_parameter, cell.data, cell.size, cell.param_type);
            } else {
                memcpy(copy.cells[c].data, cell.data, cell.size);
            }
        }
    }
    *dest = copy;
    return true;

failed:
    eng_array_release(&copy);
    return false;
}

/* The array's columns and cells freed; it holds nothing */
void eng_array_release(eng_array_t *array)
{
    for (size_t c = 0; c < array->row_count * array->column_count; c++) {
        eng_cell_clear(array->storage, &array->cells[c]);
    }
    for (uint32_t c = 0; array->columns && c < array->column_count; c++) {
        eng_storage_free(array->storage, array->columns[c].name);
    }
    eng_storage_free(array->storage, array->cells);
    eng_storage_free(array->storage, array->columns);
    array->cells = NULL;
    array->columns = NULL;
    array->column_count = 0;
    array->row_count = 0;
    array->row_capacity = 0;
}

static bool reserve_array_retirements(nmo_engine_t *engine, const eng_array_t *array,
                                      int32_t row, int32_t column)
{
    size_t first_row = row >= 0 ? (size_t)row : 0;
    size_t last_row = row >= 0 ? first_row + 1 : array->row_count;
    size_t first_column = column >= 0 ? (size_t)column : 0;
    size_t last_column = column >= 0 ? first_column + 1 : array->column_count;
    size_t deferred = 0, immediate = 0;
    for (size_t c = first_column; c < last_column; c++) {
        if (array->columns[c].type != CKARRAYTYPE_PARAMETER) continue;
        for (size_t r = first_row; r < last_row; r++) {
            const eng_cell_t *cell = eng_array_cell(array, r, c);
            if (cell->owns_parameter && eng_live_value_parameter(engine, cell->parameter) != NULL) {
                if (engine->dynamic.defer) deferred++;
                else immediate++;
            } else if (cell->parameter == 0 && eng_defer_parameter_retirement(engine, cell->param_type, true)) {
                deferred++;
            }
        }
    }
    return eng_map_reserve(&engine->destroyed, immediate) &&
           eng_reserve_parameter_retirements(engine, deferred);
}

static void retire_array(nmo_engine_t *engine, eng_array_t *array, bool cells_in_batch)
{
    for (size_t r = 0; r < array->row_count; r++) {
        for (uint32_t c = 0; c < array->column_count; c++) {
            eng_cell_t *cell = eng_array_cell(array, r, c);
            if (cells_in_batch && cell->owns_parameter) eng_cell_clear(engine->region_storage, cell);
            else eng_cell_retire(engine, &array->columns[c], cell);
        }
    }
    array->row_count = 0;
    eng_array_release(array);
}

bool eng_retire_array(nmo_engine_t *engine, eng_array_t *array)
{
    if (!reserve_array_retirements(engine, array, -1, -1)) return false;
    retire_array(engine, array, false);
    return true;
}

void eng_retire_array_in_batch(nmo_engine_t *engine, eng_array_t *array)
{
    retire_array(engine, array, true);
}

void eng_notify_array_deletions(nmo_engine_t *engine)
{
    if (engine->param_delete_hooks.count == 0) return;
    for (size_t a = 0; a < engine->arrays.count; a++) {
        const eng_array_t *array = &engine->arrays.data[a];
        for (uint32_t c = 0; c < array->column_count; c++) {
            const eng_column_t *column = &array->columns[c];
            if (column->type != CKARRAYTYPE_PARAMETER) continue;
            for (size_t r = 0; r < array->row_count; r++) {
                const eng_cell_t *cell = eng_array_cell(array, r, c);
                if (cell->parameter == 0) eng_notify_value_delete(engine, cell->param_type, cell->data, cell->size);
            }
        }
    }
}

/* A new object's serialized projection has not been exposed to the script. */
void eng_install_array_copy(nmo_engine_t *engine, nmo_object_id_t to, eng_array_t *copy)
{
    eng_array_t *dest = eng_find_array(engine, to);
    if (dest == NULL) return;
    eng_array_release(dest);
    copy->id = to;
    *dest = *copy;
    memset(copy, 0, sizeof(*copy));
}

/* A new CKDataArray: no columns, no rows, no key column. */
nmo_status_t eng_add_array(nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_dataarray_state_t empty;
    memset(&empty, 0, sizeof(empty));
    empty.key_column = -1;
    return eng_load_array(engine, NULL, id, &empty);
}

void eng_free_arrays(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->arrays.count; i++) {
        eng_array_release(&engine->arrays.data[i]);
    }
    eng_storage_free(engine->region_storage, engine->arrays.data);
    eng_map_release(&engine->array_map);
    for (size_t i = 0; i < engine->groups.count; i++) {
        eng_storage_free(engine->region_storage, engine->groups.data[i].objects);
    }
    eng_storage_free(engine->region_storage, engine->groups.data);
    eng_map_release(&engine->group_map);
}

eng_array_t *eng_find_array(const nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t index = engine != NULL ? eng_map_get(&engine->array_map, id) : -1;
    return index >= 0 ? &engine->arrays.data[index] : NULL;
}

/* ============================================================================
 * Public access
 * ============================================================================ */

int32_t nmo_engine_array_row_count(const nmo_engine_t *engine, nmo_object_id_t array_id)
{
    const eng_array_t *array = eng_find_array(engine, array_id);
    return array != NULL ? (int32_t)array->row_count : -1;
}

const char *nmo_engine_array_column_name(const nmo_engine_t *engine, nmo_object_id_t array_id,
                                         int32_t column)
{
    const eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL || column < 0 || (uint32_t)column >= array->column_count) {
        return NULL;
    }
    return array->columns[column].name;
}

nmo_status_t nmo_engine_array_set_column_name(nmo_engine_t *engine, nmo_object_id_t array_id,
                                              int32_t column, const char *name)
{
    eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (column < 0 || (uint32_t)column >= array->column_count) {
        return NMO_ERR_OUT_OF_BOUNDS;
    }
    if (name == NULL) {
        return NMO_OK;
    }
    char *copy = eng_storage_strdup(engine->region_storage, name);
    if (copy == NULL) {
        return NMO_ERR_NOMEM;
    }
    eng_storage_free(array->storage, array->columns[column].name);
    array->columns[column].name = copy;
    return NMO_OK;
}

int32_t nmo_engine_array_column_count(const nmo_engine_t *engine, nmo_object_id_t array_id)
{
    const eng_array_t *array = eng_find_array(engine, array_id);
    return array != NULL ? (int32_t)array->column_count : -1;
}

int32_t nmo_engine_array_key_column(const nmo_engine_t *engine, nmo_object_id_t array_id)
{
    const eng_array_t *array = eng_find_array(engine, array_id);
    return array != NULL ? array->key_column : -1;
}

nmo_status_t nmo_engine_array_set_key_column(nmo_engine_t *engine, nmo_object_id_t array_id,
                                             int32_t column)
{
    eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (column < -1 || (column >= 0 && (uint32_t)column >= array->column_count)) {
        return NMO_ERR_OUT_OF_BOUNDS;
    }
    array->key_column = column;
    return NMO_OK;
}

int32_t nmo_engine_array_column_type(const nmo_engine_t *engine, nmo_object_id_t array_id,
                                     int32_t column)
{
    const eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL || column < 0 || (uint32_t)column >= array->column_count) {
        return 0;
    }
    return array->columns[column].type;
}

nmo_guid_t nmo_engine_array_column_parameter_type(const nmo_engine_t *engine,
    nmo_object_id_t array_id, int32_t column)
{
    const eng_array_t *array = engine != NULL ? eng_find_array(engine, array_id) : NULL;
    return array != NULL && column >= 0 && (uint32_t)column < array->column_count &&
        array->columns[column].type == CKARRAYTYPE_PARAMETER
        ? array->columns[column].param_type : NMO_GUID_NULL;
}

bool nmo_engine_array_exists(const nmo_engine_t *engine, nmo_object_id_t array)
{
    return engine != NULL && eng_find_array(engine, array) != NULL;
}

bool nmo_engine_group_is_derived_from(nmo_engine_t *engine, nmo_object_id_t group,
                                      nmo_class_id_t base)
{
    if (engine == NULL) return false;
    int32_t count = nmo_engine_group_count(engine, group);
    nmo_object_id_t first = count > 0 ? nmo_engine_group_object(engine, group, 0) : 0;
    uint32_t common = first != 0 ? (uint32_t)nmo_engine_object_class(engine, first) : NMO_CID_BEOBJECT;
    for (int32_t i = 1; i < count; i++) {
        nmo_object_id_t object = nmo_engine_group_object(engine, group, i);
        if (object == 0) continue;
        uint32_t member_class = (uint32_t)nmo_engine_object_class(engine, object);
        common = nmo_type_registry_get_common_class_ancestor(engine->types, common, member_class);
        if (common == 0) common = NMO_CID_OBJECT;
    }
    return nmo_type_registry_is_class_derived_from(engine->types, common, base);
}

static eng_cell_t *eng_lookup_cell(const nmo_engine_t *engine, nmo_object_id_t array_id,
                                   int32_t row, int32_t column, const eng_array_t **out_array)
{
    const eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL || row < 0 || (size_t)row >= array->row_count || column < 0 ||
        (uint32_t)column >= array->column_count) {
        return NULL;
    }
    if (out_array != NULL) {
        *out_array = array;
    }
    return eng_array_cell(array, (size_t)row, (size_t)column);
}

nmo_status_t nmo_engine_array_get_cell(const nmo_engine_t *engine, nmo_object_id_t array_id,
                                       int32_t row, int32_t column, nmo_engine_cell_t *out_cell)
{
    if (out_cell == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    memset(out_cell, 0, sizeof(*out_cell));
    const eng_array_t *array = NULL;
    const eng_cell_t *cell = eng_lookup_cell(engine, array_id, row, column, &array);
    if (cell == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    out_cell->type = array->columns[column].type;
    out_cell->value = cell->value;
    out_cell->text = cell->text;
    eng_cell_t view = eng_cell_view(engine, cell);
    out_cell->data = view.data;
    out_cell->size = view.size;
    out_cell->parameter_type = view.param_type;
    return NMO_OK;
}

nmo_object_id_t nmo_engine_array_cell_parameter(const nmo_engine_t *engine, nmo_object_id_t array_id,
                                                int32_t row, int32_t column)
{
    const eng_cell_t *cell = engine != NULL ? eng_lookup_cell(engine, array_id, row, column, NULL) : NULL;
    return cell != NULL && eng_live_value_parameter(engine, cell->parameter) != NULL ? cell->parameter : 0;
}

nmo_status_t eng_array_store_cell(nmo_engine_t *engine, nmo_object_id_t array_id,
                                  int32_t row, int32_t column, const nmo_engine_cell_t *value,
                                  bool invalidate_sort)
{
    if (value == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    const eng_array_t *array = NULL;
    eng_cell_t *cell = eng_lookup_cell(engine, array_id, row, column, &array);
    if (cell == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (invalidate_sort && array->sorted && array->sort_column == column) {
        eng_find_array(engine, array_id)->sorted = false; /* SetElementValue */
    }
    switch (array->columns[column].type) {
    case CKARRAYTYPE_STRING: {
        char *text = eng_storage_strdup(engine->region_storage, value->text);
        if (value->text != NULL && text == NULL) {
            return NMO_ERR_NOMEM;
        }
        eng_storage_free(engine->region_storage, cell->text);
        cell->text = text;
        return NMO_OK;
    }
    case CKARRAYTYPE_PARAMETER: {
        if (value->data == NULL) {
            return NMO_ERR_INVALID_ARGUMENT;
        }
        if (cell->parameter != 0) {
            eng_param_t *dest = eng_live_value_parameter(engine, cell->parameter);
            return dest != NULL ? eng_param_write(engine, dest, value->data, value->size) : NMO_ERR_NOT_FOUND;
        }
        uint8_t *data = value->size > 0 ? eng_storage_calloc(engine->region_storage, 1, value->size) : NULL;
        if (value->size > 0 && data == NULL) {
            return NMO_ERR_NOMEM;
        }
        if (value->size > 0) {
            memcpy(data, value->data, value->size);
        }
        eng_storage_free(engine->region_storage, cell->data);
        cell->data = data;
        cell->size = (uint32_t)value->size;
        return NMO_OK;
    }
    default:
        cell->value = value->value;
        return NMO_OK;
    }
}

nmo_status_t nmo_engine_array_set_cell(nmo_engine_t *engine, nmo_object_id_t array_id,
                                       int32_t row, int32_t column, const nmo_engine_cell_t *value)
{
    return eng_array_store_cell(engine, array_id, row, column, value, true);
}

nmo_status_t nmo_engine_array_insert_row(nmo_engine_t *engine, nmo_object_id_t array_id,
                                         int32_t row, int32_t *out_row)
{
    eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    array->sorted = false; /* InsertRow, AddRow */
    if (row < -1 || (row >= 0 && (size_t)row > array->row_count)) {
        return NMO_ERR_OUT_OF_BOUNDS;
    }
    size_t at = row < 0 ? array->row_count : (size_t)row;
    if (!eng_array_reserve(array, array->row_count + 1u)) {
        return NMO_ERR_NOMEM;
    }
    if (array->column_count > 0) {
        memmove(eng_array_cell(array, at + 1u, 0), eng_array_cell(array, at, 0),
                (array->row_count - at) * array->column_count * sizeof(eng_cell_t));
        for (uint32_t c = 0; c < array->column_count; c++) {
            if (!eng_cell_init(engine, &array->columns[c], eng_array_cell(array, at, c))) {
                /* Close the gap again; the cells initialized so far are freed */
                for (uint32_t k = 0; k < c; k++) {
                    eng_cell_clear(array->storage, eng_array_cell(array, at, k));
                }
                memmove(eng_array_cell(array, at, 0), eng_array_cell(array, at + 1u, 0),
                        (array->row_count - at) * array->column_count * sizeof(eng_cell_t));
                return NMO_ERR_NOMEM;
            }
        }
    }
    array->row_count++;
    if (out_row != NULL) {
        *out_row = (int32_t)at;
    }
    return NMO_OK;
}

/* OpCompare: `cmp` is the sign of a compared with b. */
static bool eng_op_holds(int32_t op, int cmp)
{
    switch (op) {
    case 1: return cmp == 0;  /* CKEQUAL */
    case 2: return cmp != 0;  /* CKNOTEQUAL */
    case 3: return cmp < 0;   /* CKLESSER */
    case 4: return cmp <= 0;  /* CKLESSEREQUAL */
    case 5: return cmp > 0;   /* CKGREATER */
    case 6: return cmp >= 0;  /* CKGREATEREQUAL */
    default: return false;
    }
}

/* The equal functions of CKDataArray's columns (ArrayIntEqual, ...) under `op`. */
static bool eng_cell_matches(const nmo_engine_t *engine, int32_t type, const eng_cell_t *cell, int32_t op,
                             const nmo_engine_cell_t *key)
{
    switch (type) {
    case CKARRAYTYPE_FLOAT: {
        float a, b;
        memcpy(&a, &cell->value, sizeof(a));
        memcpy(&b, &key->value, sizeof(b));
        if (a != a || b != b) {
            return op == 2; /* NaN: only "not equal" holds, as with the operators */
        }
        return eng_op_holds(op, (a > b) - (a < b));
    }
    case CKARRAYTYPE_STRING: {
        int cmp = strcmp(cell->text != NULL ? cell->text : "", key->text != NULL ? key->text : "");
        return eng_op_holds(op, (cmp > 0) - (cmp < 0));
    }
    case CKARRAYTYPE_PARAMETER: {
        eng_cell_t view = eng_cell_view(engine, cell);
        size_t size = view.size < key->size ? view.size : key->size;
        if (size == 0 || view.data == NULL || key->data == NULL) {
            return false;
        }
        int cmp = memcmp(view.data, key->data, size);
        return eng_op_holds(op, (cmp > 0) - (cmp < 0));
    }
    default: {
        int32_t a = (int32_t)cell->value, b = (int32_t)key->value;
        return eng_op_holds(op, (a > b) - (a < b));
    }
    }
}

int32_t nmo_engine_array_find_row_op(const nmo_engine_t *engine, nmo_object_id_t array_id,
                                     int32_t column, int32_t op, const nmo_engine_cell_t *key,
                                     int32_t start)
{
    const eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL || key == NULL || column < 0 || (uint32_t)column >= array->column_count ||
        start < 0) {
        return -1;
    }
    for (size_t r = (size_t)start; r < array->row_count; r++) {
        if (eng_cell_matches(engine, array->columns[column].type, eng_array_cell(array, r, column), op,
                             key)) {
            return (int32_t)r;
        }
    }
    return -1;
}

int32_t nmo_engine_array_count(const nmo_engine_t *engine, nmo_object_id_t array_id,
                               int32_t column, int32_t op, const nmo_engine_cell_t *key)
{
    const eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL || key == NULL || column < 0 || (uint32_t)column >= array->column_count) {
        return 0;
    }
    int32_t count = 0;
    for (size_t r = 0; r < array->row_count; r++) {
        count += eng_cell_matches(engine, array->columns[column].type, eng_array_cell(array, r, column), op,
                                  key);
    }
    return count;
}

bool nmo_engine_array_test_row(const nmo_engine_t *engine, nmo_object_id_t array_id, int32_t row,
                               int32_t column, int32_t op, const nmo_engine_cell_t *key)
{
    const eng_array_t *array = NULL;
    const eng_cell_t *cell = eng_lookup_cell(engine, array_id, row, column, &array);
    return cell != NULL && key != NULL &&
           eng_cell_matches(engine, array->columns[column].type, cell, op, key);
}

/* The sort functions of CKDataArray's columns (ArrayIntComp, ...), ascending. */
static int eng_cell_compare(const nmo_engine_t *engine, int32_t type, const eng_cell_t *a, const eng_cell_t *b)
{
    switch (type) {
    case CKARRAYTYPE_FLOAT: {
        float x, y;
        memcpy(&x, &a->value, sizeof(x));
        memcpy(&y, &b->value, sizeof(y));
        return (x > y) - (x < y);
    }
    case CKARRAYTYPE_STRING: {
        int cmp = strcmp(a->text != NULL ? a->text : "", b->text != NULL ? b->text : "");
        return (cmp > 0) - (cmp < 0);
    }
    case CKARRAYTYPE_PARAMETER: {
        eng_cell_t x = eng_cell_view(engine, a), y = eng_cell_view(engine, b);
        size_t size = x.size < y.size ? x.size : y.size;
        if (x.data == NULL || y.data == NULL || size == 0) {
            return (x.data != NULL) - (y.data != NULL);
        }
        int cmp = memcmp(x.data, y.data, size);
        return (cmp > 0) - (cmp < 0);
    }
    default: {
        int32_t x = (int32_t)a->value, y = (int32_t)b->value;
        return (x > y) - (x < y);
    }
    }
}

int32_t nmo_engine_array_highest_row(const nmo_engine_t *engine, nmo_object_id_t array_id,
                                     int32_t column)
{
    const eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL || column < 0 || (uint32_t)column >= array->column_count ||
        array->row_count == 0) {
        return -1;
    }
    if (array->sorted && array->sort_column == column) {
        return (int32_t)array->row_count - 1; /* GetHighest trusts the sort */
    }
    int32_t type = array->columns[column].type;
    size_t highest = 0;
    for (size_t r = 1; r < array->row_count; r++) {
        if (eng_cell_compare(engine, type, eng_array_cell(array, r, column),
                             eng_array_cell(array, highest, column)) > 0) {
            highest = r;
        }
    }
    return (int32_t)highest;
}

void nmo_engine_array_sort(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t column,
                           bool ascending)
{
    eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL || column < 0 || (uint32_t)column >= array->column_count ||
        (array->sorted && array->sort_column == column && ascending)) {
        return;
    }
    /* Insertion sort of whole rows: stable, where CK's qsort leaves equal rows in any order */
    int32_t type = array->columns[column].type;
    size_t width = array->column_count;
    eng_cell_t *moving = width > 0 ? (eng_cell_t *)malloc(width * sizeof(eng_cell_t)) : NULL;
    if (moving == NULL) {
        return;
    }
    for (size_t r = 1; r < array->row_count; r++) {
        memcpy(moving, eng_array_cell(array, r, 0), width * sizeof(eng_cell_t));
        size_t at = r;
        while (at > 0) {
            int cmp = eng_cell_compare(engine, type, &moving[column], eng_array_cell(array, at - 1u, column));
            if ((ascending ? cmp : -cmp) >= 0) {
                break;
            }
            memcpy(eng_array_cell(array, at, 0), eng_array_cell(array, at - 1u, 0),
                   width * sizeof(eng_cell_t));
            at--;
        }
        memcpy(eng_array_cell(array, at, 0), moving, width * sizeof(eng_cell_t));
    }
    free(moving);
    array->sorted = ascending;
    array->sort_column = column;
}

int32_t nmo_engine_array_find_row(const nmo_engine_t *engine, nmo_object_id_t array_id,
                                  int32_t column, const nmo_engine_cell_t *key, int32_t start)
{
    return nmo_engine_array_find_row_op(engine, array_id, column, 1 /* CKEQUAL */, key, start);
}

nmo_status_t nmo_engine_array_remove_row(nmo_engine_t *engine, nmo_object_id_t array_id,
                                         int32_t row)
{
    eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (row < 0 || (size_t)row >= array->row_count) {
        return NMO_ERR_OUT_OF_BOUNDS;
    }
    if (!reserve_array_retirements(engine, array, row, -1)) return NMO_ERR_NOMEM;
    for (uint32_t c = 0; c < array->column_count; c++) {
        eng_cell_retire(engine, &array->columns[c], eng_array_cell(array, (size_t)row, c));
    }
    if (array->column_count > 0) {
        memmove(eng_array_cell(array, (size_t)row, 0), eng_array_cell(array, (size_t)row + 1u, 0),
                (array->row_count - (size_t)row - 1u) * array->column_count * sizeof(eng_cell_t));
    }
    array->row_count--;
    return NMO_OK;
}

nmo_status_t nmo_engine_array_clear(nmo_engine_t *engine, nmo_object_id_t array_id)
{
    eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (!reserve_array_retirements(engine, array, -1, -1)) return NMO_ERR_NOMEM;
    size_t count = array->row_count * array->column_count;
    array->row_count = 0;
    for (size_t c = 0; c < count; c++) {
        eng_cell_retire(engine, &array->columns[c % array->column_count], &array->cells[c]);
    }
    return NMO_OK;
}

nmo_status_t nmo_engine_array_swap_rows(nmo_engine_t *engine, nmo_object_id_t array_id,
                                        int32_t a, int32_t b)
{
    eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (a < 0 || b < 0 || (size_t)a >= array->row_count || (size_t)b >= array->row_count) {
        return NMO_ERR_OUT_OF_BOUNDS;
    }
    for (uint32_t c = 0; a != b && c < array->column_count; c++) {
        eng_cell_t cell = *eng_array_cell(array, (size_t)a, c);
        *eng_array_cell(array, (size_t)a, c) = *eng_array_cell(array, (size_t)b, c);
        *eng_array_cell(array, (size_t)b, c) = cell;
    }
    return NMO_OK;
}

uint32_t nmo_engine_array_sum(const nmo_engine_t *engine, nmo_object_id_t array_id,
                              int32_t column)
{
    const eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL || column < 0 || (uint32_t)column >= array->column_count) {
        return 0u;
    }
    int32_t type = array->columns[column].type;
    if (type == CKARRAYTYPE_INT) {
        uint32_t sum = 0u;
        for (size_t r = 0; r < array->row_count; r++) {
            sum += eng_array_cell(array, r, (size_t)column)->value;
        }
        return sum;
    }
    if (type != CKARRAYTYPE_FLOAT) {
        return 0u;
    }
    float sum = 0.0f;
    for (size_t r = 0; r < array->row_count; r++) {
        float value;
        memcpy(&value, &eng_array_cell(array, r, (size_t)column)->value, sizeof(value));
        sum += value;
    }
    uint32_t bits;
    memcpy(&bits, &sum, sizeof(bits));
    return bits;
}

/* CKDataArray::GetLowest: the row of the lowest cell of a column; -1 for none */
int32_t eng_array_lowest_row(const nmo_engine_t *engine, nmo_object_id_t array_id, int32_t column)
{
    const eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL || column < 0 || (uint32_t)column >= array->column_count ||
        array->row_count == 0) {
        return -1;
    }
    if (array->sorted && array->sort_column == column) {
        return 0; /* GetLowest trusts the sort */
    }
    int32_t type = array->columns[column].type;
    size_t lowest = 0;
    for (size_t r = 1; r < array->row_count; r++) {
        if (eng_cell_compare(engine, type, eng_array_cell(array, r, column),
                             eng_array_cell(array, lowest, column)) < 0) {
            lowest = r;
        }
    }
    return (int32_t)lowest;
}

/*
 * CKDataArray::GetNearest: the row whose cell is nearest `key` (the smallest
 * difference of an integer or a float, the best match score of a string). It
 * gives row 0 for another column type, as CK sets the row before it gives up.
 */
int32_t eng_array_nearest_row(const nmo_engine_t *engine, nmo_object_id_t array_id,
                              int32_t column, const nmo_engine_cell_t *key)
{
    const eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL || key == NULL || column < 0 || (uint32_t)column >= array->column_count ||
        array->row_count == 0) {
        return -1;
    }
    int32_t row = 0;
    switch (array->columns[column].type) {
    case CKARRAYTYPE_INT: {
        int32_t target = (int32_t)key->value, best = 100000000;
        for (size_t r = 0; r < array->row_count; r++) {
            int32_t diff = abs(target - (int32_t)eng_array_cell(array, r, column)->value);
            if (diff < best) {
                best = diff;
                row = (int32_t)r;
            }
        }
        break;
    }
    case CKARRAYTYPE_FLOAT: {
        float target, best = 100000000.0f;
        memcpy(&target, &key->value, sizeof(target));
        for (size_t r = 0; r < array->row_count; r++) {
            float value;
            memcpy(&value, &eng_array_cell(array, r, column)->value, sizeof(value));
            float diff = fabsf(target - value);
            if (diff < best) {
                best = diff;
                row = (int32_t)r;
            }
        }
        break;
    }
    case CKARRAYTYPE_STRING: {
        const char *target = key->text != NULL ? key->text : "";
        int best = 100000000;
        for (size_t r = 0; r < array->row_count; r++) {
            const char *text = eng_array_cell(array, r, column)->text;
            int score = 0;
            if (text != NULL) {
                const char *t = target, *c = text;
                while (*t && *c) {
                    if (*t != *c) {
                        score += abs(*t - *c);
                        break;
                    }
                    score -= 100;
                    t++;
                    c++;
                }
                score += abs((int)strlen(t) - (int)strlen(c)) * 100;
            }
            if (score < best) {
                best = score;
                row = (int32_t)r;
            }
        }
        break;
    }
    default:
        break;
    }
    return row;
}

/* CK_BINARYOPERATOR on two integers or two floats; a division by zero gives 0 */
static uint32_t eng_binary_op(int32_t type, int32_t op, uint32_t a, uint32_t b)
{
    if (type == CKARRAYTYPE_FLOAT) {
        float x, y, r = 0.0f;
        memcpy(&x, &a, sizeof(x));
        memcpy(&y, &b, sizeof(y));
        switch (op) {
        case 1: r = x + y; break; /* CKADD */
        case 2: r = x - y; break; /* CKSUB */
        case 3: r = x * y; break; /* CKMUL */
        case 4: r = y != 0.0f ? x / y : 0.0f; break; /* CKDIV */
        default: break;
        }
        uint32_t bits;
        memcpy(&bits, &r, sizeof(bits));
        return bits;
    }
    int32_t x = (int32_t)a, y = (int32_t)b, r = 0;
    switch (op) {
    case 1: r = (int32_t)((uint32_t)x + (uint32_t)y); break;
    case 2: r = (int32_t)((uint32_t)x - (uint32_t)y); break;
    case 3: r = (int32_t)((uint32_t)x * (uint32_t)y); break;
    case 4: r = y != 0 && !(x == INT32_MIN && y == -1) ? x / y : 0; break;
    default: break;
    }
    return (uint32_t)r;
}

/* CKDataArray::ColumnsOperate: column `cr` = `c1` op `c2`, all three of one number type */
void eng_array_columns_operate(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t c1,
                               int32_t op, int32_t c2, int32_t cr)
{
    eng_array_t *array = eng_find_array(engine, array_id);
    int32_t n = array != NULL ? (int32_t)array->column_count : 0;
    if (array == NULL || c1 < 0 || c1 >= n || c2 < 0 || c2 >= n || cr < 0 || cr >= n) {
        return;
    }
    int32_t type = array->columns[c1].type;
    if (type != array->columns[c2].type || type != array->columns[cr].type) {
        return;
    }
    if (type != CKARRAYTYPE_FLOAT) {
        type = CKARRAYTYPE_INT; /* CK operates any other type as integers */
    }
    for (size_t r = 0; r < array->row_count; r++) {
        uint32_t result = eng_binary_op(type, op, eng_array_cell(array, r, c1)->value,
                                        eng_array_cell(array, r, c2)->value);
        eng_array_cell(array, r, cr)->value = result;
    }
}

/* CKDataArray::ColumnTransform: each cell of a number column op `value` */
void eng_array_column_transform(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t column,
                                int32_t op, uint32_t value)
{
    eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL || column < 0 || (uint32_t)column >= array->column_count) {
        return;
    }
    int32_t type = array->columns[column].type;
    if (type != CKARRAYTYPE_INT && type != CKARRAYTYPE_FLOAT) {
        return;
    }
    if (op < 1 || op > 4) return;
    if (op == 4 && (type == CKARRAYTYPE_FLOAT ? (value & UINT32_C(0x7fffffff)) == 0 : value == 0)) {
        return; /* CKDataArray::ColumnTransform leaves each cell unchanged on division by zero. */
    }
    for (size_t r = 0; r < array->row_count; r++) {
        eng_cell_t *cell = eng_array_cell(array, r, column);
        cell->value = eng_binary_op(type, op, cell->value, value);
    }
}

/* CKDataArray::Product of an integer or float column (its bits); 0 for another */
uint32_t eng_array_product(const nmo_engine_t *engine, nmo_object_id_t array_id, int32_t column)
{
    const eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL || column < 0 || (uint32_t)column >= array->column_count) {
        return 0u;
    }
    int32_t type = array->columns[column].type;
    if (type == CKARRAYTYPE_INT) {
        uint32_t product = 1u;
        for (size_t r = 0; r < array->row_count; r++) {
            product *= eng_array_cell(array, r, (size_t)column)->value;
        }
        return product;
    }
    if (type != CKARRAYTYPE_FLOAT) {
        return 0u;
    }
    float product = 1.0f;
    for (size_t r = 0; r < array->row_count; r++) {
        float value;
        memcpy(&value, &eng_array_cell(array, r, (size_t)column)->value, sizeof(value));
        product *= value;
    }
    uint32_t bits;
    memcpy(&bits, &product, sizeof(bits));
    return bits;
}

/* CKDataArray::Unique: sorted on the column, rows equal to the one before go */
void eng_array_unique(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t column)
{
    eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL || column < 0 || (uint32_t)column >= array->column_count) {
        return;
    }
    nmo_engine_array_sort(engine, array_id, column, true);
    int32_t type = array->columns[column].type;
    for (size_t r = array->row_count; r-- > 1;) {
        if (eng_cell_compare(engine, type, eng_array_cell(array, r, column),
                             eng_array_cell(array, r - 1u, column)) == 0) {
            nmo_engine_array_remove_row(engine, array_id, (int32_t)r);
        }
    }
}

/* XArray::Move of `count` items of `width` bytes: item `from` goes before item `to` (count: the end) */
static void eng_move_item(uint8_t *items, size_t width, size_t count, size_t from, size_t to)
{
    size_t insert = to;
    if (from < to) {
        --insert;
    }
    uint8_t *moving = (uint8_t *)malloc(width);
    if (moving == NULL) {
        return;
    }
    memcpy(moving, items + from * width, width);
    memmove(items + from * width, items + (from + 1u) * width, (count - from - 1u) * width);
    memmove(items + (insert + 1u) * width, items + insert * width, (count - 1u - insert) * width);
    memcpy(items + insert * width, moving, width);
    free(moving);
}

/* CKDataArray::MoveRow: row `from` goes before row `to`, or last for -1 */
void eng_array_move_row(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t from, int32_t to)
{
    eng_array_t *array = eng_find_array(engine, array_id);
    int32_t rows = array != NULL ? (int32_t)array->row_count : 0;
    if (array == NULL || from < 0 || from >= rows || to < -1 || to >= rows || from == to ||
        array->column_count == 0) {
        return;
    }
    eng_move_item((uint8_t *)array->cells, array->column_count * sizeof(eng_cell_t),
                  (size_t)rows, (size_t)from, to < 0 ? (size_t)rows : (size_t)to);
}

/* CKDataArray::MoveColumn: column `from` goes before column `to`, or last for -1 */
void eng_array_move_column(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t from,
                           int32_t to)
{
    eng_array_t *array = eng_find_array(engine, array_id);
    int32_t columns = array != NULL ? (int32_t)array->column_count : 0;
    if (array == NULL || from < 0 || from >= columns || to < -1 || to >= columns || from == to) {
        return;
    }
    size_t dest = to < 0 ? (size_t)columns : (size_t)to;
    eng_move_item((uint8_t *)array->columns, sizeof(eng_column_t), (size_t)columns, (size_t)from,
                  dest);
    for (size_t r = 0; r < array->row_count; r++) {
        eng_move_item((uint8_t *)eng_array_cell(array, r, 0), sizeof(eng_cell_t),
                      (size_t)columns, (size_t)from, dest);
    }
    /* CK keeps the key column's index, whichever column is there now */
}

/* CKDataArray::Reverse: the rows in the opposite order */
void eng_array_reverse(nmo_engine_t *engine, nmo_object_id_t array_id)
{
    eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL) {
        return;
    }
    for (int32_t a = 0, b = (int32_t)array->row_count - 1; a < b; a++, b--) {
        nmo_engine_array_swap_rows(engine, array_id, a, b);
    }
}

/* A parameter cell as a plain parameter of the column's type (owning a copy of the cell's bytes) */
static bool eng_cell_param(const nmo_engine_t *engine, const eng_cell_t *cell, eng_param_t *out)
{
    eng_cell_t view = eng_cell_view(engine, cell);
    memset(out, 0, sizeof(*out));
    out->data_allocator = engine->region_storage;
    out->kind = ENG_PARAM_PLAIN;
    out->type = view.param_type;
    out->type_desc = nmo_type_registry_find_by_guid(engine->types, view.param_type);
    out->source = -1;
    out->operation = -1;
    if (out->type_desc == NULL) {
        return false;
    }
    if (view.size > 0) {
        out->data = eng_storage_calloc(out->data_allocator, 1, view.size);
        if (out->data == NULL) {
            return false;
        }
        memcpy(out->data, view.data, view.size);
        out->size = view.size;
    }
    return true;
}

size_t nmo_engine_array_cell_text(nmo_engine_t *engine, nmo_object_id_t id,
                                  int32_t row, int32_t column, char *buffer, size_t size)
{
    const eng_array_t *array = NULL;
    const eng_cell_t *cell = eng_lookup_cell(engine, id, row, column, &array);
    if (cell == NULL) return 0;
    char number[64];
    const char *text = NULL;
    char *owned = NULL;
    bool shortcut = false;
    switch (array->columns[column].type) {
    case CKARRAYTYPE_INT:
        snprintf(number, sizeof(number), "%d", (int32_t)cell->value);
        text = number;
        break;
    case CKARRAYTYPE_FLOAT: {
        float value;
        memcpy(&value, &cell->value, sizeof(value));
        snprintf(number, sizeof(number), "%.4f", (double)value);
        text = number;
        break;
    }
    case CKARRAYTYPE_STRING:
        text = cell->text;
        break;
    case CKARRAYTYPE_OBJECT:
        text = nmo_engine_object_name(engine, cell->value);
        break;
    case CKARRAYTYPE_PARAMETER: {
        const eng_param_t *param = eng_live_value_parameter(engine, cell->parameter);
        if (cell->parameter != 0 && param == NULL) {
            text = "Error : Parameter Deleted";
        } else {
            eng_param_t inline_value = {.type = cell->param_type, .data = cell->data, .size = cell->size};
            owned = eng_param_text(engine, param != NULL ? param : &inline_value);
            const bool external = param != NULL && !cell->owns_parameter;
            shortcut = external && owned != NULL;
            text = owned != NULL ? owned : external ? "(N/A)" : "";
        }
        break;
    }
    default:
        break;
    }
    size_t required = text != NULL ? strlen(text) + (shortcut ? 3u : 1u) : 0;
    if (text != NULL && buffer != NULL && size != 0)
        snprintf(buffer, size, shortcut ? "(%s)" : "%s", text);
    free(owned);
    return required;
}

static void set_parameter_cell_text(nmo_engine_t *engine, eng_cell_t *cell, const char *text)
{
    if (cell->parameter != 0) {
        eng_param_t *param = eng_live_value_parameter(engine, cell->parameter);
        if (param != NULL) eng_param_set_text(engine, param, text);
        return;
    }
    eng_param_t param;
    if (eng_cell_param(engine, cell, &param) && eng_param_set_text(engine, &param, text) == NMO_OK) {
        eng_storage_free(engine->region_storage, cell->data);
        cell->data = param.data;
        cell->size = param.size;
        return;
    }
    eng_param_release_data(&param);
}

bool nmo_engine_array_set_cell_text(nmo_engine_t *engine, nmo_object_id_t id,
                                    int32_t row, int32_t column, const char *text)
{
    if (text == NULL) return false;
    const eng_array_t *array = NULL;
    eng_cell_t *cell = eng_lookup_cell(engine, id, row, column, &array);
    if (cell == NULL) return false;
    nmo_engine_cell_t value = {.type = array->columns[column].type, .text = text};
    switch (value.type) {
    case CKARRAYTYPE_INT:
        value.value = (uint32_t)strtol(text, NULL, 10);
        break;
    case CKARRAYTYPE_FLOAT: {
        float number = (float)strtod(text, NULL);
        memcpy(&value.value, &number, sizeof(number));
        break;
    }
    case CKARRAYTYPE_STRING:
        break;
    case CKARRAYTYPE_OBJECT:
        cell->value = eng_object_named(engine, text, NMO_CID_OBJECT);
        return false;
    case CKARRAYTYPE_PARAMETER:
        set_parameter_cell_text(engine, cell, text);
        return false;
    default:
        return false;
    }
    if (column == array->key_column) {
        int32_t duplicate = nmo_engine_array_find_row(engine, id, column, &value, 0);
        if (duplicate == row)
            duplicate = nmo_engine_array_find_row(engine, id, column, &value, row + 1);
        if (duplicate >= 0) return false;
    }
    return eng_array_store_cell(engine, id, row, column, &value, false) == NMO_OK;
}

/*
 * CKDataArray::LoadElements of a file's bytes: a row per line (empty lines
 * skipped, a line's first 2047 bytes, a '\r' before its '\n' dropped), its
 * tab-separated values into the columns from `column` on, appended as new
 * rows or over the rows from the first.
 */
void eng_array_load_elements(nmo_engine_t *engine, nmo_object_id_t array_id, const char *text,
                             size_t size, bool append, int32_t column)
{
    eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL || text == NULL) {
        return;
    }
    char line[2048];
    size_t offset = 0;
    int32_t row_index = 0;
    while (offset < size) {
        size_t length = 0;
        while (offset + length < size && text[offset + length] != '\n') {
            ++length;
        }
        size_t copy = length < sizeof(line) - 1u ? length : sizeof(line) - 1u;
        memcpy(line, text + offset, copy);
        if (offset + length < size && copy > 0 && line[copy - 1u] == '\r') {
            line[copy - 1u] = '\0';
        } else {
            line[copy] = '\0';
        }
        offset += length + 1u;
        if (line[0] == '\0') {
            continue;
        }
        int32_t row;
        if (append) {
            if (nmo_engine_array_insert_row(engine, array_id, -1, &row) != NMO_OK) {
                return;
            }
            array = eng_find_array(engine, array_id);
        } else {
            row = row_index++;
            if ((size_t)row >= array->row_count) {
                return;
            }
        }
        char *token = line;
        for (int32_t c = column; token != NULL && *token != '\0'; c++) {
            char *tab = strchr(token, '\t');
            if (tab != NULL) {
                *tab = '\0';
            }
            if (c < 0 || (uint32_t)c >= array->column_count) {
                break;
            }
            eng_cell_t *cell = eng_array_cell(array, (size_t)row, (size_t)c);
            switch (array->columns[c].type) {
            case CKARRAYTYPE_INT:
                cell->value = (uint32_t)atoi(token);
                break;
            case CKARRAYTYPE_FLOAT: {
                float value = (float)atof(token);
                memcpy(&cell->value, &value, sizeof(value));
                break;
            }
            case CKARRAYTYPE_STRING: {
                char *copy_text = eng_storage_strdup(engine->region_storage, token);
                if (copy_text != NULL) {
                    eng_storage_free(engine->region_storage, cell->text);
                    cell->text = copy_text;
                }
                break;
            }
            case CKARRAYTYPE_OBJECT:
                cell->value = (uint32_t)nmo_engine_object_named(engine, token, NMO_CID_OBJECT);
                break;
            case CKARRAYTYPE_PARAMETER: {
                if (cell->parameter != 0) {
                    eng_param_t *value = eng_live_value_parameter(engine, cell->parameter);
                    if (value != NULL) eng_param_set_text(engine, value, token);
                    break;
                }
                eng_param_t param;
                if (eng_cell_param(engine, cell, &param)) {
                    if (eng_param_set_text(engine, &param, token) == NMO_OK && param.size > 0) {
                        eng_storage_free(engine->region_storage, cell->data);
                        cell->data = param.data;
                        cell->size = param.size;
                        param.data = NULL;
                    }
                }
                eng_param_release_data(&param);
                break;
            }
            default:
                break;
            }
            token = tab != NULL ? tab + 1 : NULL;
        }
    }
}

/* Append `text` to a growing heap string; false out of memory */
static bool eng_text_append(char **buffer, size_t *length, size_t *capacity, const char *text)
{
    size_t add = strlen(text);
    if (!eng_vec_reserve((void **)buffer, capacity, *length + add + 1u, 1u)) {
        return false;
    }
    memcpy(*buffer + *length, text, add + 1u);
    *length += add;
    return true;
}

/* A formatted number as an exact-size heap string */
static char *eng_number_text(bool real, uint32_t value)
{
    float f;
    memcpy(&f, &value, sizeof(f));
    int needed = real ? snprintf(NULL, 0, "%g", (double)f) : snprintf(NULL, 0, "%d", (int32_t)value);
    char *text = needed >= 0 ? (char *)malloc((size_t)needed + 1u) : NULL;
    if (text != NULL) {
        if (real) {
            snprintf(text, (size_t)needed + 1u, "%g", (double)f);
        } else {
            snprintf(text, (size_t)needed + 1u, "%d", (int32_t)value);
        }
    }
    return text;
}

/*
 * CKDataArray::WriteElements as text: each row's `number` columns from
 * `column` on, tab-separated (a tab even before a column it lacks), then a
 * newline. A new heap string, its length in `out_size`; NULL out of memory.
 */
char *eng_array_write_elements(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t column,
                               int32_t number, size_t *out_size)
{
    eng_array_t *array = eng_find_array(engine, array_id);
    char *buffer = NULL;
    size_t length = 0, capacity = 0;
    if (!eng_text_append(&buffer, &length, &capacity, "")) {
        return NULL;
    }
    for (size_t r = 0; array != NULL && r < array->row_count; r++) {
        for (int32_t c = column; c < column + number; c++) {
            if (c > column && !eng_text_append(&buffer, &length, &capacity, "\t")) {
                goto fail;
            }
            if (c < 0 || (uint32_t)c >= array->column_count) {
                continue;
            }
            const eng_cell_t *cell = eng_array_cell(array, r, (size_t)c);
            char *owned = NULL;
            const char *text = NULL;
            switch (array->columns[c].type) {
            case CKARRAYTYPE_INT:
            case CKARRAYTYPE_FLOAT:
                owned = eng_number_text(array->columns[c].type == CKARRAYTYPE_FLOAT, cell->value);
                if (owned == NULL) {
                    goto fail;
                }
                break;
            case CKARRAYTYPE_STRING:
                text = cell->text;
                break;
            case CKARRAYTYPE_OBJECT:
                text = cell->value != 0 ? nmo_engine_object_name(engine, (nmo_object_id_t)cell->value) : NULL;
                break;
            case CKARRAYTYPE_PARAMETER: {
                eng_param_t param;
                if (eng_cell_param(engine, cell, &param)) {
                    owned = eng_param_text(engine, &param);
                }
                eng_param_release_data(&param);
                break;
            }
            default:
                break;
            }
            bool ok = eng_text_append(&buffer, &length, &capacity,
                                      owned != NULL ? owned : text != NULL ? text : "");
            free(owned);
            if (!ok) {
                goto fail;
            }
        }
        if (!eng_text_append(&buffer, &length, &capacity, "\n")) {
            goto fail;
        }
    }
    *out_size = length;
    return buffer;
fail:
    free(buffer);
    return NULL;
}

/* The cells laid out again for `columns` columns; `map[c]` is the old column of new column c, or -1. */
static bool eng_array_relayout(nmo_engine_t *engine, eng_array_t *array, eng_column_t *columns,
                               uint32_t column_count, const int32_t *map, int32_t removed)
{
    if (removed >= 0 && !reserve_array_retirements(engine, array, -1, removed)) return false;
    size_t rows = array->row_count > array->row_capacity ? array->row_count : array->row_capacity;
    eng_cell_t *cells = NULL;
    if (column_count > 0 && rows > 0) {
        if (rows > SIZE_MAX / column_count) return false;
        cells = eng_storage_calloc(array->storage, rows * column_count, sizeof(*cells));
        if (cells == NULL) {
            return false;
        }
    }
    for (size_t r = 0; r < array->row_count; r++) {
        for (uint32_t c = 0; c < column_count; c++) {
            eng_cell_t *cell = &cells[r * column_count + c];
            if (map[c] >= 0) {
                *cell = *eng_array_cell(array, r, (size_t)map[c]);
            } else if (!eng_cell_init(engine, &columns[c], cell)) {
                for (size_t k = 0; k < r * column_count + c; k++) {
                    if (map[k % column_count] < 0) {
                        eng_cell_clear(array->storage, &cells[k]);
                    }
                }
                eng_storage_free(array->storage, cells);
                return false;
            }
        }
    }
    if (removed >= 0) {
        const eng_column_t *column = &array->columns[removed];
        for (size_t r = 0; r < array->row_count; r++) {
            eng_cell_retire(engine, column, eng_array_cell(array, r, (size_t)removed));
        }
    }
    eng_storage_free(array->storage, array->cells);
    eng_storage_free(array->storage, array->columns);
    array->cells = cells;
    array->columns = columns;
    array->column_count = column_count;
    array->row_capacity = cells != NULL ? rows : 0u;
    return true;
}

nmo_status_t nmo_engine_array_insert_column(nmo_engine_t *engine, nmo_object_id_t array_id,
                                            int32_t column, int32_t type, nmo_guid_t param_type)
{
    eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    /* CKDataArray::InsertColumn: -1 appends; past the last column, nothing */
    if (column >= (int32_t)array->column_count || column < -1) {
        return NMO_ERR_OUT_OF_BOUNDS;
    }
    uint32_t count = array->column_count + 1u;
    uint32_t at = column < 0 ? array->column_count : (uint32_t)column;
    eng_column_t *columns = eng_storage_calloc(array->storage, count, sizeof(eng_column_t));
    int32_t *map = (int32_t *)malloc(count * sizeof(int32_t));
    if (columns == NULL || map == NULL) {
        eng_storage_free(array->storage, columns);
        free(map);
        return NMO_ERR_NOMEM;
    }
    for (uint32_t c = 0; c < count; c++) {
        if (c == at) {
            columns[c].type = type;
            columns[c].param_type = type == CKARRAYTYPE_PARAMETER ? param_type : NMO_GUID(0u, 0u);
            map[c] = -1;
        } else {
            uint32_t old = c < at ? c : c - 1u;
            columns[c] = array->columns[old];
            map[c] = (int32_t)old;
        }
    }
    bool ok = eng_array_relayout(engine, array, columns, count, map, -1);
    free(map);
    if (!ok) {
        eng_storage_free(array->storage, columns);
        return NMO_ERR_NOMEM;
    }
    return NMO_OK;
}

typedef struct column_cell_change {
    eng_cell_t next, old;
    bool replace_value;
} column_cell_change_t;

static void discard_shortcut_object(nmo_engine_t *engine, nmo_object_id_t id);

static int32_t truncate_float_cell(uint32_t bits)
{
    float number;
    memcpy(&number, &bits, sizeof(number));
    return number >= -2147483648.0f && number < 2147483648.0f ? (int32_t)number : 0;
}

static bool has_value_destructor(const nmo_engine_t *engine, nmo_guid_t type)
{
    for (size_t i = 0; i < engine->param_delete_hooks.count; ++i) {
        const nmo_engine_param_delete_hooks_t *hooks = &engine->param_delete_hooks.data[i];
        if (nmo_guid_equals(hooks->type, type)) return hooks->delete_value != NULL;
    }
    return false;
}

/* Build a replacement value without changing the live column or parameter. */
static nmo_status_t convert_to_parameter(nmo_engine_t *engine, const eng_cell_t *old,
    int32_t old_type, const nmo_type_descriptor_t *type, column_cell_change_t *change)
{
    eng_cell_t *next = &change->next;
    /* CKParameter::SetGUID ignores unknown types. Creating a parameter with
     * an unknown type still returns an owned, typeless CKParameterOut. */
    if (type == NULL) {
        if (old_type == CKARRAYTYPE_PARAMETER) *next = *old;
        return NMO_OK;
    }
    if (old_type == CKARRAYTYPE_PARAMETER) {
        const eng_param_t *parameter = eng_live_value_parameter(engine, old->parameter);
        if (old->parameter != 0 && parameter == NULL) {
            *next = *old;
            return NMO_OK;
        }
        eng_cell_t view = eng_cell_view(engine, old);
        const nmo_type_descriptor_t *previous =
            nmo_type_registry_find_by_guid(engine->types, view.param_type);
        bool preserve = previous == type ||
            (previous != NULL && !has_value_destructor(engine, view.param_type) &&
             nmo_type_guids_compatible(engine->types, view.param_type, type->guid) &&
             (previous->object_class_id == 0 || eng_is_child_class(engine,
                 previous->object_class_id, type->object_class_id)));
        if (!preserve && has_value_destructor(engine, view.param_type)) return NMO_ERR_NOT_SUPPORTED;
        *next = *old;
        next->param_type = type->guid;
        if (preserve) return NMO_OK;
        next->data = NULL;
        next->size = (uint32_t)type->size;
        change->replace_value = true;
        if (next->size != 0 && (next->data = eng_storage_calloc(engine->region_storage, 1, next->size)) == NULL) return NMO_ERR_NOMEM;
        return NMO_OK;
    }

    eng_param_t value = {.data_allocator = engine->region_storage, .kind = ENG_PARAM_PLAIN, .type = type->guid, .type_desc = type,
                         .source = -1, .owner_node = -1, .operation = -1};
    if (!eng_param_resize(&value, type->size)) return NMO_ERR_NOMEM;
    nmo_status_t status = NMO_OK;
    if (old_type == CKARRAYTYPE_STRING && old->text != NULL) {
        status = eng_param_set_text(engine, &value, old->text);
        if (status == NMO_ERR_NOT_SUPPORTED) status = NMO_OK;
    } else if ((old_type == CKARRAYTYPE_INT && nmo_guid_equals(type->guid, CKPGUID_INT)) ||
               (old_type == CKARRAYTYPE_FLOAT && nmo_guid_equals(type->guid, CKPGUID_FLOAT)) ||
               (old_type == CKARRAYTYPE_OBJECT && type->object_class_id != 0)) {
        status = eng_param_write(engine, &value, &old->value, sizeof(old->value));
    }
    next->data = value.data;
    next->size = value.size;
    next->param_type = type->guid;
    return status;
}

static nmo_status_t convert_to_column_value(nmo_engine_t *engine, const eng_cell_t *old,
    int32_t old_type, int32_t type, eng_cell_t *next)
{
    if (old_type == CKARRAYTYPE_PARAMETER) {
        eng_param_t *param = eng_live_value_parameter(engine, old->parameter);
        eng_cell_t view = eng_cell_view(engine, old);
        const nmo_type_descriptor_t *desc = nmo_type_registry_find_by_guid(engine->types, view.param_type);
        bool read = (type == CKARRAYTYPE_INT && nmo_guid_equals(view.param_type, CKPGUID_INT)) ||
                    (type == CKARRAYTYPE_FLOAT && nmo_guid_equals(view.param_type, CKPGUID_FLOAT)) ||
                    (type == CKARRAYTYPE_OBJECT && desc != NULL && desc->object_class_id != 0);
        if (read) {
            eng_param_update(engine, param);
            if (engine->failed) return NMO_ERR_VALIDATION_FAILED;
            if (old->parameter != 0) {
                param = eng_live_value_parameter(engine, old->parameter);
                view.data = param != NULL ? param->data : NULL;
                view.size = param != NULL ? param->size : 0;
            }
            if (view.size >= sizeof(next->value))
                memcpy(&next->value, view.data, sizeof(next->value));
        } else if (type == CKARRAYTYPE_STRING) {
            if (nmo_guid_equals(view.param_type, CKPGUID_STRING) && view.size != 0) {
                const char *s = (const char *)view.data;
                const char *end = memchr(s, '\0', view.size);
                next->text = eng_storage_text(engine->region_storage, s, end != NULL ? (size_t)(end - s) : view.size);
            } else {
                next->text = eng_storage_strdup(engine->region_storage, "");
            }
            if (next->text == NULL) return NMO_ERR_NOMEM;
        }
        return NMO_OK;
    }
    if (type == CKARRAYTYPE_INT) {
        if (old_type == CKARRAYTYPE_FLOAT) next->value = (uint32_t)truncate_float_cell(old->value);
        else if (old_type == CKARRAYTYPE_STRING && old->text != NULL)
            next->value = (uint32_t)strtol(old->text, NULL, 10);
    } else if (type == CKARRAYTYPE_FLOAT) {
        float number = 0.0f;
        if (old_type == CKARRAYTYPE_INT) number = (float)(int32_t)old->value;
        else if (old_type == CKARRAYTYPE_STRING && old->text != NULL)
            number = (float)strtod(old->text, NULL);
        memcpy(&next->value, &number, sizeof(number));
    }
    return NMO_OK;
}

static void publish_column_parameter(nmo_engine_t *engine, column_cell_change_t *change,
                                     const nmo_type_descriptor_t *type, bool create)
{
    eng_cell_t *cell = &change->next;
    eng_param_t *param = eng_live_value_parameter(engine, cell->parameter);
    if (create) {
        nmo_object_t *object = eng_find_object(engine, cell->parameter);
        nmo_parameterout_state_t *state = nmo_object_get_state(object);
        state->base.type_guid = cell->param_type;
        eng_map_put(&engine->param_map, cell->parameter, (int32_t)engine->params.count);
        param = &engine->params.data[engine->params.count++];
        *param = (eng_param_t){.id = cell->parameter, .kind = ENG_PARAM_OUTPUT, .array_value = true,
                               .source = -1, .owner_node = -1, .operation = -1};
        cell->owns_parameter = true;
    }
    if (param != NULL && (create || (type != NULL && param->type_desc != type))) {
        if (create || change->replace_value) {
            eng_param_release_data(param);
            param->data_allocator = engine->region_storage;
            param->data = cell->data;
            param->size = cell->size;
            cell->data = NULL;
        }
        param->type = cell->param_type;
        param->type_desc = type;
    }
    if (cell->parameter != 0) {
        if (change->replace_value) eng_storage_free(engine->region_storage, cell->data); /* an already-converted shared parameter */
        cell->data = NULL;
        cell->size = 0;
    }
}

nmo_status_t nmo_engine_array_set_column_type(nmo_engine_t *engine, nmo_object_id_t id,
    int32_t column, int32_t type, nmo_guid_t parameter_type)
{
    eng_array_t *array = eng_find_array(engine, id);
    if (array == NULL || eng_find_object(engine, id) == NULL) return NMO_ERR_NOT_FOUND;
    if (column < 0 || (uint32_t)column >= array->column_count) return NMO_ERR_OUT_OF_BOUNDS;
    if (type < CKARRAYTYPE_INT || type > CKARRAYTYPE_PARAMETER) return NMO_ERR_INVALID_ARGUMENT;

    eng_column_t old_column = array->columns[column];
    if (old_column.type == type &&
        (type != CKARRAYTYPE_PARAMETER || nmo_guid_equals(old_column.param_type, parameter_type))) return NMO_OK;
    const nmo_type_descriptor_t *type_desc = NULL;
    if (type == CKARRAYTYPE_PARAMETER) {
        type_desc = nmo_type_registry_find_by_guid(engine->types, parameter_type);
        if (type_desc != NULL &&
            (type_desc->size > UINT32_MAX || has_value_destructor(engine, parameter_type)))
            return NMO_ERR_NOT_SUPPORTED;
    }

    size_t rows = array->row_count;
    uint32_t columns = array->column_count;
    const eng_cell_t *cells = array->cells;
    const bool create = type == CKARRAYTYPE_PARAMETER && old_column.type != CKARRAYTYPE_PARAMETER;
    nmo_allocator_t *allocator = engine->runtime_allocator;
    column_cell_change_t *changes = nmo_alloc_zeroed_array(allocator, rows, sizeof(*changes),
                                                            _Alignof(column_cell_change_t));
    if (rows != 0 && changes == NULL) return NMO_ERR_NOMEM;

    ++engine->callback_depth;
    nmo_status_t status = NMO_OK;
    for (size_t row = 0; row < rows; ++row) {
        eng_cell_t old = *eng_array_cell(array, row, (size_t)column);
        column_cell_change_t *change = &changes[row];
        status = type == CKARRAYTYPE_PARAMETER
            ? convert_to_parameter(engine, &old, old_column.type, type_desc, change)
            : convert_to_column_value(engine, &old, old_column.type, type, &change->next);
        if (status != NMO_OK) goto done;
        array = eng_find_array(engine, id);
        if (engine->shutdown_requested || array == NULL || array->cells != cells ||
            array->row_count != rows || array->column_count != columns ||
            array->columns[column].type != old_column.type ||
            !nmo_guid_equals(array->columns[column].param_type, old_column.param_type)) {
            status = NMO_ERR_INVALID_STATE;
            goto done;
        }
    }

    if (!reserve_array_retirements(engine, array, -1, column) ||
        (create && (engine->params.count > INT32_MAX || rows > INT32_MAX - engine->params.count ||
        !ENG_RUNTIME_RESERVE(engine, engine->params, engine->params.count + rows) ||
        !eng_map_reserve(&engine->param_map, rows)))) {
        status = NMO_ERR_NOMEM;
        goto done;
    }

    for (size_t row = 0; create && row < rows; ++row) {
        changes[row].next.parameter = eng_create_runtime_object(engine, NMO_CID_PARAMETEROUT, NULL);
        if (changes[row].next.parameter == 0) {
            status = NMO_ERR_NOMEM;
            goto done;
        }
    }
    array->columns[column].type = type;
    array->columns[column].param_type = type == CKARRAYTYPE_PARAMETER ? parameter_type : NMO_GUID_NULL;
    for (size_t row = 0; row < rows; ++row) {
        column_cell_change_t *change = &changes[row];
        eng_cell_t *cell = eng_array_cell(array, row, (size_t)column);
        change->old = *cell;
        if (type == CKARRAYTYPE_PARAMETER) publish_column_parameter(engine, change, type_desc, create);
        *cell = change->next;
    }
    for (size_t row = 0; row < rows; ++row) {
        column_cell_change_t *change = &changes[row];
        if (old_column.type != CKARRAYTYPE_PARAMETER || type != CKARRAYTYPE_PARAMETER ||
            (change->replace_value && change->old.parameter == 0))
            eng_cell_retire(engine, &old_column, &change->old);
    }

done:
    if (status != NMO_OK) {
        for (size_t row = 0; row < rows; ++row) {
            column_cell_change_t *change = &changes[row];
            if (old_column.type != CKARRAYTYPE_PARAMETER || type != CKARRAYTYPE_PARAMETER ||
                change->replace_value) {
                if (create && change->next.parameter != 0)
                    discard_shortcut_object(engine, change->next.parameter);
                eng_cell_clear(engine->region_storage, &change->next);
            }
        }
    }
    nmo_free(allocator, changes);
    --engine->callback_depth;
    eng_engine_finish_shutdown(engine);
    return status;
}

nmo_status_t nmo_engine_array_remove_column(nmo_engine_t *engine, nmo_object_id_t array_id,
                                            int32_t column)
{
    eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (column < 0 || (uint32_t)column >= array->column_count) {
        return NMO_ERR_OUT_OF_BOUNDS;
    }
    uint32_t count = array->column_count - 1u;
    eng_column_t *columns = count > 0 ? eng_storage_calloc(array->storage, count, sizeof(eng_column_t)) : NULL;
    int32_t *map = count > 0 ? (int32_t *)malloc(count * sizeof(int32_t)) : NULL;
    if (count > 0 && (columns == NULL || map == NULL)) {
        eng_storage_free(array->storage, columns);
        free(map);
        return NMO_ERR_NOMEM;
    }
    for (uint32_t c = 0; c < count; c++) {
        uint32_t old = c < (uint32_t)column ? c : c + 1u;
        columns[c] = array->columns[old];
        map[c] = (int32_t)old;
    }
    char *removed_name = array->columns[column].name;
    bool ok = eng_array_relayout(engine, array, columns, count, map, column);
    free(map);
    if (!ok) {
        eng_storage_free(array->storage, columns);
        return NMO_ERR_NOMEM;
    }
    eng_storage_free(array->storage, removed_name);
    if (array->sorted && array->sort_column == column) {
        array->sorted = false;
    } else if (array->sorted && array->sort_column > column) {
        array->sort_column--;
    }
    /* The key column follows its column; removing the key column leaves the index */
    if (array->key_column > column) {
        array->key_column--;
    }
    return NMO_OK;
}

/* ============================================================================
 * Groups
 * ============================================================================ */

/* A group the engine keeps: its objects by engine ID, from its load or creation on. */
static eng_group_t *eng_find_group(const nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t index = engine != NULL ? eng_map_get(&engine->group_map, id) : -1;
    return index >= 0 ? &engine->groups.data[index] : NULL;
}

static nmo_status_t eng_load_group(nmo_engine_t *engine, nmo_object_id_t id,
                                   const eng_module_t *module, const nmo_group_state_t *state)
{
    size_t count = state != NULL ? state->object_ids.count : 0u;
    nmo_object_id_t *objects =
        eng_storage_calloc(engine->region_storage, count > 0 ? count : 1u, sizeof(nmo_object_id_t));
    eng_group_t *group = NULL;
    if (objects == NULL || !ENG_RUNTIME_PUSH(engine, engine->groups, group)) {
        eng_storage_free(engine->region_storage, objects);
        return NMO_ERR_NOMEM;
    }
    group->id = id;
    group->objects = objects;
    group->count = 0;
    group->capacity = count > 0 ? count : 1u;
    for (size_t i = 0; i < count; i++) {
        nmo_object_id_t local = nmo_ref_runtime_id(&((const nmo_ref_t *)state->object_ids.data)[i]);
        if (local != 0) {
            objects[group->count++] = eng_module_id(module, local);
        }
    }
    if (!eng_map_put(&engine->group_map, id, (int32_t)(engine->groups.count - 1u))) {
        return NMO_ERR_NOMEM;
    }
    return NMO_OK;
}

nmo_status_t eng_load_groups(nmo_engine_t *engine, const eng_range_t *range)
{
    int32_t module = range->module;
    nmo_object_repository_t *repo = engine->modules.data[module].repo;
    size_t count = repo != NULL ? nmo_object_repository_get_count(repo) : 0u;
    for (size_t i = 0; i < count; i++) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        if (object == NULL || nmo_object_get_class_id(object) != NMO_CID_GROUP ||
            nmo_object_get_id(object) < range->first || nmo_object_get_id(object) > range->last) {
            continue;
        }
        const eng_module_t *owner = &engine->modules.data[module];
        nmo_status_t status =
            eng_load_group(engine, eng_module_id(owner, nmo_object_get_id(object)), owner,
                           (const nmo_group_state_t *)nmo_object_get_state(object));
        if (status != NMO_OK) {
            return status;
        }
    }
    return NMO_OK;
}

/* A new CKGroup: no objects. */
nmo_status_t eng_add_group(nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_load_group(engine, id, NULL, NULL);
}

static bool eng_group_push(nmo_engine_t *engine, eng_group_t *group, nmo_object_id_t object_id)
{
    for (size_t i = 0; i < group->count; i++) {
        if (group->objects[i] == object_id) {
            return false;
        }
    }
    if (!eng_storage_reserve(engine->region_storage, (void **)&group->objects, &group->capacity, group->count + 1u,
                         sizeof(nmo_object_id_t))) {
        return false;
    }
    group->objects[group->count++] = object_id;
    return true;
}

/* CKGroup::AddObject: a behavioral object other than the group, once. */
bool eng_group_add(nmo_engine_t *engine, nmo_object_id_t group_id, nmo_object_id_t object_id)
{
    eng_group_t *group = eng_find_group(engine, group_id);
    if (group == NULL || object_id == 0 || object_id == group_id) {
        return false;
    }
    nmo_object_t *object = eng_find_object(engine, object_id);
    if (object == NULL ||
        !nmo_type_registry_is_class_derived_from(engine->types,
                                                 (uint32_t)nmo_object_get_class_id(object),
                                                 NMO_CID_BEOBJECT)) {
        return false;
    }
    return eng_group_push(engine, group, object_id);
}

/*
 * CKBeObject::Copy with the groups dependency: the copy joins each group its
 * original is in.
 */
void eng_group_join(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy)
{
    for (size_t g = 0; g < engine->groups.count; g++) {
        eng_group_t *group = &engine->groups.data[g];
        for (size_t i = 0; i < group->count; i++) {
            if (group->objects[i] == original) {
                if (group->id != copy) {
                    eng_group_push(engine, group, copy);
                }
                break;
            }
        }
    }
}

/*
 * Deleting an object: groups drop it (CKGroup::CheckPreDeletion) and object
 * cells that held it hold none (CKDataArray::CheckPostDeletion).
 */
void eng_forget_object(nmo_engine_t *engine, nmo_object_id_t id)
{
    for (size_t g = 0; g < engine->groups.count; g++) {
        eng_group_t *group = &engine->groups.data[g];
        size_t kept = 0;
        for (size_t i = 0; i < group->count; i++) {
            if (group->objects[i] != id) {
                group->objects[kept++] = group->objects[i];
            }
        }
        group->count = kept;
    }
    for (size_t a = 0; a < engine->arrays.count; a++) {
        eng_array_t *array = &engine->arrays.data[a];
        for (uint32_t c = 0; c < array->column_count; c++) {
            if (array->columns[c].type != CKARRAYTYPE_OBJECT) {
                continue;
            }
            for (size_t r = 0; r < array->row_count; r++) {
                eng_cell_t *cell = eng_array_cell(array, r, c);
                if (cell->value == id) {
                    cell->value = 0;
                }
            }
        }
    }
}

/* DataArray parameter cells have the same post-deletion checks as CKParameterOut. */
void eng_prune_deleted_array_refs(nmo_engine_t *engine)
{
    for (size_t a = 0; a < engine->arrays.count; a++) {
        eng_array_t *array = &engine->arrays.data[a];
        if (eng_map_get(&engine->destroyed, array->id) >= 0) continue;
        for (uint32_t c = 0; c < array->column_count; c++) {
            const eng_column_t *column = &array->columns[c];
            if (column->type != CKARRAYTYPE_PARAMETER) continue;
            for (size_t r = 0; r < array->row_count; r++) {
                eng_cell_t *cell = eng_array_cell(array, r, c);
                if (cell->parameter != 0) continue;
                const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(engine->types, cell->param_type);
                eng_check_parameter_value(engine, 0, cell->param_type, type, cell->data, cell->size);
            }
        }
    }
}

struct eng_array_shortcut_copy {
    eng_array_shortcut_copy_t *next;
    eng_array_shortcut_copy_t *next_for_source;
    nmo_allocator_t *allocator;
    nmo_object_id_t array;
    size_t offset;
    nmo_object_id_t source;
    nmo_object_id_t replacement;
    uint8_t *data;
    uint8_t *growth;
    size_t capacity;
};

bool eng_reserve_array_shortcut_values(eng_array_shortcut_copy_t *copies, size_t size)
{
    eng_array_shortcut_copy_t *failed = NULL;
    for (eng_array_shortcut_copy_t *copy = copies; copy != NULL; copy = copy->next_for_source) {
        if (size <= copy->capacity) continue;
        copy->growth = nmo_alloc(copy->allocator, size, NMO_MAX_ALIGN);
        if (copy->growth == NULL) {
            failed = copy;
            break;
        }
        memset(copy->growth, 0, size);
    }
    for (eng_array_shortcut_copy_t *copy = copies; copy != failed; copy = copy->next_for_source) {
        if (copy->growth == NULL) continue;
        if (failed == NULL) {
            nmo_free(copy->allocator, copy->data);
            copy->data = copy->growth;
            copy->capacity = size;
        } else {
            nmo_free(copy->allocator, copy->growth);
        }
        copy->growth = NULL;
    }
    return failed == NULL;
}

static void discard_shortcut_object(nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_object_id_t local;
    const eng_module_t *module = eng_module_of(engine, id, &local);
    if (module != NULL) nmo_object_repository_remove(module->repo, local);
}

static void release_shortcut_copies(nmo_engine_t *engine, eng_array_shortcut_copy_t *copies)
{
    while (copies != NULL) {
        eng_array_shortcut_copy_t *next = copies->next;
        if (copies->replacement != 0) discard_shortcut_object(engine, copies->replacement);
        nmo_free(copies->allocator, copies->data);
        nmo_free(copies->allocator, copies);
        copies = next;
    }
}

/* Build the replacements and reserve their maps before any deletion callback.
 * Keep their IDs hidden until CheckPreDeletion installs them in their cells. */
nmo_status_t eng_prepare_array_shortcuts(nmo_engine_t *engine, const eng_map_t *deleting,
                                         size_t retirements, eng_array_shortcut_copy_t **out)
{
    *out = NULL;
    if (deleting->count == 0) {
        return eng_map_reserve(&engine->destroyed, retirements) ? NMO_OK : NMO_ERR_NOMEM;
    }
    eng_array_shortcut_copy_t *copies = NULL;
    eng_array_shortcut_copy_t **tail = &copies;
    size_t count = 0;
    for (size_t a = 0; a < engine->arrays.count; a++) {
        const eng_array_t *array = &engine->arrays.data[a];
        if (eng_map_get(deleting, array->id) >= 0 || eng_map_get(&engine->destroyed, array->id) >= 0) continue;
        size_t cells = array->row_count * array->column_count;
        for (size_t i = 0; i < cells; i++) {
            const eng_cell_t *cell = &array->cells[i];
            if (cell->owns_parameter || cell->parameter == 0 || eng_map_get(deleting, cell->parameter) < 0) continue;
            const eng_param_t *source = eng_live_value_parameter(engine, cell->parameter);
            if (source == NULL) continue;
            eng_array_shortcut_copy_t *copy = nmo_alloc(engine->runtime_allocator, sizeof(*copy),
                                                        _Alignof(eng_array_shortcut_copy_t));
            if (copy == NULL) goto failed;
            *copy = (eng_array_shortcut_copy_t){.allocator = engine->runtime_allocator,
                .array = array->id, .offset = i, .source = cell->parameter};
            *tail = copy;
            tail = &copy->next;
            if (!eng_reserve_array_shortcut_values(copy, source->size)) goto failed;
            count++;
        }
    }
    if (count > SIZE_MAX - retirements || engine->params.count > INT32_MAX ||
        count > INT32_MAX - engine->params.count ||
        !eng_map_reserve(&engine->destroyed, retirements + count) ||
        !eng_map_reserve(&engine->param_map, count)) goto failed;
    if (count != 0 && !ENG_RUNTIME_RESERVE(engine, engine->params, engine->params.count + count)) goto failed;

    for (eng_array_shortcut_copy_t *copy = copies; copy != NULL; copy = copy->next) {
        copy->replacement = eng_create_runtime_object(engine, NMO_CID_PARAMETEROUT, NULL);
        if (copy->replacement == 0) goto failed;
        eng_map_put(&engine->destroyed, copy->replacement, 1);
    }
    for (eng_array_shortcut_copy_t *copy = copies; copy != NULL; copy = copy->next) {
        eng_map_put(&engine->param_map, copy->replacement, (int32_t)engine->params.count);
        engine->params.data[engine->params.count++] = (eng_param_t){
            .id = copy->replacement, .kind = ENG_PARAM_OUTPUT, .array_value = true,
            .source = -1, .owner_node = -1, .operation = -1};
        eng_param_t *source = eng_live_value_parameter(engine, copy->source);
        copy->next_for_source = source->deletion_shortcuts;
        source->deletion_shortcuts = copy;
    }
    *out = copies;
    return NMO_OK;

failed:
    release_shortcut_copies(engine, copies);
    return NMO_ERR_NOMEM;
}

void eng_apply_array_shortcuts(nmo_engine_t *engine, eng_array_shortcut_copy_t *copies)
{
    for (eng_array_shortcut_copy_t *copy = copies; copy != NULL; copy = copy->next) {
        int32_t source_index = eng_map_get(&engine->param_map, copy->source);
        if (source_index >= 0) engine->params.data[source_index].deletion_shortcuts = NULL;
        const eng_param_t *source = eng_live_value_parameter(engine, copy->source);
        eng_array_t *array = eng_find_array(engine, copy->array);
        eng_cell_t *cell = array != NULL && copy->offset < array->row_count * array->column_count
            ? &array->cells[copy->offset] : NULL;
        int32_t index = eng_map_get(&engine->param_map, copy->replacement);
        eng_param_t *replacement = &engine->params.data[index];
        if (cell == NULL || cell->owns_parameter || cell->parameter != copy->source ||
            source == NULL || source->size > copy->capacity) {
            *replacement = (eng_param_t){0};
            eng_map_put(&engine->param_map, copy->replacement, -1);
            continue;
        }

        replacement->data = copy->data;
        replacement->data_allocator = copy->allocator;
        replacement->size = source->size;
        replacement->type = source->type;
        replacement->type_desc = source->type_desc;
        /* Publish the last value accepted during DETACH or parameter deletion. */
        eng_param_copy_bytes(engine, replacement->id, replacement->data, replacement->size,
                             source->id, source->data, source->size, source->type);
        copy->data = NULL;
        eng_map_put(&engine->destroyed, copy->replacement, -1);
        nmo_object_t *object = eng_find_object(engine, copy->replacement);
        nmo_parameterout_state_t *state = nmo_object_get_state(object);
        if (state != NULL) state->base.type_guid = replacement->type;
        *cell = (eng_cell_t){.parameter = copy->replacement, .owns_parameter = true};
        copy->replacement = 0;
    }
    release_shortcut_copies(engine, copies);
}

void eng_retire_array_parameter_type(nmo_engine_t *engine, nmo_guid_t type)
{
    for (size_t a = 0; a < engine->arrays.count; a++) {
        eng_array_t *array = &engine->arrays.data[a];
        size_t count = array->row_count * array->column_count;
        for (size_t c = 0; c < count; c++) {
            eng_cell_t *cell = &array->cells[c];
            if (cell->parameter == 0 && nmo_guid_equals(cell->param_type, type)) {
                cell->param_type = NMO_GUID_NULL;
            }
        }
    }
}

/*
 * CKGroup::Copy then RemapDependencies: a copied group has its original's
 * objects now, the copied ones as their copies.
 */
void eng_copy_group(nmo_engine_t *engine, nmo_object_id_t from, nmo_object_id_t to,
                    const nmo_object_id_t *originals, const nmo_object_id_t *copies, size_t count)
{
    const eng_group_t *source = eng_find_group(engine, from);
    eng_group_t *group = eng_find_group(engine, to);
    if (source == NULL || group == NULL ||
        !eng_storage_reserve(engine->region_storage, (void **)&group->objects, &group->capacity, source->count,
                         sizeof(nmo_object_id_t))) {
        return;
    }
    for (size_t i = 0; i < source->count; i++) {
        group->objects[i] = source->objects[i];
        for (size_t k = 0; k < count; k++) {
            if (originals[k] == group->objects[i]) {
                group->objects[i] = copies[k];
                break;
            }
        }
    }
    group->count = source->count;
}

/* CKGroup::RemoveObject: the object leaves the group; false when it was not in it */
bool eng_group_remove(nmo_engine_t *engine, nmo_object_id_t group_id, nmo_object_id_t object_id)
{
    eng_group_t *group = eng_find_group(engine, group_id);
    if (group == NULL || object_id == 0) {
        return false;
    }
    for (size_t i = 0; i < group->count; i++) {
        if (group->objects[i] == object_id) {
            memmove(&group->objects[i], &group->objects[i + 1u],
                    (group->count - i - 1u) * sizeof(nmo_object_id_t));
            group->count--;
            return true;
        }
    }
    return false;
}

/* CKGroup::Clear */
void eng_group_clear(nmo_engine_t *engine, nmo_object_id_t group_id)
{
    eng_group_t *group = eng_find_group(engine, group_id);
    if (group != NULL) {
        group->count = 0;
    }
}

/*
 * CKDataArray::CreateGroup: the group holds the behavioral objects of column
 * `ec` (an object column) of the rows whose cell of column `mc` compares true.
 */
void eng_array_create_group(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t mc,
                            int32_t op, const nmo_engine_cell_t *key, nmo_object_id_t group_id,
                            int32_t ec)
{
    if (eng_find_group(engine, group_id) == NULL) {
        return;
    }
    eng_group_clear(engine, group_id);
    const eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL || key == NULL || ec < 0 || (uint32_t)ec >= array->column_count || mc < 0 ||
        (uint32_t)mc >= array->column_count || array->columns[ec].type != CKARRAYTYPE_OBJECT) {
        return;
    }
    for (size_t r = 0; r < array->row_count; r++) {
        if (eng_cell_matches(engine, array->columns[mc].type, eng_array_cell(array, r, mc), op, key)) {
            eng_group_add(engine, group_id, (nmo_object_id_t)eng_array_cell(array, r, ec)->value);
        }
    }
}

int32_t nmo_engine_group_count(const nmo_engine_t *engine, nmo_object_id_t group_id)
{
    const eng_group_t *group = eng_find_group(engine, group_id);
    return group != NULL ? (int32_t)group->count : -1;
}

nmo_object_id_t nmo_engine_group_object(const nmo_engine_t *engine, nmo_object_id_t group_id,
                                        int32_t index)
{
    const eng_group_t *group = eng_find_group(engine, group_id);
    return group != NULL && index >= 0 && (size_t)index < group->count ? group->objects[index] : 0;
}

nmo_object_id_t nmo_engine_group_nearest_entity(nmo_engine_t *engine, nmo_object_id_t group_id,
    const float origin[3], float max_distance)
{
    if (engine == NULL || origin == NULL || eng_map_get(&engine->destroyed, group_id) >= 0) return 0;
    const eng_group_t *group = eng_find_group(engine, group_id);
    if (group == NULL) return 0;
    nmo_object_id_t nearest = 0;
    for (size_t i = 0; i < group->count; ++i) {
        nmo_object_id_t id = group->objects[i];
        int32_t entity = eng_entity_index(engine, id);
        if (entity < 0) continue;
        const eng_vector_t position = eng_entity_position(engine, entity, -1);
        const eng_vector_t delta = {position.x - origin[0], position.y - origin[1], position.z - origin[2]};
        const float distance = eng_vector_magnitude(&delta);
        if (distance < max_distance) {
            max_distance = distance;
            nearest = id;
        }
    }
    return nearest;
}

bool nmo_engine_array_save_file(nmo_engine_t *engine, nmo_object_id_t array, const char *name,
    int32_t column, int32_t number, bool append)
{
    if (engine == NULL) return false;
    size_t size = 0;
    char *rows = eng_array_write_elements(engine, array, column, number, &size);
    size_t old_size = 0;
    unsigned char *old = append && name != NULL ? eng_read_file(engine, name, &old_size) : NULL;
    size_t lines = 0;
    for (size_t i = 0; rows != NULL && i < size; i++) {
        lines += rows[i] == '\n';
    }
    char *file = rows != NULL ? (char *)malloc(old_size + size + lines + 1u) : NULL;
    bool written = false;
    if (file != NULL && name != NULL && engine->host.write_file != NULL) {
        if (old_size > 0) {
            memcpy(file, old, old_size);
        }
        size_t at = old_size;
        for (size_t i = 0; i < size; i++) {
            if (rows[i] == '\n') {
                file[at++] = '\r';
            }
            file[at++] = rows[i];
        }
        written = engine->host.write_file(engine->host.write_file_user_data, name, file, at) == NMO_OK;
    }
    free(file);
    free(old);
    free(rows);
    return written;
}

int32_t nmo_engine_array_lowest_row(const nmo_engine_t *engine, nmo_object_id_t array_id, int32_t column)
{
    return engine != NULL ? eng_array_lowest_row(engine, array_id, column) : -1;
}

int32_t nmo_engine_array_nearest_row(const nmo_engine_t *engine, nmo_object_id_t array_id,
                              int32_t column, const nmo_engine_cell_t *key)
{
    return engine != NULL ? eng_array_nearest_row(engine, array_id, column, key) : -1;
}

void nmo_engine_array_columns_operate(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t c1,
                               int32_t op, int32_t c2, int32_t cr)
{
    if (engine != NULL) eng_array_columns_operate(engine, array_id, c1, op, c2, cr);
}

void nmo_engine_array_column_transform(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t column,
                                int32_t op, uint32_t value)
{
    if (engine != NULL) eng_array_column_transform(engine, array_id, column, op, value);
}

uint32_t nmo_engine_array_product(const nmo_engine_t *engine, nmo_object_id_t array_id, int32_t column)
{
    return engine != NULL ? eng_array_product(engine, array_id, column) : 0;
}

void nmo_engine_array_unique(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t column)
{
    if (engine != NULL) eng_array_unique(engine, array_id, column);
}

void nmo_engine_array_move_row(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t from, int32_t to)
{
    if (engine != NULL) eng_array_move_row(engine, array_id, from, to);
}

void nmo_engine_array_move_column(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t from,
                           int32_t to)
{
    if (engine != NULL) eng_array_move_column(engine, array_id, from, to);
}

void nmo_engine_array_reverse(nmo_engine_t *engine, nmo_object_id_t array_id)
{
    if (engine != NULL) eng_array_reverse(engine, array_id);
}

void nmo_engine_array_load_elements(nmo_engine_t *engine, nmo_object_id_t array_id, const char *text,
                             size_t size, bool append, int32_t column)
{
    if (engine != NULL) eng_array_load_elements(engine, array_id, text, size, append, column);
}

void nmo_engine_array_create_group(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t mc,
                            int32_t op, const nmo_engine_cell_t *key, nmo_object_id_t group_id,
                            int32_t ec)
{
    if (engine != NULL) eng_array_create_group(engine, array_id, mc, op, key, group_id, ec);
}
