/**
 * @file math3d.c
 * @brief VxMath matrix and vector wrappers for 3D entities.
 */

#include "transform_internal.h"

void eng_matrix_identity(eng_matrix_t *m)
{
    nmo_matrix_identity(m);
}

void eng_matrix_multiply4(eng_matrix_t *result, const eng_matrix_t *a, const eng_matrix_t *b)
{
    eng_matrix_t product = {{{0.0f}}};
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++)
        product.m[r][c] = (float)((double)b->m[r][0]*a->m[0][c]+(double)b->m[r][1]*a->m[1][c]+(double)b->m[r][2]*a->m[2][c]+(double)b->m[r][3]*a->m[3][c]);
    *result = product;
}

/* Vx3DMultiplyMatrix: a * b, b applied first; the affine part only. */
void eng_matrix_multiply(eng_matrix_t *result, const eng_matrix_t *a, const eng_matrix_t *b)
{
    eng_matrix_t temp;
    /* Vx3DMultiplyMatrix uses scalar temporaries for aliased matrices,
       but rounds each lane of the non-aliasing vector path to float. */
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 3; j++) {
            if (result == a || result == b) {
                const double x = (double)a->m[0][j] * b->m[i][0];
                const double y = (double)a->m[1][j] * b->m[i][1];
                const double z = (double)a->m[2][j] * b->m[i][2];
                const double sum = (i == 0) != (j == 0) ? (y + z) + x : (x + z) + y;
                temp.m[i][j] = (float)(i == 3 ? sum + a->m[3][j] : sum);
            } else {
                const float x = a->m[0][j] * b->m[i][0];
                const float y = a->m[1][j] * b->m[i][1];
                const float z = a->m[2][j] * b->m[i][2];
                temp.m[i][j] = i == 3 ? (z + a->m[3][j]) + (x + y) : (x + y) + z;
            }
        }
    }
    temp.m[0][3] = temp.m[1][3] = temp.m[2][3] = 0.0f;
    temp.m[3][3] = 1.0f;
    *result = temp;
}

/* Vx3DInverseMatrix: the inverse of an affine matrix; unchanged when it has none. */
void eng_matrix_inverse(eng_matrix_t *result, const eng_matrix_t *a)
{
    nmo_matrix_inverse_affine(result, a);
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

