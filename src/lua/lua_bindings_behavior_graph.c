#include "lua_bindings_behavior_internal.h"

#include "behavior/nmo_script_edit_graph.h"
#include "core/nmo_arena.h"
#include "core/nmo_error.h"
#include "core/nmo_guid.h"

#include "lauxlib.h"

#include <string.h>

static void nmo_lua_behavior_push_guid_string(lua_State *state, nmo_guid_t guid)
{
    char guid_buffer[32];
    if (nmo_guid_is_null(guid) ||
        nmo_guid_format(guid, guid_buffer, sizeof(guid_buffer)) <= 0) {
        lua_pushnil(state);
        return;
    }
    lua_pushstring(state, guid_buffer);
}

static void nmo_lua_behavior_push_graph_endpoint(
    lua_State *state,
    const nmo_script_edit_endpoint_t *endpoint)
{
    lua_createtable(state, 0, 4);
    nmo_lua_set_integer_field(state, "object_id", (lua_Integer)endpoint->object_id);
    nmo_lua_set_integer_field(
        state, "owner_behavior_id", (lua_Integer)endpoint->owner_behavior_id);
    nmo_lua_set_integer_field(
        state, "owner_index", (lua_Integer)endpoint->owner_index);
    nmo_lua_set_integer_field(state, "kind", (lua_Integer)endpoint->kind);
}

static void nmo_lua_behavior_push_graph_node(
    lua_State *state,
    const nmo_script_edit_node_t *node)
{
    lua_createtable(state, 0, 10);
    nmo_lua_set_integer_field(state, "object_id", (lua_Integer)node->object_id);
    nmo_lua_set_integer_field(state, "kind", (lua_Integer)node->kind);
    nmo_lua_set_optional_string_field(state, "name", node->name);
    nmo_lua_set_integer_field(state, "class_id", (lua_Integer)node->class_id);
    nmo_lua_set_optional_string_field(state, "class_name", node->class_name);
    nmo_lua_set_integer_field(state, "depth", (lua_Integer)node->depth);
    nmo_lua_set_integer_field(
        state, "parent_behavior_id", (lua_Integer)node->parent_behavior_id);
    nmo_lua_set_integer_field(
        state, "owner_behavior_id", (lua_Integer)node->owner_behavior_id);
    nmo_lua_set_integer_field(
        state, "owner_slot_index", (lua_Integer)node->owner_slot_index);
    nmo_lua_set_integer_field(
        state, "owner_slot_kind", (lua_Integer)node->owner_slot_kind);
}

static void nmo_lua_behavior_push_graph_control_edge(
    lua_State *state,
    const nmo_script_edit_control_edge_t *edge)
{
    lua_createtable(state, 0, 5);
    nmo_lua_set_integer_field(state, "link_id", (lua_Integer)edge->link_id);
    nmo_lua_behavior_push_graph_endpoint(state, &edge->source);
    lua_setfield(state, -2, "source");
    nmo_lua_behavior_push_graph_endpoint(state, &edge->target);
    lua_setfield(state, -2, "target");
    nmo_lua_set_integer_field(
        state, "activation_delay", (lua_Integer)edge->activation_delay);
    nmo_lua_set_integer_field(
        state,
        "initial_activation_delay",
        (lua_Integer)edge->initial_activation_delay);
}

static void nmo_lua_behavior_push_graph_data_edge(
    lua_State *state,
    const nmo_script_edit_data_edge_t *edge)
{
    lua_createtable(state, 0, 6);
    nmo_lua_set_integer_field(
        state, "source_parameter_id", (lua_Integer)edge->source_parameter_id);
    nmo_lua_set_integer_field(
        state, "target_parameter_id", (lua_Integer)edge->target_parameter_id);
    nmo_lua_set_integer_field(
        state, "source_owner_id", (lua_Integer)edge->source_owner_id);
    nmo_lua_set_integer_field(
        state, "target_owner_id", (lua_Integer)edge->target_owner_id);
    nmo_lua_behavior_push_guid_string(state, edge->type_guid);
    lua_setfield(state, -2, "type_guid");
    nmo_lua_set_boolean_field(state, "shared", edge->shared);
}

static void nmo_lua_behavior_push_ref_edge(lua_State *state,
                                           const nmo_ref_edge_t *edge)
{
    lua_createtable(state, 0, 5);
    nmo_lua_set_integer_field(state, "from", (lua_Integer)edge->from);
    nmo_lua_set_integer_field(state, "to", (lua_Integer)edge->to);
    nmo_lua_set_integer_field(state, "kind", (lua_Integer)edge->kind);
    nmo_lua_set_optional_string_field(state, "field_path", edge->field_path);
    nmo_lua_set_integer_field(state, "index", (lua_Integer)edge->index);
}

static void nmo_lua_behavior_push_graph_node_array(
    lua_State *state,
    const nmo_script_edit_node_t *nodes,
    size_t count)
{
    lua_createtable(state, (int)count, 0);
    for (size_t i = 0u; i < count; ++i) {
        nmo_lua_behavior_push_graph_node(state, &nodes[i]);
        lua_rawseti(state, -2, (lua_Integer)i + 1);
    }
}

static void nmo_lua_behavior_push_graph_control_edge_array(
    lua_State *state,
    const nmo_script_edit_control_edge_t *edges,
    size_t count)
{
    lua_createtable(state, (int)count, 0);
    for (size_t i = 0u; i < count; ++i) {
        nmo_lua_behavior_push_graph_control_edge(state, &edges[i]);
        lua_rawseti(state, -2, (lua_Integer)i + 1);
    }
}

static void nmo_lua_behavior_push_graph_data_edge_array(
    lua_State *state,
    const nmo_script_edit_data_edge_t *edges,
    size_t count)
{
    lua_createtable(state, (int)count, 0);
    for (size_t i = 0u; i < count; ++i) {
        nmo_lua_behavior_push_graph_data_edge(state, &edges[i]);
        lua_rawseti(state, -2, (lua_Integer)i + 1);
    }
}

static void nmo_lua_behavior_push_ref_edge_array(lua_State *state,
                                                 const nmo_ref_edge_t *edges,
                                                 size_t count)
{
    lua_createtable(state, (int)count, 0);
    for (size_t i = 0u; i < count; ++i) {
        nmo_lua_behavior_push_ref_edge(state, &edges[i]);
        lua_rawseti(state, -2, (lua_Integer)i + 1);
    }
}

static nmo_status_t nmo_lua_behavior_build_graph_from_args(
    lua_State *state,
    int document_index,
    int root_index,
    int depth_index,
    nmo_script_edit_graph_t **out_graph)
{
    nmo_document_t *document = NULL;
    nmo_object_id_t root_behavior_id = 0u;
    uint32_t max_depth = UINT32_MAX;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, document_index, &document, NULL);
    if (status != NMO_OK) {
        return status;
    }

    root_behavior_id = (nmo_object_id_t)luaL_checkinteger(state, root_index);
    if (root_behavior_id == 0u) {
        return NMO_ERR_NOT_FOUND;
    }
    if (!lua_isnoneornil(state, depth_index)) {
        max_depth = (uint32_t)luaL_checkinteger(state, depth_index);
    }

    return nmo_script_edit_graph_build(document,
                                       root_behavior_id,
                                       max_depth,
                                       out_graph);
}

static nmo_status_t nmo_lua_behavior_build_graph_and_target_from_args(
    lua_State *state,
    int document_index,
    int root_index,
    int target_index,
    int depth_index,
    nmo_object_id_t *out_target_id,
    nmo_script_edit_graph_t **out_graph)
{
    nmo_document_t *document = NULL;
    nmo_object_id_t root_behavior_id = 0u;
    uint32_t max_depth = UINT32_MAX;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, document_index, &document, NULL);
    if (status != NMO_OK) {
        return status;
    }

    root_behavior_id = (nmo_object_id_t)luaL_checkinteger(state, root_index);
    *out_target_id = (nmo_object_id_t)luaL_checkinteger(state, target_index);
    if (!lua_isnoneornil(state, depth_index)) {
        max_depth = (uint32_t)luaL_checkinteger(state, depth_index);
    }
    if (root_behavior_id == 0u) {
        return NMO_ERR_NOT_FOUND;
    }

    return nmo_script_edit_graph_build(document,
                                       root_behavior_id,
                                       max_depth,
                                       out_graph);
}

static int nmo_lua_behavior_graph(lua_State *state)
{
    nmo_script_edit_graph_t *graph = NULL;
    nmo_arena_t *arena = NULL;
    const nmo_script_edit_node_t *nodes = NULL;
    const nmo_script_edit_control_edge_t *control_edges = NULL;
    const nmo_script_edit_data_edge_t *data_edges = NULL;
    const nmo_ref_edge_t *external_refs = NULL;
    size_t node_count = 0u;
    size_t control_edge_count = 0u;
    size_t data_edge_count = 0u;
    size_t external_ref_count = 0u;
    size_t broken_ref_count = 0u;
    nmo_status_t status =
        nmo_lua_behavior_build_graph_from_args(state, 1, 2, 3, &graph);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to build behavior graph");
    }

    arena = nmo_arena_create(NULL, 0);
    if (arena == NULL) {
        nmo_script_edit_graph_destroy(graph);
        return nmo_lua_raise_last_error(state, NMO_ERR_NOMEM, "Failed to allocate graph arena");
    }

    nodes = nmo_script_edit_graph_nodes(graph, &node_count);
    control_edges = nmo_script_edit_graph_control_edges(graph, &control_edge_count);
    data_edges = nmo_script_edit_graph_data_edges(graph, &data_edge_count);
    status = nmo_script_edit_graph_reference_validation_status(graph, &broken_ref_count);
    if (status == NMO_OK) {
        status = nmo_script_edit_graph_get_external_refs(graph,
                                                         arena,
                                                         &external_refs,
                                                         &external_ref_count);
    }
    if (status != NMO_OK) {
        nmo_arena_destroy(arena);
        nmo_script_edit_graph_destroy(graph);
        return nmo_lua_raise_last_error(state, status, "Failed to inspect behavior graph");
    }

    lua_createtable(state, 0, 7);
    nmo_lua_set_integer_field(
        state,
        "root_behavior_id",
        (lua_Integer)nmo_script_edit_graph_root_behavior_id(graph));
    nmo_lua_set_boolean_field(
        state, "edit_ready", nmo_script_edit_graph_edit_ready(graph));
    nmo_lua_set_boolean_field(
        state,
        "owner_index_available",
        nmo_script_edit_graph_owner_index_available(graph));
    nmo_lua_set_integer_field(
        state, "broken_ref_count", (lua_Integer)broken_ref_count);
    nmo_lua_behavior_push_graph_node_array(state, nodes, node_count);
    lua_setfield(state, -2, "nodes");
    nmo_lua_behavior_push_graph_control_edge_array(state, control_edges, control_edge_count);
    lua_setfield(state, -2, "control_edges");
    nmo_lua_behavior_push_graph_data_edge_array(state, data_edges, data_edge_count);
    lua_setfield(state, -2, "data_edges");
    nmo_lua_behavior_push_ref_edge_array(state, external_refs, external_ref_count);
    lua_setfield(state, -2, "external_refs");

    nmo_arena_destroy(arena);
    nmo_script_edit_graph_destroy(graph);
    return 1;
}

static int nmo_lua_behavior_graph_find_owner(lua_State *state)
{
    nmo_script_edit_graph_t *graph = NULL;
    nmo_object_id_t object_id = 0u;
    nmo_script_edit_endpoint_t owner = {0};
    nmo_status_t status =
        nmo_lua_behavior_build_graph_and_target_from_args(
            state, 1, 2, 3, 4, &object_id, &graph);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to build behavior graph");
    }

    status = nmo_script_edit_graph_find_owner(graph, object_id, &owner);
    nmo_script_edit_graph_destroy(graph);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to resolve graph owner");
    }

    nmo_lua_behavior_push_graph_endpoint(state, &owner);
    return 1;
}

static int nmo_lua_behavior_graph_incoming_control(lua_State *state)
{
    nmo_script_edit_graph_t *graph = NULL;
    nmo_object_id_t behavior_id = 0u;
    nmo_arena_t *arena = NULL;
    const nmo_script_edit_control_edge_t *edges = NULL;
    size_t count = 0u;
    nmo_status_t status =
        nmo_lua_behavior_build_graph_and_target_from_args(
            state, 1, 2, 3, 4, &behavior_id, &graph);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to build behavior graph");
    }

    arena = nmo_arena_create(NULL, 0);
    if (arena == NULL) {
        nmo_script_edit_graph_destroy(graph);
        return nmo_lua_raise_last_error(state, NMO_ERR_NOMEM, "Failed to allocate graph arena");
    }

    status = nmo_script_edit_graph_get_incoming_control(graph, behavior_id, arena, &edges, &count);
    if (status == NMO_ERR_NOT_FOUND) {
        nmo_arena_destroy(arena);
        nmo_script_edit_graph_destroy(graph);
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        nmo_arena_destroy(arena);
        nmo_script_edit_graph_destroy(graph);
        return nmo_lua_raise_last_error(state, status, "Failed to inspect incoming control edges");
    }

    nmo_lua_behavior_push_graph_control_edge_array(state, edges, count);
    nmo_arena_destroy(arena);
    nmo_script_edit_graph_destroy(graph);
    return 1;
}

static int nmo_lua_behavior_graph_outgoing_control(lua_State *state)
{
    nmo_script_edit_graph_t *graph = NULL;
    nmo_object_id_t behavior_id = 0u;
    nmo_arena_t *arena = NULL;
    const nmo_script_edit_control_edge_t *edges = NULL;
    size_t count = 0u;
    nmo_status_t status =
        nmo_lua_behavior_build_graph_and_target_from_args(
            state, 1, 2, 3, 4, &behavior_id, &graph);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to build behavior graph");
    }

    arena = nmo_arena_create(NULL, 0);
    if (arena == NULL) {
        nmo_script_edit_graph_destroy(graph);
        return nmo_lua_raise_last_error(state, NMO_ERR_NOMEM, "Failed to allocate graph arena");
    }

    status = nmo_script_edit_graph_get_outgoing_control(graph, behavior_id, arena, &edges, &count);
    if (status == NMO_ERR_NOT_FOUND) {
        nmo_arena_destroy(arena);
        nmo_script_edit_graph_destroy(graph);
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        nmo_arena_destroy(arena);
        nmo_script_edit_graph_destroy(graph);
        return nmo_lua_raise_last_error(state, status, "Failed to inspect outgoing control edges");
    }

    nmo_lua_behavior_push_graph_control_edge_array(state, edges, count);
    nmo_arena_destroy(arena);
    nmo_script_edit_graph_destroy(graph);
    return 1;
}

static int nmo_lua_behavior_graph_parameter_sources(lua_State *state)
{
    nmo_script_edit_graph_t *graph = NULL;
    nmo_object_id_t parameter_id = 0u;
    nmo_arena_t *arena = NULL;
    const nmo_script_edit_data_edge_t *edges = NULL;
    size_t count = 0u;
    nmo_status_t status =
        nmo_lua_behavior_build_graph_and_target_from_args(
            state, 1, 2, 3, 4, &parameter_id, &graph);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to build behavior graph");
    }

    arena = nmo_arena_create(NULL, 0);
    if (arena == NULL) {
        nmo_script_edit_graph_destroy(graph);
        return nmo_lua_raise_last_error(state, NMO_ERR_NOMEM, "Failed to allocate graph arena");
    }

    status = nmo_script_edit_graph_get_parameter_sources(graph, parameter_id, arena, &edges, &count);
    if (status == NMO_ERR_NOT_FOUND) {
        nmo_arena_destroy(arena);
        nmo_script_edit_graph_destroy(graph);
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        nmo_arena_destroy(arena);
        nmo_script_edit_graph_destroy(graph);
        return nmo_lua_raise_last_error(state, status, "Failed to inspect parameter sources");
    }

    nmo_lua_behavior_push_graph_data_edge_array(state, edges, count);
    nmo_arena_destroy(arena);
    nmo_script_edit_graph_destroy(graph);
    return 1;
}

static int nmo_lua_behavior_graph_parameter_destinations(lua_State *state)
{
    nmo_script_edit_graph_t *graph = NULL;
    nmo_object_id_t parameter_id = 0u;
    nmo_arena_t *arena = NULL;
    const nmo_script_edit_data_edge_t *edges = NULL;
    size_t count = 0u;
    nmo_status_t status =
        nmo_lua_behavior_build_graph_and_target_from_args(
            state, 1, 2, 3, 4, &parameter_id, &graph);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to build behavior graph");
    }

    arena = nmo_arena_create(NULL, 0);
    if (arena == NULL) {
        nmo_script_edit_graph_destroy(graph);
        return nmo_lua_raise_last_error(state, NMO_ERR_NOMEM, "Failed to allocate graph arena");
    }

    status = nmo_script_edit_graph_get_parameter_destinations(graph,
                                                              parameter_id,
                                                              arena,
                                                              &edges,
                                                              &count);
    if (status == NMO_ERR_NOT_FOUND) {
        nmo_arena_destroy(arena);
        nmo_script_edit_graph_destroy(graph);
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        nmo_arena_destroy(arena);
        nmo_script_edit_graph_destroy(graph);
        return nmo_lua_raise_last_error(state,
                                        status,
                                        "Failed to inspect parameter destinations");
    }

    nmo_lua_behavior_push_graph_data_edge_array(state, edges, count);
    nmo_arena_destroy(arena);
    nmo_script_edit_graph_destroy(graph);
    return 1;
}

static nmo_status_t nmo_lua_behavior_parse_graph_handle_kind(
    lua_State *state,
    int index,
    nmo_script_edit_handle_kind_t *out_kind)
{
    if (lua_isinteger(state, index)) {
        lua_Integer value = lua_tointeger(state, index);
        if (value < (lua_Integer)NMO_SCRIPT_EDIT_HANDLE_OBJECT_ID ||
            value > (lua_Integer)NMO_SCRIPT_EDIT_HANDLE_SLOT) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "invalid graph handle kind");
        }
        *out_kind = (nmo_script_edit_handle_kind_t)value;
        NMO_RETURN_OK();
    }

    if (!lua_isstring(state, index)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "graph handle kind must be a string or integer");
    }

    const char *kind = lua_tostring(state, index);
    if (kind == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "graph handle kind must be non-null");
    }
    if (strcmp(kind, "object_id") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_HANDLE_OBJECT_ID;
        NMO_RETURN_OK();
    }
    if (strcmp(kind, "alias") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_HANDLE_ALIAS;
        NMO_RETURN_OK();
    }
    if (strcmp(kind, "query") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_HANDLE_QUERY;
        NMO_RETURN_OK();
    }
    if (strcmp(kind, "slot") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_HANDLE_SLOT;
        NMO_RETURN_OK();
    }

    NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                     "unknown graph handle kind '%s'", kind);
}

static nmo_status_t nmo_lua_behavior_parse_graph_op_kind(
    lua_State *state,
    int index,
    nmo_script_edit_op_kind_t *out_kind)
{
    if (lua_isinteger(state, index)) {
        lua_Integer value = lua_tointeger(state, index);
        if (value < (lua_Integer)NMO_SCRIPT_EDIT_OP_NODE_ADD ||
            value > (lua_Integer)NMO_SCRIPT_EDIT_OP_VALIDATE) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "invalid graph operation kind");
        }
        *out_kind = (nmo_script_edit_op_kind_t)value;
        NMO_RETURN_OK();
    }

    if (!lua_isstring(state, index)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "graph operation kind must be a string or integer");
    }

    const char *kind = lua_tostring(state, index);
    if (kind == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "graph operation kind must be non-null");
    }
    if (strcmp(kind, "node_add") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_OP_NODE_ADD;
    } else if (strcmp(kind, "node_remove") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_OP_NODE_REMOVE;
    } else if (strcmp(kind, "io_add") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_OP_IO_ADD;
    } else if (strcmp(kind, "io_rename") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_OP_IO_RENAME;
    } else if (strcmp(kind, "io_remove") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_OP_IO_REMOVE;
    } else if (strcmp(kind, "link_add") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_OP_LINK_ADD;
    } else if (strcmp(kind, "link_rewire") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_OP_LINK_REWIRE;
    } else if (strcmp(kind, "link_remove") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_OP_LINK_REMOVE;
    } else if (strcmp(kind, "param_add") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_OP_PARAM_ADD;
    } else if (strcmp(kind, "param_set") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_OP_PARAM_SET;
    } else if (strcmp(kind, "param_connect") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_OP_PARAM_CONNECT;
    } else if (strcmp(kind, "param_disconnect") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_OP_PARAM_DISCONNECT;
    } else if (strcmp(kind, "param_remove") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_OP_PARAM_REMOVE;
    } else if (strcmp(kind, "operation_add") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_OP_OPERATION_ADD;
    } else if (strcmp(kind, "operation_rewire") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_OP_OPERATION_REWIRE;
    } else if (strcmp(kind, "operation_remove") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_OP_OPERATION_REMOVE;
    } else if (strcmp(kind, "subgraph_fold") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_OP_SUBGRAPH_FOLD;
    } else if (strcmp(kind, "validate") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_OP_VALIDATE;
    } else {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "unknown graph operation kind '%s'", kind);
    }

    NMO_RETURN_OK();
}

static nmo_status_t nmo_lua_behavior_parse_graph_handle(
    lua_State *state,
    int index,
    nmo_script_edit_handle_t *out_handle)
{
    int table_index = 0;
    bool has_kind = false;
    bool has_object_id = false;
    bool has_alias = false;
    bool has_query = false;
    bool has_owner_id = false;
    bool has_slot_index = false;
    bool has_slot_kind = false;
    nmo_status_t status = NMO_OK;

    if (out_handle == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "graph handle output must be non-null");
    }
    if (!lua_istable(state, index)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "graph handle must be a table");
    }

    memset(out_handle, 0, sizeof(*out_handle));
    table_index = lua_absindex(state, index);

    lua_getfield(state, table_index, "kind");
    if (!lua_isnoneornil(state, -1)) {
        has_kind = true;
        status = nmo_lua_behavior_parse_graph_handle_kind(state, -1, &out_handle->kind);
        lua_pop(state, 1);
        if (status != NMO_OK) {
            return status;
        }
    } else {
        lua_pop(state, 1);
    }

    lua_getfield(state, table_index, "object_id");
    if (!lua_isnoneornil(state, -1)) {
        out_handle->object_id = (nmo_object_id_t)luaL_checkinteger(state, -1);
        has_object_id = true;
    }
    lua_pop(state, 1);

    lua_getfield(state, table_index, "alias");
    if (!lua_isnoneornil(state, -1)) {
        out_handle->alias = luaL_checkstring(state, -1);
        has_alias = true;
    }
    lua_pop(state, 1);

    lua_getfield(state, table_index, "query");
    if (!lua_isnoneornil(state, -1)) {
        out_handle->query = luaL_checkstring(state, -1);
        has_query = true;
    }
    lua_pop(state, 1);

    lua_getfield(state, table_index, "owner_id");
    if (!lua_isnoneornil(state, -1)) {
        out_handle->owner_id = (nmo_object_id_t)luaL_checkinteger(state, -1);
        has_owner_id = true;
    }
    lua_pop(state, 1);

    lua_getfield(state, table_index, "slot_index");
    if (!lua_isnoneornil(state, -1)) {
        out_handle->slot_index = (int32_t)luaL_checkinteger(state, -1);
        has_slot_index = true;
    }
    lua_pop(state, 1);

    lua_getfield(state, table_index, "slot_kind");
    if (!lua_isnoneornil(state, -1)) {
        out_handle->slot_kind = (uint32_t)luaL_checkinteger(state, -1);
        has_slot_kind = true;
    }
    lua_pop(state, 1);

    if (!has_kind) {
        if (has_object_id) {
            out_handle->kind = NMO_SCRIPT_EDIT_HANDLE_OBJECT_ID;
        } else if (has_alias) {
            out_handle->kind = NMO_SCRIPT_EDIT_HANDLE_ALIAS;
        } else if (has_query) {
            out_handle->kind = NMO_SCRIPT_EDIT_HANDLE_QUERY;
        } else if (has_owner_id || has_slot_index || has_slot_kind) {
            out_handle->kind = NMO_SCRIPT_EDIT_HANDLE_SLOT;
        } else {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "graph handle table does not identify a handle kind");
        }
    }

    switch (out_handle->kind) {
    case NMO_SCRIPT_EDIT_HANDLE_OBJECT_ID:
        if (!has_object_id) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "object_id handles require object_id");
        }
        break;
    case NMO_SCRIPT_EDIT_HANDLE_ALIAS:
        if (!has_alias) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "alias handles require alias");
        }
        break;
    case NMO_SCRIPT_EDIT_HANDLE_QUERY:
        if (!has_query) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "query handles require query");
        }
        break;
    case NMO_SCRIPT_EDIT_HANDLE_SLOT:
        if (!has_owner_id || !has_slot_index || !has_slot_kind) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "slot handles require owner_id, slot_index, and slot_kind");
        }
        break;
    default:
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "unknown graph handle kind");
    }

    NMO_RETURN_OK();
}

static nmo_status_t nmo_lua_behavior_parse_graph_operation(
    lua_State *state,
    int index,
    nmo_script_edit_op_t *out_op)
{
    int table_index = 0;
    nmo_status_t status = NMO_OK;

    if (out_op == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "graph operation output must be non-null");
    }
    if (!lua_istable(state, index)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "graph operation must be a table");
    }

    memset(out_op, 0, sizeof(*out_op));
    table_index = lua_absindex(state, index);

    lua_getfield(state, table_index, "kind");
    status = nmo_lua_behavior_parse_graph_op_kind(state, -1, &out_op->kind);
    lua_pop(state, 1);
    if (status != NMO_OK) {
        return status;
    }

    lua_getfield(state, table_index, "primary");
    if (!lua_isnoneornil(state, -1)) {
        status = nmo_lua_behavior_parse_graph_handle(state, -1, &out_op->primary);
        lua_pop(state, 1);
        if (status != NMO_OK) {
            return status;
        }
    } else {
        lua_pop(state, 1);
    }

    lua_getfield(state, table_index, "secondary");
    if (!lua_isnoneornil(state, -1)) {
        status = nmo_lua_behavior_parse_graph_handle(state, -1, &out_op->secondary);
        lua_pop(state, 1);
        if (status != NMO_OK) {
            return status;
        }
    } else {
        lua_pop(state, 1);
    }

    lua_getfield(state, table_index, "label");
    if (!lua_isnoneornil(state, -1)) {
        out_op->label = luaL_checkstring(state, -1);
    }
    lua_pop(state, 1);

    lua_getfield(state, table_index, "guid");
    if (!lua_isnoneornil(state, -1)) {
        status = nmo_lua_behavior_parse_guid_arg(state, -1, &out_op->guid);
        lua_pop(state, 1);
        if (status != NMO_OK) {
            return status;
        }
    } else {
        lua_pop(state, 1);
    }

    lua_getfield(state, table_index, "flags");
    if (!lua_isnoneornil(state, -1)) {
        out_op->flags = (uint32_t)luaL_checkinteger(state, -1);
    }
    lua_pop(state, 1);

    NMO_RETURN_OK();
}

static int nmo_lua_behavior_graph_resolve_handle(lua_State *state)
{
    nmo_script_edit_graph_t *graph = NULL;
    nmo_script_edit_handle_t handle = {0};
    nmo_object_id_t object_id = 0u;
    nmo_status_t status =
        nmo_lua_behavior_build_graph_from_args(state, 1, 2, 4, &graph);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to build behavior graph");
    }

    status = nmo_lua_behavior_parse_graph_handle(state, 3, &handle);
    if (status != NMO_OK) {
        nmo_script_edit_graph_destroy(graph);
        return nmo_lua_raise_last_error(state, status, "Invalid graph handle");
    }

    status = nmo_script_edit_graph_resolve_handle(graph, &handle, &object_id);
    nmo_script_edit_graph_destroy(graph);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to resolve graph handle");
    }

    lua_pushinteger(state, (lua_Integer)object_id);
    return 1;
}

static int nmo_lua_behavior_graph_validate_operation(lua_State *state)
{
    nmo_script_edit_graph_t *graph = NULL;
    nmo_script_edit_op_t op = {0};
    nmo_status_t status =
        nmo_lua_behavior_build_graph_from_args(state, 1, 2, 4, &graph);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to build behavior graph");
    }

    status = nmo_lua_behavior_parse_graph_operation(state, 3, &op);
    if (status != NMO_OK) {
        nmo_script_edit_graph_destroy(graph);
        return nmo_lua_raise_last_error(state, status, "Invalid graph operation");
    }

    status = nmo_script_edit_graph_validate_operation(graph, &op);
    nmo_script_edit_graph_destroy(graph);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state,
                                        status,
                                        "Graph operation validation failed");
    }

    lua_pushboolean(state, 1);
    return 1;
}

void nmo_lua_behavior_push_graph_handle_kinds(lua_State *state)
{
    static const nmo_lua_integer_entry_t entries[] = {
        { "object_id", (lua_Integer)NMO_SCRIPT_EDIT_HANDLE_OBJECT_ID },
        { "alias", (lua_Integer)NMO_SCRIPT_EDIT_HANDLE_ALIAS },
        { "query", (lua_Integer)NMO_SCRIPT_EDIT_HANDLE_QUERY },
        { "slot", (lua_Integer)NMO_SCRIPT_EDIT_HANDLE_SLOT },
    };
    nmo_lua_push_integer_table(state, entries, sizeof(entries) / sizeof(entries[0]));
}

void nmo_lua_behavior_push_graph_op_kinds(lua_State *state)
{
    static const nmo_lua_integer_entry_t entries[] = {
        { "node_add", (lua_Integer)NMO_SCRIPT_EDIT_OP_NODE_ADD },
        { "node_remove", (lua_Integer)NMO_SCRIPT_EDIT_OP_NODE_REMOVE },
        { "io_add", (lua_Integer)NMO_SCRIPT_EDIT_OP_IO_ADD },
        { "io_rename", (lua_Integer)NMO_SCRIPT_EDIT_OP_IO_RENAME },
        { "io_remove", (lua_Integer)NMO_SCRIPT_EDIT_OP_IO_REMOVE },
        { "link_add", (lua_Integer)NMO_SCRIPT_EDIT_OP_LINK_ADD },
        { "link_rewire", (lua_Integer)NMO_SCRIPT_EDIT_OP_LINK_REWIRE },
        { "link_remove", (lua_Integer)NMO_SCRIPT_EDIT_OP_LINK_REMOVE },
        { "param_add", (lua_Integer)NMO_SCRIPT_EDIT_OP_PARAM_ADD },
        { "param_set", (lua_Integer)NMO_SCRIPT_EDIT_OP_PARAM_SET },
        { "param_connect", (lua_Integer)NMO_SCRIPT_EDIT_OP_PARAM_CONNECT },
        { "param_disconnect", (lua_Integer)NMO_SCRIPT_EDIT_OP_PARAM_DISCONNECT },
        { "param_remove", (lua_Integer)NMO_SCRIPT_EDIT_OP_PARAM_REMOVE },
        { "operation_add", (lua_Integer)NMO_SCRIPT_EDIT_OP_OPERATION_ADD },
        { "operation_rewire", (lua_Integer)NMO_SCRIPT_EDIT_OP_OPERATION_REWIRE },
        { "operation_remove", (lua_Integer)NMO_SCRIPT_EDIT_OP_OPERATION_REMOVE },
        { "subgraph_fold", (lua_Integer)NMO_SCRIPT_EDIT_OP_SUBGRAPH_FOLD },
        { "validate", (lua_Integer)NMO_SCRIPT_EDIT_OP_VALIDATE },
    };
    nmo_lua_push_integer_table(state, entries, sizeof(entries) / sizeof(entries[0]));
}

const nmo_lua_function_entry_t *nmo_lua_behavior_graph_functions(
    size_t *out_count)
{
    static const nmo_lua_function_entry_t graph_functions[] = {
        { "build", nmo_lua_behavior_graph },
        { "find_owner", nmo_lua_behavior_graph_find_owner },
        { "incoming_control", nmo_lua_behavior_graph_incoming_control },
        { "outgoing_control", nmo_lua_behavior_graph_outgoing_control },
        { "parameter_sources", nmo_lua_behavior_graph_parameter_sources },
        { "parameter_destinations", nmo_lua_behavior_graph_parameter_destinations },
        { "resolve_handle", nmo_lua_behavior_graph_resolve_handle },
        { "validate_operation", nmo_lua_behavior_graph_validate_operation },
    };
    if (out_count != NULL) {
        *out_count = sizeof(graph_functions) / sizeof(graph_functions[0]);
    }
    return graph_functions;
}
