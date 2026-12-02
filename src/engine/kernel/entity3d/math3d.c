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
    for (int i = 0; i < 4; i++) {
        const double b0 = b->m[i][0], b1 = b->m[i][1], b2 = b->m[i][2];
        for (int j = 0; j < 3; j++) {
            temp.m[i][j] = (float)((double)a->m[0][j] * b0 + (double)a->m[1][j] * b1 +
                                   (double)a->m[2][j] * b2 + (i == 3 ? a->m[3][j] : 0.0));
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

/* VxMath's free Magnitude stores the squared length before taking its root. */
float eng_vector_magnitude_rounded_square(const eng_vector_t *v)
{
    const long double x = v->x, y = v->y, z = v->z;
    const float square = (float)(((x * x) + (y * y)) + (z * z));
    return sqrtf(square);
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

