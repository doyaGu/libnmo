/** @file array_ports.c Ordered data-array transfers through behavior parameters. */

#include "block_util.h"
#include "engine/sdk/nmo_engine_array.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_guids.h"

static nmo_class_id_t type_class(nmo_engine_block_t *b, nmo_guid_t type)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    const nmo_type_descriptor_t *desc = nmo_type_registry_find_by_guid(engine->types, type);
    return desc != NULL ? (nmo_class_id_t)desc->object_class_id : 0;
}

bool nmo_engine_block_array_write_cell(nmo_engine_block_t *b, nmo_object_id_t array,
    int32_t row, int32_t column, int output)
{
    if (b == NULL) return false;
    nmo_engine_t *engine = b->engine;
    nmo_engine_cell_t cell;
    if (nmo_engine_array_get_cell(engine, array, row, column, &cell) != NMO_OK) return false;
    nmo_guid_t out = nmo_engine_block_output_parameter_type(b, output);
    switch (cell.type) {
    case CKARRAYTYPE_INT:
    case CKARRAYTYPE_FLOAT:
        if (nmo_guid_equals(out, cell.type == CKARRAYTYPE_INT ? CKPGUID_INT : CKPGUID_FLOAT)) {
            nmo_engine_block_set_output_value(b, output, &cell.value, sizeof(cell.value));
        }
        break;
    case CKARRAYTYPE_STRING:
        if (nmo_guid_equals(out, CKPGUID_STRING)) {
            const char *text = cell.text != NULL ? cell.text : "";
            nmo_engine_block_set_output_value(b, output, text, strlen(text) + 1u);
        }
        break;
    case CKARRAYTYPE_OBJECT: {
        nmo_class_id_t cid = type_class(b, out);
        if (cid != 0) {
            uint32_t id = eng_is_child_class(engine, eng_object_class(engine, cell.value), cid) ? cell.value : 0;
            nmo_engine_block_set_output_value(b, output, &id, sizeof(id));
        }
        break;
    }
    case CKARRAYTYPE_PARAMETER:
        if (cell.data != NULL && (type_derives(b, cell.parameter_type, out) ||
                                  type_derives(b, out, cell.parameter_type))) {
            nmo_engine_block_set_output_value(b, output, cell.data, cell.size);
        }
        break;
    default:
        break;
    }
    return true;
}

void nmo_engine_block_array_write_row(nmo_engine_block_t *b, nmo_object_id_t array, int32_t row, int first)
{
    if (b == NULL) return;
    int32_t columns = nmo_engine_array_column_count(b->engine, array);
    for (int32_t c = 0; c < columns; c++) {
        if (!nmo_guid_is_null(nmo_engine_block_output_parameter_type(b, first + c))) {
            nmo_engine_block_array_write_cell(b, array, row, c, first + c);
        }
    }
}

/* ReadInputParameters: the inputs from `first` into row `row`, where types agree. */
void nmo_engine_block_array_read_row(nmo_engine_block_t *b, nmo_object_id_t array, int32_t row, int first)
{
    if (b == NULL) return;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    const eng_array_t *table = eng_find_array(engine, array);
    if (table == NULL || row < 0 || (size_t)row >= table->row_count) {
        return;
    }
    for (uint32_t c = 0; c < table->column_count; c++) {
        int pos = first + (int)c;
        const eng_column_t *column = &table->columns[c];
        nmo_guid_t expected;
        switch (column->type) {
        case CKARRAYTYPE_INT: expected = CKPGUID_INT; break;
        case CKARRAYTYPE_FLOAT: expected = CKPGUID_FLOAT; break;
        case CKARRAYTYPE_STRING: expected = CKPGUID_STRING; break;
        case CKARRAYTYPE_OBJECT: expected = CKPGUID_BEOBJECT; break;
        case CKARRAYTYPE_PARAMETER: expected = column->param_type; break;
        default: continue;
        }
        if (!nmo_guid_equals(nmo_engine_block_input_parameter_type(b, pos), expected)) {
            continue;
        }
        eng_param_t *source = input_source(b, pos, false);
        if (source == NULL) {
            continue;
        }
        nmo_engine_cell_t cell = {.type = column->type};
        if (column->type == CKARRAYTYPE_PARAMETER) {
            nmo_object_id_t id = nmo_engine_array_cell_parameter(engine, array, row, (int32_t)c);
            eng_param_t *dest = eng_live_value_parameter(engine, id);
            if (dest != NULL) {
                eng_param_copy(engine, dest, source, true);
                continue;
            }
        }
        eng_param_update(engine, source);
        if (column->type == CKARRAYTYPE_STRING) {
            if (eng_param_value(engine, source)->data != NULL && memchr(eng_param_value(engine, source)->data, 0, eng_param_value(engine, source)->size) != NULL) {
                cell.text = (const char *)eng_param_value(engine, source)->data;
            }
        } else if (column->type == CKARRAYTYPE_PARAMETER) {
            cell.data = eng_param_value(engine, source)->data;
            cell.size = eng_param_value(engine, source)->size;
        } else if (eng_param_value(engine, source)->data != NULL) {
            memcpy(&cell.value, eng_param_value(engine, source)->data,
                   eng_param_value(engine, source)->size < sizeof(cell.value) ? eng_param_value(engine, source)->size : sizeof(cell.value));
        }
        eng_array_store_cell(engine, array, row, (int32_t)c, &cell, false);
    }
}

/*
 * GetInputValue: input `pos` as a key for `column`; false when its type is not
 * the column's, and the key then is a zero (as the CK code leaves it).
 */
void nmo_engine_block_array_input_key(nmo_engine_block_t *b, nmo_object_id_t array, int32_t column, int pos,
                            nmo_engine_cell_t *key)
{
    if (key == NULL) return;
    memset(key, 0, sizeof(*key));
    if (b == NULL) return;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    key->type = nmo_engine_array_column_type(engine, array, column);
    nmo_guid_t in = nmo_engine_block_input_parameter_type(b, pos);
    switch (key->type) {
    case CKARRAYTYPE_INT:
        if (nmo_guid_equals(in, CKPGUID_INT)) {
            key->value = (uint32_t)get_in_int(b, pos, 0);
        }
        break;
    case CKARRAYTYPE_FLOAT:
        if (nmo_guid_equals(in, CKPGUID_FLOAT)) {
            nmo_engine_block_get_input_value(b, pos, &key->value, sizeof(key->value));
        }
        break;
    case CKARRAYTYPE_STRING:
        if (nmo_guid_equals(in, CKPGUID_STRING)) {
            key->text = input_string(b, pos);
        }
        break;
    case CKARRAYTYPE_OBJECT:
        if (nmo_guid_equals(in, CKPGUID_BEOBJECT)) {
            key->value = (uint32_t)get_in_int(b, pos, 0);
        }
        break;
    case CKARRAYTYPE_PARAMETER: {
        nmo_engine_cell_t first;
        if (nmo_engine_array_get_cell(engine, array, 0, column, &first) == NMO_OK &&
            nmo_guid_equals(in, first.parameter_type)) {
            key->data = nmo_engine_block_input_data(b, pos, &key->size);
        }
        break;
    }
    default:
        break;
    }
}

/* CKDataArray::SetElementValueFromParameter validates the cell before demand. */
static bool set_cell_from_parameter(nmo_engine_block_t *b, nmo_object_id_t array,
                                    int32_t row, int32_t column, eng_param_t *source)
{
    nmo_engine_t *engine = b->engine;
    nmo_engine_cell_t current;
    if (source == NULL || nmo_engine_array_get_cell(engine, array, row, column, &current) != NMO_OK) {
        return false;
    }

    eng_array_t *table = eng_find_array(engine, array);
    if (table->sorted && table->sort_column == column) {
        table->sorted = false;
    }
    nmo_engine_cell_t cell = {.type = current.type};
    switch (current.type) {
    case CKARRAYTYPE_STRING: {
        /* The size query uses the stored value, and the subsequent read requests an update. */
        char *text = eng_param_text(engine, source);
        if (text != NULL) {
            eng_storage_free(b->engine->host_allocator, text);
            eng_param_update(engine, source);
            text = eng_param_text(engine, source);
        }
        cell.text = text;
        nmo_engine_array_set_cell(engine, array, row, column, &cell);
        eng_storage_free(b->engine->host_allocator, text);
        break;
    }
    case CKARRAYTYPE_PARAMETER: {
        nmo_object_id_t id = nmo_engine_array_cell_parameter(engine, array, row, column);
        eng_param_t *dest = eng_live_value_parameter(engine, id);
        if (dest != NULL) {
            eng_param_copy(engine, dest, source, true);
        } else if (type_derives(b, source->type, current.parameter_type) ||
                   type_derives(b, current.parameter_type, source->type)) {
            eng_param_update(engine, source);
            cell.data = eng_param_value(engine, source)->data;
            cell.size = eng_param_value(engine, source)->size;
            nmo_engine_array_set_cell(engine, array, row, column, &cell);
        }
        break;
    }
    default:
        eng_param_update(engine, source);
        if (eng_param_value(engine, source)->data != NULL) {
            memcpy(&cell.value, eng_param_value(engine, source)->data,
                   eng_param_value(engine, source)->size < sizeof(cell.value) ? eng_param_value(engine, source)->size : sizeof(cell.value));
            nmo_engine_array_set_cell(engine, array, row, column, &cell);
        }
        break;
    }
    return true;
}

bool nmo_engine_block_array_read_cell(nmo_engine_block_t *block, nmo_object_id_t array,
    int32_t row, int32_t column, int input)
{
    return block != NULL && set_cell_from_parameter(block, array, row, column, input_source(block, input, false));
}

int32_t nmo_engine_block_array_replace_matching(nmo_engine_block_t *block, nmo_object_id_t array,
    int32_t column, int32_t op, const nmo_engine_cell_t *key, int input)
{
    if (block == NULL || key == NULL) return 0;
    eng_param_t *source = input_source(block, input, false);
    int32_t count = 0;
    for (int32_t row = 0; row != -1;) {
        row = nmo_engine_array_find_row_op(block->engine, array, column, op, key, row);
        if (row != -1) {
            set_cell_from_parameter(block, array, row++, column, source);
            count++;
        }
    }
    return count;
}
