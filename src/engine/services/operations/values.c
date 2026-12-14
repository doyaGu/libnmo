/**
 * @file values.c
 * @brief The Parameter Operations plugin's functions on values that the
 *        operation registry has no function for: the mixed Float and Integer
 *        ones (CKFloatAddFloatInt, CKIntMaxIntFloat, CKBoolInfFloatInt...),
 *        Integer bit operations, Bool Not, the vector, 2D vector, matrix,
 *        quaternion, Euler angle, color, box and rectangle ones, the generic
 *        equality tests and the object array set operations, as
 *        ParameterOperations.dll computes them.
 *
 * An operand without a source reads zeros (the plugin's static defaults),
 * and a division by zero divides by one after saying so on the console
 * (HandleDivByZeroFloat, HandleDivByZeroInt). query.c looks
 * these up after its own table (eng_operation_builtin_values()).
 */

#include "operations_internal.h"
#include "type/nmo_builtin_operations.h"
#include "type/nmo_scalar_words.h"
#include "type/nmo_parameter_math.h"

#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#define VO_ADDITION NMO_GUID_INIT(0x33cc6b49, 0x3589282b)
#define VO_SUBTRACTION NMO_GUID_INIT(0x67641171, 0x6499077a)
#define VO_MULTIPLICATION NMO_GUID_INIT(0x38996b85, 0x334e35c2)
#define VO_DIVISION NMO_GUID_INIT(0x748c3502, 0x0fea0cf1)
#define VO_MAX NMO_GUID_INIT(0x7c2e01a8, 0x6e702206)
#define VO_MIN NMO_GUID_INIT(0x6ea214cb, 0x43be6b56)
#define VO_ARC_TANGENT_2 NMO_GUID_INIT(0x30547441, 0x611f682c)
#define VO_AND NMO_GUID_INIT(0x4a450980, 0x6b230426)
#define VO_OR NMO_GUID_INIT(0x26d81cc1, 0x340273b0)
#define VO_XOR NMO_GUID_INIT(0x014405eb, 0x2e087eec)
#define VO_OPPOSITE NMO_GUID_INIT(0x599c2cb6, 0x3e7d4de8)
#define VO_EQUAL NMO_GUID_INIT(0x6c62476b, 0x7a922973)
#define VO_NOT_EQUAL NMO_GUID_INIT(0xcf50abbb, 0x0b50a0c8)
#define VO_INFERIOR NMO_GUID_INIT(0x74a36ef4, 0x61262b24)
#define VO_INFERIOR_OR_EQUAL NMO_GUID_INIT(0x287f6201, 0x7fc624ca)
#define VO_SUPERIOR NMO_GUID_INIT(0x05b92e50, 0x5fc91d82)
#define VO_SUPERIOR_OR_EQUAL NMO_GUID_INIT(0x16581103, 0x0a1977bb)
#define VO_GET_DISTANCE NMO_GUID_INIT(0x265c7d00, 0x5c8f1702)
#define VO_GET_X NMO_GUID_INIT(0x12926657, 0x6228322e)
#define VO_GET_Y NMO_GUID_INIT(0x389f72bd, 0x7aef3482)
#define VO_GET_Z NMO_GUID_INIT(0x093d5158, 0x53ef47a0)
#define VO_GET_POSITION NMO_GUID_INIT(0x4bc87aea, 0x6b5b643e)
#define VO_GET_SCALE NMO_GUID_INIT(0x25991e7e, 0x32cc55e7)
#define VO_GET_COUNT NMO_GUID_INIT(0x44df6f61, 0x5f8f55c8)
#define VO_GET_LENGTH NMO_GUID_INIT(0x556a69af, 0x076e3f09)
#define VO_GET_CURVE_POSITION NMO_GUID_INIT(0x61323b67, 0x3a282f1c)
#define VO_CONVERT NMO_GUID_INIT(0x428009b4, 0x1caa5c78)
#define VO_NONE {0, 0}

/* ---- Operands and results ---- */

/* The operand's first `count` dwords, zeros past its data or without it */
static void read_dwords(const nmo_engine_t *engine, const eng_param_t *param, void *out, size_t count)
{
    memset(out, 0, count * 4u);
    if (param != NULL && eng_param_value(engine, param)->data != NULL) {
        memcpy(out, eng_param_value(engine, param)->data, eng_param_value(engine, param)->size < count * 4u ? eng_param_value(engine, param)->size : count * 4u);
    }
}

static float read_float(const nmo_engine_t *engine, const eng_param_t *param)
{
    float value;
    read_dwords(engine, param, &value, 1);
    return value;
}

static int32_t read_int(const nmo_engine_t *engine, const eng_param_t *param)
{
    int32_t value;
    read_dwords(engine, param, &value, 1);
    return value;
}

static nmo_status_t write_dword(nmo_engine_t *engine, eng_param_t *out, int32_t value)
{
    return eng_param_write(engine, out, &value, sizeof(value));
}

static nmo_status_t write_float(nmo_engine_t *engine, eng_param_t *out, float value)
{
    return eng_param_write(engine, out, &value, sizeof(value));
}

static nmo_status_t write_floats(nmo_engine_t *engine, eng_param_t *out, const float *values,
                                 size_t count)
{
    return eng_param_write(engine, out, values, count * sizeof(float));
}

/* HandleDivByZeroFloat/Int: a zero divisor becomes one, said on the console */
static void divide_by_zero(nmo_engine_t *engine, float *divisor)
{
    if (*divisor == 0.0f) {
        *divisor = 1.0f;
        eng_console(engine, "ParamerOperation 'Divide' : Divide by zero! in []\n", false);
    }
}

static void divide_by_zero_int(nmo_engine_t *engine, int32_t *divisor)
{
    if (*divisor == 0) {
        *divisor = 1;
        eng_console(engine, "ParamerOperation 'Divide' : Divide by zero! in []\n", false);
    }
}

static void read_matrix(const nmo_engine_t *engine, const eng_param_t *param, eng_matrix_t *m)
{
    read_dwords(engine, param, m->m, 16);
}

static nmo_status_t write_matrix(nmo_engine_t *engine, eng_param_t *out, const eng_matrix_t *m)
{
    return write_floats(engine, out, &m->m[0][0], 16);
}

/* ---- Float and Integer ---- */

static nmo_status_t op_atan2(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    const float x = read_float(e, b);
    const float y = read_float(e, a);
    return write_float(e, o, nmo_param_atan2(y, x));
}

static nmo_status_t op_f_add_fi(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_float(e, o, nmo_param_mixed_difference(read_float(e, a), -(double)read_int(e, b)));
}

static nmo_status_t op_f_sub_fi(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_float(e, o, nmo_param_mixed_difference(read_float(e, a), read_int(e, b)));
}

static nmo_status_t op_f_sub_if(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_float(e, o, nmo_param_mixed_difference(read_int(e, a), read_float(e, b)));
}

static nmo_status_t op_f_mul_fi(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_float(e, o, nmo_param_mixed_product(read_int(e, b), read_float(e, a)));
}

static nmo_status_t op_f_div_fi(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    int32_t divisor = read_int(e, b);
    divide_by_zero_int(e, &divisor);
    return write_float(e, o, nmo_param_mixed_quotient(read_float(e, a), divisor));
}

static nmo_status_t op_f_div_if(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    float divisor = read_float(e, b);
    divide_by_zero(e, &divisor);
    return write_float(e, o, nmo_param_mixed_quotient(read_int(e, a), divisor));
}

/* In a ParameterOperation each native GetReadDataPtr(TRUE) resolves its pin
 * again. The Op BB supplies values that its caller has already updated. */
static eng_param_t *extremum_source(nmo_engine_t *engine, eng_param_t *operand, bool active)
{
    if (!active) return operand;
    eng_param_t *src = eng_param_real_source(engine, operand);
    eng_param_update(engine, src);
    return src;
}

nmo_status_t eng_mixed_extremum(nmo_engine_t *engine, eng_param_t *first, eng_param_t *second,
                                eng_param_t *out, bool float_result, bool minimum, bool active)
{
    eng_param_t *a = extremum_source(engine, first, active);
    if (engine->failed) return NMO_ERR_VALIDATION_FAILED;
    const double lhs = float_result ? (double)read_float(engine, a) : (double)read_int(engine, a);
    eng_param_t *b = extremum_source(engine, second, active);
    if (engine->failed) return NMO_ERR_VALIDATION_FAILED;
    const double rhs = float_result ? (double)read_int(engine, b) : (double)read_float(engine, b);
    const bool take_first = minimum ? lhs < rhs : lhs > rhs;
    eng_param_t *winner = extremum_source(engine, take_first ? first : second, active);
    if (engine->failed) return NMO_ERR_VALIDATION_FAILED;
    uint32_t word;
    if (take_first == float_result) {
        read_dwords(engine, winner, &word, 1);
    } else {
        const float rounded = (float)read_int(engine, winner);
        memcpy(&word, &rounded, sizeof(word));
    }
    if (!float_result) {
        float value;
        memcpy(&value, &word, sizeof(value));
        word = trunc_low_word(value);
    }
    return active ? eng_publish_word(engine, out, word) : eng_param_write(engine, out, &word, sizeof(word));
}

static nmo_status_t op_f_max_fi(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return eng_mixed_extremum(e, a, b, o, true, false, false);
}

static nmo_status_t op_f_min_fi(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return eng_mixed_extremum(e, a, b, o, true, true, false);
}

static nmo_status_t op_i_add_if(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    const uint32_t sum = (uint32_t)read_int(e, a) + trunc_low_word(read_float(e, b));
    return eng_param_write(e, o, &sum, sizeof(sum));
}

static nmo_status_t op_i_sub_if(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_dword(e, o, (int32_t)trunc_low_word(nmo_param_mixed_difference(read_int(e, a), read_float(e, b))));
}

static nmo_status_t op_i_sub_fi(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_dword(e, o, (int32_t)trunc_low_word(nmo_param_mixed_difference(read_float(e, a), read_int(e, b))));
}

static nmo_status_t op_i_mul_if(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_dword(e, o, (int32_t)trunc_low_word(nmo_param_mixed_product(read_int(e, a), read_float(e, b))));
}

static nmo_status_t op_i_div_if(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    float divisor = read_float(e, b);
    divide_by_zero(e, &divisor);
    return write_dword(e, o, (int32_t)trunc_low_word(nmo_param_mixed_quotient(read_int(e, a), divisor)));
}

static nmo_status_t op_i_div_fi(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    int32_t divisor = read_int(e, b);
    divide_by_zero_int(e, &divisor);
    return write_dword(e, o, (int32_t)trunc_low_word(nmo_param_mixed_quotient(read_float(e, a), divisor)));
}

nmo_status_t eng_eval_sampled(nmo_engine_t *e, const eng_op_lookup_t *binding, eng_scalar_reads_t order,
                              eng_param_t *left_pin, eng_param_t *right_pin, eng_param_t *out)
{
    eng_scalar_word_t left, right;
    if (order == ENG_READ_LEFT_RIGHT || order == ENG_READ_INT_MODULO || order == ENG_READ_RANDOM_FLOAT) {
        if (!eng_demand_word(e, left_pin, &left) || !eng_demand_word(e, right_pin, &right))
            return NMO_ERR_VALIDATION_FAILED;
    } else {
        if (!eng_demand_word(e, right_pin, &right)) return NMO_ERR_VALIDATION_FAILED;
        if (order == ENG_READ_INT_DIVISOR) divide_by_zero_int(e, &right.integer);
        if (order == ENG_READ_FLOAT_DIVISOR) divide_by_zero(e, &right.real);
        if (!eng_demand_word(e, left_pin, &left)) return NMO_ERR_VALIDATION_FAILED;
    }

    if (order == ENG_READ_INT_MODULO) {
        const int64_t remainder = right.integer ? (int64_t)left.integer % right.integer : 0;
        const uint32_t word = (uint32_t)remainder + (remainder < 0 ? right.bits : 0);
        return eng_publish_word(e, out, word);
    }
    if (order == ENG_READ_RANDOM_INT || order == ENG_READ_RANDOM_FLOAT) {
        int32_t range = 0;
        if (order == ENG_READ_RANDOM_INT) {
            range = (int32_t)(right.bits - left.bits + 1u);
            divide_by_zero_int(e, &range);
        }
        eng_scalar_word_t again, result;
        if (!eng_demand_word(e, left_pin, &again)) return NMO_ERR_VALIDATION_FAILED;
        const int32_t draw = (int32_t)eng_random_u15(e);
        if (order == ENG_READ_RANDOM_INT) result.bits = again.bits + (uint32_t)(draw % range);
        else {
            const float unit = (float)draw * 3.0518499e-05f;
            /* CK2's single-precision mode rounds the product before adding
             * the first sample. Keep compilers from contracting it to FMA. */
            volatile float offset = unit * (right.real - again.real);
            result.real = left.real + offset;
        }
        return eng_publish_word(e, out, result.bits);
    }
    if (binding->builtin) {
        eng_param_t a = {.value.data = (uint8_t *)&left, .value.size = sizeof(left)};
        eng_param_t b = {.value.data = (uint8_t *)&right, .value.size = sizeof(right)};
        return binding->builtin(e, &a, &b, out);
    }
    eng_scalar_word_t result;
    const nmo_operation_desc_t *desc = &binding->cell->desc;
    nmo_status_t status = desc->function(&left, left_pin->type_desc, &right, right_pin->type_desc,
                                         &result, out->type_desc, desc->user_data);
    return status == NMO_OK ? eng_publish_word(e, out, result.bits) : status;
}

static nmo_status_t op_i_max_if(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return eng_mixed_extremum(e, a, b, o, false, false, false);
}

static nmo_status_t op_i_min_if(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return eng_mixed_extremum(e, a, b, o, false, true, false);
}

bool eng_mixed_extremum_binding(eng_builtin_op_fn fn, bool *float_result, bool *minimum)
{
    *float_result = fn == op_f_min_fi || fn == op_f_max_fi;
    *minimum = fn == op_i_min_if || fn == op_f_min_fi;
    return *float_result || *minimum || fn == op_i_max_if;
}

/* CKIntAndIntInt (0 without a second operand), CKIntOrIntInt, CKIntXorIntInt (the first) */
static nmo_status_t op_i_and(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_dword(e, o, b != NULL && eng_param_value(e, b)->data != NULL ? read_int(e, a) & read_int(e, b) : 0);
}

static nmo_status_t op_i_or(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_dword(e, o, read_int(e, a) | read_int(e, b));
}

static nmo_status_t op_i_xor(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_dword(e, o, read_int(e, a) ^ read_int(e, b));
}

/* Select a demand schedule by the actual bound function, including registry
 * overrides. Each active getter can publish into the other operand. */
eng_scalar_reads_t eng_scalar_reads(const eng_op_lookup_t *binding)
{
    if (binding->cell) {
        const nmo_operation_fn fn = binding->cell->desc.function;
        bool floating;
        if (nmo_builtin_is_scalar_division(fn, &floating))
            return floating ? ENG_READ_FLOAT_DIVISOR : ENG_READ_INT_DIVISOR;
        if (nmo_builtin_is_int_modulo(fn)) return ENG_READ_INT_MODULO;
        if (nmo_builtin_samples_arithmetic(fn)) return ENG_READ_LEFT_RIGHT;
    }
    const eng_builtin_op_fn fn = binding->builtin;
    if (fn == op_f_div_fi || fn == op_i_div_fi) return ENG_READ_INT_DIVISOR;
    if (fn == op_f_div_if || fn == op_i_div_if) return ENG_READ_FLOAT_DIVISOR;
    if (fn == op_f_add_fi || fn == op_i_add_if || fn == op_f_mul_fi || fn == op_i_mul_if ||
        fn == op_i_sub_if || fn == op_i_sub_fi || fn == op_f_sub_if || fn == op_f_sub_fi ||
        fn == op_i_and || fn == op_i_or || fn == op_i_xor)
        return ENG_READ_LEFT_RIGHT;
    if (fn == op_atan2) return ENG_READ_RIGHT_LEFT;
    return eng_random_reads(fn);
}

/* CKBoolNotBool: true without an operand */
static nmo_status_t op_b_not(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    (void)b;
    return write_dword(e, o, (uint8_t)read_int(e, a) == 0);
}

/* Each binary32 and signed INT operand is exactly representable in double. */
static bool equal(double a, double b) { return a == b; }
static bool not_equal(double a, double b) { return a != b; }
static bool less(double a, double b) { return a < b; }
static bool less_equal(double a, double b) { return a <= b; }
static bool greater(double a, double b) { return a > b; }
static bool greater_equal(double a, double b) { return a >= b; }

static nmo_status_t op_b_inf_fi(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_dword(e, o, less(read_float(e, a), read_int(e, b)));
}

static nmo_status_t op_b_infeq_fi(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_dword(e, o, less_equal(read_float(e, a), read_int(e, b)));
}

static nmo_status_t op_b_sup_fi(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_dword(e, o, greater(read_float(e, a), read_int(e, b)));
}

static nmo_status_t op_b_supeq_fi(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_dword(e, o, greater_equal(read_float(e, a), read_int(e, b)));
}

static nmo_status_t op_b_inf_if(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_dword(e, o, less(read_int(e, a), read_float(e, b)));
}

static nmo_status_t op_b_infeq_if(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_dword(e, o, less_equal(read_int(e, a), read_float(e, b)));
}

static nmo_status_t op_b_sup_if(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_dword(e, o, greater(read_int(e, a), read_float(e, b)));
}

static nmo_status_t op_b_supeq_if(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_dword(e, o, greater_equal(read_int(e, a), read_float(e, b)));
}

static nmo_status_t eng_equal_int_float(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_dword(e, o, equal(read_int(e, a), read_float(e, b)));
}

static nmo_status_t eng_not_equal_int_float(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return write_dword(e, o, not_equal(read_int(e, a), read_float(e, b)));
}

eng_numeric_comparison_fn eng_mixed_comparison_binding(eng_builtin_op_fn fn, bool *float_first)
{
    *float_first = fn == op_b_inf_fi || fn == op_b_infeq_fi || fn == op_b_sup_fi || fn == op_b_supeq_fi;
    if (fn == op_b_inf_if || fn == op_b_inf_fi) return less;
    if (fn == op_b_infeq_if || fn == op_b_infeq_fi) return less_equal;
    if (fn == op_b_sup_if || fn == op_b_sup_fi) return greater;
    if (fn == op_b_supeq_if || fn == op_b_supeq_fi) return greater_equal;
    if (fn == eng_equal_int_float) return equal;
    if (fn == eng_not_equal_int_float) return not_equal;
    return NULL;
}

/* CKGenericEqual1..4Dword, CKBoolEqualMatrixMatrix and their Not Equal: the bytes compared */
static nmo_status_t compare_dwords(nmo_engine_t *e, eng_param_t *a, eng_param_t *b,
                                   eng_param_t *o, size_t count, bool equal)
{
    uint32_t x[16], y[16];
    read_dwords(e, a, x, count);
    read_dwords(e, b, y, count);
    const bool same = memcmp(x, y, count * 4u) == 0;
    return write_dword(e, o, equal ? same : !same);
}

#define EQUALITY(name, count)                                                                 \
    static nmo_status_t op_eq_##name(nmo_engine_t *e, eng_param_t *a, eng_param_t *b,         \
                                     eng_param_t *o)                                          \
    {                                                                                         \
        return compare_dwords(e, a, b, o, count, true);                                       \
    }                                                                                         \
    static nmo_status_t op_neq_##name(nmo_engine_t *e, eng_param_t *a, eng_param_t *b,        \
                                      eng_param_t *o)                                         \
    {                                                                                         \
        return compare_dwords(e, a, b, o, count, false);                                      \
    }
EQUALITY(1, 1)
EQUALITY(2, 2)
EQUALITY(3, 3)
EQUALITY(4, 4)
EQUALITY(16, 16)

/* ---- Vectors and 2D vectors ---- */

static nmo_status_t op_v_opposite(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    (void)b;
    float v[3];
    read_dwords(e, a, v, 3);
    const float r[3] = {-v[0], -v[1], -v[2]};
    return write_floats(e, o, r, 3);
}

static nmo_status_t op_2_opposite(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    (void)b;
    float v[2];
    read_dwords(e, a, v, 2);
    const float r[2] = {-v[0], -v[1]};
    return write_floats(e, o, r, 2);
}

/* CKVector uses a strict comparison, while CK2dVector also accepts equality. */
static nmo_status_t components_max_min(nmo_engine_t *e, eng_param_t *a, eng_param_t *b,
                                       eng_param_t *o, size_t count, bool max)
{
    float x[3], y[3], r[3];
    read_dwords(e, a, x, count);
    read_dwords(e, b, y, count);
    for (size_t i = 0; i < count; i++) {
        bool take_first = count == 3 ? (max ? x[i] > y[i] : x[i] < y[i])
                                     : (max ? x[i] >= y[i] : x[i] <= y[i]);
        r[i] = take_first ? x[i] : y[i];
    }
    return write_floats(e, o, r, count);
}

static nmo_status_t op_v_max(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return components_max_min(e, a, b, o, 3, true);
}

static nmo_status_t op_v_min(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return components_max_min(e, a, b, o, 3, false);
}

static nmo_status_t op_2_max(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return components_max_min(e, a, b, o, 2, true);
}

static nmo_status_t op_2_min(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return components_max_min(e, a, b, o, 2, false);
}

/* CKVectorDivideVectorFloat, CK2dVectorDivide2dVectorFloat: times the divisor's inverse */
static nmo_status_t components_divide(nmo_engine_t *e, eng_param_t *a, eng_param_t *b,
                                      eng_param_t *o, size_t count)
{
    float divisor = read_float(e, b);
    divide_by_zero(e, &divisor);
    float v[3], r[3];
    read_dwords(e, a, v, count);
    const float inverse = 1.0f / divisor;
    for (size_t i = 0; i < count; i++) {
        r[i] = inverse * v[i];
    }
    return write_floats(e, o, r, count);
}

static nmo_status_t op_v_div_f(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return components_divide(e, a, b, o, 3);
}

static nmo_status_t op_v_div_v(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    float left[3], right[3];
    read_dwords(e, b, right, 3);
    read_dwords(e, a, left, 3);
    const float result[3] = {left[0] / right[0], left[1] / right[1], left[2] / right[2]};
    return write_floats(e, o, result, 3);
}

static nmo_status_t op_2_div_f(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return components_divide(e, a, b, o, 2);
}

static nmo_status_t op_2_mul_f(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    float v[2];
    read_dwords(e, a, v, 2);
    const float f = read_float(e, b);
    const float r[2] = {f * v[0], f * v[1]};
    return write_floats(e, o, r, 2);
}

static void matrix_column_products(const eng_matrix_t *matrix, int column,
                                   const float vector[3], float *xy, float *z)
{
    /* NeMo2's non-aliasing transform rounds the products before summing. */
    volatile float x_product = matrix->m[0][column] * vector[0];
    volatile float y_product = matrix->m[1][column] * vector[1];
    *xy = x_product + y_product;
    *z = matrix->m[2][column] * vector[2];
}

/* CKVectorMultiplyVectorMatrix: Vx3DMultiplyMatrixVector */
static nmo_status_t op_v_mul_m(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    eng_matrix_t m;
    read_matrix(e, b, &m);
    float vector[3], result[3];
    read_dwords(e, a, vector, 3);
    for (int c = 0; c < 3; c++) {
        float xy, z;
        matrix_column_products(&m, c, vector, &xy, &z);
        result[c] = (xy + z) + m.m[3][c];
    }
    return write_floats(e, o, result, 3);
}

static nmo_status_t op_distance_v(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    float x[3], y[3];
    read_dwords(e, a, x, 3);
    read_dwords(e, b, y, 3);
    const float dx = x[0] - y[0], dy = x[1] - y[1], dz = x[2] - y[2];
    return write_float(e, o, (float)sqrt(dx * dx + dy * dy + dz * dz));
}

static nmo_status_t op_distance_2(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    float x[2], y[2];
    read_dwords(e, a, x, 2);
    read_dwords(e, b, y, 2);
    const float dx = x[0] - y[0], dy = x[1] - y[1];
    return write_float(e, o, (float)sqrt(dx * dx + dy * dy));
}

/* CK2dVectorGetPosRect: the rectangle's left and top */
static nmo_status_t op_2_pos_rect(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    (void)b;
    float r[2];
    read_dwords(e, a, r, 2);
    return write_floats(e, o, r, 2);
}

/* ---- Matrices, quaternions and Euler angles ---- */

/* CKVectorGetXMatrix ... CKVectorGetPosMatrix: a row; Get Z reads the second operand (none) */
static nmo_status_t matrix_row(nmo_engine_t *e, eng_param_t *p, eng_param_t *o, int row)
{
    eng_matrix_t m;
    read_matrix(e, p, &m);
    return write_floats(e, o, m.m[row], 3);
}

static nmo_status_t op_m_x(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    (void)b;
    return matrix_row(e, a, o, 0);
}

static nmo_status_t op_m_y(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    (void)b;
    return matrix_row(e, a, o, 1);
}

static nmo_status_t op_m_z(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    (void)a;
    return matrix_row(e, b, o, 2);
}

static nmo_status_t op_m_pos(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    (void)b;
    return matrix_row(e, a, o, 3);
}

static nmo_status_t op_m_scale(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    (void)b;
    eng_matrix_t m;
    read_matrix(e, a, &m);
    float r[3];
    for (int i = 0; i < 3; i++) {
        const float *row = m.m[i];
        r[i] = (float)sqrt(row[0] * row[0] + row[1] * row[1] + row[2] * row[2]);
    }
    return write_floats(e, o, r, 3);
}

/* CKVectorGetScaleBox: Max minus Min */
static nmo_status_t op_box_scale(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    (void)b;
    float box[6];
    read_dwords(e, a, box, 6);
    const float r[3] = {box[0] - box[3], box[1] - box[4], box[2] - box[5]};
    return write_floats(e, o, r, 3);
}

static nmo_status_t matrix_elements(nmo_engine_t *e, eng_param_t *a, eng_param_t *b,
                                    eng_param_t *o, bool add)
{
    float x[16], y[16];
    read_dwords(e, a, x, 16);
    read_dwords(e, b, y, 16);
    for (int i = 0; i < 16; i++) {
        x[i] = add ? y[i] + x[i] : x[i] - y[i];
    }
    return write_floats(e, o, x, 16);
}

static nmo_status_t op_m_add(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return matrix_elements(e, a, b, o, true);
}

static nmo_status_t op_m_sub(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return matrix_elements(e, a, b, o, false);
}

/* CKMatrixMultiplyMatrixMatrix, and CKMatrixDivideMatrixMatrix, which inverts the second
   into a temporary and then multiplies by the second itself */
static nmo_status_t op_m_mul(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    eng_matrix_t x, y, r = {0};
    read_matrix(e, a, &x);
    read_matrix(e, b, &y);
    for (int row = 0; row < 4; row++) {
        for (int c = 0; c < 3; c++) {
            float xy, z;
            matrix_column_products(&x, c, y.m[row], &xy, &z);
            r.m[row][c] = row == 3 ? xy + (z + x.m[3][c]) : xy + z;
        }
    }
    r.m[3][3] = 1.0f;
    return write_matrix(e, o, &r);
}

static nmo_status_t op_m_mul_f(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    float m[16];
    read_dwords(e, a, m, 16);
    const float f = read_float(e, b);
    for (int i = 0; i < 16; i++) {
        m[i] = f * m[i];
    }
    return write_floats(e, o, m, 16);
}

/* CKVectorSetMatrix: the rows the two vectors and their cross product, the rest zero */
static nmo_status_t op_m_from_vv(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    float m[16] = {0}, x[3], y[3];
    read_dwords(e, a, x, 3);
    read_dwords(e, b, y, 3);
    memcpy(m, x, sizeof(x));
    memcpy(m + 4, y, sizeof(y));
    m[8] = y[2] * x[1] - x[2] * y[1];
    m[9] = x[2] * y[0] - y[2] * x[0];
    m[10] = x[0] * y[1] - x[1] * y[0];
    return write_floats(e, o, m, 16);
}

static nmo_status_t op_m_from_q(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    (void)b;
    nmo_quaternion_t q;
    read_dwords(e, a, &q, 4);
    eng_matrix_t m;
    eng_matrix_from_quaternion_unchecked(&m, &q);
    return write_matrix(e, o, &m);
}

static nmo_status_t op_m_from_e(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    (void)b;
    float angles[3];
    read_dwords(e, a, angles, 3);
    eng_matrix_t m;
    eng_matrix_from_euler(&m, angles[0], angles[1], angles[2]);
    return write_matrix(e, o, &m);
}

/* CKQuaternionSetMatrix: degenerate input propagates through row normalization. */
static nmo_status_t op_q_from_m(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    (void)b;
    eng_matrix_t m;
    read_matrix(e, a, &m);
    nmo_quaternion_t q;
    if (!eng_quaternion_from_matrix(&m, &q))
        q = (nmo_quaternion_t){NAN, NAN, NAN, NAN};
    return write_floats(e, o, &q.x, 4);
}

/* CKQuaternionSetEuler: VxQuaternion::FromEulerAngles, through a unit matrix */
static nmo_status_t op_q_from_e(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    (void)b;
    float angles[3];
    read_dwords(e, a, angles, 3);
    eng_matrix_t m;
    eng_matrix_from_euler(&m, angles[0], angles[1], angles[2]);
    nmo_quaternion_t q;
    eng_quaternion_from_unit_matrix(&m, &q);
    return write_floats(e, o, &q.x, 4);
}

static nmo_status_t op_e_from_m(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    (void)b;
    eng_matrix_t m;
    read_matrix(e, a, &m);
    float angles[3] = {0.0f, 0.0f, 0.0f};
    eng_matrix_to_euler(&m, &angles[0], &angles[1], &angles[2]);
    return write_floats(e, o, angles, 3);
}

/* CKEulerSetQuaternion: VxQuaternion::ToEulerAngles, through its matrix */
static nmo_status_t op_e_from_q(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    (void)b;
    nmo_quaternion_t q;
    read_dwords(e, a, &q, 4);
    eng_matrix_t m;
    eng_matrix_from_quaternion_unchecked(&m, &q);
    float angles[3] = {0.0f, 0.0f, 0.0f};
    eng_matrix_to_euler(&m, &angles[0], &angles[1], &angles[2]);
    return write_floats(e, o, angles, 3);
}

static bool quaternion_needs_wide_products(const nmo_quaternion_t *q)
{
    const float components[] = {q->x, q->y, q->z, q->w};
    for (size_t i = 0; i < 4; i++) {
        float magnitude = fabsf(components[i]);
        if (magnitude != 0.0f && !(magnitude >= 0x1p-60f && magnitude < 0x1p61f)) return true;
    }
    return false;
}

/* VxMath stores each ordinary quaternion product in binary32 before adding. */
static float quaternion_sum(float a, float b, float c, float d, float e, float f,
                            float g, float h)
{
    volatile float first = a * b, second = c * d, third = e * f, fourth = g * h;
    return ((first + second) + third) + fourth;
}

/* Vx3DQuaternionMultiply */
static nmo_status_t op_q_mul(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    nmo_quaternion_t l, r;
    read_dwords(e, a, &l, 4);
    read_dwords(e, b, &r, 4);
    if (!quaternion_needs_wide_products(&l) && !quaternion_needs_wide_products(&r)) {
        const float result[] = {
            quaternion_sum(l.x, r.w, l.w, r.x, l.y, r.z, -l.z, r.y),
            quaternion_sum(l.y, r.w, l.w, r.y, l.z, r.x, -l.x, r.z),
            quaternion_sum(l.z, r.w, l.w, r.z, l.x, r.y, -l.y, r.x),
            quaternion_sum(l.w, r.w, -l.x, r.x, -l.y, r.y, -l.z, r.z),
        };
        return write_floats(e, o, result, 4);
    }
    const double x = l.x, y = l.y, z = l.z, w = l.w;
    const float q[4] = {
        (float)(x * r.w + w * r.x + y * r.z - z * r.y),
        (float)(y * r.w + w * r.y + z * r.x - x * r.z),
        (float)(z * r.w + w * r.z + x * r.y - y * r.x),
        (float)(w * r.w - x * r.x - y * r.y - z * r.z),
    };
    return write_floats(e, o, q, 4);
}

/* Vx3DQuaternionDivide: conjugate(Q) * P in VxMath's accumulation order */
static nmo_status_t op_q_div(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    nmo_quaternion_t p, q;
    read_dwords(e, a, &p, 4);
    read_dwords(e, b, &q, 4);
    if (!quaternion_needs_wide_products(&p) && !quaternion_needs_wide_products(&q)) {
        const float result[] = {
            quaternion_sum(p.x, q.w, -p.w, q.x, -p.z, q.y, p.y, q.z),
            quaternion_sum(p.y, q.w, -p.w, q.y, -p.x, q.z, p.z, q.x),
            quaternion_sum(p.z, q.w, -p.w, q.z, -p.y, q.x, p.x, q.y),
            quaternion_sum(p.z, q.z, p.y, q.y, p.x, q.x, p.w, q.w),
        };
        return write_floats(e, o, result, 4);
    }
    const double x = p.x, y = p.y, z = p.z, w = p.w;
    const float r[4] = {
        (float)(q.w * x - q.x * w - z * q.y + y * q.z),
        (float)(y * q.w - w * q.y - x * q.z + z * q.x),
        (float)(z * q.w - w * q.z - y * q.x + x * q.y),
        (float)(z * q.z + y * q.y + x * q.x + q.w * w),
    };
    return write_floats(e, o, r, 4);
}

/* ---- Colors and boxes ---- */

/* CKColorAddColorColor: each channel capped at 1 */
static nmo_status_t op_c_add(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    float x[4], y[4];
    read_dwords(e, a, x, 4);
    read_dwords(e, b, y, 4);
    for (int i = 0; i < 4; i++) {
        x[i] = x[i] + y[i];
        if (x[i] > 1.0f) {
            x[i] = 1.0f;
        }
    }
    return write_floats(e, o, x, 4);
}

/* CKColorSubtractColorColor: each channel floored at 0 */
static nmo_status_t op_c_sub(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    float x[4], y[4];
    read_dwords(e, a, x, 4);
    read_dwords(e, b, y, 4);
    for (int i = 0; i < 4; i++) {
        x[i] = x[i] - y[i];
        if (x[i] < 0.0f) {
            x[i] = 0.0f;
        }
    }
    return write_floats(e, o, x, 4);
}

/* CKColorMultiplyFloatColor: each channel capped at 1 */
static nmo_status_t op_c_mul_f(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    const float f = read_float(e, a);
    float c[4];
    read_dwords(e, b, c, 4);
    for (int i = 0; i < 4; i++) {
        c[i] = c[i] * f;
        if (c[i] > 1.0f) {
            c[i] = 1.0f;
        }
    }
    return write_floats(e, o, c, 4);
}

/* CKBoxAddBoxBox: the boxes' union; CKBoxSubtractBoxBox: their intersection (Max, then Min) */
static nmo_status_t op_box_add(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    float r[6], y[6];
    read_dwords(e, a, r, 6);
    read_dwords(e, b, y, 6);
    for (int i = 0; i < 3; i++) {
        if (y[i] < r[i]) r[i] = y[i];
        if (y[i + 3] > r[i + 3]) r[i + 3] = y[i + 3];
    }
    return write_floats(e, o, r, 6);
}

static nmo_status_t op_box_sub(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    float r[6], y[6];
    read_dwords(e, a, r, 6);
    read_dwords(e, b, y, 6);
    for (int i = 0; i < 3; i++) {
        if (y[i] > r[i]) r[i] = y[i];
        if (y[i + 3] < r[i + 3]) r[i + 3] = y[i + 3];
    }
    return write_floats(e, o, r, 6);
}

/* ---- 2D curves ---- */

/* CKFloatGetLength2dCurve, CKFloatGetY2dCurveFloat, CK2dVectorGetCurvePosFloat2dCurve: nothing
   without a curve */
static nmo_status_t op_curve2d_length(nmo_engine_t *e, eng_param_t *a, eng_param_t *b,
                                      eng_param_t *o)
{
    (void)b;
    float length = 0.0f;
    if (a == NULL || !eng_curve2d_length(eng_param_value(e, a)->data, eng_param_value(e, a)->size, &length)) {
        return NMO_OK;
    }
    return write_float(e, o, length);
}

static nmo_status_t op_curve2d_y(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    if (a == NULL || eng_param_value(e, a)->data == NULL) {
        return NMO_OK;
    }
    return write_float(e, o, nmo_engine_curve_y(eng_param_value(e, a)->data, eng_param_value(e, a)->size, read_float(e, b)));
}

static nmo_status_t op_curve2d_pos(nmo_engine_t *e, eng_param_t *a, eng_param_t *b,
                                   eng_param_t *o)
{
    float pos[2];
    if (b == NULL || !eng_curve2d_pos(e->host_allocator, eng_param_value(e, b)->data,
                                        eng_param_value(e, b)->size, read_float(e, a), pos)) {
        return NMO_OK;
    }
    return write_floats(e, o, pos, 2);
}

/* ---- Object arrays ---- */

typedef struct id_list {
    const uint32_t *ids;
    size_t count;
} id_list_t;

static id_list_t read_ids(const nmo_engine_t *engine, const eng_param_t *param)
{
    id_list_t list = {NULL, 0};
    if (param != NULL && eng_param_value(engine, param)->data != NULL && eng_param_value(engine, param)->size >= 4u) {
        list.ids = (const uint32_t *)(const void *)eng_param_value(engine, param)->data;
        list.count = eng_param_value(engine, param)->size / 4u;
    }
    return list;
}

static bool has_id(id_list_t list, uint32_t id)
{
    for (size_t i = 0; i < list.count; i++) {
        uint32_t value;
        memcpy(&value, &list.ids[i], sizeof(value));
        if (value == id) {
            return true;
        }
    }
    return false;
}

static uint32_t id_at(id_list_t list, size_t i)
{
    uint32_t value;
    memcpy(&value, &list.ids[i], sizeof(value));
    return value;
}

/* CKIntGetCountObjectArray */
static nmo_status_t op_array_count(nmo_engine_t *e, eng_param_t *a, eng_param_t *b,
                                   eng_param_t *o)
{
    (void)b;
    return write_dword(e, o, (int32_t)read_ids(e, a).count);
}

/* CKBoolEqualObjectArrayObjectArray: as many IDs, each of the first in the second */
static nmo_status_t op_array_equal(nmo_engine_t *e, eng_param_t *a, eng_param_t *b,
                                   eng_param_t *o)
{
    const id_list_t x = read_ids(e, a), y = read_ids(e, b);
    bool equal = x.count == y.count;
    for (size_t i = 0; equal && i < x.count; i++) {
        equal = has_id(y, id_at(x, i));
    }
    return write_dword(e, o, equal);
}

/*
 * The array set operations: Or, the second's IDs and then those of the first
 * it lacks (CKObjectArrayAddObjectArrayObjectArray); Subtraction, the first's
 * IDs the second lacks; And, the first's IDs the second has.
 */
static nmo_status_t array_combine(nmo_engine_t *e, eng_param_t *a, eng_param_t *b,
                                  eng_param_t *o, int mode)
{
    const id_list_t x = read_ids(e, a), y = read_ids(e, b);
    uint32_t *ids =
        (uint32_t *)eng_storage_alloc(e->host_allocator, (x.count + y.count + 1u) * sizeof(uint32_t));
    if (ids == NULL) {
        return NMO_ERR_NOMEM;
    }
    size_t count = 0;
    if (mode == 0) {
        for (size_t i = 0; i < y.count; i++) {
            ids[count++] = id_at(y, i);
        }
    }
    for (size_t i = 0; i < x.count; i++) {
        const uint32_t id = id_at(x, i);
        if ((mode == 2) == has_id(y, id)) {
            ids[count++] = id;
        }
    }
    nmo_status_t status = eng_param_write(e, o, ids, count * sizeof(uint32_t));
    eng_storage_free(e->host_allocator, ids);
    return status;
}

static nmo_status_t op_array_or(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return array_combine(e, a, b, o, 0);
}

static nmo_status_t op_array_sub(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return array_combine(e, a, b, o, 1);
}

static nmo_status_t op_array_and(nmo_engine_t *e, eng_param_t *a, eng_param_t *b, eng_param_t *o)
{
    return array_combine(e, a, b, o, 2);
}

/*
 * CKObjectArrayAddObjectArrayObject: the object joins the first operand's
 * own array when it is not in it (the source changes); whether it joined.
 * CKObjectArraySubtractObjectArrayObject: its first place there removed;
 * whether it was there. False for an object that is not there.
 */
static nmo_status_t op_array_add_object(nmo_engine_t *e, eng_param_t *a, eng_param_t *b,
                                        eng_param_t *o)
{
    const uint32_t id = (uint32_t)read_int(e, b);
    if (a == NULL || id == 0 || !nmo_world_has(e->world, id)) {
        return write_dword(e, o, 0);
    }
    const id_list_t list = read_ids(e, a);
    if (has_id(list, id)) {
        return write_dword(e, o, 0);
    }
    uint32_t *ids = (uint32_t *)eng_storage_alloc(e->host_allocator, (list.count + 1u) * sizeof(uint32_t));
    if (ids == NULL) {
        return NMO_ERR_NOMEM;
    }
    if (list.count > 0) {
        memcpy(ids, list.ids, list.count * sizeof(uint32_t));
    }
    ids[list.count] = id;
    nmo_status_t status = eng_param_write(e, a, ids, (list.count + 1u) * sizeof(uint32_t));
    eng_storage_free(e->host_allocator, ids);
    return status != NMO_OK ? status : write_dword(e, o, 1);
}

static nmo_status_t op_array_remove_object(nmo_engine_t *e, eng_param_t *a, eng_param_t *b,
                                           eng_param_t *o)
{
    const uint32_t id = (uint32_t)read_int(e, b);
    const id_list_t list = read_ids(e, a);
    if (a == NULL || id == 0 || !nmo_world_has(e->world, id) || !has_id(list, id)) {
        return write_dword(e, o, 0);
    }
    uint32_t *ids = (uint32_t *)eng_storage_alloc(e->host_allocator, list.count * sizeof(uint32_t));
    if (ids == NULL) {
        return NMO_ERR_NOMEM;
    }
    size_t count = 0;
    bool removed = false;
    for (size_t i = 0; i < list.count; i++) {
        const uint32_t value = id_at(list, i);
        if (!removed && value == id) {
            removed = true;
            continue;
        }
        ids[count++] = value;
    }
    nmo_status_t status = eng_param_write(e, a, ids, count * sizeof(uint32_t));
    eng_storage_free(e->host_allocator, ids);
    return status != NMO_OK ? status : write_dword(e, o, 1);
}

/* ---- The table ---- */

typedef struct value_op {
    nmo_guid_t operation;
    nmo_guid_t result, input1, input2;
    eng_builtin_op_fn fn;
} value_op_t;

#define F CKPGUID_FLOAT_INIT
#define I CKPGUID_INT_INIT
#define B CKPGUID_BOOL_INIT
#define V CKPGUID_VECTOR_INIT
#define V2 CKPGUID_2DVECTOR_INIT
#define M CKPGUID_MATRIX_INIT
#define Q CKPGUID_QUATERNION_INIT
#define E CKPGUID_EULERANGLES_INIT
#define C CKPGUID_COLOR_INIT
#define BX CKPGUID_BOX_INIT
#define R CKPGUID_RECT_INIT
#define OA CKPGUID_OBJECTARRAY_INIT
#define N VO_NONE

static const value_op_t value_ops[] = {
    {VO_ARC_TANGENT_2, F, F, F, op_atan2},
    {VO_ADDITION, F, F, I, op_f_add_fi},
    {VO_SUBTRACTION, F, F, I, op_f_sub_fi},
    {VO_SUBTRACTION, F, I, F, op_f_sub_if},
    {VO_MULTIPLICATION, F, F, I, op_f_mul_fi},
    {VO_DIVISION, F, F, I, op_f_div_fi},
    {VO_DIVISION, F, I, F, op_f_div_if},
    {VO_MAX, F, F, I, op_f_max_fi},
    {VO_MIN, F, F, I, op_f_min_fi},
    {VO_GET_DISTANCE, F, V, V, op_distance_v},
    {VO_GET_DISTANCE, F, V2, V2, op_distance_2},
    {VO_GET_LENGTH, F, CKPGUID_2DCURVE_INIT, N, op_curve2d_length},
    {VO_GET_Y, F, CKPGUID_2DCURVE_INIT, F, op_curve2d_y},
    {VO_AND, I, I, I, op_i_and},
    {VO_OR, I, I, I, op_i_or},
    {VO_XOR, I, I, I, op_i_xor},
    {VO_ADDITION, I, I, F, op_i_add_if},
    {VO_SUBTRACTION, I, I, F, op_i_sub_if},
    {VO_SUBTRACTION, I, F, I, op_i_sub_fi},
    {VO_MULTIPLICATION, I, I, F, op_i_mul_if},
    {VO_DIVISION, I, I, F, op_i_div_if},
    {VO_DIVISION, I, F, I, op_i_div_fi},
    {VO_MAX, I, I, F, op_i_max_if},
    {VO_MIN, I, I, F, op_i_min_if},
    {VO_GET_COUNT, I, OA, N, op_array_count},
    {VO_OPPOSITE, B, B, N, op_b_not},
    {VO_INFERIOR, B, F, I, op_b_inf_fi},
    {VO_SUPERIOR, B, F, I, op_b_sup_fi},
    {VO_INFERIOR_OR_EQUAL, B, F, I, op_b_infeq_fi},
    {VO_SUPERIOR_OR_EQUAL, B, F, I, op_b_supeq_fi},
    {VO_INFERIOR, B, I, F, op_b_inf_if},
    {VO_SUPERIOR, B, I, F, op_b_sup_if},
    {VO_INFERIOR_OR_EQUAL, B, I, F, op_b_infeq_if},
    {VO_SUPERIOR_OR_EQUAL, B, I, F, op_b_supeq_if},
    {VO_EQUAL, B, I, F, eng_equal_int_float},
    {VO_NOT_EQUAL, B, I, F, eng_not_equal_int_float},
    {VO_OPPOSITE, V, V, N, op_v_opposite},
    {VO_MAX, V, V, V, op_v_max},
    {VO_MIN, V, V, V, op_v_min},
    {VO_DIVISION, V, V, V, op_v_div_v},
    {VO_DIVISION, V, V, F, op_v_div_f},
    {VO_MULTIPLICATION, V, V, M, op_v_mul_m},
    {VO_DIVISION, Q, Q, Q, op_q_div},
    {VO_MULTIPLICATION, Q, Q, Q, op_q_mul},
    {VO_GET_X, V, M, N, op_m_x},
    {VO_GET_Y, V, M, N, op_m_y},
    {VO_GET_Z, V, M, N, op_m_z},
    {VO_GET_POSITION, V, M, N, op_m_pos},
    {VO_GET_SCALE, V, M, N, op_m_scale},
    {VO_GET_SCALE, V, BX, N, op_box_scale},
    {VO_CONVERT, Q, M, N, op_q_from_m},
    {VO_CONVERT, Q, E, N, op_q_from_e},
    {VO_CONVERT, E, M, N, op_e_from_m},
    {VO_CONVERT, E, Q, N, op_e_from_q},
    {VO_OPPOSITE, V2, V2, N, op_2_opposite},
    {VO_MAX, V2, V2, V2, op_2_max},
    {VO_MIN, V2, V2, V2, op_2_min},
    {VO_MULTIPLICATION, V2, V2, F, op_2_mul_f},
    {VO_DIVISION, V2, V2, F, op_2_div_f},
    {VO_GET_CURVE_POSITION, V2, F, CKPGUID_2DCURVE_INIT, op_curve2d_pos},
    {VO_GET_POSITION, V2, R, N, op_2_pos_rect},
    {VO_ADDITION, M, M, M, op_m_add},
    {VO_SUBTRACTION, M, M, M, op_m_sub},
    {VO_MULTIPLICATION, M, M, M, op_m_mul},
    {VO_DIVISION, M, M, M, op_m_mul},
    {VO_MULTIPLICATION, M, M, F, op_m_mul_f},
    {VO_CONVERT, M, V, V, op_m_from_vv},
    {VO_CONVERT, M, Q, N, op_m_from_q},
    {VO_CONVERT, M, E, N, op_m_from_e},
    {VO_ADDITION, C, C, C, op_c_add},
    {VO_SUBTRACTION, C, C, C, op_c_sub},
    {VO_MULTIPLICATION, C, F, C, op_c_mul_f},
    {VO_ADDITION, BX, BX, BX, op_box_add},
    {VO_SUBTRACTION, BX, BX, BX, op_box_sub},
    {VO_ADDITION, B, OA, CKPGUID_OBJECT_INIT, op_array_add_object},
    {VO_SUBTRACTION, B, OA, CKPGUID_OBJECT_INIT, op_array_remove_object},
    {VO_OR, OA, OA, OA, op_array_or},
    {VO_SUBTRACTION, OA, OA, OA, op_array_sub},
    {VO_AND, OA, OA, OA, op_array_and},
    {VO_EQUAL, B, OA, OA, op_array_equal},
    {VO_EQUAL, B, CKPGUID_OBJECT_INIT, CKPGUID_OBJECT_INIT, op_eq_1},
    {VO_NOT_EQUAL, B, CKPGUID_OBJECT_INIT, CKPGUID_OBJECT_INIT, op_neq_1},
    {VO_EQUAL, B, V2, V2, op_eq_2},
    {VO_NOT_EQUAL, B, V2, V2, op_neq_2},
    {VO_EQUAL, B, V, V, op_eq_3},
    {VO_NOT_EQUAL, B, V, V, op_neq_3},
    {VO_EQUAL, B, E, E, op_eq_3},
    {VO_NOT_EQUAL, B, E, E, op_neq_3},
    {VO_EQUAL, B, Q, Q, op_eq_4},
    {VO_NOT_EQUAL, B, Q, Q, op_neq_4},
    {VO_EQUAL, B, R, R, op_eq_4},
    {VO_NOT_EQUAL, B, R, R, op_neq_4},
    {VO_EQUAL, B, C, C, op_eq_4},
    {VO_NOT_EQUAL, B, C, C, op_neq_4},
    {VO_EQUAL, B, M, M, op_eq_16},
    {VO_NOT_EQUAL, B, M, M, op_neq_16},
};

eng_builtin_op_fn eng_operation_builtin_values(nmo_guid_t operation, nmo_guid_t result,
                                               nmo_guid_t input1, nmo_guid_t input2)
{
    for (size_t i = 0; i < sizeof(value_ops) / sizeof(value_ops[0]); i++) {
        const value_op_t *op = &value_ops[i];
        if (nmo_guid_equals(op->operation, operation) && nmo_guid_equals(op->result, result) &&
            nmo_guid_equals(op->input1, input1) && nmo_guid_equals(op->input2, input2)) {
            return op->fn;
        }
    }
    return NULL;
}
