/**
 * @file builtin_trigonometry.c
 * @brief Builtin trigonometry operations implementation
 *
 * Implements trigonometry operations: Sin, Cos, Tan, Asin, Acos, Atan
 * Supports FLOAT type only.
 */

#include "type/nmo_operations.h"
#include "core/nmo_error.h"
#include "builtin_operation_table.h"
#include "parameter_math.h"
#include <math.h>
#include <string.h>

/* ============================================================================
 * Float Trigonometry Operations
 * ============================================================================ */

static nmo_status_t op_sin_float(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_data; (void)p2_type; (void)result_type; (void)user_data;

    const float a = *(const float *)p1_data;
    *(float *)result_data = sinf(a);

    NMO_RETURN_OK();
}

static nmo_status_t op_cos_float(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_data; (void)p2_type; (void)result_type; (void)user_data;

    const float a = *(const float *)p1_data;
    *(float *)result_data = cosf(a);

    NMO_RETURN_OK();
}

static nmo_status_t op_tan_float(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_data; (void)p2_type; (void)result_type; (void)user_data;

    const float a = *(const float *)p1_data;
    *(float *)result_data = tanf(a);

    NMO_RETURN_OK();
}

static nmo_status_t op_asin_float(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_data; (void)p2_type; (void)result_type; (void)user_data;

    const float a = *(const float *)p1_data;

    if (a < -1.0f || a > 1.0f) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                "asin domain error: input must be in [-1, 1]");
    }

    *(float *)result_data = asinf(a);
    NMO_RETURN_OK();
}

static nmo_status_t op_acos_float(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_data; (void)p2_type; (void)result_type; (void)user_data;

    const float a = *(const float *)p1_data;

    if (a < -1.0f || a > 1.0f) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                "acos domain error: input must be in [-1, 1]");
    }

    *(float *)result_data = acosf(a);
    NMO_RETURN_OK();
}

/* The registry also serves direct libm calls. Only bound Behavior callbacks
 * use the selected parameter math implementation. */
#define DEFINE_BOUND_TRIG(name, op) \
    static nmo_status_t name(const void *input, const nmo_type_descriptor_t *t1, \
                             const void *unused, const nmo_type_descriptor_t *t2, \
                             void *output, const nmo_type_descriptor_t *out_type, void *user_data) \
    { \
        (void)t1; (void)unused; (void)t2; (void)out_type; (void)user_data; \
        float value; \
        memcpy(&value, input, sizeof(value)); \
        value = op(value); \
        memcpy(output, &value, sizeof(value)); \
        NMO_RETURN_OK(); \
    }

DEFINE_BOUND_TRIG(bound_sin_float, nmo_param_sin)
DEFINE_BOUND_TRIG(bound_cos_float, nmo_param_cos)
DEFINE_BOUND_TRIG(bound_tan_float, nmo_param_tan)
DEFINE_BOUND_TRIG(bound_asin_float, nmo_param_asin)
DEFINE_BOUND_TRIG(bound_acos_float, nmo_param_acos)
#undef DEFINE_BOUND_TRIG

nmo_operation_fn nmo_bound_trigonometry(nmo_operation_fn fn)
{
    if (fn == op_sin_float) return bound_sin_float;
    if (fn == op_cos_float) return bound_cos_float;
    if (fn == op_tan_float) return bound_tan_float;
    if (fn == op_acos_float) return bound_acos_float;
    return fn == op_asin_float ? bound_asin_float : fn;
}

static nmo_status_t op_atan_float(
    const void *p1_data, const nmo_type_descriptor_t *p1_type, const void *p2_data, const nmo_type_descriptor_t *p2_type, void *result_data, const nmo_type_descriptor_t *result_type, void *user_data
) {
    (void)p1_type; (void)p2_data; (void)p2_type; (void)result_type; (void)user_data;

    const float a = *(const float *)p1_data;
    *(float *)result_data = atanf(a);

    NMO_RETURN_OK();
}

/* ============================================================================
 * Registration
 * ============================================================================ */

nmo_status_t nmo_register_trigonometry_operations(
    nmo_operation_registry_t *operation_registry,
    const nmo_type_registry_t *type_registry
) {
    if (!operation_registry || !type_registry) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                "NULL operation_registry or type_registry");
    }

    nmo_operation_desc_t operations[] = {
        {
            .operation_guid = NMO_OP_GUID_SIN,
            .name = "Sin",
            .description = "Sine function: sin(a)",
            .p1_type_guid = CKPGUID_FLOAT,
            .p2_type_guid = {0, 0}, /* Unary operation */
            .result_type_guid = CKPGUID_FLOAT,
            .flags = NMO_OP_UNARY,
            .function = op_sin_float,
            .priority = 100,
            .user_data = NULL
        },
        {
            .operation_guid = NMO_OP_GUID_COS,
            .name = "Cos",
            .description = "Cosine function: cos(a)",
            .p1_type_guid = CKPGUID_FLOAT,
            .p2_type_guid = {0, 0}, /* Unary operation */
            .result_type_guid = CKPGUID_FLOAT,
            .flags = NMO_OP_UNARY,
            .function = op_cos_float,
            .priority = 100,
            .user_data = NULL
        },
        {
            .operation_guid = NMO_OP_GUID_TAN,
            .name = "Tan",
            .description = "Tangent function: tan(a)",
            .p1_type_guid = CKPGUID_FLOAT,
            .p2_type_guid = {0, 0}, /* Unary operation */
            .result_type_guid = CKPGUID_FLOAT,
            .flags = NMO_OP_UNARY,
            .function = op_tan_float,
            .priority = 100,
            .user_data = NULL
        },
        {
            .operation_guid = NMO_OP_GUID_ASIN,
            .name = "Asin",
            .description = "Arcsine function: asin(a)",
            .p1_type_guid = CKPGUID_FLOAT,
            .p2_type_guid = {0, 0}, /* Unary operation */
            .result_type_guid = CKPGUID_FLOAT,
            .flags = NMO_OP_UNARY,
            .function = op_asin_float,
            .priority = 100,
            .user_data = NULL
        },
        {
            .operation_guid = NMO_OP_GUID_ACOS,
            .name = "Acos",
            .description = "Arccosine function: acos(a)",
            .p1_type_guid = CKPGUID_FLOAT,
            .p2_type_guid = {0, 0}, /* Unary operation */
            .result_type_guid = CKPGUID_FLOAT,
            .flags = NMO_OP_UNARY,
            .function = op_acos_float,
            .priority = 100,
            .user_data = NULL
        },
        {
            .operation_guid = NMO_OP_GUID_ATAN,
            .name = "Atan",
            .description = "Arctangent function: atan(a)",
            .p1_type_guid = CKPGUID_FLOAT,
            .p2_type_guid = {0, 0}, /* Unary operation */
            .result_type_guid = CKPGUID_FLOAT,
            .flags = NMO_OP_UNARY,
            .function = op_atan_float,
            .priority = 100,
            .user_data = NULL
        }
    };

    const size_t count = sizeof(operations) / sizeof(operations[0]);
    return nmo_operation_registry_register_bulk(operation_registry, operations, (uint32_t)count, type_registry, NULL);
}
