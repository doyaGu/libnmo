/**
 * @file builtin_logic.c
 * @brief Builtin logic and comparison operations implementation
 *
 * Implements logic operations: And, Or, Not, Xor, Equal, NotEqual
 * Implements comparison operations: Less, LessEqual, Greater, GreaterEqual, Min, Max
 */

#include "type/nmo_operations.h"
#include "builtin_operation_table.h"
#include "core/nmo_error.h"
#include "core/nmo_guid.h"
#include "core/nmo_array.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* ============================================================================
 * Boolean Logic Operations
 * ============================================================================ */

nmo_status_t nmo_builtin_bool_and(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;

    const bool a = *(const bool *)p1_data;
    const bool b = *(const bool *)p2_data;
    *(bool *)result_data = a && b;

    NMO_RETURN_OK();
}

nmo_status_t nmo_builtin_bool_or(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;

    const bool a = *(const bool *)p1_data;
    const bool b = *(const bool *)p2_data;
    *(bool *)result_data = a || b;

    NMO_RETURN_OK();
}

nmo_status_t nmo_builtin_bool_not(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_data; (void)p2_type; (void)result_type; (void)user_data;

    *(bool *)result_data = *(const unsigned char *)p1_data == 0;

    NMO_RETURN_OK();
}

nmo_status_t nmo_builtin_bool_xor(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;

    const bool a = *(const bool *)p1_data;
    const bool b = *(const bool *)p2_data;
    *(bool *)result_data = (a && !b) || (!a && b);

    NMO_RETURN_OK();
}

/* ============================================================================
 * Integer Comparison Operations
 * ============================================================================ */

#define DEFINE_SCALAR_CMP(tag, T) \
    static nmo_status_t op_equal_##tag( \
        const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, \
        void *result_data, const nmo_type_descriptor_t *result_type, void *user_data \
    ) { \
        (void)p1_type; (void)p2_type; (void)result_type; (void)user_data; \
        const T a = *(const T *)p1_data; \
        const T b = *(const T *)p2_data; \
        *(bool *)result_data = (a == b); \
        NMO_RETURN_OK(); \
    } \
    static nmo_status_t op_not_equal_##tag( \
        const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, \
        void *result_data, const nmo_type_descriptor_t *result_type, void *user_data \
    ) { \
        (void)p1_type; (void)p2_type; (void)result_type; (void)user_data; \
        const T a = *(const T *)p1_data; \
        const T b = *(const T *)p2_data; \
        *(bool *)result_data = (a != b); \
        NMO_RETURN_OK(); \
    } \
    static nmo_status_t op_less_##tag( \
        const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, \
        void *result_data, const nmo_type_descriptor_t *result_type, void *user_data \
    ) { \
        (void)p1_type; (void)p2_type; (void)result_type; (void)user_data; \
        const T a = *(const T *)p1_data; \
        const T b = *(const T *)p2_data; \
        *(bool *)result_data = (a < b); \
        NMO_RETURN_OK(); \
    } \
    static nmo_status_t op_less_equal_##tag( \
        const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, \
        void *result_data, const nmo_type_descriptor_t *result_type, void *user_data \
    ) { \
        (void)p1_type; (void)p2_type; (void)result_type; (void)user_data; \
        const T a = *(const T *)p1_data; \
        const T b = *(const T *)p2_data; \
        *(bool *)result_data = (a <= b); \
        NMO_RETURN_OK(); \
    } \
    static nmo_status_t op_greater_##tag( \
        const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, \
        void *result_data, const nmo_type_descriptor_t *result_type, void *user_data \
    ) { \
        (void)p1_type; (void)p2_type; (void)result_type; (void)user_data; \
        const T a = *(const T *)p1_data; \
        const T b = *(const T *)p2_data; \
        *(bool *)result_data = (a > b); \
        NMO_RETURN_OK(); \
    } \
    static nmo_status_t op_greater_equal_##tag( \
        const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, \
        void *result_data, const nmo_type_descriptor_t *result_type, void *user_data \
    ) { \
        (void)p1_type; (void)p2_type; (void)result_type; (void)user_data; \
        const T a = *(const T *)p1_data; \
        const T b = *(const T *)p2_data; \
        *(bool *)result_data = (a >= b); \
        NMO_RETURN_OK(); \
    } \
    static nmo_status_t op_min_##tag( \
        const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, \
        void *result_data, const nmo_type_descriptor_t *result_type, void *user_data \
    ) { \
        (void)p1_type; (void)p2_type; (void)result_type; (void)user_data; \
        const T a = *(const T *)p1_data; \
        const T b = *(const T *)p2_data; \
        *(T *)result_data = (a < b) ? a : b; \
        NMO_RETURN_OK(); \
    } \
    static nmo_status_t op_max_##tag( \
        const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, \
        void *result_data, const nmo_type_descriptor_t *result_type, void *user_data \
    ) { \
        (void)p1_type; (void)p2_type; (void)result_type; (void)user_data; \
        const T a = *(const T *)p1_data; \
        const T b = *(const T *)p2_data; \
        *(T *)result_data = (a > b) ? a : b; \
        NMO_RETURN_OK(); \
    }

DEFINE_SCALAR_CMP(int8, int8_t)
DEFINE_SCALAR_CMP(uint8, uint8_t)
DEFINE_SCALAR_CMP(int16, int16_t)
DEFINE_SCALAR_CMP(uint16, uint16_t)
DEFINE_SCALAR_CMP(uint32, uint32_t)
DEFINE_SCALAR_CMP(int64, int64_t)
DEFINE_SCALAR_CMP(uint64, uint64_t)
DEFINE_SCALAR_CMP(double, double)

nmo_status_t nmo_builtin_bool_equal(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type,
    void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;
    const bool a = *(const unsigned char *)p1_data != 0;
    const bool b = *(const unsigned char *)p2_data != 0;
    *(bool *)result_data = (a == b);
    NMO_RETURN_OK();
}

nmo_status_t nmo_builtin_bool_not_equal(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type,
    void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;
    const bool a = *(const unsigned char *)p1_data != 0;
    const bool b = *(const unsigned char *)p2_data != 0;
    *(bool *)result_data = (a != b);
    NMO_RETURN_OK();
}

static nmo_status_t op_equal_guid(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type,
    void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;
    const nmo_guid_t a = *(const nmo_guid_t *)p1_data;
    const nmo_guid_t b = *(const nmo_guid_t *)p2_data;
    *(bool *)result_data = nmo_guid_equals(a, b);
    NMO_RETURN_OK();
}

static nmo_status_t op_not_equal_guid(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type,
    void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;
    const nmo_guid_t a = *(const nmo_guid_t *)p1_data;
    const nmo_guid_t b = *(const nmo_guid_t *)p2_data;
    *(bool *)result_data = !nmo_guid_equals(a, b);
    NMO_RETURN_OK();
}

static nmo_status_t op_equal_pointer(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type,
    void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;
    const void *a = *(void * const *)p1_data;
    const void *b = *(void * const *)p2_data;
    *(bool *)result_data = (a == b);
    NMO_RETURN_OK();
}

static nmo_status_t op_not_equal_pointer(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type,
    void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;
    const void *a = *(void * const *)p1_data;
    const void *b = *(void * const *)p2_data;
    *(bool *)result_data = (a != b);
    NMO_RETURN_OK();
}

static nmo_status_t op_equal_array(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type,
    void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;

    const nmo_array_t *a = (const nmo_array_t *)p1_data;
    const nmo_array_t *b = (const nmo_array_t *)p2_data;

    if (a->element_size != b->element_size || a->count != b->count) {
        *(bool *)result_data = false;
        NMO_RETURN_OK();
    }
    if (a->count == 0) {
        *(bool *)result_data = true;
        NMO_RETURN_OK();
    }
    if (a->data == NULL || b->data == NULL) {
        *(bool *)result_data = false;
        NMO_RETURN_OK();
    }

    size_t byte_len = a->count * a->element_size;
    *(bool *)result_data = (memcmp(a->data, b->data, byte_len) == 0);
    NMO_RETURN_OK();
}

static nmo_status_t op_not_equal_array(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type,
    void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    nmo_status_t s = op_equal_array(p1_data, p1_type, p2_data, p2_type, result_data, result_type, user_data);
    if (s != NMO_OK) {
        return s;
    }
    *(bool *)result_data = !*(bool *)result_data;
    NMO_RETURN_OK();
}

static nmo_status_t op_equal_object_id(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type,
    void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;
    const nmo_object_id_t a = *(const nmo_object_id_t *)p1_data;
    const nmo_object_id_t b = *(const nmo_object_id_t *)p2_data;
    *(bool *)result_data = (a == b);
    NMO_RETURN_OK();
}

static nmo_status_t op_not_equal_object_id(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type,
    void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;
    const nmo_object_id_t a = *(const nmo_object_id_t *)p1_data;
    const nmo_object_id_t b = *(const nmo_object_id_t *)p2_data;
    *(bool *)result_data = (a != b);
    NMO_RETURN_OK();
}

static int compare_string_values(const void *p1_data, const void *p2_data) {
    const char *a = *(const char *const *)p1_data;
    const char *b = *(const char *const *)p2_data;
    return strcmp(a ? a : "", b ? b : "");
}

static nmo_status_t op_equal_string(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type,
    void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;
    *(bool *)result_data = (compare_string_values(p1_data, p2_data) == 0);
    NMO_RETURN_OK();
}

static nmo_status_t op_not_equal_string(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type,
    void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;
    *(bool *)result_data = (compare_string_values(p1_data, p2_data) != 0);
    NMO_RETURN_OK();
}

static nmo_status_t op_less_string(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type,
    void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;
    *(bool *)result_data = (compare_string_values(p1_data, p2_data) < 0);
    NMO_RETURN_OK();
}

static nmo_status_t op_less_equal_string(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type,
    void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;
    *(bool *)result_data = (compare_string_values(p1_data, p2_data) <= 0);
    NMO_RETURN_OK();
}

static nmo_status_t op_greater_string(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type,
    void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;
    *(bool *)result_data = (compare_string_values(p1_data, p2_data) > 0);
    NMO_RETURN_OK();
}

static nmo_status_t op_greater_equal_string(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type,
    void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;
    *(bool *)result_data = (compare_string_values(p1_data, p2_data) >= 0);
    NMO_RETURN_OK();
}

nmo_status_t nmo_builtin_dword_equal(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;

    *(bool *)result_data = memcmp(p1_data, p2_data, sizeof(uint32_t)) == 0;

    NMO_RETURN_OK();
}

nmo_status_t nmo_builtin_dword_not_equal(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;

    *(bool *)result_data = memcmp(p1_data, p2_data, sizeof(uint32_t)) != 0;

    NMO_RETURN_OK();
}

static nmo_status_t op_less_int(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;

    const int32_t a = *(const int32_t *)p1_data;
    const int32_t b = *(const int32_t *)p2_data;
    *(bool *)result_data = (a < b);

    NMO_RETURN_OK();
}

static nmo_status_t op_less_equal_int(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;

    const int32_t a = *(const int32_t *)p1_data;
    const int32_t b = *(const int32_t *)p2_data;
    *(bool *)result_data = (a <= b);

    NMO_RETURN_OK();
}

static nmo_status_t op_greater_int(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;

    const int32_t a = *(const int32_t *)p1_data;
    const int32_t b = *(const int32_t *)p2_data;
    *(bool *)result_data = (a > b);

    NMO_RETURN_OK();
}

static nmo_status_t op_greater_equal_int(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;

    const int32_t a = *(const int32_t *)p1_data;
    const int32_t b = *(const int32_t *)p2_data;
    *(bool *)result_data = (a >= b);

    NMO_RETURN_OK();
}

bool nmo_builtin_is_int_order(nmo_operation_fn fn) {
    return fn == op_less_int || fn == op_less_equal_int || fn == op_greater_int || fn == op_greater_equal_int;
}

static nmo_status_t op_min_int(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;

    const int32_t a = *(const int32_t *)p1_data;
    const int32_t b = *(const int32_t *)p2_data;
    *(int32_t *)result_data = (a < b) ? a : b;

    NMO_RETURN_OK();
}

static nmo_status_t op_max_int(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;

    const int32_t a = *(const int32_t *)p1_data;
    const int32_t b = *(const int32_t *)p2_data;
    *(int32_t *)result_data = (a > b) ? a : b;

    NMO_RETURN_OK();
}

/* ============================================================================
 * Float Comparison Operations
 * ============================================================================ */

static nmo_status_t op_less_float(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;

    const float a = *(const float *)p1_data;
    const float b = *(const float *)p2_data;
    *(bool *)result_data = (a < b);

    NMO_RETURN_OK();
}

static nmo_status_t op_less_equal_float(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;

    const float a = *(const float *)p1_data;
    const float b = *(const float *)p2_data;
    *(bool *)result_data = (a <= b);

    NMO_RETURN_OK();
}

static nmo_status_t op_greater_float(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;

    const float a = *(const float *)p1_data;
    const float b = *(const float *)p2_data;
    *(bool *)result_data = (a > b);

    NMO_RETURN_OK();
}

static nmo_status_t op_greater_equal_float(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;

    const float a = *(const float *)p1_data;
    const float b = *(const float *)p2_data;
    *(bool *)result_data = (a >= b);

    NMO_RETURN_OK();
}

bool nmo_builtin_is_float_order(nmo_operation_fn fn) {
    return fn == op_less_float || fn == op_less_equal_float || fn == op_greater_float || fn == op_greater_equal_float;
}

static nmo_status_t op_min_float(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;

    const float a = *(const float *)p1_data;
    const float b = *(const float *)p2_data;
    memmove(result_data, a < b ? p1_data : p2_data, sizeof(float));

    NMO_RETURN_OK();
}

static nmo_status_t op_max_float(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_type; (void)result_type; (void)user_data;

    const float a = *(const float *)p1_data;
    const float b = *(const float *)p2_data;
    memmove(result_data, a > b ? p1_data : p2_data, sizeof(float));

    NMO_RETURN_OK();
}

bool nmo_builtin_is_scalar_extremum(nmo_operation_fn fn, bool *floating) {
    *floating = fn == op_min_float || fn == op_max_float;
    return *floating || fn == op_min_int || fn == op_max_int;
}

nmo_guid_t nmo_builtin_scalar_order_kind(nmo_operation_fn fn, bool *floating) {
    *floating = nmo_builtin_is_float_order(fn) || fn == op_min_float || fn == op_max_float;
    if (fn == op_min_int || fn == op_min_float) return NMO_OP_GUID_MIN;
    if (fn == op_max_int || fn == op_max_float) return NMO_OP_GUID_MAX;
    if (fn == op_less_int || fn == op_less_float) return NMO_OP_GUID_LESS;
    if (fn == op_less_equal_int || fn == op_less_equal_float) return NMO_OP_GUID_LESS_EQ;
    if (fn == op_greater_int || fn == op_greater_float) return NMO_OP_GUID_GREATER;
    if (fn == op_greater_equal_int || fn == op_greater_equal_float) return NMO_OP_GUID_GREATER_EQ;
    return NMO_GUID_NULL;
}

/* ============================================================================
 * Registration Functions
 * ============================================================================ */

nmo_status_t nmo_register_logic_operations(
    nmo_operation_registry_t *operation_registry,
    const nmo_type_registry_t *type_registry
) {
    if (!operation_registry || !type_registry) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                "NULL operation_registry or type_registry");
    }

    nmo_operation_desc_t operations[] = {
        {
            .operation_guid = NMO_OP_GUID_AND,
            .name = "And",
            .description = "Logical AND: a && b",
            .p1_type_guid = CKPGUID_BOOL,
            .p2_type_guid = CKPGUID_BOOL,
            .result_type_guid = CKPGUID_BOOL,
            .function = nmo_builtin_bool_and,
            .priority = 100,
            .user_data = NULL
        },
        {
            .operation_guid = NMO_OP_GUID_OR,
            .name = "Or",
            .description = "Logical OR: a || b",
            .p1_type_guid = CKPGUID_BOOL,
            .p2_type_guid = CKPGUID_BOOL,
            .result_type_guid = CKPGUID_BOOL,
            .function = nmo_builtin_bool_or,
            .priority = 100,
            .user_data = NULL
        },
        {
            .operation_guid = NMO_OP_GUID_NOT,
            .name = "Not",
            .description = "Logical NOT: !a",
            .p1_type_guid = CKPGUID_BOOL,
            .p2_type_guid = {0, 0}, /* Unary operation */
            .result_type_guid = CKPGUID_BOOL,
            .flags = NMO_OP_UNARY,
            .function = nmo_builtin_bool_not,
            .priority = 100,
            .user_data = NULL
        },
        {
            .operation_guid = NMO_OP_GUID_XOR,
            .name = "Xor",
            .description = "Logical XOR: a ^ b",
            .p1_type_guid = CKPGUID_BOOL,
            .p2_type_guid = CKPGUID_BOOL,
            .result_type_guid = CKPGUID_BOOL,
            .function = nmo_builtin_bool_xor,
            .priority = 100,
            .user_data = NULL
        }
    };

    const size_t count = sizeof(operations) / sizeof(operations[0]);
    return nmo_operation_registry_register_bulk(operation_registry, operations, (uint32_t)count, type_registry, NULL);
}

nmo_status_t nmo_register_comparison_operations(
    nmo_operation_registry_t *operation_registry,
    const nmo_type_registry_t *type_registry
) {
    if (!operation_registry || !type_registry) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                "NULL operation_registry or type_registry");
    }

    const nmo_operation_desc_t operations[] = {
        /* BOOL equality */
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_EQUAL, "Equal", "Bool equality: a == b", CKPGUID_BOOL, 100, nmo_builtin_bool_equal),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_NOT_EQUAL, "NotEqual", "Bool inequality: a != b", CKPGUID_BOOL, 100, nmo_builtin_bool_not_equal),

        /* ARRAY equality (bytewise; no allocation) */
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_EQUAL, "Equal", "Array equality: a == b", CKPGUID_ARRAY, 100, op_equal_array),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_NOT_EQUAL, "NotEqual", "Array inequality: a != b", CKPGUID_ARRAY, 100, op_not_equal_array),

        /* Signed/unsigned integers + float (existing) */
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_EQUAL, "Equal", "INT8 equality: a == b", CKPGUID_INT8, 100, op_equal_int8),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_NOT_EQUAL, "NotEqual", "INT8 inequality: a != b", CKPGUID_INT8, 100, op_not_equal_int8),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS, "Less", "INT8 less than: a < b", CKPGUID_INT8, 100, op_less_int8),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS_EQ, "LessEqual", "INT8 less or equal: a <= b", CKPGUID_INT8, 100, op_less_equal_int8),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER, "Greater", "INT8 greater than: a > b", CKPGUID_INT8, 100, op_greater_int8),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER_EQ, "GreaterEqual", "INT8 greater or equal: a >= b", CKPGUID_INT8, 100, op_greater_equal_int8),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MIN, "Min", "INT8 minimum: min(a, b)", CKPGUID_INT8, 100, op_min_int8),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MAX, "Max", "INT8 maximum: max(a, b)", CKPGUID_INT8, 100, op_max_int8),

        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_EQUAL, "Equal", "UINT8 equality: a == b", CKPGUID_UINT8, 100, op_equal_uint8),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_NOT_EQUAL, "NotEqual", "UINT8 inequality: a != b", CKPGUID_UINT8, 100, op_not_equal_uint8),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS, "Less", "UINT8 less than: a < b", CKPGUID_UINT8, 100, op_less_uint8),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS_EQ, "LessEqual", "UINT8 less or equal: a <= b", CKPGUID_UINT8, 100, op_less_equal_uint8),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER, "Greater", "UINT8 greater than: a > b", CKPGUID_UINT8, 100, op_greater_uint8),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER_EQ, "GreaterEqual", "UINT8 greater or equal: a >= b", CKPGUID_UINT8, 100, op_greater_equal_uint8),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MIN, "Min", "UINT8 minimum: min(a, b)", CKPGUID_UINT8, 100, op_min_uint8),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MAX, "Max", "UINT8 maximum: max(a, b)", CKPGUID_UINT8, 100, op_max_uint8),

        /* INT16/UINT16 */
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_EQUAL, "Equal", "INT16 equality: a == b", CKPGUID_INT16, 100, op_equal_int16),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_NOT_EQUAL, "NotEqual", "INT16 inequality: a != b", CKPGUID_INT16, 100, op_not_equal_int16),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS, "Less", "INT16 less than: a < b", CKPGUID_INT16, 100, op_less_int16),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS_EQ, "LessEqual", "INT16 less or equal: a <= b", CKPGUID_INT16, 100, op_less_equal_int16),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER, "Greater", "INT16 greater than: a > b", CKPGUID_INT16, 100, op_greater_int16),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER_EQ, "GreaterEqual", "INT16 greater or equal: a >= b", CKPGUID_INT16, 100, op_greater_equal_int16),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MIN, "Min", "INT16 minimum: min(a, b)", CKPGUID_INT16, 100, op_min_int16),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MAX, "Max", "INT16 maximum: max(a, b)", CKPGUID_INT16, 100, op_max_int16),

        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_EQUAL, "Equal", "UINT16 equality: a == b", CKPGUID_UINT16, 100, op_equal_uint16),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_NOT_EQUAL, "NotEqual", "UINT16 inequality: a != b", CKPGUID_UINT16, 100, op_not_equal_uint16),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS, "Less", "UINT16 less than: a < b", CKPGUID_UINT16, 100, op_less_uint16),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS_EQ, "LessEqual", "UINT16 less or equal: a <= b", CKPGUID_UINT16, 100, op_less_equal_uint16),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER, "Greater", "UINT16 greater than: a > b", CKPGUID_UINT16, 100, op_greater_uint16),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER_EQ, "GreaterEqual", "UINT16 greater or equal: a >= b", CKPGUID_UINT16, 100, op_greater_equal_uint16),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MIN, "Min", "UINT16 minimum: min(a, b)", CKPGUID_UINT16, 100, op_min_uint16),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MAX, "Max", "UINT16 maximum: max(a, b)", CKPGUID_UINT16, 100, op_max_uint16),

        /* INT32/FLOAT comparisons (existing functions) */
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_EQUAL, "Equal", "Integer equality: a == b", CKPGUID_INT, 100, nmo_builtin_dword_equal),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_NOT_EQUAL, "NotEqual", "Integer inequality: a != b", CKPGUID_INT, 100, nmo_builtin_dword_not_equal),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS, "Less", "Integer less than: a < b", CKPGUID_INT, 100, op_less_int),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS_EQ, "LessEqual", "Integer less or equal: a <= b", CKPGUID_INT, 100, op_less_equal_int),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER, "Greater", "Integer greater than: a > b", CKPGUID_INT, 100, op_greater_int),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER_EQ, "GreaterEqual", "Integer greater or equal: a >= b", CKPGUID_INT, 100, op_greater_equal_int),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MIN, "Min", "Integer minimum: min(a, b)", CKPGUID_INT, 100, op_min_int),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MAX, "Max", "Integer maximum: max(a, b)", CKPGUID_INT, 100, op_max_int),

        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_EQUAL, "Equal", "Equal float bit patterns", CKPGUID_FLOAT, 100, nmo_builtin_dword_equal),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_NOT_EQUAL, "NotEqual", "Unequal float bit patterns", CKPGUID_FLOAT, 100, nmo_builtin_dword_not_equal),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS, "Less", "Float less than: a < b", CKPGUID_FLOAT, 100, op_less_float),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS_EQ, "LessEqual", "Float less or equal: a <= b", CKPGUID_FLOAT, 100, op_less_equal_float),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER, "Greater", "Float greater than: a > b", CKPGUID_FLOAT, 100, op_greater_float),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER_EQ, "GreaterEqual", "Float greater or equal: a >= b", CKPGUID_FLOAT, 100, op_greater_equal_float),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MIN, "Min", "Float minimum: min(a, b)", CKPGUID_FLOAT, 100, op_min_float),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MAX, "Max", "Float maximum: max(a, b)", CKPGUID_FLOAT, 100, op_max_float),

        /* Derived float types: ANGLE/PERCENTAGE keep their result type (priority > base) */
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MIN, "Min", "Angle minimum: min(a, b)", CKPGUID_ANGLE, 110, op_min_float),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MAX, "Max", "Angle maximum: max(a, b)", CKPGUID_ANGLE, 110, op_max_float),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MIN, "Min", "Percentage minimum: min(a, b)", CKPGUID_PERCENTAGE, 110, op_min_float),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MAX, "Max", "Percentage maximum: max(a, b)", CKPGUID_PERCENTAGE, 110, op_max_float),

        /* UINT32 */
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_EQUAL, "Equal", "UINT32 equality: a == b", CKPGUID_UINT32, 100, op_equal_uint32),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_NOT_EQUAL, "NotEqual", "UINT32 inequality: a != b", CKPGUID_UINT32, 100, op_not_equal_uint32),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS, "Less", "UINT32 less than: a < b", CKPGUID_UINT32, 100, op_less_uint32),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS_EQ, "LessEqual", "UINT32 less or equal: a <= b", CKPGUID_UINT32, 100, op_less_equal_uint32),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER, "Greater", "UINT32 greater than: a > b", CKPGUID_UINT32, 100, op_greater_uint32),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER_EQ, "GreaterEqual", "UINT32 greater or equal: a >= b", CKPGUID_UINT32, 100, op_greater_equal_uint32),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MIN, "Min", "UINT32 minimum: min(a, b)", CKPGUID_UINT32, 100, op_min_uint32),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MAX, "Max", "UINT32 maximum: max(a, b)", CKPGUID_UINT32, 100, op_max_uint32),

        /* INT64/UINT64 */
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_EQUAL, "Equal", "INT64 equality: a == b", CKPGUID_INT64, 100, op_equal_int64),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_NOT_EQUAL, "NotEqual", "INT64 inequality: a != b", CKPGUID_INT64, 100, op_not_equal_int64),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS, "Less", "INT64 less than: a < b", CKPGUID_INT64, 100, op_less_int64),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS_EQ, "LessEqual", "INT64 less or equal: a <= b", CKPGUID_INT64, 100, op_less_equal_int64),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER, "Greater", "INT64 greater than: a > b", CKPGUID_INT64, 100, op_greater_int64),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER_EQ, "GreaterEqual", "INT64 greater or equal: a >= b", CKPGUID_INT64, 100, op_greater_equal_int64),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MIN, "Min", "INT64 minimum: min(a, b)", CKPGUID_INT64, 100, op_min_int64),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MAX, "Max", "INT64 maximum: max(a, b)", CKPGUID_INT64, 100, op_max_int64),

        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_EQUAL, "Equal", "UINT64 equality: a == b", CKPGUID_UINT64, 100, op_equal_uint64),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_NOT_EQUAL, "NotEqual", "UINT64 inequality: a != b", CKPGUID_UINT64, 100, op_not_equal_uint64),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS, "Less", "UINT64 less than: a < b", CKPGUID_UINT64, 100, op_less_uint64),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS_EQ, "LessEqual", "UINT64 less or equal: a <= b", CKPGUID_UINT64, 100, op_less_equal_uint64),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER, "Greater", "UINT64 greater than: a > b", CKPGUID_UINT64, 100, op_greater_uint64),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER_EQ, "GreaterEqual", "UINT64 greater or equal: a >= b", CKPGUID_UINT64, 100, op_greater_equal_uint64),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MIN, "Min", "UINT64 minimum: min(a, b)", CKPGUID_UINT64, 100, op_min_uint64),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MAX, "Max", "UINT64 maximum: max(a, b)", CKPGUID_UINT64, 100, op_max_uint64),

        /* DOUBLE */
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_EQUAL, "Equal", "Double equality: a == b", CKPGUID_DOUBLE, 100, op_equal_double),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_NOT_EQUAL, "NotEqual", "Double inequality: a != b", CKPGUID_DOUBLE, 100, op_not_equal_double),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS, "Less", "Double less than: a < b", CKPGUID_DOUBLE, 100, op_less_double),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS_EQ, "LessEqual", "Double less or equal: a <= b", CKPGUID_DOUBLE, 100, op_less_equal_double),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER, "Greater", "Double greater than: a > b", CKPGUID_DOUBLE, 100, op_greater_double),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER_EQ, "GreaterEqual", "Double greater or equal: a >= b", CKPGUID_DOUBLE, 100, op_greater_equal_double),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MIN, "Min", "Double minimum: min(a, b)", CKPGUID_DOUBLE, 100, op_min_double),
        NMO_OP_ROW_BINARY(NMO_OP_GUID_MAX, "Max", "Double maximum: max(a, b)", CKPGUID_DOUBLE, 100, op_max_double),

        /* STRING lexicographic comparisons (bool result only) */
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_EQUAL, "Equal", "String equality: a == b", CKPGUID_STRING, 100, op_equal_string),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_NOT_EQUAL, "NotEqual", "String inequality: a != b", CKPGUID_STRING, 100, op_not_equal_string),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS, "Less", "String less than: a < b", CKPGUID_STRING, 100, op_less_string),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_LESS_EQ, "LessEqual", "String less or equal: a <= b", CKPGUID_STRING, 100, op_less_equal_string),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER, "Greater", "String greater than: a > b", CKPGUID_STRING, 100, op_greater_string),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_GREATER_EQ, "GreaterEqual", "String greater or equal: a >= b", CKPGUID_STRING, 100, op_greater_equal_string),

        /* GUID/POINTER/OBJECT_ID equality */
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_EQUAL, "Equal", "GUID equality: a == b", CKPGUID_GUID, 100, op_equal_guid),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_NOT_EQUAL, "NotEqual", "GUID inequality: a != b", CKPGUID_GUID, 100, op_not_equal_guid),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_EQUAL, "Equal", "Pointer equality: a == b", CKPGUID_POINTER, 100, op_equal_pointer),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_NOT_EQUAL, "NotEqual", "Pointer inequality: a != b", CKPGUID_POINTER, 100, op_not_equal_pointer),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_EQUAL, "Equal", "ObjectID equality: a == b", CKPGUID_ID, 100, op_equal_object_id),
        NMO_OP_ROW_PREDICATE(NMO_OP_GUID_NOT_EQUAL, "NotEqual", "ObjectID inequality: a != b", CKPGUID_ID, 100, op_not_equal_object_id),
    };

    return nmo_register_operation_table(operation_registry, operations,
                                        sizeof(operations) / sizeof(operations[0]),
                                        type_registry);
}

/* This signature describes a pull protocol; eager callers cannot run it. */
static nmo_status_t lazy_only(const void *a, const nmo_type_descriptor_t *a_type,
                              const void *b, const nmo_type_descriptor_t *b_type,
                              void *out, const nmo_type_descriptor_t *out_type, void *user)
{
    (void)a; (void)a_type; (void)b; (void)b_type; (void)out; (void)out_type; (void)user;
    return NMO_ERR_NOT_SUPPORTED;
}

nmo_status_t nmo_register_lazy_selection_operations(nmo_operation_registry_t *operations,
                                                    const nmo_type_registry_t *types)
{
    const nmo_guid_t scalars[] = {CKPGUID_INT, CKPGUID_BOOL};
    for (size_t i = 0; i < sizeof(scalars) / sizeof(*scalars); i++) {
        const nmo_guid_t type = scalars[i];
        const nmo_operation_desc_t functions[] = {
            NMO_OP_ROW_BINARY(NMO_OP_GUID_LAZY_CHOICES, "Lazy Choices", "Two deferred scalar operands",
                              type, 100, lazy_only),
            {.operation_guid = NMO_OP_GUID_LAZY_SELECT, .p1_type_guid = CKPGUID_BOOL,
             .p2_type_guid = type, .result_type_guid = type, .function = lazy_only,
             .flags = NMO_OP_BINARY, .priority = 100, .name = "Lazy Select"},
        };
        nmo_status_t status = nmo_register_operation_table(operations, functions, 2, types);
        if (status != NMO_OK)
            return status;
    }
    return NMO_OK;
}
