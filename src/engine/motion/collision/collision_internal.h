/** @file collision_internal.h Collision geometry and manager services. */

#ifndef ENG_MOTION_COLLISION_COLLISION_INTERNAL_H
#define ENG_MOTION_COLLISION_COLLISION_INTERNAL_H

#include "../../engine_internal.h"
#include "../animation/animation_character.h"
#include "../floor/floor.h"
#include "../../render/view/view.h"
#include "../../objects/mesh/mesh.h"
#include "../../objects/sprite3d/sprite3d.h"
#include "engine/sdk/nmo_engine_collision.h"
#include "engine/sdk/nmo_engine_floor.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"

#include <math.h>

#define VX_EPSILON 1.1920929e-7f

static inline eng_vector_t v3(float x, float y, float z)
{
    return (eng_vector_t){x, y, z};
}

static inline eng_vector_t vsub(eng_vector_t a, eng_vector_t b)
{
    return v3(a.x - b.x, a.y - b.y, a.z - b.z);
}

static inline eng_vector_t normalized(eng_vector_t v)
{
    double inv = 1.0 / sqrt((double)(v.x * v.x + v.y * v.y + v.z * v.z));
    return v3((float)(v.x * inv), (float)(v.y * inv), (float)(v.z * inv));
}
typedef struct obstacle {
    nmo_object_id_t id;
    bool moving;
    eng_vector_t min, max;
} obstacle_t;

/* A moving obstacle's world matrix and hierarchy box at the end of the last frame */
typedef struct saved_moving {
    nmo_object_id_t id;
    eng_matrix_t world;
    eng_vector_t min, max;
} saved_moving_t;

typedef struct collision_manager {
    bool launched;
    bool attr_ids_cached;
    int32_t fixed_attr;
    int32_t moving_attr;
    uint64_t cached_attr_type_version;
    uint64_t synced_attr_version;
    uint64_t synced_entity_version;
    eng_map_t obstacle_map; /* obstacle id -> 1 (O(1) dedup in cm_add) */
    nmo_array_t /* obstacle_t */ obstacles;
    nmo_array_t /* nmo_object_id_t */ moving_ids; /* live entities with Moving Obstacle */
    nmo_array_t /* saved_moving_t */ movings;
    int32_t touched_face, touching_face;    /* the faces a face test met */
    nmo_engine_collision_impact_t *impacts; /* the impact array (GetImpactArray) and its size */
    size_t impact_count, impact_capacity;
    nmo_array_t /* struct nodal_graph */ graphs; /* the nodal paths, by group */
} collision_manager_t;

/* N3DGraph: a nodal path's nodes (states) and their links (edges) */
#define EDGE_BASIC 1   /* STATEBASICACTIVITY */
#define EDGE_DYNAMIC 2 /* STATEDYNAMICACTIVITY */
typedef struct nodal_edge {
    int32_t successor;
    int32_t active;
    float distance, difficulty;
} nodal_edge_t;

typedef struct nodal_state {
    nmo_object_id_t node, occupier;
    nodal_edge_t *edges; /* in their list's order */
    int32_t edge_count;
    float g, h, f; /* the A* search's */
    int32_t parent;
    uint32_t flag; /* LISTOPEN 1, LISTCLOSE 2 */
    eng_vector_t position;
} nodal_state_t;

typedef struct nodal_graph {
    nmo_object_id_t group;
    nodal_state_t *states;
    int32_t count;
} nodal_graph_t;

typedef struct entity_faces {
    int32_t vertex_count, face_count, line_count;
    const nmo_vertex_t *vertices;
    const uint16_t *indices, *lines;
    const nmo_face_t *faces;
    nmo_vertex_t sprite[4];
    uint16_t sprite_indices[6];
} entity_faces_t;

#define V_RIGHT 0x01
#define V_LEFT 0x02
#define V_TOP 0x04
#define V_BOTTOM 0x08
#define V_FRONT 0x10
#define V_BACK 0x20
#define V_ALL 0x3F

uint32_t eng_collision_box_flags(eng_vector_t p, eng_vector_t min, eng_vector_t max);

collision_manager_t *eng_collision_manager(nmo_engine_t *engine);
void eng_collision_graph_free(nmo_engine_t *engine, nodal_graph_t *graph);
void eng_collision_bounding_box(nmo_engine_t *engine, int32_t index, eng_vector_t *min, eng_vector_t *max);
bool eng_collision_box_face_intersection(nmo_engine_t *engine, int32_t first, bool hierarchy, bool local,
                                         int32_t second);
void eng_collision_box_transform_from(eng_vector_t *min, eng_vector_t *max, eng_vector_t smin,
                                      eng_vector_t smax, const eng_matrix_t *m);
bool eng_collision_boxes_meet(eng_vector_t amin, eng_vector_t amax, eng_vector_t bmin, eng_vector_t bmax);
bool eng_collision_manager_boxes(nmo_engine_t *engine, int32_t e1, bool h1, bool l1, int32_t e2, bool h2,
                                 bool l2);
bool eng_collision_entity_faces(nmo_engine_t *engine, nmo_object_id_t id, entity_faces_t *out);
bool eng_collision_face_face_intersection(nmo_engine_t *engine, int32_t first, int32_t second,
                                          int32_t *touching, int32_t *touched);
eng_vector_t eng_collision_face_normal(const entity_faces_t *f, int32_t face);
eng_vector_t eng_collision_face_vertex(const entity_faces_t *f, int32_t i);
int32_t eng_collision_fixed_attribute(const nmo_engine_t *engine);
void eng_collision_local_bounding_box(nmo_engine_t *engine, int32_t index, eng_vector_t *min,
                                      eng_vector_t *max);
bool eng_collision_local_hierarchical_box(nmo_engine_t *engine, int32_t root, eng_vector_t *min,
                                          eng_vector_t *max);
int32_t eng_collision_moving_attribute(const nmo_engine_t *engine);
int32_t eng_collision_nearest_vertex(nmo_engine_t *engine, int32_t index, eng_vector_t world);
float eng_collision_vector_component(const eng_vector_t *v, int i);

#endif /* ENG_MOTION_COLLISION_COLLISION_INTERNAL_H */
