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

bool nmo_matrix_try_inverse_affine(nmo_matrix_t *result, const nmo_matrix_t *a)
{
    const float(*m)[4] = a->m;
    /* Vx3DInverseMatrix rounds the first triple product and saves the
       determinant and inverse basis as floats before computing translation. */
    const double first = (double)m[1][1] * m[2][2];
    const double last = (double)m[1][2] * m[2][1];
    const double terms[] = {
        (float)(first * m[0][0]),
        (double)m[1][2] * m[2][0] * m[0][1],
        (double)m[0][2] * m[1][0] * m[2][1],
        -(double)m[0][2] * m[2][0] * m[1][1],
        -(double)m[1][0] * m[2][2] * m[0][1],
        -last * m[0][0]
    };
    double positive = 0.0, negative = 0.0;
    for (int i = 0; i < 6; ++i) {
        if (terms[i] < 0) negative += terms[i];
        else positive += terms[i];
    }
    /* Check rank before relying on the compatibility rounding. Rounding just
       one product can leave a nonzero residual even for identical rows. */
    const double wide = first * m[0][0] + terms[1] + terms[2] + terms[3] + terms[4] + terms[5];
    const double tolerance = (positive - negative) * 1.0e-15;
    const float determinant = (float)(positive + negative);
    if (!isfinite(determinant) || determinant == 0.0f ||
        fabs(wide) < tolerance || fabs(determinant) < tolerance) return false;
    const double reciprocal = 1.0 / determinant;
    nmo_matrix_t temp;
    nmo_matrix_identity(&temp);
    for (int column = 0; column < 3; column++) {
        const int i = (column + 1) % 3, j = (column + 2) % 3;
        for (int row = 0; row < 3; row++) {
            const int k = (row + 1) % 3, l = (row + 2) % 3;
            const double cofactor = row == 0 && column == 0
                ? (double)(float)first - (float)last
                /* The odd ones are negated after the subtraction, which gives a
                   zero its sign. */
                : (row + column) & 1
                    ? -((double)m[i][l] * m[j][k] - (double)m[i][k] * m[j][l])
                    : (double)m[i][k] * m[j][l] - (double)m[i][l] * m[j][k];
            temp.m[row][column] = (float)(cofactor * reciprocal);
        }
        const double x = (double)m[3][0] * temp.m[0][column];
        const double y = (double)m[3][1] * temp.m[1][column];
        const double z = (double)m[3][2] * temp.m[2][column];
        temp.m[3][column] = (float)-(column == 2 ? (z + y) + x : (y + x) + z);
    }
    *result = temp;
    return true;
}

void nmo_matrix_inverse_affine(nmo_matrix_t *result, const nmo_matrix_t *a)
{
    (void)nmo_matrix_try_inverse_affine(result, a);
}

void nmo_vector_transform_point(nmo_vector_t *result, const nmo_matrix_t *m, const nmo_vector_t *v)
{
    const float x = v->x, y = v->y, z = v->z;
    float out[3];
    for (int c = 0; c < 3; c++) {
        out[c] = (x * m->m[0][c] + y * m->m[1][c] + z * m->m[2][c] + m->m[3][c]);
    }
    result->x = out[0];
    result->y = out[1];
    result->z = out[2];
}

void nmo_vector_transform_direction(nmo_vector_t *result, const nmo_matrix_t *m, const nmo_vector_t *v)
{
    const float x = v->x, y = v->y, z = v->z;
    float out[3];
    for (int c = 0; c < 3; c++) {
        out[c] = (x * m->m[0][c] + y * m->m[1][c] + z * m->m[2][c]);
    }
    result->x = out[0];
    result->y = out[1];
    result->z = out[2];
}

float nmo_vector_magnitude(const nmo_vector_t *v)
{
    const double x = v->x, y = v->y, z = v->z;
    /* VxMath stores the squared length before taking the square root. */
    const float square = (float)((x * x + y * y) + z * z);
    return sqrtf(square);
}

void nmo_vector_normalize(nmo_vector_t *v)
{
    const double x = v->x, y = v->y, z = v->z;
    const double sum = (x * x + y * y) + z * z;
    const float square = (float)sum;
    if (square > 0.0f && isfinite(square)) {
        const float inverse = (float)(1.0 / sqrt((double)square));
        v->x *= inverse;
        v->y *= inverse;
        v->z *= inverse;
    } else if (sum > 0.0 && isfinite(sum)) {
        /* A finite axis can overflow or underflow a float squared length. */
        const double length = sqrt(sum);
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
    /* Vx3DMatrixFromEulerAngles stores every sine and cosine as a float but
       the cosine of az, which stays in its register. The last sums are wide. */
    float cx = 1.0f, sx = 0.0f, cy = 1.0f, sy = 0.0f, sz = 0.0f;
    double cz = 1.0;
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
        cz = cos(az);
    }
    const float cxcz = (float)(cx * cz), cxsz = cx * sz, sxcz = (float)(sx * cz), sxsz = sx * sz;
    nmo_matrix_identity(result);
    result->m[0][0] = (float)(cz * cy);
    result->m[0][1] = sz * cy;
    result->m[0][2] = -sy;
    result->m[1][0] = (float)((double)sxcz * sy - cxsz);
    result->m[1][1] = (float)((double)sxsz * sy + cxcz);
    result->m[1][2] = sx * cy;
    result->m[2][0] = (float)((double)cxcz * sy + sxsz);
    result->m[2][1] = (float)((double)cxsz * sy - sxcz);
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

/* Vx3DNormalizeRotationRows: rows 0 and 1 to unit length (wide), row 2 their cross product */
static void normalize_rotation_rows(const float m[4][4], float out[3][3])
{
    for (int r = 0; r < 2; r++) {
        const double inverse = 1.0 / sqrt(((double)m[r][0] * m[r][0] + (double)m[r][1] * m[r][1]) +
                                          (double)m[r][2] * m[r][2]);
        for (int c = 0; c < 3; c++) {
            out[r][c] = (float)(m[r][c] * inverse);
        }
    }
    out[2][0] = (float)((double)out[1][2] * out[0][1] - (double)out[0][2] * out[1][1]);
    out[2][1] = (float)((double)out[0][2] * out[1][0] - (double)out[0][0] * out[1][2]);
    out[2][2] = (float)((double)out[0][0] * out[1][1] - (double)out[1][0] * out[0][1]);
}

/* VxQuaternion::FromMatrix of a unit rotation, with wide intermediates */
static void quaternion_from_rows(const float m[3][3], float q[4])
{
    const double trace = (double)m[1][1] + m[2][2] + m[0][0];
    if (trace >= 0.0) {
        const double root = sqrt(trace + 1.0), s = 0.5 / root;
        q[3] = (float)(root * 0.5);
        q[0] = (float)(((double)m[2][1] - m[1][2]) * s);
        q[1] = (float)(((double)m[0][2] - m[2][0]) * s);
        q[2] = (float)(((double)m[1][0] - m[0][1]) * s);
        return;
    }
    int i = 0;
    if (m[1][1] > m[0][0]) {
        i = 1;
    }
    if (m[2][2] > m[i][i]) {
        i = 2;
    }
    static const int next[3] = {1, 2, 0};
    const int j = next[i], k = next[j];
    const double root = sqrt((m[i][i] - ((double)m[k][k] + m[j][j])) + 1.0), s = 0.5 / root;
    q[i] = (float)(root * 0.5);
    q[j] = (float)(((double)m[j][i] + m[i][j]) * s);
    q[k] = (float)(((double)m[k][i] + m[i][k]) * s);
    q[3] = (float)(((double)m[k][j] - m[j][k]) * s);
}

/* VxQuaternion::FromMatrix(Mat, MatIsUnit, TRUE) */
nmo_quaternion_t nmo_matrix_rotation_quaternion(const nmo_matrix_t *matrix, bool unit)
{
    float rows[3][3], q[4];
    const float (*m)[4] = matrix->m;
    if (unit) {
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 3; c++) {
                rows[r][c] = m[r][c];
            }
        }
    } else {
        normalize_rotation_rows(m, rows);
    }
    quaternion_from_rows((const float (*)[3])rows, q);
    return (nmo_quaternion_t){q[0], q[1], q[2], q[3]};
}

/*
 * Vx3DInterpolateMatrix (Vx3DInterpolateMatrixNoScale, which interpolates the
 * scale too): each matrix as a rotation, a position and a scale by rows, the
 * rotation slerped and the others linear, the ends kept as they are.
 */
void nmo_matrix_interpolate(nmo_matrix_t *result, const nmo_matrix_t *first, const nmo_matrix_t *second, float step)
{
    const float (*a)[4] = first->m;
    const float (*c)[4] = second->m;
    float (*r)[4] = result->m;
    if (step == 0.0f) {
        memcpy(r, a, 16 * sizeof(float));
        return;
    }
    if (step == 1.0f) {
        memcpy(r, c, 16 * sizeof(float));
        return;
    }
    const float(*ends[2])[4] = {a, c};
    float q[2][4], position[2][3], scale[2][3];
    for (int e = 0; e < 2; e++) {
        float rows[3][3];
        normalize_rotation_rows(ends[e], rows);
        quaternion_from_rows((const float (*)[3])rows, q[e]);
        for (int i = 0; i < 3; i++) {
            position[e][i] = ends[e][3][i];
            scale[e][i] = (float)(((double)rows[i][0] * ends[e][i][0] +
                                   (double)rows[i][1] * ends[e][i][1]) +
                                  (double)rows[i][2] * ends[e][i][2]);
        }
    }
    float rotation[4];
    const nmo_quaternion_t p0 = {q[0][0], q[0][1], q[0][2], q[0][3]};
    const nmo_quaternion_t p1 = {q[1][0], q[1][1], q[1][2], q[1][3]};
    const nmo_quaternion_t interpolated = nmo_quaternion_slerp(step, p0, p1);
    memcpy(rotation, &interpolated, sizeof(rotation));
    float p[3], sc[3];
    for (int i = 0; i < 3; i++) {
        p[i] = (float)((double)position[0][i] + ((double)position[1][i] - position[0][i]) * step);
        sc[i] = (float)((double)scale[0][i] + ((double)scale[1][i] - scale[0][i]) * step);
    }
    const double length = sqrt((((double)rotation[0] * rotation[0] + (double)rotation[1] * rotation[1]) +
                                (double)rotation[2] * rotation[2]) +
                               (double)rotation[3] * rotation[3]);
    if (length == 0.0) {
        rotation[0] = rotation[1] = rotation[2] = 0.0f;
        rotation[3] = 1.0f;
    } else {
        for (int i = 0; i < 4; i++) {
            rotation[i] = (float)(rotation[i] / length);
        }
    }
    const double x = rotation[0], y = rotation[1], z = rotation[2], w = rotation[3];
    const double xx = x * x, yy = y * y, zz = z * z, ww = w * w, xy = y * x, wz = w * z;
    const float xz = (float)(z * x), wx = (float)(w * x), yz = (float)(z * y), wy = (float)(w * y);
    memset(r, 0, 16 * sizeof(float));
    r[3][3] = 1.0f;
    r[0][0] = (float)(ww + xx - yy - zz);
    r[0][1] = (float)(2 * xy - 2 * wz);
    r[0][2] = 2 * wy + 2 * xz;
    r[1][0] = (float)(2 * wz + 2 * xy);
    r[1][1] = (float)(ww - xx + yy - zz);
    r[1][2] = 2 * yz - 2 * wx;
    r[2][0] = 2 * xz - 2 * wy;
    r[2][1] = 2 * yz + 2 * wx;
    r[2][2] = (float)(ww - xx - yy + zz);
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            r[i][j] *= sc[i];
        }
        r[3][i] = p[i];
    }
}
