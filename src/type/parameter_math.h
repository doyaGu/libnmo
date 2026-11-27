#ifndef NMO_PARAMETER_MATH_H
#define NMO_PARAMETER_MATH_H

#include <stdbool.h>
#include <stdint.h>

/* Arithmetic on sampled parameter values. The build selects one implementation.
 * Mixed arithmetic keeps the integer input exact up to the operation. */
float nmo_param_add(float a, float b);
float nmo_param_subtract(float a, float b);
float nmo_param_multiply(float a, float b);
float nmo_param_divide(float a, float b);
float nmo_param_scale(float value, float factor);
float nmo_param_mixed_difference(double a, double b);
float nmo_param_mixed_product(int32_t integer, float real);
float nmo_param_mixed_quotient(double a, double b);
float nmo_param_negate(float value);
float nmo_param_absolute(float value);
float nmo_param_sqrt(float value);
float nmo_param_asin(float value);
float nmo_param_acos(float value);
float nmo_param_sin(float value);
float nmo_param_cos(float value);
float nmo_param_tan(float value);
float nmo_param_atan2(float y, float x);
bool nmo_param_inverse_matrix_x87(const float input[16], float output[16]);

#endif
