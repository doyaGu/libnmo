/**
 * @file object_diff_internal.h
 * @brief Internal shared types and helpers for semantic object diffing.
 */

#ifndef NMO_DOCUMENT_OBJECT_DIFF_INTERNAL_H
#define NMO_DOCUMENT_OBJECT_DIFF_INTERNAL_H

#include "object/nmo_object_diff.h"
#include "core/nmo_allocator.h"
#include "format/nmo_chunk.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_ref_graph.h"
#include "type/nmo_type_system.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    nmo_context_t *ctx;
    nmo_type_registry_t *registry;
    nmo_object_repository_t *repo;
} diff_side_t;

typedef struct {
    nmo_allocator_t *allocator;
    nmo_object_id_t *ids1;
    nmo_object_id_t *ids2;
    size_t count;
} match_lookup_t;

typedef struct {
    uint32_t other;
    nmo_class_id_t other_class;
    nmo_ref_kind_t kind;
} topo_edge_t;

typedef struct {
    nmo_object_t *obj;
    nmo_object_id_t id;
    nmo_class_id_t cid;
    const char *name;
    uint64_t sig;
    size_t out_start;
    size_t out_count;
    size_t in_start;
    size_t in_count;
} diff_node_t;

typedef struct {
    diff_side_t side;
    nmo_allocator_t *allocator;
    diff_node_t *nodes;
    size_t count;
    topo_edge_t *out_edges;
    topo_edge_t *in_edges;
} graph_side_t;

typedef struct {
    nmo_allocator_t *allocator;
    int *to2_by1;
    int *to1_by2;
    float *sim_by1;
    uint8_t *anchor_by1;
    size_t n1;
    size_t n2;
} match_state_t;

typedef struct {
    nmo_class_id_t cid;
    uint32_t *idx1;
    size_t count1;
    size_t cap1;
    uint32_t *idx2;
    size_t count2;
    size_t cap2;
} class_bucket_t;

typedef struct {
    nmo_allocator_t *allocator;
    class_bucket_t *items;
    size_t count;
    size_t cap;
} class_bucket_array_t;

typedef struct {
    nmo_class_id_t cid;
    uint32_t *u1;
    size_t n1;
    uint32_t *u2;
    size_t n2;
    float *s0;
    float *s;
    float *tmp;
} class_matrix_t;

typedef struct {
    nmo_allocator_t *allocator;
    class_matrix_t *items;
    size_t count;
    size_t cap;
} class_matrix_array_t;

typedef struct {
    uint32_t idx1;
    uint32_t idx2;
    float sim;
} pair_match_t;

/* Allocator and value helpers defined in object_diff.c */
bool nmo_object_diff_mul_size(size_t a, size_t b, size_t *out);
void *nmo_object_diff_alloc_array(nmo_allocator_t *allocator,
                                  size_t count,
                                  size_t elem_size,
                                  size_t alignment,
                                  bool zeroed);
void nmo_object_diff_free(nmo_allocator_t *allocator, void *ptr);
void *nmo_object_diff_realloc_array(nmo_allocator_t *allocator,
                                    void *ptr,
                                    size_t count,
                                    size_t elem_size,
                                    size_t alignment);
const char *nmo_object_diff_norm_name(const char *name);
const nmo_type_descriptor_t *nmo_object_diff_resolve_type(
    const nmo_type_registry_t *registry,
    const nmo_object_t *obj);
bool nmo_object_diff_is_object_ref(const nmo_type_field_t *field);
bool nmo_object_diff_chunk_value_equal(const nmo_chunk_t *chunk1,
                                       const nmo_chunk_t *chunk2);
bool nmo_object_diff_schema_instance_equal(const nmo_type_descriptor_t *t1,
                                           const void *instance1,
                                           const nmo_type_descriptor_t *t2,
                                           const void *instance2);
bool nmo_object_diff_repeated_equal(const nmo_type_descriptor_t *t1,
                                    const void *instance1,
                                    const nmo_type_field_t *f1,
                                    const nmo_type_registry_t *registry1,
                                    const nmo_type_descriptor_t *t2,
                                    const void *instance2,
                                    const nmo_type_field_t *f2,
                                    const nmo_type_registry_t *registry2,
                                    const nmo_object_repository_t *repo1,
                                    const nmo_object_repository_t *repo2,
                                    const match_lookup_t *lookup,
                                    bool use_refs,
                                    unsigned depth);
float nmo_object_diff_initial_pair_similarity(const nmo_object_t *obj1,
                                              const nmo_object_t *obj2,
                                              const diff_side_t *s1,
                                              const diff_side_t *s2);
uint64_t nmo_object_diff_compute_signature(const nmo_object_t *obj,
                                           const nmo_type_registry_t *reg);
void nmo_object_diff_match_lookup_reset(match_lookup_t *lookup);

/* Graph, anchoring, similarity matrix, flooding, Hungarian, and lookup helpers in object_diff_match.c */
bool nmo_object_diff_build_graph_side(const diff_side_t *src,
                                      nmo_allocator_t *allocator,
                                      graph_side_t *dst);
void nmo_object_diff_graph_side_destroy(graph_side_t *g);
bool nmo_object_diff_build_buckets(const graph_side_t *g1,
                                   const graph_side_t *g2,
                                   class_bucket_array_t *out);
void nmo_object_diff_buckets_destroy(class_bucket_array_t *b);
bool nmo_object_diff_match_init(match_state_t *m,
                                size_t n1,
                                size_t n2,
                                nmo_allocator_t *allocator);
void nmo_object_diff_match_destroy(match_state_t *m);
void nmo_object_diff_anchor_bucket(const class_bucket_t *b,
                                   const graph_side_t *g1,
                                   const graph_side_t *g2,
                                   const diff_side_t *s1,
                                   const diff_side_t *s2,
                                   match_state_t *m);
bool nmo_object_diff_build_unmatched_matrices(const class_bucket_array_t *buckets,
                                              const graph_side_t *g1,
                                              const graph_side_t *g2,
                                              const diff_side_t *s1,
                                              const diff_side_t *s2,
                                              const match_state_t *match,
                                              class_matrix_array_t *out);
void nmo_object_diff_mats_destroy(class_matrix_array_t *mats);
bool nmo_object_diff_run_flood(const graph_side_t *g1,
                               const graph_side_t *g2,
                               const match_state_t *match,
                               class_matrix_array_t *mats);
bool nmo_object_diff_apply_hungarian(class_matrix_array_t *mats,
                                     match_state_t *match,
                                     float min_similarity);
void nmo_object_diff_sort_pairs(pair_match_t *pairs,
                                size_t n,
                                const graph_side_t *g1,
                                const graph_side_t *g2);
bool nmo_object_diff_build_lookup(const graph_side_t *g1,
                                  const graph_side_t *g2,
                                  const match_state_t *match,
                                  nmo_allocator_t *allocator,
                                  match_lookup_t *lookup);

#endif /* NMO_DOCUMENT_OBJECT_DIFF_INTERNAL_H */
