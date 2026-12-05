/**
 * @file chunk_primitives.c
 * @brief Primitive scalar, string, math, and color serialization for CKStateChunk.
 */

#include "chunk_internal.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_chunk_context.h"
#include "format/nmo_id_remap.h"
#include "core/nmo_utils.h"
#include <string.h>

nmo_status_t nmo_chunk_write_byte(nmo_chunk_t *chunk, uint8_t value) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");

    nmo_status_t result = nmo_chunk_check_size(chunk, sizeof(uint32_t));
    NMO_RETURN_IF_ERROR(result);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data = nmo_chunk_get_data_u32(chunk);
    data[state->current_pos++] = (uint32_t) value;

    // Update data_size to track written data
    if (state->current_pos > chunk->data.count) {
        chunk->data.count = state->current_pos;
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_write_word(nmo_chunk_t *chunk, uint16_t value) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");

    nmo_status_t result = nmo_chunk_check_size(chunk, sizeof(uint32_t));
    NMO_RETURN_IF_ERROR(result);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data = nmo_chunk_get_data_u32(chunk);
    data[state->current_pos++] = (uint32_t) value;

    // Update data_size to track written data
    if (state->current_pos > chunk->data.count) {
        chunk->data.count = state->current_pos;
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_write_int(nmo_chunk_t *chunk, int32_t value) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");

    nmo_status_t result = nmo_chunk_check_size(chunk, sizeof(uint32_t));
    NMO_RETURN_IF_ERROR(result);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data = nmo_chunk_get_data_u32(chunk);
    data[state->current_pos++] = (uint32_t) value;

    // Update data_size to track written data
    if (state->current_pos > chunk->data.count) {
        chunk->data.count = state->current_pos;
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_write_dword(nmo_chunk_t *chunk, uint32_t value) {
    return nmo_chunk_write_int(chunk, (int32_t) value);
}

nmo_status_t nmo_chunk_write_float(nmo_chunk_t *chunk, float value) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");

    nmo_status_t result = nmo_chunk_check_size(chunk, sizeof(uint32_t));
    NMO_RETURN_IF_ERROR(result);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    // Store float as raw bits
    uint32_t raw = 0;
    memcpy(&raw, &value, sizeof(raw));
    uint32_t *data = nmo_chunk_get_data_u32(chunk);
    data[state->current_pos++] = raw;

    // Update data_size to track written data
    if (state->current_pos > chunk->data.count) {
        chunk->data.count = state->current_pos;
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_write_guid(nmo_chunk_t *chunk, nmo_guid_t value) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");

    nmo_status_t result = nmo_chunk_check_size(chunk, 2 * sizeof(uint32_t));
    NMO_RETURN_IF_ERROR(result);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data = nmo_chunk_get_data_u32(chunk);
    data[state->current_pos++] = value.d1;
    data[state->current_pos++] = value.d2;

    // Update data_size to track written data
    if (state->current_pos > chunk->data.count) {
        chunk->data.count = state->current_pos;
    }

    NMO_RETURN_OK();
}

// =============================================================================
// Primitive Types - Read
// =============================================================================

nmo_status_t nmo_chunk_read_byte(nmo_chunk_t *chunk, uint8_t *out_value) {
    NMO_CHUNK_CHECK_ARGS(chunk, out_value, "Invalid arguments");

    NMO_CHUNK_CHECK_BOUNDS(chunk, 1);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data = nmo_chunk_get_data_u32(chunk);
    *out_value = (uint8_t) (data[state->current_pos++] & 0xFF);

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_read_word(nmo_chunk_t *chunk, uint16_t *out_value) {
    NMO_CHUNK_CHECK_ARGS(chunk, out_value, "Invalid arguments");

    NMO_CHUNK_CHECK_BOUNDS(chunk, 1);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data = nmo_chunk_get_data_u32(chunk);
    *out_value = (uint16_t) (data[state->current_pos++] & 0xFFFF);

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_read_int(nmo_chunk_t *chunk, int32_t *out_value) {
    NMO_CHUNK_CHECK_ARGS(chunk, out_value, "Invalid arguments");

    NMO_CHUNK_CHECK_BOUNDS(chunk, 1);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data = nmo_chunk_get_data_u32(chunk);
    *out_value = (int32_t) data[state->current_pos++];

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_read_dword(nmo_chunk_t *chunk, uint32_t *out_value) {
    return nmo_chunk_read_int(chunk, (int32_t *) out_value);
}

nmo_status_t nmo_chunk_read_float(nmo_chunk_t *chunk, float *out_value) {
    NMO_CHUNK_CHECK_ARGS(chunk, out_value, "Invalid arguments");

    NMO_CHUNK_CHECK_BOUNDS(chunk, 1);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    // Read float as raw bits
    uint32_t *data = nmo_chunk_get_data_u32(chunk);
    uint32_t raw = data[state->current_pos++];
    memcpy(out_value, &raw, sizeof(raw));

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_read_guid(nmo_chunk_t *chunk, nmo_guid_t *out_value) {
    NMO_CHUNK_CHECK_ARGS(chunk, out_value, "Invalid arguments");

    NMO_CHUNK_CHECK_BOUNDS(chunk, 2);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data = nmo_chunk_get_data_u32(chunk);
    out_value->d1 = data[state->current_pos++];
    out_value->d2 = data[state->current_pos++];

    NMO_RETURN_OK();
}

// =============================================================================
// Complex Types - String
// =============================================================================

nmo_status_t nmo_chunk_write_string(nmo_chunk_t *chunk, const char *str) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");

    size_t len = 0;
    if (str != NULL) {
        const size_t string_length = strlen(str);
        if (string_length >= UINT32_MAX) {
            NMO_CHUNK_RETURN_INVALID_ARGUMENT("String length is not encodable");
        }
        len = string_length + 1u;
    }
    const size_t dwords = nmo_bytes_to_dwords(len);
    size_t total_dwords = 0;
    size_t total_bytes = 0;
    if (!nmo_safe_add_size(dwords, 1u, &total_dwords) ||
        !nmo_safe_mul_size(total_dwords, sizeof(uint32_t), &total_bytes)) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT("String size overflow");
    }

    // Write length
    nmo_status_t result = nmo_chunk_check_size(chunk, total_bytes);
    NMO_RETURN_IF_ERROR(result);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data = nmo_chunk_get_data_u32(chunk);
    data[state->current_pos++] = (uint32_t) len;

    // Write string data
    if (len > 0) {
        memset(&data[state->current_pos], 0, dwords * sizeof(uint32_t));
        memcpy(&data[state->current_pos], str, len);
        state->current_pos += dwords;
    }

    // Update data_size
    if (state->current_pos > chunk->data.count) {
        chunk->data.count = state->current_pos;
    }

    NMO_RETURN_OK();
}

size_t nmo_chunk_read_string(nmo_chunk_t *chunk, char **out_str) {
    size_t length = 0;
    return nmo_chunk_read_string_checked(chunk, out_str, &length) == NMO_OK
        ? length : 0;
}

nmo_status_t nmo_chunk_read_string_checked(
    nmo_chunk_t *chunk,
    char **out_str,
    size_t *out_length)
{
    NMO_CHUNK_CHECK_ARGS(chunk, out_str, "Invalid string read arguments");
    *out_str = NULL;
    if (out_length) *out_length = 0;
    NMO_CHUNK_CHECK_BOUNDS(chunk, 1);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data = nmo_chunk_get_data_u32(chunk);
    size_t start_pos = state->current_pos;
    uint32_t len = data[state->current_pos++];
    if (len == 0) return NMO_OK;

    size_t dwords = nmo_bytes_to_dwords(len);
    if (!nmo_chunk_has_read_capacity(chunk, dwords)) {
        state->current_pos = start_pos;
        return NMO_ERR_TRUNCATED_CHUNK;
    }
    char *str = (char *)nmo_arena_alloc(chunk->arena, len, 1);
    if (!str) {
        state->current_pos = start_pos;
        return NMO_ERR_NOMEM;
    }
    memcpy(str, &data[state->current_pos], len);
    state->current_pos += dwords;
    const char *terminator = memchr(str, '\0', len);
    if (terminator == NULL) {
        state->current_pos = start_pos;
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                               "String payload is not null-terminated");
    }
    *out_str = str;
    if (out_length) *out_length = (size_t)(terminator - str);
    return NMO_OK;
}

// =============================================================================
// Math Type Helpers
// =============================================================================

nmo_status_t nmo_chunk_read_vector2(nmo_chunk_t *chunk, nmo_vector2_t *out_vec) {
    NMO_CHUNK_CHECK_ARGS(chunk, out_vec, "Invalid arguments to nmo_chunk_read_vector2");

    nmo_status_t result;

    result = nmo_chunk_read_float(chunk, &out_vec->x);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_read_float(chunk, &out_vec->y);
    NMO_RETURN_IF_ERROR(result);

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_write_vector2(nmo_chunk_t *chunk, const nmo_vector2_t *vec) {
    NMO_CHUNK_CHECK_ARGS(chunk, vec, "Invalid arguments to nmo_chunk_write_vector2");

    nmo_status_t result;

    result = nmo_chunk_write_float(chunk, vec->x);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_write_float(chunk, vec->y);
    NMO_RETURN_IF_ERROR(result);

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_read_vector3(nmo_chunk_t *chunk, nmo_vector_t *out_vec) {
    NMO_CHUNK_CHECK_ARGS(chunk, out_vec, "Invalid arguments to nmo_chunk_read_vector3");

    nmo_status_t result;

    result = nmo_chunk_read_float(chunk, &out_vec->x);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_read_float(chunk, &out_vec->y);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_read_float(chunk, &out_vec->z);
    NMO_RETURN_IF_ERROR(result);

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_write_vector3(nmo_chunk_t *chunk, const nmo_vector_t *vec) {
    NMO_CHUNK_CHECK_ARGS(chunk, vec, "Invalid arguments to nmo_chunk_write_vector3");

    nmo_status_t result;

    result = nmo_chunk_write_float(chunk, vec->x);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_write_float(chunk, vec->y);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_write_float(chunk, vec->z);
    NMO_RETURN_IF_ERROR(result);

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_read_vector4(nmo_chunk_t *chunk, nmo_vector4_t *out_vec) {
    NMO_CHUNK_CHECK_ARGS(chunk, out_vec, "Invalid arguments to nmo_chunk_read_vector4");

    nmo_status_t result;

    result = nmo_chunk_read_float(chunk, &out_vec->x);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_read_float(chunk, &out_vec->y);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_read_float(chunk, &out_vec->z);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_read_float(chunk, &out_vec->w);
    NMO_RETURN_IF_ERROR(result);

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_write_vector4(nmo_chunk_t *chunk, const nmo_vector4_t *vec) {
    NMO_CHUNK_CHECK_ARGS(chunk, vec, "Invalid arguments to nmo_chunk_write_vector4");

    nmo_status_t result;

    result = nmo_chunk_write_float(chunk, vec->x);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_write_float(chunk, vec->y);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_write_float(chunk, vec->z);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_write_float(chunk, vec->w);
    NMO_RETURN_IF_ERROR(result);

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_read_quaternion(nmo_chunk_t *chunk, nmo_quaternion_t *out_quat) {
    NMO_CHUNK_CHECK_ARGS(chunk, out_quat, "Invalid arguments to nmo_chunk_read_quaternion");

    nmo_status_t result;

    result = nmo_chunk_read_float(chunk, &out_quat->x);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_read_float(chunk, &out_quat->y);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_read_float(chunk, &out_quat->z);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_read_float(chunk, &out_quat->w);
    NMO_RETURN_IF_ERROR(result);

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_write_quaternion(nmo_chunk_t *chunk, const nmo_quaternion_t *quat) {
    NMO_CHUNK_CHECK_ARGS(chunk, quat, "Invalid arguments to nmo_chunk_write_quaternion");

    nmo_status_t result;

    result = nmo_chunk_write_float(chunk, quat->x);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_write_float(chunk, quat->y);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_write_float(chunk, quat->z);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_write_float(chunk, quat->w);
    NMO_RETURN_IF_ERROR(result);

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_read_matrix(nmo_chunk_t *chunk, nmo_matrix_t *out_mat) {
    NMO_CHUNK_CHECK_ARGS(chunk, out_mat, "Invalid arguments to nmo_chunk_read_matrix");

    nmo_status_t result;

    // Read 4x4 matrix in row-major order
    for (int row = 0; row < 4; row++) {
        for (int col = 0; col < 4; col++) {
            result = nmo_chunk_read_float(chunk, &out_mat->m[row][col]);
            NMO_RETURN_IF_ERROR(result);
        }
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_write_matrix(nmo_chunk_t *chunk, const nmo_matrix_t *mat) {
    NMO_CHUNK_CHECK_ARGS(chunk, mat, "Invalid arguments to nmo_chunk_write_matrix");

    nmo_status_t result;

    // Write 4x4 matrix in row-major order
    for (int row = 0; row < 4; row++) {
        for (int col = 0; col < 4; col++) {
            result = nmo_chunk_write_float(chunk, mat->m[row][col]);
            NMO_RETURN_IF_ERROR(result);
        }
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_read_color(nmo_chunk_t *chunk, nmo_color_t *out_color) {
    NMO_CHUNK_CHECK_ARGS(chunk, out_color, "Invalid arguments to nmo_chunk_read_color");

    nmo_status_t result;

    result = nmo_chunk_read_float(chunk, &out_color->r);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_read_float(chunk, &out_color->g);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_read_float(chunk, &out_color->b);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_read_float(chunk, &out_color->a);
    NMO_RETURN_IF_ERROR(result);

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_write_color(nmo_chunk_t *chunk, const nmo_color_t *color) {
    NMO_CHUNK_CHECK_ARGS(chunk, color, "Invalid arguments to nmo_chunk_write_color");

    nmo_status_t result;

    result = nmo_chunk_write_float(chunk, color->r);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_write_float(chunk, color->g);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_write_float(chunk, color->b);
    NMO_RETURN_IF_ERROR(result);

    result = nmo_chunk_write_float(chunk, color->a);
    NMO_RETURN_IF_ERROR(result);

    NMO_RETURN_OK();
}

static inline const nmo_chunk_file_context_t *get_file_context(const nmo_chunk_t *chunk) {
    if (chunk == NULL) {
        return NULL;
    }
    if ((chunk->chunk_options & NMO_CHUNK_OPTION_FILE) == 0) {
        return NULL;
    }
    return chunk->file_context;
}

static nmo_status_t encode_object_id(const nmo_chunk_t *chunk,
                                     nmo_object_id_t id,
                                     uint32_t *out_value) {
    if (out_value == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    const nmo_chunk_file_context_t *ctx = get_file_context(chunk);
    if (ctx == NULL || ctx->runtime_to_file == NULL) {
        *out_value = (uint32_t) id;
        return NMO_OK;
    }

    if (id == 0) {
        *out_value = NMO_OBJECT_ID_INVALID;
        return NMO_OK;
    }

    nmo_object_id_t unresolved_raw = NMO_OBJECT_ID_NONE;
    if (ctx->ref_tokens != NULL &&
        ctx->ref_tokens->get_raw(
            ctx->ref_tokens->owner, id, &unresolved_raw)) {
        *out_value = (uint32_t)unresolved_raw;
        return NMO_OK;
    }

    nmo_object_id_t file_id = 0;
    if (nmo_id_remap_lookup_id(ctx->runtime_to_file, id, &file_id) != NMO_OK) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "Cannot serialize unmapped runtime object ID %u",
                         (unsigned)id);
    }

    *out_value = (uint32_t) file_id;
    return NMO_OK;
}

static nmo_status_t decode_object_id(
    const nmo_chunk_t *chunk,
    uint32_t raw_id,
    bool preserve_only,
    nmo_object_id_t *out_id)
{
    const nmo_chunk_file_context_t *ctx = get_file_context(chunk);
    if (ctx == NULL || ctx->file_to_runtime == NULL) {
        *out_id = (nmo_object_id_t)raw_id;
        return NMO_OK;
    }

    if (raw_id == NMO_OBJECT_ID_INVALID) {
        *out_id = NMO_OBJECT_ID_NONE;
        return NMO_OK;
    }

    nmo_object_id_t runtime_id = 0;
    if (nmo_id_remap_lookup_id(ctx->file_to_runtime, (nmo_object_id_t) raw_id, &runtime_id) == NMO_OK) {
        *out_id = runtime_id;
        return NMO_OK;
    }

    if (preserve_only || ctx->ref_tokens == NULL) {
        *out_id = NMO_OBJECT_ID_NONE;
        return NMO_OK;
    }
    return ctx->ref_tokens->intern(
        ctx->ref_tokens->owner, (nmo_object_id_t)raw_id, out_id);
}

// =============================================================================
// Primitive Types - Write
// =============================================================================


// =============================================================================
// Complex Types - Buffer
// =============================================================================

nmo_status_t nmo_chunk_write_buffer(nmo_chunk_t *chunk,
                                    const void *data,
                                    size_t size) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");

    if (size > 0 && data == NULL) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT("Non-zero size with NULL buffer");
    }
    if (size > UINT32_MAX) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT(
            "Buffer size does not fit the 32-bit length prefix");
    }

    const size_t dwords = nmo_bytes_to_dwords(size);
    size_t total_dwords = 0;
    size_t total_bytes = 0;
    if (!nmo_safe_add_size(dwords, 1u, &total_dwords) ||
        !nmo_safe_mul_size(total_dwords, sizeof(uint32_t), &total_bytes)) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT("Buffer size overflow");
    }

    // Write size
    nmo_status_t result = nmo_chunk_check_size(chunk, total_bytes);
    NMO_RETURN_IF_ERROR(result);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data_dwords = nmo_chunk_get_data_u32(chunk);
    data_dwords[state->current_pos++] = (uint32_t) size;

    // Write data
    if (size > 0 && data) {
        if ((size & 3u) != 0u) {
            data_dwords[state->current_pos + dwords - 1u] = 0u;
        }
        memcpy(&data_dwords[state->current_pos], data, size);
        state->current_pos += dwords;
    }

    // Update data_size to track written data
    if (state->current_pos > chunk->data.count) {
        chunk->data.count = state->current_pos;
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_write_buffer_no_size(nmo_chunk_t *chunk,
                                            const void *data,
                                            size_t size) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");

    if (size > 0 && data == NULL) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT("Non-zero size with NULL buffer");
    }

    if (size == 0) {
        NMO_RETURN_OK();
    }
    if (size > SIZE_MAX - 3u) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT("Buffer size overflow");
    }

    size_t dwords = (size + 3u) / 4u;

    nmo_status_t result = nmo_chunk_check_size(chunk, dwords * sizeof(uint32_t));
    NMO_RETURN_IF_ERROR(result);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data_dwords = nmo_chunk_get_data_u32(chunk);
    if ((size & 3u) != 0u) {
        data_dwords[state->current_pos + dwords - 1u] = 0u;
    }
    memcpy(&data_dwords[state->current_pos], data, size);
    state->current_pos += dwords;

    // Update data_size
    if (state->current_pos > chunk->data.count) {
        chunk->data.count = state->current_pos;
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_write_buffer_no_size_lendian16(
    nmo_chunk_t *chunk,
    const uint16_t *values,
    size_t value_count)
{
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");
    if (value_count == 0u) {
        NMO_RETURN_OK();
    }
    NMO_CHUNK_CHECK_PTR(values, "Invalid LEndian16 word buffer");

    uint32_t *data = NULL;
    nmo_status_t result = nmo_chunk_lock_write_buffer(
        chunk, value_count, &data);
    NMO_RETURN_IF_ERROR(result);
    for (size_t i = 0; i < value_count; ++i) {
        data[i] = (uint32_t)nmo_htole16(values[i]);
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_write_dword_as_words(
    nmo_chunk_t *chunk,
    uint32_t value)
{
    return nmo_chunk_write_dword_array_as_words(chunk, &value, 1u);
}

nmo_status_t nmo_chunk_write_dword_array_as_words(
    nmo_chunk_t *chunk,
    const uint32_t *values,
    size_t count)
{
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");
    if (count == 0u) {
        NMO_RETURN_OK();
    }
    NMO_CHUNK_CHECK_PTR(values, "Invalid DWORD word array");
    if (count > SIZE_MAX / sizeof(uint32_t)) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT("DWORD word array size overflow");
    }

    uint32_t *data = NULL;
    nmo_status_t result = nmo_chunk_lock_write_buffer(
        chunk, count, &data);
    NMO_RETURN_IF_ERROR(result);
    memcpy(data, values, count * sizeof(uint32_t));
    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_write_buffer_lendian16(
    nmo_chunk_t *chunk,
    const void *data,
    size_t size)
{
    const size_t start_pos = nmo_chunk_get_position(chunk);
    nmo_status_t result = nmo_chunk_write_buffer_no_size(chunk, data, size);
    NMO_RETURN_IF_ERROR(result);

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    if (size > 1u) {
        uint32_t *chunk_data = nmo_chunk_get_data_u32(chunk);
        nmo_swap_16bit_words(&chunk_data[start_pos], size / 2u);
    }
#else
    (void)start_pos;
#endif

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_read_buffer(nmo_chunk_t *chunk,
                                   void **out_data,
                                   size_t *out_size) {
    NMO_CHUNK_CHECK_ARGS2(chunk, out_data, out_size, "Invalid arguments");
    *out_data = NULL;
    *out_size = 0;

    NMO_CHUNK_CHECK_BOUNDS(chunk, 1);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data_dwords = nmo_chunk_get_data_u32(chunk);
    size_t start_pos = state->current_pos;
    uint32_t size = data_dwords[state->current_pos++];

    if (size == 0) {
        NMO_RETURN_OK();
    }

    size_t dwords = nmo_bytes_to_dwords(size);
    if (!nmo_chunk_has_read_capacity(chunk, dwords)) {
        state->current_pos = start_pos;
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR,
                               "Cannot read beyond data");
    }

    // Allocate from arena
    void *data = nmo_arena_alloc(chunk->arena, size, 1);
    if (!data) {
        state->current_pos = start_pos;
        NMO_CHUNK_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                               "Failed to allocate buffer");
    }

    memcpy(data, &data_dwords[state->current_pos], size);
    state->current_pos += dwords;

    *out_data = data;
    *out_size = size;
    NMO_RETURN_OK();
}

size_t nmo_chunk_read_and_fill_buffer(nmo_chunk_t *chunk,
                                      void *buffer,
                                      size_t buffer_size) {
    size_t size = 0;
    return nmo_chunk_read_and_fill_buffer_checked(
        chunk, buffer, buffer_size, &size) == NMO_OK ? size : 0;
}

nmo_status_t nmo_chunk_read_and_fill_buffer_checked(
    nmo_chunk_t *chunk,
    void *buffer,
    size_t buffer_size,
    size_t *out_size)
{
    NMO_CHUNK_CHECK_ARGS(chunk, buffer, "Invalid buffer read arguments");
    if (out_size) *out_size = 0;
    NMO_CHUNK_CHECK_BOUNDS(chunk, 1);
    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data_dwords = nmo_chunk_get_data_u32(chunk);
    size_t start_pos = state->current_pos;
    uint32_t size = data_dwords[state->current_pos++];
    if (size == 0) return NMO_OK;
    if ((size_t)size > buffer_size) {
        state->current_pos = start_pos;
        return NMO_ERR_OUT_OF_BOUNDS;
    }
    size_t dwords = nmo_bytes_to_dwords(size);
    if (!nmo_chunk_has_read_capacity(chunk, dwords)) {
        state->current_pos = start_pos;
        return NMO_ERR_TRUNCATED_CHUNK;
    }
    memcpy(buffer, &data_dwords[state->current_pos], size);
    state->current_pos += dwords;
    if (out_size) *out_size = size;
    return NMO_OK;
}

size_t nmo_chunk_read_and_fill_buffer_nosize(nmo_chunk_t *chunk,
                                             void *buffer,
                                             size_t buffer_size) {
    return nmo_chunk_read_and_fill_buffer_nosize_checked(
        chunk, buffer, buffer_size) == NMO_OK ? buffer_size : 0;
}

nmo_status_t nmo_chunk_read_and_fill_buffer_nosize_checked(
    nmo_chunk_t *chunk,
    void *buffer,
    size_t buffer_size)
{
    NMO_CHUNK_CHECK_ARGS(chunk, buffer, "Invalid buffer read arguments");
    if (buffer_size == 0) return NMO_OK;
    size_t dwords = nmo_bytes_to_dwords(buffer_size);
    NMO_CHUNK_CHECK_BOUNDS(chunk, dwords);
    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data_dwords = nmo_chunk_get_data_u32(chunk);
    memcpy(buffer, &data_dwords[state->current_pos], buffer_size);
    state->current_pos += dwords;
    return NMO_OK;
}

nmo_status_t nmo_chunk_read_buffer_no_size_lendian16(
    nmo_chunk_t *chunk,
    uint16_t *values,
    size_t value_count)
{
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");
    if (value_count == 0u) {
        NMO_RETURN_OK();
    }
    NMO_CHUNK_CHECK_PTR(values, "Invalid LEndian16 word buffer");

    const uint32_t *data = NULL;
    nmo_status_t result = nmo_chunk_lock_read_buffer(
        chunk, value_count, &data);
    NMO_RETURN_IF_ERROR(result);
    for (size_t i = 0; i < value_count; ++i) {
        values[i] = nmo_le16toh((uint16_t)(data[i] & UINT32_C(0xFFFF)));
    }
    nmo_chunk_get_parser_state(chunk)->current_pos += value_count;
    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_read_dword_as_words(
    nmo_chunk_t *chunk,
    uint32_t *out_value)
{
    return nmo_chunk_read_dword_array_as_words(chunk, out_value, 1u);
}

nmo_status_t nmo_chunk_read_dword_array_as_words(
    nmo_chunk_t *chunk,
    uint32_t *out_values,
    size_t count)
{
    NMO_CHUNK_CHECK_ARGS(chunk, out_values, "Invalid DWORD word array output");
    if (count == 0u) {
        NMO_RETURN_OK();
    }
    if (count > SIZE_MAX / sizeof(uint32_t)) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT("DWORD word array size overflow");
    }

    const uint32_t *data = NULL;
    nmo_status_t result = nmo_chunk_lock_read_buffer(
        chunk, count, &data);
    NMO_RETURN_IF_ERROR(result);
    memcpy(out_values, data, count * sizeof(uint32_t));
    nmo_chunk_get_parser_state(chunk)->current_pos += count;
    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_read_buffer_lendian16(
    nmo_chunk_t *chunk,
    void *buffer,
    size_t size)
{
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");
    if (size == 0u) {
        NMO_RETURN_OK();
    }
    NMO_CHUNK_CHECK_PTR(buffer, "Invalid LEndian16 byte buffer");
    if (size > SIZE_MAX - 3u) {
        NMO_CHUNK_RETURN_INVALID_ARGUMENT("LEndian16 buffer size overflow");
    }

    const size_t dword_count = nmo_bytes_to_dwords(size);
    const uint32_t *data = NULL;
    nmo_status_t result = nmo_chunk_lock_read_buffer(
        chunk, dword_count, &data);
    NMO_RETURN_IF_ERROR(result);
    memcpy(buffer, data, size);

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    if (size > 1u) {
        nmo_swap_16bit_words(buffer, size / 2u);
    }
#endif

    nmo_chunk_get_parser_state(chunk)->current_pos += dword_count;
    NMO_RETURN_OK();
}

// =============================================================================
// Object References
// =============================================================================

nmo_status_t nmo_chunk_encode_object_id(const nmo_chunk_t *chunk, nmo_object_id_t id,
                                        uint32_t *out_value) {
    NMO_CHUNK_CHECK_ARGS(chunk, out_value, "Invalid arguments");
    return encode_object_id(chunk, id, out_value);
}

nmo_status_t nmo_chunk_write_object_id(nmo_chunk_t *chunk, nmo_object_id_t id) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");

    nmo_status_t result = nmo_chunk_check_size(chunk, sizeof(uint32_t));
    NMO_RETURN_IF_ERROR(result);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    const nmo_chunk_file_context_t *ctx = get_file_context(chunk);
    const int in_file_context = (ctx != NULL && ctx->runtime_to_file != NULL);

    uint32_t encoded_value = 0;
    result = encode_object_id(chunk, id, &encoded_value);
    NMO_RETURN_IF_ERROR(result);

    /* A file-mode probe writes runtime IDs until its file map is available.
       Record nulls too, so they become -1 when index zero is a real object. */
    if (!in_file_context && (id != 0 || (chunk->chunk_options & NMO_CHUNK_OPTION_FILE) != 0u)) {
        if (state->current_pos > UINT32_MAX) {
            NMO_CHUNK_RETURN_INVALID_ARGUMENT(
                "Object ID position does not fit the 32-bit format");
        }
        uint32_t pos = (uint32_t) state->current_pos;
        nmo_status_t list_result = nmo_chunk_array_append(&chunk->ids, chunk->arena, sizeof(uint32_t), &pos);
        NMO_RETURN_IF_ERROR(list_result);
        /* CKStateChunk: file-mode does NOT serialize ID lists */
        if ((chunk->chunk_options & NMO_CHUNK_OPTION_FILE) == 0) {
            chunk->chunk_options |= NMO_CHUNK_OPTION_IDS;
        }
    }

    uint32_t *data_dwords = nmo_chunk_get_data_u32(chunk);
    data_dwords[state->current_pos++] = encoded_value;

    // Update data_size to track written data
    if (state->current_pos > chunk->data.count) {
        chunk->data.count = state->current_pos;
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_write_raw_object_id(nmo_chunk_t *chunk, nmo_object_id_t raw_id) {
    NMO_CHUNK_CHECK_ARG(chunk, "Invalid chunk argument");
    return nmo_chunk_write_dword(chunk, (uint32_t)raw_id);
}

nmo_status_t nmo_chunk_read_object_id(nmo_chunk_t *chunk, nmo_object_id_t *out_id) {
    NMO_CHUNK_CHECK_ARGS(chunk, out_id, "Invalid arguments");
    *out_id = NMO_OBJECT_ID_NONE;

    NMO_CHUNK_CHECK_BOUNDS(chunk, 1);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data_dwords = nmo_chunk_get_data_u32(chunk);
    const size_t start_pos = state->current_pos;
    if (chunk->chunk_version < NMO_CHUNK_VERSION1) {
        /* CKStateChunk::ReadObjectID of chunks older than version 4: a flag
           dword, and when it is set two dwords to skip and the id, not mapped
           through a file. */
        const uint32_t present = data_dwords[state->current_pos++];
        if (present == 0) {
            *out_id = NMO_OBJECT_ID_NONE;
            return NMO_OK;
        }
        if (!nmo_chunk_has_read_capacity(chunk, 3)) {
            state->current_pos = start_pos;
            NMO_CHUNK_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR,
                                   "Object id of an old chunk is truncated");
        }
        state->current_pos += 2;
        *out_id = (nmo_object_id_t)data_dwords[state->current_pos++];
        return NMO_OK;
    }
    const uint32_t raw_id = data_dwords[state->current_pos++];
    nmo_object_id_t id = NMO_OBJECT_ID_NONE;
    nmo_status_t result = decode_object_id(chunk, raw_id, false, &id);
    if (result != NMO_OK) {
        state->current_pos = start_pos;
        return result;
    }
    *out_id = id;
    return NMO_OK;
}

nmo_status_t nmo_chunk_read_object_id_preserve(nmo_chunk_t *chunk,
                                                nmo_object_id_t *out_raw_id,
                                                nmo_object_id_t *out_id) {
    NMO_CHUNK_CHECK_ARGS(chunk, out_raw_id, "Invalid arguments");
    NMO_CHUNK_CHECK_ARG(out_id, "Invalid decoded object ID output");
    *out_raw_id = NMO_OBJECT_ID_NONE;
    *out_id = NMO_OBJECT_ID_NONE;
    NMO_CHUNK_CHECK_BOUNDS(chunk, 1);

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data_dwords = nmo_chunk_get_data_u32(chunk);
    const size_t start_pos = state->current_pos;
    const uint32_t raw_id = data_dwords[state->current_pos++];
    nmo_object_id_t id = NMO_OBJECT_ID_NONE;
    nmo_status_t result = decode_object_id(chunk, raw_id, true, &id);
    if (result != NMO_OK) {
        state->current_pos = start_pos;
        return result;
    }
    *out_raw_id = (nmo_object_id_t)raw_id;
    *out_id = id;
    return NMO_OK;
}
