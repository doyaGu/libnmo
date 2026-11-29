/** @file nmo_engine_curve.h Live 3D curve state and control-point edits. */

#ifndef NMO_ENGINE_CURVE_PUBLIC_H
#define NMO_ENGINE_CURVE_PUBLIC_H

#include "core/nmo_math.h"
#include "engine/nmo_engine.h"

#define NMO_ENGINE_CURVE_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_CURVE_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Sample a world position and tangent along a live 3D curve. */
NMO_API bool nmo_engine_curve_position_tangent(nmo_engine_t *engine, nmo_object_id_t curve,
    float step, nmo_vector_t *position, nmo_vector_t *tangent);

typedef struct nmo_engine_curve_properties {
    int32_t opened;
    int32_t step_count;
    float fitting_coeff;
} nmo_engine_curve_properties_t;

typedef struct nmo_engine_curve_point_properties {
    float bias;
    float tension;
    float continuity;
    int32_t linear;
} nmo_engine_curve_point_properties_t;

typedef struct nmo_engine_curve_point_create {
    const char *name;
    float position[3];
    nmo_object_id_t reference_id;
    int32_t index;
    bool dynamic;
} nmo_engine_curve_point_create_t;

/** Read the curve's current open, display-step and fitting values. */
NMO_API nmo_status_t nmo_engine_curve_get_properties(
    const nmo_engine_t *engine, nmo_object_id_t curve_id,
    nmo_engine_curve_properties_t *out_properties);
/** Replace the curve's current open, display-step and fitting values. */
NMO_API nmo_status_t nmo_engine_curve_set_properties(
    nmo_engine_t *engine, nmo_object_id_t curve_id,
    const nmo_engine_curve_properties_t *properties);
/** Read one control point's current TCB and linear values. */
NMO_API nmo_status_t nmo_engine_curve_point_get_properties(
    const nmo_engine_t *engine, nmo_object_id_t point_id,
    nmo_engine_curve_point_properties_t *out_properties);
/** Replace one control point's current TCB and linear values. */
NMO_API nmo_status_t nmo_engine_curve_point_set_properties(
    nmo_engine_t *engine, nmo_object_id_t point_id,
    const nmo_engine_curve_point_properties_t *properties);
/** Compute the curve's current local length. */
NMO_API nmo_status_t nmo_engine_curve_length(nmo_engine_t *engine,
                                             nmo_object_id_t curve_id,
                                             float *out_length);
/** Remove a live control point from the curve; a foreign point is a no-op. */
NMO_API nmo_status_t nmo_engine_curve_remove_point(nmo_engine_t *engine,
                                                   nmo_object_id_t curve_id,
                                                   nmo_object_id_t point_id);
/**
 * Create and insert one control point. Negative indexes append; an index at
 * the current count appends; a larger index returns NMO_ERR_OUT_OF_BOUNDS.
 * A failed insertion destroys the new object before returning.
 */
NMO_API nmo_status_t nmo_engine_curve_create_point(
    nmo_engine_t *engine, nmo_object_id_t curve_id,
    const nmo_engine_curve_point_create_t *create,
    nmo_object_id_t *out_point_id);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_CURVE_PUBLIC_H */
