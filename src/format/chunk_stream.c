/**
 * @file chunk_stream.c
 * @brief CKStateChunk cursor navigation, identifiers, and sequence streaming.
 */

#include "chunk_internal.h"
#include "format/nmo_chunk_context.h"
#include "format/nmo_id_remap.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// =============================================================================
// Navigation
// =============================================================================

size_t nmo_chunk_get_position(const nmo_chunk_t *chunk) {
    if (!chunk) return (size_t)-1;

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state((nmo_chunk_t *) chunk);
    return state ? state->current_pos : (size_t)-1;
}

size_t nmo_chunk_get_remaining(const nmo_chunk_t *chunk) {
    if (chunk == NULL || chunk->parser_state == NULL) {
        return 0;
    }

    const nmo_chunk_parser_state_t *state =
        (const nmo_chunk_parser_state_t *)chunk->parser_state;
    if (state->writing) {
        return 0;
    }

    size_t readable_dwords = chunk->data.count;
    if (state->data_size < readable_dwords) {
        readable_dwords = state->data_size;
    }
    if (state->current_pos >= readable_dwords) {
        return 0;
    }
    return readable_dwords - state->current_pos;
}

size_t nmo_chunk_identifier_remaining_dwords(const nmo_chunk_t *chunk) {
    if (!chunk || !chunk->parser_state) return 0;

    const nmo_chunk_parser_state_t *state =
        (const nmo_chunk_parser_state_t *)chunk->parser_state;
    const uint32_t *data =
        NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    size_t next_pos = chunk->data.count;
    if (state->prev_identifier_pos + 1u < chunk->data.count) {
        const uint32_t candidate = data[state->prev_identifier_pos + 1u];
        if (candidate != 0 && candidate <= chunk->data.count) {
            next_pos = candidate;
        }
    }
    if (next_pos < state->current_pos) return 0;
    return next_pos - state->current_pos;
}

int nmo_chunk_is_at_end(const nmo_chunk_t *chunk) {
    return nmo_chunk_get_remaining(chunk) == 0u;
}

nmo_status_t nmo_chunk_goto(nmo_chunk_t *chunk, size_t pos) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    if (!state) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "No parser state");
    }

    size_t limit = chunk->data.count;
    if (!state->writing && state->data_size < limit) {
        limit = state->data_size;
    }
    if (pos > limit) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_OFFSET, NMO_SEVERITY_ERROR,
                         "Cannot seek beyond chunk bounds");
    }

    state->current_pos = pos;
    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_skip(nmo_chunk_t *chunk, size_t dwords) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    if (!state) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "No parser state");
    }

    if (dwords > SIZE_MAX - state->current_pos) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_OFFSET, NMO_SEVERITY_ERROR,
                         "Skip overflow");
    }

    if (dwords == 0u) {
        NMO_RETURN_OK();
    }

    size_t new_pos = state->current_pos + dwords;

    if (!state->writing) {
        if (!nmo_chunk_has_read_capacity(chunk, dwords)) {
            NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR,
                             "Cannot skip beyond readable data");
        }
        state->current_pos = new_pos;
        NMO_RETURN_OK();
    }

    if (dwords > SIZE_MAX / sizeof(uint32_t)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_OFFSET, NMO_SEVERITY_ERROR,
                         "Skip size overflow");
    }

    /* CK2 behavior: Skip calls CheckSize to ensure capacity for writes. */
    nmo_status_t result = nmo_chunk_check_size(chunk, dwords * sizeof(uint32_t));
    NMO_RETURN_IF_ERROR(result);

    uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    memset(&data[state->current_pos], 0, dwords * sizeof(uint32_t));
    state->current_pos = new_pos;
    if (state->current_pos > chunk->data.count) {
        chunk->data.count = state->current_pos;
    }
    NMO_RETURN_OK();
}

// =============================================================================
// Memory Management
// =============================================================================

nmo_status_t nmo_chunk_check_size(nmo_chunk_t *chunk, size_t needed_bytes) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    if (!state) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Chunk not in write mode");
    }
    if (!state->writing) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Chunk is not in write mode");
    }

    size_t needed_dwords = needed_bytes / sizeof(uint32_t);
    if (needed_bytes % sizeof(uint32_t) != 0) {
        needed_dwords++;
    }
    if (needed_dwords > SIZE_MAX - state->current_pos) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_OFFSET, NMO_SEVERITY_ERROR,
                         "Chunk capacity request overflow");
    }
    size_t required_size = state->current_pos + needed_dwords;
    if (required_size > UINT32_MAX) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Chunk data size does not fit the 32-bit format");
    }

    if (required_size > state->data_size) {
        size_t grow = needed_dwords;
        if (grow < 500) {
            grow = 500;
        }

        size_t new_size = required_size;
        if (grow <= SIZE_MAX - state->current_pos) {
            new_size = state->current_pos + grow;
        }
        if (new_size > UINT32_MAX) {
            new_size = required_size;
        }

        /* Ensure reserve preserves everything up to the current cursor. */
        if (chunk->data.count < state->current_pos) {
            chunk->data.count = state->current_pos;
        }

        if (new_size > chunk->data.capacity) {
            size_t reserve_cap = new_size;
            if (chunk->data.capacity > 0) {
                size_t doubled = chunk->data.capacity <= (size_t)UINT32_MAX / 2u
                    ? chunk->data.capacity * 2u
                    : (size_t)UINT32_MAX;
                if (doubled > reserve_cap) {
                    reserve_cap = doubled;
                }
            }
            nmo_status_t reserve_result = nmo_chunk_array_reserve(
                &chunk->data, chunk->arena, sizeof(uint32_t), reserve_cap);
            NMO_RETURN_IF_ERROR(reserve_result);
        }

        state->data_size = chunk->data.capacity;
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_lock_write_buffer(
    nmo_chunk_t *chunk,
    size_t dword_count,
    uint32_t **out_data)
{
    if (out_data != NULL) {
        *out_data = NULL;
    }
    NMO_CHUNK_CHECK_ARGS(chunk, out_data, "Invalid direct write buffer arguments");

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    if (state == NULL || !state->writing) {
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                               "Chunk is not in write mode");
    }
    if (dword_count == 0u) {
        NMO_RETURN_OK();
    }
    if (dword_count > SIZE_MAX / sizeof(uint32_t)) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT("Direct write buffer size overflow");
    }

    const size_t start_pos = state->current_pos;
    nmo_status_t status = nmo_chunk_check_size(
        chunk, dword_count * sizeof(uint32_t));
    NMO_RETURN_IF_ERROR(status);

    uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    memset(&data[start_pos], 0, dword_count * sizeof(uint32_t));
    state->current_pos = start_pos + dword_count;
    if (state->current_pos > chunk->data.count) {
        chunk->data.count = state->current_pos;
    }
    *out_data = &data[start_pos];
    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_lock_read_buffer(
    nmo_chunk_t *chunk,
    size_t dword_count,
    const uint32_t **out_data)
{
    if (out_data != NULL) {
        *out_data = NULL;
    }
    NMO_CHUNK_CHECK_ARGS(chunk, out_data, "Invalid direct read buffer arguments");

    const nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    if (state == NULL || state->writing) {
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                               "Chunk is not in read mode");
    }
    if (dword_count == 0u) {
        NMO_RETURN_OK();
    }
    if (!nmo_chunk_has_read_capacity(chunk, dword_count)) {
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR,
                               "Cannot lock beyond readable data");
    }

    const uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    *out_data = &data[state->current_pos];
    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_reserve_dwords(
    nmo_chunk_t *chunk,
    size_t dword_count,
    nmo_chunk_patch_token_t *out_token)
{
    if (out_token != NULL) {
        *out_token = NMO_CHUNK_PATCH_TOKEN_INVALID;
    }
    NMO_CHUNK_CHECK_ARGS(chunk, out_token, "Invalid chunk reservation arguments");
    if (dword_count == 0u) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT("Cannot reserve an empty DWORD span");
    }

    const size_t offset = nmo_chunk_get_position(chunk);
    uint32_t *reserved = NULL;
    nmo_status_t status = nmo_chunk_lock_write_buffer(
        chunk, dword_count, &reserved);
    NMO_RETURN_IF_ERROR(status);

    out_token->chunk = chunk;
    out_token->offset = offset;
    out_token->dword_count = dword_count;
    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_reserve_u32(
    nmo_chunk_t *chunk,
    nmo_chunk_patch_token_t *out_token)
{
    return nmo_chunk_reserve_dwords(chunk, 1u, out_token);
}

nmo_status_t nmo_chunk_reserve_u64(
    nmo_chunk_t *chunk,
    nmo_chunk_patch_token_t *out_token)
{
    return nmo_chunk_reserve_dwords(chunk, 2u, out_token);
}

nmo_status_t nmo_chunk_patch_dwords(
    nmo_chunk_t *chunk,
    nmo_chunk_patch_token_t token,
    const uint32_t *values,
    size_t dword_count)
{
    if (chunk == NULL || values == NULL || dword_count == 0u) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT("Invalid chunk patch arguments");
    }
    if (dword_count > SIZE_MAX / sizeof(uint32_t)) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT("Chunk patch size overflow");
    }
    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    if (state == NULL || !state->writing) {
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                               "Chunk is not in write mode");
    }
    if (!nmo_chunk_patch_token_is_valid(token) || token.chunk != chunk ||
        token.dword_count != dword_count || token.offset > chunk->data.count ||
        dword_count > chunk->data.count - token.offset) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT("Invalid chunk patch token");
    }

    uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    memcpy(&data[token.offset], values, dword_count * sizeof(uint32_t));
    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_patch_u32(
    nmo_chunk_t *chunk,
    nmo_chunk_patch_token_t token,
    uint32_t value)
{
    return nmo_chunk_patch_dwords(chunk, token, &value, 1u);
}

nmo_status_t nmo_chunk_patch_u64(
    nmo_chunk_t *chunk,
    nmo_chunk_patch_token_t token,
    uint64_t value)
{
    const uint32_t dwords[2] = {
        (uint32_t)(value & UINT64_C(0xFFFFFFFF)),
        (uint32_t)(value >> 32)
    };
    return nmo_chunk_patch_dwords(chunk, token, dwords, 2u);
}

// =============================================================================
// Identifiers
// =============================================================================

nmo_status_t nmo_chunk_write_identifier(nmo_chunk_t *chunk, uint32_t id) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");

    /* CK2 behavior: Calls StartWrite() if no parser state */
    if (!chunk->parser_state) {
        nmo_status_t start_result = nmo_chunk_start_write(chunk);
        NMO_RETURN_IF_ERROR(start_result);
    }

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    if (state->current_pos > (size_t)UINT32_MAX - 2u) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT(
            "Identifier entry does not fit the 32-bit chunk format");
    }
    if (state->prev_identifier_pos < state->current_pos &&
        state->prev_identifier_pos + 1u >= chunk->data.count) {
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                               "Previous identifier position is out of bounds");
    }

    nmo_status_t result = nmo_chunk_check_size(chunk, 2 * sizeof(uint32_t));
    NMO_RETURN_IF_ERROR(result);

    uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);

    if (state->prev_identifier_pos < state->current_pos) {
        data[state->prev_identifier_pos + 1] = (uint32_t) state->current_pos;
    }

    data[state->current_pos++] = id;
    data[state->current_pos++] = 0;
    state->prev_identifier_pos = state->current_pos - 2;

    if (state->current_pos > chunk->data.count) {
        chunk->data.count = state->current_pos;
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_read_identifier(nmo_chunk_t *chunk, uint32_t *out_id) {
    NMO_CHUNK_CHECK_ARGS(chunk, out_id, "Invalid arguments");

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    if (!state || state->current_pos >= chunk->data.count) {
        *out_id = 0;
        NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_INFO,
                         "No identifier available at current position");
    }

    if (state->current_pos + 1 >= chunk->data.count) {
        *out_id = 0;
        NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR,
                         "Truncated identifier entry");
    }

    uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    *out_id = data[state->current_pos];

    state->prev_identifier_pos = state->current_pos;
    state->current_pos += 2;

    NMO_RETURN_OK();
}

static nmo_status_t nmo_chunk_require_valid_identifier_entry(
    const nmo_chunk_t *chunk,
    size_t identifier_pos)
{
    if (identifier_pos >= chunk->data.count ||
        chunk->data.count - identifier_pos < 2u) {
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR,
                               "Truncated identifier entry");
    }

    const uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    const size_t payload_pos = identifier_pos + 2u;
    const size_t next_pos = data[identifier_pos + 1u];
    if (next_pos != 0u &&
        (next_pos < payload_pos || next_pos > chunk->data.count - 2u)) {
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                               "Invalid next identifier position");
    }
    return NMO_OK;
}

nmo_status_t nmo_chunk_seek_identifier(nmo_chunk_t *chunk, uint32_t id) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");

    // Empty chunk cannot have identifiers
    if (chunk->data.count == 0 || chunk->data.data == NULL) {
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_INFO,
                               "Identifier not found in empty chunk");
    }

    /* CK2 behavior: Creates parser if NULL */
    if (!chunk->parser_state) {
        chunk->parser_state = nmo_arena_alloc(chunk->arena,
                                               sizeof(nmo_chunk_parser_state_t),
                                               _Alignof(nmo_chunk_parser_state_t));
        if (!chunk->parser_state) {
            NMO_CHUNK_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                   "Failed to allocate parser state");
        }
        memset(chunk->parser_state, 0, sizeof(nmo_chunk_parser_state_t));
        ((nmo_chunk_parser_state_t *)chunk->parser_state)->data_size = chunk->data.count;
    }

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);

    uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);

    size_t start_pos = 0;
    if (state->prev_identifier_pos < chunk->data.count &&
        chunk->data.count - state->prev_identifier_pos >= 2u) {
        NMO_RETURN_IF_ERROR(nmo_chunk_require_valid_identifier_entry(
            chunk, state->prev_identifier_pos));
        start_pos = data[state->prev_identifier_pos + 1];
    }

    size_t current_pos = start_pos;
    if (current_pos != 0) {
        size_t guard = 0;
        while (current_pos < chunk->data.count && data[current_pos] != id) {
            NMO_RETURN_IF_ERROR(nmo_chunk_require_valid_identifier_entry(
                chunk, current_pos));
            current_pos = data[current_pos + 1];
            if (current_pos == 0) {
                break;
            }
            if (++guard > chunk->data.count) {
                NMO_CHUNK_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                                       "Identifier chain cycle detected");
            }
        }

        if (current_pos != 0 && current_pos < chunk->data.count) {
            NMO_RETURN_IF_ERROR(nmo_chunk_require_valid_identifier_entry(
                chunk, current_pos));
            state->prev_identifier_pos = current_pos;
            state->current_pos = current_pos + 2;
            NMO_RETURN_OK();
        }
    }

    current_pos = 0;
    size_t guard = 0;
    while (current_pos < chunk->data.count && data[current_pos] != id) {
        NMO_RETURN_IF_ERROR(nmo_chunk_require_valid_identifier_entry(
            chunk, current_pos));
        current_pos = data[current_pos + 1];
        if (current_pos == start_pos) {
            NMO_CHUNK_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_INFO,
                                   "Identifier not found");
        }
        if (++guard > chunk->data.count) {
            NMO_CHUNK_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                                   "Identifier chain cycle detected");
        }
    }

    if (current_pos >= chunk->data.count) {
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_INFO,
                               "Identifier not found");
    }

    NMO_RETURN_IF_ERROR(nmo_chunk_require_valid_identifier_entry(
        chunk, current_pos));

    state->prev_identifier_pos = current_pos;
    state->current_pos = current_pos + 2;
    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_seek_identifier_with_size(
    nmo_chunk_t *chunk,
    uint32_t id,
    size_t *out_size)
{
    if (out_size != NULL) {
        *out_size = 0u;
    }
    NMO_CHUNK_CHECK_ARGS(chunk, out_size, "Invalid identifier size arguments");

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    if (state == NULL) {
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                               "Chunk has no parser state");
    }

    const size_t saved_pos = state->current_pos;
    const size_t saved_prev = state->prev_identifier_pos;
    nmo_status_t result = nmo_chunk_seek_identifier(chunk, id);
    if (result != NMO_OK) {
        state->current_pos = saved_pos;
        state->prev_identifier_pos = saved_prev;
        return result;
    }

    const size_t identifier_pos = state->prev_identifier_pos;
    const size_t payload_pos = state->current_pos;
    const uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    const size_t next_pos = data[identifier_pos + 1u];
    if (next_pos != 0u &&
        (next_pos < payload_pos || next_pos > chunk->data.count - 2u)) {
        state->current_pos = saved_pos;
        state->prev_identifier_pos = saved_prev;
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                               "Invalid next identifier position");
    }

    *out_size = next_pos == 0u
        ? chunk->data.count - payload_pos
        : next_pos - payload_pos;
    NMO_RETURN_OK();
}

// =============================================================================
// Object Sequences
// =============================================================================

nmo_status_t nmo_chunk_write_object_sequence_start(nmo_chunk_t *chunk, size_t count) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");
    if (count > (size_t)INT32_MAX) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT(
            "Object sequence count does not fit the signed 32-bit format");
    }

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    if (!state) {
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_INTERNAL, NMO_SEVERITY_ERROR,
                               "Parser state not initialized");
    }

    /* CK2 behavior: Only track when count > 0 AND not in file mode */
    const nmo_chunk_file_context_t *ctx = NULL;
    if (chunk != NULL && (chunk->chunk_options & NMO_CHUNK_OPTION_FILE) != 0) {
        ctx = chunk->file_context;
    }
    const int in_file_context = (ctx != NULL && ctx->runtime_to_file != NULL);

    nmo_status_t result = nmo_chunk_check_size(chunk, sizeof(uint32_t));
    NMO_RETURN_IF_ERROR(result);

    if (count > 0 && !in_file_context) {
        if (state->current_pos > UINT32_MAX) {
            NMO_CHUNK_RETURN_INVALID_ARGUMENT(
                "Object sequence position does not fit the 32-bit format");
        }
        result = nmo_chunk_array_ensure_space(&chunk->ids, chunk->arena, sizeof(uint32_t), 2u);
        NMO_RETURN_IF_ERROR(result);

        /* CK2: AddEntries adds -1 marker followed by position */
        uint32_t sentinel = 0xFFFFFFFFu;
        nmo_status_t list_result = nmo_chunk_array_append(&chunk->ids, chunk->arena, sizeof(uint32_t), &sentinel);
        NMO_RETURN_IF_ERROR(list_result);

        uint32_t pos = (uint32_t) state->current_pos;
        list_result = nmo_chunk_array_append(&chunk->ids, chunk->arena, sizeof(uint32_t), &pos);
        NMO_RETURN_IF_ERROR(list_result);

        /* Set IDS option since we added tracking entries */
        chunk->chunk_options |= NMO_CHUNK_OPTION_IDS;
    }

    /* Write count */
    return nmo_chunk_write_int(chunk, (int32_t) count);
}

nmo_status_t nmo_chunk_write_object_sequence_item(nmo_chunk_t *chunk, nmo_object_id_t id) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");

    // Sequence items should not add entries to the IDs list (CK2 behavior)
    const nmo_chunk_file_context_t *ctx = NULL;
    if (chunk != NULL && (chunk->chunk_options & NMO_CHUNK_OPTION_FILE) != 0) {
        ctx = chunk->file_context;
    }

    uint32_t encoded_value = (uint32_t) id;
    if (ctx != NULL && ctx->runtime_to_file != NULL) {
        if (id == 0) {
            encoded_value = NMO_OBJECT_ID_INVALID;
        } else {
            nmo_object_id_t unresolved_raw = NMO_OBJECT_ID_NONE;
            if (ctx->ref_tokens != NULL &&
                ctx->ref_tokens->get_raw(
                    ctx->ref_tokens->owner, id, &unresolved_raw)) {
                encoded_value = (uint32_t)unresolved_raw;
                return nmo_chunk_write_int(chunk, (int32_t)encoded_value);
            }
            nmo_object_id_t file_id = 0;
            if (nmo_id_remap_lookup_id(ctx->runtime_to_file, id, &file_id) == NMO_OK) {
                encoded_value = (uint32_t) file_id;
            } else {
                NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                                 "Cannot serialize unmapped runtime object sequence ID %u",
                                 (unsigned)id);
            }
        }
    }

    return nmo_chunk_write_int(chunk, (int32_t) encoded_value);
}

nmo_status_t nmo_chunk_write_raw_object_sequence_item(
    nmo_chunk_t *chunk,
    nmo_object_id_t raw_id)
{
    nmo_chunk_mark_non_id_file_ctx(chunk);
    return nmo_chunk_write_int(chunk, (int32_t)raw_id);
}

nmo_status_t nmo_chunk_read_object_sequence_start(nmo_chunk_t *chunk, size_t *out_count) {
    NMO_CHUNK_CHECK_ARGS(chunk, out_count, "Invalid arguments");
    *out_count = 0;
    size_t start_pos = nmo_chunk_get_position(chunk);

    int32_t count;
    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    nmo_status_t result;
    if (chunk->chunk_version < NMO_CHUNK_VERSION1) {
        /* XObjectArray::Load of chunks older than version 4: a lead dword (zero
           ends the array), four dwords to skip, then the count. */
        uint32_t lead = 0;
        result = nmo_chunk_read_dword(chunk, &lead);
        NMO_RETURN_IF_ERROR(result);
        if (lead == 0) {
            NMO_RETURN_OK();
        }
        result = nmo_chunk_skip(chunk, 4);
        if (result != NMO_OK) {
            state->current_pos = start_pos;
            return result;
        }
    }
    result = nmo_chunk_read_int(chunk, &count);
    if (result != NMO_OK) {
        state->current_pos = start_pos;
        return result;
    }

    if (count < 0) {
        state->current_pos = start_pos;
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                               "Object sequence count cannot be negative");
    }

    if (!nmo_chunk_has_read_capacity(chunk, (size_t)count)) {
        state->current_pos = start_pos;
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR,
                               "Object sequence count exceeds remaining DWORDs");
    }

    *out_count = (size_t) count;
    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_read_object_sequence_item(nmo_chunk_t *chunk, nmo_object_id_t *out_id) {
    if (chunk != NULL && out_id != NULL && chunk->chunk_version < NMO_CHUNK_VERSION1) {
        /* The array of an old chunk holds plain ids, no mapping through a file. */
        uint32_t raw = 0;
        NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &raw));
        *out_id = (nmo_object_id_t)raw;
        NMO_RETURN_OK();
    }
    return nmo_chunk_read_object_id(chunk, out_id);
}

size_t nmo_chunk_get_id_count(const nmo_chunk_t *chunk) {
    return chunk ? chunk->ids.count : 0;
}

uint32_t nmo_chunk_get_object_id(const nmo_chunk_t *chunk, size_t index) {
    if (!chunk || index >= chunk->ids.count || chunk->ids.data == NULL) {
        return 0;
    }
    // ids array contains positions in data buffer, not the IDs themselves
    const uint32_t *ids = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->ids);
    uint32_t pos = ids[index];
    if (pos == 0xFFFFFFFFu) {
        return 0;
    }
    if (pos < chunk->data.count) {
        const uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
        return data[pos];
    }
    return 0;
}

// =============================================================================
// Manager Sequences
// =============================================================================

nmo_status_t nmo_chunk_start_manager_sequence(nmo_chunk_t *chunk,
                                              nmo_guid_t manager_guid,
                                              size_t count) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");
    if (count > UINT32_MAX) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT(
            "Manager sequence count does not fit the 32-bit format");
    }

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    if (!state) {
        NMO_RETURN_ERROR(NMO_ERR_INTERNAL, NMO_SEVERITY_ERROR, "Failed to get parser state");
    }
    if (state->current_pos > UINT32_MAX) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT(
            "Manager sequence position does not fit the 32-bit format");
    }
    nmo_status_t result = nmo_chunk_check_size(
        chunk, 3u * sizeof(uint32_t));
    NMO_RETURN_IF_ERROR(result);

    const size_t managers_count_before = chunk->managers.count;
    const uint32_t options_before = chunk->chunk_options;
    chunk->chunk_options |= NMO_CHUNK_OPTION_MAN;

    // Track sequence start in manager list (CK2 AddEntries)
    uint32_t sentinel = 0xFFFFFFFFu;
    nmo_status_t list_result = nmo_chunk_array_append(&chunk->managers, chunk->arena, sizeof(uint32_t), &sentinel);
    if (list_result != NMO_OK) {
        chunk->managers.count = managers_count_before;
        chunk->chunk_options = options_before;
        return list_result;
    }

    uint32_t pos = (uint32_t) state->current_pos;
    list_result = nmo_chunk_array_append(&chunk->managers, chunk->arena, sizeof(uint32_t), &pos);
    if (list_result != NMO_OK) {
        chunk->managers.count = managers_count_before;
        chunk->chunk_options = options_before;
        return list_result;
    }

    // Write count then manager GUID
    result = nmo_chunk_write_dword(chunk, (uint32_t) count);
    if (result == NMO_OK) {
        result = nmo_chunk_write_guid(chunk, manager_guid);
    }
    if (result != NMO_OK) {
        chunk->managers.count = managers_count_before;
        chunk->chunk_options = options_before;
    }
    return result;
}

nmo_status_t nmo_chunk_write_manager_int(nmo_chunk_t *chunk,
                                         nmo_guid_t manager_guid,
                                         uint32_t value) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");

    /* CK2 behavior: CheckSize(12) BEFORE checking/creating m_Managers */
    nmo_status_t result = nmo_chunk_check_size(chunk, 3 * sizeof(uint32_t));
    NMO_RETURN_IF_ERROR(result);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    if (!state) {
        NMO_RETURN_ERROR(NMO_ERR_INTERNAL, NMO_SEVERITY_ERROR, "Failed to get parser state");
    }
    if (state->current_pos > UINT32_MAX) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT(
            "Manager entry position does not fit the 32-bit format");
    }

    /* CK2 behavior: AddEntry(CurrentPos) - track position of GUID start */
    const size_t managers_count_before = chunk->managers.count;
    const uint32_t options_before = chunk->chunk_options;
    chunk->chunk_options |= NMO_CHUNK_OPTION_MAN;
    uint32_t pos = (uint32_t) state->current_pos;
    nmo_status_t list_result = nmo_chunk_array_append(&chunk->managers, chunk->arena, sizeof(uint32_t), &pos);
    if (list_result != NMO_OK) {
        chunk->managers.count = managers_count_before;
        chunk->chunk_options = options_before;
        return list_result;
    }

    /* Write manager GUID and value (CK2 order: d1, d2, value) */
    uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    data[state->current_pos++] = manager_guid.d1;
    data[state->current_pos++] = manager_guid.d2;
    data[state->current_pos++] = value;

    /* Update data_size */
    if (state->current_pos > chunk->data.count) {
        chunk->data.count = state->current_pos;
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_read_manager_int(nmo_chunk_t *chunk,
                                        nmo_guid_t *out_manager_guid,
                                        uint32_t *out_value) {
    NMO_CHUNK_CHECK_ARGS2(chunk, out_manager_guid, out_value, "Invalid arguments");

    NMO_CHUNK_CHECK_BOUNDS_MSG(chunk, 3, "Insufficient data for manager int");

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    out_manager_guid->d1 = data[state->current_pos++];
    out_manager_guid->d2 = data[state->current_pos++];
    *out_value = data[state->current_pos++];

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_start_manager_read_sequence(nmo_chunk_t *chunk,
                                                   nmo_guid_t *out_manager_guid,
                                                   size_t *out_count) {
    NMO_CHUNK_CHECK_ARGS2(chunk, out_manager_guid, out_count, "Invalid arguments");
    out_manager_guid->d1 = 0;
    out_manager_guid->d2 = 0;
    *out_count = 0;

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    if (!state) {
        NMO_RETURN_ERROR(NMO_ERR_INTERNAL, NMO_SEVERITY_ERROR, "Failed to get parser state");
    }
    size_t start_pos = state->current_pos;

    // Read count then manager GUID
    uint32_t count_u32 = 0;
    nmo_guid_t manager_guid = {0, 0};
    nmo_status_t result = nmo_chunk_read_dword(chunk, &count_u32);
    if (result != NMO_OK) {
        state->current_pos = start_pos;
        return result;
    }

    result = nmo_chunk_read_guid(chunk, &manager_guid);
    if (result != NMO_OK) {
        state->current_pos = start_pos;
        return result;
    }

    if (!nmo_chunk_has_read_capacity(chunk, (size_t)count_u32)) {
        state->current_pos = start_pos;
        NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR,
                         "Manager sequence count exceeds remaining DWORDs");
    }

    *out_manager_guid = manager_guid;
    *out_count = (size_t)count_u32;
    NMO_RETURN_OK();
}
