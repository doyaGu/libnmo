#include "builtin_type_values_internal.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

nmo_status_t nmo_validate_value_to_string_args(
    const void *value,
    const char *buffer,
    size_t buffer_size,
    size_t min_buffer_size,
    const char *message)
{
    if (!value || !buffer || buffer_size < min_buffer_size) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "%s", message);
    }

    NMO_RETURN_OK();
}

void nmo_format_real_text(
    double value,
    char *buffer,
    size_t buffer_size)
{
    if (isnan(value)) {
        snprintf(buffer, buffer_size, "NaN");
    } else if (isinf(value)) {
        snprintf(buffer, buffer_size, value > 0.0 ? "Infinity" : "-Infinity");
    } else {
        snprintf(buffer, buffer_size, "%.6g", value);
    }
}

void nmo_format_float_tuple_text(
    const float *values,
    size_t count,
    char *buffer,
    size_t buffer_size)
{
    switch (count) {
        case 2:
            snprintf(buffer, buffer_size, "(%.6g, %.6g)",
                     values[0], values[1]);
            break;
        case 3:
            snprintf(buffer, buffer_size, "(%.6g, %.6g, %.6g)",
                     values[0], values[1], values[2]);
            break;
        case 4:
            snprintf(buffer, buffer_size, "(%.6g, %.6g, %.6g, %.6g)",
                     values[0], values[1], values[2], values[3]);
            break;
        default:
            snprintf(buffer, buffer_size, "()");
            break;
    }
}

nmo_status_t nmo_format_i64_text(
    int64_t value,
    char *buffer,
    size_t buffer_size)
{
    snprintf(buffer, buffer_size, "%lld", (long long)value);
    NMO_RETURN_OK();
}

nmo_status_t nmo_format_u64_text(
    uint64_t value,
    char *buffer,
    size_t buffer_size)
{
    snprintf(buffer, buffer_size, "%llu", (unsigned long long)value);
    NMO_RETURN_OK();
}

/* ============================================================================
 * Float Converters
 * ============================================================================ */

nmo_status_t nmo_type_float_to_string(
    const void *value,
    char *buffer,
    size_t buffer_size)
{
    nmo_status_t status = nmo_validate_value_to_string_args(
        value, buffer, buffer_size, 16, "Invalid arguments for float_to_string");
    if (status != NMO_OK) {
        return status;
    }

    NMO_LOAD_SCALAR(float, decoded, value);
    nmo_format_real_text((double)decoded, buffer, buffer_size);
    NMO_RETURN_OK();
}

nmo_status_t nmo_type_float_from_string(
    void *value,
    const char *string)
{
    if (!value || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for float_from_string");
    }

    // Handle special cases
    if (strcmp(string, "NaN") == 0) {
        NMO_STORE_SCALAR(float, value, NAN);
        NMO_RETURN_OK();
    }
    if (strcmp(string, "Infinity") == 0 || strcmp(string, "+Infinity") == 0) {
        NMO_STORE_SCALAR(float, value, INFINITY);
        NMO_RETURN_OK();
    }
    if (strcmp(string, "-Infinity") == 0) {
        NMO_STORE_SCALAR(float, value, -INFINITY);
        NMO_RETURN_OK();
    }

    float result = 0.0f;
    if (nmo_parse_f32(string, &result) != NMO_OK) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Invalid float format");
    }

    NMO_STORE_SCALAR(float, value, result);
    NMO_RETURN_OK();
}

/* ============================================================================
 * Int Converters
 * ============================================================================ */

nmo_status_t nmo_type_int_to_string(
    const void *value,
    char *buffer,
    size_t buffer_size,
    bool use_hex)
{
    nmo_status_t status = nmo_validate_value_to_string_args(
        value, buffer, buffer_size, 16, "Invalid arguments for int_to_string");
    if (status != NMO_OK) {
        return status;
    }

    NMO_LOAD_SCALAR(int32_t, i, value);

    if (use_hex) {
        snprintf(buffer, buffer_size, "0x%X", (unsigned int)i);
    } else {
        snprintf(buffer, buffer_size, "%d", i);
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_type_int_from_string(
    void *value,
    const char *string)
{
    if (!value || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for int_from_string");
    }

    int32_t result = 0;
    if (nmo_parse_i32_range_base(string, 0, INT32_MIN, INT32_MAX, &result) != NMO_OK) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Invalid int format");
    }

    NMO_STORE_SCALAR(int32_t, value, result);
    NMO_RETURN_OK();
}

/* ============================================================================
 * Bool Converters
 * ============================================================================ */

nmo_status_t nmo_type_bool_to_string(
    const void *value,
    char *buffer,
    size_t buffer_size)
{
    nmo_status_t status = nmo_validate_value_to_string_args(
        value, buffer, buffer_size, 6, "Invalid arguments for bool_to_string");
    if (status != NMO_OK) {
        return status;
    }

    NMO_LOAD_SCALAR(bool, b, value);
    snprintf(buffer, buffer_size, b ? "true" : "false");

    NMO_RETURN_OK();
}

nmo_status_t nmo_type_bool_from_string(
    void *value,
    const char *string)
{
    if (!value || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for bool_from_string");
    }

    // Skip whitespace
    while (*string && isspace(*string)) string++;

    if (strcmp(string, "true") == 0 || strcmp(string, "1") == 0 ||
        strcmp(string, "TRUE") == 0 || strcmp(string, "True") == 0) {
        NMO_STORE_SCALAR(bool, value, true);
    } else if (strcmp(string, "false") == 0 || strcmp(string, "0") == 0 ||
               strcmp(string, "FALSE") == 0 || strcmp(string, "False") == 0) {
        NMO_STORE_SCALAR(bool, value, false);
    } else {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Invalid bool format (expected true/false/1/0)");
    }

    NMO_RETURN_OK();
}

/* ============================================================================
 * Vector Converters
 * ============================================================================ */

nmo_status_t nmo_parse_float_tuple(
    const char *kind,
    const char *string,
    float *out,
    int count)
{
    if (!kind || !string || !out || count <= 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for nmo_parse_float_tuple");
    }

    nmo_status_t st = nmo_parse_f32_parenthesized_tuple(
        string, ",;", out, (size_t)count);
    if (st != NMO_OK) {
        /* Without parentheses, as CK2's vector string functions write ("16,8") */
        st = nmo_parse_f32_tuple(string, out, (size_t)count);
    }
    if (st != NMO_OK) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Invalid %s tuple", kind);
    }

    NMO_RETURN_OK();
}

static nmo_status_t nmo_float_tuple_to_string(
    const void *value,
    char *buffer,
    size_t buffer_size,
    size_t min_buffer_size,
    size_t count,
    const char *message)
{
    nmo_status_t status = nmo_validate_value_to_string_args(
        value, buffer, buffer_size, min_buffer_size, message);
    if (status != NMO_OK) {
        return status;
    }

    nmo_format_float_tuple_text(
        (const float *)value, count, buffer, buffer_size);
    NMO_RETURN_OK();
}

static nmo_status_t nmo_float_tuple_from_string(
    void *value,
    const char *string,
    const char *kind,
    size_t count,
    const char *message)
{
    if (!value || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "%s", message);
    }

    return nmo_parse_float_tuple(kind, string, (float *)value, (int)count);
}

nmo_status_t nmo_type_vector2_to_string(
    const void *value,
    char *buffer,
    size_t buffer_size)
{
    return nmo_float_tuple_to_string(
        value, buffer, buffer_size, 24, 2,
        "Invalid arguments for vector2_to_string");
}

nmo_status_t nmo_type_vector2_from_string(
    void *value,
    const char *string)
{
    return nmo_float_tuple_from_string(
        value, string, "Vector2", 2,
        "Invalid arguments for vector2_from_string");
}

nmo_status_t nmo_type_vector3_to_string(
    const void *value,
    char *buffer,
    size_t buffer_size)
{
    return nmo_float_tuple_to_string(
        value, buffer, buffer_size, 32, 3,
        "Invalid arguments for vector_to_string");
}

nmo_status_t nmo_type_vector3_from_string(
    void *value,
    const char *string)
{
    return nmo_float_tuple_from_string(
        value, string, "Vector", 3,
        "Invalid arguments for vector_from_string");
}

nmo_status_t nmo_type_vector4_to_string(
    const void *value,
    char *buffer,
    size_t buffer_size)
{
    return nmo_float_tuple_to_string(
        value, buffer, buffer_size, 48, 4,
        "Invalid arguments for vector4_to_string");
}

nmo_status_t nmo_type_vector4_from_string(
    void *value,
    const char *string)
{
    return nmo_float_tuple_from_string(
        value, string, "Vector4", 4,
        "Invalid arguments for vector4_from_string");
}

/* ============================================================================
 * Quaternion Converters
 * ============================================================================ */

nmo_status_t nmo_type_quaternion_to_string(
    const void *value,
    char *buffer,
    size_t buffer_size)
{
    return nmo_float_tuple_to_string(
        value, buffer, buffer_size, 48, 4,
        "Invalid arguments for quaternion_to_string");
}

nmo_status_t nmo_type_quaternion_from_string(
    void *value,
    const char *string)
{
    return nmo_float_tuple_from_string(
        value, string, "Quaternion", 4,
        "Invalid arguments for quaternion_from_string");
}

/* ============================================================================
 * Matrix/Color Converters
 * ============================================================================ */

nmo_status_t nmo_type_matrix_to_string(
    const void *value,
    char *buffer,
    size_t buffer_size)
{
    nmo_status_t status = nmo_validate_value_to_string_args(
        value, buffer, buffer_size, 128, "Invalid arguments for matrix_to_string");
    if (status != NMO_OK) {
        return status;
    }

    const nmo_matrix_t *m = (const nmo_matrix_t*)value;
    snprintf(buffer, buffer_size,
             "(%.6g, %.6g, %.6g, %.6g; %.6g, %.6g, %.6g, %.6g; %.6g, %.6g, %.6g, %.6g; %.6g, %.6g, %.6g, %.6g)",
             m->m[0][0], m->m[0][1], m->m[0][2], m->m[0][3],
             m->m[1][0], m->m[1][1], m->m[1][2], m->m[1][3],
             m->m[2][0], m->m[2][1], m->m[2][2], m->m[2][3],
             m->m[3][0], m->m[3][1], m->m[3][2], m->m[3][3]);
    NMO_RETURN_OK();
}

nmo_status_t nmo_type_matrix_from_string(
    void *value,
    const char *string)
{
    if (!value || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for matrix_from_string");
    }

    float tmp[16];
    nmo_status_t r = nmo_parse_float_tuple("Matrix", string, tmp, 16);
    if (r != NMO_OK) {
        return r;
    }

    nmo_matrix_t *m = (nmo_matrix_t*)value;
    for (int row = 0; row < 4; row++) {
        for (int col = 0; col < 4; col++) {
            m->m[row][col] = tmp[row * 4 + col];
        }
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_type_color_to_string(
    const void *value,
    char *buffer,
    size_t buffer_size)
{
    return nmo_float_tuple_to_string(
        value, buffer, buffer_size, 48, 4,
        "Invalid arguments for color_to_string");
}

/*
 * "#AARRGGBB" / "0xAARRGGBB" (or 6 digits, opaque). Returns false when the
 * text has no hex prefix so the caller can try the float tuple form.
 */
static bool nmo_parse_argb_hex(const char *string, uint32_t *out_argb, bool *out_valid)
{
    const char *p = string;
    while (isspace((unsigned char)*p)) {
        p++;
    }
    if (*p == '#') {
        p++;
    } else if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2;
    } else {
        return false;
    }

    size_t digits = 0;
    while (isxdigit((unsigned char)p[digits])) {
        digits++;
    }
    const char *end = p + digits;
    while (isspace((unsigned char)*end)) {
        end++;
    }
    *out_valid = (digits == 8 || digits == 6) && *end == '\0';
    if (*out_valid) {
        uint32_t argb = (uint32_t)strtoul(p, NULL, 16);
        *out_argb = digits == 6 ? (0xFF000000u | argb) : argb;
    }
    return true;
}

nmo_status_t nmo_type_color_from_string(
    void *value,
    const char *string)
{
    uint32_t argb = 0;
    bool valid = false;
    if (value && string && nmo_parse_argb_hex(string, &argb, &valid)) {
        if (!valid) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Invalid Color hex value");
        }
        nmo_color_from_argb32(argb, (nmo_color_t *)value);
        NMO_RETURN_OK();
    }
    /* "R,G,B,A" (or "R,G,B", opaque) in bytes, as Virtools writes color defaults */
    float bytes[4];
    bool parsed = value && string && nmo_parse_f32_tuple(string, bytes, 4) == NMO_OK;
    if (!parsed && value && string && nmo_parse_f32_tuple(string, bytes, 3) == NMO_OK) {
        bytes[3] = 255.0f;
        parsed = true;
    }
    if (parsed) {
        float *rgba = (float *)value;
        for (int i = 0; i < 4; i++) {
            rgba[i] = bytes[i] / 255.0f;
        }
        NMO_RETURN_OK();
    }
    return nmo_float_tuple_from_string(
        value, string, "Color", 4,
        "Invalid arguments for color_from_string");
}

/* ============================================================================
 * String Escape/Unescape Utilities
 * ============================================================================ */

size_t nmo_string_escape(
    const char *src,
    char *dst,
    size_t dst_size)
{
    if (!src || !dst || dst_size < 3) {
        return 0;
    }

    size_t offset = 0;
    dst[offset++] = '"';  // Opening quote

    for (const char *p = src; *p && offset + 2 < dst_size; p++) {
        switch (*p) {
            case '"':  dst[offset++] = '\\'; dst[offset++] = '"'; break;
            case '\\': dst[offset++] = '\\'; dst[offset++] = '\\'; break;
            case '\n': dst[offset++] = '\\'; dst[offset++] = 'n'; break;
            case '\r': dst[offset++] = '\\'; dst[offset++] = 'r'; break;
            case '\t': dst[offset++] = '\\'; dst[offset++] = 't'; break;
            default:
                if (*p >= 32 && *p <= 126) {
                    dst[offset++] = *p;
                } else {
                    // Escape non-printable as \xHH
                    if (offset + 4 < dst_size) {
                        offset += snprintf(dst + offset, dst_size - offset, 
                                         "\\x%02X", (unsigned char)*p);
                    }
                }
                break;
        }
    }

    if (offset < dst_size) {
        dst[offset++] = '"';  // Closing quote
    }
    if (offset < dst_size) {
        dst[offset] = '\0';
    } else {
        dst[dst_size - 1] = '\0';
        offset = dst_size - 1;
    }

    return offset;
}

static int nmo_hex_digit_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

size_t nmo_string_unescape(
    const char *src,
    char *dst,
    size_t dst_size)
{
    if (!src || !dst || dst_size < 1) {
        return 0;
    }

    // Skip opening quote
    if (*src == '"') src++;

    size_t offset = 0;
    for (const char *p = src; *p && offset + 1 < dst_size; p++) {
        if (*p == '"') break;  // Closing quote
        
        if (*p == '\\' && *(p + 1)) {
            p++;
            switch (*p) {
                case '"':  dst[offset++] = '"'; break;
                case '\\': dst[offset++] = '\\'; break;
                case 'n':  dst[offset++] = '\n'; break;
                case 'r':  dst[offset++] = '\r'; break;
                case 't':  dst[offset++] = '\t'; break;
                case 'x':  // Hex escape \xHH
                    if (isxdigit(*(p + 1)) && isxdigit(*(p + 2))) {
                        int hi = nmo_hex_digit_value(*(p + 1));
                        int lo = nmo_hex_digit_value(*(p + 2));
                        dst[offset++] = (char)((hi << 4) | lo);
                        p += 2;
                    }
                    break;
                default:
                    dst[offset++] = *p;
                    break;
            }
        } else {
            dst[offset++] = *p;
        }
    }

    if (offset < dst_size) {
        dst[offset] = '\0';
    } else {
        dst[dst_size - 1] = '\0';
        offset = dst_size - 1;
    }

    return offset;
}

/* ============================================================================
 * String Converters
 * ============================================================================ */

nmo_status_t nmo_type_string_to_string(
    const void *value,
    char *buffer,
    size_t buffer_size)
{
    nmo_status_t status = nmo_validate_value_to_string_args(
        value, buffer, buffer_size, 3, "Invalid arguments for string_to_string");
    if (status != NMO_OK) {
        return status;
    }

    NMO_LOAD_SCALAR(const char *, str, value);
    if (!str) {
        snprintf(buffer, buffer_size, "\"\"");
        NMO_RETURN_OK();
    }

    nmo_string_escape(str, buffer, buffer_size);
    NMO_RETURN_OK();
}

nmo_status_t nmo_type_string_from_string(
    void *value,
    const char *string,
    nmo_arena_t *arena)
{
    if (!value || !string || !arena) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for string_from_string");
    }

    // Estimate unescaped length (worst case: same as input)
    size_t max_len = strlen(string) + 1;
    char *temp = (char*)nmo_arena_alloc(arena, max_len, 1);
    if (!temp) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to allocate string buffer");
    }

    nmo_string_unescape(string, temp, max_len);
    
    // Allocate exact size needed
    size_t actual_len = strlen(temp) + 1;
    char *result = (char*)nmo_arena_alloc(arena, actual_len, 1);
    if (!result) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to allocate final string");
    }

    memcpy(result, temp, actual_len);
    NMO_STORE_SCALAR(char *, value, result);

    NMO_RETURN_OK();
}

/* ============================================================================
 * Object ID Converters
 * ============================================================================ */

nmo_status_t nmo_type_object_id_to_string(
    const void *value,
    char *buffer,
    size_t buffer_size)
{
    if (!value || !buffer || buffer_size == 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for object_id_to_string");
    }

    NMO_LOAD_SCALAR(nmo_object_id_t, id, value);
    int written = snprintf(buffer, buffer_size, "#%u", id);
    if (written < 0 || (size_t)written >= buffer_size) {
        NMO_RETURN_ERROR(NMO_ERR_BUFFER_OVERRUN, NMO_SEVERITY_ERROR, "Buffer too small for object id");
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_type_object_id_from_string(
    void *value,
    const char *string)
{
    if (!value || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for object_id_from_string");
    }

    // Parse #id format
    if (*string == '#') {
        nmo_object_id_t id = 0;
        if (nmo_parse_object_id(string, &id) == NMO_OK) {
            NMO_STORE_SCALAR(nmo_object_id_t, value, id);
            NMO_RETURN_OK();
        }
    }

    NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Invalid object ID format (expected #id)");
}

/* ============================================================================
 * General-Purpose Dispatcher
 * ============================================================================ */

/* Semantic vtable handlers — new signature */
