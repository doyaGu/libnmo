#ifndef NMO_REF_GRAPH_INTERNAL_H
#define NMO_REF_GRAPH_INTERNAL_H

#include "object/nmo_ref_graph.h"

/* Borrow edges from the graph for the duration of a read. The cursor gives
 * the total match count even when the reader stops at the first edge. */
typedef struct nmo_ref_edge_cursor {
    const nmo_ref_graph_t *graph;
    const struct nmo_ref_adjacency_entry *entries;
    size_t count;
    size_t pos;
    nmo_object_id_t object_id;
    nmo_ref_direction_t direction;
    size_t scan_pos;
    bool indexed;
} nmo_ref_edge_cursor_t;

void nmo_ref_edge_cursor_init(
    const nmo_ref_graph_t *graph, nmo_object_id_t object_id,
    nmo_ref_direction_t direction, nmo_ref_edge_cursor_t *cursor);
const nmo_ref_edge_t *nmo_ref_edge_cursor_next(nmo_ref_edge_cursor_t *cursor);

#endif
