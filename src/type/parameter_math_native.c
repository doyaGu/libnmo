#include "parameter_math.h"

#include <math.h>

float nmo_param_add(float a, float b)
{
    return a + b;
}

float nmo_param_subtract(float a, float b)
{
    return a - b;
}

float nmo_param_multiply(float a, float b)
{
    return a * b;
}

float nmo_param_divide(float a, float b)
{
    return a / b;
}

float nmo_param_scale(float value, float factor)
{
    return value * factor;
}

float nmo_param_mixed_difference(double a, double b)
{
    return (float)(a - b);
}

float nmo_param_mixed_product(int32_t integer, float real)
{
    return (float)((double)integer * real);
}

float nmo_param_mixed_quotient(double a, double b)
{
    return (float)(a / b);
}

float nmo_param_negate(float value)
{
    return -value;
}

float nmo_param_absolute(float value)
{
    return fabsf(value);
}

float nmo_param_sqrt(float value)
{
    return sqrtf(value);
}

float nmo_param_asin(float value)
{
    return asinf(value);
}

float nmo_param_acos(float value)
{
    return acosf(value);
}

float nmo_param_sin(float value)
{
    return sinf(value);
}

float nmo_param_cos(float value)
{
    return cosf(value);
}

float nmo_param_tan(float value)
{
    return tanf(value);
}

float nmo_param_atan2(float y, float x)
{
    return atan2f(y, x);
}

bool nmo_param_inverse_matrix_x87(const float input[16], float output[16])
{
    (void)input;
    (void)output;
    return false;
}
