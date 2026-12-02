/** @file nmo_rotation.h Rotation matrix to quaternion conversion helper. */

#ifndef NMO_CORE_ROTATION_PUBLIC_H
#define NMO_CORE_ROTATION_PUBLIC_H

#include "nmo_types.h"

#include <math.h>

#define NMO_ROTATION_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ROTATION_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/* VxQuaternion::FromMatrix with MatIsUnit. Use the supplied rows directly
 * and store the four components as floats before passing them to a caller. */
static inline void nmo_quaternion_from_rotation_rows(const float matrix[3][3], float q[4])
{
    const double trace = (double)matrix[1][1] + matrix[2][2] + matrix[0][0];
    if (trace >= 0) {
        const double root = sqrt(trace + 1), factor = 0.5 / root;
        q[3] = (float)(root * 0.5);
        q[0] = (float)(((double)matrix[2][1] - matrix[1][2]) * factor);
        q[1] = (float)(((double)matrix[0][2] - matrix[2][0]) * factor);
        q[2] = (float)(((double)matrix[1][0] - matrix[0][1]) * factor);
    } else {
        int i = matrix[1][1] > matrix[0][0] ? 1 : 0;
        if (matrix[2][2] > matrix[i][i]) i = 2;
        const int j = (i + 1) % 3, k = (j + 1) % 3;
        const double root = sqrt(((double)matrix[i][i] - ((double)matrix[k][k] + matrix[j][j])) + 1);
        const double factor = 0.5 / root;
        q[i] = (float)(root * 0.5);
        q[j] = (float)(((double)matrix[j][i] + matrix[i][j]) * factor);
        q[k] = (float)(((double)matrix[k][i] + matrix[i][k]) * factor);
        q[3] = (float)(((double)matrix[k][j] - matrix[j][k]) * factor);
    }
}

#ifdef __cplusplus
}
#endif

#endif /* NMO_CORE_ROTATION_PUBLIC_H */
