/* Compile a manifest graph through the same transactions as interactive edits.
 * Each nested graph has its own name scope. Resolve links only after all nodes
 * have been built, so their declaration order does not restrict wiring. */
#include "project_internal.h"
#include "project_manifest_json_internal.h"
#include "core/nmo_guid.h"
#include "document/nmo_document.h"
#include "edit/nmo_script_edit.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/nmo_object_repository.h"

#include <stdlib.h>
#include <string.h>

typedef struct graph_node {
    const char *name;
    nmo_object_id_t id;
} graph_node_t;

typedef struct graph_scope {
    nmo_script_edit_tx_t *tx;
    const nmo_object_repository_t *repo;
    graph_node_t *nodes;
    size_t count;
} graph_scope_t;

static const nmo_behavior_state_t *behavior(const graph_scope_t *scope, nmo_object_id_t id)
{
    return nmo_object_get_state(nmo_object_repository_find_by_id(scope->repo, id));
}

static nmo_status_t declare_ports(graph_scope_t *scope, yyjson_val *graph)
{
    const char *keys[] = {"inputs", "outputs", "parameters"};
    for (int k = 0; k < 3; ++k) {
        yyjson_val *ports = yyjson_obj_get(graph, keys[k]);
        if (!ports) continue;
        if (!yyjson_is_arr(ports)) return NMO_ERR_INVALID_FORMAT;
        size_t i, n;
        yyjson_val *item;
        yyjson_arr_foreach(ports, i, n, item) {
            nmo_object_id_t owner = scope->nodes[0].id, id = 0;
            if (k < 2) {
                const char *name = yyjson_get_str(item);
                if (!name || !name[0]) return NMO_ERR_INVALID_FORMAT;
                if (!scope->tx) continue;
                NMO_RETURN_IF_ERROR(nmo_script_edit_add_io(scope->tx, owner,
                    k ? NMO_SCRIPT_EDIT_IO_OUTPUT : NMO_SCRIPT_EDIT_IO_INPUT, name, &id));
                continue;
            }
            static const char *const allowed[] = {"name", "type", "role", "value", NULL};
            NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(item, "parameter", allowed));
            const char *name = NULL, *role = NULL, *type = NULL, *value = NULL;
            NMO_RETURN_IF_ERROR(manifest_required_string(item, "name", &name));
            NMO_RETURN_IF_ERROR(manifest_required_string(item, "role", &role));
            NMO_RETURN_IF_ERROR(manifest_required_string(item, "type", &type));
            NMO_RETURN_IF_ERROR(manifest_optional_string(item, "value", &value));
            nmo_script_edit_parameter_kind_t kind;
            if (!strcmp(role, "input")) kind = NMO_SCRIPT_EDIT_PARAM_IN;
            else if (!strcmp(role, "output")) kind = NMO_SCRIPT_EDIT_PARAM_OUT;
            else if (!strcmp(role, "local")) kind = NMO_SCRIPT_EDIT_PARAM_LOCAL;
            else return NMO_ERR_INVALID_FORMAT;
            nmo_guid_t guid = nmo_guid_parse(type);
            if (nmo_guid_is_null(guid)) return NMO_ERR_INVALID_FORMAT;
            if (!scope->tx) continue;
            NMO_RETURN_IF_ERROR(nmo_script_edit_add_parameter(scope->tx, owner, kind, guid, name, &id));
            if (value) {
                if (kind == NMO_SCRIPT_EDIT_PARAM_IN)
                    NMO_RETURN_IF_ERROR(nmo_script_edit_ensure_input_parameter_source(scope->tx, id, &id));
                NMO_RETURN_IF_ERROR(nmo_script_edit_set_parameter_value(scope->tx, id, value));
            }
        }
    }
    return NMO_OK;
}

static nmo_object_id_t port(const graph_scope_t *scope, yyjson_val *ref, bool source, bool data)
{
    const char *role = yyjson_get_str(yyjson_arr_get(ref, 2));
    bool local = data && role && !strcmp(role, "local");
    if (yyjson_arr_size(ref) != (local ? 3u : 2u)) return 0;
    const char *name = yyjson_get_str(yyjson_arr_get(ref, 0));
    yyjson_val *index = yyjson_arr_get(ref, 1);
    if (!name || !yyjson_is_uint(index) || yyjson_get_uint(index) > UINT32_MAX) return 0;
    for (size_t i = 0; i < scope->count; ++i) {
        if (strcmp(scope->nodes[i].name, name)) continue;
        if (!scope->tx) return 1; /* The name resolves. The runtime prototype defines port counts. */
        const nmo_behavior_state_t *b = behavior(scope, scope->nodes[i].id);
        if (!b) return 0;
        bool output = i ? source : !source;
        const nmo_array_t *array = local ? &b->local_parameters : data
            ? (output ? &b->out_parameters : &b->in_parameters)
            : (output ? &b->outputs : &b->inputs);
        if (yyjson_get_uint(index) >= array->count) return 0;
        return nmo_behavior_ref_array_get_id(array, (uint32_t)yyjson_get_uint(index));
    }
    return 0;
}

static nmo_status_t build_graph(graph_scope_t *scope, yyjson_val *graph, unsigned depth);

static nmo_status_t add_block(graph_scope_t *scope, yyjson_val *block, unsigned depth)
{
    static const char *const keys[] = {"id", "name", "guid", "graph", "values", NULL};
    NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(block, "block", keys));
    const char *id = NULL, *name = NULL, *guid = NULL;
    NMO_RETURN_IF_ERROR(manifest_required_string(block, "id", &id));
    NMO_RETURN_IF_ERROR(manifest_optional_string(block, "name", &name));
    NMO_RETURN_IF_ERROR(manifest_optional_string(block, "guid", &guid));
    for (size_t i = 0; i < scope->count; ++i)
        if (!strcmp(scope->nodes[i].name, id)) return NMO_ERR_INVALID_FORMAT;
    if (!name) name = id;
    yyjson_val *nested = yyjson_obj_get(block, "graph");
    if (!!guid == !!nested) return NMO_ERR_INVALID_FORMAT;
    nmo_object_id_t owner = scope->nodes[0].id, node = 0;
    if (nested) {
        if (scope->tx)
            NMO_RETURN_IF_ERROR(nmo_script_edit_add_graph(scope->tx, owner, name, &node));
        graph_node_t root = {"$", node};
        graph_scope_t child = {scope->tx, scope->repo, &root, 1};
        NMO_RETURN_IF_ERROR(build_graph(&child, nested, depth + 1));
    } else {
        nmo_guid_t bb = nmo_guid_parse(guid);
        if (nmo_guid_is_null(bb)) return NMO_ERR_INVALID_FORMAT;
        nmo_script_edit_add_node_options_t opts = {.manager_entry = nmo_manager_entry_options_default()};
        opts.manager_entry.policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING;
        if (scope->tx)
            NMO_RETURN_IF_ERROR(nmo_script_edit_add_node_ex(scope->tx, owner, bb, name, &opts, &node));
    }
    scope->nodes[scope->count++] = (graph_node_t){id, node};
    yyjson_val *values = yyjson_obj_get(block, "values");
    if (!values) return NMO_OK;
    const nmo_behavior_state_t *b = scope->tx ? behavior(scope, node) : NULL;
    if (!yyjson_is_arr(values) || (scope->tx && (!b || yyjson_arr_size(values) > b->in_parameters.count)))
        return NMO_ERR_INVALID_FORMAT;
    size_t i, n;
    yyjson_val *val;
    yyjson_arr_foreach(values, i, n, val) {
        if (yyjson_is_null(val)) continue;
        if (!yyjson_is_str(val)) return NMO_ERR_INVALID_FORMAT;
        if (!scope->tx) continue;
        nmo_object_id_t pin = nmo_behavior_ref_array_get_id(&b->in_parameters, i), target;
        NMO_RETURN_IF_ERROR(nmo_script_edit_ensure_input_parameter_source(scope->tx, pin, &target));
        NMO_RETURN_IF_ERROR(nmo_script_edit_set_parameter_value(scope->tx, target, yyjson_get_str(val)));
    }
    return NMO_OK;
}

static nmo_status_t wire(graph_scope_t *scope, yyjson_val *link)
{
    static const char *const keys[] = {"from", "to", "kind", "delay", NULL};
    NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(link, "link", keys));
    const char *kind = NULL;
    NMO_RETURN_IF_ERROR(manifest_optional_string(link, "kind", &kind));
    bool data = kind && !strcmp(kind, "parameter");
    if (kind && !data && strcmp(kind, "control")) return NMO_ERR_INVALID_FORMAT;
    yyjson_val *delay = yyjson_obj_get(link, "delay");
    if (delay && (data || !yyjson_is_uint(delay) || yyjson_get_uint(delay) > UINT32_MAX))
        return NMO_ERR_INVALID_FORMAT;
    nmo_object_id_t from = port(scope, yyjson_obj_get(link, "from"), true, data);
    nmo_object_id_t to = port(scope, yyjson_obj_get(link, "to"), false, data);
    if (!from || !to) return NMO_ERR_NOT_FOUND;
    if (!scope->tx) return NMO_OK;
    if (data) return nmo_script_edit_connect_parameter(scope->tx, from, to);
    nmo_object_id_t id;
    return nmo_script_edit_add_behavior_link(scope->tx, scope->nodes[0].id, from, to,
                                             (uint32_t)yyjson_get_uint(delay), &id);
}

static nmo_status_t build_graph(graph_scope_t *scope, yyjson_val *graph, unsigned depth)
{
    if (depth > 64) return NMO_ERR_LIMIT_EXCEEDED;
    static const char *const keys[] = {"blocks", "links", "inputs", "outputs", "parameters", NULL};
    NMO_RETURN_IF_ERROR(manifest_reject_unknown_fields(graph, "graph", keys));
    yyjson_val *blocks = yyjson_obj_get(graph, "blocks");
    yyjson_val *links = yyjson_obj_get(graph, "links");
    if (!yyjson_is_arr(blocks) || (links && !yyjson_is_arr(links))) return NMO_ERR_INVALID_FORMAT;
    NMO_RETURN_IF_ERROR(declare_ports(scope, graph));
    graph_node_t *nodes = calloc(yyjson_arr_size(blocks) + 1, sizeof(*nodes));
    if (!nodes) return NMO_ERR_NOMEM;
    nodes[0] = scope->nodes[0];
    graph_scope_t local = {scope->tx, scope->repo, nodes, 1};
    nmo_status_t rc = NMO_OK;
    size_t i, n;
    yyjson_val *item;
    yyjson_arr_foreach(blocks, i, n, item) {
        rc = add_block(&local, item, depth);
        if (rc != NMO_OK) break;
    }
    if (rc == NMO_OK) {
        yyjson_arr_foreach(links, i, n, item) {
            rc = wire(&local, item);
            if (rc != NMO_OK) break;
        }
    }
    free(nodes);
    return rc;
}

/* Validate syntax and scoped references when adding a plan step. This is
 * also the path used by previews, before a target document exists. */
nmo_status_t project_script_check_graph(const char *json)
{
    if (!json) return NMO_ERR_INVALID_ARGUMENT;
    yyjson_doc *doc = yyjson_read(json, strlen(json), 0);
    if (!doc) return NMO_ERR_INVALID_FORMAT;
    graph_node_t parent = {"$", 0};
    graph_scope_t scope = {NULL, NULL, &parent, 1};
    nmo_status_t rc = build_graph(&scope, yyjson_doc_get_root(doc), 0);
    yyjson_doc_free(doc);
    return rc;
}

nmo_status_t project_script_build_graph(nmo_document_t *document, nmo_object_id_t root,
                                         const char *json)
{
    if (!json) return NMO_ERR_INVALID_ARGUMENT;
    yyjson_doc *doc = yyjson_read(json, strlen(json), 0);
    if (!doc) return NMO_ERR_INVALID_FORMAT;
    graph_node_t parent = {"$", root};
    graph_scope_t scope = {NULL, nmo_document_get_repository(document), &parent, 1};
    nmo_status_t rc = nmo_script_edit_begin(document, "manifest graph", &scope.tx);
    if (rc == NMO_OK) {
        rc = build_graph(&scope, yyjson_doc_get_root(doc), 0);
        if (rc == NMO_OK)
            rc = nmo_script_edit_validate(scope.tx, NMO_SCRIPT_EDIT_VALIDATE_BEHAVIOR_INDEX |
                                                   NMO_SCRIPT_EDIT_VALIDATE_REFERENCES);
        if (rc == NMO_OK) rc = nmo_script_edit_commit(scope.tx);
        else nmo_script_edit_rollback(scope.tx);
    }
    yyjson_doc_free(doc);
    return rc;
}
