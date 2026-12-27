#ifndef NMO_MATH_H
#define NMO_MATH_H

#include "nmo_types.h"

#define NMO_MATH_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_MATH_API_TIER NMO_API_TIER_ADVANCED_C

/**
 * @file nmo_math.h
 * @brief VxMath-compatible mathematical types
 *
 * Provides basic mathematical types used in Virtools files:
 * - 2D/3D/4D vectors
 * - 4x4 matrices
 * - Quaternions
 * - Colors (RGBA float)
 *
 * These types match the memory layout of VxMath types from the
 * Virtools SDK for binary compatibility.
 */

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 2D vector
 */
typedef struct nmo_vector2 {
    float x, y;
} nmo_vector2_t;

/**
 * @brief 3D vector
 */
typedef struct nmo_vector {
    float x, y, z;
} nmo_vector_t;

/**
 * @brief 4D vector
 */
typedef struct nmo_vector4 {
    float x, y, z, w;
} nmo_vector4_t;

/**
 * @brief 4x4 matrix (row-major order)
 *
 * Memory layout:
 * m[0][0] m[0][1] m[0][2] m[0][3]
 * m[1][0] m[1][1] m[1][2] m[1][3]
 * m[2][0] m[2][1] m[2][2] m[2][3]
 * m[3][0] m[3][1] m[3][2] m[3][3]
 */
typedef struct nmo_matrix {
    float m[4][4];
} nmo_matrix_t;

/**
 * @brief Quaternion (x, y, z, w)
 */
typedef struct nmo_quaternion {
    float x, y, z, w;
} nmo_quaternion_t;

/**
 * @brief Euler angles (x, y, z)
 *
 * Matches CK2 parameter type CKPGUID_EULERANGLES memory layout (3 floats).
 */
typedef struct nmo_eulerangles {
    float x, y, z;
} nmo_eulerangles_t;

/**
 * @brief 2x2 matrix
 */
typedef struct nmo_matrix2 {
    float m[2][2];
} nmo_matrix2_t;

/**
 * @brief 3x3 matrix
 */
typedef struct nmo_matrix3 {
    float m[3][3];
} nmo_matrix3_t;

/**
 * @brief Bounding box (axis-aligned)
 */
typedef struct nmo_box {
    nmo_vector_t min;
    nmo_vector_t max;
} nmo_box_t;

/**
 * @brief 2D rectangle
 */
typedef struct nmo_rect {
    float left, top, right, bottom;
} nmo_rect_t;

/** Set an identity matrix. */
NMO_API void nmo_matrix_identity(nmo_matrix_t *matrix);
/** Return false for a singular matrix, leaving the destination unchanged. */
NMO_API bool nmo_matrix_try_inverse_affine(nmo_matrix_t *result, const nmo_matrix_t *matrix);
/** Invert an affine matrix. A singular matrix leaves the result unchanged. */
NMO_API void nmo_matrix_inverse_affine(nmo_matrix_t *result, const nmo_matrix_t *matrix);
/** Extract the rotation quaternion, normalizing the axes unless they are unit scaled. */
NMO_API nmo_quaternion_t nmo_matrix_rotation_quaternion(const nmo_matrix_t *matrix, bool unit);
/** Interpolate position and scale linearly and rotation by slerp, preserving both endpoints. */
NMO_API void nmo_matrix_interpolate(nmo_matrix_t *result, const nmo_matrix_t *first,
                                    const nmo_matrix_t *second, float step);
/** Transform a point or a direction. A direction does not include translation. */
NMO_API void nmo_vector_transform_point(nmo_vector_t *result, const nmo_matrix_t *matrix,
                                        const nmo_vector_t *point);
NMO_API void nmo_vector_transform_direction(nmo_vector_t *result, const nmo_matrix_t *matrix,
                                            const nmo_vector_t *direction);
NMO_API float nmo_vector_magnitude(const nmo_vector_t *vector);
/** Normalize in place. A zero vector is left unchanged. */
NMO_API void nmo_vector_normalize(nmo_vector_t *vector);
/** Normalize in place, dividing by the length even when it is zero. */
NMO_API void nmo_vector_normalize_unchecked(nmo_vector_t *vector);
NMO_API nmo_vector_t nmo_vector_cross(const nmo_vector_t *a, const nmo_vector_t *b);
/** Build a rotation matrix from an axis and an angle in radians. */
NMO_API void nmo_matrix_from_rotation(nmo_matrix_t *result, const nmo_vector_t *axis, float angle);
/** Convert between VxMath Euler angles in radians and a rotation matrix. */
NMO_API void nmo_matrix_from_euler(nmo_matrix_t *result, float ax, float ay, float az);
NMO_API void nmo_matrix_to_euler(const nmo_matrix_t *matrix, float *ax, float *ay, float *az);

/** Convert a quaternion to a VxMath row-major rotation matrix. */
NMO_API void nmo_matrix_from_quaternion(nmo_matrix_t *matrix,
                                        const nmo_quaternion_t *quaternion);

/** Shortest-arc interpolation; close inputs use the native unnormalized blend. */
NMO_API nmo_quaternion_t nmo_quaternion_slerp(float step,
                                              nmo_quaternion_t first,
                                              nmo_quaternion_t second);

#ifdef __cplusplus
}
#endif

#endif // NMO_MATH_H
