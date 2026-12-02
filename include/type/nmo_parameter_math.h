/** @file nmo_parameter_math.h Stock parameter arithmetic and trigonometry primitives. */

#ifndef NMO_TYPE_PARAMETER_MATH_H
#define NMO_TYPE_PARAMETER_MATH_H

#include "nmo_types.h"

#include <stdbool.h>
#include <stdint.h>

#define NMO_PARAMETER_MATH_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_PARAMETER_MATH_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

NMO_API float nmo_param_add(float a, float b);
NMO_API float nmo_param_subtract(float a, float b);
NMO_API float nmo_param_multiply(float a, float b);
NMO_API float nmo_param_divide(float a, float b);
NMO_API float nmo_param_scale(float value, float factor);
NMO_API float nmo_param_mixed_difference(double a, double b);
NMO_API float nmo_param_mixed_product(int32_t integer, float real);
NMO_API float nmo_param_mixed_quotient(double a, double b);
NMO_API float nmo_param_negate(float value);
NMO_API float nmo_param_absolute(float value);
NMO_API float nmo_param_sqrt(float value);
NMO_API float nmo_param_asin(float value);
NMO_API float nmo_param_acos(float value);
NMO_API float nmo_param_sin(float value);
NMO_API float nmo_param_cos(float value);
NMO_API float nmo_param_tan(float value);
NMO_API float nmo_param_atan2(float y, float x);
NMO_API bool nmo_param_inverse_matrix_x87(const float input[16], float output[16]);

#ifdef __cplusplus
}
#endif

#endif /* NMO_TYPE_PARAMETER_MATH_H */
