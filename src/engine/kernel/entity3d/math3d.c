/**
 * @file math3d.c
 * @brief VxMath matrix and vector wrappers for 3D entities.
 */

#include "transform_internal.h"

#include <math.h>

void eng_matrix_identity(eng_matrix_t *m)
{
    nmo_matrix_identity(m);
}

void eng_matrix_multiply4(eng_matrix_t *result, const eng_matrix_t *a, const eng_matrix_t *b)
{
    eng_matrix_t product;
    /* Vx3DMultiplyMatrix4 adds pairs, each step a float. */
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            const float x = a->m[0][c] * b->m[r][0], y = a->m[1][c] * b->m[r][1];
            const float z = a->m[2][c] * b->m[r][2], w = a->m[3][c] * b->m[r][3];
            product.m[r][c] = (x + y) + (z + w);
        }
    }
    *result = product;
}

/* Vx3DMultiplyMatrix: a * b, b applied first; the affine part only. */
void eng_matrix_multiply(eng_matrix_t *result, const eng_matrix_t *a, const eng_matrix_t *b)
{
    eng_matrix_t temp;
    /* Vx3DMultiplyMatrix uses scalar temporaries for aliased matrices,
       but rounds each lane of the non-aliasing vector path to float. That
       path has four lanes and replaces only [3][3], so the zeros of the
       fourth column can be negative. */
    if (result == a || result == b) {
        for (int i = 0; i < 4; i++) {
            for (int j = 0; j < 3; j++) {
                const double x = (double)a->m[0][j] * b->m[i][0];
                const double y = (double)a->m[1][j] * b->m[i][1];
                const double z = (double)a->m[2][j] * b->m[i][2];
                const double sum = (i == 0) != (j == 0) ? (y + z) + x : (x + z) + y;
                temp.m[i][j] = (float)(i == 3 ? sum + a->m[3][j] : sum);
            }
        }
        temp.m[0][3] = temp.m[1][3] = temp.m[2][3] = 0.0f;
    } else {
        for (int i = 0; i < 4; i++) {
            for (int j = 0; j < 4; j++) {
                const float x = a->m[0][j] * b->m[i][0];
                const float y = a->m[1][j] * b->m[i][1];
                const float z = a->m[2][j] * b->m[i][2];
                temp.m[i][j] = i == 3 ? (z + a->m[3][j]) + (x + y) : (x + y) + z;
            }
        }
    }
    temp.m[3][3] = 1.0f;
    *result = temp;
}

bool eng_matrix_inverse(eng_matrix_t *result, const eng_matrix_t *a)
{
    if (nmo_matrix_try_inverse_affine(result, a)) return true;
    eng_matrix_identity(result);
    return false;
}

/* Vx3DMultiplyMatrixVector: a point through the matrix. */
void eng_vector_transform(eng_vector_t *result, const eng_matrix_t *m, const eng_vector_t *v)
{
    nmo_vector_transform_point(result, m, v);
}

/* Vx3DRotateVector: a direction through the matrix (no translation). */
void eng_vector_rotate(eng_vector_t *result, const eng_matrix_t *m, const eng_vector_t *v)
{
    nmo_vector_transform_direction(result, m, v);
}

/* VxVector::Normalize: unchanged when it has no length. */
void eng_vector_normalize(eng_vector_t *v)
{
    nmo_vector_normalize(v);
}

eng_vector_t eng_vector_cross(const eng_vector_t *a, const eng_vector_t *b)
{
    return nmo_vector_cross(a, b);
}

/* Vx3DMatrixFromRotation: a rotation of `angle` radians about `axis`. */
void eng_matrix_from_rotation(eng_matrix_t *result, const eng_vector_t *axis, float angle)
{
    nmo_matrix_from_rotation(result, axis, angle);
}

/* Vx3DMatrixFromEulerAngles */
void eng_matrix_from_euler(eng_matrix_t *result, float ax, float ay, float az)
{
    nmo_matrix_from_euler(result, ax, ay, az);
}

/* Vx3DMatrixToEulerAngles */
void eng_matrix_to_euler(const eng_matrix_t *m, float *ax, float *ay, float *az)
{
    nmo_matrix_to_euler(m, ax, ay, az);
}

/* VxBbox::TransformFrom: the world-aligned box of a box through a matrix. The
   extent is halved before the products, and the center adds Y, X, then Z. */
void eng_box_transform(const eng_matrix_t *m, const eng_vector_t *min, const eng_vector_t *max,
                       eng_vector_t *out_min, eng_vector_t *out_max)
{
    const float center[3] = {(min->x + max->x) * 0.5f, (min->y + max->y) * 0.5f, (min->z + max->z) * 0.5f};
    const float half[3] = {(min->x - max->x) * 0.5f, (min->y - max->y) * 0.5f, (min->z - max->z) * 0.5f};
    float low[3], high[3];
    for (int c = 0; c < 3; c++) {
        const float world = ((m->m[3][c] + center[1] * m->m[1][c]) + center[0] * m->m[0][c]) +
                            center[2] * m->m[2][c];
        const float extent = (fabsf(half[0] * m->m[0][c]) + fabsf(half[1] * m->m[1][c])) +
                             fabsf(half[2] * m->m[2][c]);
        low[c] = world - extent;
        high[c] = world + extent;
    }
    *out_min = (eng_vector_t){low[0], low[1], low[2]};
    *out_max = (eng_vector_t){high[0], high[1], high[2]};
}
