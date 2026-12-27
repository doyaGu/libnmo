/**
 * @file array.c
 * @brief Runtime copies of the document's data arrays, and its groups.
 *
 * Follows CKDataArray: an INT, FLOAT or OBJECT element holds 32 bits, a
 * STRING element its own string, and a PARAMETER element a parameter of the
 * column's type. Inserted rows own a CKParameterOut for each parameter cell.
 */


#include "array_internal.h"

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

void eng_cell_retire(nmo_engine_t *engine, const eng_column_t *column, eng_cell_t *cell)
{
    if (cell->owns_parameter && eng_live_value_parameter(engine, cell->parameter) != NULL) {
        if (engine->dynamic.defer) {
            size_t index = engine->dynamic.retired_values.count++;
            NMO_ARRAY_DATA(eng_retired_parameter_value_t, &engine->dynamic.retired_values)[index] = (eng_retired_parameter_value_t){
                .temporary = true, .parameter = cell->parameter};
        } else {
            engine->lifecycle->destroy_object_now(engine, cell->parameter);
        }
    } else if (column->type == CKARRAYTYPE_PARAMETER && cell->parameter == 0) {
        eng_retire_parameter_storage(engine, cell->param_type, cell->data, cell->size, true);
        cell->data = NULL;
    }
    eng_cell_clear(engine->world_allocator, cell);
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
        cell->data = eng_storage_calloc(engine->world_allocator, 1, size);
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

/* A cell's value from the file: a cell of an array's live state or of one decoded from a chunk
   of `module`'s document */
static bool eng_cell_load(nmo_engine_t *engine, const eng_module_t *module, eng_saved_refs_t refs,
                          const eng_column_t *column, const nmo_dataarray_cell_t *saved,
                          eng_cell_t *cell)
{
    if (column->type == CKARRAYTYPE_PARAMETER && module != NULL) {
        nmo_object_id_t id = eng_resolve_saved_ref(module, refs, &saved->parameter.ref);
        if (id != 0) {
            nmo_status_t status = eng_load_parameter_object(engine, id);
            if (status == NMO_ERR_NOMEM) return false;
            if (status == NMO_OK) {
                *cell = (eng_cell_t){.parameter = id};
                return true;
            }
        } else if (saved->parameter.chunk != NULL) {
            bool loaded = false;
            if (!eng_cell_load_param_chunk(engine, module, column, saved->parameter.chunk,
                                           cell, &loaded)) {
                return false;
            }
            if (loaded) return true;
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
        cell->value = (uint32_t)eng_resolve_saved_ref(module, refs, &saved->object_ref);
        return true;
    case CKARRAYTYPE_STRING:
        cell->text = eng_storage_strdup(engine->world_allocator, saved->string_value);
        return saved->string_value == NULL || cell->text != NULL;
    default:
        return true;
    }
}

/* A borrowed view for comparison and queries. The cell never owns the
 * referenced parameter's buffer. */
eng_cell_t eng_cell_view(const nmo_engine_t *engine, const eng_cell_t *cell)
{
    eng_cell_t view = *cell;
    if (cell->parameter != 0) {
        const eng_param_t *value = eng_live_value_parameter(engine, cell->parameter);
        if (value != NULL) {
            view.data = (uint8_t *)eng_param_value(engine, value)->data;
            view.size = eng_param_value(engine, value)->size;
            view.param_type = value->type;
        }
    }
    return view;
}

nmo_status_t eng_array_from_state(nmo_engine_t *engine, const eng_module_t *module,
                                   nmo_object_id_t id, eng_saved_refs_t refs,
                                   const nmo_dataarray_state_t *state, eng_array_t *array)
{
    memset(array, 0, sizeof(*array));
    array->storage = engine->world_allocator;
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
                          ? eng_cell_load(engine, module, refs, &array->columns[c], &row->cells[c], cell)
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
    eng_array_t *array =
        engine != NULL && id != 0 && engine->array_cid != 0
            ? (eng_array_t *)nmo_world_get_mut(engine->world, id, engine->array_cid)
            : NULL;
    if (array == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    eng_array_release(array);
    memset(array, 0, sizeof(*array));
    return eng_array_from_state(engine, module, id, ENG_SAVED_REFS_LIVE, state, array);
}

nmo_status_t eng_load_arrays(nmo_engine_t *engine, const eng_range_t *range)
{
    nmo_world_query_desc_t desc = eng_range_query(engine, range, NMO_CID_DATAARRAY, false);
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world, &desc, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            nmo_world_row_t row = nmo_world_iter_row(&it, i);
            const nmo_dataarray_state_t *state = nmo_world_row_get(&row, NMO_CID_DATAARRAY);
            if (state == NULL) {
                continue;
            }
            /* The modules vector may move: read the module here */
            nmo_status_t status =
                eng_load_array(engine, &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[range->module], it.ids[i], state);
            if (status != NMO_OK) {
                return status;
            }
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
        .storage = engine->world_allocator,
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
        copy.columns[c].name = eng_storage_strdup(engine->world_allocator, column->name);
        if (column->name != NULL && copy.columns[c].name == NULL) goto failed;
    }
    for (size_t c = 0; c < cell_count; c++) {
        eng_cell_t cell = eng_cell_view(engine, &source->cells[c]);
        copy.cells[c].value = cell.value;
        copy.cells[c].param_type = cell.param_type;
        copy.cells[c].text = eng_storage_strdup(engine->world_allocator, cell.text);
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

bool eng_reserve_array_retirements(nmo_engine_t *engine, const eng_array_t *array,
                                      int32_t row, int32_t column)
{
    size_t first_row = row >= 0 ? (size_t)row : 0;
    size_t last_row = row >= 0 ? first_row + 1 : array->row_count;
    size_t first_column = column >= 0 ? (size_t)column : 0;
    size_t last_column = column >= 0 ? first_column + 1 : array->column_count;
    size_t deferred = 0;
    for (size_t c = first_column; c < last_column; c++) {
        if (array->columns[c].type != CKARRAYTYPE_PARAMETER) continue;
        for (size_t r = first_row; r < last_row; r++) {
            const eng_cell_t *cell = eng_array_cell(array, r, c);
            if (cell->owns_parameter && eng_live_value_parameter(engine, cell->parameter) != NULL) {
                if (engine->dynamic.defer) deferred++;
            } else if (cell->parameter == 0 && eng_defer_parameter_retirement(engine, cell->param_type, true)) {
                deferred++;
            }
        }
    }
    return eng_reserve_parameter_retirements(engine, deferred);
}

static void retire_array(nmo_engine_t *engine, eng_array_t *array, bool cells_in_batch)
{
    for (size_t r = 0; r < array->row_count; r++) {
        for (uint32_t c = 0; c < array->column_count; c++) {
            eng_cell_t *cell = eng_array_cell(array, r, c);
            if (cells_in_batch && cell->owns_parameter) eng_cell_clear(engine->world_allocator, cell);
            else eng_cell_retire(engine, &array->columns[c], cell);
        }
    }
    array->row_count = 0;
    eng_array_release(array);
}

bool eng_retire_array(nmo_engine_t *engine, eng_array_t *array)
{
    if (!eng_reserve_array_retirements(engine, array, -1, -1)) return false;
    retire_array(engine, array, false);
    return true;
}

void eng_retire_array_in_batch(nmo_engine_t *engine, eng_array_t *array)
{
    retire_array(engine, array, true);
}

void eng_notify_array_deletions(nmo_engine_t *engine)
{
    if (engine->param_delete_hooks.count == 0 || engine->array_cid == 0) return;
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world,
                          &(nmo_world_query_desc_t){.class_id = NMO_CID_DATAARRAY, .derived = false},
                          &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            const eng_array_t *array = nmo_world_get(engine->world, it.ids[i], engine->array_cid);
            if (array == NULL || array->id == 0) continue;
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

static void array_column_remove(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)user;
    (void)world;
    (void)id;
    eng_array_t *array = (eng_array_t *)data;
    if (array->id != 0) {
        eng_array_release(array);
        array->id = 0;
    }
}

static void group_column_remove(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)world;
    (void)id;
    nmo_engine_t *engine = (nmo_engine_t *)user;
    eng_group_t *group = (eng_group_t *)data;
    eng_storage_free(engine->world_allocator, group->objects);
    group->objects = NULL;
    group->count = 0;
    group->capacity = 0;
    group->id = 0;
}

nmo_status_t eng_register_array_components(nmo_engine_t *engine)
{
    const nmo_class_id_t array_class = NMO_CID_DATAARRAY;
    const nmo_component_desc_t array_desc = {
        .kind = NMO_COMPONENT_COLUMN,
        .size = sizeof(eng_array_t),
        .align = _Alignof(eng_array_t),
        .classes = &array_class,
        .class_count = 1u,
        .hooks = {.remove = array_column_remove},
    };
    nmo_status_t status = nmo_world_register_component(engine->world, &array_desc, &engine->array_cid);
    if (status != NMO_OK) return status;

    const nmo_class_id_t group_class = NMO_CID_GROUP;
    const nmo_component_desc_t group_desc = {
        .kind = NMO_COMPONENT_COLUMN,
        .size = sizeof(eng_group_t),
        .align = _Alignof(eng_group_t),
        .classes = &group_class,
        .class_count = 1u,
        .hooks = {.user = engine, .remove = group_column_remove},
    };
    return nmo_world_register_component(engine->world, &group_desc, &engine->group_cid);
}

void eng_free_arrays(nmo_engine_t *engine)
{
    (void)engine;
}

eng_array_t *eng_find_array(const nmo_engine_t *engine, nmo_object_id_t id)
{
    if (engine == NULL || id == 0 || engine->array_cid == 0) {
        return NULL;
    }
    eng_array_t *array = (eng_array_t *)nmo_world_get_mut(engine->world, id, engine->array_cid);
    return array != NULL && array->id != 0 ? array : NULL;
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
    char *copy = eng_storage_strdup(engine->world_allocator, name);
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

eng_cell_t *eng_lookup_cell(const nmo_engine_t *engine, nmo_object_id_t array_id,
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
        char *text = eng_storage_strdup(engine->world_allocator, value->text);
        if (value->text != NULL && text == NULL) {
            return NMO_ERR_NOMEM;
        }
        eng_storage_free(engine->world_allocator, cell->text);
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
#ifdef NMO_COW_ENABLED
        if (engine->runtime_region && cell->data && value->size == cell->size && value->size) {
            memmove(cell->data, value->data, value->size);
            return NMO_OK;
        }
#endif
        uint8_t *data = value->size > 0 ? eng_storage_calloc(engine->world_allocator, 1, value->size) : NULL;
        if (value->size > 0 && data == NULL) {
            return NMO_ERR_NOMEM;
        }
        if (value->size > 0) {
            memcpy(data, value->data, value->size);
        }
        eng_storage_free(engine->world_allocator, cell->data);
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

static bool create_row_parameters(nmo_engine_t *engine, eng_array_t *array, size_t row);

nmo_status_t nmo_engine_array_insert_row(nmo_engine_t *engine, nmo_object_id_t array_id,
                                         int32_t row, int32_t *out_row)
{
    eng_array_t *array = eng_find_array(engine, array_id);
    if (array == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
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
        uint32_t initialized = 0;
        while (initialized < array->column_count &&
               eng_cell_init(engine, &array->columns[initialized], eng_array_cell(array, at, initialized))) {
            ++initialized;
        }
        if (initialized != array->column_count || !create_row_parameters(engine, array, at)) {
            for (uint32_t c = 0; c < initialized; ++c)
                eng_cell_clear(array->storage, eng_array_cell(array, at, c));
            memmove(eng_array_cell(array, at, 0), eng_array_cell(array, at + 1u, 0),
                    (array->row_count - at) * array->column_count * sizeof(eng_cell_t));
            return NMO_ERR_NOMEM;
        }
    }
    array->sorted = false; /* InsertRow, AddRow */
    array->row_count++;
    if (out_row != NULL) {
        *out_row = (int32_t)at;
    }
    return NMO_OK;
}

/* Reserve retirement storage before changing any rows. On failure only the
   appended rows are discarded. On success only the surplus rows are. */
static void truncate_rows(nmo_engine_t *engine, eng_array_t *array, size_t count)
{
    while (array->row_count > count) {
        size_t row = --array->row_count;
        for (uint32_t c = 0; c < array->column_count; ++c)
            eng_cell_retire(engine, &array->columns[c], eng_array_cell(array, row, c));
    }
}

bool eng_array_replace_vectors(nmo_engine_t *engine, nmo_object_id_t id,
                               const nmo_vector_t *values, size_t count)
{
    if (!nmo_guid_equals(nmo_engine_array_column_parameter_type(engine, id, 0), CKPGUID_VECTOR) ||
        count > INT32_MAX) return false;
    eng_array_t *array = eng_find_array(engine, id);
    size_t original = array->row_count, common = count < original ? count : original;
    bool sorted = array->sorted;
    if (count < original) {
        if (!eng_reserve_array_retirements(engine, array, -1, -1)) return false;
    } else if (count > original && engine->dynamic.defer) {
        size_t added = count - original;
        if (added > SIZE_MAX / array->column_count ||
            !eng_reserve_parameter_retirements(engine, added * array->column_count)) return false;
    }

    /* Keep cell parameter IDs, connections and unrelated columns. Finish
       allocating new rows before writing through any existing parameter. */
    nmo_vector_t *saved = common ? nmo_alloc_zeroed_array(engine->host_allocator, common, sizeof(*saved), 0) : NULL;
    if (common && !saved) return false;
    size_t written = 0;
    while (array->row_count < count) {
        if (nmo_engine_array_insert_row(engine, id, -1, NULL) != NMO_OK) goto failed;
    }
    for (size_t i = 0; i < common; ++i) {
        eng_cell_t view = eng_cell_view(engine, eng_array_cell(array, i, 0));
        if (!view.data || view.size != sizeof(*values) || !nmo_guid_equals(view.param_type, CKPGUID_VECTOR))
            goto failed;
        memcpy(&saved[i], view.data, sizeof(*saved));
    }
    for (size_t i = 0; i < count; ++i) {
        eng_cell_t *cell = eng_array_cell(array, i, 0);
        if (cell->parameter) {
            eng_param_t *param = eng_live_value_parameter(engine, cell->parameter);
            if (!param || !eng_param_bytes_mut(engine, param)) goto failed;
            /* Publication can fail after updating the parameter itself. */
            written = i + 1;
            if (eng_param_write(engine, param, &values[i], sizeof(*values)) != NMO_OK) goto failed;
        } else {
            memcpy(cell->data, &values[i], sizeof(*values));
            written = i + 1;
        }
    }
    truncate_rows(engine, array, count);
    array->sorted = false;
    nmo_free(engine->host_allocator, saved);
    return true;

failed:
    /* Written vectors have fixed size and their pages are already writable. */
    for (size_t i = 0; i < written && i < common; ++i) {
        eng_cell_t *cell = eng_array_cell(array, i, 0);
        void *dst = cell->parameter ? eng_param_bytes_mut(engine, eng_live_value_parameter(engine, cell->parameter))
                                    : cell->data;
        memcpy(dst, &saved[i], sizeof(*saved));
    }
    truncate_rows(engine, array, original);
    array->sorted = sorted;
    nmo_free(engine->host_allocator, saved);
    return false;
}

/* OpCompare: `cmp` is the sign of a compared with b. */

/* A parameter cell as a plain parameter of the column's type (owning a copy of the cell's bytes) */
bool eng_cell_param(const nmo_engine_t *engine, const eng_cell_t *cell, eng_param_t *out)
{
    eng_cell_t view = eng_cell_view(engine, cell);
    memset(out, 0, sizeof(*out));
    out->kind = ENG_PARAM_PLAIN;
    out->type = view.param_type;
    out->type_desc = nmo_type_registry_find_by_guid(engine->types, view.param_type);
    out->source = -1;
    out->operation = -1;
    if (out->type_desc == NULL) {
        return false;
    }
    if (view.size > 0) {
        out->value.data = eng_storage_calloc(engine->world_allocator, 1, view.size);
        if (eng_param_value(engine, out)->data == NULL) {
            return false;
        }
        memcpy(out->value.data, view.data, view.size);
        out->value.size = view.size;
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
            eng_param_t inline_value = {.type = cell->param_type, .value.data = cell->data, .value.size = cell->size};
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
    eng_storage_free(engine->host_allocator, owned);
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
        eng_storage_free(engine->world_allocator, cell->data);
        cell->data = param.value.data;
        cell->size = eng_param_value(engine, &param)->size;
        return;
    }
    eng_param_release_data(engine, &param);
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

static bool eng_array_relayout(nmo_engine_t *engine, eng_array_t *array, eng_column_t *columns,
                               uint32_t column_count, const int32_t *map, int32_t removed)
{
    if (removed >= 0 && !eng_reserve_array_retirements(engine, array, -1, removed)) return false;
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
    int32_t *map = (int32_t *)eng_storage_alloc(engine->host_allocator, count * sizeof(int32_t));
    if (columns == NULL || map == NULL) {
        eng_storage_free(array->storage, columns);
        eng_storage_free(engine->host_allocator, map);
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
    eng_storage_free(engine->host_allocator, map);
    if (!ok) {
        eng_storage_free(array->storage, columns);
        return NMO_ERR_NOMEM;
    }
    return NMO_OK;
}

typedef struct column_cell_change {
    eng_cell_t next, old;
    nmo_parameterout_state_t *param_state;
    bool replace_value;
    bool mapped;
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
        const nmo_engine_param_delete_hooks_t *hooks = &NMO_ARRAY_DATA(nmo_engine_param_delete_hooks_t, &engine->param_delete_hooks)[i];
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
        if (next->size != 0 && (next->data = eng_storage_calloc(engine->world_allocator, 1, next->size)) == NULL) return NMO_ERR_NOMEM;
        return NMO_OK;
    }

    eng_param_t value = {.kind = ENG_PARAM_PLAIN, .type = type->guid, .type_desc = type,
                         .source = -1, .owner_node = -1, .operation = -1};
    if (!eng_param_resize(engine, &value, type->size)) return NMO_ERR_NOMEM;
    nmo_status_t status = NMO_OK;
    if (old_type == CKARRAYTYPE_STRING && old->text != NULL) {
        status = eng_param_set_text(engine, &value, old->text);
        if (status == NMO_ERR_NOT_SUPPORTED) status = NMO_OK;
    } else if ((old_type == CKARRAYTYPE_INT && nmo_guid_equals(type->guid, CKPGUID_INT)) ||
               (old_type == CKARRAYTYPE_FLOAT && nmo_guid_equals(type->guid, CKPGUID_FLOAT)) ||
               (old_type == CKARRAYTYPE_OBJECT && type->object_class_id != 0)) {
        status = eng_param_write(engine, &value, &old->value, sizeof(old->value));
    }
    next->data = value.value.data;
    next->size = eng_param_value(engine, &value)->size;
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
                view.data = param != NULL ? (uint8_t *)eng_param_value(engine, param)->data : NULL;
                view.size = param != NULL ? eng_param_value(engine, param)->size : 0;
            }
            if (view.size >= sizeof(next->value))
                memcpy(&next->value, view.data, sizeof(next->value));
        } else if (type == CKARRAYTYPE_STRING) {
            if (nmo_guid_equals(view.param_type, CKPGUID_STRING) && view.size != 0) {
                const char *s = (const char *)view.data;
                const char *end = memchr(s, '\0', view.size);
                next->text = eng_storage_text(engine->world_allocator, s, end != NULL ? (size_t)(end - s) : view.size);
            } else {
                next->text = eng_storage_strdup(engine->world_allocator, "");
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
    eng_param_t *param = create ? NULL : eng_live_value_parameter(engine, cell->parameter);
    if (create) {
        change->param_state->base.type_guid = cell->param_type;
        param = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[engine->params.count++];
        *param = (eng_param_t){.id = cell->parameter, .kind = ENG_PARAM_OUTPUT, .array_value = true,
                               .source = -1, .owner_node = -1, .operation = -1};
        eng_param_bind(engine, (uint32_t)(engine->params.count - 1u));
        cell->owns_parameter = true;
    }
    if (param != NULL && (create || (type != NULL && param->type_desc != type))) {
        if (create || change->replace_value) {
            eng_param_release_data(engine, param);
            eng_param_take_payload(engine, param, cell->data);
            if (param->slot_plus_one)
                eng_param_set_tag(engine, (eng_param_h){param->slot_plus_one - 1u}, ENG_PARAM_TAG_OVERFLOW);
            eng_bump_vm_epoch(engine);
            param->value.size = cell->size;
            cell->data = NULL;
        }
        param->type = cell->param_type;
        param->type_desc = type;
    }
    if (cell->parameter != 0) {
        if (change->replace_value) eng_storage_free(engine->world_allocator, cell->data); /* an already-converted shared parameter */
        cell->data = NULL;
        cell->size = 0;
    }
}

static bool reserve_cell_parameters(nmo_engine_t *engine, size_t count)
{
    if (engine->params.count > INT32_MAX || count > INT32_MAX - engine->params.count) return false;
    size_t total = engine->params.count + count;
    return eng_param_reserve(engine, total) &&
           NMO_ARRAY_RESERVE(eng_param_t, &engine->params, total, engine->world_allocator) &&
           eng_map_reserve(&engine->param_map, count);
}

static bool create_row_parameters(nmo_engine_t *engine, eng_array_t *array, size_t row)
{
    size_t count = 0;
    for (uint32_t c = 0; c < array->column_count; ++c) {
        if (array->columns[c].type == CKARRAYTYPE_PARAMETER) ++count;
    }
    if (!count) return true;
    if (!reserve_cell_parameters(engine, count)) return false;

    /* Register the entire row before publishing any value. World storage may move on creation. */
    const bool dynamic = eng_is_dynamic(engine, array->id);
    size_t index = engine->params.count;
    for (uint32_t c = 0; c < array->column_count; ++c) {
        if (array->columns[c].type != CKARRAYTYPE_PARAMETER) continue;
        eng_cell_t *cell = eng_array_cell(array, row, c);
        cell->parameter = eng_create_runtime_object(engine, NMO_CID_PARAMETEROUT, NULL);
        if (!cell->parameter || !nmo_world_get_mut(engine->world, cell->parameter, NMO_CID_PARAMETEROUT) ||
            !eng_map_put(&engine->param_map, cell->parameter, (int32_t)index++)) goto fail;
    }
    for (uint32_t c = 0; c < array->column_count; ++c) {
        eng_cell_t *cell = eng_array_cell(array, row, c);
        if (!cell->parameter) continue;
        if (dynamic) eng_mark_dynamic(engine, cell->parameter);
        column_cell_change_t change = {.next = *cell};
        change.param_state = nmo_world_get_mut(engine->world, cell->parameter, NMO_CID_PARAMETEROUT);
        publish_column_parameter(engine, &change,
            nmo_type_registry_find_by_guid(engine->types, cell->param_type), true);
        *cell = change.next;
    }
    return true;

fail:
    for (uint32_t c = 0; c < array->column_count; ++c) {
        eng_cell_t *cell = eng_array_cell(array, row, c);
        if (!cell->parameter) continue;
        eng_map_remove(&engine->param_map, cell->parameter);
        discard_shortcut_object(engine, cell->parameter);
    }
    return false;
}

nmo_status_t nmo_engine_array_set_column_type(nmo_engine_t *engine, nmo_object_id_t id,
    int32_t column, int32_t type, nmo_guid_t parameter_type)
{
    eng_array_t *array = eng_find_array(engine, id);
    if (array == NULL || !nmo_world_has(engine->world, id)) return NMO_ERR_NOT_FOUND;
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
    nmo_allocator_t *allocator = engine->world_allocator;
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

    if (!eng_reserve_array_retirements(engine, array, -1, column) ||
        (create && !reserve_cell_parameters(engine, rows))) {
        status = NMO_ERR_NOMEM;
        goto done;
    }

    for (size_t row = 0; create && row < rows; ++row) {
        nmo_object_id_t pid = eng_create_runtime_object(engine, NMO_CID_PARAMETEROUT, NULL);
        changes[row].next.parameter = pid;
        if (pid == 0) {
            status = NMO_ERR_NOMEM;
            goto done;
        }
        nmo_parameterout_state_t *state =
            nmo_world_get_mut(engine->world, pid, NMO_CID_PARAMETEROUT);
        if (state == NULL ||
            !eng_map_put(&engine->param_map, pid, (int32_t)(engine->params.count + row))) {
            status = NMO_ERR_NOMEM;
            goto done;
        }
        changes[row].param_state = state;
        changes[row].mapped = true;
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
                if (create && change->mapped)
                    eng_map_remove(&engine->param_map, change->next.parameter);
                if (create && change->next.parameter != 0)
                    discard_shortcut_object(engine, change->next.parameter);
                eng_cell_clear(engine->world_allocator, &change->next);
            }
        }
    }
    nmo_free(allocator, changes);
    --engine->callback_depth;
    engine->lifecycle->finish_shutdown(engine);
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
    int32_t *map =
        count > 0 ? (int32_t *)eng_storage_alloc(engine->host_allocator, count * sizeof(int32_t)) : NULL;
    if (count > 0 && (columns == NULL || map == NULL)) {
        eng_storage_free(array->storage, columns);
        eng_storage_free(engine->host_allocator, map);
        return NMO_ERR_NOMEM;
    }
    for (uint32_t c = 0; c < count; c++) {
        uint32_t old = c < (uint32_t)column ? c : c + 1u;
        columns[c] = array->columns[old];
        map[c] = (int32_t)old;
    }
    char *removed_name = array->columns[column].name;
    bool ok = eng_array_relayout(engine, array, columns, count, map, column);
    eng_storage_free(engine->host_allocator, map);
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


void eng_forget_object(nmo_engine_t *engine, nmo_object_id_t id)
{
    if (engine->group_cid != 0) {
        nmo_world_iter_t it;
        nmo_world_query_begin(engine->world,
                              &(nmo_world_query_desc_t){.class_id = NMO_CID_GROUP, .derived = false},
                              &it);
        while (nmo_world_query_next(&it)) {
            for (uint32_t g = 0; g < it.count; g++) {
                eng_group_t *group = nmo_world_get_mut(engine->world, it.ids[g], engine->group_cid);
                if (group == NULL || group->id == 0) continue;
                size_t kept = 0;
                for (size_t i = 0; i < group->count; i++) {
                    if (group->objects[i] != id) {
                        group->objects[kept++] = group->objects[i];
                    }
                }
                group->count = kept;
            }
        }
    }
    if (engine->array_cid != 0) {
        nmo_world_iter_t it;
        nmo_world_query_begin(engine->world,
                              &(nmo_world_query_desc_t){.class_id = NMO_CID_DATAARRAY, .derived = false},
                              &it);
        while (nmo_world_query_next(&it)) {
            for (uint32_t a = 0; a < it.count; a++) {
                eng_array_t *array = nmo_world_get_mut(engine->world, it.ids[a], engine->array_cid);
                if (array == NULL || array->id == 0) continue;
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
    }
}

/* DataArray parameter cells have the same post-deletion checks as CKParameterOut. */
void eng_prune_deleted_array_refs(nmo_engine_t *engine)
{
    if (engine->array_cid == 0) return;
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world,
                          &(nmo_world_query_desc_t){.class_id = NMO_CID_DATAARRAY, .derived = false},
                          &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t a = 0; a < it.count; a++) {
            eng_array_t *array = nmo_world_get_mut(engine->world, it.ids[a], engine->array_cid);
            if (array == NULL || array->id == 0 || eng_destroyed(engine, array->id)) continue;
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
}

struct eng_array_shortcut_copy {
    eng_blob_h handle;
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
    if (!eng_discard_object(engine, id)) {
        eng_set_hidden(engine, id, true);
    }
}

static void release_shortcut_copies(nmo_engine_t *engine, eng_array_shortcut_copy_t *copies)
{
    while (copies != NULL) {
        eng_array_shortcut_copy_t *next = copies->next;
        if (copies->replacement != 0) discard_shortcut_object(engine, copies->replacement);
        nmo_free(copies->allocator, copies->data);
        eng_blob_drop(engine, copies->handle);
        copies = next;
    }
}

/* Build the replacements and reserve their maps before any deletion callback.
 * Keep their IDs hidden until CheckPreDeletion installs them in their cells. */
nmo_status_t eng_prepare_array_shortcuts(nmo_engine_t *engine, const eng_map_t *deleting,
                                         eng_array_shortcut_copy_t **out)
{
    *out = NULL;
    if (eng_map_count(deleting) == 0) return NMO_OK;
    eng_array_shortcut_copy_t *copies = NULL;
    eng_array_shortcut_copy_t **tail = &copies;
    size_t count = 0;
    if (engine->array_cid != 0) {
        nmo_world_iter_t it;
        nmo_world_query_begin(engine->world,
                              &(nmo_world_query_desc_t){.class_id = NMO_CID_DATAARRAY, .derived = false},
                              &it);
        while (nmo_world_query_next(&it)) {
            for (uint32_t a = 0; a < it.count; a++) {
                const eng_array_t *array = nmo_world_get(engine->world, it.ids[a], engine->array_cid);
                if (array == NULL || array->id == 0 ||
                    eng_map_get(deleting, array->id) >= 0 || eng_destroyed(engine, array->id)) continue;
                size_t cells = array->row_count * array->column_count;
                for (size_t i = 0; i < cells; i++) {
                    const eng_cell_t *cell = &array->cells[i];
                    if (cell->owns_parameter || cell->parameter == 0 || eng_map_get(deleting, cell->parameter) < 0) continue;
                    const eng_param_t *source = eng_live_value_parameter(engine, cell->parameter);
                    if (source == NULL) continue;
                    eng_array_shortcut_copy_t *copy = nmo_alloc(engine->world_allocator, sizeof(*copy),
                                                                _Alignof(eng_array_shortcut_copy_t));
                    if (copy == NULL) goto failed;
                    *copy = (eng_array_shortcut_copy_t){.allocator = engine->world_allocator,
                        .array = array->id, .offset = i, .source = cell->parameter};
                    if (!eng_blob_bind(engine, copy, &copy->handle)) {
                        nmo_free(engine->world_allocator, copy);
                        goto failed;
                    }
                    *tail = copy;
                    tail = &copy->next;
                    if (!eng_reserve_array_shortcut_values(copy, eng_param_value(engine, source)->size)) goto failed;
                    count++;
                }
            }
        }
    }
    if (engine->params.count > INT32_MAX || count > INT32_MAX - engine->params.count ||
        !eng_map_reserve(&engine->param_map, count)) goto failed;
    if (count && !eng_param_reserve(engine, engine->params.count + count)) goto failed;
    if (count != 0 && !NMO_ARRAY_RESERVE(eng_param_t, &engine->params, engine->params.count + count, engine->world_allocator)) goto failed;

    for (eng_array_shortcut_copy_t *copy = copies; copy != NULL; copy = copy->next) {
        copy->replacement = eng_create_runtime_object(engine, NMO_CID_PARAMETEROUT, NULL);
        if (copy->replacement == 0) goto failed;
        eng_set_hidden(engine, copy->replacement, true);
    }
    for (eng_array_shortcut_copy_t *copy = copies; copy != NULL; copy = copy->next) {
        eng_map_put(&engine->param_map, copy->replacement, (int32_t)engine->params.count);
        NMO_ARRAY_DATA(eng_param_t, &engine->params)[engine->params.count++] = (eng_param_t){
            .id = copy->replacement, .kind = ENG_PARAM_OUTPUT, .array_value = true,
            .source = -1, .owner_node = -1, .operation = -1};
        eng_param_t *source = eng_live_value_parameter(engine, copy->source);
        eng_param_bind(engine, (uint32_t)(engine->params.count - 1u));
        eng_bump_vm_epoch(engine);
        copy->next_for_source = eng_blob_resolve(engine, source->deletion_shortcuts);
        source->deletion_shortcuts = copy->handle;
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
        if (source_index >= 0) NMO_ARRAY_DATA(eng_param_t, &engine->params)[source_index].deletion_shortcuts = (eng_blob_h){0};
        const eng_param_t *source = eng_live_value_parameter(engine, copy->source);
        eng_array_t *array = eng_find_array(engine, copy->array);
        eng_cell_t *cell = array != NULL && copy->offset < array->row_count * array->column_count
            ? &array->cells[copy->offset] : NULL;
        int32_t index = eng_map_get(&engine->param_map, copy->replacement);
        eng_param_t *replacement = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[index];
        if (cell == NULL || cell->owns_parameter || cell->parameter != copy->source ||
            source == NULL || eng_param_value(engine, source)->size > copy->capacity) {
            *replacement = (eng_param_t){0};
            eng_map_put(&engine->param_map, copy->replacement, -1);
            continue;
        }

        eng_param_take_payload(engine, replacement, copy->data);
        replacement->value.size = eng_param_value(engine, source)->size;
        replacement->type = source->type;
        replacement->type_desc = source->type_desc;
        /* Publish the last value accepted during DETACH or parameter deletion. */
        eng_param_copy_bytes(engine, replacement->id, eng_param_bytes_mut(engine, replacement), eng_param_value(engine, replacement)->size,
                             source->id, eng_param_value(engine, source)->data, eng_param_value(engine, source)->size, source->type);
        copy->data = NULL;
        eng_set_hidden(engine, copy->replacement, false);
        nmo_parameterout_state_t *state =
            nmo_world_get_mut(engine->world, copy->replacement, NMO_CID_PARAMETEROUT);
        if (state != NULL) state->base.type_guid = replacement->type;
        *cell = (eng_cell_t){.parameter = copy->replacement, .owns_parameter = true};
        copy->replacement = 0;
    }
    release_shortcut_copies(engine, copies);
}

void eng_retire_array_parameter_type(nmo_engine_t *engine, nmo_guid_t type)
{
    if (engine->array_cid == 0) return;
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world,
                          &(nmo_world_query_desc_t){.class_id = NMO_CID_DATAARRAY, .derived = false},
                          &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t a = 0; a < it.count; a++) {
            eng_array_t *array = nmo_world_get_mut(engine->world, it.ids[a], engine->array_cid);
            if (array == NULL || array->id == 0) continue;
            size_t count = array->row_count * array->column_count;
            for (size_t c = 0; c < count; c++) {
                eng_cell_t *cell = &array->cells[c];
                if (cell->parameter == 0 && nmo_guid_equals(cell->param_type, type)) {
                    cell->param_type = NMO_GUID_NULL;
                }
            }
        }
    }
}

/*
 * CKGroup::Copy then RemapDependencies: a copied group has its original's
 * objects now, the copied ones as their copies.
 */
