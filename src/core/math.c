#include "core/nmo_math.h"

#include <float.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

void nmo_matrix_identity(nmo_matrix_t *m)
{
    memset(m, 0, sizeof(*m));
    m->m[0][0] = m->m[1][1] = m->m[2][2] = m->m[3][3] = 1.0f;
}

void nmo_matrix_inverse_affine(nmo_matrix_t *result, const nmo_matrix_t *a)
{
    const float(*m)[4] = a->m;
    const double determinant = (double)m[0][0] * ((double)m[1][1] * m[2][2] - (double)m[1][2] * m[2][1]) +
                               (double)m[0][1] * ((double)m[1][2] * m[2][0] - (double)m[1][0] * m[2][2]) +
                               (double)m[0][2] * ((double)m[1][0] * m[2][1] - (double)m[1][1] * m[2][0]);
    if (determinant == 0.0) {
        return;
    }
    double linear[3][3];
    for (int row = 0; row < 3; row++) {
        for (int column = 0; column < 3; column++) {
            const int i = (column + 1) % 3, j = (column + 2) % 3;
            const int k = (row + 1) % 3, l = (row + 2) % 3;
            linear[row][column] =
                ((double)m[i][k] * m[j][l] - (double)m[i][l] * m[j][k]) / determinant;
        }
    }
    nmo_matrix_t temp;
    nmo_matrix_identity(&temp);
    for (int column = 0; column < 3; column++) {
        for (int row = 0; row < 3; row++) {
            temp.m[row][column] = (float)linear[row][column];
        }
        const double translation = m[3][0] * linear[0][column] + m[3][1] * linear[1][column] +
                                   m[3][2] * linear[2][column];
        temp.m[3][column] = (float)-translation;
    }
    *result = temp;
}

void nmo_vector_transform_point(nmo_vector_t *result, const nmo_matrix_t *m, const nmo_vector_t *v)
{
    const double x = v->x, y = v->y, z = v->z;
    float out[3];
    for (int c = 0; c < 3; c++) {
        out[c] = (float)(x * m->m[0][c] + y * m->m[1][c] + z * m->m[2][c] + m->m[3][c]);
    }
    result->x = out[0];
    result->y = out[1];
    result->z = out[2];
}

void nmo_vector_transform_direction(nmo_vector_t *result, const nmo_matrix_t *m, const nmo_vector_t *v)
{
    const double x = v->x, y = v->y, z = v->z;
    float out[3];
    for (int c = 0; c < 3; c++) {
        out[c] = (float)(x * m->m[0][c] + y * m->m[1][c] + z * m->m[2][c]);
    }
    result->x = out[0];
    result->y = out[1];
    result->z = out[2];
}

float nmo_vector_magnitude(const nmo_vector_t *v)
{
    const double x = v->x, y = v->y, z = v->z;
    return (float)sqrt((x * x + y * y) + z * z);
}

void nmo_vector_normalize(nmo_vector_t *v)
{
    const double x = v->x, y = v->y, z = v->z;
    const double square = (x * x + y * y) + z * z;
    if (square > 0.0) {
        const double length = sqrt(square);
        v->x = (float)(x / length);
        v->y = (float)(y / length);
        v->z = (float)(z / length);
    }
}

nmo_vector_t nmo_vector_cross(const nmo_vector_t *a, const nmo_vector_t *b)
{
    nmo_vector_t r = {a->y * b->z - a->z * b->y, a->z * b->x - a->x * b->z,
                      a->x * b->y - a->y * b->x};
    return r;
}

void nmo_matrix_from_rotation(nmo_matrix_t *result, const nmo_vector_t *axis, float angle)
{
    const float s = (float)sin(angle), c = (float)cos(angle);
    const float t = 1.0f - c;
    const double inverse = 1.0 / sqrt((double)axis->x * axis->x + (double)axis->y * axis->y +
                                      (double)axis->z * axis->z);
    const float x = (float)(axis->x * inverse), y = (float)(axis->y * inverse),
                z = (float)(axis->z * inverse);
    const float xx = x * x, yy = y * y, zz = z * z;
    const float xyt = x * y * t, xzt = x * z * t, yzt = y * z * t;
    const float xs = x * s, ys = y * s, zs = z * s;
    nmo_matrix_identity(result);
    result->m[0][0] = (1.0f - xx) * c + xx;
    result->m[0][1] = xyt - zs;
    result->m[0][2] = xzt + ys;
    result->m[1][0] = xyt + zs;
    result->m[1][1] = (1.0f - yy) * c + yy;
    result->m[1][2] = yzt - xs;
    result->m[2][0] = xzt - ys;
    result->m[2][1] = yzt + xs;
    result->m[2][2] = (1.0f - zz) * c + zz;
}

void nmo_matrix_from_euler(nmo_matrix_t *result, float ax, float ay, float az)
{
    float cx = 1.0f, sx = 0.0f, cy = 1.0f, sy = 0.0f, cz = 1.0f, sz = 0.0f;
    if (!(fabsf(ax) <= 1e-8f)) {
        sx = (float)sin(ax);
        cx = (float)cos(ax);
    }
    if (!(fabsf(ay) <= 1e-8f)) {
        sy = (float)sin(ay);
        cy = (float)cos(ay);
    }
    if (!(fabsf(az) <= 1e-8f)) {
        sz = (float)sin(az);
        cz = (float)cos(az);
    }
    const float cxcz = cx * cz, cxsz = cx * sz, sxcz = sx * cz, sxsz = sx * sz;
    volatile float sxcz_sin_y = sxcz * sy, sxsz_sin_y = sxsz * sy;
    volatile float cxcz_sin_y = cxcz * sy, cxsz_sin_y = cxsz * sy;
    nmo_matrix_identity(result);
    result->m[0][0] = cz * cy;
    result->m[0][1] = sz * cy;
    result->m[0][2] = -sy;
    result->m[1][0] = sxcz_sin_y - cxsz;
    result->m[1][1] = sxsz_sin_y + cxcz;
    result->m[1][2] = sx * cy;
    result->m[2][0] = cxcz_sin_y + sxsz;
    result->m[2][1] = cxsz_sin_y - sxcz;
    result->m[2][2] = cx * cy;
}

void nmo_matrix_to_euler(const nmo_matrix_t *m, float *ax, float *ay, float *az)
{
    const float m00 = m->m[0][0], m01 = m->m[0][1], m02 = m->m[0][2];
    const float m12 = m->m[1][2], m22 = m->m[2][2], m21 = m->m[2][1], m11 = m->m[1][1];
    const double magnitude = sqrt((double)m00 * m00 + (double)m01 * m01);
    if (!(magnitude > 16.0f * FLT_EPSILON)) {
        *ax = atan2f(-m21, m11);
        *ay = (float)atan2(-(double)m02, magnitude);
        *az = 0.0f;
    } else {
        *ax = atan2f(m12, m22);
        *ay = (float)atan2(-(double)m02, magnitude);
        *az = atan2f(m01, m00);
    }
}

void nmo_vector_normalize_unchecked(nmo_vector_t *v)
{
    const double x = v->x, y = v->y, z = v->z;
    const double length = sqrt((x * x + y * y) + z * z);
    *v = (nmo_vector_t){(float)(x / length), (float)(y / length), (float)(z / length)};
}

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
