/** @file nmo_engine_collision.h Queries and motion against scene geometry. */

#ifndef NMO_ENGINE_COLLISION_H
#define NMO_ENGINE_COLLISION_H

#include "engine/nmo_engine_block.h"

#define NMO_ENGINE_COLLISION_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_COLLISION_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_engine_collision_sphere {
    nmo_vector_t center;
    float radius;
} nmo_engine_collision_sphere_t;

NMO_API bool nmo_engine_collision_boxes(nmo_engine_t *engine, nmo_object_id_t first, nmo_object_id_t second);
NMO_API bool nmo_engine_collision_sphere(nmo_engine_t *engine, nmo_object_id_t entity, bool hierarchy,
                                         nmo_engine_collision_sphere_t *sphere);
NMO_API bool nmo_engine_collision_spheres(const nmo_engine_collision_sphere_t *a,
                                          const nmo_engine_collision_sphere_t *b);
typedef enum nmo_engine_vertical_overlap {
    NMO_ENGINE_FIRST_ABOVE,
    NMO_ENGINE_SECOND_ABOVE,
    NMO_ENGINE_FIRST_OVERLAPS_ABOVE,
    NMO_ENGINE_SECOND_OVERLAPS_ABOVE,
    NMO_ENGINE_HEIGHT_CONTAINED,
} nmo_engine_vertical_overlap_t;
NMO_API nmo_engine_vertical_overlap_t nmo_engine_collision_vertical_overlap(nmo_engine_t *engine,
                                                                            nmo_object_id_t first,
                                                                            nmo_object_id_t second);
NMO_API bool nmo_engine_collision_frustum(nmo_engine_t *engine, nmo_object_id_t camera,
                                          nmo_object_id_t entity, bool local, bool hierarchy);
NMO_API bool nmo_engine_collision_box_faces(nmo_engine_t *engine, nmo_object_id_t first,
                                            nmo_object_id_t second, bool hierarchy);
NMO_API bool nmo_engine_collision_faces(nmo_engine_t *engine, nmo_object_id_t first, nmo_object_id_t second);

typedef struct nmo_engine_collision_impact {
    nmo_object_id_t owner, obstacle, sub_obstacle, entity;
    int32_t touched_vertex, touching_vertex, touched_face, touching_face;
    nmo_matrix_t matrix;
    nmo_vector_t point, normal;
} nmo_engine_collision_impact_t;

NMO_API nmo_status_t nmo_engine_collision_register(nmo_engine_t *engine);
NMO_API bool nmo_engine_collision_available(nmo_engine_t *engine);
NMO_API void nmo_engine_collision_add_obstacle(nmo_engine_t *engine, nmo_object_id_t entity, bool moving,
                                               int32_t precision, int32_t hierarchy);
NMO_API void nmo_engine_collision_declare_obstacles(nmo_engine_t *engine, const char *substring, bool moving,
                                                    int32_t precision, int32_t hierarchy);
NMO_API bool nmo_engine_collision_mark_moving(nmo_engine_t *engine, nmo_object_id_t entity, bool character);
NMO_API bool nmo_engine_collision_detect(nmo_engine_t *engine, nmo_object_id_t entity, int32_t precision,
                                         int32_t detecting, int32_t replacing, uint32_t fields,
                                         nmo_engine_collision_impact_t *impact);
NMO_API bool nmo_engine_collision_prevent(nmo_engine_t *engine, nmo_object_id_t entity, int32_t precision,
                                          int32_t detecting, int32_t replacing);
NMO_API bool nmo_engine_collision_prevent_character(nmo_engine_t *engine, nmo_object_id_t entity,
                                                    int32_t precision, int32_t detecting, int32_t replacing,
                                                    float delta, nmo_engine_collision_impact_t *impact);
NMO_API void nmo_engine_collision_find_pairs(nmo_engine_t *engine, int32_t precision, uint32_t fields);
NMO_API bool nmo_engine_collision_pair(nmo_engine_t *engine, int32_t index,
                                       nmo_engine_collision_impact_t *impact);

typedef struct nmo_engine_object_slide {
    nmo_vector_t initial, previous;
    nmo_object_id_t obstacles, contacts;
    float radius;
    int32_t accuracy;
    bool use_places;
} nmo_engine_object_slide_t;

NMO_API bool nmo_engine_collision_slide(nmo_engine_t *engine, nmo_object_id_t entity,
                                        const nmo_engine_object_slide_t *settings, nmo_vector_t *reaction);
NMO_API void nmo_engine_collision_avoid(nmo_engine_t *engine, nmo_object_id_t entity,
                                        nmo_object_id_t reference, nmo_vector_t *direction, float inertia,
                                        float influence, bool keep_on_floor);
typedef enum nmo_engine_homing_result {
    NMO_ENGINE_HOMING_REACHED_TARGET,
    NMO_ENGINE_HOMING_REACHED_OBSTACLE,
    NMO_ENGINE_HOMING_TRAVELING,
} nmo_engine_homing_result_t;
NMO_API nmo_engine_homing_result_t nmo_engine_collision_home(nmo_engine_t *engine, nmo_object_id_t entity,
                                                             nmo_object_id_t target, float speed,
                                                             float inertia, float influence,
                                                             nmo_object_id_t *contact);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_COLLISION_H */
