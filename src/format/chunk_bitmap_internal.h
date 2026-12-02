/**
 * @file chunk_bitmap_internal.h
 * @brief Internal helpers shared across chunk bitmap read/write modules.
 */

#ifndef NMO_CHUNK_BITMAP_INTERNAL_H
#define NMO_CHUNK_BITMAP_INTERNAL_H

#include "format/nmo_chunk_api.h"
#include "format/nmo_image_codec.h"
#include "core/nmo_utils.h"

static inline nmo_chunk_parser_state_t *nmo_chunk_bitmap_get_state(nmo_chunk_t *chunk) {
    return chunk ? (nmo_chunk_parser_state_t *)chunk->parser_state : NULL;
}

static inline nmo_status_t nmo_chunk_bitmap_make_error(nmo_error_code_t code,
                                                       const char *message) {
    nmo_last_error_setf(code, NMO_SEVERITY_ERROR, __FILE__, __LINE__, "%s", message);
    return code;
}

static inline nmo_status_t nmo_chunk_bitmap_cleanup_arena(nmo_arena_t *scratch,
                                                          nmo_status_t result) {
    if (scratch) {
        nmo_arena_destroy(scratch);
    }
    if (result == NMO_OK) {
        nmo_last_error_clear();
    }
    return result;
}

#define NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch) \
    do { \
        if ((result) != NMO_OK) { \
            return nmo_chunk_bitmap_cleanup_arena((scratch), (result)); \
        } \
    } while (0)

#endif /* NMO_CHUNK_BITMAP_INTERNAL_H */
