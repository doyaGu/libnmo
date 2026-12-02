#include "builtin_type_values_internal.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_int,
    nmo_vt_equals_int32, nmo_vt_hash_int32,
    nmo_vt_to_string_int32, nmo_vt_from_string_int32)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_float,
    nmo_equals_float_bits, nmo_hash_float_bits,
    nmo_vt_to_string_float, nmo_vt_from_string_float)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_angle,
    nmo_equals_float_bits, nmo_hash_float_bits,
    nmo_vt_to_string_angle, nmo_vt_from_string_angle)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_percentage,
    nmo_equals_float_bits, nmo_hash_float_bits,
    nmo_vt_to_string_percentage, nmo_vt_from_string_percentage)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_bool,
    nmo_equals_bool32, nmo_hash_bool32,
    nmo_vt_to_string_bool32, nmo_vt_from_string_bool32)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_double,
    nmo_equals_double_bits, nmo_hash_double_bits,
    nmo_vt_to_string_double, nmo_vt_from_string_double)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_int8,
    nmo_vt_equals_int8, nmo_vt_hash_int8,
    nmo_vt_to_string_int8, nmo_vt_from_string_int8)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_uint8,
    nmo_vt_equals_uint8, nmo_vt_hash_uint8,
    nmo_vt_to_string_uint8, nmo_vt_from_string_uint8)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_int16,
    nmo_vt_equals_int16, nmo_vt_hash_int16,
    nmo_vt_to_string_int16, nmo_vt_from_string_int16)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_uint16,
    nmo_vt_equals_uint16, nmo_vt_hash_uint16,
    nmo_vt_to_string_uint16, nmo_vt_from_string_uint16)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_uint32,
    nmo_vt_equals_uint32, nmo_vt_hash_uint32,
    nmo_vt_to_string_uint32, nmo_vt_from_string_uint32)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_classid,
    nmo_vt_equals_uint32, nmo_vt_hash_uint32,
    nmo_vt_to_string_classid, nmo_vt_from_string_classid)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_int64,
    nmo_vt_equals_int64, nmo_vt_hash_int64,
    nmo_vt_to_string_int64, nmo_vt_from_string_int64)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_uint64,
    nmo_vt_equals_uint64, nmo_vt_hash_uint64,
    nmo_vt_to_string_uint64, nmo_vt_from_string_uint64)
NMO_DEFINE_ZERO_COPY_TYPE_VTABLE(
    nmo_builtin_vtable_string,
    nmo_builtin_copy_string,
    nmo_equals_string_value, nmo_hash_string_value,
    nmo_vt_to_string_string, nmo_vt_from_string_string)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_pointer,
    nmo_equals_pointer, nmo_hash_pointer,
    nmo_vt_to_string_pointer, nmo_vt_from_string_pointer)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_chunk,
    nmo_equals_pointer, nmo_hash_pointer,
    nmo_vt_to_string_pointer, nmo_vt_from_string_pointer)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_guid,
    nmo_equals_guid, nmo_hash_guid,
    nmo_vt_to_string_guid, nmo_vt_from_string_guid)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_object_id,
    nmo_equals_object_id, nmo_hash_object_id,
    nmo_vt_to_string_object_id, nmo_vt_from_string_object_id)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_vector2,
    nmo_equals_bytes_vector2, nmo_hash_bytes_vector2,
    nmo_vt_to_string_vector2, nmo_vt_from_string_vector2)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_vector3,
    nmo_equals_bytes_vector3, nmo_hash_bytes_vector3,
    nmo_vt_to_string_vector3, nmo_vt_from_string_vector3)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_vector4,
    nmo_equals_bytes_vector4, nmo_hash_bytes_vector4,
    nmo_vt_to_string_vector4, nmo_vt_from_string_vector4)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_quaternion,
    nmo_equals_bytes_quaternion, nmo_hash_bytes_quaternion,
    nmo_vt_to_string_quaternion, nmo_vt_from_string_quaternion)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_matrix,
    nmo_equals_bytes_matrix, nmo_hash_bytes_matrix,
    nmo_vt_to_string_matrix, nmo_vt_from_string_matrix)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_color,
    nmo_equals_bytes_color, nmo_hash_bytes_color,
    nmo_vt_to_string_color, nmo_vt_from_string_color)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_rect,
    nmo_equals_bytes_rect, nmo_hash_bytes_rect,
    nmo_vt_to_string_rect, nmo_vt_from_string_rect)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_eulerangles,
    nmo_equals_bytes_eulerangles, nmo_hash_bytes_eulerangles,
    nmo_vt_to_string_eulerangles, nmo_vt_from_string_eulerangles)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_box,
    nmo_equals_bytes_box, nmo_hash_bytes_box,
    nmo_vt_to_string_box, nmo_vt_from_string_box)
NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_time,
    nmo_equals_float_bits, nmo_hash_float_bits,
    nmo_vt_to_string_time, nmo_vt_from_string_time)

const nmo_type_vtable_t nmo_builtin_vtable_none = {
    .to_string = nmo_vt_to_string_none,
    .from_string = nmo_vt_from_string_none,
};

const nmo_type_vtable_t nmo_builtin_vtable_voidbuf = {
    .to_string = nmo_vt_to_string_voidbuf,
    .from_string = nmo_vt_from_string_voidbuf,
};

static nmo_status_t nmo_builtin_create_array(void *instance, const nmo_type_descriptor_t *type, void *context) {
    (void)type;
    (void)context;

    if (instance == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "array create: NULL instance");
    }

    nmo_array_t *arr = (nmo_array_t *)instance;
    return nmo_array_init(arr, 1, 0, NULL);
}

static void nmo_builtin_destroy_array(void *instance, const nmo_type_descriptor_t *type, void *context) {
    (void)type;
    (void)context;

    if (instance == NULL) {
        return;
    }

    nmo_array_dispose((nmo_array_t *)instance);
}

static nmo_status_t nmo_builtin_copy_array(
    const void *src,
    void *dst,
    const nmo_type_descriptor_t *type,
    nmo_arena_t *arena
) {
    (void)type;
    (void)arena;

    if (src == NULL || dst == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "array copy: NULL argument");
    }

    const nmo_array_t *src_arr = (const nmo_array_t *)src;
    nmo_array_t *dst_arr = (nmo_array_t *)dst;

    /* Ensure destination starts empty to avoid leaking pre-existing backing store. */
    memset(dst_arr, 0, sizeof(*dst_arr));

    if (src_arr->element_size == 0) {
        /* Treat as empty byte array for resilience. */
        return nmo_array_init(dst_arr, 1, 0, NULL);
    }

    return nmo_array_clone(src_arr, dst_arr, &src_arr->allocator);
}

static bool nmo_builtin_equals_array(const void *a, const void *b) {
    if (a == b) {
        return true;
    }
    if (a == NULL || b == NULL) {
        return false;
    }

    const nmo_array_t *aa = (const nmo_array_t *)a;
    const nmo_array_t *bb = (const nmo_array_t *)b;

    if (aa->element_size != bb->element_size || aa->count != bb->count) {
        return false;
    }
    if (aa->count == 0) {
        return true;
    }
    if (aa->data == NULL || bb->data == NULL) {
        return false;
    }

    size_t byte_len = aa->count * aa->element_size;
    return memcmp(aa->data, bb->data, byte_len) == 0;
}

static uint32_t nmo_builtin_hash_array(const void *instance) {
    if (instance == NULL) {
        return 0;
    }

    const nmo_array_t *arr = (const nmo_array_t *)instance;
    const uint32_t seed = nmo_hash_int32((uint32_t)arr->element_size) ^ nmo_hash_int32((uint32_t)arr->count);

    if (arr->count == 0 || arr->data == NULL || arr->element_size == 0) {
        return seed;
    }

    size_t byte_len = arr->count * arr->element_size;
    return nmo_murmur3_32(arr->data, byte_len, seed);
}

static nmo_status_t nmo_builtin_to_string_array(
    const void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer,
    size_t buffer_size,
    int depth
) {
    (void)type;
    (void)registry;
    (void)depth;

    if (buffer == NULL || buffer_size == 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "array to_string: invalid buffer");
    }

    if (value == NULL) {
        int written = snprintf(buffer, buffer_size, "null");
        if (written < 0 || (size_t)written >= buffer_size) {
            NMO_RETURN_ERROR(NMO_ERR_BUFFER_OVERRUN, NMO_SEVERITY_ERROR, "array to_string: buffer too small");
        }
        NMO_RETURN_OK();
    }

    const nmo_array_t *arr = (const nmo_array_t *)value;
    int written = snprintf(buffer, buffer_size, "array(count=%zu, element_size=%zu)", arr->count, arr->element_size);
    if (written < 0 || (size_t)written >= buffer_size) {
        NMO_RETURN_ERROR(NMO_ERR_BUFFER_OVERRUN, NMO_SEVERITY_ERROR, "array to_string: buffer too small");
    }

    NMO_RETURN_OK();
}

static nmo_status_t nmo_builtin_from_string_array(
    void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const char *string
) {
    (void)type;
    (void)registry;

    if (value == NULL || string == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "array from_string: NULL argument");
    }

    /* Minimal parser: accept "[]" as an empty byte array. */
    if (strcmp(string, "[]") != 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "array from_string: expected []");
    }

    nmo_array_t *arr = (nmo_array_t *)value;
    nmo_array_dispose(arr);
    return nmo_array_init(arr, 1, 0, NULL);
}

const nmo_type_vtable_t nmo_builtin_vtable_array = {
    .create = nmo_builtin_create_array,
    .destroy = nmo_builtin_destroy_array,
    .copy = nmo_builtin_copy_array,
    .equals = nmo_builtin_equals_array,
    .hash = nmo_builtin_hash_array,
    .to_string = nmo_builtin_to_string_array,
    .from_string = nmo_builtin_from_string_array,
};


/* ============================================================================
 * Builtin type value handlers
 * ============================================================================ */

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

nmo_status_t nmo_vt_to_string_angle(
    const void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer, size_t buffer_size, int depth)
{
    (void)type; (void)registry; (void)depth;
    NMO_LOAD_SCALAR(float, rad, value);
    double deg = (double)rad * (180.0 / M_PI);
    snprintf(buffer, buffer_size, "%.6g\xC2\xB0", deg);
    NMO_RETURN_OK();
}

/*
 * An angle in radians from "TURNS:DEGREES" (as Virtools writes angle
 * defaults, "0:20"), from degrees with a degree sign (as the angle is
 * written above, "20°"), or from a plain number of radians.
 */
nmo_status_t nmo_vt_from_string_angle(
    void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const char *string)
{
    (void)type;
    (void)registry;
    if (!value || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments for angle from_string");
    }
    const char *colon = strchr(string, ':');
    const char *degree_sign = strstr(string, "\xC2\xB0");
    if (colon == NULL && degree_sign == NULL) {
        return nmo_type_float_from_string(value, string);
    }

    char *end = NULL;
    double degrees = 0.0;
    if (colon != NULL) {
        long turns = strtol(string, &end, 10);
        if (end != colon) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Invalid angle turns");
        }
        degrees = strtod(colon + 1, &end);
        if (end == colon + 1) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Invalid angle degrees");
        }
        /*
         * As CKAngleStringFunc reads it: the turns are added as degrees, so
         * "0:20" is 20 degrees but "1:90" is 91 (CK2 writes 450 as "1:90")
         */
        degrees = (double)turns + degrees;
    } else {
        degrees = strtod(string, &end);
        if (end != degree_sign) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Invalid angle degrees");
        }
        end = (char *)degree_sign + 2;
    }
    while (isspace((unsigned char)*end)) {
        end++;
    }
    if (*end != '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Unexpected text after angle");
    }
    NMO_STORE_SCALAR(float, value, (float)(degrees * (M_PI / 180.0)));
    NMO_RETURN_OK();
}

nmo_status_t nmo_vt_to_string_percentage(
    const void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer, size_t buffer_size, int depth)
{
    (void)type; (void)registry; (void)depth;
    NMO_LOAD_SCALAR(float, f, value);
    snprintf(buffer, buffer_size, "%.6g%%", (double)f * 100.0);
    NMO_RETURN_OK();
}

nmo_status_t nmo_vt_from_string_percentage(
    void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const char *string)
{
    (void)type;
    (void)registry;
    if (!value || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments for percentage from_string");
    }

    size_t len = strlen(string);
    while (len > 0 && isspace((unsigned char)string[len - 1u])) {
        len--;
    }
    if (len > 0 && string[len - 1u] == '%') {
        len--;
        while (len > 0 && isspace((unsigned char)string[len - 1u])) {
            len--;
        }

        char stack_buf[64];
        char *number = stack_buf;
        if (len + 1u > sizeof(stack_buf)) {
            number = (char *)malloc(len + 1u);
            if (!number) {
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "Failed to allocate percentage value");
            }
        }

        memcpy(number, string, len);
        number[len] = '\0';
        float parsed = 0.0f;
        nmo_status_t st = nmo_type_float_from_string(&parsed, number);
        if (number != stack_buf) {
            free(number);
        }
        if (st != NMO_OK) {
            return st;
        }
        NMO_STORE_SCALAR(float, value, parsed / 100.0f);
        NMO_RETURN_OK();
    }

    return nmo_type_float_from_string(value, string);
}

nmo_status_t nmo_vt_to_string_time(
    const void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer, size_t buffer_size, int depth)
{
    (void)type; (void)registry; (void)depth;
    NMO_LOAD_SCALAR(float, f, value);
    snprintf(buffer, buffer_size, "%.1f ms", (double)f);
    NMO_RETURN_OK();
}

nmo_status_t nmo_vt_from_string_time(
    void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const char *string)
{
    (void)type;
    (void)registry;
    if (!value || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments for time from_string");
    }

    float numeric = 0.0f;
    if (nmo_type_float_from_string(&numeric, string) == NMO_OK) {
        NMO_STORE_SCALAR(float, value, numeric);
        NMO_RETURN_OK();
    }

    const char *cursor = string;
    float total_ms = 0.0f;
    bool saw_component = false;
    while (*cursor) {
        while (isspace((unsigned char)*cursor)) {
            cursor++;
        }
        if (*cursor == '\0') {
            break;
        }

        const char *number_start = cursor;
        if (*cursor == '+' || *cursor == '-') {
            cursor++;
        }
        bool saw_digit = false;
        while (isdigit((unsigned char)*cursor)) {
            saw_digit = true;
            cursor++;
        }
        if (*cursor == '.') {
            cursor++;
            while (isdigit((unsigned char)*cursor)) {
                saw_digit = true;
                cursor++;
            }
        }
        if ((*cursor == 'e' || *cursor == 'E') && saw_digit) {
            const char *exponent = cursor;
            cursor++;
            if (*cursor == '+' || *cursor == '-') {
                cursor++;
            }
            bool saw_exponent_digit = false;
            while (isdigit((unsigned char)*cursor)) {
                saw_exponent_digit = true;
                cursor++;
            }
            if (!saw_exponent_digit) {
                cursor = exponent;
            }
        }
        if (!saw_digit) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Invalid time value");
        }

        size_t number_len = (size_t)(cursor - number_start);
        if (number_len >= 64u) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Invalid time value");
        }
        char number[64];
        memcpy(number, number_start, number_len);
        number[number_len] = '\0';

        float amount = 0.0f;
        if (nmo_type_float_from_string(&amount, number) != NMO_OK) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Invalid time value");
        }
        while (isspace((unsigned char)*cursor)) {
            cursor++;
        }

        if (cursor[0] == 'm' && cursor[1] == 's') {
            total_ms += amount;
            cursor += 2;
        } else if (cursor[0] == 'm') {
            total_ms += amount * 60000.0f;
            cursor += 1;
        } else if (cursor[0] == 's') {
            total_ms += amount * 1000.0f;
            cursor += 1;
        } else {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Invalid time unit");
        }
        saw_component = true;
    }

    if (!saw_component) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Invalid time value");
    }
    NMO_STORE_SCALAR(float, value, total_ms);
    NMO_RETURN_OK();
}

nmo_status_t nmo_vt_to_string_classid(
    const void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer, size_t buffer_size, int depth)
{
    (void)type; (void)registry; (void)depth;
    NMO_LOAD_SCALAR(int32_t, cid, value);
    snprintf(buffer, buffer_size, "ClassID(%d)", cid);
    NMO_RETURN_OK();
}

#define NMO_DEFINE_PLACEHOLDER_VTABLE(name, literal, error_message) \
    nmo_status_t nmo_vt_to_string_##name( \
        const void *value, const nmo_type_descriptor_t *type, \
        const nmo_type_registry_t *registry, \
        char *buffer, size_t buffer_size, int depth) \
    { \
        (void)value; \
        (void)type; \
        (void)registry; \
        (void)depth; \
        snprintf(buffer, buffer_size, literal); \
        NMO_RETURN_OK(); \
    } \
    nmo_status_t nmo_vt_from_string_##name( \
        void *value, const nmo_type_descriptor_t *type, \
        const nmo_type_registry_t *registry, const char *string) \
    { \
        (void)value; \
        (void)type; \
        (void)registry; \
        if (string && strcmp(string, literal) == 0) { \
            NMO_RETURN_OK(); \
        } \
        NMO_RETURN_ERROR( \
            NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, error_message); \
    }

NMO_DEFINE_PLACEHOLDER_VTABLE(none, "(none)", "Invalid none placeholder")
NMO_DEFINE_PLACEHOLDER_VTABLE(voidbuf, "<voidbuf>", "Invalid voidbuf placeholder")

nmo_status_t nmo_builtin_create_zero(void *instance, const nmo_type_descriptor_t *type, void *context)
{
    (void)context;
    if (!instance || !type) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid args for create");
    }
    if (type->size > 0) {
        memset(instance, 0, type->size);
    }
    NMO_RETURN_OK();
}

void nmo_builtin_destroy_noop(void *instance, const nmo_type_descriptor_t *type, void *context)
{
    (void)instance;
    (void)type;
    (void)context;
}

nmo_status_t nmo_builtin_copy_memcpy(
    const void *src,
    void *dst,
    const nmo_type_descriptor_t *type,
    nmo_arena_t *arena)
{
    (void)arena;
    if (!src || !dst || !type) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid args for copy");
    }
    if (type->size > 0) {
        memcpy(dst, src, type->size);
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_builtin_copy_string(
    const void *src,
    void *dst,
    const nmo_type_descriptor_t *type,
    nmo_arena_t *arena)
{
    (void)type;
    if (!src || !dst) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid args for string copy");
    }

    NMO_LOAD_SCALAR(const char *, s, src);
    if (!s) {
        NMO_STORE_SCALAR(char *, dst, NULL);
        NMO_RETURN_OK();
    }

    if (!arena) {
        NMO_STORE_SCALAR(char *, dst, (char *)s);
        NMO_RETURN_OK();
    }

    const char *copy = nmo_arena_strdup(arena, s);
    if (!copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to copy string");
    }
    NMO_STORE_SCALAR(const char *, dst, copy);
    NMO_RETURN_OK();
}

static uint32_t nmo_hash_u64_fold(uint64_t v)
{
    uint64_t h = nmo_hash_int64(v);
    return (uint32_t)(h ^ (h >> 32));
}

bool nmo_equals_float_bits(const void *a, const void *b)
{
    uint32_t av = 0;
    uint32_t bv = 0;
    memcpy(&av, a, sizeof(av));
    memcpy(&bv, b, sizeof(bv));
    return av == bv;
}

uint32_t nmo_hash_float_bits(const void *instance)
{
    uint32_t bits = 0;
    memcpy(&bits, instance, sizeof(bits));
    return nmo_hash_int32(bits);
}

bool nmo_equals_double_bits(const void *a, const void *b)
{
    uint64_t av = 0;
    uint64_t bv = 0;
    memcpy(&av, a, sizeof(av));
    memcpy(&bv, b, sizeof(bv));
    return av == bv;
}

uint32_t nmo_hash_double_bits(const void *instance)
{
    uint64_t bits = 0;
    memcpy(&bits, instance, sizeof(bits));
    return nmo_hash_u64_fold(bits);
}

bool nmo_equals_string_value(const void *a, const void *b)
{
    NMO_LOAD_SCALAR(const char *, sa, a);
    NMO_LOAD_SCALAR(const char *, sb, b);
    if (sa == sb) {
        return true;
    }
    if (!sa || !sb) {
        return false;
    }
    return strcmp(sa, sb) == 0;
}

uint32_t nmo_hash_string_value(const void *instance)
{
    NMO_LOAD_SCALAR(const char *, s, instance);
    if (!s) {
        return 0;
    }
    return nmo_murmur3_32(s, strlen(s), 0);
}

#define NMO_DEFINE_EQ_HASH_U32(tag, c_type) \
    bool nmo_vt_equals_##tag(const void *a, const void *b) { \
        NMO_LOAD_SCALAR(c_type, av, a); \
        NMO_LOAD_SCALAR(c_type, bv, b); \
        return av == bv; \
    } \
    uint32_t nmo_vt_hash_##tag(const void *instance) { \
        NMO_LOAD_SCALAR(c_type, value, instance); \
        return (uint32_t)nmo_hash_int32((uint32_t)value); \
    }

#define NMO_DEFINE_EQ_HASH_U64(tag, c_type) \
    bool nmo_vt_equals_##tag(const void *a, const void *b) { \
        NMO_LOAD_SCALAR(c_type, av, a); \
        NMO_LOAD_SCALAR(c_type, bv, b); \
        return av == bv; \
    } \
    uint32_t nmo_vt_hash_##tag(const void *instance) { \
        NMO_LOAD_SCALAR(c_type, value, instance); \
        return nmo_hash_u64_fold((uint64_t)value); \
    }

#define NMO_DEFINE_EQ_HASH_BYTES(tag, c_type) \
    bool nmo_equals_bytes_##tag(const void *a, const void *b) { \
        return memcmp(a, b, sizeof(c_type)) == 0; \
    } \
    uint32_t nmo_hash_bytes_##tag(const void *instance) { \
        return nmo_murmur3_32(instance, sizeof(c_type), 0); \
    }

NMO_DEFINE_EQ_HASH_U32(int32, int32_t)
NMO_DEFINE_EQ_HASH_U32(uint32, uint32_t)
NMO_DEFINE_EQ_HASH_U32(int8, int8_t)
NMO_DEFINE_EQ_HASH_U32(uint8, uint8_t)
NMO_DEFINE_EQ_HASH_U32(int16, int16_t)
NMO_DEFINE_EQ_HASH_U32(uint16, uint16_t)
NMO_DEFINE_EQ_HASH_U64(int64, int64_t)
NMO_DEFINE_EQ_HASH_U64(uint64, uint64_t)

bool nmo_equals_bool32(const void *a, const void *b)
{
    NMO_LOAD_SCALAR(uint32_t, av, a);
    NMO_LOAD_SCALAR(uint32_t, bv, b);
    return (av != 0u) == (bv != 0u);
}

uint32_t nmo_hash_bool32(const void *instance)
{
    NMO_LOAD_SCALAR(uint32_t, value, instance);
    return nmo_hash_int32(value != 0u ? 1u : 0u);
}

bool nmo_equals_pointer(const void *a, const void *b)
{
    NMO_LOAD_SCALAR(const void *, av, a);
    NMO_LOAD_SCALAR(const void *, bv, b);
    return av == bv;
}

uint32_t nmo_hash_pointer(const void *instance)
{
    NMO_LOAD_SCALAR(const void *, pointer, instance);
    uintptr_t v = (uintptr_t)pointer;
    return nmo_hash_u64_fold((uint64_t)v);
}

bool nmo_equals_guid(const void *a, const void *b)
{
    NMO_LOAD_SCALAR(nmo_guid_t, av, a);
    NMO_LOAD_SCALAR(nmo_guid_t, bv, b);
    return nmo_guid_equals(av, bv);
}

uint32_t nmo_hash_guid(const void *instance)
{
    return nmo_murmur3_32(instance, sizeof(nmo_guid_t), 0);
}

bool nmo_equals_object_id(const void *a, const void *b)
{
    NMO_LOAD_SCALAR(nmo_object_id_t, av, a);
    NMO_LOAD_SCALAR(nmo_object_id_t, bv, b);
    return av == bv;
}

uint32_t nmo_hash_object_id(const void *instance)
{
    NMO_LOAD_SCALAR(nmo_object_id_t, value, instance);
    return nmo_hash_int32((uint32_t)value);
}

NMO_DEFINE_EQ_HASH_BYTES(vector2, nmo_vector2_t)
NMO_DEFINE_EQ_HASH_BYTES(vector3, nmo_vector_t)
NMO_DEFINE_EQ_HASH_BYTES(vector4, nmo_vector4_t)
NMO_DEFINE_EQ_HASH_BYTES(quaternion, nmo_quaternion_t)
NMO_DEFINE_EQ_HASH_BYTES(matrix, nmo_matrix_t)
NMO_DEFINE_EQ_HASH_BYTES(color, nmo_color_t)
NMO_DEFINE_EQ_HASH_BYTES(rect, nmo_rect_t)
NMO_DEFINE_EQ_HASH_BYTES(eulerangles, nmo_eulerangles_t)
NMO_DEFINE_EQ_HASH_BYTES(box, nmo_box_t)
