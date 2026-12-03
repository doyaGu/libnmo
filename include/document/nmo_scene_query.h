#ifndef NMO_SCENE_QUERY_H
#define NMO_SCENE_QUERY_H

#include "core/nmo_error.h"
#include "document/nmo_document.h"
#include "nmo_types.h"

#include <stddef.h>
#include <stdint.h>

#define NMO_SCENE_QUERY_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_SCENE_QUERY_API_TIER NMO_API_TIER_STABLE_CONSUMER

#ifdef __cplusplus
extern "C" {
#endif

/*
 * General-purpose world-space document scene geometry extraction and fast flat
 * binned-SAH BVH batch ray-triangle queries.
 *
 * Extracted world-space triangle buffers can be fed directly into
 * nmo_scene_bvh_create() or nmo_scene_raster_*() without per-triangle copies.
 */

typedef struct nmo_scene_geometry nmo_scene_geometry_t;

enum {
    /** Include entities that do not have NMO_CKOBJECT_VISIBLE set. */
    NMO_SCENE_EXTRACT_INCLUDE_HIDDEN  = 1u << 0,
    /** Compute smooth vertex normals via nmo_mesh_build_vertex_normals when omitted. */
    NMO_SCENE_EXTRACT_DERIVE_NORMALS  = 1u << 1,
    /** Include all CK3dEntity subclasses (default: CK3dObject and subclasses). */
    NMO_SCENE_EXTRACT_ALL_3D_ENTITIES = 1u << 2
};

typedef struct nmo_scene_entity_span {
    nmo_object_id_t entity_id;
    nmo_object_id_t mesh_id;
    uint32_t first_triangle;
    uint32_t triangle_count;
    uint32_t visibility_flags;
    float world_matrix[16];
    float bbox_min[3];
    float bbox_max[3];
} nmo_scene_entity_span_t;

typedef struct nmo_scene_geometry_view {
    uint32_t entity_count;
    uint32_t triangle_count;
    const nmo_scene_entity_span_t *entities; /**< entity_count entries, or NULL when 0. */
    const float *positions_xyz;              /**< triangle_count * 9 world-space floats (v0,v1,v2). */
    const float *normals_xyz;                /**< triangle_count * 9 world-space unit normals. */
    const float *uvs_uv;                     /**< triangle_count * 6 vertex UVs. */
    const uint32_t *tri_entity_index;        /**< triangle_count indices into entities[]. */
    const nmo_object_id_t *tri_material_id;  /**< triangle_count runtime CKMaterial IDs (0 if none). */
    const uint32_t *tri_material_slot;       /**< triangle_count mesh material-group indices (UINT32_MAX if mesh has none). */
} nmo_scene_geometry_view_t;

/**
 * @brief Extract world-space triangle buffers for all matching 3D entities in `document`.
 *
 * Transforms positions by each entity's `world_matrix`, transforms normals by the
 * inverse-transpose cofactor matrix, resolves per-face CKMaterial runtime IDs, and
 * computes exact per-entity world AABBs in one native pass.
 *
 * @param document      Loaded document.
 * @param flags         Bitmask of NMO_SCENE_EXTRACT_* flags.
 * @param out_geometry  Receives an owned handle; release with nmo_scene_geometry_destroy().
 */
NMO_API nmo_status_t nmo_document_extract_scene_geometry(
    const nmo_document_t *document,
    uint32_t flags,
    nmo_scene_geometry_t **out_geometry);

/** @brief Release a scene geometry handle; NULL is a no-op. */
NMO_API void nmo_scene_geometry_destroy(nmo_scene_geometry_t *geometry);

/** @brief Borrow read-only pointers to the extracted flat world-space arrays. */
NMO_API nmo_status_t nmo_scene_geometry_view(
    const nmo_scene_geometry_t *geometry,
    nmo_scene_geometry_view_t *out_view);

typedef struct nmo_scene_bvh nmo_scene_bvh_t;

/**
 * @brief Build a binned-SAH bounding-volume hierarchy over world-space triangles.
 *
 * @param triangles_xyz  Contiguous float array of `triangle_count * 9` values:
 *                       (v0x,v0y,v0z, v1x,v1y,v1z, v2x,v2y,v2z) per triangle.
 *                       May be NULL only when `triangle_count == 0`.
 * @param object_ids     Optional array of `triangle_count` caller-chosen non-negative
 *                       object indices (stored as int32_t on hit; 0 when NULL).
 * @param triangle_count Number of input triangles (0 builds a valid empty BVH).
 * @param out_bvh        Receives the created BVH handle; free with nmo_scene_bvh_destroy().
 */
NMO_API nmo_status_t nmo_scene_bvh_create(
    const float *triangles_xyz,
    const uint32_t *object_ids,
    uint32_t triangle_count,
    nmo_scene_bvh_t **out_bvh);

/** @brief Release a BVH created by nmo_scene_bvh_create(); NULL is a no-op. */
NMO_API void nmo_scene_bvh_destroy(nmo_scene_bvh_t *bvh);

/** @brief Number of triangles stored in the BVH (0 when NULL). */
NMO_API uint32_t nmo_scene_bvh_triangle_count(const nmo_scene_bvh_t *bvh);

/** @brief Number of internal + leaf nodes stored in the BVH (0 when NULL or empty). */
NMO_API uint32_t nmo_scene_bvh_node_count(const nmo_scene_bvh_t *bvh);

/**
 * @brief Cast `ray_count` parallel rays sharing one unit direction `dir_unit[3]`.
 *
 * For each ray `i`:
 *   - `out_hit_t[i]` receives the nearest hit distance in `[t_min, t_max]` (or `t_max` on miss).
 *   - `out_hit_object_id[i]` receives the hit triangle's `object_id` (or `-1` on miss).
 *
 * @param bvh                Valid BVH handle.
 * @param origins_xyz        Contiguous float array of `ray_count * 3` ray origins.
 * @param ray_count          Number of rays to cast.
 * @param dir_unit           Shared unit direction vector `(dx, dy, dz)`.
 * @param t_min              Minimum valid hit distance.
 * @param t_max              Maximum valid hit distance.
 * @param out_hit_t          Output array of `ray_count` floats (required when ray_count > 0).
 * @param out_hit_object_id  Output array of `ray_count` int32_t values (required when ray_count > 0).
 */
NMO_API nmo_status_t nmo_scene_bvh_cast_parallel_batch(
    const nmo_scene_bvh_t *bvh,
    const float *origins_xyz,
    uint32_t ray_count,
    const float dir_unit[3],
    float t_min,
    float t_max,
    float *out_hit_t,
    int32_t *out_hit_object_id);

/**
 * @brief Cast `ray_count` general rays with independent origins and unit directions.
 */
NMO_API nmo_status_t nmo_scene_bvh_cast_rays(
    const nmo_scene_bvh_t *bvh,
    const float *origins_xyz,
    const float *dirs_xyz,
    uint32_t ray_count,
    float t_min,
    float t_max,
    float *out_hit_t,
    int32_t *out_hit_object_id);

#ifdef __cplusplus
}
#endif

#endif /* NMO_SCENE_QUERY_H */
