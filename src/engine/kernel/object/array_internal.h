/**
 * @file array_internal.h
 * @brief Internal helpers shared across data array and group translation units.
 */

#ifndef ENG_KERNEL_OBJECT_ARRAY_INTERNAL_H
#define ENG_KERNEL_OBJECT_ARRAY_INTERNAL_H

#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_array.h"

#include "format/nmo_chunk_api.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_deserialize_context.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_ref.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"
#include "core/nmo_allocator_util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


static inline eng_cell_t *eng_array_cell(const eng_array_t *array, size_t row, size_t column)
{
    return &array->cells[row * array->column_count + column];
}

void eng_cell_retire(nmo_engine_t *engine, const eng_column_t *column, eng_cell_t *cell);
eng_cell_t eng_cell_view(const nmo_engine_t *engine, const eng_cell_t *cell);
eng_cell_t *eng_lookup_cell(const nmo_engine_t *engine, nmo_object_id_t array_id,
                            int32_t row, int32_t column, const eng_array_t **out_array);
bool eng_cell_param(const nmo_engine_t *engine, const eng_cell_t *cell, eng_param_t *out);
bool eng_reserve_array_retirements(nmo_engine_t *engine, const eng_array_t *array,
                                   int32_t row, int32_t column);
bool eng_cell_load_param_chunk(nmo_engine_t *engine, const eng_module_t *module,
                               const eng_column_t *column, const nmo_chunk_t *src,
                               eng_cell_t *cell, bool *out_loaded);

#endif /* ENG_KERNEL_OBJECT_ARRAY_INTERNAL_H */
