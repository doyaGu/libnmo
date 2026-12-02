/** @file nmo_engine_entity_queries.h Queries for entity hierarchies and curve segments. */

#ifndef NMO_ENGINE_ENTITY_QUERIES_H
#define NMO_ENGINE_ENTITY_QUERIES_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_ENTITY_QUERIES_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_ENTITY_QUERIES_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

NMO_API nmo_vector_t nmo_engine_entity_proximity_point(nmo_engine_t *engine, nmo_object_id_t entity, bool barycenter);
/** Measure between entity origins, or between barycenters with the character-box rule. */
NMO_API bool nmo_engine_entity_distance(nmo_engine_t *engine, nmo_object_id_t first,
    nmo_object_id_t second, bool barycenter, float *distance);
NMO_API void nmo_engine_group_bounds(nmo_engine_t *engine, nmo_object_id_t group, nmo_box_t *box);
NMO_API void nmo_engine_curve_set_endpoints(nmo_engine_t *engine, nmo_object_id_t curve, const nmo_vector_t ends[2]);
NMO_API bool nmo_engine_curve_has_points(nmo_engine_t *engine, nmo_object_id_t curve);
NMO_API nmo_object_id_t nmo_engine_curve_named_point(nmo_engine_t *engine, nmo_object_id_t curve, int32_t index, const char *name);
NMO_API nmo_status_t nmo_engine_curve_nearest_polyline(nmo_engine_t *engine, nmo_object_id_t curve,
    nmo_vector_t position, float height, nmo_vector_t *out_position, float *out_step);
NMO_API void nmo_engine_entity_threshold_sphere(nmo_engine_t *engine, nmo_object_id_t entity, bool hierarchy,
    float threshold, nmo_vector_t *center, float *radius_word);
NMO_API bool nmo_engine_curve_group_intersects(nmo_engine_t *engine, nmo_object_id_t target, nmo_object_id_t group,
    bool hierarchy, float *out_min_distance);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_ENTITY_QUERIES_H */
