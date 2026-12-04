/** @file array_ops.c Data array row queries, sorting, transforms and text I/O. */

#include "array_internal.h"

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
    eng_cell_t *moving =
        width > 0 ? (eng_cell_t *)eng_storage_alloc(engine->host_allocator, width * sizeof(eng_cell_t))
                  : NULL;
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
    eng_storage_free(engine->host_allocator, moving);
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
    if (!eng_reserve_array_retirements(engine, array, row, -1)) return NMO_ERR_NOMEM;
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
    if (!eng_reserve_array_retirements(engine, array, -1, -1)) return NMO_ERR_NOMEM;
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
static void eng_move_item(nmo_allocator_t *scratch, uint8_t *items, size_t width, size_t count,
                          size_t from, size_t to)
{
    size_t insert = to;
    if (from < to) {
        --insert;
    }
    uint8_t *moving = (uint8_t *)eng_storage_alloc(scratch, width);
    if (moving == NULL) {
        return;
    }
    memcpy(moving, items + from * width, width);
    memmove(items + from * width, items + (from + 1u) * width, (count - from - 1u) * width);
    memmove(items + (insert + 1u) * width, items + insert * width, (count - 1u - insert) * width);
    memcpy(items + insert * width, moving, width);
    eng_storage_free(scratch, moving);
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
    eng_move_item(engine->host_allocator, (uint8_t *)array->cells,
                  array->column_count * sizeof(eng_cell_t), (size_t)rows, (size_t)from,
                  to < 0 ? (size_t)rows : (size_t)to);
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
    eng_move_item(engine->host_allocator, (uint8_t *)array->columns, sizeof(eng_column_t),
                  (size_t)columns, (size_t)from, dest);
    for (size_t r = 0; r < array->row_count; r++) {
        eng_move_item(engine->host_allocator, (uint8_t *)eng_array_cell(array, r, 0),
                      sizeof(eng_cell_t), (size_t)columns, (size_t)from, dest);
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
                char *copy_text = eng_storage_strdup(engine->world_allocator, token);
                if (copy_text != NULL) {
                    eng_storage_free(engine->world_allocator, cell->text);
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
                    if (eng_param_set_text(engine, &param, token) == NMO_OK && eng_param_value(engine, &param)->size > 0) {
                        eng_storage_free(engine->world_allocator, cell->data);
                        cell->data = eng_param_value(engine, &param)->data;
                        cell->size = eng_param_value(engine, &param)->size;
                        eng_param_value(engine, &param)->data = NULL;
                    }
                }
                eng_param_release_data(engine, &param);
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
static bool eng_text_append(nmo_allocator_t *scratch, char **buffer, size_t *length,
                            size_t *capacity, const char *text)
{
    size_t add = strlen(text);
    if (!nmo_storage_reserve(scratch, (void **)buffer, capacity, *length + add + 1u, 1u)) {
        return false;
    }
    memcpy(*buffer + *length, text, add + 1u);
    *length += add;
    return true;
}

/* A formatted number as an exact-size heap string */
static char *eng_number_text(nmo_allocator_t *scratch, bool real, uint32_t value)
{
    float f;
    memcpy(&f, &value, sizeof(f));
    return real ? nmo_alloc_printf(scratch, "%g", (double)f)
                : nmo_alloc_printf(scratch, "%d", (int32_t)value);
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
    if (!eng_text_append(engine->host_allocator, &buffer, &length, &capacity, "")) {
        return NULL;
    }
    for (size_t r = 0; array != NULL && r < array->row_count; r++) {
        for (int32_t c = column; c < column + number; c++) {
            if (c > column &&
                !eng_text_append(engine->host_allocator, &buffer, &length, &capacity, "\t")) {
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
                owned = eng_number_text(engine->host_allocator,
                                        array->columns[c].type == CKARRAYTYPE_FLOAT, cell->value);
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
                eng_param_release_data(engine, &param);
                break;
            }
            default:
                break;
            }
            bool ok = eng_text_append(engine->host_allocator, &buffer, &length, &capacity,
                                      owned != NULL ? owned : text != NULL ? text : "");
            eng_storage_free(engine->host_allocator, owned);
            if (!ok) {
                goto fail;
            }
        }
        if (!eng_text_append(engine->host_allocator, &buffer, &length, &capacity, "\n")) {
            goto fail;
        }
    }
    *out_size = length;
    return buffer;
fail:
    eng_storage_free(engine->host_allocator, buffer);
    return NULL;
}

/* The cells laid out again for `columns` columns; `map[c]` is the old column of new column c, or -1. */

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


bool nmo_engine_array_save_file(nmo_engine_t *engine, nmo_object_id_t array, const char *name,
    int32_t column, int32_t number, bool append)
{
    if (engine == NULL) return false;
    size_t size = 0;
    char *rows = eng_array_write_elements(engine, array, column, number, &size);
    size_t old_size = 0;
    unsigned char *old =
        append && name != NULL ? eng_read_file(engine, engine->host_allocator, name, &old_size) : NULL;
    size_t lines = 0;
    for (size_t i = 0; rows != NULL && i < size; i++) {
        lines += rows[i] == '\n';
    }
    char *file = rows != NULL
        ? (char *)eng_storage_alloc(engine->host_allocator, old_size + size + lines + 1u)
        : NULL;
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
        eng_enter_callback_scope(engine);
        written = engine->host.write_file(engine->host.write_file_user_data, name, file, at) == NMO_OK;
        eng_leave_callback_scope(engine);
    }
    eng_storage_free(engine->host_allocator, file);
    eng_storage_free(engine->host_allocator, old);
    eng_storage_free(engine->host_allocator, rows);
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

bool eng_cell_load_param_chunk(nmo_engine_t *engine, const eng_module_t *module,
                               const eng_column_t *column, const nmo_chunk_t *src,
                               eng_cell_t *cell, bool *out_loaded)
{
    *out_loaded = false;
    nmo_arena_t *arena = nmo_arena_create(engine->host_allocator, 4096u);
    if (arena == NULL) return false;
    nmo_chunk_t *clone = nmo_chunk_clone(src, arena);
    nmo_parameterout_state_t pout = {0};
    bool ok = clone != NULL;
    if (ok && nmo_parameterout_vtable.create(&pout, NULL, NULL) == NMO_OK) {
        const nmo_type_runtime_t rt = {.types = engine->types, .ops = engine->operations_registry};
        nmo_deserialize_context_t dctx = nmo_deserialize_context_create(arena, NULL, &rt, 0u);
        bool own_ids = (clone->chunk_options & NMO_CHUNK_OPTION_FILE) == 0u;
        if (nmo_chunk_start_read(clone) == NMO_OK &&
            nmo_parameterout_deserialize(&pout, clone, NULL, &dctx) == NMO_OK) {
            nmo_guid_t guid = !nmo_guid_is_null(pout.base.type_guid)
                ? pout.base.type_guid : column->param_type;
            uint8_t *data = NULL;
            uint32_t size = 0u;
            if (pout.base.mode == CKPARAM_MODE_OBJECT && own_ids) {
                data = eng_storage_calloc(engine->world_allocator, 1u, sizeof(uint32_t));
                ok = data != NULL;
                if (ok) {
                    nmo_object_id_t eid = eng_resolve_saved_ref(
                        module, ENG_SAVED_REFS_EMBEDDED_FILE_ID, &pout.base.object_ref);
                    uint32_t raw = (uint32_t)eid;
                    memcpy(data, &raw, sizeof(raw));
                    size = sizeof(raw);
                }
            } else if (nmo_guid_equals(guid, CKPGUID_2DCURVE)) {
                ok = eng_curve_value(engine->world_allocator, &pout.base, &data, &size);
            } else if (nmo_guid_equals(guid, CKPGUID_OBJECTARRAY)) {
                ok = eng_collection_state_bytes(
                    engine->world_allocator, module, &pout.base, own_ids, false, &data, &size);
            } else {
                ok = eng_parameter_state_bytes(
                    engine->world_allocator, module, 0u, &pout.base,
                    eng_type_size(engine, guid), &data, &size);
            }
            if (ok) {
                *cell = (eng_cell_t){.data = data, .size = size, .param_type = guid};
                *out_loaded = true;
            }
        }
        nmo_parameterout_vtable.destroy(&pout, NULL, NULL);
    }
    nmo_arena_destroy(arena);
    return ok;
}
