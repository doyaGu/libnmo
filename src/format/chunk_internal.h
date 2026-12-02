/**
 * @file chunk_internal.h
 * @brief Internal helpers shared across chunk implementation files.
 */

#ifndef NMO_CHUNK_INTERNAL_H
#define NMO_CHUNK_INTERNAL_H

#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "core/nmo_utils.h"
#include <stddef.h>
#include <stdint.h>

#define ALIGN_4(x) nmo_align_dword(x)

static inline uint32_t *nmo_chunk_get_data_u32(nmo_chunk_t *chunk) {
    return NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
}

static inline int nmo_chunk_dword_range_fits(size_t start, size_t count, size_t total) {
    return start <= total && count <= total - start;
}

static inline int nmo_chunk_array_state_is_valid(const nmo_chunk_array_t *array,
                                                 size_t element_size) {
    if (array == NULL) {
        return 0;
    }
    if (array->count == 0) {
        return 1;
    }
    return array->data != NULL &&
           array->count <= array->capacity &&
           array->count <= SIZE_MAX / element_size;
}

void nmo_chunk_init_storage(nmo_chunk_t *chunk, nmo_arena_t *arena);

uint32_t nmo_chunk_compute_option_flags(const nmo_chunk_t *chunk);

nmo_status_t nmo_chunk_validate_offset_list(const nmo_chunk_t *chunk,
                                            const nmo_chunk_array_t *list,
                                            const char *label);

#endif /* NMO_CHUNK_INTERNAL_H */
