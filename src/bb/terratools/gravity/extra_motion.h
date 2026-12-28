/** @file extra_motion.h Paths of a TT Extra pickup's small balls.
 *
 * TT_Gravity_RT.dll keeps its intermediate values in x87 registers. Here they
 * are doubles, rounded to float only where the DLL stores them. The paths
 * decide the frame in which each ball is collected. */

#ifndef NMO_BB_TT_EXTRA_MOTION_H
#define NMO_BB_TT_EXTRA_MOTION_H

#include "core/nmo_math.h"

#include <math.h>

/** Squared distance, never stored before it is compared (0x10002360). */
static inline double extra_distance2(const nmo_vector_t *a, const nmo_vector_t *b)
{
    const double x = (double)b->x - a->x, y = (double)b->y - a->y, z = (double)b->z - a->z;
    return (z * z + y * y) + x * x;
}

/** Put an idle ball back at distance 2 from the center (0x100027a5). */
static inline void extra_to_orbit(nmo_vector_t *p)
{
    const double px = p->x, py = p->y, pz = p->z;
    const double length = sqrt((pz * pz + py * py) + px * px);
    if (!(length < 2.0 || length > 2.0)) {
        return; /* a NaN leaves the position alone too */
    }
    /* The halves of x and y are stored before they are doubled, that of z is not. */
    const double inverse = 1.0 / length;
    const float x = (float)(inverse * px), y = (float)(py * inverse);
    const double z = inverse * pz;
    p->x = x + x;
    p->y = y + y;
    p->z = (float)(z + z);
}

/** One coordinate of a ball flying off; away is its distance from the origin (0x100029a5). */
static inline float extra_fly(float position, float old, double away, float damping, float force)
{
    return (float)((((double)position - old) * damping + away * force) + position);
}

/** The DLL stores the distances from away for y and z, not for x. */
static inline nmo_vector_t extra_flight(nmo_vector_t pos, nmo_vector_t old, nmo_vector_t away,
                                        float damping, float force)
{
    const float away_y = pos.y - away.y, away_z = pos.z - away.z;
    nmo_vector_t next = {extra_fly(pos.x, old.x, (double)pos.x - away.x, damping, force),
                         extra_fly(pos.y, old.y, away_y, damping, force),
                         extra_fly(pos.z, old.z, away_z, damping, force)};
    return next;
}

/** One coordinate of a ball chasing the player (0x10002d35). */
static inline float extra_chase(float target, float position, float old, float force, float time,
                                float damping)
{
    return (float)(((((double)target - position) * force) * time +
                    ((double)position - old) * damping) + position);
}

#endif /* NMO_BB_TT_EXTRA_MOTION_H */
