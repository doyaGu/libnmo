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
