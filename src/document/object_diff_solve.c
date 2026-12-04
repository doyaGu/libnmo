/**
 * @file object_diff_solve.c
 * @brief Similarity flooding (tag-grouped, edge-deduplicated) and Hungarian
 *        assignment for semantic object diffing.
 */

#include "object_diff_internal.h"

#include "core/nmo_hash.h"

#include <math.h>
#include <stdalign.h>
#include <stdlib.h>
#include <string.h>

static size_t solve_next_pow2(size_t n)
{
    size_t cap = 16u;
    while (cap < n && cap <= (SIZE_MAX >> 1)) {
        cap <<= 1;
    }
    return cap;
}

static uint64_t solve_hash_u64(uint64_t x)
{
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdull;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ull;
    x ^= x >> 33;
    return x;
}

/* ============================================================================
 * Similarity Flooding (Tag-Grouped, Edge-Deduplicated, Zero-ULP Equivalent)
 * ============================================================================ */

typedef struct {
    uint64_t tag;           /* ((uint64_t)kind << 32) | (uint64_t)other_class */
    int32_t anchored_other; /* >= 0 if anchored partner index; -1 otherwise */
    int32_t mat_slot;       /* >= 0 if unmatched matrix index; -1 otherwise */
    uint32_t mat_pos;       /* row (side 1) or col (side 2) in mat_slot */
    uint32_t other;         /* graph node index */
    uint16_t dense_rank;    /* ascending original-order rank within active edges */
    uint16_t pad_;
} flood_edge_t;

typedef struct {
    uint32_t orig_count;
    uint32_t active_start;
    uint32_t active_count;
    uint64_t tag_mask;
    uint64_t list_hash;
    bool grouped; /* true iff orig_count <= 64 and edges sorted by (tag, dense_rank) */
} flood_node_slice_t;

typedef struct {
    flood_node_slice_t *slices;
    flood_edge_t *edges;
} flood_edge_store_t;

static void flood_edge_store_destroy(nmo_allocator_t *allocator, flood_edge_store_t *store)
{
    if (!store) return;
    nmo_object_diff_free(allocator, store->slices);
    nmo_object_diff_free(allocator, store->edges);
    memset(store, 0, sizeof(*store));
}

static bool flood_edge_store_build(const graph_side_t *g,
                                   bool is_out,
                                   const int *anchored,
                                   const int *slot,
                                   const int *pos,
                                   nmo_allocator_t *allocator,
                                   flood_edge_store_t *out)
{
    memset(out, 0, sizeof(*out));
    if (!g->count) return true;

    const topo_edge_t *src_edges = is_out ? g->out_edges : g->in_edges;
    out->slices = (flood_node_slice_t *)nmo_object_diff_alloc_array(
        allocator, g->count, sizeof(flood_node_slice_t), _Alignof(flood_node_slice_t), true);
    if (!out->slices) return false;

    size_t active_total = 0;
    for (size_t i = 0; i < g->count; i++) {
        size_t start = is_out ? g->nodes[i].out_start : g->nodes[i].in_start;
        size_t count = is_out ? g->nodes[i].out_count : g->nodes[i].in_count;
        out->slices[i].orig_count = (uint32_t)count;
        for (size_t k = 0; k < count; k++) {
            uint32_t o = src_edges[start + k].other;
            if (anchored[o] >= 0 || slot[o] >= 0) {
                active_total++;
            }
        }
    }

    if (active_total > 0) {
        out->edges = (flood_edge_t *)nmo_object_diff_alloc_array(
            allocator, active_total, sizeof(flood_edge_t), _Alignof(flood_edge_t), true);
        if (!out->edges) {
            flood_edge_store_destroy(allocator, out);
            return false;
        }
    }

    size_t write_pos = 0;
    for (size_t i = 0; i < g->count; i++) {
        size_t start = is_out ? g->nodes[i].out_start : g->nodes[i].in_start;
        size_t count = is_out ? g->nodes[i].out_count : g->nodes[i].in_count;
        flood_node_slice_t *sl = &out->slices[i];
        sl->active_start = (uint32_t)write_pos;

        uint32_t ac = 0;
        uint64_t mask = 0ull;
        for (size_t k = 0; k < count; k++) {
            const topo_edge_t *te = &src_edges[start + k];
            uint32_t o = te->other;
            if (anchored[o] < 0 && slot[o] < 0) continue;
            uint64_t tag = ((uint64_t)(uint32_t)te->kind << 32) | (uint64_t)te->other_class;
            flood_edge_t *fe = &out->edges[write_pos++];
            fe->tag = tag;
            fe->anchored_other = (int32_t)anchored[o];
            fe->mat_slot = (int32_t)slot[o];
            fe->mat_pos = slot[o] >= 0 ? (uint32_t)pos[o] : 0u;
            fe->other = o;
            fe->dense_rank = (uint16_t)ac;
            fe->pad_ = 0u;
            mask |= 1ull << (solve_hash_u64(tag) & 63u);
            ac++;
        }
        sl->active_count = ac;
        sl->tag_mask = mask;
        sl->grouped = (count <= 64u);

        if (sl->grouped && ac > 1u) {
            flood_edge_t *arr = &out->edges[sl->active_start];
            for (uint32_t p = 1u; p < ac; p++) {
                flood_edge_t key = arr[p];
                uint32_t q = p;
                while (q > 0u &&
                       (arr[q - 1u].tag > key.tag ||
                        (arr[q - 1u].tag == key.tag && arr[q - 1u].dense_rank > key.dense_rank))) {
                    arr[q] = arr[q - 1u];
                    q--;
                }
                arr[q] = key;
            }
        }

        uint64_t h = solve_hash_u64(((uint64_t)sl->orig_count << 32) | (uint64_t)ac);
        if (ac > 0u) {
            h ^= (uint64_t)nmo_hash_fnv1a(&out->edges[sl->active_start], ac * sizeof(flood_edge_t));
        }
        sl->list_hash = h ? h : 1ull;
    }

    return true;
}

typedef struct {
    uint32_t *rep_of;     /* length n -> [0, unique_count) */
    uint32_t *unique_g;   /* length unique_count -> graph node index */
    size_t unique_count;
} edge_dedup_t;

typedef struct {
    uint64_t hash;
    int32_t head;
} edge_dedup_bucket_t;

static void edge_dedup_destroy(nmo_allocator_t *allocator, edge_dedup_t *d)
{
    if (!d) return;
    nmo_object_diff_free(allocator, d->rep_of);
    nmo_object_diff_free(allocator, d->unique_g);
    memset(d, 0, sizeof(*d));
}

static bool edge_slices_equal(const flood_edge_store_t *store, uint32_t g_a, uint32_t g_b)
{
    const flood_node_slice_t *sa = &store->slices[g_a];
    const flood_node_slice_t *sb = &store->slices[g_b];
    if (sa->orig_count != sb->orig_count || sa->active_count != sb->active_count) {
        return false;
    }
    if (sa->active_count == 0u) return true;
    return memcmp(&store->edges[sa->active_start],
                  &store->edges[sb->active_start],
                  (size_t)sa->active_count * sizeof(flood_edge_t)) == 0;
}

static bool edge_dedup_build(const uint32_t *u,
                             size_t n,
                             const flood_edge_store_t *store,
                             nmo_allocator_t *allocator,
                             edge_dedup_t *out)
{
    memset(out, 0, sizeof(*out));
    if (!n) return true;

    out->rep_of = (uint32_t *)nmo_object_diff_alloc_array(
        allocator, n, sizeof(uint32_t), _Alignof(uint32_t), false);
    out->unique_g = (uint32_t *)nmo_object_diff_alloc_array(
        allocator, n, sizeof(uint32_t), _Alignof(uint32_t), false);
    size_t bcap = solve_next_pow2(n * 2u + 1u);
    edge_dedup_bucket_t *buckets = (edge_dedup_bucket_t *)nmo_object_diff_alloc_array(
        allocator, bcap, sizeof(edge_dedup_bucket_t), _Alignof(edge_dedup_bucket_t), true);
    int32_t *next_rep = (int32_t *)nmo_object_diff_alloc_array(
        allocator, n, sizeof(int32_t), _Alignof(int32_t), false);
    if (!out->rep_of || !out->unique_g || !buckets || !next_rep) {
        nmo_object_diff_free(allocator, buckets);
        nmo_object_diff_free(allocator, next_rep);
        edge_dedup_destroy(allocator, out);
        return false;
    }

    size_t mask = bcap - 1u;
    size_t ucount = 0;
    for (size_t i = 0; i < n; i++) {
        uint32_t gi = u[i];
        uint64_t h = store->slices[gi].list_hash;
        size_t pos = (size_t)h & mask;
        while (buckets[pos].hash != 0ull && buckets[pos].hash != h) {
            pos = (pos + 1u) & mask;
        }
        if (buckets[pos].hash == 0ull) {
            buckets[pos].hash = h;
            buckets[pos].head = -1;
        }
        int32_t found = -1;
        for (int32_t r = buckets[pos].head; r >= 0; r = next_rep[r]) {
            if (edge_slices_equal(store, gi, out->unique_g[r])) {
                found = r;
                break;
            }
        }
        if (found >= 0) {
            out->rep_of[i] = (uint32_t)found;
        } else {
            uint32_t rid = (uint32_t)ucount++;
            out->unique_g[rid] = gi;
            next_rep[rid] = buckets[pos].head;
            buckets[pos].head = (int32_t)rid;
            out->rep_of[i] = rid;
        }
    }

    nmo_object_diff_free(allocator, buckets);
    nmo_object_diff_free(allocator, next_rep);
    out->unique_count = ucount;
    return true;
}

static inline float flood_edge_score_raw(const class_matrix_array_t *mats,
                                         const flood_edge_t *a,
                                         const flood_edge_t *b)
{
    if (a->anchored_other >= 0) {
        return ((uint32_t)a->anchored_other == b->other) ? 1.0f : 0.0f;
    }
    if (b->anchored_other >= 0) {
        return 0.0f;
    }
    if (a->mat_slot >= 0 && a->mat_slot == b->mat_slot) {
        const class_matrix_t *m = &mats->items[(size_t)a->mat_slot];
        return m->s[(size_t)a->mat_pos * m->n2 + (size_t)b->mat_pos];
    }
    return 0.0f;
}

static float flood_edge_ctx_grouped_body(const flood_edge_t *a,
                                         const float *const *a_rows,
                                         uint32_t na,
                                         uint32_t orig_na,
                                         const flood_edge_t *b,
                                         uint32_t nb,
                                         uint32_t orig_nb,
                                         float *best_a,
                                         float *best_b)
{
    uint32_t p = 0u;
    uint32_t q = 0u;
    while (p < na && q < nb) {
        uint64_t ta = a[p].tag;
        uint64_t tb = b[q].tag;
        if (ta < tb) {
            p++;
            continue;
        }
        if (tb < ta) {
            q++;
            continue;
        }
        uint32_t p_end = p + 1u;
        while (p_end < na && a[p_end].tag == ta) p_end++;
        uint32_t q_end = q + 1u;
        while (q_end < nb && b[q_end].tag == tb) q_end++;

        for (uint32_t i = p; i < p_end; i++) {
            uint16_t ri = a[i].dense_rank;
            float ba = best_a[ri];
            if (a[i].anchored_other >= 0) {
                uint32_t target = (uint32_t)a[i].anchored_other;
                for (uint32_t j = q; j < q_end; j++) {
                    if (b[j].other == target) {
                        ba = 1.0f;
                        best_b[b[j].dense_rank] = 1.0f;
                    }
                }
            } else {
                const float *row = a_rows[i];
                if (row != NULL) {
                    for (uint32_t j = q; j < q_end; j++) {
                        if (b[j].anchored_other >= 0) continue;
                        float s = row[b[j].mat_pos];
                        if (s > ba) ba = s;
                        uint16_t rj = b[j].dense_rank;
                        if (s > best_b[rj]) best_b[rj] = s;
                    }
                }
            }
            best_a[ri] = ba;
        }

        p = p_end;
        q = q_end;
    }

    float sum_a = 0.0f;
    for (uint32_t i = 0u; i < na; i++) sum_a += best_a[i];
    float sum_b = 0.0f;
    for (uint32_t j = 0u; j < nb; j++) sum_b += best_b[j];
    return 0.5f * ((sum_a / (float)orig_na) + (sum_b / (float)orig_nb));
}

static float flood_edge_ctx_grouped(const flood_edge_t *a,
                                    const float *const *a_rows,
                                    uint32_t na,
                                    uint32_t orig_na,
                                    const flood_edge_t *b,
                                    uint32_t nb,
                                    uint32_t orig_nb)
{
    if (na == 1u && nb == 1u) {
        if (a[0].tag != b[0].tag) return 0.0f;
        float s;
        if (a[0].anchored_other >= 0) {
            s = ((uint32_t)a[0].anchored_other == b[0].other) ? 1.0f : 0.0f;
        } else if (b[0].anchored_other >= 0 || a_rows[0] == NULL) {
            s = 0.0f;
        } else {
            s = a_rows[0][b[0].mat_pos];
        }
        return 0.5f * ((s / (float)orig_na) + (s / (float)orig_nb));
    }

    /* Fixed-size stack zero-inits stay inline as SIMD stores instead of PLT bzero calls. */
    if (na <= 4u && nb <= 4u) {
        float best_a[4] = {0};
        float best_b[4] = {0};
        return flood_edge_ctx_grouped_body(a, a_rows, na, orig_na, b, nb, orig_nb, best_a, best_b);
    }
    if (na <= 16u && nb <= 16u) {
        float best_a[16] = {0};
        float best_b[16] = {0};
        return flood_edge_ctx_grouped_body(a, a_rows, na, orig_na, b, nb, orig_nb, best_a, best_b);
    }
    float best_a[64] = {0};
    float best_b[64] = {0};
    return flood_edge_ctx_grouped_body(a, a_rows, na, orig_na, b, nb, orig_nb, best_a, best_b);
}

static float flood_edge_ctx_fallback(const class_matrix_array_t *mats,
                                     const flood_edge_t *a,
                                     uint32_t na,
                                     uint32_t orig_na,
                                     bool a_grouped,
                                     const flood_edge_t *b,
                                     uint32_t nb,
                                     uint32_t orig_nb,
                                     bool b_grouped)
{
    float sum_a = 0.0f;
    if (a_grouped) {
        float best_a[64] = {0};
        for (uint32_t i = 0u; i < na; i++) {
            float best = 0.0f;
            for (uint32_t j = 0u; j < nb; j++) {
                if (a[i].tag != b[j].tag) continue;
                float s = flood_edge_score_raw(mats, &a[i], &b[j]);
                if (s > best) best = s;
            }
            best_a[a[i].dense_rank] = best;
        }
        for (uint32_t i = 0u; i < na; i++) sum_a += best_a[i];
    } else {
        for (uint32_t i = 0u; i < na; i++) {
            float best = 0.0f;
            for (uint32_t j = 0u; j < nb; j++) {
                if (a[i].tag != b[j].tag) continue;
                float s = flood_edge_score_raw(mats, &a[i], &b[j]);
                if (s > best) best = s;
            }
            sum_a += best;
        }
    }

    float sum_b = 0.0f;
    if (b_grouped) {
        float best_b[64] = {0};
        for (uint32_t j = 0u; j < nb; j++) {
            float best = 0.0f;
            for (uint32_t i = 0u; i < na; i++) {
                if (a[i].tag != b[j].tag) continue;
                float s = flood_edge_score_raw(mats, &a[i], &b[j]);
                if (s > best) best = s;
            }
            best_b[b[j].dense_rank] = best;
        }
        for (uint32_t j = 0u; j < nb; j++) sum_b += best_b[j];
    } else {
        for (uint32_t j = 0u; j < nb; j++) {
            float best = 0.0f;
            for (uint32_t i = 0u; i < na; i++) {
                if (a[i].tag != b[j].tag) continue;
                float s = flood_edge_score_raw(mats, &a[i], &b[j]);
                if (s > best) best = s;
            }
            sum_b += best;
        }
    }
    return 0.5f * ((sum_a / (float)orig_na) + (sum_b / (float)orig_nb));
}

static void compute_ctx_row(const class_matrix_array_t *mats,
                            const flood_edge_store_t *store1,
                            const flood_edge_store_t *store2,
                            uint32_t g1_node,
                            const uint32_t *uniq_g2,
                            size_t k2,
                            float *dst_row)
{
    const flood_node_slice_t *s1 = &store1->slices[g1_node];
    if (s1->active_count == 0u) {
        memset(dst_row, 0, k2 * sizeof(float));
        return;
    }

    const flood_edge_t *a = &store1->edges[s1->active_start];
    uint32_t na = s1->active_count;
    uint32_t orig_na = s1->orig_count;
    uint64_t mask1 = s1->tag_mask;

    const float *a_rows[64];
    if (s1->grouped) {
        for (uint32_t p = 0u; p < na; p++) {
            if (a[p].anchored_other < 0 && a[p].mat_slot >= 0) {
                const class_matrix_t *sm = &mats->items[(size_t)a[p].mat_slot];
                a_rows[p] = &sm->s[(size_t)a[p].mat_pos * sm->n2];
            } else {
                a_rows[p] = NULL;
            }
        }
    }

    for (size_t b_idx = 0; b_idx < k2; b_idx++) {
        const flood_node_slice_t *s2 = &store2->slices[uniq_g2[b_idx]];
        if (s2->active_count == 0u || (mask1 & s2->tag_mask) == 0ull) {
            dst_row[b_idx] = 0.0f;
            continue;
        }
        const flood_edge_t *b = &store2->edges[s2->active_start];
        if (s1->grouped && s2->grouped) {
            dst_row[b_idx] = flood_edge_ctx_grouped(
                a, a_rows, na, orig_na, b, s2->active_count, s2->orig_count);
        } else {
            dst_row[b_idx] = flood_edge_ctx_fallback(
                mats, a, na, orig_na, s1->grouped, b, s2->active_count, s2->orig_count, s2->grouped);
        }
    }
}

typedef struct {
    edge_dedup_t out1;
    edge_dedup_t out2;
    edge_dedup_t in1;
    edge_dedup_t in2;
} mat_flood_dedup_t;

bool nmo_object_diff_run_flood(const graph_side_t *g1,
                               const graph_side_t *g2,
                               const match_state_t *match,
                               class_matrix_array_t *mats)
{
    if (!g1 || !g2 || !match || !mats) return false;
    if (!mats->count) return true;

    nmo_allocator_t *allocator = mats->allocator;
    int *slot1 = (int *)nmo_object_diff_alloc_array(allocator, g1->count, sizeof(int), _Alignof(int), false);
    int *slot2 = (int *)nmo_object_diff_alloc_array(allocator, g2->count, sizeof(int), _Alignof(int), false);
    int *pos1 = (int *)nmo_object_diff_alloc_array(allocator, g1->count, sizeof(int), _Alignof(int), false);
    int *pos2 = (int *)nmo_object_diff_alloc_array(allocator, g2->count, sizeof(int), _Alignof(int), false);
    if ((g1->count && (!slot1 || !pos1)) || (g2->count && (!slot2 || !pos2))) {
        nmo_object_diff_free(allocator, slot1);
        nmo_object_diff_free(allocator, slot2);
        nmo_object_diff_free(allocator, pos1);
        nmo_object_diff_free(allocator, pos2);
        return false;
    }
    for (size_t i = 0; i < g1->count; i++) slot1[i] = pos1[i] = -1;
    for (size_t j = 0; j < g2->count; j++) slot2[j] = pos2[j] = -1;
    for (size_t mi = 0; mi < mats->count; mi++) {
        class_matrix_t *m = &mats->items[mi];
        for (size_t i = 0; i < m->n1; i++) {
            slot1[m->u1[i]] = (int)mi;
            pos1[m->u1[i]] = (int)i;
        }
        for (size_t j = 0; j < m->n2; j++) {
            slot2[m->u2[j]] = (int)mi;
            pos2[m->u2[j]] = (int)j;
        }
    }

    flood_edge_store_t out1_store, in1_store, out2_store, in2_store;
    memset(&out1_store, 0, sizeof(out1_store));
    memset(&in1_store, 0, sizeof(in1_store));
    memset(&out2_store, 0, sizeof(out2_store));
    memset(&in2_store, 0, sizeof(in2_store));
    bool ok =
        flood_edge_store_build(g1, true, match->to2_by1, slot1, pos1, allocator, &out1_store) &&
        flood_edge_store_build(g1, false, match->to2_by1, slot1, pos1, allocator, &in1_store) &&
        flood_edge_store_build(g2, true, match->to1_by2, slot2, pos2, allocator, &out2_store) &&
        flood_edge_store_build(g2, false, match->to1_by2, slot2, pos2, allocator, &in2_store);

    mat_flood_dedup_t *dedups = NULL;
    size_t max_k2 = 0;
    if (ok) {
        dedups = (mat_flood_dedup_t *)nmo_object_diff_alloc_array(
            allocator, mats->count, sizeof(mat_flood_dedup_t), _Alignof(mat_flood_dedup_t), true);
        if (!dedups) ok = false;
    }
    for (size_t mi = 0; ok && mi < mats->count; mi++) {
        const class_matrix_t *m = &mats->items[mi];
        ok = edge_dedup_build(m->u1, m->n1, &out1_store, allocator, &dedups[mi].out1) &&
             edge_dedup_build(m->u2, m->n2, &out2_store, allocator, &dedups[mi].out2) &&
             edge_dedup_build(m->u1, m->n1, &in1_store, allocator, &dedups[mi].in1) &&
             edge_dedup_build(m->u2, m->n2, &in2_store, allocator, &dedups[mi].in2);
        if (ok) {
            if (dedups[mi].out2.unique_count > max_k2) max_k2 = dedups[mi].out2.unique_count;
            if (dedups[mi].in2.unique_count > max_k2) max_k2 = dedups[mi].in2.unique_count;
        }
    }

    float *row_out_buf = NULL;
    float *row_in_buf = NULL;
    if (ok && max_k2 > 0) {
        row_out_buf = (float *)nmo_object_diff_alloc_array(allocator, max_k2, sizeof(float), _Alignof(float), false);
        row_in_buf = (float *)nmo_object_diff_alloc_array(allocator, max_k2, sizeof(float), _Alignof(float), false);
        if (!row_out_buf || !row_in_buf) ok = false;
    }

    const size_t kMaxCacheEntries = 4u * 1024u * 1024u;
    const int kMaxIter = 6;
    const float kEps = 1e-3f;

    for (int iter = 0; ok && iter < kMaxIter; iter++) {
        float max_delta = 0.0f;
        for (size_t mi = 0; mi < mats->count; mi++) {
            class_matrix_t *m = &mats->items[mi];
            const mat_flood_dedup_t *d = &dedups[mi];
            size_t ko1 = d->out1.unique_count;
            size_t ko2 = d->out2.unique_count;
            size_t ki1 = d->in1.unique_count;
            size_t ki2 = d->in2.unique_count;

            float *out_table = NULL;
            float *in_table = NULL;
            size_t out_entries = 0, in_entries = 0;
            if (ko1 < m->n1 && ko1 > 0 && ko2 > 0 &&
                nmo_object_diff_mul_size(ko1, ko2, &out_entries) &&
                out_entries <= kMaxCacheEntries) {
                out_table = (float *)nmo_object_diff_alloc_array(
                    allocator, out_entries, sizeof(float), _Alignof(float), false);
                if (out_table != NULL) {
                    for (size_t a = 0; a < ko1; a++) {
                        compute_ctx_row(mats, &out1_store, &out2_store,
                                        d->out1.unique_g[a], d->out2.unique_g, ko2,
                                        &out_table[a * ko2]);
                    }
                }
            }
            if (ki1 < m->n1 && ki1 > 0 && ki2 > 0 &&
                nmo_object_diff_mul_size(ki1, ki2, &in_entries) &&
                in_entries <= kMaxCacheEntries) {
                in_table = (float *)nmo_object_diff_alloc_array(
                    allocator, in_entries, sizeof(float), _Alignof(float), false);
                if (in_table != NULL) {
                    for (size_t a = 0; a < ki1; a++) {
                        compute_ctx_row(mats, &in1_store, &in2_store,
                                        d->in1.unique_g[a], d->in2.unique_g, ki2,
                                        &in_table[a * ki2]);
                    }
                }
            }

            uint32_t prev_ro = UINT32_MAX;
            uint32_t prev_ri = UINT32_MAX;
            const uint32_t *rep_out2 = d->out2.rep_of;
            const uint32_t *rep_in2 = d->in2.rep_of;

            for (size_t i = 0; i < m->n1; i++) {
                uint32_t ro = d->out1.rep_of[i];
                uint32_t ri = d->in1.rep_of[i];
                const float *orow;
                const float *irow;

                if (out_table != NULL) {
                    orow = &out_table[(size_t)ro * ko2];
                } else {
                    if (ro != prev_ro) {
                        compute_ctx_row(mats, &out1_store, &out2_store,
                                        d->out1.unique_g[ro], d->out2.unique_g, ko2, row_out_buf);
                        prev_ro = ro;
                    }
                    orow = row_out_buf;
                }

                if (in_table != NULL) {
                    irow = &in_table[(size_t)ri * ki2];
                } else {
                    if (ri != prev_ri) {
                        compute_ctx_row(mats, &in1_store, &in2_store,
                                        d->in1.unique_g[ri], d->in2.unique_g, ki2, row_in_buf);
                        prev_ri = ri;
                    }
                    irow = row_in_buf;
                }

                const float *s0_row = &m->s0[i * m->n2];
                float *tmp_row = &m->tmp[i * m->n2];
                for (size_t j = 0; j < m->n2; j++) {
                    float ns = 0.6f * s0_row[j] + 0.25f * orow[rep_out2[j]] + 0.15f * irow[rep_in2[j]];
                    if (ns < 0.0f) ns = 0.0f;
                    if (ns > 1.0f) ns = 1.0f;
                    tmp_row[j] = ns;
                }
            }

            nmo_object_diff_free(allocator, out_table);
            nmo_object_diff_free(allocator, in_table);

            for (size_t k = 0; k < m->n1 * m->n2; k++) {
                float delta = fabsf(m->tmp[k] - m->s[k]);
                if (delta > max_delta) max_delta = delta;
                m->s[k] = m->tmp[k];
            }
        }
        if (max_delta < kEps) break;
    }

    nmo_object_diff_free(allocator, row_out_buf);
    nmo_object_diff_free(allocator, row_in_buf);
    if (dedups != NULL) {
        for (size_t mi = 0; mi < mats->count; mi++) {
            edge_dedup_destroy(allocator, &dedups[mi].out1);
            edge_dedup_destroy(allocator, &dedups[mi].out2);
            edge_dedup_destroy(allocator, &dedups[mi].in1);
            edge_dedup_destroy(allocator, &dedups[mi].in2);
        }
        nmo_object_diff_free(allocator, dedups);
    }
    flood_edge_store_destroy(allocator, &out1_store);
    flood_edge_store_destroy(allocator, &in1_store);
    flood_edge_store_destroy(allocator, &out2_store);
    flood_edge_store_destroy(allocator, &in2_store);
    nmo_object_diff_free(allocator, slot1);
    nmo_object_diff_free(allocator, slot2);
    nmo_object_diff_free(allocator, pos1);
    nmo_object_diff_free(allocator, pos2);
    return ok;
}

/* ============================================================================
 * Hungarian Assignment
 * ============================================================================ */

static bool solve_match_add(match_state_t *m, uint32_t i, uint32_t j, float sim, bool anchor)
{
    if (!m || i >= m->n1 || j >= m->n2) return false;
    if (m->to2_by1[i] >= 0 || m->to1_by2[j] >= 0) return false;
    m->to2_by1[i] = (int)j;
    m->to1_by2[j] = (int)i;
    m->sim_by1[i] = sim;
    m->anchor_by1[i] = anchor ? 1u : 0u;
    return true;
}

static bool hungarian_min(const float *cost, size_t n, int *assign, nmo_allocator_t *allocator)
{
    if (!cost || !assign || !n) return false;
    size_t np1 = n + 1;
    double *u = (double *)nmo_object_diff_alloc_array(allocator, np1, sizeof(double), _Alignof(double), true);
    double *v = (double *)nmo_object_diff_alloc_array(allocator, np1, sizeof(double), _Alignof(double), true);
    int *p = (int *)nmo_object_diff_alloc_array(allocator, np1, sizeof(int), _Alignof(int), true);
    int *way = (int *)nmo_object_diff_alloc_array(allocator, np1, sizeof(int), _Alignof(int), true);
    double *minv = (double *)nmo_object_diff_alloc_array(allocator, np1, sizeof(double), _Alignof(double), true);
    int *unused = (int *)nmo_object_diff_alloc_array(allocator, n, sizeof(int), _Alignof(int), false);
    int *used_cols = (int *)nmo_object_diff_alloc_array(allocator, np1, sizeof(int), _Alignof(int), false);
    if (!u || !v || !p || !way || !minv || !unused || !used_cols) {
        nmo_object_diff_free(allocator, u);
        nmo_object_diff_free(allocator, v);
        nmo_object_diff_free(allocator, p);
        nmo_object_diff_free(allocator, way);
        nmo_object_diff_free(allocator, minv);
        nmo_object_diff_free(allocator, unused);
        nmo_object_diff_free(allocator, used_cols);
        return false;
    }

    for (size_t i = 0; i < n; i++) assign[i] = -1;
    const double INF = 1e18;
    for (size_t i = 1; i <= n; i++) {
        p[0] = (int)i;
        int j0 = 0;
        size_t u_len = n;
        size_t used_count = 0;
        for (size_t k = 0; k < n; k++) {
            unused[k] = (int)(k + 1u);
            minv[k + 1u] = INF;
        }
        do {
            used_cols[used_count++] = j0;
            int i0 = p[j0];
            double delta = INF;
            int j1 = 0;
            size_t j1_pos = 0;
            const float *cost_row = &cost[((size_t)(i0 - 1)) * n];
            double ui0 = u[i0];
            /* unused[] stays strictly ascending, so the first strict minimum wins ties identically. */
            for (size_t k = 0; k < u_len; k++) {
                int j = unused[k];
                double cur = (double)cost_row[(size_t)(j - 1)] - ui0 - v[j];
                double mv = minv[j];
                if (cur < mv - 1e-12) {
                    mv = cur;
                    minv[j] = cur;
                    way[j] = j0;
                }
                if (mv < delta - 1e-12) {
                    delta = mv;
                    j1 = j;
                    j1_pos = k;
                    if (delta == 0.0 && p[j] == 0) {
                        break;
                    }
                }
            }
            if (delta != 0.0) {
                for (size_t k = 0; k < used_count; k++) {
                    int jc = used_cols[k];
                    u[p[jc]] += delta;
                    v[jc] -= delta;
                }
                for (size_t k = 0; k < u_len; k++) {
                    minv[unused[k]] -= delta;
                }
            }
            u_len--;
            if (j1_pos < u_len) {
                memmove(&unused[j1_pos], &unused[j1_pos + 1u], (u_len - j1_pos) * sizeof(int));
            }
            j0 = j1;
        } while (p[j0] != 0);

        do {
            int j1 = way[j0];
            p[j0] = p[j1];
            j0 = j1;
        } while (j0 != 0);
    }

    for (size_t j = 1; j <= n; j++) {
        if (p[j] > 0) assign[(size_t)(p[j] - 1)] = (int)(j - 1);
    }
    nmo_object_diff_free(allocator, u);
    nmo_object_diff_free(allocator, v);
    nmo_object_diff_free(allocator, p);
    nmo_object_diff_free(allocator, way);
    nmo_object_diff_free(allocator, minv);
    nmo_object_diff_free(allocator, unused);
    nmo_object_diff_free(allocator, used_cols);
    return true;
}

bool nmo_object_diff_apply_hungarian(class_matrix_array_t *mats,
                                     match_state_t *match,
                                     float min_similarity)
{
    if (!mats || !match) return false;
    if (min_similarity < 0.0f) min_similarity = 0.0f;
    if (min_similarity > 1.0f) min_similarity = 1.0f;
    float dummy_cost = 1.0f - min_similarity;

    for (size_t mi = 0; mi < mats->count; mi++) {
        class_matrix_t *m = &mats->items[mi];
        size_t n = m->n1 > m->n2 ? m->n1 : m->n2;
        if (!n) continue;
        float *cost = (float *)nmo_object_diff_alloc_array(
            mats->allocator, n * n, sizeof(float), _Alignof(float), true);
        int *assign = (int *)nmo_object_diff_alloc_array(
            mats->allocator, n, sizeof(int), _Alignof(int), false);
        if (!cost || !assign) {
            nmo_object_diff_free(mats->allocator, cost);
            nmo_object_diff_free(mats->allocator, assign);
            return false;
        }

        for (size_t i = 0; i < m->n1; i++) {
            for (size_t j = 0; j < m->n2; j++) {
                cost[i * n + j] = 1.0f - m->s[i * m->n2 + j];
            }
            for (size_t j = m->n2; j < n; j++) {
                cost[i * n + j] = dummy_cost;
            }
        }
        for (size_t i = m->n1; i < n; i++) {
            for (size_t j = 0; j < m->n2; j++) {
                cost[i * n + j] = dummy_cost;
            }
        }

        if (!hungarian_min(cost, n, assign, mats->allocator)) {
            nmo_object_diff_free(mats->allocator, cost);
            nmo_object_diff_free(mats->allocator, assign);
            return false;
        }

        for (size_t i = 0; i < m->n1; i++) {
            int j = assign[i];
            if (j < 0 || (size_t)j >= m->n2) continue;
            float sim = m->s[i * m->n2 + (size_t)j];
            if (sim + 1e-6f < min_similarity) continue;
            (void)solve_match_add(match, m->u1[i], m->u2[(size_t)j], sim, false);
        }
        nmo_object_diff_free(mats->allocator, cost);
        nmo_object_diff_free(mats->allocator, assign);
    }
    return true;
}
