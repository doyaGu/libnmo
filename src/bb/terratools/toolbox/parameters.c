/** @file parameters.c TT Toolbox parameters blocks. */

#include "blocks.h"
#include "core/nmo_allocator_util.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "type/nmo_object_guids.h"

/*
 * TT_SplitString: the parts of Text between Delimiters (" " when none) into
 * the outputs after Elements Found, each as its output's type reads text.
 */
int tt_toolbox_split_string(nmo_engine_block_t *b)
{
    nmo_allocator_t *alloc = nmo_engine_host_allocator(nmo_engine_block_engine(b));
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    const char *text = bb_input_c_string(b, 0);
    if (text == NULL) {
        return NMO_ENGINE_BR_OK;
    }
    const char *delimiter = bb_input_c_string(b, 1);
    if (delimiter == NULL || delimiter[0] == '\0') {
        delimiter = " ";
    }
    size_t delimiter_length = strlen(delimiter);
    int outputs = nmo_engine_block_output_parameter_count(b);
    int32_t elements = 0;
    const char *rest = text;
    for (const char *p = strstr(rest, delimiter); p != NULL; p = strstr(p + delimiter_length, delimiter)) {
        if (p != rest) {
            if (++elements >= outputs) {
                break;
            }
            size_t length = (size_t)(p - rest);
            char *token = (char *)nmo_alloc(alloc, length + 1u, 0u);
            if (token == NULL) {
                break;
            }
            memcpy(token, rest, length);
            token[length] = '\0';
            nmo_engine_block_set_output_text(b, elements, token);
            nmo_free(alloc, token);
        }
        rest = p + delimiter_length;
    }
    if (rest[0] != '\0' && ++elements < outputs) {
        nmo_engine_block_set_output_text(b, elements, rest);
    }
    nmo_engine_block_set_output_value(b, 0, &elements, sizeof(elements));
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_Counter: Initialize sets the count to Start (Min when Start is outside
 * [Min, Max]); Count Up and Count Down step it, wrapping around [Min, Max].
 * The count in the local and the output, each call.
 */
int tt_toolbox_counter(nmo_engine_block_t *b)
{
    int32_t start = bb_input_int(b, 0, 0), min = bb_input_int(b, 1, 0), max = bb_input_int(b, 2, 9);
    int32_t count = bb_local_int(b, 0, 0);
    if (start < min || start > max) {
        start = min; /* "TT Counter: Start value out of range" */
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        count = start;
        bb_activate_output(b, 0);
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        if (++count > max) {
            count = min;
        }
        bb_activate_output(b, 1);
    }
    if (bb_input_active(b, 2)) {
        bb_deactivate_input(b, 2);
        if (--count < min) {
            count = max;
        }
        bb_activate_output(b, 2);
    }
    bb_set_local_int(b, 0, count);
    nmo_engine_block_set_output_value(b, 0, &count, sizeof(count));
    return NMO_ENGINE_BR_OK;
}

/* TT Find SubString: the first String input the Object's name holds (its output and rank), else None */
int tt_toolbox_find_substring(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_object_id_t object = nmo_engine_block_get_input_object(b, 0);
    const char *name = object != 0 ? nmo_engine_object_name(nmo_engine_block_engine(b), object) : NULL;
    int count = nmo_engine_block_input_parameter_count(b);
    for (int32_t i = 1; i < count; i++) {
        const char *text = bb_input_c_string(b, i);
        if (name != NULL && text != NULL && strstr(name, text) != NULL) {
            bb_activate_output(b, i);
            bb_set_output_int(b, 0, i);
            return NMO_ENGINE_BR_OK;
        }
    }
    bb_activate_output(b, 0);
    bb_set_output_int(b, 0, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_SearchRow: the first row of the target array whose cell in Search
 * Column equals Search Value, when the value's type fits the column's (else
 * it looks for an empty key); none for a column of another type.
 */
int tt_toolbox_search_row(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t array = nmo_engine_block_target(b);
    if (array == 0 || nmo_engine_array_row_count(engine, array) < 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t column = bb_input_int(b, 0, 0);
    nmo_guid_t in = nmo_engine_block_input_parameter_type(b, 1);
    nmo_engine_cell_t key;
    memset(&key, 0, sizeof(key));
    key.type = nmo_engine_array_column_type(engine, array, column);
    switch (key.type) {
    case CKARRAYTYPE_INT:
    case CKARRAYTYPE_FLOAT:
    case CKARRAYTYPE_OBJECT: {
        nmo_guid_t fits = key.type == CKARRAYTYPE_INT ? CKPGUID_INT : key.type == CKARRAYTYPE_FLOAT ? CKPGUID_FLOAT
                                                                                                  : CKPGUID_BEOBJECT;
        if (nmo_guid_equals(in, fits)) {
            nmo_engine_block_get_input_value(b, 1, &key.value, sizeof(key.value));
        }
        break;
    }
    case CKARRAYTYPE_STRING:
        if (nmo_guid_equals(in, CKPGUID_STRING)) {
            key.text = bb_input_c_string(b, 1);
        }
        break;
    case CKARRAYTYPE_PARAMETER: {
        nmo_engine_cell_t first;
        if (nmo_engine_array_get_cell(engine, array, 0, column, &first) == NMO_OK &&
            nmo_guid_equals(in, first.parameter_type)) {
            key.data = nmo_engine_block_input_data(b, 1, &key.size);
        }
        break;
    }
    default:
        return NMO_ENGINE_BR_OK; /* "Wrong valuetype" */
    }
    bb_set_output_int(b, 0, nmo_engine_array_find_row(engine, array, column, &key, 0));
    return NMO_ENGINE_BR_OK;
}

/* TT_ParameterMapper: each active input's integer picks an output (one past None), None out of range */
int tt_toolbox_parameter_mapper(nmo_engine_block_t *b)
{
    int inputs = nmo_engine_block_input_count(b), outputs = nmo_engine_block_output_count(b);
    for (int i = 0; i < inputs; i++) {
        if (!bb_input_active(b, i)) {
            continue;
        }
        bb_deactivate_input(b, i);
        int32_t value = bb_input_int(b, i, 0);
        bb_activate_output(b, value < 0 || value >= outputs - 1 ? 0 : value + 1);
    }
    return NMO_ENGINE_BR_OK;
}

int tt_toolbox_replace_input_parameter(nmo_engine_block_t *b)
{
    nmo_object_id_t from = nmo_engine_block_get_input_object(b, 0);
    nmo_object_id_t to = nmo_engine_block_get_input_object(b, 2);
    const char *from_name = bb_input_c_string(b, 1);
    const char *to_name = bb_input_c_string(b, 3);
    return nmo_engine_replace_named_input_sources(nmo_engine_block_engine(b), from, from_name, to, to_name)
        ? NMO_ENGINE_BR_OK : NMO_ENGINE_BR_PARAMETERERROR;
}

int tt_toolbox_write_back(nmo_engine_block_t *b)
{
    nmo_engine_block_write_back(b, 0, 1);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}
