/**
 * @file object_diff_solve.c
 * @brief Similarity flooding (tag-grouped, edge-deduplicated) and Hungarian
 *        assignment for semantic object diffing.
 */

#include "object_diff_internal.h"

#include "core/nmo_hash.h"
#include "../platform/platform.h"
#ifdef NMO_HAS_THREADS
#include "platform/nmo_threads.h"
#endif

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
    bool grouped;      /* true iff orig_count <= 64 and edges sorted by (tag, dense_rank) */
    bool all_anchored; /* true iff active_count > 0 and every active edge has anchored_other >= 0 */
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
        bool all_anc = true;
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
            if (anchored[o] < 0) all_anc = false;
            mask |= 1ull << (solve_hash_u64(tag) & 63u);
            ac++;
        }
        sl->active_count = ac;
        sl->tag_mask = mask;
        sl->grouped = (count <= 64u);
        sl->all_anchored = (ac > 0u && all_anc);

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

static inline float flood_edge_score_fast(const flood_edge_t *a,
                                          const float *a_row,
                                          const flood_edge_t *b)
{
    if (a->anchored_other >= 0) {
        return ((uint32_t)a->anchored_other == b->other) ? 1.0f : 0.0f;
    }
    if (b->anchored_other >= 0 || a_row == NULL) {
        return 0.0f;
    }
    return a_row[b->mat_pos];
}

static float flood_edge_ctx_grouped(const flood_edge_t *a,
                                    const float *const *a_rows,
                                    uint32_t na,
                                    uint32_t orig_na,
                                    const flood_edge_t *b,
                                    uint32_t nb,
                                    uint32_t orig_nb)
{
    if (na == 1u) {
        if (nb == 1u) {
            if (a[0].tag != b[0].tag) return 0.0f;
            float s = flood_edge_score_fast(&a[0], a_rows[0], &b[0]);
            return 0.5f * ((s / (float)orig_na) + (s / (float)orig_nb));
        }
        uint64_t ta = a[0].tag;
        float ba = 0.0f;
        float sum_b = 0.0f;
        for (uint32_t j = 0u; j < nb; j++) {
            uint64_t tb = b[j].tag;
            if (tb < ta) continue;
            if (tb > ta) break;
            float s = flood_edge_score_fast(&a[0], a_rows[0], &b[j]);
            if (s > ba) ba = s;
            sum_b += s;
        }
        return 0.5f * ((ba / (float)orig_na) + (sum_b / (float)orig_nb));
    }

    if (na == 2u && nb == 2u) {
        uint64_t ta0 = a[0].tag;
        uint64_t ta1 = a[1].tag;
        uint64_t tb0 = b[0].tag;
        uint64_t tb1 = b[1].tag;
        if (ta0 < ta1) {
            if (tb0 == ta0 && tb1 == ta1) {
                float s0 = flood_edge_score_fast(&a[0], a_rows[0], &b[0]);
                float s1 = flood_edge_score_fast(&a[1], a_rows[1], &b[1]);
                float sum = s0 + s1;
                return 0.5f * ((sum / (float)orig_na) + (sum / (float)orig_nb));
            }
        } else if (tb0 == ta0 && tb1 == ta0) {
            float s00 = flood_edge_score_fast(&a[0], a_rows[0], &b[0]);
            float s01 = flood_edge_score_fast(&a[0], a_rows[0], &b[1]);
            float s10 = flood_edge_score_fast(&a[1], a_rows[1], &b[0]);
            float s11 = flood_edge_score_fast(&a[1], a_rows[1], &b[1]);
            float ba0 = s00 > s01 ? s00 : s01;
            float ba1 = s10 > s11 ? s10 : s11;
            float bb0 = s00 > s10 ? s00 : s10;
            float bb1 = s01 > s11 ? s01 : s11;
            return 0.5f * (((ba0 + ba1) / (float)orig_na) + ((bb0 + bb1) / (float)orig_nb));
        }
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

typedef struct {
    uint64_t tag;
    uint32_t other;
    uint32_t start;
    uint32_t count;
    uint32_t last_b;
    uint8_t used;
} anc_slot_t;

typedef struct {
    anc_slot_t *slots;
    size_t slot_cap;
    uint32_t *postings;
} anchored_index_t;

static void anc_index_destroy(nmo_allocator_t *allocator, anchored_index_t *idx)
{
    if (!idx) return;
    nmo_object_diff_free(allocator, idx->slots);
    nmo_object_diff_free(allocator, idx->postings);
    memset(idx, 0, sizeof(*idx));
}

static inline size_t anc_key_hash(uint64_t tag, uint32_t other)
{
    return (size_t)solve_hash_u64(tag ^ solve_hash_u64((uint64_t)other + 0x9e3779b97f4a7c15ull));
}

static void anc_index_build(const flood_edge_store_t *store2,
                            const uint32_t *uniq_g2,
                            size_t k2,
                            nmo_allocator_t *allocator,
                            anchored_index_t *out)
{
    memset(out, 0, sizeof(*out));
    if (k2 < 32u) return;

    size_t anc_edges = 0;
    for (size_t b_idx = 0; b_idx < k2; b_idx++) {
        const flood_node_slice_t *s2 = &store2->slices[uniq_g2[b_idx]];
        const flood_edge_t *b = &store2->edges[s2->active_start];
        for (uint32_t j = 0u; j < s2->active_count; j++) {
            if (b[j].anchored_other >= 0) anc_edges++;
        }
    }
    if (anc_edges == 0u) return;

    size_t cap = solve_next_pow2(anc_edges * 2u + 1u);
    anc_slot_t *slots = (anc_slot_t *)nmo_object_diff_alloc_array(
        allocator, cap, sizeof(anc_slot_t), _Alignof(anc_slot_t), true);
    if (!slots) return;

    size_t mask = cap - 1u;
    size_t total_postings = 0;
    for (size_t b_idx = 0; b_idx < k2; b_idx++) {
        const flood_node_slice_t *s2 = &store2->slices[uniq_g2[b_idx]];
        const flood_edge_t *b = &store2->edges[s2->active_start];
        uint32_t bi = (uint32_t)b_idx;
        for (uint32_t j = 0u; j < s2->active_count; j++) {
            if (b[j].anchored_other < 0) continue;
            uint64_t tag = b[j].tag;
            uint32_t other = b[j].other;
            size_t pos = anc_key_hash(tag, other) & mask;
            while (slots[pos].used && (slots[pos].tag != tag || slots[pos].other != other)) {
                pos = (pos + 1u) & mask;
            }
            if (!slots[pos].used) {
                slots[pos].used = 1u;
                slots[pos].tag = tag;
                slots[pos].other = other;
                slots[pos].count = 1u;
                slots[pos].last_b = bi;
                total_postings++;
            } else if (slots[pos].last_b != bi) {
                slots[pos].count++;
                slots[pos].last_b = bi;
                total_postings++;
            }
        }
    }

    uint32_t *postings = (uint32_t *)nmo_object_diff_alloc_array(
        allocator, total_postings, sizeof(uint32_t), _Alignof(uint32_t), false);
    if (!postings) {
        nmo_object_diff_free(allocator, slots);
        return;
    }

    uint32_t offset = 0u;
    for (size_t pos = 0; pos < cap; pos++) {
        if (slots[pos].used) {
            slots[pos].start = offset;
            offset += slots[pos].count;
            slots[pos].count = 0u;
            slots[pos].last_b = UINT32_MAX;
        }
    }

    for (size_t b_idx = 0; b_idx < k2; b_idx++) {
        const flood_node_slice_t *s2 = &store2->slices[uniq_g2[b_idx]];
        const flood_edge_t *b = &store2->edges[s2->active_start];
        uint32_t bi = (uint32_t)b_idx;
        for (uint32_t j = 0u; j < s2->active_count; j++) {
            if (b[j].anchored_other < 0) continue;
            uint64_t tag = b[j].tag;
            uint32_t other = b[j].other;
            size_t pos = anc_key_hash(tag, other) & mask;
            while (slots[pos].tag != tag || slots[pos].other != other) {
                pos = (pos + 1u) & mask;
            }
            if (slots[pos].last_b != bi) {
                postings[slots[pos].start + slots[pos].count++] = bi;
                slots[pos].last_b = bi;
            }
        }
    }

    out->slots = slots;
    out->slot_cap = cap;
    out->postings = postings;
}

static inline bool anc_index_find(const anchored_index_t *idx,
                                  uint64_t tag,
                                  uint32_t other,
                                  uint32_t *out_start,
                                  uint32_t *out_count)
{
    size_t mask = idx->slot_cap - 1u;
    size_t pos = anc_key_hash(tag, other) & mask;
    while (idx->slots[pos].used) {
        if (idx->slots[pos].tag == tag && idx->slots[pos].other == other) {
            *out_start = idx->slots[pos].start;
            *out_count = idx->slots[pos].count;
            return true;
        }
        pos = (pos + 1u) & mask;
    }
    return false;
}

static void compute_ctx_row(const class_matrix_array_t *mats,
                            const flood_edge_store_t *store1,
                            const flood_edge_store_t *store2,
                            const anchored_index_t *anc_idx,
                            uint32_t g1_node,
                            const uint32_t *uniq_g2,
                            size_t k2,
                            uint32_t *seen_stamp,
                            uint32_t *stamp_cur,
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

    /* Sparse path: when all active edges of g1_node point to anchored nodes,
     * only side-2 nodes sharing at least one (tag, anchored_other) can score > 0. */
    if (s1->all_anchored && anc_idx != NULL && anc_idx->slot_cap > 0u) {
        memset(dst_row, 0, k2 * sizeof(float));
        if (na == 1u) {
            uint32_t p_start = 0u, p_count = 0u;
            if (anc_index_find(anc_idx, a[0].tag, (uint32_t)a[0].anchored_other, &p_start, &p_count)) {
                for (uint32_t pi = 0u; pi < p_count; pi++) {
                    uint32_t b_idx = anc_idx->postings[p_start + pi];
                    const flood_node_slice_t *s2 = &store2->slices[uniq_g2[b_idx]];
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
            return;
        }
        if (seen_stamp != NULL && stamp_cur != NULL) {
            uint32_t stamp = ++(*stamp_cur);
            if (stamp == 0u) {
                memset(seen_stamp, 0, k2 * sizeof(uint32_t));
                stamp = ++(*stamp_cur);
            }
            for (uint32_t p = 0u; p < na; p++) {
                uint32_t p_start = 0u, p_count = 0u;
                if (!anc_index_find(anc_idx, a[p].tag, (uint32_t)a[p].anchored_other, &p_start, &p_count)) {
                    continue;
                }
                for (uint32_t pi = 0u; pi < p_count; pi++) {
                    uint32_t b_idx = anc_idx->postings[p_start + pi];
                    if (seen_stamp[b_idx] == stamp) continue;
                    seen_stamp[b_idx] = stamp;
                    const flood_node_slice_t *s2 = &store2->slices[uniq_g2[b_idx]];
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
            return;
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
    anchored_index_t out2_anc;
    anchored_index_t in2_anc;
} mat_flood_dedup_t;

#define FLOOD_MAX_WORKERS 8u
#define FLOOD_PAR_MIN_CELLS (65536u)
#define FLOOD_ROW_CHUNK 16u

typedef struct {
    float *row_out;
    float *row_in;
    uint32_t *seen_stamp;
    uint32_t stamp_cur;
    float max_delta;
} flood_worker_scratch_t;

typedef struct {
    const class_matrix_array_t *mats;
    const flood_edge_store_t *store1;
    const flood_edge_store_t *store2;
    const anchored_index_t *anc_idx;
    const uint32_t *uniq_g1;
    const uint32_t *uniq_g2;
    size_t k1;
    size_t k2;
    float *table;
    size_t next_row;
    flood_worker_scratch_t *scratches;
    size_t next_worker_id;
#ifdef NMO_HAS_THREADS
    nmo_platform_mutex_t lock;
    bool use_lock;
#endif
} flood_table_job_t;

static void flood_table_worker(void *arg)
{
    flood_table_job_t *job = (flood_table_job_t *)arg;
    size_t wid = 0;
#ifdef NMO_HAS_THREADS
    if (job->use_lock) {
        nmo_platform_mutex_lock(&job->lock);
        wid = job->next_worker_id++;
        nmo_platform_mutex_unlock(&job->lock);
    }
#endif
    flood_worker_scratch_t *sc = &job->scratches[wid];
    for (;;) {
        size_t r0 = job->k1, r1 = job->k1;
#ifdef NMO_HAS_THREADS
        if (job->use_lock) {
            nmo_platform_mutex_lock(&job->lock);
            r0 = job->next_row;
            r1 = r0 + FLOOD_ROW_CHUNK;
            if (r1 > job->k1) r1 = job->k1;
            job->next_row = r1;
            nmo_platform_mutex_unlock(&job->lock);
        } else
#endif
        {
            r0 = job->next_row;
            r1 = job->k1;
            job->next_row = r1;
        }
        if (r0 >= job->k1) break;
        for (size_t a = r0; a < r1; a++) {
            compute_ctx_row(job->mats, job->store1, job->store2, job->anc_idx,
                            job->uniq_g1[a], job->uniq_g2, job->k2,
                            sc->seen_stamp, &sc->stamp_cur,
                            &job->table[a * job->k2]);
        }
    }
}

static void fill_ctx_table(const class_matrix_array_t *mats,
                           const flood_edge_store_t *store1,
                           const flood_edge_store_t *store2,
                           const anchored_index_t *anc_idx,
                           const edge_dedup_t *d1,
                           const edge_dedup_t *d2,
                           float *table,
                           flood_worker_scratch_t *scratches,
                           size_t max_workers)
{
    size_t k1 = d1->unique_count;
    size_t k2 = d2->unique_count;
    if (k1 == 0u || k2 == 0u) return;

    flood_table_job_t job;
    memset(&job, 0, sizeof(job));
    job.mats = mats;
    job.store1 = store1;
    job.store2 = store2;
    job.anc_idx = anc_idx;
    job.uniq_g1 = d1->unique_g;
    job.uniq_g2 = d2->unique_g;
    job.k1 = k1;
    job.k2 = k2;
    job.table = table;
    job.scratches = scratches;

#ifdef NMO_HAS_THREADS
    size_t workers = max_workers;
    if (k1 < 16u || k1 * k2 < FLOOD_PAR_MIN_CELLS) workers = 1u;
    if (workers > k1 / 8u) workers = k1 / 8u;
    if (workers > 1u && nmo_platform_mutex_init(&job.lock)) {
        job.use_lock = true;
        nmo_platform_thread_t threads[FLOOD_MAX_WORKERS];
        size_t started = 0u;
        for (size_t t = 1u; t < workers; t++) {
            if (nmo_platform_thread_start(&threads[started], flood_table_worker, &job)) {
                started++;
            }
        }
        flood_table_worker(&job);
        for (size_t t = 0u; t < started; t++) {
            nmo_platform_thread_join(&threads[t]);
        }
        nmo_platform_mutex_destroy(&job.lock);
        return;
    }
#else
    (void)max_workers;
#endif
    flood_table_worker(&job);
}

typedef struct {
    const class_matrix_array_t *mats;
    class_matrix_t *m;
    const mat_flood_dedup_t *d;
    const flood_edge_store_t *out1_store;
    const flood_edge_store_t *out2_store;
    const flood_edge_store_t *in1_store;
    const flood_edge_store_t *in2_store;
    const float *out_table;
    const float *in_table;
    size_t next_row;
    flood_worker_scratch_t *scratches;
    size_t next_worker_id;
#ifdef NMO_HAS_THREADS
    nmo_platform_mutex_t lock;
    bool use_lock;
#endif
} flood_rows_job_t;

static void flood_rows_worker(void *arg)
{
    flood_rows_job_t *job = (flood_rows_job_t *)arg;
    size_t wid = 0;
#ifdef NMO_HAS_THREADS
    if (job->use_lock) {
        nmo_platform_mutex_lock(&job->lock);
        wid = job->next_worker_id++;
        nmo_platform_mutex_unlock(&job->lock);
    }
#endif
    flood_worker_scratch_t *sc = &job->scratches[wid];
    class_matrix_t *m = job->m;
    const mat_flood_dedup_t *d = job->d;
    size_t ko2 = d->out2.unique_count;
    size_t ki2 = d->in2.unique_count;
    const uint32_t *rep_out2 = d->out2.rep_of;
    const uint32_t *rep_in2 = d->in2.rep_of;
    uint32_t prev_ro = UINT32_MAX;
    uint32_t prev_ri = UINT32_MAX;
    float local_max = 0.0f;

    for (;;) {
        size_t r0 = m->n1, r1 = m->n1;
#ifdef NMO_HAS_THREADS
        if (job->use_lock) {
            nmo_platform_mutex_lock(&job->lock);
            r0 = job->next_row;
            r1 = r0 + FLOOD_ROW_CHUNK;
            if (r1 > m->n1) r1 = m->n1;
            job->next_row = r1;
            nmo_platform_mutex_unlock(&job->lock);
        } else
#endif
        {
            r0 = job->next_row;
            r1 = m->n1;
            job->next_row = r1;
        }
        if (r0 >= m->n1) break;

        for (size_t i = r0; i < r1; i++) {
            uint32_t ro = d->out1.rep_of[i];
            uint32_t ri = d->in1.rep_of[i];
            const float *orow;
            const float *irow;

            if (job->out_table != NULL) {
                orow = &job->out_table[(size_t)ro * ko2];
            } else {
                if (ro != prev_ro) {
                    compute_ctx_row(job->mats, job->out1_store, job->out2_store, &d->out2_anc,
                                    d->out1.unique_g[ro], d->out2.unique_g, ko2,
                                    sc->seen_stamp, &sc->stamp_cur, sc->row_out);
                    prev_ro = ro;
                }
                orow = sc->row_out;
            }

            if (job->in_table != NULL) {
                irow = &job->in_table[(size_t)ri * ki2];
            } else {
                if (ri != prev_ri) {
                    compute_ctx_row(job->mats, job->in1_store, job->in2_store, &d->in2_anc,
                                    d->in1.unique_g[ri], d->in2.unique_g, ki2,
                                    sc->seen_stamp, &sc->stamp_cur, sc->row_in);
                    prev_ri = ri;
                }
                irow = sc->row_in;
            }

            const float *s0_row = &m->s0[i * m->n2];
            const float *s_row = &m->s[i * m->n2];
            float *tmp_row = &m->tmp[i * m->n2];
            for (size_t j = 0; j < m->n2; j++) {
                float ns = 0.6f * s0_row[j] + 0.25f * orow[rep_out2[j]] + 0.15f * irow[rep_in2[j]];
                if (ns < 0.0f) ns = 0.0f;
                if (ns > 1.0f) ns = 1.0f;
                tmp_row[j] = ns;
                float delta = fabsf(ns - s_row[j]);
                if (delta > local_max) local_max = delta;
            }
        }
    }
    sc->max_delta = local_max;
}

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
    size_t max_cells = 0;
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
            anc_index_build(&out2_store, dedups[mi].out2.unique_g, dedups[mi].out2.unique_count,
                            allocator, &dedups[mi].out2_anc);
            anc_index_build(&in2_store, dedups[mi].in2.unique_g, dedups[mi].in2.unique_count,
                            allocator, &dedups[mi].in2_anc);
            if (dedups[mi].out2.unique_count > max_k2) max_k2 = dedups[mi].out2.unique_count;
            if (dedups[mi].in2.unique_count > max_k2) max_k2 = dedups[mi].in2.unique_count;
            size_t cells = m->n1 * m->n2;
            if (cells > max_cells) max_cells = cells;
        }
    }

    size_t max_workers = 1u;
#ifdef NMO_HAS_THREADS
    if (max_cells >= FLOOD_PAR_MIN_CELLS) {
        unsigned cpus = nmo_platform_cpu_count();
        max_workers = cpus > FLOOD_MAX_WORKERS ? FLOOD_MAX_WORKERS : (size_t)cpus;
        if (max_workers < 1u) max_workers = 1u;
    }
#endif

    flood_worker_scratch_t scratches[FLOOD_MAX_WORKERS];
    memset(scratches, 0, sizeof(scratches));
    if (ok && max_k2 > 0) {
        for (size_t w = 0; w < max_workers; w++) {
            scratches[w].row_out = (float *)nmo_object_diff_alloc_array(
                allocator, max_k2, sizeof(float), _Alignof(float), false);
            scratches[w].row_in = (float *)nmo_object_diff_alloc_array(
                allocator, max_k2, sizeof(float), _Alignof(float), false);
            scratches[w].seen_stamp = (uint32_t *)nmo_object_diff_alloc_array(
                allocator, max_k2, sizeof(uint32_t), _Alignof(uint32_t), true);
            if (!scratches[w].row_out || !scratches[w].row_in || !scratches[w].seen_stamp) {
                if (w == 0u) {
                    ok = false;
                } else {
                    max_workers = w;
                }
                break;
            }
        }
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
                    fill_ctx_table(mats, &out1_store, &out2_store, &d->out2_anc,
                                   &d->out1, &d->out2, out_table, scratches, max_workers);
                }
            }
            if (ki1 < m->n1 && ki1 > 0 && ki2 > 0 &&
                nmo_object_diff_mul_size(ki1, ki2, &in_entries) &&
                in_entries <= kMaxCacheEntries) {
                in_table = (float *)nmo_object_diff_alloc_array(
                    allocator, in_entries, sizeof(float), _Alignof(float), false);
                if (in_table != NULL) {
                    fill_ctx_table(mats, &in1_store, &in2_store, &d->in2_anc,
                                   &d->in1, &d->in2, in_table, scratches, max_workers);
                }
            }

            flood_rows_job_t rjob;
            memset(&rjob, 0, sizeof(rjob));
            rjob.mats = mats;
            rjob.m = m;
            rjob.d = d;
            rjob.out1_store = &out1_store;
            rjob.out2_store = &out2_store;
            rjob.in1_store = &in1_store;
            rjob.in2_store = &in2_store;
            rjob.out_table = out_table;
            rjob.in_table = in_table;
            rjob.scratches = scratches;

            size_t used_workers = 1u;
            scratches[0].max_delta = 0.0f;
#ifdef NMO_HAS_THREADS
            size_t workers = max_workers;
            if (m->n1 < 16u || m->n1 * m->n2 < FLOOD_PAR_MIN_CELLS) workers = 1u;
            if (workers > m->n1 / 8u) workers = m->n1 / 8u;
            if (workers > 1u && nmo_platform_mutex_init(&rjob.lock)) {
                rjob.use_lock = true;
                for (size_t w = 0; w < workers; w++) scratches[w].max_delta = 0.0f;
                nmo_platform_thread_t threads[FLOOD_MAX_WORKERS];
                size_t started = 0u;
                for (size_t t = 1u; t < workers; t++) {
                    if (nmo_platform_thread_start(&threads[started], flood_rows_worker, &rjob)) {
                        started++;
                    }
                }
                used_workers = started + 1u;
                flood_rows_worker(&rjob);
                for (size_t t = 0u; t < started; t++) {
                    nmo_platform_thread_join(&threads[t]);
                }
                nmo_platform_mutex_destroy(&rjob.lock);
            } else
#endif
            {
                flood_rows_worker(&rjob);
            }

            for (size_t w = 0; w < used_workers; w++) {
                if (scratches[w].max_delta > max_delta) {
                    max_delta = scratches[w].max_delta;
                }
            }

            nmo_object_diff_free(allocator, out_table);
            nmo_object_diff_free(allocator, in_table);

            if (m->n1 * m->n2 > 0u) {
                memcpy(m->s, m->tmp, m->n1 * m->n2 * sizeof(float));
            }
        }
        if (max_delta < kEps) break;
    }

    for (size_t w = 0; w < FLOOD_MAX_WORKERS; w++) {
        nmo_object_diff_free(allocator, scratches[w].row_out);
        nmo_object_diff_free(allocator, scratches[w].row_in);
        nmo_object_diff_free(allocator, scratches[w].seen_stamp);
    }
    if (dedups != NULL) {
        for (size_t mi = 0; mi < mats->count; mi++) {
            anc_index_destroy(allocator, &dedups[mi].out2_anc);
            anc_index_destroy(allocator, &dedups[mi].in2_anc);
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
