/**
 * @file nmo_mesh_optimize.h
 * @brief Deterministic, semantics-preserving CKMesh and document mesh optimization.
 *
 * Optimizes CKMesh payloads for smaller file size, lower runtime vertex counts,
 * contiguous material batches, and better GPU vertex-cache / vertex-fetch locality.
 */

#ifndef NMO_MESH_OPTIMIZE_H
#define NMO_MESH_OPTIMIZE_H

#include "nmo_types.h"
#include "core/nmo_error.h"
#include "document/nmo_document.h"
#include "object/builtin/nmo_mesh_schemas.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NMO_MESH_OPTIMIZE_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_MESH_OPTIMIZE_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_arena nmo_arena_t;

/** Default maximum per-component normal error when omitting derivable normals (~0.029 deg). */
#define NMO_MESH_OPTIMIZE_DEFAULT_NORMAL_TOLERANCE 5e-4f

typedef struct nmo_mesh_optimize_options {
    bool deduplicate_vertices;    /**< Prune unreferenced vertices and merge exact-equal corners */
    bool compact_materials;       /**< Remove unreferenced material groups and merge duplicates */
    bool sort_faces_by_material;  /**< Group faces stably by material slot */
    bool optimize_vertex_cache;   /**< Forsyth 32-entry LRU triangle ordering per material group */
    bool optimize_vertex_fetch;   /**< Remap vertices in first-use order and rotate indices cyclically */
    bool omit_derivable_normals;  /**< Clear normals (save flag 0x04) when BuildNormals matches within tolerance */
    bool collider_only;           /**< Collapse UV/colors and weld by position if deduplicate_vertices is enabled */
    float normal_tolerance;       /**< Max component error (default 5e-4f). Zero requires a bitwise match even for prelit and collider meshes. */
} nmo_mesh_optimize_options_t;

typedef struct nmo_mesh_optimize_stats {
    bool modified;
    bool skipped;
    uint32_t vertices_before;
    uint32_t vertices_after;
    uint32_t material_groups_before;
    uint32_t material_groups_after;
    uint32_t material_switches_before;
    uint32_t material_switches_after;
    bool normals_omitted;
} nmo_mesh_optimize_stats_t;

typedef struct nmo_document_optimize_options {
    nmo_mesh_optimize_options_t mesh;
    bool deduplicate_meshes;               /**< Share identical CKMesh objects across entities */
    const char *const *keep_unique_groups; /**< CKGroup names whose members must keep dedicated CKMesh objects */
    size_t keep_unique_group_count;
    const char *const *collider_groups;    /**< CKGroup names whose exclusive members optimize as collider_only */
    size_t collider_group_count;
} nmo_document_optimize_options_t;

typedef struct nmo_document_optimize_stats {
    size_t meshes_visited;
    size_t meshes_modified;
    size_t meshes_skipped;
    size_t meshes_normals_omitted;
    size_t meshes_deduplicated;
    uint64_t vertices_before;
    uint64_t vertices_after;
    uint64_t material_groups_before;
    uint64_t material_groups_after;
    uint64_t material_switches_before;
    uint64_t material_switches_after;
} nmo_document_optimize_stats_t;

static inline nmo_mesh_optimize_options_t nmo_mesh_optimize_options_default(void)
{
    nmo_mesh_optimize_options_t opts;
    opts.deduplicate_vertices = true;
    opts.compact_materials = true;
    opts.sort_faces_by_material = true;
    opts.optimize_vertex_cache = true;
    opts.optimize_vertex_fetch = true;
    opts.omit_derivable_normals = true;
    opts.collider_only = false;
    opts.normal_tolerance = NMO_MESH_OPTIMIZE_DEFAULT_NORMAL_TOLERANCE;
    return opts;
}

static inline nmo_document_optimize_options_t nmo_document_optimize_options_default(void)
{
    nmo_document_optimize_options_t opts;
    opts.mesh = nmo_mesh_optimize_options_default();
    opts.deduplicate_meshes = true;
    opts.keep_unique_groups = NULL;
    opts.keep_unique_group_count = 0u;
    opts.collider_groups = NULL;
    opts.collider_group_count = 0u;
    return opts;
}

/**
 * @brief Compute a deterministic 64-bit content hash for a CKMesh state.
 *
 * Covers flags, geometry, vertex attributes, material groups, and material channels.
 * Useful for clustering identical or duplicate meshes adjacent on save.
 */
NMO_API uint64_t nmo_mesh_content_hash(const nmo_mesh_state_t *state);

/**
 * @brief Optimize a single CKMesh state in place, allocating replacement buffers from `arena`.
 *
 * Skips empty meshes, progressive meshes, procedural position/UV meshes, and meshes
 * with out-of-range face/line vertex indices without altering `state`.
 * Preserves hard-edge vertex splits on already-derived normal meshes by hashing
 * effective BuildNormals() vectors before merging identical corners.
 */
NMO_API nmo_status_t nmo_mesh_optimize(
    nmo_mesh_state_t *state,
    nmo_arena_t *arena,
    const nmo_mesh_optimize_options_t *options,
    nmo_mesh_optimize_stats_t *out_stats);

/**
 * @brief Optimize all eligible CKMesh objects in a document and deduplicate identical meshes.
 *
 * Runs inside an atomic document edit transaction so failures roll back cleanly.
 * Meshes owned by entities in `keep_unique_groups`, skinned entities, meshes with
 * scripts/attributes, or meshes referenced by non-CK3dEntity objects are never shared
 * or simplified as colliders.
 */
NMO_API nmo_status_t nmo_document_optimize_meshes(
    nmo_document_t *document,
    const nmo_document_optimize_options_t *options,
    nmo_document_optimize_stats_t *out_stats);

#ifdef __cplusplus
}
#endif

#endif /* NMO_MESH_OPTIMIZE_H */
