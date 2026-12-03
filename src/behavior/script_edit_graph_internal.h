#ifndef NMO_SCRIPT_EDIT_GRAPH_INTERNAL_H
#define NMO_SCRIPT_EDIT_GRAPH_INTERNAL_H

#include "behavior/nmo_behavior_analyze.h"
#include "behavior/nmo_script_edit_graph.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/nmo_object_repository.h"
#include "type/nmo_type_system.h"

#include <stdbool.h>
#include <stddef.h>

struct nmo_script_edit_graph {
    nmo_object_id_t root_behavior_id;
    bool edit_ready;
    bool owner_index_available;

    nmo_status_t reference_validation_status;
    size_t broken_reference_count;

    nmo_object_repository_t *repo;
    const nmo_type_registry_t *type_registry;
    const nmo_behavior_index_t *behavior_index;

    nmo_script_edit_node_t *nodes;
    size_t node_count;
    size_t node_capacity;

    nmo_script_edit_control_edge_t *control_edges;
    size_t control_edge_count;
    size_t control_edge_capacity;

    nmo_script_edit_data_edge_t *data_edges;
    size_t data_edge_count;
    size_t data_edge_capacity;

    nmo_ref_edge_t *reference_edges;
    size_t reference_edge_count;
};

const nmo_script_edit_node_t *nmo_script_edit_graph_find_node(
    const nmo_script_edit_graph_t *graph,
    nmo_object_id_t object_id);
bool nmo_script_edit_graph_populate_owner(
    const nmo_behavior_index_t *index,
    nmo_object_id_t object_id,
    nmo_script_edit_endpoint_t *endpoint);
const nmo_behavior_state_t *nmo_script_edit_graph_behavior_state(
    const nmo_script_edit_graph_t *graph,
    nmo_object_id_t behavior_id);

#endif /* NMO_SCRIPT_EDIT_GRAPH_INTERNAL_H */
