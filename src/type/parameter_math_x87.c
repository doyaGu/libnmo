#include "parameter_math.h"
#include "x87_trig.h"

#include <float.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

/* Loading binary32 into x87 quiets a signaling NaN. */
static inline uint32_t loaded_float_word(const void *input)
{
    uint32_t word;
    memcpy(&word, input, sizeof(word));
    if ((word & 0x7fffffffu) > 0x7f800000u) word |= 0x00400000u;
    return word;
}

/* CK2 rounds x87 arithmetic to 24 significant bits with a wide exponent.
 * The residual sign breaks a false midpoint introduced by binary64.
 * For subnormals, perform the register rounding before the binary32 store.
 * Scaling by 2^160 normalizes even the smallest binary32/binary32 quotient. */
static inline float round_x87_result(double value, double residual)
{
    uint64_t bits;
    memcpy(&bits, &value, sizeof(bits));
    if (residual != 0.0 && !(bits & 1u))
        value = nextafter(value, residual > 0.0 ? INFINITY : -INFINITY);
    if (fabs(value) < FLT_MIN)
        return (float)((double)(float)(value * 0x1p160) * 0x1p-160);
    return (float)value;
}

/* A NaN produced by invalid arithmetic has the x87 indefinite encoding.
 * When either input is NaN, FLD has already quieted the register operand.
 * The larger significand wins; for equal significands x87 prefers positive. */
static inline void store_arithmetic_word(void *out, float result, const void *reg, const void *mem)
{
    uint32_t word;
    memcpy(&word, &result, sizeof(word));
    if ((word & 0x7fffffffu) > 0x7f800000u) {
        uint32_t r, m;
        memcpy(&r, reg, sizeof(r));
        memcpy(&m, mem, sizeof(m));
        uint32_t rm = r & 0x7fffffffu;
        const uint32_t mm = m & 0x7fffffffu;
        if (rm > 0x7f800000u) {
            r |= 0x00400000u;
            rm = r & 0x7fffffffu;
            word = mm > rm || (mm == rm && m < r) ? m : r;
        } else if (mm > 0x7f800000u) {
            word = m | 0x00400000u;
        } else {
            word = 0xffc00000u;
        }
    }
    memcpy(out, &word, sizeof(word));
}

float nmo_param_mixed_difference(double left, double right)
{
    const double sum = left - right;
    if (!isfinite(sum)) return (float)sum;
    const double tail = fabs(left) >= fabs(right) ? (left - sum) - right : left - (sum + right);
    return round_x87_result(sum, tail);
}

static inline float x87_indefinite(void)
{
    const uint32_t bits = 0xffc00000u;
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

float nmo_param_mixed_product(int32_t integer, float real)
{
    if (integer == 0 && isinf(real)) return x87_indefinite();
    const double product = (double)integer * real;
    if (!isfinite(product)) return (float)product;
    return round_x87_result(product, fma(integer, real, -product));
}

/* The caller has already replaced a zero divisor with one. */
float nmo_param_mixed_quotient(double numerator, double divisor)
{
    const double quotient = numerator / divisor;
    if (!isfinite(quotient) || !isfinite(divisor)) return (float)quotient;
    const double remainder = fma(-quotient, divisor, numerator);
    return round_x87_result(quotient, divisor < 0.0 ? -remainder : remainder);
}


static float arithmetic_word(float value, float reg, float mem)
{
    store_arithmetic_word(&value, value, &reg, &mem);
    return value;
}

static float float_from_word(uint32_t word)
{
    float value;
    memcpy(&value, &word, sizeof(value));
    return value;
}

static uint32_t float_word(float value)
{
    uint32_t word;
    memcpy(&word, &value, sizeof(word));
    return word;
}

float nmo_param_add(float a, float b)
{
    return arithmetic_word(a + b, b, a);
}

float nmo_param_subtract(float a, float b)
{
    return arithmetic_word(a - b, a, b);
}

float nmo_param_multiply(float a, float b)
{
    return arithmetic_word(a * b, b, a);
}

float nmo_param_divide(float a, float b)
{
    return arithmetic_word(nmo_param_mixed_quotient(a, b), a, b);
}

float nmo_param_scale(float value, float factor)
{
    return arithmetic_word(round_x87_result((double)value * factor, 0.0), value, factor);
}

float nmo_param_negate(float value)
{
    return float_from_word(loaded_float_word(&value) ^ 0x80000000u);
}

float nmo_param_absolute(float value)
{
    return float_from_word(loaded_float_word(&value) & 0x7fffffffu);
}

float nmo_param_sqrt(float value)
{
    const uint32_t word = float_word(value);
    if (word > 0x80000000u && word <= 0xff800000u) return x87_indefinite();
    return sqrtf(value);
}

float nmo_param_asin(float value)
{
    return fabsf(value) > 1.0f ? x87_indefinite() : (float)asin((double)value);
}

float nmo_param_acos(float value)
{
    const uint32_t word = loaded_float_word(&value);
    const uint32_t magnitude = word & 0x7fffffffu;
    if (magnitude > 0x3f800000u)
        return float_from_word(magnitude > 0x7f800000u ? word : 0xffc00000u);
    return (float)acos((double)value);
}

float nmo_param_sin(float value)
{
    return float_from_word(x87_trig_word(X87_SINE, float_word(value)));
}

float nmo_param_cos(float value)
{
    return float_from_word(x87_trig_word(X87_COSINE, float_word(value)));
}

float nmo_param_tan(float value)
{
    return float_from_word(x87_trig_word(X87_TANGENT, float_word(value)));
}

float nmo_param_atan2(float y, float x)
{
    return float_from_word(x87_atan2_word(float_word(y), float_word(x)));
}

/* A register at NeMo2's default 64-bit x87 precision. Keep the low part
 * explicitly so cancellation also agrees on targets where long double is binary64. */
typedef struct x87_register {
    double high, low;
} x87_register_t;

static x87_register_t register_load(double value)
{
    return (x87_register_t){value, 0.0};
}

static x87_register_t exact_sum(double a, double b)
{
    volatile double high = a + b;
    volatile double part = high - a;
    return (x87_register_t){high, (a - (high - part)) + (b - part)};
}

static x87_register_t register_round(double high, double low)
{
    if (low == 0.0) return register_load(high);
    x87_register_t result = exact_sum(high, low);
    if (result.high == 0.0) return result;

    int exponent;
    double fraction = frexp(result.high, &exponent);
    if (fabs(fraction) == 0.5 && signbit(result.high) != signbit(result.low)) exponent--;
    double unit = ldexp(1.0, exponent - 64);
    double rounded_low = nearbyint(result.low / unit) * unit;
    return rounded_low != 0.0 ? exact_sum(result.high, rounded_low) : register_load(result.high);
}

static x87_register_t register_negate(x87_register_t value)
{
    return (x87_register_t){-value.high, -value.low};
}

static x87_register_t register_nonfinite(double result, double a, double b)
{
    if (!isnan(result)) return register_load(result);
    if (!isnan(a) && !isnan(b)) return register_load(-NAN);
    if (!isnan(a)) return register_load(b);
    if (!isnan(b)) return register_load(a);

    uint64_t left, right;
    memcpy(&left, &a, sizeof(left));
    memcpy(&right, &b, sizeof(right));
    uint64_t lm = left & UINT64_C(0x7fffffffffffffff);
    uint64_t rm = right & UINT64_C(0x7fffffffffffffff);
    return register_load(lm > rm || (lm == rm && left < right) ? a : b);
}

static x87_register_t register_add(x87_register_t a, x87_register_t b)
{
    if (!isfinite(a.high) || !isfinite(b.high))
        return register_nonfinite(a.high + b.high, a.high, b.high);
    if (a.high == 0.0) return b.high == 0.0 ? register_load(a.high + b.high) : b;
    if (b.high == 0.0) return a;
    x87_register_t high = exact_sum(a.high, b.high);
    x87_register_t low = exact_sum(a.low, b.low);
    x87_register_t middle = exact_sum(high.low, low.high);
    x87_register_t result = exact_sum(high.high, middle.high);
    return register_round(result.high, (result.low + middle.low) + low.low);
}

static x87_register_t register_subtract(x87_register_t a, x87_register_t b)
{
    if (isnan(a.high) || isnan(b.high))
        return register_nonfinite(NAN, a.high, b.high);
    return register_add(a, register_negate(b));
}

static x87_register_t register_multiply(x87_register_t a, x87_register_t b)
{
    double high = a.high * b.high;
    if (!isfinite(high) || high == 0.0)
        return register_nonfinite(high, a.high, b.high);
    double cross = fma(a.high, b.low, a.low * b.high);
    double low = (fma(a.high, b.high, -high) + cross) + a.low * b.low;
    return register_round(high, low);
}

static x87_register_t register_product(float a, float b)
{
    return register_multiply(register_load(a), register_load(b));
}

static x87_register_t register_divide(x87_register_t numerator, x87_register_t denominator)
{
    double high = numerator.high / denominator.high;
    if (high == 0.0 || !isfinite(high) || !isfinite(numerator.high) || !isfinite(denominator.high))
        return register_nonfinite(high, numerator.high, denominator.high);
    double remainder = fma(-high, denominator.high, numerator.high);
    double corrected = fma(-high, denominator.low, remainder + numerator.low);
    return register_round(high, corrected / denominator.high);
}

static float register_store(x87_register_t value)
{
    uint64_t word;
    memcpy(&word, &value.high, sizeof(word));
    /* The low part decides which way to round if the high part is a midpoint. */
    if (value.low != 0.0 && !(word & 1u)) {
        return (float)nextafter(value.high, value.low > 0.0 ? INFINITY : -INFINITY);
    }
    return (float)value.high;
}

bool nmo_param_inverse_matrix_x87(const float input[16], float output[16])
{
    const x87_register_t first = register_product(input[5], input[10]);
    const x87_register_t last = register_product(input[6], input[9]);
    const x87_register_t terms[] = {
        register_load(register_store(register_multiply(first, register_load(input[0])))),
        register_multiply(register_product(input[6], input[8]), register_load(input[1])),
        register_multiply(register_product(input[2], input[4]), register_load(input[9])),
        register_negate(register_multiply(register_product(input[2], input[8]), register_load(input[5]))),
        register_negate(register_multiply(register_product(input[4], input[10]), register_load(input[1]))),
        register_negate(register_multiply(last, register_load(input[0]))),
    };
    x87_register_t positive = {0}, negative = {0};
    for (size_t i = 0; i < sizeof(terms) / sizeof(terms[0]); i++) {
        if (terms[i].high < 0.0) negative = register_add(negative, terms[i]);
        else positive = register_add(positive, terms[i]);
    }
    const x87_register_t determinant = register_add(positive, negative);
    const x87_register_t stored_determinant = register_load(register_store(determinant));
    memset(output, 0, 16u * sizeof(*output));
    if (determinant.high == 0.0) return true;
    const x87_register_t ratio = register_divide(stored_determinant, register_subtract(positive, negative));
    if (fabs(ratio.high) < 1e-15 ||
        (fabs(ratio.high) == 1e-15 && ratio.low != 0.0 && signbit(ratio.high) != signbit(ratio.low))) {
        return true;
    }
    const x87_register_t inverse = register_divide(register_load(1.0), stored_determinant);
    for (int row = 0; row < 3; row++) {
        for (int column = 0; column < 3; column++) {
            const int i = (column + 1) % 3, j = (column + 2) % 3;
            const int k = (row + 1) % 3, l = (row + 2) % 3;
            x87_register_t a = register_product(input[i * 4 + k], input[j * 4 + l]);
            x87_register_t b = register_product(input[i * 4 + l], input[j * 4 + k]);
            if (row == 0 && column == 0) {
                a = register_load(register_store(first));
                b = register_load(register_store(last));
            }
            x87_register_t cofactor = (row + column) % 2 ? register_negate(register_subtract(b, a))
                                                         : register_subtract(a, b);
            output[row * 4 + column] = register_store(register_multiply(cofactor, inverse));
        }
    }
    for (int column = 0; column < 3; column++) {
        x87_register_t x = register_product(input[12], output[column]);
        x87_register_t y = register_product(input[13], output[4 + column]);
        x87_register_t z = register_product(input[14], output[8 + column]);
        const x87_register_t sum = column == 2 ? register_add(register_add(z, y), x)
                                               : register_add(register_add(y, x), z);
        output[12 + column] = register_store(register_negate(sum));
    }
    output[15] = 1.0f;
    return true;
}
