/**
 * @file array.c
 * @brief Ports of the Logics/Array building blocks, on the engine's data
 *        arrays.
 *
 * Each function does what the block's function in Logics.dll does (the
 * reference is the Ballanced source of the blocks, or the DLL where they
 * differ).
 */

#include "../../block_util.h"
#include "logics.h"
#include "engine/sdk/nmo_engine_array.h"
#include "engine/sdk/nmo_engine_files.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"

#include "object/nmo_object_enum_defs.h"
#include "type/nmo_type_guids.h"

#include <stdlib.h>
#include <string.h>

/* ---- Logics/Array ---- */

/* The data array a block works on (its target); 0 when the target is not one. */
static nmo_object_id_t array_target(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    return nmo_engine_array_row_count(nmo_engine_block_engine(b), target) >= 0 ? target : 0;
}

/* Get Cell (ArrayGetElement) */
static int bb_get_cell(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t row = bb_input_int(b, 0, 0), column = bb_input_int(b, 1, 0);
    bb_deactivate_input(b, 0);
    bool found = nmo_engine_block_array_write_cell(b, array, row, column, 0);
    bb_activate_output(b, found ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

static int bb_set_cell(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t row = bb_input_int(b, 0, 0);
    int32_t column = bb_input_int(b, 1, 0);
    bool found = nmo_engine_block_array_read_cell(b, array, row, column, 2);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, found ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

/* Get Row (ArrayGetLine) */
static int bb_get_row(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t row = bb_input_int(b, 0, 0);
    bb_deactivate_input(b, 0);
    if (row < 0 || row >= nmo_engine_array_row_count(nmo_engine_block_engine(b), array)) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_array_write_row(b, array, row, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Set Row (ArraySetLine) */
static int bb_set_row(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t row = bb_input_int(b, 0, 0);
    int32_t unique = 1;
    nmo_engine_block_get_local_value(b, 0, &unique, sizeof(unique));
    int32_t key_column = nmo_engine_array_key_column(engine, array);
    if (unique && key_column >= 0) {
        nmo_engine_cell_t key;
        nmo_engine_block_array_input_key(b, array, key_column, key_column + 1, &key);
        int32_t found = nmo_engine_array_find_row(engine, array, key_column, &key, 0);
        if (found != -1 && found != row) {
            bb_deactivate_input(b, 0);
            bb_activate_output(b, 1);
            return NMO_ENGINE_BR_OK;
        }
    }
    if (row >= 0 && row < nmo_engine_array_row_count(engine, array)) {
        nmo_engine_block_array_read_row(b, array, row, 1);
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Add Row (AddArray) */
static int bb_add_row(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t unique = 1;
    nmo_engine_block_get_local_value(b, 0, &unique, sizeof(unique));
    int32_t key_column = nmo_engine_array_key_column(engine, array);
    if (unique && key_column >= 0) {
        nmo_engine_cell_t key;
        nmo_engine_block_array_input_key(b, array, key_column, key_column, &key);
        if (nmo_engine_array_find_row(engine, array, key_column, &key, 0) != -1) {
            bb_deactivate_input(b, 0);
            bb_activate_output(b, 1);
            return NMO_ENGINE_BR_OK;
        }
    }
    int32_t row = -1;
    if (nmo_engine_array_insert_row(engine, array, -1, &row) == NMO_OK) {
        nmo_engine_block_array_read_row(b, array, row, 0);
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Iterator (ArrayIterator) */
static int bb_array_iterator(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t count = nmo_engine_array_row_count(nmo_engine_block_engine(b), array);
    int32_t starting = bb_input_int(b, 0, 0);
    if (starting >= count) {
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    int32_t ending = bb_input_int(b, 1, -1);
    if (ending == -1) {
        ending = count - 1;
    }
    bool backward = bb_input_int(b, 2, 0) != 0;
    int32_t index;
    bool first = false;
    if (bb_input_active(b, 0)) {
        first = true;
        bb_deactivate_input(b, 0);
        index = backward ? ending : starting;
        bb_set_output_int(b, 0, index);
    } else {
        bb_deactivate_input(b, 1);
        index = bb_output_int(b, 0) + (backward ? -1 : 1);
        if (index <= -1) {
            index = count - 1;
        } else if (index >= count) {
            index = 0;
        }
        bb_set_output_int(b, 0, index);
    }
    if (backward) {
        ending = starting - 1;
        if (ending == -1) {
            ending = count - 1;
        }
    } else if (++ending >= count) {
        ending = 0;
    }
    if ((!first || count == 0) && index == ending) {
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_array_write_row(b, array, index, 1);
    bb_activate_output(b, 1);
    return NMO_ENGINE_BR_OK;
}

/* Clear Array (ArrayClear) */
static int bb_clear_array(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_array_clear(nmo_engine_block_engine(b), array);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Remove Key Row (RemoveArray): the row whose key equals the input. */
static int bb_remove_key_row(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t key_column = nmo_engine_array_key_column(engine, array);
    if (nmo_engine_block_input_parameter_count(b) < 1 || key_column < 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_engine_cell_t key;
    nmo_engine_block_array_input_key(b, array, key_column, 0, &key);
    int32_t row = nmo_engine_array_find_row(engine, array, key_column, &key, 0);
    bb_deactivate_input(b, 0);
    if (row < 0) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_array_remove_row(engine, array, row);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Iterator If (ArrayIteratorIf): the rows whose cell in a column passes a test. */
/* Get Key Row (GetArray): the row whose key column holds the key, into the outputs. */
static int bb_get_key_row(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t key_column = nmo_engine_array_key_column(engine, array);
    if (key_column < 0) {
        return NMO_ENGINE_BR_PARAMETERERROR; /* "No column criterion defined" */
    }
    nmo_engine_cell_t key;
    nmo_engine_block_array_input_key(b, array, key_column, 0, &key);
    int32_t row = nmo_engine_array_find_row(engine, array, key_column, &key, 0);
    bb_deactivate_input(b, 0);
    if (row < 0) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_array_write_row(b, array, row, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Row Search (ArraySearch): the first row from First Search Row whose cell compares true. */
static int bb_row_search(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t column = bb_input_int(b, 0, 0);
    int32_t first = bb_input_int(b, 1, 0);
    int32_t op = bb_input_int(b, 2, 1); /* CKEQUAL */
    nmo_engine_cell_t key;
    nmo_engine_block_array_input_key(b, array, column, 3, &key);
    int32_t row = nmo_engine_array_find_row_op(engine, array, column, op, &key, first);
    bb_deactivate_input(b, 0);
    if (row < 0) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    bb_set_output_int(b, 0, row);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Shuffle Order (CKDataArray::RandomShuffle): each row swapped with a random one. */
static int bb_shuffle_order(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t rows = nmo_engine_array_row_count(engine, array);
    for (int32_t i = 0; i < rows; i++) {
        int32_t r = (int32_t)(nmo_engine_block_random(b) * 32768.0); /* rand() */
        nmo_engine_array_swap_rows(engine, array, i, r % rows);
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Remove Row If (ArrayRemoveIf): every row whose cell compares true, and how many. */
static int bb_remove_row_if(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t column = bb_input_int(b, 0, 0);
    int32_t op = bb_input_int(b, 1, 1); /* CKEQUAL */
    nmo_engine_cell_t key;
    nmo_engine_block_array_input_key(b, array, column, 2, &key);
    int32_t count = 0;
    for (int32_t i = 0; i != -1;) {
        i = nmo_engine_array_find_row_op(engine, array, column, op, &key, i);
        if (i != -1) {
            nmo_engine_array_remove_row(engine, array, i);
            count++;
            if (i >= nmo_engine_array_row_count(engine, array)) {
                break;
            }
        }
    }
    bb_set_output_int(b, 0, count);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, count == 0 ? 1 : 0);
    return NMO_ENGINE_BR_OK;
}

/* Value Count (ArrayValueCount): how many cells of a column compare true. */
static int bb_value_count(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t column = bb_input_int(b, 0, 1);
    nmo_engine_cell_t key;
    nmo_engine_block_array_input_key(b, array, column, 2, &key);
    int32_t op = bb_input_int(b, 1, 1); /* CKEQUAL */
    bb_set_output_int(b, 0, nmo_engine_array_count(nmo_engine_block_engine(b), array, column, op, &key));
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Test Cell (ArrayTestRow): True when the cell compares true. In stays active, as in CK. */
static int bb_test_cell(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t row = bb_input_int(b, 0, 0);
    int32_t column = bb_input_int(b, 1, 0);
    int32_t op = bb_input_int(b, 2, 1); /* CKEQUAL */
    nmo_engine_cell_t key;
    nmo_engine_block_array_input_key(b, array, column, 3, &key);
    bool holds = nmo_engine_array_test_row(nmo_engine_block_engine(b), array, row, column, op, &key);
    bb_activate_output(b, holds ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

/* Sort Rows (ArraySort): the rows by a column. */
static int bb_sort_rows(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_array_sort(nmo_engine_block_engine(b), array, bb_input_int(b, 0, 0),
                          bb_input_int(b, 1, 1) != 0);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Remove Row (ArrayRemoveLine): Removed, or Not Present for a row it does not have. */
static int bb_remove_row(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t row = bb_input_int(b, 0, 0);
    bb_deactivate_input(b, 0);
    if (row < 0 || row >= nmo_engine_array_row_count(engine, array)) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_array_remove_row(engine, array, row);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Change Value If (ArrayChangeValueIf): New Value into every cell of a column that compares true. */
static int bb_change_value_if(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t column = bb_input_int(b, 0, 0);
    int32_t op = bb_input_int(b, 1, 1); /* CKEQUAL */
    nmo_engine_cell_t key;
    nmo_engine_block_array_input_key(b, array, column, 2, &key);
    int32_t count = nmo_engine_block_array_replace_matching(b, array, column, op, &key, 3);
    bb_set_output_int(b, 0, count);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, count == 0 ? 1 : 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_remove_column(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_array_remove_column(nmo_engine_block_engine(b), array, bb_input_int(b, 0, -1));
    return NMO_ENGINE_BR_OK;
}

/*
 * Insert Column: a column of Column Type before Index (-1: after the last).
 * A parameter column takes the type of the Parameter Type input, or, when
 * that input is a Registered Parameter (as the prototype's is), the type its
 * value names. CK holds a type index there and converts it with
 * ParameterTypeToGuid; the engine holds the type GUID a file saves for it.
 * A value that is no GUID gives a column of no parameter type.
 */
static int bb_insert_column(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t at = bb_input_int(b, 0, -1);
    size_t size = 0;
    const char *name = (const char *)nmo_engine_block_input_data(b, 1, &size);
    int32_t type = bb_input_int(b, 2, CKARRAYTYPE_INT);
    nmo_guid_t param_type = type == CKARRAYTYPE_PARAMETER
        ? nmo_engine_block_read_parameter_type(b, 3) : NMO_GUID_NULL;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (nmo_engine_array_insert_column(engine, array, at, type, param_type) == NMO_OK) {
        int32_t column = at < 0 ? nmo_engine_array_column_count(engine, array) - 1 : at;
        if (name != NULL && memchr(name, '\0', size) != NULL) {
            nmo_engine_array_set_column_name(engine, array, column, name);
        }
    }
    return NMO_ENGINE_BR_OK;
}

/* Column Sum (ArraySum): the sum of an Integer or Float column. */
static int bb_column_sum(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    uint32_t sum = nmo_engine_array_sum(nmo_engine_block_engine(b), array, bb_input_int(b, 0, 0));
    nmo_engine_block_set_output_value(b, 0, &sum, sizeof(sum));
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_array_iterator_if(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t index;
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        index = 0;
    } else {
        bb_deactivate_input(b, 1);
        index = bb_output_int(b, 0) + 1;
    }
    if (index >= nmo_engine_array_row_count(engine, array)) {
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    int32_t column = bb_input_int(b, 0, 0);
    int32_t op = bb_input_int(b, 1, 1); /* CKEQUAL */
    nmo_engine_cell_t key;
    nmo_engine_block_array_input_key(b, array, column, 2, &key);
    int32_t found = nmo_engine_array_find_row_op(engine, array, column, op, &key, index);
    if (found < 0) {
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_array_write_row(b, array, found, 1);
    bb_set_output_int(b, 0, found);
    bb_activate_output(b, 1);
    return NMO_ENGINE_BR_OK;
}

/* Get Highest (ArrayGetHighest) */
static int bb_get_highest(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t row = nmo_engine_array_highest_row(nmo_engine_block_engine(b), array,
                                               bb_input_int(b, 0, 0));
    bb_set_output_int(b, 0, row);
    bb_deactivate_input(b, 0);
    if (row < 0) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_array_write_row(b, array, row, 1);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Get Lowest (ArrayGetLowest): the row of the lowest cell of the column and its cells */
static int bb_get_lowest(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t row = nmo_engine_array_lowest_row(nmo_engine_block_engine(b), array, bb_input_int(b, 0, 0));
    bb_set_output_int(b, 0, row);
    bb_deactivate_input(b, 0);
    if (row < 0) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_array_write_row(b, array, row, 1);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Get Nearest (ArrayGetNearest): the row whose cell is nearest the key input */
static int bb_get_nearest(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t column = bb_input_int(b, 0, 0);
    nmo_engine_cell_t key;
    nmo_engine_block_array_input_key(b, array, column, 1, &key);
    int32_t row = nmo_engine_array_nearest_row(nmo_engine_block_engine(b), array, column, &key);
    bb_set_output_int(b, 0, row);
    bb_deactivate_input(b, 0);
    if (row < 0 || row >= nmo_engine_array_row_count(nmo_engine_block_engine(b), array)) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_array_write_row(b, array, row, 1);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Column Operation (ArrayColumnsOperate): Result Column = Column 1 op Column 2 */
static int bb_column_operation(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_array_columns_operate(nmo_engine_block_engine(b), array, bb_input_int(b, 0, 0), bb_input_int(b, 1, 1),
                              bb_input_int(b, 2, 1), bb_input_int(b, 3, 2));
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Column Transform (ArrayColumnTransform): each cell op the value input */
static int bb_column_transform(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t column = bb_input_int(b, 0, 0);
    int32_t operation = bb_input_int(b, 1, 1);
    nmo_engine_cell_t value;
    nmo_engine_block_array_input_key(b, array, column, 2, &value);
    nmo_engine_array_column_transform(nmo_engine_block_engine(b), array, column, operation, value.value);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Column Product (ArrayProduct) */
static int bb_column_product(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    uint32_t product = nmo_engine_array_product(nmo_engine_block_engine(b), array, bb_input_int(b, 0, 0));
    nmo_engine_block_set_output_value(b, 0, &product, sizeof(product));
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * Create Group From Array (CreateGroupFromArray): the group the output holds
 * gets the objects of Entities Column whose Search Column cell compares true.
 */
static int bb_create_group_from_array(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t entities = bb_input_int(b, 0, 0), search = bb_input_int(b, 1, 0);
    int32_t op = bb_input_int(b, 2, 1); /* CKEQUAL */
    nmo_engine_cell_t key;
    nmo_engine_block_array_input_key(b, array, search, 3, &key);
    nmo_object_id_t group = (nmo_object_id_t)bb_output_int(b, 0);
    if (group == 0 || nmo_engine_group_count(nmo_engine_block_engine(b), group) < 0) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_engine_array_create_group(nmo_engine_block_engine(b), array, search, op, &key, group, entities);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, nmo_engine_group_count(nmo_engine_block_engine(b), group) == 0 ? 1 : 0);
    return NMO_ENGINE_BR_OK;
}

/* Get Column Name (ArrayGetColumnTitle); a parameter error past the columns */
static int bb_get_column_name(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t column = bb_input_int(b, 0, 0);
    if (column < 0 || column >= nmo_engine_array_column_count(nmo_engine_block_engine(b), array)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    const char *name = nmo_engine_array_column_name(nmo_engine_block_engine(b), array, column);
    name = name != NULL ? name : "";
    nmo_engine_block_set_output_value(b, 0, name, strlen(name) + 1u);
    return NMO_ENGINE_BR_OK;
}

/* Make Rows Unique (ArrayUnique) */
static int bb_make_rows_unique(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_array_unique(nmo_engine_block_engine(b), array, bb_input_int(b, 0, 0));
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Move Column (ArrayMoveColumn) */
static int bb_move_column(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_array_move_column(nmo_engine_block_engine(b), array, bb_input_int(b, 0, -1), bb_input_int(b, 1, -1));
    return NMO_ENGINE_BR_OK;
}

/* Move Row (ArrayMove): no array is no error here */
static int bb_move_row(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t array = array_target(b);
    if (array != 0) {
        nmo_engine_array_move_row(nmo_engine_block_engine(b), array, bb_input_int(b, 0, 0), bb_input_int(b, 1, 1));
    }
    return NMO_ENGINE_BR_OK;
}

/* Reverse Order (ArrayReverse) */
static int bb_reverse_order(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_array_reverse(nmo_engine_block_engine(b), array);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Swap Rows (ArraySwap): no array is no error here */
static int bb_swap_rows(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_array_swap_rows(nmo_engine_block_engine(b), array, bb_input_int(b, 0, 0), bb_input_int(b, 1, 1));
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * Set Key Row (ArraySet): the inputs, one a column, into the first row whose
 * key column cell equals the key column's input.
 */
static int bb_set_key_row(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t column = nmo_engine_array_key_column(nmo_engine_block_engine(b), array);
    if (column < 0) {
        return NMO_ENGINE_BR_PARAMETERERROR; /* "No column criterion defined" */
    }
    nmo_engine_cell_t key;
    nmo_engine_block_array_input_key(b, array, column, column, &key);
    int32_t row = nmo_engine_array_find_row(nmo_engine_block_engine(b), array, column, &key, 0);
    bb_deactivate_input(b, 0);
    if (row < 0) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_array_read_row(b, array, row, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * Array Load (ArrayLoad): the data file Filename names (the path manager's
 * data paths) into the array, as rows appended or over the rows from the
 * first, from column First Column on; File Error when it cannot be read.
 */
static int bb_array_load(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    const char *name = bb_input_c_string(b, 0);
    bool append = bb_input_int(b, 1, 1) != 0;
    int32_t column = bb_input_int(b, 2, 0);
    size_t size = 0;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    unsigned char *text = nmo_engine_read_data_file(engine, name, &size);
    bb_deactivate_input(b, 0);
    if (text == NULL) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_array_load_elements(engine, array, (const char *)text, size, append, column);
    nmo_free(nmo_engine_host_allocator(engine), text);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * Array Save (ArrayWrite): Number of Column columns from First Column into
 * the file Filename names, as the original gives the name (it completes a
 * relative name, then writes the name as it was), through the host's writer.
 * The file is written as Windows' text mode writes it, a CR before each LF;
 * Write Error without a writer or when it fails.
 */
static int bb_array_save(nmo_engine_block_t *b)
{
    nmo_object_id_t array = array_target(b);
    if (array == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    const char *name = bb_input_c_string(b, 0);
    int32_t column = bb_input_int(b, 1, 0), number = bb_input_int(b, 2, 1);
    bool append = bb_input_int(b, 3, 0) != 0;
    bb_deactivate_input(b, 0);
    bool written = nmo_engine_array_save_file(engine, array, name, column, number, append);
    bb_activate_output(b, written ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t logics_array_blocks[] = {
    {NMO_GUID_INIT(0x33b99f51, 0x07d95c45), "Get Cell", bb_get_cell, NULL, NULL},
    {NMO_GUID_INIT(0x30ed1c6d, 0x4a3b7067), "Set Cell", bb_set_cell, NULL, NULL},
    {NMO_GUID_INIT(0x33b77f41, 0x07b95c45), "Get Row", bb_get_row, NULL, NULL},
    {NMO_GUID_INIT(0x62e87901, 0x2df007dd), "Set Row", bb_set_row, NULL, NULL},
    {NMO_GUID_INIT(0x1c7e5dc6, 0x3f6423c2), "Add Row", bb_add_row, NULL, NULL},
    {NMO_GUID_INIT(0x198f0af9, 0x0268249f), "Iterator", bb_array_iterator, NULL, NULL},
    {NMO_GUID_INIT(0x6bec4be6, 0x12d64c7c), "Iterator If", bb_array_iterator_if, NULL, NULL},
    {NMO_GUID_INIT(0x35c9352f, 0x7b1a193b), "Clear Array", bb_clear_array, NULL, NULL},
    {NMO_GUID_INIT(0x0f8334ea, 0x279a40cd), "Remove Key Row", bb_remove_key_row, NULL, NULL},
    {NMO_GUID_INIT(0x49064205, 0x10e72f7a), "Get Key Row", bb_get_key_row, NULL, NULL},
    {NMO_GUID_INIT(0x78863443, 0x45af59b6), "Row Search", bb_row_search, NULL, NULL},
    {NMO_GUID_INIT(0x270f177a, 0x4ca20023), "Shuffle Order", bb_shuffle_order, NULL, NULL},
    {NMO_GUID_INIT(0x57865622, 0x662d2fee), "Remove Row If", bb_remove_row_if, NULL, NULL},
    {NMO_GUID_INIT(0x534377de, 0x75fd478a), "Value Count", bb_value_count, NULL, NULL},
    {NMO_GUID_INIT(0x4e6c6da8, 0x636904fc), "Test Cell", bb_test_cell, NULL, NULL},
    {NMO_GUID_INIT(0x6f623e68, 0x62bb5a98), "Sort Rows", bb_sort_rows, NULL, NULL},
    {NMO_GUID_INIT(0x1fa57136, 0x14310857), "Remove Row", bb_remove_row, NULL, NULL},
    {NMO_GUID_INIT(0x07253edb, 0x4d1237ed), "Change Value If", bb_change_value_if, NULL, NULL},
    {NMO_GUID_INIT(0x3f377888, 0x128a7767), "Remove Column", bb_remove_column, NULL, NULL},
    {NMO_GUID_INIT(0x05cb7802, 0x04a64a58), "Insert Column", bb_insert_column, NULL, NULL},
    {NMO_GUID_INIT(0x49124252, 0x1be909a4), "Column Sum", bb_column_sum, NULL, NULL},
    {NMO_GUID_INIT(0x46f71e13, 0x13d26f61), "Get Highest", bb_get_highest, NULL, NULL},
    {NMO_GUID_INIT(0x71b25ed7, 0x3c365a30), "Get Lowest", bb_get_lowest, NULL, NULL},
    {NMO_GUID_INIT(0x0fac60ad, 0x1bd31ac9), "Get Nearest", bb_get_nearest, NULL, NULL},
    {NMO_GUID_INIT(0x32351c65, 0x4f6916be), "Column Operation", bb_column_operation, NULL, NULL},
    {NMO_GUID_INIT(0x4f8f0dfe, 0x7c517321), "Column Transform", bb_column_transform, NULL, NULL},
    {NMO_GUID_INIT(0x39f64a9a, 0x682b721c), "Column Product", bb_column_product, NULL, NULL},
    {NMO_GUID_INIT(0x22c71529, 0x6bb265d2), "Create Group From Array", bb_create_group_from_array,
     NULL, NULL},
    {NMO_GUID_INIT(0x33b7ff41, 0x07b95c44), "Get Column Name", bb_get_column_name, NULL, NULL},
    {NMO_GUID_INIT(0x2b175818, 0x2c270b20), "Make Rows Unique", bb_make_rows_unique, NULL, NULL},
    {NMO_GUID_INIT(0x1ace1319, 0x66b112b1), "Move Column", bb_move_column, NULL, NULL},
    {NMO_GUID_INIT(0x101a62f4, 0x6e2d25f6), "Move Row", bb_move_row, NULL, NULL},
    {NMO_GUID_INIT(0x3b7d3db7, 0x519f015b), "Reverse Order", bb_reverse_order, NULL, NULL},
    {NMO_GUID_INIT(0x2ed72740, 0x406b5027), "Swap Rows", bb_swap_rows, NULL, NULL},
    {NMO_GUID_INIT(0x2fff4c63, 0x4fcb1b94), "Set Key Row", bb_set_key_row, NULL, NULL},
    {NMO_GUID_INIT(0x13bd2c64, 0x62db38e1), "Array Load", bb_array_load, NULL, NULL},
    {NMO_GUID_INIT(0x15185846, 0x41014a45), "Array Save", bb_array_save, NULL, NULL},
};

nmo_status_t bb_virtools_register_logics_array(nmo_engine_t *engine)
{
    static const bb_intrinsic_t known[] = {
        {bb_get_cell, NMO_ENGINE_INTRINSIC_GET_CELL, 0},
    };
    return bb_register_intrinsics(engine, logics_array_blocks, sizeof(logics_array_blocks) / sizeof(logics_array_blocks[0]),
                                  known, sizeof(known) / sizeof(known[0]));
}
