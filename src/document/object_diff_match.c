/**
 * @file object_diff_match.c
 * @brief Graph construction, anchoring, precompiled similarity matrix, flooding,
 *        and Hungarian assignment for semantic object diffing.
 */

#include "object_diff_internal.h"

#include "core/nmo_arena.h"
#include "core/nmo_guid.h"
#include "core/nmo_hash.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_object.h"
#include "type/nmo_reflection.h"
#include "type/nmo_type_guids.h"

#include <math.h>
#include <stdalign.h>
#include <stdlib.h>
#include <string.h>

static size_t diff_next_pow2(size_t n)
{
    size_t cap = 16u;
    while (cap < n && cap <= (SIZE_MAX >> 1)) {
        cap <<= 1;
    }
    return cap;
}

static uint32_t diff_hash_u32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static uint64_t diff_hash_u64(uint64_t x)
{
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdull;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ull;
    x ^= x >> 33;
    return x;
}

/* ============================================================================
 * Graph Side Construction (O(N + E))
 * ============================================================================ */

typedef struct {
    nmo_object_id_t id;
    int32_t idx;
    uint8_t occupied;
} node_id_slot_t;

static void node_id_map_put(node_id_slot_t *slots, size_t cap, nmo_object_id_t id, int32_t idx)
{
    size_t mask = cap - 1u;
    size_t pos = (size_t)diff_hash_u32(id) & mask;
    for (;;) {
        if (!slots[pos].occupied || slots[pos].id == id) {
            slots[pos].id = id;
            slots[pos].idx = idx;
            slots[pos].occupied = 1u;
            return;
        }
        pos = (pos + 1u) & mask;
    }
}

static int node_id_map_find(const node_id_slot_t *slots, size_t cap, nmo_object_id_t id)
{
    size_t mask = cap - 1u;
    size_t pos = (size_t)diff_hash_u32(id) & mask;
    for (;;) {
        if (!slots[pos].occupied) return -1;
        if (slots[pos].id == id) return (int)slots[pos].idx;
        pos = (pos + 1u) & mask;
    }
}

bool nmo_object_diff_build_graph_side(const diff_side_t *src,
                                      nmo_allocator_t *allocator,
                                      graph_side_t *dst)
{
    memset(dst, 0, sizeof(*dst));
    dst->side = *src;
    dst->allocator = allocator;

    size_t n = nmo_object_repository_get_count(src->repo);
    if (!n) return true;

    dst->nodes = (diff_node_t *)nmo_object_diff_alloc_array(
        allocator, n, sizeof(diff_node_t), _Alignof(diff_node_t), true);
    if (!dst->nodes) return false;
    dst->count = n;
    for (size_t i = 0; i < n; i++) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(src->repo, i);
        if (obj == NULL) {
            continue;
        }
        dst->nodes[i].obj = obj;
        dst->nodes[i].id = nmo_object_get_id(obj);
        dst->nodes[i].cid = nmo_object_get_class_id(obj);
        dst->nodes[i].name = nmo_object_get_name(obj);
        dst->nodes[i].sig = nmo_object_diff_compute_signature(obj, src->registry);
    }

    if (!src->registry) return true;
    nmo_arena_t *a = nmo_arena_create(allocator, 64 * 1024);
    if (!a) return true;
    nmo_ref_graph_t *g = nmo_ref_graph_create(src->repo, src->registry, a);
    if (!g) {
        nmo_arena_destroy(a);
        return true;
    }

    nmo_ref_edge_t *edges = NULL;
    size_t edge_count = 0;
    if (nmo_ref_graph_get_edges(g, &edges, &edge_count) != NMO_OK || !edges || !edge_count) {
        nmo_ref_graph_destroy(g);
        nmo_arena_destroy(a);
        return true;
    }

    size_t *out_count = (size_t *)nmo_object_diff_alloc_array(
        allocator, n, sizeof(size_t), _Alignof(size_t), true);
    size_t *in_count = (size_t *)nmo_object_diff_alloc_array(
        allocator, n, sizeof(size_t), _Alignof(size_t), true);
    int *fi = (int *)nmo_object_diff_alloc_array(
        allocator, edge_count, sizeof(int), _Alignof(int), false);
    int *ti = (int *)nmo_object_diff_alloc_array(
        allocator, edge_count, sizeof(int), _Alignof(int), false);
    size_t map_cap = diff_next_pow2(n * 2u + 1u);
    node_id_slot_t *id_map = (node_id_slot_t *)nmo_object_diff_alloc_array(
        allocator, map_cap, sizeof(node_id_slot_t), _Alignof(node_id_slot_t), true);
    if (!out_count || !in_count || !fi || !ti || !id_map) {
        nmo_object_diff_free(allocator, id_map);
        nmo_object_diff_free(allocator, out_count);
        nmo_object_diff_free(allocator, in_count);
        nmo_object_diff_free(allocator, fi);
        nmo_object_diff_free(allocator, ti);
        nmo_ref_graph_destroy(g);
        nmo_arena_destroy(a);
        return false;
    }

    for (size_t i = 0; i < n; i++) {
        node_id_map_put(id_map, map_cap, dst->nodes[i].id, (int32_t)i);
    }

    for (size_t e = 0; e < edge_count; e++) {
        fi[e] = node_id_map_find(id_map, map_cap, edges[e].from);
        ti[e] = node_id_map_find(id_map, map_cap, edges[e].to);
        if (fi[e] >= 0 && ti[e] >= 0) {
            out_count[(size_t)fi[e]]++;
            in_count[(size_t)ti[e]]++;
        }
    }
    nmo_object_diff_free(allocator, id_map);

    size_t out_total = 0, in_total = 0;
    for (size_t i = 0; i < n; i++) {
        dst->nodes[i].out_start = out_total;
        dst->nodes[i].out_count = out_count[i];
        out_total += out_count[i];
        dst->nodes[i].in_start = in_total;
        dst->nodes[i].in_count = in_count[i];
        in_total += in_count[i];
    }

    if (out_total) {
        dst->out_edges = (topo_edge_t *)nmo_object_diff_alloc_array(
            allocator, out_total, sizeof(topo_edge_t), _Alignof(topo_edge_t), true);
    }
    if (in_total) {
        dst->in_edges = (topo_edge_t *)nmo_object_diff_alloc_array(
            allocator, in_total, sizeof(topo_edge_t), _Alignof(topo_edge_t), true);
    }
    if ((out_total && !dst->out_edges) || (in_total && !dst->in_edges)) {
        nmo_object_diff_free(allocator, out_count);
        nmo_object_diff_free(allocator, in_count);
        nmo_object_diff_free(allocator, fi);
        nmo_object_diff_free(allocator, ti);
        nmo_ref_graph_destroy(g);
        nmo_arena_destroy(a);
        return false;
    }

    size_t *oc = (size_t *)nmo_object_diff_alloc_array(
        allocator, n, sizeof(size_t), _Alignof(size_t), true);
    size_t *ic = (size_t *)nmo_object_diff_alloc_array(
        allocator, n, sizeof(size_t), _Alignof(size_t), true);
    if (!oc || !ic) {
        nmo_object_diff_free(allocator, oc);
        nmo_object_diff_free(allocator, ic);
        nmo_object_diff_free(allocator, out_count);
        nmo_object_diff_free(allocator, in_count);
        nmo_object_diff_free(allocator, fi);
        nmo_object_diff_free(allocator, ti);
        nmo_ref_graph_destroy(g);
        nmo_arena_destroy(a);
        return false;
    }

    for (size_t e = 0; e < edge_count; e++) {
        if (fi[e] < 0 || ti[e] < 0) continue;
        size_t from = (size_t)fi[e], to = (size_t)ti[e];
        size_t op = dst->nodes[from].out_start + oc[from]++;
        size_t ip = dst->nodes[to].in_start + ic[to]++;
        dst->out_edges[op].other = (uint32_t)to;
        dst->out_edges[op].other_class = dst->nodes[to].cid;
        dst->out_edges[op].kind = edges[e].kind;
        dst->in_edges[ip].other = (uint32_t)from;
        dst->in_edges[ip].other_class = dst->nodes[from].cid;
        dst->in_edges[ip].kind = edges[e].kind;
    }

    nmo_object_diff_free(allocator, oc);
    nmo_object_diff_free(allocator, ic);
    nmo_object_diff_free(allocator, out_count);
    nmo_object_diff_free(allocator, in_count);
    nmo_object_diff_free(allocator, fi);
    nmo_object_diff_free(allocator, ti);
    nmo_ref_graph_destroy(g);
    nmo_arena_destroy(a);
    return true;
}

void nmo_object_diff_graph_side_destroy(graph_side_t *g)
{
    if (!g) return;
    nmo_object_diff_free(g->allocator, g->nodes);
    nmo_object_diff_free(g->allocator, g->out_edges);
    nmo_object_diff_free(g->allocator, g->in_edges);
    memset(g, 0, sizeof(*g));
}

/* ============================================================================
 * Class Bucketing & Match State
 * ============================================================================ */

static class_bucket_t *bucket_find(class_bucket_array_t *arr, nmo_class_id_t cid)
{
    for (size_t i = 0; i < arr->count; i++) {
        if (arr->items[i].cid == cid) return &arr->items[i];
    }
    return NULL;
}

static bool bucket_push(nmo_allocator_t *allocator,
                        uint32_t **arr, size_t *count, size_t *cap, uint32_t idx)
{
    if (*count >= *cap) {
        size_t nc = *cap < 8 ? 8 : *cap * 2;
        uint32_t *ni = (uint32_t *)nmo_object_diff_realloc_array(
            allocator, *arr, nc, sizeof(uint32_t), _Alignof(uint32_t));
        if (!ni) return false;
        *arr = ni;
        *cap = nc;
    }
    (*arr)[(*count)++] = idx;
    return true;
}

bool nmo_object_diff_build_buckets(const graph_side_t *g1,
                                   const graph_side_t *g2,
                                   class_bucket_array_t *out)
{
    memset(out, 0, sizeof(*out));
    out->allocator = g1 ? g1->allocator : NULL;
    for (size_t i = 0; i < g1->count; i++) {
        class_bucket_t *b = bucket_find(out, g1->nodes[i].cid);
        if (!b) {
            if (out->count >= out->cap) {
                size_t nc = out->cap < 16 ? 16 : out->cap * 2;
                class_bucket_t *ni = (class_bucket_t *)nmo_object_diff_realloc_array(
                    out->allocator, out->items, nc, sizeof(class_bucket_t), _Alignof(class_bucket_t));
                if (!ni) return false;
                out->items = ni;
                out->cap = nc;
            }
            b = &out->items[out->count++];
            memset(b, 0, sizeof(*b));
            b->cid = g1->nodes[i].cid;
        }
        if (!bucket_push(out->allocator, &b->idx1, &b->count1, &b->cap1, (uint32_t)i)) return false;
    }
    for (size_t i = 0; i < g2->count; i++) {
        class_bucket_t *b = bucket_find(out, g2->nodes[i].cid);
        if (!b) {
            if (out->count >= out->cap) {
                size_t nc = out->cap < 16 ? 16 : out->cap * 2;
                class_bucket_t *ni = (class_bucket_t *)nmo_object_diff_realloc_array(
                    out->allocator, out->items, nc, sizeof(class_bucket_t), _Alignof(class_bucket_t));
                if (!ni) return false;
                out->items = ni;
                out->cap = nc;
            }
            b = &out->items[out->count++];
            memset(b, 0, sizeof(*b));
            b->cid = g2->nodes[i].cid;
        }
        if (!bucket_push(out->allocator, &b->idx2, &b->count2, &b->cap2, (uint32_t)i)) return false;
    }
    return true;
}

void nmo_object_diff_buckets_destroy(class_bucket_array_t *b)
{
    if (!b) return;
    for (size_t i = 0; i < b->count; i++) {
        nmo_object_diff_free(b->allocator, b->items[i].idx1);
        nmo_object_diff_free(b->allocator, b->items[i].idx2);
    }
    nmo_object_diff_free(b->allocator, b->items);
    memset(b, 0, sizeof(*b));
}

bool nmo_object_diff_match_init(match_state_t *m,
                                size_t n1,
                                size_t n2,
                                nmo_allocator_t *allocator)
{
    memset(m, 0, sizeof(*m));
    m->allocator = allocator;
    m->n1 = n1;
    m->n2 = n2;
    m->to2_by1 = (int *)nmo_object_diff_alloc_array(allocator, n1, sizeof(int), _Alignof(int), false);
    m->to1_by2 = (int *)nmo_object_diff_alloc_array(allocator, n2, sizeof(int), _Alignof(int), false);
    m->sim_by1 = (float *)nmo_object_diff_alloc_array(allocator, n1, sizeof(float), _Alignof(float), true);
    m->anchor_by1 = (uint8_t *)nmo_object_diff_alloc_array(allocator, n1, sizeof(uint8_t), _Alignof(uint8_t), true);

    if ((n1 && (!m->to2_by1 || !m->sim_by1 || !m->anchor_by1)) || (n2 && !m->to1_by2)) {
        nmo_object_diff_free(allocator, m->to2_by1);
        nmo_object_diff_free(allocator, m->to1_by2);
        nmo_object_diff_free(allocator, m->sim_by1);
        nmo_object_diff_free(allocator, m->anchor_by1);
        memset(m, 0, sizeof(*m));
        return false;
    }
    for (size_t i = 0; i < n1; i++) m->to2_by1[i] = -1;
    for (size_t j = 0; j < n2; j++) m->to1_by2[j] = -1;
    return true;
}

void nmo_object_diff_match_destroy(match_state_t *m)
{
    if (!m) return;
    nmo_object_diff_free(m->allocator, m->to2_by1);
    nmo_object_diff_free(m->allocator, m->to1_by2);
    nmo_object_diff_free(m->allocator, m->sim_by1);
    nmo_object_diff_free(m->allocator, m->anchor_by1);
    memset(m, 0, sizeof(*m));
}

static bool match_add(match_state_t *m, uint32_t i, uint32_t j, float sim, bool anchor)
{
    if (!m || i >= m->n1 || j >= m->n2) return false;
    if (m->to2_by1[i] >= 0 || m->to1_by2[j] >= 0) return false;
    m->to2_by1[i] = (int)j;
    m->to1_by2[j] = (int)i;
    m->sim_by1[i] = sim;
    m->anchor_by1[i] = anchor ? 1u : 0u;
    return true;
}

/* ============================================================================
 * O(B) Hash-Indexed Anchor Matching
 * ============================================================================ */

typedef struct {
    const char *name;
    uint64_t hash;
    uint32_t count1;
    uint32_t count2;
    uint32_t last_idx2;
} anchor_name_slot_t;

typedef struct {
    uint64_t sig;
    uint32_t count1;
    uint32_t count2;
    uint32_t last_idx2;
    uint8_t occupied;
} anchor_sig_slot_t;

static anchor_name_slot_t *anchor_name_slot(anchor_name_slot_t *slots,
                                            size_t cap,
                                            const char *name,
                                            uint64_t hash,
                                            bool insert)
{
    size_t mask = cap - 1u;
    size_t pos = (size_t)hash & mask;
    for (;;) {
        const char *cur = slots[pos].name;
        if (cur == NULL) {
            if (!insert) return NULL;
            slots[pos].name = name;
            slots[pos].hash = hash;
            return &slots[pos];
        }
        if (slots[pos].hash == hash && strcmp(cur, name) == 0) {
            return &slots[pos];
        }
        pos = (pos + 1u) & mask;
    }
}

static anchor_sig_slot_t *anchor_sig_slot(anchor_sig_slot_t *slots,
                                          size_t cap,
                                          uint64_t sig,
                                          bool insert)
{
    size_t mask = cap - 1u;
    size_t pos = (size_t)diff_hash_u64(sig) & mask;
    for (;;) {
        if (!slots[pos].occupied) {
            if (!insert) return NULL;
            slots[pos].sig = sig;
            slots[pos].occupied = 1u;
            return &slots[pos];
        }
        if (slots[pos].sig == sig) {
            return &slots[pos];
        }
        pos = (pos + 1u) & mask;
    }
}

static void anchor_bucket_linear_names(const class_bucket_t *b,
                                       const graph_side_t *g1,
                                       const graph_side_t *g2,
                                       const diff_side_t *s1,
                                       const diff_side_t *s2,
                                       match_state_t *m)
{
    for (size_t i = 0; i < b->count1; i++) {
        uint32_t idx1 = b->idx1[i];
        if (m->to2_by1[idx1] >= 0) continue;
        const char *name = nmo_object_diff_norm_name(g1->nodes[idx1].name);
        if (!name[0]) continue;
        size_t c1 = 0, c2 = 0;
        int found2 = -1;
        for (size_t k = 0; k < b->count1; k++) {
            uint32_t u = b->idx1[k];
            if (m->to2_by1[u] >= 0) continue;
            if (strcmp(nmo_object_diff_norm_name(g1->nodes[u].name), name) == 0) c1++;
        }
        if (c1 != 1) continue;
        for (size_t k = 0; k < b->count2; k++) {
            uint32_t u = b->idx2[k];
            if (m->to1_by2[u] >= 0) continue;
            if (strcmp(nmo_object_diff_norm_name(g2->nodes[u].name), name) == 0) {
                c2++;
                found2 = (int)u;
            }
        }
        if (c2 != 1 || found2 < 0) continue;
        float sim = nmo_object_diff_initial_pair_similarity(
            g1->nodes[idx1].obj, g2->nodes[found2].obj, s1, s2);
        (void)match_add(m, idx1, (uint32_t)found2, sim, true);
    }
}

static void anchor_bucket_linear_sigs(const class_bucket_t *b,
                                      const graph_side_t *g1,
                                      const graph_side_t *g2,
                                      const diff_side_t *s1,
                                      const diff_side_t *s2,
                                      match_state_t *m)
{
    for (size_t i = 0; i < b->count1; i++) {
        uint32_t idx1 = b->idx1[i];
        if (m->to2_by1[idx1] >= 0) continue;
        uint64_t sig = g1->nodes[idx1].sig;
        size_t c1 = 0, c2 = 0;
        int found2 = -1;
        for (size_t k = 0; k < b->count1; k++) {
            uint32_t u = b->idx1[k];
            if (m->to2_by1[u] >= 0) continue;
            if (g1->nodes[u].sig == sig) c1++;
        }
        if (c1 != 1) continue;
        for (size_t k = 0; k < b->count2; k++) {
            uint32_t u = b->idx2[k];
            if (m->to1_by2[u] >= 0) continue;
            if (g2->nodes[u].sig == sig) {
                c2++;
                found2 = (int)u;
            }
        }
        if (c2 != 1 || found2 < 0) continue;
        float sim = nmo_object_diff_initial_pair_similarity(
            g1->nodes[idx1].obj, g2->nodes[found2].obj, s1, s2);
        (void)match_add(m, idx1, (uint32_t)found2, sim, true);
    }
}

void nmo_object_diff_anchor_bucket(const class_bucket_t *b,
                                   const graph_side_t *g1,
                                   const graph_side_t *g2,
                                   const diff_side_t *s1,
                                   const diff_side_t *s2,
                                   match_state_t *m)
{
    if (!b || !b->count1 || !b->count2) return;
    nmo_allocator_t *allocator = g1->allocator;
    size_t total = b->count1 + b->count2;

    /* Pass 1: unique non-empty names across unmatched nodes in this class bucket. */
    size_t name_cap = diff_next_pow2(total * 2u + 1u);
    anchor_name_slot_t *name_slots = (anchor_name_slot_t *)nmo_object_diff_alloc_array(
        allocator, name_cap, sizeof(anchor_name_slot_t), _Alignof(anchor_name_slot_t), true);
    if (!name_slots) {
        anchor_bucket_linear_names(b, g1, g2, s1, s2, m);
    } else {
        for (size_t i = 0; i < b->count1; i++) {
            uint32_t idx1 = b->idx1[i];
            if (m->to2_by1[idx1] >= 0) continue;
            const char *name = nmo_object_diff_norm_name(g1->nodes[idx1].name);
            if (!name[0]) continue;
            uint64_t h = (uint64_t)nmo_hash_fnv1a(name, strlen(name));
            anchor_name_slot_t *slot = anchor_name_slot(name_slots, name_cap, name, h, true);
            slot->count1++;
        }
        for (size_t j = 0; j < b->count2; j++) {
            uint32_t idx2 = b->idx2[j];
            if (m->to1_by2[idx2] >= 0) continue;
            const char *name = nmo_object_diff_norm_name(g2->nodes[idx2].name);
            if (!name[0]) continue;
            uint64_t h = (uint64_t)nmo_hash_fnv1a(name, strlen(name));
            anchor_name_slot_t *slot = anchor_name_slot(name_slots, name_cap, name, h, false);
            if (slot != NULL) {
                slot->count2++;
                slot->last_idx2 = idx2;
            }
        }
        for (size_t i = 0; i < b->count1; i++) {
            uint32_t idx1 = b->idx1[i];
            if (m->to2_by1[idx1] >= 0) continue;
            const char *name = nmo_object_diff_norm_name(g1->nodes[idx1].name);
            if (!name[0]) continue;
            uint64_t h = (uint64_t)nmo_hash_fnv1a(name, strlen(name));
            anchor_name_slot_t *slot = anchor_name_slot(name_slots, name_cap, name, h, false);
            if (!slot || slot->count1 != 1u || slot->count2 != 1u) continue;
            uint32_t idx2 = slot->last_idx2;
            if (m->to1_by2[idx2] >= 0) continue;
            float sim = nmo_object_diff_initial_pair_similarity(
                g1->nodes[idx1].obj, g2->nodes[idx2].obj, s1, s2);
            (void)match_add(m, idx1, idx2, sim, true);
        }
        nmo_object_diff_free(allocator, name_slots);
    }

    /* Pass 2: unique structural signatures across remaining unmatched nodes. */
    size_t sig_cap = diff_next_pow2(total * 2u + 1u);
    anchor_sig_slot_t *sig_slots = (anchor_sig_slot_t *)nmo_object_diff_alloc_array(
        allocator, sig_cap, sizeof(anchor_sig_slot_t), _Alignof(anchor_sig_slot_t), true);
    if (!sig_slots) {
        anchor_bucket_linear_sigs(b, g1, g2, s1, s2, m);
    } else {
        for (size_t i = 0; i < b->count1; i++) {
            uint32_t idx1 = b->idx1[i];
            if (m->to2_by1[idx1] >= 0) continue;
            anchor_sig_slot_t *slot = anchor_sig_slot(sig_slots, sig_cap, g1->nodes[idx1].sig, true);
            slot->count1++;
        }
        for (size_t j = 0; j < b->count2; j++) {
            uint32_t idx2 = b->idx2[j];
            if (m->to1_by2[idx2] >= 0) continue;
            anchor_sig_slot_t *slot = anchor_sig_slot(sig_slots, sig_cap, g2->nodes[idx2].sig, false);
            if (slot != NULL) {
                slot->count2++;
                slot->last_idx2 = idx2;
            }
        }
        for (size_t i = 0; i < b->count1; i++) {
            uint32_t idx1 = b->idx1[i];
            if (m->to2_by1[idx1] >= 0) continue;
            anchor_sig_slot_t *slot = anchor_sig_slot(sig_slots, sig_cap, g1->nodes[idx1].sig, false);
            if (!slot || slot->count1 != 1u || slot->count2 != 1u) continue;
            uint32_t idx2 = slot->last_idx2;
            if (m->to1_by2[idx2] >= 0) continue;
            float sim = nmo_object_diff_initial_pair_similarity(
                g1->nodes[idx1].obj, g2->nodes[idx2].obj, s1, s2);
            (void)match_add(m, idx1, idx2, sim, true);
        }
        nmo_object_diff_free(allocator, sig_slots);
    }
}

/* ============================================================================
 * O(N log N) Sorting & Lookup Construction
 * ============================================================================ */

typedef struct {
    uint32_t idx;
    nmo_object_id_t id;
} indexed_id_t;

static int cmp_indexed_id(const void *a, const void *b)
{
    const indexed_id_t *xa = (const indexed_id_t *)a;
    const indexed_id_t *xb = (const indexed_id_t *)b;
    if (xa->id != xb->id) return xa->id < xb->id ? -1 : 1;
    if (xa->idx != xb->idx) return xa->idx < xb->idx ? -1 : 1;
    return 0;
}

static void sort_indices_by_id(uint32_t *arr, size_t n, const graph_side_t *g)
{
    if (!arr || !g || n < 2) return;
    indexed_id_t *tmp = (indexed_id_t *)nmo_object_diff_alloc_array(
        g->allocator, n, sizeof(indexed_id_t), _Alignof(indexed_id_t), false);
    if (tmp != NULL) {
        for (size_t i = 0; i < n; i++) {
            tmp[i].idx = arr[i];
            tmp[i].id = g->nodes[arr[i]].id;
        }
        qsort(tmp, n, sizeof(indexed_id_t), cmp_indexed_id);
        for (size_t i = 0; i < n; i++) {
            arr[i] = tmp[i].idx;
        }
        nmo_object_diff_free(g->allocator, tmp);
        return;
    }
    for (size_t i = 1; i < n; i++) {
        uint32_t key = arr[i];
        nmo_object_id_t key_id = g->nodes[key].id;
        size_t j = i;
        while (j > 0) {
            uint32_t prev = arr[j - 1];
            nmo_object_id_t prev_id = g->nodes[prev].id;
            if (prev_id < key_id) break;
            if (prev_id == key_id && prev < key) break;
            arr[j] = prev;
            j--;
        }
        arr[j] = key;
    }
}

typedef struct {
    pair_match_t pair;
    nmo_object_id_t id1;
    nmo_object_id_t id2;
    size_t orig;
} sortable_pair_t;

static int cmp_sortable_pair(const void *a, const void *b)
{
    const sortable_pair_t *pa = (const sortable_pair_t *)a;
    const sortable_pair_t *pb = (const sortable_pair_t *)b;
    if (pa->id1 != pb->id1) return pa->id1 < pb->id1 ? -1 : 1;
    if (pa->id2 != pb->id2) return pa->id2 < pb->id2 ? -1 : 1;
    return pa->orig < pb->orig ? -1 : (pa->orig > pb->orig ? 1 : 0);
}

void nmo_object_diff_sort_pairs(pair_match_t *pairs,
                                size_t n,
                                const graph_side_t *g1,
                                const graph_side_t *g2)
{
    if (!pairs || n < 2) return;
    sortable_pair_t *tmp = (sortable_pair_t *)nmo_object_diff_alloc_array(
        g1->allocator, n, sizeof(sortable_pair_t), _Alignof(sortable_pair_t), false);
    if (tmp != NULL) {
        for (size_t i = 0; i < n; i++) {
            tmp[i].pair = pairs[i];
            tmp[i].id1 = g1->nodes[pairs[i].idx1].id;
            tmp[i].id2 = g2->nodes[pairs[i].idx2].id;
            tmp[i].orig = i;
        }
        qsort(tmp, n, sizeof(sortable_pair_t), cmp_sortable_pair);
        for (size_t i = 0; i < n; i++) {
            pairs[i] = tmp[i].pair;
        }
        nmo_object_diff_free(g1->allocator, tmp);
        return;
    }
    for (size_t i = 1; i < n; i++) {
        pair_match_t key = pairs[i];
        nmo_object_id_t key1 = g1->nodes[key.idx1].id;
        nmo_object_id_t key2 = g2->nodes[key.idx2].id;
        size_t j = i;
        while (j > 0) {
            nmo_object_id_t p1 = g1->nodes[pairs[j - 1].idx1].id;
            nmo_object_id_t p2 = g2->nodes[pairs[j - 1].idx2].id;
            if (p1 < key1) break;
            if (p1 == key1 && p2 <= key2) break;
            pairs[j] = pairs[j - 1];
            j--;
        }
        pairs[j] = key;
    }
}

typedef struct {
    nmo_object_id_t id1;
    nmo_object_id_t id2;
    size_t orig;
} lookup_entry_t;

static int cmp_lookup_entry(const void *a, const void *b)
{
    const lookup_entry_t *la = (const lookup_entry_t *)a;
    const lookup_entry_t *lb = (const lookup_entry_t *)b;
    if (la->id1 != lb->id1) return la->id1 < lb->id1 ? -1 : 1;
    return la->orig < lb->orig ? -1 : (la->orig > lb->orig ? 1 : 0);
}

bool nmo_object_diff_build_lookup(const graph_side_t *g1,
                                  const graph_side_t *g2,
                                  const match_state_t *match,
                                  nmo_allocator_t *allocator,
                                  match_lookup_t *lookup)
{
    memset(lookup, 0, sizeof(*lookup));
    lookup->allocator = allocator;
    size_t count = 0;
    for (size_t i = 0; i < g1->count; i++) {
        if (match->to2_by1[i] >= 0) count++;
    }
    if (!count) return true;
    lookup->ids1 = (nmo_object_id_t *)nmo_object_diff_alloc_array(
        allocator, count, sizeof(nmo_object_id_t), _Alignof(nmo_object_id_t), false);
    lookup->ids2 = (nmo_object_id_t *)nmo_object_diff_alloc_array(
        allocator, count, sizeof(nmo_object_id_t), _Alignof(nmo_object_id_t), false);
    if (!lookup->ids1 || !lookup->ids2) {
        nmo_object_diff_match_lookup_reset(lookup);
        return false;
    }
    lookup->count = count;

    lookup_entry_t *entries = (lookup_entry_t *)nmo_object_diff_alloc_array(
        allocator, count, sizeof(lookup_entry_t), _Alignof(lookup_entry_t), false);
    if (entries != NULL) {
        size_t w = 0;
        for (size_t i = 0; i < g1->count; i++) {
            int j = match->to2_by1[i];
            if (j < 0) continue;
            entries[w].id1 = g1->nodes[i].id;
            entries[w].id2 = g2->nodes[(size_t)j].id;
            entries[w].orig = w;
            w++;
        }
        qsort(entries, count, sizeof(lookup_entry_t), cmp_lookup_entry);
        for (size_t i = 0; i < count; i++) {
            lookup->ids1[i] = entries[i].id1;
            lookup->ids2[i] = entries[i].id2;
        }
        nmo_object_diff_free(allocator, entries);
        return true;
    }

    size_t w = 0;
    for (size_t i = 0; i < g1->count; i++) {
        int j = match->to2_by1[i];
        if (j < 0) continue;
        lookup->ids1[w] = g1->nodes[i].id;
        lookup->ids2[w] = g2->nodes[(size_t)j].id;
        w++;
    }
    for (size_t i = 1; i < lookup->count; i++) {
        nmo_object_id_t k1 = lookup->ids1[i];
        nmo_object_id_t k2 = lookup->ids2[i];
        size_t j = i;
        while (j > 0 && lookup->ids1[j - 1] > k1) {
            lookup->ids1[j] = lookup->ids1[j - 1];
            lookup->ids2[j] = lookup->ids2[j - 1];
            j--;
        }
        lookup->ids1[j] = k1;
        lookup->ids2[j] = k2;
    }
    return true;
}

/* ============================================================================
 * Precompiled Field Plan & Equivalence-Class Similarity Matrix Construction
 * ============================================================================ */

typedef enum {
    DIFF_PLAN_MEMCMP = 0,
    DIFF_PLAN_STRING,
    DIFF_PLAN_STATECHUNK,
    DIFF_PLAN_POINTER,
    DIFF_PLAN_REPEATED
} diff_plan_kind_t;

typedef struct {
    diff_plan_kind_t kind;
    size_t off1;
    size_t off2;
    size_t size;
    const nmo_type_field_t *f1;
    const nmo_type_field_t *f2;
} diff_plan_field_t;

typedef struct {
    const nmo_type_descriptor_t *t1;
    const nmo_type_descriptor_t *t2;
    size_t total;
    size_t always_eq;
    size_t check_count;
    diff_plan_field_t *checks;
    bool can_schema_equals;
    bool can_vtable_hash;
    nmo_allocator_t *allocator;
} diff_field_plan_t;

static void diff_field_plan_reset(diff_field_plan_t *plan)
{
    if (!plan) return;
    nmo_object_diff_free(plan->allocator, plan->checks);
    memset(plan, 0, sizeof(*plan));
}

static bool diff_field_plan_build(diff_field_plan_t *plan,
                                  const nmo_type_descriptor_t *t1,
                                  const nmo_type_descriptor_t *t2,
                                  const nmo_type_registry_t *reg1,
                                  nmo_allocator_t *allocator)
{
    diff_field_plan_reset(plan);
    plan->allocator = allocator;
    if (!t1 || !t2 || !nmo_type_has_reflection(t1) || !nmo_type_has_reflection(t2)) {
        return false;
    }

    plan->can_schema_equals =
        nmo_guid_equals(t1->guid, t2->guid) &&
        t1->size == t2->size &&
        t1->vtable != NULL && t2->vtable != NULL &&
        t1->vtable->equals != NULL &&
        t1->vtable->equals == t2->vtable->equals;
    plan->can_vtable_hash =
        plan->can_schema_equals &&
        t1->vtable->hash != NULL &&
        t1->vtable->hash == t2->vtable->hash;

    size_t field_count = nmo_type_get_field_count(t1);
    if (field_count > 0) {
        plan->checks = (diff_plan_field_t *)nmo_object_diff_alloc_array(
            allocator, field_count, sizeof(diff_plan_field_t), _Alignof(diff_plan_field_t), false);
        if (!plan->checks) {
            return false;
        }
    }

    for (size_t i = 0; i < field_count; i++) {
        const nmo_type_field_t *f1 = nmo_type_get_field_by_index(t1, i);
        if (!f1 || !f1->name || nmo_field_is_base_embedding(t1, f1)) continue;
        const nmo_type_field_t *f2 = (t1 == t2) ? f1 : nmo_type_get_field_by_name(t2, f1->name);
        plan->total++;
        if (!f2) continue;

        if ((f1->flags & NMO_FIELD_REPEATED) || (f2->flags & NMO_FIELD_REPEATED)) {
            if (nmo_object_diff_is_object_ref(f1) || nmo_object_diff_is_object_ref(f2)) {
                plan->always_eq++;
            } else {
                diff_plan_field_t *c = &plan->checks[plan->check_count++];
                c->kind = DIFF_PLAN_REPEATED;
                c->off1 = f1->offset;
                c->off2 = f2->offset;
                c->size = f1->size;
                c->f1 = f1;
                c->f2 = f2;
            }
            continue;
        }

        if (f1->size != f2->size) {
            continue;
        }

        if (nmo_object_diff_is_object_ref(f1)) {
            plan->always_eq++;
            continue;
        }

        diff_plan_field_t *c = &plan->checks[plan->check_count++];
        c->off1 = f1->offset;
        c->off2 = f2->offset;
        c->size = f1->size;
        c->f1 = f1;
        c->f2 = f2;

        if (nmo_guid_equals(f1->type_guid, CKPGUID_STATECHUNK) &&
            f1->size == sizeof(nmo_chunk_t *)) {
            c->kind = DIFF_PLAN_STATECHUNK;
        } else if (f1->flags & NMO_FIELD_POINTER) {
            const nmo_type_descriptor_t *pointee = reg1
                ? nmo_type_registry_find_by_guid(reg1, f1->type_guid) : NULL;
            c->kind = DIFF_PLAN_POINTER;
            c->size = (pointee && pointee->size > 0) ? pointee->size : f1->size;
        } else if (nmo_guid_equals(f1->type_guid, CKPGUID_STRING) &&
                   f1->size == sizeof(char *)) {
            c->kind = DIFF_PLAN_STRING;
        } else {
            c->kind = DIFF_PLAN_MEMCMP;
        }
    }

    plan->t1 = t1;
    plan->t2 = t2;
    return true;
}

static bool plan_field_equal(const diff_plan_field_t *c,
                             const diff_field_plan_t *plan,
                             const void *s1,
                             const void *s2,
                             const diff_side_t *side1,
                             const diff_side_t *side2)
{
    const uint8_t *p1 = (const uint8_t *)s1 + c->off1;
    const uint8_t *p2 = (const uint8_t *)s2 + c->off2;
    switch (c->kind) {
    case DIFF_PLAN_MEMCMP:
        if (c->size == 4u) {
            uint32_t a, b;
            memcpy(&a, p1, 4u);
            memcpy(&b, p2, 4u);
            return a == b;
        }
        if (c->size == 8u) {
            uint64_t a, b;
            memcpy(&a, p1, 8u);
            memcpy(&b, p2, 8u);
            return a == b;
        }
        return memcmp(p1, p2, c->size) == 0;
    case DIFF_PLAN_STRING: {
        const char *str1 = *(const char *const *)p1;
        const char *str2 = *(const char *const *)p2;
        if (!str1 || !str2) return str1 == str2;
        return strcmp(str1, str2) == 0;
    }
    case DIFF_PLAN_STATECHUNK:
        return nmo_object_diff_chunk_value_equal(
            *(nmo_chunk_t *const *)p1, *(nmo_chunk_t *const *)p2);
    case DIFF_PLAN_POINTER: {
        const void *a_ptr = *(const void *const *)p1;
        const void *b_ptr = *(const void *const *)p2;
        if (a_ptr == NULL && b_ptr == NULL) return true;
        if (a_ptr == NULL || b_ptr == NULL) return false;
        return memcmp(a_ptr, b_ptr, c->size) == 0;
    }
    case DIFF_PLAN_REPEATED:
        return nmo_object_diff_repeated_equal(
            plan->t1, s1, c->f1, side1->registry,
            plan->t2, s2, c->f2, side2->registry,
            side1->repo, side2->repo, NULL, false, 0u);
    }
    return false;
}

typedef struct {
    nmo_object_t *obj;
    const nmo_type_descriptor_t *type;
    const void *state;
    const nmo_chunk_t *chunk;
    const char *name;
    size_t name_len;
    uint64_t name_hash;
    uint64_t sig;
    uint64_t equiv_hash;
    uint32_t vtable_hash;
    bool has_vtable_hash;
} mat_item_t;

typedef struct {
    uint64_t hash;
    int32_t head;
} equiv_bucket_t;

static bool fill_mat_items(mat_item_t *items,
                           const uint32_t *u,
                           size_t n,
                           const graph_side_t *g,
                           const diff_side_t *s)
{
    bool all_reflected = true;
    for (size_t i = 0; i < n; i++) {
        uint32_t gi = u[i];
        nmo_object_t *obj = g->nodes[gi].obj;
        const nmo_type_descriptor_t *t = nmo_object_diff_resolve_type(s->registry, obj);
        const void *st = nmo_object_get_state(obj);
        const char *name = nmo_object_diff_norm_name(nmo_object_get_name(obj));
        size_t name_len = strlen(name);
        uint64_t nh = (uint64_t)nmo_hash_fnv1a(name, name_len);
        uint64_t sig = g->nodes[gi].sig;
        bool has_vh = (t != NULL && st != NULL && t->vtable != NULL && t->vtable->hash != NULL);
        uint32_t vh = has_vh ? t->vtable->hash(st) : 0u;
        uint64_t eh = diff_hash_u64((uint64_t)(uintptr_t)t) ^
                      diff_hash_u64(nh) ^
                      diff_hash_u64(sig) ^
                      (st != NULL ? 0x9e3779b97f4a7c15ull : 0ull);
        if (eh == 0ull) eh = 1ull;

        items[i].obj = obj;
        items[i].type = t;
        if (st == NULL || t == NULL || !nmo_type_has_reflection(t)) all_reflected = false;
        items[i].state = st;
        items[i].chunk = nmo_object_get_chunk(obj);
        items[i].name = name;
        items[i].name_len = name_len;
        items[i].name_hash = nh;
        items[i].sig = sig;
        items[i].equiv_hash = eh;
        items[i].vtable_hash = vh;
        items[i].has_vtable_hash = has_vh;
    }
    return all_reflected;
}

static bool same_side_equiv(const mat_item_t *a,
                            const mat_item_t *b,
                            const diff_side_t *side, bool compare_chunks,
                            diff_field_plan_t *self_plan,
                            nmo_allocator_t *allocator)
{
    if (a->type != b->type) return false;
    if (a->sig != b->sig) return false;
    if (a->name_hash != b->name_hash || a->name_len != b->name_len) return false;
    if (a->name_len > 0 && memcmp(a->name, b->name, a->name_len) != 0) return false;
    if ((a->state == NULL) != (b->state == NULL)) return false;

    /* Pair scoring can fall back to raw bytes if the other side lacks state. */
    if (compare_chunks && !nmo_object_diff_chunk_value_equal(a->chunk, b->chunk)) return false;
    if (a->state == NULL) return true;

    if (a->type != NULL && nmo_type_has_reflection(a->type)) {
        if (self_plan->t1 != a->type || self_plan->t2 != a->type) {
            if (!diff_field_plan_build(self_plan, a->type, a->type, side->registry, allocator)) {
                return false;
            }
        }
        for (size_t k = 0; k < self_plan->check_count; k++) {
            if (!plan_field_equal(&self_plan->checks[k], self_plan,
                                  a->state, b->state, side, side)) {
                return false;
            }
        }
        return true;
    }

    if (a->type != NULL && a->type->vtable != NULL && a->type->vtable->equals != NULL) {
        if (a->has_vtable_hash && a->vtable_hash != b->vtable_hash) return false;
        return a->type->vtable->equals(a->state, b->state);
    }
    return false;
}

static bool deduplicate_side(const mat_item_t *items,
                             size_t n,
                             const diff_side_t *side, bool compare_chunks,
                             nmo_allocator_t *allocator,
                             uint32_t **out_rep_of,
                             uint32_t **out_unique_idx,
                             size_t *out_unique_count)
{
    uint32_t *rep_of = (uint32_t *)nmo_object_diff_alloc_array(
        allocator, n, sizeof(uint32_t), _Alignof(uint32_t), false);
    uint32_t *unique_idx = (uint32_t *)nmo_object_diff_alloc_array(
        allocator, n, sizeof(uint32_t), _Alignof(uint32_t), false);
    size_t bcap = diff_next_pow2(n * 2u + 1u);
    equiv_bucket_t *buckets = (equiv_bucket_t *)nmo_object_diff_alloc_array(
        allocator, bcap, sizeof(equiv_bucket_t), _Alignof(equiv_bucket_t), true);
    int32_t *next_rep = (int32_t *)nmo_object_diff_alloc_array(
        allocator, n, sizeof(int32_t), _Alignof(int32_t), false);
    if (!rep_of || !unique_idx || !buckets || !next_rep) {
        nmo_object_diff_free(allocator, rep_of);
        nmo_object_diff_free(allocator, unique_idx);
        nmo_object_diff_free(allocator, buckets);
        nmo_object_diff_free(allocator, next_rep);
        return false;
    }

    diff_field_plan_t self_plan;
    memset(&self_plan, 0, sizeof(self_plan));
    size_t mask = bcap - 1u;
    size_t ucount = 0;

    for (size_t i = 0; i < n; i++) {
        uint64_t h = items[i].equiv_hash;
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
            if (same_side_equiv(&items[i], &items[unique_idx[r]], side, compare_chunks, &self_plan, allocator)) {
                found = r;
                break;
            }
        }
        if (found >= 0) {
            rep_of[i] = (uint32_t)found;
        } else {
            uint32_t rid = (uint32_t)ucount++;
            unique_idx[rid] = (uint32_t)i;
            next_rep[rid] = buckets[pos].head;
            buckets[pos].head = (int32_t)rid;
            rep_of[i] = rid;
        }
    }

    diff_field_plan_reset(&self_plan);
    nmo_object_diff_free(allocator, buckets);
    nmo_object_diff_free(allocator, next_rep);
    *out_rep_of = rep_of;
    *out_unique_idx = unique_idx;
    *out_unique_count = ucount;
    return true;
}

static float eval_pair_with_plan(const mat_item_t *a,
                                 const mat_item_t *b,
                                 const diff_side_t *s1,
                                 const diff_side_t *s2,
                                 diff_field_plan_t *plan,
                                 nmo_allocator_t *allocator)
{
    if (a->type && b->type && a->state && b->state &&
        nmo_type_has_reflection(a->type) && nmo_type_has_reflection(b->type)) {
        if (plan->t1 != a->type || plan->t2 != b->type) {
            if (!diff_field_plan_build(plan, a->type, b->type, s1->registry, allocator)) {
                return nmo_object_diff_initial_pair_similarity(a->obj, b->obj, s1, s2);
            }
        }

        size_t eq = plan->always_eq;
        for (size_t k = 0; k < plan->check_count; k++) {
            if (plan_field_equal(&plan->checks[k], plan, a->state, b->state, s1, s2)) {
                eq++;
            }
        }
        float local;
        if (plan->total == 0u || eq == plan->total) {
            local = 1.0f;
        } else if (plan->can_schema_equals &&
                   (!plan->can_vtable_hash || a->vtable_hash == b->vtable_hash) &&
                   a->type->vtable->equals(a->state, b->state)) {
            local = 1.0f;
        } else {
            local = (float)eq / (float)plan->total;
        }

        float name_sim = (a->name_hash == b->name_hash &&
                          a->name_len == b->name_len &&
                          (a->name_len == 0 || memcmp(a->name, b->name, a->name_len) == 0))
            ? 1.0f : 0.0f;
        float out = 0.9f * local + 0.1f * name_sim;
        if (out < 0.0f) out = 0.0f;
        if (out > 1.0f) out = 1.0f;
        return out;
    }

    return nmo_object_diff_initial_pair_similarity(a->obj, b->obj, s1, s2);
}

static class_matrix_t *mat_add(class_matrix_array_t *arr,
                               nmo_class_id_t cid,
                               size_t n1,
                               size_t n2)
{
    if (!arr || !n1 || !n2) return NULL;
    if (arr->count >= arr->cap) {
        size_t nc = arr->cap < 8 ? 8 : arr->cap * 2;
        class_matrix_t *ni = (class_matrix_t *)nmo_object_diff_realloc_array(
            arr->allocator, arr->items, nc, sizeof(class_matrix_t), _Alignof(class_matrix_t));
        if (!ni) return NULL;
        arr->items = ni;
        arr->cap = nc;
    }
    class_matrix_t *m = &arr->items[arr->count++];
    memset(m, 0, sizeof(*m));
    m->cid = cid;
    m->n1 = n1;
    m->n2 = n2;
    m->u1 = (uint32_t *)nmo_object_diff_alloc_array(arr->allocator, n1, sizeof(uint32_t), _Alignof(uint32_t), false);
    m->u2 = (uint32_t *)nmo_object_diff_alloc_array(arr->allocator, n2, sizeof(uint32_t), _Alignof(uint32_t), false);
    m->s0 = (float *)nmo_object_diff_alloc_array(arr->allocator, n1 * n2, sizeof(float), _Alignof(float), true);
    m->s = (float *)nmo_object_diff_alloc_array(arr->allocator, n1 * n2, sizeof(float), _Alignof(float), true);
    m->tmp = (float *)nmo_object_diff_alloc_array(arr->allocator, n1 * n2, sizeof(float), _Alignof(float), true);
    if (!m->u1 || !m->u2 || !m->s0 || !m->s || !m->tmp) return NULL;
    return m;
}

void nmo_object_diff_mats_destroy(class_matrix_array_t *mats)
{
    if (!mats) return;
    for (size_t i = 0; i < mats->count; i++) {
        nmo_object_diff_free(mats->allocator, mats->items[i].u1);
        nmo_object_diff_free(mats->allocator, mats->items[i].u2);
        nmo_object_diff_free(mats->allocator, mats->items[i].s0);
        nmo_object_diff_free(mats->allocator, mats->items[i].s);
        nmo_object_diff_free(mats->allocator, mats->items[i].tmp);
    }
    nmo_object_diff_free(mats->allocator, mats->items);
    memset(mats, 0, sizeof(*mats));
}

bool nmo_object_diff_build_unmatched_matrices(const class_bucket_array_t *buckets,
                                              const graph_side_t *g1,
                                              const graph_side_t *g2,
                                              const diff_side_t *s1,
                                              const diff_side_t *s2,
                                              const match_state_t *match,
                                              class_matrix_array_t *out)
{
    memset(out, 0, sizeof(*out));
    nmo_allocator_t *allocator = g1 ? g1->allocator : NULL;
    out->allocator = allocator;

    for (size_t bi = 0; bi < buckets->count; bi++) {
        const class_bucket_t *b = &buckets->items[bi];
        size_t n1 = 0, n2 = 0;
        for (size_t i = 0; i < b->count1; i++) {
            if (match->to2_by1[b->idx1[i]] < 0) n1++;
        }
        for (size_t j = 0; j < b->count2; j++) {
            if (match->to1_by2[b->idx2[j]] < 0) n2++;
        }
        if (!n1 || !n2) continue;

        class_matrix_t *m = mat_add(out, b->cid, n1, n2);
        if (!m) return false;

        size_t w = 0;
        for (size_t i = 0; i < b->count1; i++) {
            uint32_t idx = b->idx1[i];
            if (match->to2_by1[idx] < 0) m->u1[w++] = idx;
        }
        w = 0;
        for (size_t j = 0; j < b->count2; j++) {
            uint32_t idx = b->idx2[j];
            if (match->to1_by2[idx] < 0) m->u2[w++] = idx;
        }
        sort_indices_by_id(m->u1, m->n1, g1);
        sort_indices_by_id(m->u2, m->n2, g2);

        mat_item_t *items1 = (mat_item_t *)nmo_object_diff_alloc_array(
            allocator, m->n1, sizeof(mat_item_t), _Alignof(mat_item_t), false);
        mat_item_t *items2 = (mat_item_t *)nmo_object_diff_alloc_array(
            allocator, m->n2, sizeof(mat_item_t), _Alignof(mat_item_t), false);
        if (!items1 || !items2) {
            nmo_object_diff_free(allocator, items1);
            nmo_object_diff_free(allocator, items2);
            return false;
        }
        bool reflected1 = fill_mat_items(items1, m->u1, m->n1, g1, s1);
        bool reflected2 = fill_mat_items(items2, m->u2, m->n2, g2, s2);

        uint32_t *rep1 = NULL, *uniq1 = NULL;
        uint32_t *rep2 = NULL, *uniq2 = NULL;
        size_t k1 = 0, k2 = 0;
        bool compare_chunks = !(reflected1 && reflected2);
        bool dedup_ok =
            deduplicate_side(items1, m->n1, s1, compare_chunks, allocator, &rep1, &uniq1, &k1) &&
            deduplicate_side(items2, m->n2, s2, compare_chunks, allocator, &rep2, &uniq2, &k2);

        diff_field_plan_t plan;
        memset(&plan, 0, sizeof(plan));

        if (dedup_ok && k1 > 0 && k2 > 0) {
            float *rep_sim = (float *)nmo_object_diff_alloc_array(
                allocator, k1 * k2, sizeof(float), _Alignof(float), false);
            if (rep_sim != NULL) {
                for (size_t a = 0; a < k1; a++) {
                    const mat_item_t *ia = &items1[uniq1[a]];
                    float *row = &rep_sim[a * k2];
                    for (size_t c = 0; c < k2; c++) {
                        row[c] = eval_pair_with_plan(ia, &items2[uniq2[c]], s1, s2, &plan, allocator);
                    }
                }
                for (size_t i = 0; i < m->n1; i++) {
                    const float *src_row = &rep_sim[(size_t)rep1[i] * k2];
                    float *dst_s0 = &m->s0[i * m->n2];
                    float *dst_s = &m->s[i * m->n2];
                    for (size_t j = 0; j < m->n2; j++) {
                        float v = src_row[rep2[j]];
                        dst_s0[j] = v;
                        dst_s[j] = v;
                    }
                }
                nmo_object_diff_free(allocator, rep_sim);
            } else {
                dedup_ok = false;
            }
        } else {
            dedup_ok = false;
        }

        if (!dedup_ok) {
            for (size_t i = 0; i < m->n1; i++) {
                float *dst_s0 = &m->s0[i * m->n2];
                float *dst_s = &m->s[i * m->n2];
                for (size_t j = 0; j < m->n2; j++) {
                    float init = eval_pair_with_plan(&items1[i], &items2[j], s1, s2, &plan, allocator);
                    dst_s0[j] = init;
                    dst_s[j] = init;
                }
            }
        }

        diff_field_plan_reset(&plan);
        nmo_object_diff_free(allocator, rep1);
        nmo_object_diff_free(allocator, uniq1);
        nmo_object_diff_free(allocator, rep2);
        nmo_object_diff_free(allocator, uniq2);
        nmo_object_diff_free(allocator, items1);
        nmo_object_diff_free(allocator, items2);
    }
    return true;
}
