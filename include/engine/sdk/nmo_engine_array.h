/** @file nmo_engine_array.h Runtime data-array transformations and parameter transfers. */

#ifndef NMO_ENGINE_ARRAY_H
#define NMO_ENGINE_ARRAY_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_ARRAY_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_ARRAY_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

NMO_API int32_t nmo_engine_array_lowest_row(const nmo_engine_t *engine, nmo_object_id_t array_id, int32_t column);
/** Create a runtime DataArray object, register it, and insert it into the current scene. */
NMO_API nmo_object_id_t nmo_engine_array_create(nmo_engine_t *engine, const char *name,
                                                uint32_t scene_flags);
NMO_API int32_t nmo_engine_array_nearest_row(const nmo_engine_t *engine, nmo_object_id_t array_id,
                              int32_t column, const nmo_engine_cell_t *key);
NMO_API void nmo_engine_array_columns_operate(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t c1,
                               int32_t op, int32_t c2, int32_t cr);
NMO_API void nmo_engine_array_column_transform(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t column,
                                int32_t op, uint32_t value);
NMO_API uint32_t nmo_engine_array_product(const nmo_engine_t *engine, nmo_object_id_t array_id, int32_t column);
NMO_API void nmo_engine_array_unique(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t column);
NMO_API void nmo_engine_array_move_row(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t from, int32_t to);
NMO_API void nmo_engine_array_move_column(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t from,
                           int32_t to);
NMO_API void nmo_engine_array_reverse(nmo_engine_t *engine, nmo_object_id_t array_id);
NMO_API void nmo_engine_array_load_elements(nmo_engine_t *engine, nmo_object_id_t array_id, const char *text,
                             size_t size, bool append, int32_t column);
NMO_API void nmo_engine_array_create_group(nmo_engine_t *engine, nmo_object_id_t array_id, int32_t mc,
                            int32_t op, const nmo_engine_cell_t *key, nmo_object_id_t group_id,
                            int32_t ec);

/** Save selected array columns through the host writer, optionally appending to its file. */
NMO_API bool nmo_engine_array_save_file(nmo_engine_t *engine, nmo_object_id_t array,
    const char *name, int32_t column, int32_t number, bool append);

/** Transfer a cell or an ordered row between data-array storage and block parameters. */
NMO_API bool nmo_engine_block_array_write_cell(nmo_engine_block_t *block, nmo_object_id_t array,
    int32_t row, int32_t column, int output);
NMO_API void nmo_engine_block_array_write_row(nmo_engine_block_t *block, nmo_object_id_t array,
    int32_t row, int first_output);
NMO_API bool nmo_engine_block_array_read_cell(nmo_engine_block_t *block, nmo_object_id_t array,
    int32_t row, int32_t column, int input);
NMO_API void nmo_engine_block_array_read_row(nmo_engine_block_t *block, nmo_object_id_t array,
    int32_t row, int first_input);
/** Read a compatible parameter as a lookup key, borrowing any string or parameter bytes. */
NMO_API void nmo_engine_block_array_input_key(nmo_engine_block_t *block, nmo_object_id_t array,
    int32_t column, int input, nmo_engine_cell_t *key);
NMO_API int32_t nmo_engine_block_array_replace_matching(nmo_engine_block_t *block, nmo_object_id_t array,
    int32_t column, int32_t op, const nmo_engine_cell_t *key, int input);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_ARRAY_H */
