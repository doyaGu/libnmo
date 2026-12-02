/**
 * @file lightmap_internal.h
 * @brief Internal lightmap data structures, inline math, and cross-unit helpers.
 */

#ifndef ENG_RENDER_LIGHTING_LIGHTMAP_INTERNAL_H
#define ENG_RENDER_LIGHTING_LIGHTMAP_INTERNAL_H

#include "../../engine_internal.h"
#include "core/nmo_color.h"
#include "lighting.h"
#include "../view/view.h"
#include "../../objects/mesh/mesh.h"
#include "../../objects/material/material.h"
#include "../../objects/texture/texture.h"
#include "engine/sdk/nmo_engine_lightmap.h"
#include "core/nmo_arena.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_chunk.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_type_query.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LM_MAX_LIGHT 256
#define LIGHTMAPSV1_IDENTIFIER 4510204
#define LM_EPSILON 1.1920929e-7f /* VxMath's EPSILON */

/* ============================================================================
 * The lightmaps
 * ============================================================================ */

/* LightVertex, as the chunk saves it */
typedef struct lm_vertex {
    float x, y, z;
    uint32_t diffuse, specular;
    float u, v;
    uint32_t index; /* the mesh's vertex */
} lm_vertex_t;

_Static_assert(sizeof(lm_vertex_t) == 32, "LightVertex is 32 bytes");

/* LightMapTexture: a texture and the faces it lights */
typedef struct lm_map {
    nmo_object_id_t texture;
    nmo_array_t /* lm_vertex_t */ vertices;
    nmo_array_t /* uint16_t */ indices;
    nmo_array_t /* uint16_t */ original; /* each face's face of the mesh */
} lm_map_t;

/* LightMapFaces: an object and its lightmaps */
typedef struct lm_object {
    nmo_object_id_t object;
    nmo_array_t /* lm_map_t * */ maps;
} lm_object_t;

typedef struct lm_poly lm_poly_t;

typedef struct lm_edge {
    int32_t a, b;
    lm_poly_t *p[2];
} lm_edge_t;

/* PolyhedronConstructor::Polyhedron */
struct lm_poly {
    int32_t magic; /* 1 once merged into another */
    bool smooth;
    eng_vector_t max, min;
    eng_vector_t normal;
    nmo_array_t /* int32_t */ faces;
    nmo_array_t /* int32_t */ vertices;
    nmo_array_t /* lm_edge_t * */ edges;
};

/* PolyhedronConstructor (the edge method) */
typedef struct lm_builder {
    nmo_allocator_t *allocator;
    const nmo_engine_mesh_t *mesh;
    const eng_vector_t *face_normals;
    lm_edge_t *edges;        /* three a face at most */
    int32_t edge_count;
    int32_t *slots;          /* (a, b) -> edge, open addressing */
    uint32_t slot_mask;
    nmo_array_t /* lm_poly_t * */ polys;
    nmo_array_t /* lm_poly_t * */ all; /* every one made, freed with the builder */
    float threshold;
} lm_builder_t;

typedef struct vx_plane {
    eng_vector_t n;
    float d;
} vx_plane_t;

/* A LightmapGenerator: the block's, kept by the manager */
typedef struct lightmap {
    int32_t node;
    nmo_array_t /* lm_object_t * */ objects;
    bool show_polygons;
    uint32_t opacity;

    /* Generate's world */
    nmo_array_t /* nmo_object_id_t */ receivers, occluders, lights, filtered_lights;
    nmo_array_t /* nmo_object_id_t */ filtered_occluders[LM_MAX_LIGHT];
    int32_t current_light;
    /* its temporary data for the localized functions */
    lm_builder_t *builder;
    int32_t poly;
    int32_t major_x, major_y;
    eng_vector_t box_world[4], polygon_world[4];
    nmo_object_id_t entity;
    int32_t entity_index;
    nmo_object_id_t mesh;
    nmo_engine_mesh_t shape;
    float ambient[4];
    int32_t super_sampling;
    float inverse_sampling;
    vx_plane_t plane;
} lightmap_t;

typedef struct lightmap_state {
    nmo_array_t /* lightmap_t * */ maps;
} lightmap_state_t;


/* ============================================================================
 * Small math
 * ============================================================================ */

static inline eng_vector_t v_add(eng_vector_t a, eng_vector_t b) { return (eng_vector_t){a.x + b.x, a.y + b.y, a.z + b.z}; }
static inline eng_vector_t v_sub(eng_vector_t a, eng_vector_t b) { return (eng_vector_t){a.x - b.x, a.y - b.y, a.z - b.z}; }
static inline eng_vector_t v_scale(eng_vector_t a, float k) { return (eng_vector_t){a.x * k, a.y * k, a.z * k}; }
static inline float v_dot(eng_vector_t a, eng_vector_t b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline float v_mag(eng_vector_t a) { return sqrtf(v_dot(a, a)); }
static inline float *v_at(eng_vector_t *v, int k) { return k == 0 ? &v->x : k == 1 ? &v->y : &v->z; }
static inline float v_get(eng_vector_t v, int k) { return k == 0 ? v.x : k == 1 ? v.y : v.z; }
static inline eng_vector_t v_of(const nmo_vector_t *p) { return (eng_vector_t){p->x, p->y, p->z}; }

static inline eng_vector_t v_normalized(eng_vector_t a)
{
    float m = v_mag(a);
    return m > 0.0f ? v_scale(a, 1.0f / m) : a;
}

static inline eng_vector_t v_cross(eng_vector_t a, eng_vector_t b)
{
    return (eng_vector_t){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

static inline float plane_classify(const vx_plane_t *p, eng_vector_t v) { return v_dot(p->n, v) + p->d; }

/* VxPlane::Create(a, b, c) */
static inline vx_plane_t plane_from_triangle(eng_vector_t a, eng_vector_t b, eng_vector_t c)
{
    double bx = (double)b.x - a.x, by = (double)b.y - a.y, bz = (double)b.z - a.z;
    double cx = (double)c.x - a.x, cy = (double)c.y - a.y, cz = (double)c.z - a.z;
    double nx = by * cz - bz * cy, ny = bz * cx - bx * cz, nz = bx * cy - by * cx;
    double l = nx * nx + ny * ny + nz * nz;
    eng_vector_t n = {0.0f, 0.0f, 1.0f};
    if (l != 0.0) {
        double inv = 1.0 / sqrt(l);
        n = (eng_vector_t){(float)(nx * inv), (float)(ny * inv), (float)(nz * inv)};
    }
    return (vx_plane_t){n, (float)(-((double)n.x * a.x + (double)n.y * a.y + (double)n.z * a.z))};
}

/* VxPlane::Classify(box, matrix): 0 when the box placed by the matrix crosses the plane */
static inline float plane_classify_box(const vx_plane_t *p, eng_vector_t min, eng_vector_t max, const eng_matrix_t *m)
{
    eng_vector_t axis[3];
    const float half[3] = {(max.x - min.x) * 0.5f, (max.y - min.y) * 0.5f, (max.z - min.z) * 0.5f};
    for (int k = 0; k < 3; k++) {
        axis[k] = (eng_vector_t){m->m[k][0] * half[k], m->m[k][1] * half[k], m->m[k][2] * half[k]};
    }
    eng_vector_t center = {(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f, (min.z + max.z) * 0.5f}, at;
    eng_vector_transform(&at, m, &center);
    float radius = fabsf(v_dot(p->n, axis[0])) + fabsf(v_dot(p->n, axis[1])) + fabsf(v_dot(p->n, axis[2]));
    float distance = plane_classify(p, at);
    if (distance > radius) {
        return distance - radius;
    }
    if (distance < -radius) {
        return distance + radius;
    }
    return 0.0f;
}

/* VxIntersect::LinePlane; false (the point left alone) when parallel */
static inline bool line_plane(eng_vector_t origin, eng_vector_t dir, const vx_plane_t *plane, eng_vector_t *point)
{
    double denom = (double)plane->n.x * dir.x + (double)plane->n.y * dir.y + (double)plane->n.z * dir.z;
    if (fabs(denom) < LM_EPSILON) {
        return false;
    }
    double num = (double)plane->n.x * origin.x + (double)plane->n.y * origin.y + (double)plane->n.z * origin.z + plane->d;
    double t = -num / denom;
    *point = (eng_vector_t){(float)(origin.x + dir.x * t), (float)(origin.y + dir.y * t), (float)(origin.z + dir.z * t)};
    return true;
}

/* VxRay(a, b) with its direction normalized, then SquareDistance(p) */
static inline float edge_square_distance(eng_vector_t a, eng_vector_t b, eng_vector_t p)
{
    eng_vector_t d = v_normalized(v_sub(b, a));
    double x = (double)p.x - a.x, y = (double)p.y - a.y, z = (double)p.z - a.z;
    double dd = (double)d.x * d.x + (double)d.y * d.y + (double)d.z * d.z;
    if (dd == 0.0) {
        return (float)(x * x + y * y + z * z);
    }
    double cx = y * d.z - z * d.y, cy = z * d.x - x * d.z, cz = x * d.y - y * d.x;
    return (float)((cx * cx + cy * cy + cz * cz) / dd);
}

/* VxIntersect::SegmentBox: the segment from `o` along `d` (to o + d) meets the box */
static inline bool segment_box(eng_vector_t o, eng_vector_t d, eng_vector_t min, eng_vector_t max)
{
    double near_t = 0.0, far_t = 1.0;
    for (int k = 0; k < 3; k++) {
        double ok = v_get(o, k), dk = v_get(d, k), lo = v_get(min, k), hi = v_get(max, k);
        if (dk == 0.0) {
            if (ok < lo || ok > hi) {
                return false;
            }
            continue;
        }
        double a = (lo - ok) / dk, b = (hi - ok) / dk;
        double first = a < b ? a : b, last = a < b ? b : a;
        near_t = first > near_t ? first : near_t;
        far_t = last < far_t ? last : far_t;
    }
    return near_t <= far_t;
}

/* VxIntersect::GetPointCoefficients on the axes i1, i2 */
static inline void point_coefficients(eng_vector_t p, eng_vector_t a, eng_vector_t b, eng_vector_t c, int i1, int i2,
                               float *c0, float *c1, float *c2)
{
    const double ax = v_get(a, i1), ay = v_get(a, i2), bx = v_get(b, i1), by = v_get(b, i2);
    const double cx = v_get(c, i1), cy = v_get(c, i2), px = v_get(p, i1), py = v_get(p, i2);
    const double det = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    *c0 = (float)(((bx - px) * (cy - py) - (by - py) * (cx - px)) / det);
    *c1 = (float)(((px - ax) * (cy - ay) - (py - ay) * (cx - ax)) / det);
    *c2 = (float)(((bx - ax) * (py - ay) - (by - ay) * (px - ax)) / det);
}

/* The smallest power of two not under n (the DLL's Near2Power: n's lowest bit doubled) */
static inline int32_t lm_power2(int32_t n)
{
    int32_t p = n & -n;
    while (p < n) {
        p *= 2;
    }
    return p;
}

static inline void color_of(uint32_t argb, float c[4])
{
    c[0] = (float)((argb >> 16) & 0xFFu) * 0.003921568627f;
    c[1] = (float)((argb >> 8) & 0xFFu) * 0.003921568627f;
    c[2] = (float)(argb & 0xFFu) * 0.003921568627f;
    c[3] = (float)(argb >> 24) * 0.003921568627f;
}

static inline uint32_t rgbai(int32_t r, int32_t g, int32_t b, int32_t a)
{
    return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

/* MSVC's rand() */
static inline int32_t lm_rand(uint32_t *seed)
{
    *seed = *seed * 214013u + 2531011u;
    return (int32_t)((*seed >> 16) & 0x7FFFu);
}


void eng_lm_free_map(nmo_engine_t *engine, lm_map_t *map);
void eng_lm_destroy_object(nmo_engine_t *engine, nmo_object_id_t id);
void eng_lm_clean(nmo_engine_t *engine, lightmap_t *lm, bool textures);

bool eng_lm_texture_create(nmo_engine_t *engine, nmo_object_id_t id, int32_t w, int32_t h);
uint32_t *eng_lm_lock(nmo_engine_t *engine, nmo_object_id_t id, int32_t *w, int32_t *h);
void eng_lm_unlock(nmo_engine_t *engine, nmo_object_id_t id, uint32_t *pixels);
void eng_lm_extend_border(nmo_engine_t *engine, nmo_object_id_t id);
void eng_lm_gaussian_blur(nmo_engine_t *engine, nmo_object_id_t id);

nmo_object_id_t eng_lm_entity_mesh(nmo_engine_t *engine, nmo_object_id_t id);
void eng_lm_set_objects(nmo_engine_t *engine, void *vec, nmo_object_id_t group);
void eng_lm_set_lights(nmo_engine_t *engine, lightmap_t *lm, nmo_object_id_t group);
const eng_matrix_t *eng_lm_world(nmo_engine_t *engine, nmo_object_id_t id);
char *eng_lm_name(nmo_allocator_t *allocator, const char *format, const char *name, int32_t number);
lm_map_t *eng_lm_object_add_map(nmo_engine_t *engine, lm_object_t *object);
void eng_lm_generate(nmo_engine_t *engine, lightmap_t *lm, float density, float threshold,
                     int32_t super_sampling, int32_t blur);

#endif /* ENG_RENDER_LIGHTING_LIGHTMAP_INTERNAL_H */
