#include "object/nmo_object_refs.h"

#include "object/nmo_object_repository.h"
#include "../object/ref_graph_internal.h"
#include "document_internal.h"

static size_t visit_edges(
    const nmo_ref_graph_t *graph, const nmo_object_repository_t *repository,
    nmo_object_id_t object_id, nmo_ref_direction_t direction,
    nmo_object_refs_edge_visitor_fn visitor, void *user_data)
{
    nmo_ref_edge_cursor_t cursor;
    nmo_ref_edge_cursor_init(graph, object_id, direction, &cursor);
    const bool incoming = direction == NMO_REF_DIR_INCOMING;
    const nmo_ref_edge_t *ref;
    while (visitor != NULL && (ref = nmo_ref_edge_cursor_next(&cursor)) != NULL) {
        nmo_object_refs_edge_t edge = {
            .edge = ref,
            .is_incoming = incoming,
            .peer = nmo_object_repository_find_by_id(repository, incoming ? ref->from : ref->to)
        };
        if (!visitor(&edge, user_data)) break;
    }
    return cursor.count;
}

nmo_status_t nmo_object_refs_iterate(
    nmo_document_t *document,
    nmo_object_id_t object_id,
    nmo_object_refs_direction_t direction,
    nmo_object_refs_edge_visitor_fn visitor,
    void *user_data,
    nmo_object_refs_result_t *out_result)
{
    if (document == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_object_repository_t *repository = nmo_document_internal_repository(document);
    nmo_ref_graph_t *graph = nmo_document_internal_ref_graph(document);
    if (graph == NULL || repository == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_object_refs_result_t result = {0};

    if ((direction & NMO_OBJECT_REFS_OUTGOING) != 0u) {
        result.outgoing = visit_edges(
            graph, repository, object_id, NMO_REF_DIR_OUTGOING, visitor, user_data);
    }
    if ((direction & NMO_OBJECT_REFS_INCOMING) != 0u) {
        result.incoming = visit_edges(
            graph, repository, object_id, NMO_REF_DIR_INCOMING, visitor, user_data);
    }

    if (out_result != NULL) {
        *out_result = result;
    }
    return NMO_OK;
}

