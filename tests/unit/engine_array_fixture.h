/* Shared DataArray test fixtures. */
#ifndef NMO_TEST_ENGINE_ARRAY_FIXTURE_H
#define NMO_TEST_ENGINE_ARRAY_FIXTURE_H

#include "engine_fixture.h"
#ifdef NMO_HAS_CHECKPOINTS
#include "../../src/engine/engine_internal.h"
#endif

#include "core/nmo_array.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/nmo_context.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_ref.h"
#include "extension/nmo_behavior_registry.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_operations.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_type_string.h"
#include "../../src/document/document_internal.h"

#include <stdio.h>

#define GUID_SET_CELL NMO_GUID(0x30ed1c6d, 0x4a3b7067)
#define GUID_ADD_ROW NMO_GUID(0x1c7e5dc6, 0x3f6423c2)
#define GUID_CHANGE_VALUE_IF NMO_GUID(0x07253edb, 0x4d1237ed)

/* Columns: Key (int), Weight (float), Name (string), Object (object). */
static inline nmo_object_id_t create_array(engine_fixture_t *f, int32_t key_column, uint32_t rows,
                                    const int32_t *keys, const float *weights,
                                    const char *const *names)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_DATAARRAY, "Table");
    nmo_dataarray_state_t *state = (nmo_dataarray_state_t *)fixture_state(f, id);
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    if (state == NULL) {
        return 0;
    }
    static const CK_ARRAYTYPE types[] = {CKARRAYTYPE_INT, CKARRAYTYPE_FLOAT, CKARRAYTYPE_STRING,
                                         CKARRAYTYPE_OBJECT};
    static const char *const column_names[] = {"Key", "Weight", "Name", "Object"};
    state->column_count = 4;
    state->column_formats = (nmo_dataarray_column_format_t *)nmo_arena_alloc(
        arena, 4 * sizeof(nmo_dataarray_column_format_t), _Alignof(nmo_dataarray_column_format_t));
    state->rows = (nmo_dataarray_row_t *)nmo_arena_alloc(
        arena, (rows > 0 ? rows : 1) * sizeof(nmo_dataarray_row_t), _Alignof(nmo_dataarray_row_t));
    if (state->column_formats == NULL || state->rows == NULL) {
        return 0;
    }
    memset(state->column_formats, 0, 4 * sizeof(nmo_dataarray_column_format_t));
    for (uint32_t c = 0; c < 4; c++) {
        state->column_formats[c].name = column_names[c];
        state->column_formats[c].type = types[c];
    }
    state->row_count = rows;
    for (uint32_t r = 0; r < rows; r++) {
        nmo_dataarray_cell_t *cells = (nmo_dataarray_cell_t *)nmo_arena_alloc(
            arena, 4 * sizeof(nmo_dataarray_cell_t), _Alignof(nmo_dataarray_cell_t));
        if (cells == NULL) {
            return 0;
        }
        memset(cells, 0, 4 * sizeof(nmo_dataarray_cell_t));
        cells[0].int_value = keys[r];
        cells[1].float_value = weights[r];
        cells[2].string_value = names[r];
        cells[3].object_ref = nmo_ref_from_id(f->owner_id);
        state->rows[r].column_count = 4;
        state->rows[r].cells = cells;
    }
    state->key_column = key_column;
    return id;
}

/* A building block on `array`: its target holds the array. */
static inline nmo_object_id_t array_block(engine_fixture_t *f, nmo_guid_t guid, const char *name,
                                   nmo_object_id_t array)
{
    nmo_object_id_t block = fixture_block(f, guid, name);
    nmo_object_id_t target = fixture_target(f, block);
    if (block != 0 && target != 0) {
        fixture_input_int(f, target, (int32_t)array);
    }
    return block;
}

static inline nmo_object_id_t add_param(engine_fixture_t *f, nmo_object_id_t block,
                                 nmo_script_edit_parameter_kind_t kind, nmo_guid_t type,
                                 const char *name)
{
    nmo_object_id_t id = 0;
    return nmo_script_edit_add_parameter(f->tx, block, kind, type, name, &id) == NMO_OK ? id : 0;
}

static const int32_t keys[] = {10, 20, 30};
static const float weights[] = {0.5f, 1.5f, 2.5f};
static const char *const names[] = {"ten", "twenty", NULL};

static inline int32_t cell_int(engine_fixture_t *f, nmo_object_id_t array, int32_t row, int32_t column)
{
    nmo_engine_cell_t cell;
    memset(&cell, 0, sizeof(cell));
    nmo_engine_array_get_cell(f->engine, array, row, column, &cell);
    return (int32_t)cell.value;
}

#endif
