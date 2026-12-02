/**
 * @file chunk_primitives.c
 * @brief Primitive scalar, string, math, and color serialization for CKStateChunk.
 */

#include "chunk_internal.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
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
