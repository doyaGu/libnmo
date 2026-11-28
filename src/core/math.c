#include "core/nmo_math.h"

#include <math.h>
#include <stddef.h>

void nmo_matrix_from_quaternion(nmo_matrix_t *matrix,
                                const nmo_quaternion_t *quaternion)
{
    if (matrix == NULL || quaternion == NULL) {
        return;
    }

    const double x = quaternion->x;
    const double y = quaternion->y;
    const double z = quaternion->z;
    const double w = quaternion->w;
    const double factor = 2.0 / (x * x + y * y + z * z + w * w);

    *matrix = (nmo_matrix_t){{
        {(float)(1.0 - factor * (y * y + z * z)),
         (float)(factor * (x * y - w * z)),
         (float)(factor * (x * z + w * y)), 0.0f},
        {(float)(factor * (x * y + w * z)),
         (float)(1.0 - factor * (x * x + z * z)),
         (float)(factor * (y * z - w * x)), 0.0f},
        {(float)(factor * (x * z - w * y)),
         (float)(factor * (y * z + w * x)),
         (float)(1.0 - factor * (x * x + y * y)), 0.0f},
        {0.0f, 0.0f, 0.0f, 1.0f},
    }};
}

static float weighted_component(float first, double first_weight,
                                float second, double second_weight)
{
    volatile double left = first * first_weight;
    volatile double right = second * second_weight;
    return (float)(left + right);
}

nmo_quaternion_t nmo_quaternion_slerp(float step, nmo_quaternion_t first,
                                      nmo_quaternion_t second)
{
    const double t = step;
    const double dot = (((double)first.z * second.z + (double)first.y * second.y) +
                        (double)first.x * second.x) +
                       (double)first.w * second.w;
    const double sign = dot < 0.0 ? -1.0 : 1.0;
    const double cosine = dot < 0.0 ? -dot : dot;
    double first_weight = 1.0 - t;
    double second_weight = sign * t;
    if (cosine < 0.99) {
        const double angle = acos(cosine);
        const double inverse = 1.0 / sin(angle);
        first_weight = sin((1.0 - t) * angle) * inverse;
        second_weight = sign * sin(t * angle) * inverse;
    }
    return (nmo_quaternion_t){
        weighted_component(first.x, first_weight, second.x, second_weight),
        weighted_component(first.y, first_weight, second.y, second_weight),
        weighted_component(first.z, first_weight, second.z, second_weight),
        weighted_component(first.w, first_weight, second.w, second_weight),
    };
}
