/**
 * @file chunk.c
 * @brief CKStateChunk lifecycle, array storage, and parser state management.
 */

#include "chunk_internal.h"
#include "chunk_serialization_internal.h"
#include "format/nmo_chunk_context.h"
#include "format/nmo_id_remap.h"
#include "../core/arena_internal.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

nmo_status_t nmo_chunk_array_reserve(nmo_chunk_array_t *array,
                                     nmo_arena_t *arena,
                                     size_t element_size,
                                     size_t capacity) {
    if (array == NULL || arena == NULL || element_size == 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid chunk array reserve arguments");
    }
    if (capacity <= array->capacity) {
        NMO_RETURN_OK();
    }
    size_t bytes = 0;
    if (!nmo_safe_mul_size(capacity, element_size, &bytes)) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Chunk array size overflow");
    }
    /* Grows in place while the array is the arena's latest allocation. */
    void *data = nmo_arena_grow(arena, array->data, array->capacity * element_size,
                                array->count * element_size, bytes,
                                element_size >= 8 ? 8 : 4);
    if (data == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to allocate chunk array");
    }
    array->data = data;
    array->capacity = capacity;
    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_array_ensure_space(nmo_chunk_array_t *array,
                                          nmo_arena_t *arena,
                                          size_t element_size,
                                          size_t additional) {
    if (array == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid chunk array argument");
    }
    if (additional > SIZE_MAX - array->count) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Chunk array size overflow");
    }
    const size_t required = array->count + additional;
    if (required <= array->capacity) {
        NMO_RETURN_OK();
    }
    /* Start with 4, then double. */
    size_t capacity = array->capacity == 0 ? 4 : array->capacity;
    while (capacity < required) {
        if (capacity > SIZE_MAX / 2) {
            capacity = required;
            break;
        }
        capacity *= 2;
    }
    return nmo_chunk_array_reserve(array, arena, element_size, capacity);
}

nmo_status_t nmo_chunk_array_resize(nmo_chunk_array_t *array,
                                    nmo_arena_t *arena,
                                    size_t element_size,
                                    size_t count) {
    if (array == NULL || element_size == 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid chunk array resize arguments");
    }
    if (count <= array->count) {
        array->count = count;
        NMO_RETURN_OK();
    }
    nmo_status_t result = nmo_chunk_array_ensure_space(
        array, arena, element_size, count - array->count);
    if (result != NMO_OK) {
        return result;
    }
    memset((uint8_t *)array->data + array->count * element_size, 0,
           (count - array->count) * element_size);
    array->count = count;
    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_array_append(nmo_chunk_array_t *array,
                                    nmo_arena_t *arena,
                                    size_t element_size,
                                    const void *element) {
    if (element == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid chunk array append arguments");
    }
    nmo_status_t result = nmo_chunk_array_ensure_space(array, arena, element_size, 1);
    if (result != NMO_OK) {
        return result;
    }
    memcpy((uint8_t *)array->data + array->count * element_size, element, element_size);
    array->count++;
    NMO_RETURN_OK();
}

/* An empty chunk whose arrays take their memory from `arena`. */
void nmo_chunk_init_storage(nmo_chunk_t *chunk, nmo_arena_t *arena) {
    /* Initialize all fields to 0/NULL */
    memset(chunk, 0, sizeof(nmo_chunk_t));

    /* Set defaults */
    chunk->chunk_version = NMO_CHUNK_VERSION4;
    chunk->owns_data = 1;
    chunk->arena = arena;
    chunk->file_context = NULL;
}

/**
 * Create empty chunk
 */
nmo_chunk_t *nmo_chunk_create(nmo_arena_t *arena) {
    if (!arena) {
        return NULL;
    }

    nmo_chunk_t *chunk = nmo_arena_alloc(arena, sizeof(nmo_chunk_t), sizeof(void *));
    if (!chunk) {
        return NULL;
    }
    nmo_chunk_init_storage(chunk, arena);
    return chunk;
}


/**
 * Destroy chunk
 */
void nmo_chunk_destroy(nmo_chunk_t *chunk) {
    /* Since we use arena allocation, this is mostly a no-op.
     * The arena itself will handle cleanup when destroyed.
     * We just mark it as unused for safety.
     */
    (void) chunk;
}

static nmo_chunk_t *chunk_clone_recursive(const nmo_chunk_t *src,
                                          nmo_arena_t *arena,
                                          uint32_t depth) {
    if (src == NULL || arena == NULL) {
        return NULL;
    }
    if (depth >= NMO_CHUNK_MAX_SUBCHUNK_DEPTH) {
        nmo_last_error_setf(NMO_ERR_CORRUPT, NMO_SEVERITY_ERROR,
                            __FILE__, __LINE__,
                            "Cannot clone chunk exceeding maximum sub-chunk depth");
        return NULL;
    }
    if (!nmo_chunk_array_state_is_valid(&src->data, sizeof(uint32_t)) ||
        !nmo_chunk_array_state_is_valid(&src->ids, sizeof(uint32_t)) ||
        !nmo_chunk_array_state_is_valid(&src->chunk_refs, sizeof(uint32_t)) ||
        !nmo_chunk_array_state_is_valid(&src->managers, sizeof(uint32_t)) ||
        !nmo_chunk_array_state_is_valid(&src->chunks, sizeof(nmo_chunk_t *))) {
        nmo_last_error_setf(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                            __FILE__, __LINE__,
                            "Cannot clone malformed chunk state");
        return NULL;
    }

    nmo_chunk_t *clone = nmo_chunk_create(arena);
    if (clone == NULL) {
        return NULL;
    }

    // Copy basic fields
    clone->class_id = src->class_id;
    clone->data_version = src->data_version;
    clone->chunk_version = src->chunk_version;
    clone->chunk_class_id = src->chunk_class_id;
    clone->chunk_options = src->chunk_options;
    const nmo_chunk_file_context_t *override_ctx =
        (const nmo_chunk_file_context_t *)nmo_arena_clone_file_context(arena);
    clone->file_context =
        (override_ctx != NULL &&
         (src->file_context != NULL || (src->chunk_options & NMO_CHUNK_OPTION_FILE) != 0))
            ? override_ctx
            : src->file_context;
    clone->uncompressed_size = src->uncompressed_size;
    clone->compressed_size = src->compressed_size;
    clone->is_compressed = src->is_compressed;
    clone->unpack_size = src->unpack_size;

    if (src->data.count > 0) {
        nmo_status_t result = nmo_chunk_array_reserve(&clone->data, clone->arena, sizeof(uint32_t), src->data.count);
        NMO_RETURN_NULL_IF_ERROR(result);
        clone->data.count = src->data.count;
        memcpy(clone->data.data, src->data.data, src->data.count * sizeof(uint32_t));
    }

    if (src->ids.count > 0) {
        nmo_status_t result = nmo_chunk_array_reserve(&clone->ids, clone->arena, sizeof(uint32_t), src->ids.count);
        NMO_RETURN_NULL_IF_ERROR(result);
        clone->ids.count = src->ids.count;
        memcpy(clone->ids.data, src->ids.data, src->ids.count * sizeof(uint32_t));
    }

    if (src->chunk_refs.count > 0) {
        nmo_status_t result = nmo_chunk_array_reserve(&clone->chunk_refs, clone->arena, sizeof(uint32_t), src->chunk_refs.count);
        NMO_RETURN_NULL_IF_ERROR(result);
        clone->chunk_refs.count = src->chunk_refs.count;
        memcpy(clone->chunk_refs.data, src->chunk_refs.data, src->chunk_refs.count * sizeof(uint32_t));
    }

    if (src->managers.count > 0) {
        nmo_status_t result = nmo_chunk_array_reserve(&clone->managers, clone->arena, sizeof(uint32_t), src->managers.count);
        NMO_RETURN_NULL_IF_ERROR(result);
        clone->managers.count = src->managers.count;
        memcpy(clone->managers.data, src->managers.data, src->managers.count * sizeof(uint32_t));
    }

    if (src->chunks.count > 0) {
        nmo_status_t result = nmo_chunk_array_reserve(&clone->chunks, clone->arena, sizeof(nmo_chunk_t *), src->chunks.count);
        NMO_RETURN_NULL_IF_ERROR(result);
        clone->chunks.count = src->chunks.count;

        nmo_chunk_t **src_chunks = NMO_ARENA_ARRAY_DATA(nmo_chunk_t*, &src->chunks);
        nmo_chunk_t **dst_chunks = NMO_ARENA_ARRAY_DATA(nmo_chunk_t*, &clone->chunks);

        for (size_t i = 0; i < src->chunks.count; i++) {
            if (src_chunks[i] != NULL) {
                dst_chunks[i] = chunk_clone_recursive(src_chunks[i], arena, depth + 1u);
                if (dst_chunks[i] == NULL) {
                    return NULL;
                }
            } else {
                dst_chunks[i] = NULL;
            }
        }
    }

    return clone;
}

static bool encode_file_mode_id(const nmo_chunk_file_context_t *file_ctx,
                                uint32_t raw,
                                uint32_t *out_encoded) {
    if (raw == 0u) {
        *out_encoded = NMO_OBJECT_ID_INVALID;
        return true;
    }
    nmo_object_id_t unresolved_raw = NMO_OBJECT_ID_NONE;
    if (file_ctx->ref_tokens != NULL &&
        file_ctx->ref_tokens->get_raw(file_ctx->ref_tokens->owner, (nmo_object_id_t)raw, &unresolved_raw)) {
        *out_encoded = (uint32_t)unresolved_raw;
        return true;
    }
    nmo_object_id_t file_id = 0;
    if (nmo_id_remap_lookup_id(file_ctx->runtime_to_file, (nmo_object_id_t)raw, &file_id) != NMO_OK) {
        return false;
    }
    *out_encoded = (uint32_t)file_id;
    return true;
}

nmo_chunk_t *nmo_chunk_clone_to_file_mode(const nmo_chunk_t *canonical,
                                          const struct nmo_chunk_file_context *file_ctx,
                                          nmo_arena_t *arena) {
    if (canonical == NULL || file_ctx == NULL || file_ctx->runtime_to_file == NULL || arena == NULL) {
        return NULL;
    }
    if (canonical->chunk_version < NMO_CHUNK_VERSION1 ||
        (canonical->chunk_options & NMO_CHUNK_OPTION_FILE) == 0u ||
        canonical->chunks.count != 0u ||
        canonical->chunk_refs.count != 0u ||
        canonical->managers.count != 0u ||
        canonical->parser_state == NULL ||
        (canonical->chunk_options & NMO_CHUNK_DONTDELETE_PARSER) != 0u) {
        return NULL;
    }
    const nmo_chunk_parser_state_ext_t *ext =
        (const nmo_chunk_parser_state_ext_t *)canonical->parser_state;
    if ((ext->write_flags & NMO_CHUNK_WRITE_FLAG_NON_ID_FILE_CTX) != 0u) {
        return NULL;
    }
    if (!nmo_chunk_array_state_is_valid(&canonical->data, sizeof(uint32_t)) ||
        !nmo_chunk_array_state_is_valid(&canonical->ids, sizeof(uint32_t))) {
        return NULL;
    }

    const size_t data_count = canonical->data.count;
    const size_t ids_count = canonical->ids.count;
    const uint32_t *src_data = data_count > 0 ? NMO_ARENA_ARRAY_DATA(uint32_t, &canonical->data) : NULL;
    const uint32_t *src_ids = ids_count > 0 ? NMO_ARENA_ARRAY_DATA(uint32_t, &canonical->ids) : NULL;

    /* Validate all ID entries are in-bounds, strictly non-overlapping, and mappable
       before allocating in the destination arena. */
    size_t prev_end = 0;
    for (size_t i = 0; i < ids_count; ++i) {
        uint32_t entry = src_ids[i];
        if (entry != 0xFFFFFFFFu) {
            if ((size_t)entry >= data_count || (size_t)entry < prev_end) {
                return NULL;
            }
            uint32_t encoded = 0;
            if (!encode_file_mode_id(file_ctx, src_data[entry], &encoded)) {
                return NULL;
            }
            prev_end = (size_t)entry + 1u;
        } else {
            if (++i >= ids_count) return NULL;
            size_t header = src_ids[i];
            if (header >= data_count || header < prev_end) return NULL;
            size_t seq_count = src_data[header];
            if (seq_count > data_count - header - 1u) return NULL;
            for (size_t k = 0; k < seq_count; ++k) {
                uint32_t encoded = 0;
                if (!encode_file_mode_id(file_ctx, src_data[header + 1u + k], &encoded)) {
                    return NULL;
                }
            }
            prev_end = header + 1u + seq_count;
        }
    }

    nmo_chunk_t *clone = nmo_chunk_create(arena);
    if (clone == NULL) return NULL;

    clone->class_id = canonical->class_id;
    clone->data_version = canonical->data_version;
    clone->chunk_version = canonical->chunk_version;
    clone->chunk_class_id = canonical->chunk_class_id;
    clone->chunk_options = (canonical->chunk_options | NMO_CHUNK_OPTION_FILE) &
                           ~(uint32_t)NMO_CHUNK_OPTION_IDS;
    clone->file_context = NULL;
    clone->uncompressed_size = canonical->uncompressed_size;
    clone->compressed_size = canonical->compressed_size;
    clone->is_compressed = canonical->is_compressed;
    clone->unpack_size = canonical->unpack_size;

    if (data_count > 0) {
        if (nmo_chunk_array_reserve(&clone->data, arena, sizeof(uint32_t), data_count) != NMO_OK) {
            return NULL;
        }
        clone->data.count = data_count;
        memcpy(clone->data.data, src_data, data_count * sizeof(uint32_t));
        uint32_t *dst_data = (uint32_t *)clone->data.data;
        for (size_t i = 0; i < ids_count; ++i) {
            uint32_t entry = src_ids[i];
            if (entry != 0xFFFFFFFFu) {
                uint32_t encoded = 0;
                (void)encode_file_mode_id(file_ctx, dst_data[entry], &encoded);
                dst_data[entry] = encoded;
            } else {
                size_t header = src_ids[++i];
                size_t seq_count = dst_data[header];
                for (size_t k = 0; k < seq_count; ++k) {
                    uint32_t encoded = 0;
                    (void)encode_file_mode_id(file_ctx, dst_data[header + 1u + k], &encoded);
                    dst_data[header + 1u + k] = encoded;
                }
            }
        }
    }

    return clone;
}

nmo_chunk_t *nmo_chunk_clone(const nmo_chunk_t *src, nmo_arena_t *arena) {
    return chunk_clone_recursive(src, arena, 0u);
}

void nmo_chunk_set_file_context(nmo_chunk_t *chunk,
                                const struct nmo_chunk_file_context *ctx) {
    if (chunk == NULL) {
        return;
    }
    chunk->file_context = ctx;
    if (ctx != NULL) {
        chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    }
}

const struct nmo_chunk_file_context *nmo_chunk_get_file_context(const nmo_chunk_t *chunk) {
    return chunk ? chunk->file_context : NULL;
}

/**
 * Get chunk header
 */
nmo_status_t nmo_chunk_get_header(const nmo_chunk_t *chunk, nmo_chunk_header_t *out_header) {
    if (!chunk || !out_header) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments");
    }
    memset(out_header, 0, sizeof(*out_header));
    if (chunk->data.count > UINT32_MAX / sizeof(uint32_t) ||
        chunk->chunk_refs.count > UINT32_MAX) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Chunk header fields do not fit the 32-bit format");
    }
    if (chunk->data.count > 0 && chunk->data.data == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Chunk has data size but no data");
    }

    uint32_t option_flags = nmo_chunk_compute_option_flags(chunk);

    out_header->chunk_id = chunk->class_id;
    out_header->chunk_size =
        (uint32_t)chunk->data.count * (uint32_t)sizeof(uint32_t);
    out_header->sub_chunk_count = (uint32_t) chunk->chunk_refs.count;
    out_header->flags = option_flags;

    NMO_RETURN_OK();
}

/**
 * Get chunk data
 */
const void *nmo_chunk_get_data(const nmo_chunk_t *chunk, size_t *out_size) {
    if (!chunk) {
        if (out_size) {
            *out_size = 0;
        }
        return NULL;
    }

    if (chunk->data.count > SIZE_MAX / sizeof(uint32_t) ||
        (chunk->data.count > 0 && chunk->data.data == NULL)) {
        if (out_size) *out_size = 0;
        return NULL;
    }
    if (out_size) {
        *out_size = chunk->data.count * sizeof(uint32_t);
    }
    return chunk->data.data;
}

// =============================================================================
// Internal Helpers
// =============================================================================

static nmo_chunk_parser_state_t *get_parser_state(nmo_chunk_t *chunk) {
    if (!chunk) return NULL;

    if (!chunk->parser_state) {
        if (!chunk->arena) {
            return NULL;
        }

        chunk->parser_state = nmo_arena_alloc(chunk->arena,
                                              sizeof(nmo_chunk_parser_state_ext_t),
                                              _Alignof(nmo_chunk_parser_state_ext_t));
        if (!chunk->parser_state) return NULL;
        memset(chunk->parser_state, 0, sizeof(nmo_chunk_parser_state_ext_t));
    }

    return (nmo_chunk_parser_state_t *) chunk->parser_state;
}

// =============================================================================
// Lifecycle Management
// =============================================================================

nmo_status_t nmo_chunk_start_read(nmo_chunk_t *chunk) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");

    nmo_chunk_parser_state_t *state = get_parser_state(chunk);
    if (!state) {
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                               "Failed to allocate parser state");
    }

    state->current_pos = 0;
    state->prev_identifier_pos = 0; // Reset to beginning
    state->data_size = chunk->data.count;
    state->writing = 0;
    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_start_write(nmo_chunk_t *chunk) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");

    nmo_chunk_parser_state_t *state = get_parser_state(chunk);
    if (!state) {
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                               "Failed to allocate parser state");
    }

    state->current_pos = 0;
    state->prev_identifier_pos = 0;
    state->data_size = 0;
    state->writing = 1;
    if ((chunk->chunk_options & NMO_CHUNK_DONTDELETE_PARSER) == 0u) {
        ((nmo_chunk_parser_state_ext_t *)state)->write_flags = 0u;
    }

    /* Reset logical size; keep capacity */
    chunk->data.count = 0;
    chunk->ids.count = 0;
    chunk->chunks.count = 0;
    chunk->chunk_refs.count = 0;
    chunk->managers.count = 0;
    chunk->chunk_options &= ~(NMO_CHUNK_OPTION_IDS |
                              NMO_CHUNK_OPTION_CHN |
                              NMO_CHUNK_OPTION_MAN |
                              NMO_CHUNK_OPTION_PACKED);
    chunk->uncompressed_size = 0;
    chunk->compressed_size = 0;
    chunk->is_compressed = 0;
    chunk->unpack_size = 0;

    /* CK2 behavior: StartWrite() sets m_ChunkVersion = CHUNK_VERSION4 (7) */
    chunk->chunk_version = NMO_CHUNK_VERSION4;

    NMO_RETURN_OK();
}

void nmo_chunk_close(nmo_chunk_t *chunk) {
    if (chunk) {
        nmo_chunk_update_data_size(chunk);
    }
}

void nmo_chunk_clear(nmo_chunk_t *chunk) {
    if (chunk) {
        chunk->class_id = 0;
        chunk->chunk_class_id = 0;
        chunk->data_version = 0;
        chunk->chunk_version = NMO_CHUNK_VERSION4;
        chunk->chunk_options = 0;

        chunk->data.count = 0;
        chunk->ids.count = 0;
        chunk->chunks.count = 0;
        chunk->chunk_refs.count = 0;
        chunk->managers.count = 0;

        chunk->uncompressed_size = 0;
        chunk->compressed_size = 0;
        chunk->is_compressed = 0;
        chunk->unpack_size = 0;

        chunk->file_context = NULL;

        if (chunk->parser_state) {
            nmo_chunk_parser_state_t *state = (nmo_chunk_parser_state_t *)chunk->parser_state;
            state->current_pos = 0;
            state->prev_identifier_pos = 0;
            state->data_size = 0;
            state->writing = 0;
        }
    }
}

// =============================================================================
// Metadata Access
// =============================================================================

uint32_t nmo_chunk_get_class_id(const nmo_chunk_t *chunk) {
    return chunk ? chunk->class_id : 0;
}

uint32_t nmo_chunk_get_data_version(const nmo_chunk_t *chunk) {
    return chunk ? chunk->data_version : 0;
}

void nmo_chunk_set_data_version(nmo_chunk_t *chunk, uint32_t version) {
    if (chunk) {
        chunk->data_version = version;
    }
}

uint32_t nmo_chunk_get_chunk_version(const nmo_chunk_t *chunk) {
    return chunk ? chunk->chunk_version : 0;
}

size_t nmo_chunk_get_data_size(const nmo_chunk_t *chunk) {
    return chunk ? (chunk->data.count * sizeof(uint32_t)) : 0;
}

uint32_t nmo_chunk_get_size(const nmo_chunk_t *chunk) {
    return (uint32_t)nmo_chunk_get_data_size(chunk);
}

void nmo_chunk_update_data_size(nmo_chunk_t *chunk) {
    if (!chunk) return;

    nmo_chunk_parser_state_t *state = get_parser_state(chunk);
    if (state && state->current_pos > chunk->data.count) {
        chunk->data.count = state->current_pos;
        state->data_size = chunk->data.count;
    }
}

/**
 * Check if chunk is compressed
 */
int nmo_chunk_is_compressed(const nmo_chunk_t *chunk) {
    if (!chunk) {
        return 0;
    }
    return (chunk->chunk_options & NMO_CHUNK_OPTION_PACKED) != 0;
}


