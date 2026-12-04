/**
 * @file scene_query.c
 * @brief Flat binned-SAH BVH and batch Möller-Trumbore ray-triangle intersector.
 */

#include "core/nmo_utils.h"
#include "document/nmo_scene_query.h"
#include "document/nmo_document_objects.h"
#include "document_internal.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_ref.h"

#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define NMO_BVH_LEAF_MAX 6u
#define NMO_BVH_MAX_DEPTH 60u
#define NMO_BVH_SAH_BINS 8u

typedef struct nmo_bvh_tri {
    float v0[3];
    float e1[3];
    float e2[3];
    int32_t object_id;
} nmo_bvh_tri_t;

typedef struct nmo_bvh_node {
    float bmin[3];
    float bmax[3];
    uint32_t left_first; /* leaf: first tri index; interior: left child index (right = left + 1) */
    uint32_t count;      /* > 0 for leaf, 0 for interior */
} nmo_bvh_node_t;

struct nmo_scene_bvh {
    nmo_bvh_node_t *nodes;
    nmo_bvh_tri_t *tris;
    uint32_t node_count;
    uint32_t node_capacity;
    uint32_t tri_count;
};

typedef struct nmo_bvh_build_tri {
    float bmin[3];
    float bmax[3];
    float centroid[3];
    uint32_t src_idx;
} nmo_bvh_build_tri_t;

typedef struct nmo_bvh_bin {
    float bmin[3];
    float bmax[3];
    uint32_t count;
} nmo_bvh_bin_t;

static inline float minf32(float a, float b) {
    return a < b ? a : b;
}

static inline float maxf32(float a, float b) {
    return a > b ? a : b;
}

static inline void aabb_reset(float bmin[3], float bmax[3]) {
    bmin[0] = bmin[1] = bmin[2] = FLT_MAX;
    bmax[0] = bmax[1] = bmax[2] = -FLT_MAX;
}

static inline void aabb_grow_point(float bmin[3], float bmax[3], const float p[3]) {
    bmin[0] = minf32(bmin[0], p[0]);
    bmin[1] = minf32(bmin[1], p[1]);
    bmin[2] = minf32(bmin[2], p[2]);
    bmax[0] = maxf32(bmax[0], p[0]);
    bmax[1] = maxf32(bmax[1], p[1]);
    bmax[2] = maxf32(bmax[2], p[2]);
}

static inline void aabb_grow_box(
    float bmin[3],
    float bmax[3],
    const float other_min[3],
    const float other_max[3]) {
    bmin[0] = minf32(bmin[0], other_min[0]);
    bmin[1] = minf32(bmin[1], other_min[1]);
    bmin[2] = minf32(bmin[2], other_min[2]);
    bmax[0] = maxf32(bmax[0], other_max[0]);
    bmax[1] = maxf32(bmax[1], other_max[1]);
    bmax[2] = maxf32(bmax[2], other_max[2]);
}

static inline float aabb_half_area(const float bmin[3], const float bmax[3]) {
    float dx = bmax[0] - bmin[0];
    float dy = bmax[1] - bmin[1];
    float dz = bmax[2] - bmin[2];
    if (dx < 0.0f || dy < 0.0f || dz < 0.0f) {
        return 0.0f;
    }
    return dx * dy + dy * dz + dz * dx;
}

static void bvh_build_recursive(
    nmo_scene_bvh_t *bvh,
    nmo_bvh_build_tri_t *items,
    uint32_t node_idx,
    uint32_t first,
    uint32_t count,
    uint32_t depth) {
    float bmin[3], bmax[3];
    float cmin[3], cmax[3];
    aabb_reset(bmin, bmax);
    aabb_reset(cmin, cmax);

    for (uint32_t i = 0; i < count; ++i) {
        const nmo_bvh_build_tri_t *it = &items[first + i];
        aabb_grow_box(bmin, bmax, it->bmin, it->bmax);
        aabb_grow_point(cmin, cmax, it->centroid);
    }

    nmo_bvh_node_t *node = &bvh->nodes[node_idx];
    memcpy(node->bmin, bmin, sizeof(bmin));
    memcpy(node->bmax, bmax, sizeof(bmax));

    if (count <= NMO_BVH_LEAF_MAX || depth >= NMO_BVH_MAX_DEPTH) {
        node->left_first = first;
        node->count = count;
        return;
    }

    float parent_area = aabb_half_area(bmin, bmax);
    float leaf_cost = parent_area * (float)count;
    int best_axis = -1;
    uint32_t best_split_bin = 0;
    float best_cost = leaf_cost;

    for (int axis = 0; axis < 3; ++axis) {
        float c_lo = cmin[axis];
        float c_hi = cmax[axis];
        float extent = c_hi - c_lo;
        if (extent <= 1e-6f) {
            continue;
        }

        nmo_bvh_bin_t bins[NMO_BVH_SAH_BINS];
        for (uint32_t b = 0; b < NMO_BVH_SAH_BINS; ++b) {
            aabb_reset(bins[b].bmin, bins[b].bmax);
            bins[b].count = 0;
        }

        float inv_scale = (float)NMO_BVH_SAH_BINS / extent;
        for (uint32_t i = 0; i < count; ++i) {
            const nmo_bvh_build_tri_t *it = &items[first + i];
            float rel = (it->centroid[axis] - c_lo) * inv_scale;
            uint32_t bin_idx = (rel <= 0.0f) ? 0u : (uint32_t)rel;
            if (bin_idx >= NMO_BVH_SAH_BINS) {
                bin_idx = NMO_BVH_SAH_BINS - 1u;
            }
            bins[bin_idx].count += 1u;
            aabb_grow_box(bins[bin_idx].bmin, bins[bin_idx].bmax, it->bmin, it->bmax);
        }

        float left_area[NMO_BVH_SAH_BINS - 1u];
        uint32_t left_cnt[NMO_BVH_SAH_BINS - 1u];
        float run_min[3], run_max[3];
        uint32_t run_count = 0;
        aabb_reset(run_min, run_max);
        for (uint32_t b = 0; b < NMO_BVH_SAH_BINS - 1u; ++b) {
            if (bins[b].count > 0u) {
                aabb_grow_box(run_min, run_max, bins[b].bmin, bins[b].bmax);
                run_count += bins[b].count;
            }
            left_cnt[b] = run_count;
            left_area[b] = (run_count > 0u) ? aabb_half_area(run_min, run_max) : 0.0f;
        }

        run_count = 0;
        aabb_reset(run_min, run_max);
        for (uint32_t b = NMO_BVH_SAH_BINS - 1u; b >= 1u; --b) {
            if (bins[b].count > 0u) {
                aabb_grow_box(run_min, run_max, bins[b].bmin, bins[b].bmax);
                run_count += bins[b].count;
            }
            uint32_t split_i = b - 1u;
            if (left_cnt[split_i] == 0u || run_count == 0u) {
                continue;
            }
            float right_area = aabb_half_area(run_min, run_max);
            float cost = 0.25f * parent_area
                + left_area[split_i] * (float)left_cnt[split_i]
                + right_area * (float)run_count;
            if (cost < best_cost) {
                best_cost = cost;
                best_axis = axis;
                best_split_bin = b;
            }
        }
    }

    uint32_t left_count = 0;
    if (best_axis >= 0) {
        float c_lo = cmin[best_axis];
        float extent = cmax[best_axis] - c_lo;
        float inv_scale = (float)NMO_BVH_SAH_BINS / extent;
        uint32_t lo = first;
        uint32_t hi = first + count;
        while (lo < hi) {
            float rel = (items[lo].centroid[best_axis] - c_lo) * inv_scale;
            uint32_t bin_idx = (rel <= 0.0f) ? 0u : (uint32_t)rel;
            if (bin_idx >= NMO_BVH_SAH_BINS) {
                bin_idx = NMO_BVH_SAH_BINS - 1u;
            }
            if (bin_idx < best_split_bin) {
                lo += 1u;
            } else {
                hi -= 1u;
                nmo_bvh_build_tri_t tmp = items[lo];
                items[lo] = items[hi];
                items[hi] = tmp;
            }
        }
        left_count = lo - first;
    }

    if (left_count == 0u || left_count == count) {
        if (count <= 16u) {
            node->left_first = first;
            node->count = count;
            return;
        }
        /* Degenerate centroid cluster: bisect to keep leaf size bounded. */
        left_count = count / 2u;
    }

    if (bvh->node_count + 2u > bvh->node_capacity) {
        node->left_first = first;
        node->count = count;
        return;
    }

    uint32_t left_child = bvh->node_count;
    bvh->node_count += 2u;
    node->left_first = left_child;
    node->count = 0u;

    bvh_build_recursive(bvh, items, left_child, first, left_count, depth + 1u);
    bvh_build_recursive(
        bvh, items, left_child + 1u, first + left_count, count - left_count, depth + 1u);
}

NMO_API nmo_status_t nmo_scene_bvh_create(
    const float *triangles_xyz,
    const uint32_t *object_ids,
    uint32_t triangle_count,
    nmo_scene_bvh_t **out_bvh) {
    if (!out_bvh) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_bvh = NULL;
    if (triangle_count > 0u && !triangles_xyz) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_scene_bvh_t *bvh = (nmo_scene_bvh_t *)calloc(1u, sizeof(*bvh));
    if (!bvh) {
        return NMO_ERR_NOMEM;
    }
    if (triangle_count == 0u) {
        *out_bvh = bvh;
        return NMO_OK;
    }

    /* Full binary tree over N leaves has at most 2*N - 1 nodes. */
    size_t node_bytes, triangle_bytes, item_bytes;
    if (triangle_count > UINT32_MAX / 2u ||
        !nmo_safe_mul_size(triangle_count * 2u, sizeof(nmo_bvh_node_t), &node_bytes) ||
        !nmo_safe_mul_size(triangle_count, sizeof(nmo_bvh_tri_t), &triangle_bytes) ||
        !nmo_safe_mul_size(triangle_count, sizeof(nmo_bvh_build_tri_t), &item_bytes)) {
        free(bvh);
        return NMO_ERR_NOMEM;
    }
    uint32_t node_cap = triangle_count * 2u;
    bvh->nodes = (nmo_bvh_node_t *)malloc(node_bytes);
    bvh->tris = (nmo_bvh_tri_t *)malloc(triangle_bytes);
    nmo_bvh_build_tri_t *items = (nmo_bvh_build_tri_t *)malloc(item_bytes);
    if (!bvh->nodes || !bvh->tris || !items) {
        free(items);
        nmo_scene_bvh_destroy(bvh);
        return NMO_ERR_NOMEM;
    }

    bvh->node_capacity = node_cap;
    bvh->node_count = 1u;
    bvh->tri_count = triangle_count;

    for (uint32_t i = 0; i < triangle_count; ++i) {
        const float *p = &triangles_xyz[(size_t)i * 9u];
        const float *v0 = &p[0];
        const float *v1 = &p[3];
        const float *v2 = &p[6];
        nmo_bvh_build_tri_t *it = &items[i];
        it->src_idx = i;
        for (int k = 0; k < 3; ++k) {
            it->bmin[k] = minf32(v0[k], minf32(v1[k], v2[k]));
            it->bmax[k] = maxf32(v0[k], maxf32(v1[k], v2[k]));
            it->centroid[k] = (v0[k] + v1[k] + v2[k]) * (1.0f / 3.0f);
        }
    }

    bvh_build_recursive(bvh, items, 0u, 0u, triangle_count, 0u);

    /* Pack triangles into contiguous leaf traversal order with precomputed edges. */
    for (uint32_t i = 0; i < triangle_count; ++i) {
        uint32_t src = items[i].src_idx;
        const float *p = &triangles_xyz[(size_t)src * 9u];
        nmo_bvh_tri_t *dst = &bvh->tris[i];
        dst->v0[0] = p[0];
        dst->v0[1] = p[1];
        dst->v0[2] = p[2];
        dst->e1[0] = p[3] - p[0];
        dst->e1[1] = p[4] - p[1];
        dst->e1[2] = p[5] - p[2];
        dst->e2[0] = p[6] - p[0];
        dst->e2[1] = p[7] - p[1];
        dst->e2[2] = p[8] - p[2];
        dst->object_id = object_ids ? (int32_t)object_ids[src] : 0;
    }

    free(items);
    *out_bvh = bvh;
    return NMO_OK;
}

NMO_API void nmo_scene_bvh_destroy(nmo_scene_bvh_t *bvh) {
    if (!bvh) {
        return;
    }
    free(bvh->nodes);
    free(bvh->tris);
    free(bvh);
}

NMO_API uint32_t nmo_scene_bvh_triangle_count(const nmo_scene_bvh_t *bvh) {
    return bvh ? bvh->tri_count : 0u;
}

NMO_API uint32_t nmo_scene_bvh_node_count(const nmo_scene_bvh_t *bvh) {
    return bvh ? bvh->node_count : 0u;
}

typedef struct nmo_ray_prep {
    double ox, oy, oz;
    double dx, dy, dz;
    double inv_dx, inv_dy, inv_dz;
    bool zero_x, zero_y, zero_z;
} nmo_ray_prep_t;

static inline void ray_prep_init(
    nmo_ray_prep_t *r,
    const float origin[3],
    const float dir[3]) {
    r->ox = (double)origin[0];
    r->oy = (double)origin[1];
    r->oz = (double)origin[2];
    r->dx = (double)dir[0];
    r->dy = (double)dir[1];
    r->dz = (double)dir[2];
    r->zero_x = fabs(r->dx) <= 1e-12;
    r->zero_y = fabs(r->dy) <= 1e-12;
    r->zero_z = fabs(r->dz) <= 1e-12;
    r->inv_dx = r->zero_x ? 0.0 : (1.0 / r->dx);
    r->inv_dy = r->zero_y ? 0.0 : (1.0 / r->dy);
    r->inv_dz = r->zero_z ? 0.0 : (1.0 / r->dz);
}

static inline bool ray_slab_hit(
    const nmo_ray_prep_t *r,
    const float bmin[3],
    const float bmax[3],
    double t_min,
    double t_max,
    double *out_near) {
    double lo = t_min;
    double hi = t_max;

    if (r->zero_x) {
        if (r->ox < (double)bmin[0] - 1e-6 || r->ox > (double)bmax[0] + 1e-6) {
            return false;
        }
    } else {
        double t1 = ((double)bmin[0] - r->ox) * r->inv_dx;
        double t2 = ((double)bmax[0] - r->ox) * r->inv_dx;
        if (t1 > t2) {
            double tmp = t1;
            t1 = t2;
            t2 = tmp;
        }
        if (t1 > lo) lo = t1;
        if (t2 < hi) hi = t2;
        if (lo > hi) return false;
    }

    if (r->zero_y) {
        if (r->oy < (double)bmin[1] - 1e-6 || r->oy > (double)bmax[1] + 1e-6) {
            return false;
        }
    } else {
        double t1 = ((double)bmin[1] - r->oy) * r->inv_dy;
        double t2 = ((double)bmax[1] - r->oy) * r->inv_dy;
        if (t1 > t2) {
            double tmp = t1;
            t1 = t2;
            t2 = tmp;
        }
        if (t1 > lo) lo = t1;
        if (t2 < hi) hi = t2;
        if (lo > hi) return false;
    }

    if (r->zero_z) {
        if (r->oz < (double)bmin[2] - 1e-6 || r->oz > (double)bmax[2] + 1e-6) {
            return false;
        }
    } else {
        double t1 = ((double)bmin[2] - r->oz) * r->inv_dz;
        double t2 = ((double)bmax[2] - r->oz) * r->inv_dz;
        if (t1 > t2) {
            double tmp = t1;
            t1 = t2;
            t2 = tmp;
        }
        if (t1 > lo) lo = t1;
        if (t2 < hi) hi = t2;
        if (lo > hi) return false;
    }

    *out_near = lo;
    return true;
}

static void bvh_cast_single(
    const nmo_scene_bvh_t *bvh,
    const nmo_ray_prep_t *ray,
    double t_min,
    double t_max,
    float *out_t,
    int32_t *out_obj) {
    if (bvh->node_count == 0u || t_max <= t_min) {
        *out_t = (float)t_max;
        *out_obj = -1;
        return;
    }

    double best_t = t_max;
    int32_t best_obj = -1;

    double root_near = 0.0;
    if (!ray_slab_hit(ray, bvh->nodes[0].bmin, bvh->nodes[0].bmax, t_min, best_t, &root_near)) {
        *out_t = (float)t_max;
        *out_obj = -1;
        return;
    }

    uint32_t stack[128];
    double near_stack[128];
    uint32_t sp = 0;
    stack[sp] = 0u;
    near_stack[sp] = root_near;
    ++sp;

    while (sp > 0u) {
        --sp;
        if (near_stack[sp] >= best_t) {
            continue;
        }
        const nmo_bvh_node_t *node = &bvh->nodes[stack[sp]];
        if (node->count > 0u) {
            uint32_t end = node->left_first + node->count;
            for (uint32_t ti = node->left_first; ti < end; ++ti) {
                const nmo_bvh_tri_t *tri = &bvh->tris[ti];
                double e1x = (double)tri->e1[0], e1y = (double)tri->e1[1], e1z = (double)tri->e1[2];
                double e2x = (double)tri->e2[0], e2y = (double)tri->e2[1], e2z = (double)tri->e2[2];

                /* h = d x e2 */
                double hx = ray->dy * e2z - ray->dz * e2y;
                double hy = ray->dz * e2x - ray->dx * e2z;
                double hz = ray->dx * e2y - ray->dy * e2x;

                double a = e1x * hx + e1y * hy + e1z * hz;
                if (fabs(a) <= 1e-9) {
                    continue;
                }
                double f = 1.0 / a;
                double sx = ray->ox - (double)tri->v0[0];
                double sy = ray->oy - (double)tri->v0[1];
                double sz = ray->oz - (double)tri->v0[2];

                double u = f * (sx * hx + sy * hy + sz * hz);
                if (u < -1e-6 || u > 1.0 + 1e-6) {
                    continue;
                }

                /* q = s x e1 */
                double qx = sy * e1z - sz * e1y;
                double qy = sz * e1x - sx * e1z;
                double qz = sx * e1y - sy * e1x;

                double v = f * (ray->dx * qx + ray->dy * qy + ray->dz * qz);
                if (v < -1e-6 || (u + v) > 1.0 + 1e-6) {
                    continue;
                }

                double t = f * (e2x * qx + e2y * qy + e2z * qz);
                if (t >= t_min && t < best_t) {
                    best_t = t;
                    best_obj = tri->object_id;
                }
            }
        } else {
            uint32_t left_i = node->left_first;
            uint32_t right_i = left_i + 1u;
            double near_l = 0.0, near_r = 0.0;
            bool hit_l = ray_slab_hit(
                ray, bvh->nodes[left_i].bmin, bvh->nodes[left_i].bmax, t_min, best_t, &near_l);
            bool hit_r = ray_slab_hit(
                ray, bvh->nodes[right_i].bmin, bvh->nodes[right_i].bmax, t_min, best_t, &near_r);

            if (hit_l && hit_r) {
                /* Visit closer child first to shrink best_t rapidly. */
                if (near_l <= near_r) {
                    if (sp + 2u <= 128u) {
                        stack[sp] = right_i;
                        near_stack[sp] = near_r;
                        ++sp;
                        stack[sp] = left_i;
                        near_stack[sp] = near_l;
                        ++sp;
                    }
                } else {
                    if (sp + 2u <= 128u) {
                        stack[sp] = left_i;
                        near_stack[sp] = near_l;
                        ++sp;
                        stack[sp] = right_i;
                        near_stack[sp] = near_r;
                        ++sp;
                    }
                }
            } else if (hit_l) {
                if (sp + 1u <= 128u) {
                    stack[sp] = left_i;
                    near_stack[sp] = near_l;
                    ++sp;
                }
            } else if (hit_r) {
                if (sp + 1u <= 128u) {
                    stack[sp] = right_i;
                    near_stack[sp] = near_r;
                    ++sp;
                }
            }
        }
    }

    *out_t = (float)best_t;
    *out_obj = best_obj;
}

NMO_API nmo_status_t nmo_scene_bvh_cast_parallel_batch(
    const nmo_scene_bvh_t *bvh,
    const float *origins_xyz,
    uint32_t ray_count,
    const float dir_unit[3],
    float t_min,
    float t_max,
    float *out_hit_t,
    int32_t *out_hit_object_id) {
    if (!bvh || !dir_unit || !(t_max >= t_min)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (ray_count == 0u) {
        return NMO_OK;
    }
    if (!origins_xyz || !out_hit_t || !out_hit_object_id) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_ray_prep_t ray;
    float zero_origin[3] = {0.0f, 0.0f, 0.0f};
    ray_prep_init(&ray, zero_origin, dir_unit);
    double d_tmin = (double)t_min;
    double d_tmax = (double)t_max;

    for (uint32_t i = 0; i < ray_count; ++i) {
        const float *o = &origins_xyz[(size_t)i * 3u];
        ray.ox = (double)o[0];
        ray.oy = (double)o[1];
        ray.oz = (double)o[2];
        bvh_cast_single(bvh, &ray, d_tmin, d_tmax, &out_hit_t[i], &out_hit_object_id[i]);
    }
    return NMO_OK;
}

NMO_API nmo_status_t nmo_scene_bvh_cast_rays(
    const nmo_scene_bvh_t *bvh,
    const float *origins_xyz,
    const float *dirs_xyz,
    uint32_t ray_count,
    float t_min,
    float t_max,
    float *out_hit_t,
    int32_t *out_hit_object_id) {
    if (!bvh || !(t_max >= t_min)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (ray_count == 0u) {
        return NMO_OK;
    }
    if (!origins_xyz || !dirs_xyz || !out_hit_t || !out_hit_object_id) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    double d_tmin = (double)t_min;
    double d_tmax = (double)t_max;
    for (uint32_t i = 0; i < ray_count; ++i) {
        nmo_ray_prep_t ray;
        ray_prep_init(&ray, &origins_xyz[(size_t)i * 3u], &dirs_xyz[(size_t)i * 3u]);
        bvh_cast_single(bvh, &ray, d_tmin, d_tmax, &out_hit_t[i], &out_hit_object_id[i]);
    }
    return NMO_OK;
}

/* ============================================================================
 * World-space document scene geometry extraction
 * ============================================================================ */

struct nmo_scene_geometry {
    uint32_t entity_count;
    uint32_t triangle_count;
    nmo_scene_entity_span_t *entities;
    float *positions_xyz;
    float *normals_xyz;
    float *uvs_uv;
    uint32_t *tri_entity_index;
    nmo_object_id_t *tri_material_id;
    uint32_t *tri_material_slot;
};

typedef struct nmo_extract_cand {
    nmo_object_id_t entity_id;
    nmo_object_id_t mesh_id;
    const nmo_3dentity_state_t *entity_state;
    const nmo_mesh_state_t *mesh_state;
    uint32_t valid_tri_count;
} nmo_extract_cand_t;

typedef struct nmo_derived_normals_entry {
    nmo_object_id_t mesh_id;
    nmo_vector_t *normals;
} nmo_derived_normals_entry_t;

static const nmo_vector_t *find_or_build_derived_normals(
    nmo_object_id_t mesh_id,
    const nmo_mesh_state_t *mesh,
    nmo_derived_normals_entry_t **entries,
    size_t *entry_count,
    size_t *entry_cap,
    bool *out_oom) {
    for (size_t i = 0; i < *entry_count; ++i) {
        if ((*entries)[i].mesh_id == mesh_id) {
            return (*entries)[i].normals;
        }
    }
    if (!nmo_mesh_normals_are_derived(mesh) || mesh->vertex_count == 0u) {
        return NULL;
    }
    nmo_vector_t *built = (nmo_vector_t *)malloc((size_t)mesh->vertex_count * sizeof(nmo_vector_t));
    if (!built) {
        *out_oom = true;
        return NULL;
    }
    if (nmo_mesh_build_vertex_normals(mesh, built) != NMO_OK) {
        free(built);
        return NULL;
    }
    if (*entry_count == *entry_cap) {
        size_t new_cap = (*entry_cap == 0u) ? 32u : (*entry_cap * 2u);
        nmo_derived_normals_entry_t *grown = (nmo_derived_normals_entry_t *)realloc(
            *entries, new_cap * sizeof(nmo_derived_normals_entry_t));
        if (!grown) {
            free(built);
            *out_oom = true;
            return NULL;
        }
        *entries = grown;
        *entry_cap = new_cap;
    }
    (*entries)[*entry_count].mesh_id = mesh_id;
    (*entries)[*entry_count].normals = built;
    *entry_count += 1u;
    return built;
}

static void free_derived_normals(nmo_derived_normals_entry_t *entries, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        free(entries[i].normals);
    }
    free(entries);
}

NMO_API nmo_status_t nmo_document_extract_scene_geometry(
    const nmo_document_t *document,
    uint32_t flags,
    nmo_scene_geometry_t **out_geometry) {
    if (out_geometry) {
        *out_geometry = NULL;
    }
    if (!document || !out_geometry) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    const nmo_object_repository_t *repo = nmo_document_get_repository(document);
    if (!repo) {
        return NMO_ERR_INVALID_STATE;
    }

    const bool include_hidden = (flags & NMO_SCENE_EXTRACT_INCLUDE_HIDDEN) != 0u;
    const bool derive_normals = (flags & NMO_SCENE_EXTRACT_DERIVE_NORMALS) != 0u;
    const nmo_class_id_t base_cid =
        (flags & NMO_SCENE_EXTRACT_ALL_3D_ENTITIES) != 0u ? NMO_CID_3DENTITY : NMO_CID_3DOBJECT;

    const size_t obj_count = nmo_object_repository_get_count(repo);
    nmo_extract_cand_t *cands = NULL;
    size_t cand_count = 0u;
    size_t cand_cap = 0u;
    uint64_t total_tris = 0u;
    uint32_t max_verts = 0u;

    /* Pass 1: collect matching entities and valid triangle counts. */
    for (size_t i = 0; i < obj_count; ++i) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(repo, i);
        if (!obj) {
            continue;
        }
        const nmo_class_id_t cid = nmo_object_get_class_id(obj);
        if (cid != base_cid && !nmo_document_class_is_derived(document, cid, base_cid)) {
            continue;
        }
        const nmo_3dentity_state_t *ent = (const nmo_3dentity_state_t *)nmo_object_get_state(obj);
        if (!ent) {
            continue;
        }
        const uint32_t vis = ent->base.base.base.base.visibility_flags;
        if (!include_hidden && (vis & NMO_CKOBJECT_VISIBLE) == 0u) {
            continue;
        }
        const nmo_object_id_t mesh_id = nmo_ref_runtime_id(&ent->current_mesh);
        if (mesh_id == NMO_OBJECT_ID_NONE) {
            continue;
        }
        nmo_object_t *mesh_obj = nmo_object_repository_find_by_id(repo, mesh_id);
        if (!mesh_obj) {
            continue;
        }
        const nmo_class_id_t mcid = nmo_object_get_class_id(mesh_obj);
        if (mcid != NMO_CID_MESH && !nmo_document_class_is_derived(document, mcid, NMO_CID_MESH)) {
            continue;
        }
        const nmo_mesh_state_t *mesh = (const nmo_mesh_state_t *)nmo_object_get_state(mesh_obj);
        if (!mesh) {
            continue;
        }

        uint32_t valid_tris = 0u;
        if (mesh->vertices != NULL && mesh->face_vertex_indices != NULL &&
            mesh->vertex_count > 0u && mesh->face_count > 0u) {
            const uint32_t vcount = mesh->vertex_count;
            const uint32_t fcount = mesh->face_count;
            for (uint32_t fi = 0; fi < fcount; ++fi) {
                const uint16_t ia = mesh->face_vertex_indices[(size_t)fi * 3u + 0u];
                const uint16_t ib = mesh->face_vertex_indices[(size_t)fi * 3u + 1u];
                const uint16_t ic = mesh->face_vertex_indices[(size_t)fi * 3u + 2u];
                if (ia < vcount && ib < vcount && ic < vcount) {
                    ++valid_tris;
                }
            }
            if (vcount > max_verts) {
                max_verts = vcount;
            }
        }

        if (cand_count == cand_cap) {
            size_t new_cap = (cand_cap == 0u) ? 64u : (cand_cap * 2u);
            nmo_extract_cand_t *grown = (nmo_extract_cand_t *)realloc(
                cands, new_cap * sizeof(nmo_extract_cand_t));
            if (!grown) {
                free(cands);
                return NMO_ERR_NOMEM;
            }
            cands = grown;
            cand_cap = new_cap;
        }
        cands[cand_count].entity_id = nmo_object_get_id(obj);
        cands[cand_count].mesh_id = mesh_id;
        cands[cand_count].entity_state = ent;
        cands[cand_count].mesh_state = mesh;
        cands[cand_count].valid_tri_count = valid_tris;
        ++cand_count;
        total_tris += valid_tris;
    }

    if (cand_count > UINT32_MAX || total_tris > UINT32_MAX ||
        (total_tris > 0u && (size_t)total_tris > SIZE_MAX / (9u * sizeof(float)))) {
        free(cands);
        return NMO_ERR_NOMEM;
    }

    nmo_scene_geometry_t *geom = (nmo_scene_geometry_t *)calloc(1u, sizeof(nmo_scene_geometry_t));
    if (!geom) {
        free(cands);
        return NMO_ERR_NOMEM;
    }
    geom->entity_count = (uint32_t)cand_count;
    geom->triangle_count = (uint32_t)total_tris;

    if (cand_count == 0u) {
        free(cands);
        *out_geometry = geom;
        return NMO_OK;
    }

    geom->entities =
        (nmo_scene_entity_span_t *)malloc(cand_count * sizeof(nmo_scene_entity_span_t));
    if (!geom->entities) {
        free(cands);
        nmo_scene_geometry_destroy(geom);
        return NMO_ERR_NOMEM;
    }

    if (total_tris > 0u) {
        const size_t ntris = (size_t)total_tris;
        geom->positions_xyz = (float *)malloc(ntris * 9u * sizeof(float));
        geom->normals_xyz = (float *)malloc(ntris * 9u * sizeof(float));
        geom->uvs_uv = (float *)malloc(ntris * 6u * sizeof(float));
        geom->tri_entity_index = (uint32_t *)malloc(ntris * sizeof(uint32_t));
        geom->tri_material_id = (nmo_object_id_t *)malloc(ntris * sizeof(nmo_object_id_t));
        geom->tri_material_slot = (uint32_t *)malloc(ntris * sizeof(uint32_t));
        if (!geom->positions_xyz || !geom->normals_xyz || !geom->uvs_uv ||
            !geom->tri_entity_index || !geom->tri_material_id || !geom->tri_material_slot) {
            free(cands);
            nmo_scene_geometry_destroy(geom);
            return NMO_ERR_NOMEM;
        }
    }

    float *scratch_pos = NULL;
    float *scratch_nrm = NULL;
    if (max_verts > 0u) {
        scratch_pos = (float *)malloc((size_t)max_verts * 3u * sizeof(float));
        scratch_nrm = (float *)malloc((size_t)max_verts * 3u * sizeof(float));
        if (!scratch_pos || !scratch_nrm) {
            free(scratch_pos);
            free(scratch_nrm);
            free(cands);
            nmo_scene_geometry_destroy(geom);
            return NMO_ERR_NOMEM;
        }
    }

    nmo_derived_normals_entry_t *derived_cache = NULL;
    size_t derived_count = 0u;
    size_t derived_cap = 0u;
    bool derived_oom = false;

    uint32_t tri_cursor = 0u;
    for (size_t ei = 0; ei < cand_count; ++ei) {
        const nmo_extract_cand_t *c = &cands[ei];
        const nmo_3dentity_state_t *ent = c->entity_state;
        const nmo_mesh_state_t *mesh = c->mesh_state;
        const float *m = ent->world_matrix;

        nmo_scene_entity_span_t *span = &geom->entities[ei];
        span->entity_id = c->entity_id;
        span->mesh_id = c->mesh_id;
        span->first_triangle = tri_cursor;
        span->triangle_count = c->valid_tri_count;
        span->visibility_flags = ent->base.base.base.base.visibility_flags;
        memcpy(span->world_matrix, m, sizeof(span->world_matrix));

        if (c->valid_tri_count == 0u) {
            span->bbox_min[0] = span->bbox_max[0] = m[12];
            span->bbox_min[1] = span->bbox_max[1] = m[13];
            span->bbox_min[2] = span->bbox_max[2] = m[14];
            continue;
        }

        const nmo_vector_t *derived_nrm = NULL;
        if (derive_normals) {
            derived_nrm = find_or_build_derived_normals(
                c->mesh_id, mesh, &derived_cache, &derived_count, &derived_cap, &derived_oom);
            if (derived_oom) {
                free_derived_normals(derived_cache, derived_count);
                free(scratch_pos);
                free(scratch_nrm);
                free(cands);
                nmo_scene_geometry_destroy(geom);
                return NMO_ERR_NOMEM;
            }
        }

        /* Cofactor / inverse-transpose matrix for normal transformation. */
        const double m0 = (double)m[0], m1 = (double)m[1], m2 = (double)m[2];
        const double m4 = (double)m[4], m5 = (double)m[5], m6 = (double)m[6];
        const double m8 = (double)m[8], m9 = (double)m[9], m10 = (double)m[10];
        const double m12 = (double)m[12], m13 = (double)m[13], m14 = (double)m[14];

        const double c00 = m5 * m10 - m6 * m9;
        const double c01 = m6 * m8 - m4 * m10;
        const double c02 = m4 * m9 - m5 * m8;
        const double c10 = m9 * m2 - m10 * m1;
        const double c11 = m10 * m0 - m8 * m2;
        const double c12 = m8 * m1 - m9 * m0;
        const double c20 = m1 * m6 - m2 * m5;
        const double c21 = m2 * m4 - m0 * m6;
        const double c22 = m0 * m5 - m1 * m4;
        const double det = m0 * c00 + m1 * c01 + m2 * c02;

        double n00, n01, n02, n10, n11, n12, n20, n21, n22;
        if (fabs(det) > 1e-12) {
            const double inv_det = 1.0 / det;
            n00 = c00 * inv_det; n01 = c01 * inv_det; n02 = c02 * inv_det;
            n10 = c10 * inv_det; n11 = c11 * inv_det; n12 = c12 * inv_det;
            n20 = c20 * inv_det; n21 = c21 * inv_det; n22 = c22 * inv_det;
        } else {
            n00 = m0; n01 = m1; n02 = m2;
            n10 = m4; n11 = m5; n12 = m6;
            n20 = m8; n21 = m9; n22 = m10;
        }

        const uint32_t vcount = mesh->vertex_count;
        for (uint32_t vi = 0; vi < vcount; ++vi) {
            const nmo_vertex_t *v = &mesh->vertices[vi];
            const double px = (double)v->position.x;
            const double py = (double)v->position.y;
            const double pz = (double)v->position.z;
            scratch_pos[(size_t)vi * 3u + 0u] = (float)(px * m0 + py * m4 + pz * m8 + m12);
            scratch_pos[(size_t)vi * 3u + 1u] = (float)(px * m1 + py * m5 + pz * m9 + m13);
            scratch_pos[(size_t)vi * 3u + 2u] = (float)(px * m2 + py * m6 + pz * m10 + m14);

            const nmo_vector_t src_n = derived_nrm ? derived_nrm[vi] : v->normal;
            const double nx = (double)src_n.x;
            const double ny = (double)src_n.y;
            const double nz = (double)src_n.z;
            const double rx = nx * n00 + ny * n10 + nz * n20;
            const double ry = nx * n01 + ny * n11 + nz * n21;
            const double rz = nx * n02 + ny * n12 + nz * n22;
            const double ln = sqrt(rx * rx + ry * ry + rz * rz);
            if (ln > 1e-12) {
                const double inv_ln = 1.0 / ln;
                scratch_nrm[(size_t)vi * 3u + 0u] = (float)(rx * inv_ln);
                scratch_nrm[(size_t)vi * 3u + 1u] = (float)(ry * inv_ln);
                scratch_nrm[(size_t)vi * 3u + 2u] = (float)(rz * inv_ln);
            } else {
                scratch_nrm[(size_t)vi * 3u + 0u] = 0.0f;
                scratch_nrm[(size_t)vi * 3u + 1u] = 0.0f;
                scratch_nrm[(size_t)vi * 3u + 2u] = 0.0f;
            }
        }

        float bmin[3] = {FLT_MAX, FLT_MAX, FLT_MAX};
        float bmax[3] = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
        const uint32_t mcount = mesh->material_groups != NULL ? mesh->material_group_count : 0u;
        const nmo_object_id_t default_mat_id =
            mcount > 0u ? nmo_ref_runtime_id(&mesh->material_groups[0].material) : NMO_OBJECT_ID_NONE;
        const uint32_t fcount = mesh->face_count;

        for (uint32_t fi = 0; fi < fcount; ++fi) {
            const uint16_t ia = mesh->face_vertex_indices[(size_t)fi * 3u + 0u];
            const uint16_t ib = mesh->face_vertex_indices[(size_t)fi * 3u + 1u];
            const uint16_t ic = mesh->face_vertex_indices[(size_t)fi * 3u + 2u];
            if (ia >= vcount || ib >= vcount || ic >= vcount) {
                continue;
            }

            const uint16_t idx3[3] = {ia, ib, ic};
            float *dst_p = &geom->positions_xyz[(size_t)tri_cursor * 9u];
            float *dst_n = &geom->normals_xyz[(size_t)tri_cursor * 9u];
            float *dst_uv = &geom->uvs_uv[(size_t)tri_cursor * 6u];

            for (uint32_t k = 0; k < 3u; ++k) {
                const uint32_t vi = idx3[k];
                const float *sp = &scratch_pos[(size_t)vi * 3u];
                const float *sn = &scratch_nrm[(size_t)vi * 3u];
                dst_p[k * 3u + 0u] = sp[0];
                dst_p[k * 3u + 1u] = sp[1];
                dst_p[k * 3u + 2u] = sp[2];
                dst_n[k * 3u + 0u] = sn[0];
                dst_n[k * 3u + 1u] = sn[1];
                dst_n[k * 3u + 2u] = sn[2];
                dst_uv[k * 2u + 0u] = mesh->vertices[vi].uv.x;
                dst_uv[k * 2u + 1u] = mesh->vertices[vi].uv.y;

                if (sp[0] < bmin[0]) bmin[0] = sp[0];
                if (sp[1] < bmin[1]) bmin[1] = sp[1];
                if (sp[2] < bmin[2]) bmin[2] = sp[2];
                if (sp[0] > bmax[0]) bmax[0] = sp[0];
                if (sp[1] > bmax[1]) bmax[1] = sp[1];
                if (sp[2] > bmax[2]) bmax[2] = sp[2];
            }

            const uint32_t raw_slot = mesh->faces != NULL ? mesh->faces[fi].material_group_idx : 0u;
            const uint32_t resolved_slot =
                (mcount == 0u) ? UINT32_MAX : ((raw_slot < mcount) ? raw_slot : 0u);
            const nmo_object_id_t mat_id =
                (mcount == 0u)
                    ? NMO_OBJECT_ID_NONE
                    : ((raw_slot < mcount)
                           ? nmo_ref_runtime_id(&mesh->material_groups[raw_slot].material)
                           : default_mat_id);

            geom->tri_entity_index[tri_cursor] = (uint32_t)ei;
            geom->tri_material_id[tri_cursor] = mat_id;
            geom->tri_material_slot[tri_cursor] = resolved_slot;
            ++tri_cursor;
        }

        span->bbox_min[0] = bmin[0]; span->bbox_min[1] = bmin[1]; span->bbox_min[2] = bmin[2];
        span->bbox_max[0] = bmax[0]; span->bbox_max[1] = bmax[1]; span->bbox_max[2] = bmax[2];
    }

    free_derived_normals(derived_cache, derived_count);
    free(scratch_pos);
    free(scratch_nrm);
    free(cands);
    *out_geometry = geom;
    return NMO_OK;
}

NMO_API void nmo_scene_geometry_destroy(nmo_scene_geometry_t *geometry) {
    if (!geometry) {
        return;
    }
    free(geometry->entities);
    free(geometry->positions_xyz);
    free(geometry->normals_xyz);
    free(geometry->uvs_uv);
    free(geometry->tri_entity_index);
    free(geometry->tri_material_id);
    free(geometry->tri_material_slot);
    free(geometry);
}

NMO_API nmo_status_t nmo_scene_geometry_view(
    const nmo_scene_geometry_t *geometry,
    nmo_scene_geometry_view_t *out_view) {
    if (out_view) {
        memset(out_view, 0, sizeof(*out_view));
    }
    if (!geometry || !out_view) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    out_view->entity_count = geometry->entity_count;
    out_view->triangle_count = geometry->triangle_count;
    out_view->entities = geometry->entities;
    out_view->positions_xyz = geometry->positions_xyz;
    out_view->normals_xyz = geometry->normals_xyz;
    out_view->uvs_uv = geometry->uvs_uv;
    out_view->tri_entity_index = geometry->tri_entity_index;
    out_view->tri_material_id = geometry->tri_material_id;
    out_view->tri_material_slot = geometry->tri_material_slot;
    return NMO_OK;
}
