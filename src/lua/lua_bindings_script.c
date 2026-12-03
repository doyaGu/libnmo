/**
 * @file lua_bindings_script.c
 * @brief The nmo.script module: the script model and index as Lua tables
 */

#include "lua_bindings_internal.h"

#include "behavior/nmo_script_index.h"
#include "behavior/nmo_script_model.h"
#include "core/nmo_guid.h"
#include "extension/nmo_behavior_registry.h"
#include "format/nmo_chunk.h"
#include "object/builtin/nmo_attributemanager_schemas.h"
#include "object/nmo_manager_guids.h"
#include "object/builtin/nmo_behaviorio_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_class_ids.h"
#include "lua/nmo_lua_script.h"
#include "type/nmo_type_system.h"
#include "type/nmo_reflection.h"
#include "type/nmo_type_query.h"

#include <stdlib.h>
#include <string.h>

#include "lauxlib.h"

static void nmo_lua_script_push_catalog(lua_State *state, nmo_context_t *ctx);
static int nmo_lua_script_paths(lua_State *L);
static int nmo_lua_script_objects_named(lua_State *L);
static int nmo_lua_script_attribute_types(lua_State *L);
static int nmo_lua_script_stored(lua_State *L);
static int nmo_lua_script_attributes(lua_State *L);
static int nmo_lua_script_layouts(lua_State *L);

/* lua_script_model.lua, the classes of the tables */
static const char script_classes_source[] = {
#include "lua_script_model.lua.inc"
};

static const char script_classes_key[] = "nmo.script.classes";

/* Push the class table, loading lua_script_model.lua the first time. */
static void script_push_classes(lua_State *L)
{
    if (lua_getfield(L, LUA_REGISTRYINDEX, script_classes_key) == LUA_TTABLE) {
        return;
    }
    lua_pop(L, 1);
    if (luaL_loadbuffer(L, script_classes_source, sizeof(script_classes_source) - 1,
                        "=nmo.script") != LUA_OK) {
        lua_error(L);
    }
    lua_call(L, 0, 1);
    lua_pushvalue(L, -1);
    lua_setfield(L, LUA_REGISTRYINDEX, script_classes_key);
}

/* ============================================================================
 * Building the tables
 * ============================================================================ */

typedef struct script_push {
    lua_State *L;
    const nmo_script_model_t *model;
    const nmo_script_index_t *index;
    nmo_object_repository_t *repo;
    const nmo_type_registry_t *registry;
    int classes; /* absolute stack indexes */
    int by_id;
    int objects;
    int model_table;
} script_push_t;

/* Push a new table of class `class_name`. */
/* A new item of class `class_name`, its `model` the model it is of (which
   tells an item of one file from another's) */
static void script_new(const script_push_t *sp, const char *class_name, int narr, int nrec)
{
    lua_createtable(sp->L, narr, nrec + 1);
    lua_getfield(sp->L, sp->classes, class_name);
    lua_setmetatable(sp->L, -2);
    if (sp->model_table != 0) {
        lua_pushvalue(sp->L, sp->model_table);
        lua_setfield(sp->L, -2, "model");
    }
}

static void script_set_string(lua_State *L, const char *field, const char *value)
{
    if (value != NULL) {
        lua_pushstring(L, value);
        lua_setfield(L, -2, field);
    }
}

static void script_set_integer(lua_State *L, const char *field, lua_Integer value)
{
    lua_pushinteger(L, value);
    lua_setfield(L, -2, field);
}

static void script_set_boolean(lua_State *L, const char *field, bool value)
{
    lua_pushboolean(L, value ? 1 : 0);
    lua_setfield(L, -2, field);
}

static void script_set_guid(lua_State *L, const char *field, nmo_guid_t guid)
{
    char text[NMO_GUID_STRING_SIZE];
    if (!nmo_guid_is_null(guid) && nmo_guid_format(guid, text, sizeof(text)) > 0) {
        script_set_string(L, field, text);
    }
}

static void script_set_label(const script_push_t *sp, nmo_object_id_t id)
{
    size_t length = nmo_script_model_label(sp->model, id, NULL, 0u);
    char *label = (char *)malloc(length + 1u);
    if (label == NULL) {
        return;
    }
    (void)nmo_script_model_label(sp->model, id, label, length + 1u);
    script_set_string(sp->L, "label", label);
    free(label);
}


/* Set field `field` of the table on top to a new empty list. */
static void script_set_list(lua_State *L, const char *field)
{
    lua_newtable(L);
    lua_setfield(L, -2, field);
}

/* Append the value on top to list `field` of the table at `table_index`, popping it. */
static void script_append(lua_State *L, int table_index, const char *field)
{
    table_index = lua_absindex(L, table_index);
    lua_getfield(L, table_index, field);
    lua_pushvalue(L, -2);
    lua_rawseti(L, -2, (lua_Integer)lua_rawlen(L, -2) + 1);
    lua_pop(L, 2);
}

/* Push the item of id `id` built so far, or nil. */
static void script_push_item(const script_push_t *sp, nmo_object_id_t id)
{
    if (id == 0) {
        lua_pushnil(sp->L);
        return;
    }
    lua_rawgeti(sp->L, sp->by_id, (lua_Integer)id);
}

static void script_set_item(const script_push_t *sp, const char *field, nmo_object_id_t id)
{
    script_push_item(sp, id);
    lua_setfield(sp->L, -2, field);
}

/* Push the table of object `id`: the node, parameter, ... table of an object the model
 * holds, an object table ({id, name, class}) for any other, or nil for 0. */
static void script_push_object(const script_push_t *sp, nmo_object_id_t id)
{
    lua_State *L = sp->L;
    if (id == 0) {
        lua_pushnil(L);
        return;
    }
    if (lua_rawgeti(L, sp->by_id, (lua_Integer)id) != LUA_TNIL) {
        return;
    }
    lua_pop(L, 1);
    if (lua_rawgeti(L, sp->objects, (lua_Integer)id) != LUA_TNIL) {
        return;
    }
    lua_pop(L, 1);
    nmo_object_t *object = nmo_object_repository_find_by_id(sp->repo, id);
    const char *name = object != NULL ? nmo_object_get_name(object) : NULL;
    const char *class_name = object != NULL
        ? nmo_type_query_class_name_from_id(sp->registry, nmo_object_get_class_id(object))
        : NULL;
    script_new(sp, "Object", 0, 8);
    lua_pushvalue(L, -1);
    lua_rawseti(L, sp->objects, (lua_Integer)id);
    script_set_integer(L, "id", (lua_Integer)id);
    script_set_string(L, "name", name != NULL ? name : "");
    script_set_string(L, "class", class_name);
    script_set_boolean(L, "missing", object == NULL);
    if (object == NULL) {
        return;
    }
    /* classes: the set of the names of its class and the classes it derives from */
    nmo_class_id_t class_id = nmo_object_get_class_id(object);
    script_set_integer(L, "class_id", (lua_Integer)class_id);
    lua_newtable(L);
    for (int depth = 0; class_id != 0 && depth < 32; depth++) {
        const char *ancestor = nmo_type_query_class_name_from_id(sp->registry, class_id);
        if (ancestor != NULL) {
            lua_pushboolean(L, 1);
            lua_setfield(L, -2, ancestor);
        }
        nmo_class_id_t parent = nmo_type_query_class_get_parent(sp->registry, class_id);
        class_id = parent != class_id ? parent : 0;
    }
    lua_setfield(L, -2, "classes");
    /* a group: its members */
    if (nmo_object_get_class_id(object) == NMO_CID_GROUP) {
        const nmo_group_state_t *group = (const nmo_group_state_t *)nmo_object_get_state(object);
        size_t count = group != NULL ? group->object_ids.count : 0;
        lua_createtable(L, (int)count, 0);
        for (size_t i = 0; i < count; i++) {
            const nmo_ref_t *ref = (const nmo_ref_t *)nmo_array_get(&group->object_ids, i);
            nmo_object_id_t member = ref != NULL ? nmo_ref_runtime_id(ref) : 0;
            if (member != 0) {
                script_push_object(sp, member);
                lua_rawseti(L, -2, (lua_Integer)lua_rawlen(L, -2) + 1);
            }
        }
        lua_setfield(L, -2, "members");
    }
}

static void script_set_object(const script_push_t *sp, const char *field, nmo_object_id_t id)
{
    script_push_object(sp, id);
    lua_setfield(sp->L, -2, field);
}

/* Set `text` and `data` of the parameter table on top to the value it holds,
 * and `bytes` to its saved buffer (a value Model:edit() copies as it is). */
static void script_set_value(const script_push_t *sp, nmo_object_id_t param_id)
{
    lua_State *L = sp->L;
    nmo_object_t *object = sp->repo != NULL ? nmo_object_repository_find_by_id(sp->repo, param_id)
                                            : NULL;
    const nmo_parameter_state_t *state = object != NULL ? nmo_parameter_get_state(object) : NULL;
    if (state != NULL && state->mode == CKPARAM_MODE_BUFFER &&
        state->buffer_data.element_size == 1u && state->buffer_data.count > 0u &&
        state->buffer_data.data != NULL) {
        lua_pushlstring(L, (const char *)state->buffer_data.data, state->buffer_data.count);
        lua_setfield(L, -2, "bytes");
    }
    char *text = NULL;
    if (nmo_script_model_param_value_dup(sp->model, param_id, &text) == NMO_OK) {
        script_set_string(L, "text", text);
    }
    free(text);
    text = NULL;
    nmo_script_datum_t datum;
    if (nmo_script_model_param_datum_dup(sp->model, param_id, &datum, &text) != NMO_OK) {
        return;
    }
    switch (datum.kind) {
    case NMO_SCRIPT_DATUM_BOOLEAN:
        lua_pushboolean(L, datum.boolean ? 1 : 0);
        break;
    case NMO_SCRIPT_DATUM_INTEGER:
        lua_pushinteger(L, (lua_Integer)datum.integer);
        break;
    case NMO_SCRIPT_DATUM_FLOAT:
        lua_pushnumber(L, (lua_Number)datum.number);
        break;
    case NMO_SCRIPT_DATUM_STRING:
    case NMO_SCRIPT_DATUM_MESSAGE:
        lua_pushstring(L, datum.text);
        break;
    case NMO_SCRIPT_DATUM_OBJECT:
        script_push_object(sp, datum.object_id);
        break;
    case NMO_SCRIPT_DATUM_FLOATS:
        lua_createtable(L, (int)datum.float_count, 0);
        for (uint32_t i = 0; i < datum.float_count; i++) {
            lua_pushnumber(L, (lua_Number)datum.floats[i]);
            lua_rawseti(L, -2, (lua_Integer)i + 1);
        }
        break;
    default:
        free(text);
        return;
    }
    lua_setfield(L, -2, "data");
    free(text);
}

static const char *script_value_kind_name(nmo_script_value_kind_t kind)
{
    switch (kind) {
    case NMO_SCRIPT_VALUE_SAVED:    return "saved";
    case NMO_SCRIPT_VALUE_COMPUTED: return "computed";
    case NMO_SCRIPT_VALUE_WRITTEN:  return "written";
    default:                        return "none";
    }
}

static void script_push_param(const script_push_t *sp, nmo_object_id_t id);

/* Set `origin` and `origin_kind` of the parameter table on top. */
static void script_set_origin(const script_push_t *sp, nmo_object_id_t param_id)
{
    nmo_object_id_t holder = 0;
    nmo_script_value_kind_t kind = nmo_script_model_value_source(sp->model, param_id, &holder);
    script_set_string(sp->L, "origin_kind", script_value_kind_name(kind));
    script_push_param(sp, holder);
    lua_setfield(sp->L, -2, "origin");
}

/* Push the parameter table of id `id`; a parameter the model does not hold
 * (an external source) gets one the first time. */
static void script_push_param(const script_push_t *sp, nmo_object_id_t id)
{
    lua_State *L = sp->L;
    script_push_item(sp, id);
    if (id == 0 || !lua_isnil(L, -1)) {
        return;
    }
    lua_pop(L, 1);
    nmo_object_t *object = nmo_object_repository_find_by_id(sp->repo, id);
    const char *name = object != NULL ? nmo_object_get_name(object) : NULL;
    script_new(sp, "Param", 0, 10);
    lua_pushvalue(L, -1);
    lua_rawseti(L, sp->by_id, (lua_Integer)id);
    script_set_integer(L, "id", (lua_Integer)id);
    script_set_string(L, "name", name != NULL ? name : "");
    script_set_string(L, "role", "external");
    script_set_boolean(L, "external", true);
    script_set_list(L, "in_edges");
    script_set_list(L, "out_edges");
    script_set_value(sp, id);
    script_set_origin(sp, id);
}

/* Append the item of id `id` to list `field` of the table on top. */
static void script_append_item(const script_push_t *sp, const char *field, nmo_object_id_t id)
{
    script_push_item(sp, id);
    if (lua_isnil(sp->L, -1)) {
        lua_pop(sp->L, 1);
        return;
    }
    script_append(sp->L, -2, field);
}

/* Store the table on top under its id and in model list `list`, keeping it on top. */
static void script_register(const script_push_t *sp, nmo_object_id_t id, const char *list)
{
    lua_State *L = sp->L;
    if (id != 0) {
        lua_pushvalue(L, -1);
        lua_rawseti(L, sp->by_id, (lua_Integer)id);
    }
    lua_pushvalue(L, -1);
    script_append(L, sp->model_table, list);
}

static void script_build_nodes(const script_push_t *sp)
{
    lua_State *L = sp->L;
    size_t count = 0;
    const nmo_script_node_t *nodes = nmo_script_model_nodes(sp->model, &count);
    for (size_t i = 0; i < count; i++) {
        const nmo_script_node_t *node = &nodes[i];
        script_new(sp, "Node", 0, 32);
        script_set_integer(L, "id", (lua_Integer)node->id);
        script_set_string(L, "kind", nmo_script_node_kind_name(node->kind));
        script_set_string(L, "name", node->name);
        script_set_label(sp, node->id);
        script_set_integer(L, "depth", (lua_Integer)node->depth);
        script_set_integer(L, "flags", (lua_Integer)node->flags);
        script_set_integer(L, "priority", (lua_Integer)node->priority);
        script_set_integer(L, "class_id", (lua_Integer)node->compatible_class_id);
        script_set_integer(L, "version", (lua_Integer)node->block_version);
        script_set_string(L, "proto", node->prototype_name);
        script_set_guid(L, "proto_guid", node->prototype_guid);
        script_set_string(L, "op", node->operation_name);
        script_set_guid(L, "op_guid", node->operation_guid);
        static const char *const lists[] = {"children", "inputs", "outputs", "pins", "pouts",
                                            "locals", "settings", "operations", "links",
                                            "edges", "uses"};
        for (size_t l = 0; l < sizeof(lists) / sizeof(lists[0]); l++) {
            script_set_list(L, lists[l]);
        }
        script_register(sp, node->id, "nodes");
        lua_pop(L, 1);
    }
}

static void script_build_ios(const script_push_t *sp)
{
    lua_State *L = sp->L;
    size_t count = 0;
    const nmo_script_io_t *ios = nmo_script_model_ios(sp->model, &count);
    for (size_t i = 0; i < count; i++) {
        script_new(sp, "Io", 0, 8);
        script_set_integer(L, "id", (lua_Integer)ios[i].id);
        script_set_string(L, "name", ios[i].name);
        script_set_integer(L, "index", (lua_Integer)ios[i].index + 1);
        script_set_boolean(L, "is_output", ios[i].is_output);
        /* active when saved: a script's input that starts it */
        nmo_object_t *io_object =
            sp->repo != NULL ? nmo_object_repository_find_by_id(sp->repo, ios[i].id) : NULL;
        const nmo_behaviorio_state_t *io_state =
            io_object != NULL && nmo_object_get_class_id(io_object) == NMO_CID_BEHAVIORIO
                ? (const nmo_behaviorio_state_t *)nmo_object_get_state(io_object)
                : NULL;
        script_set_boolean(L, "active",
                           io_state != NULL && (io_state->old_flags & NMO_BEHAVIORIO_OLD_ACTIVE) != 0u);
        script_set_list(L, "links");
        script_set_list(L, "incoming");
        script_register(sp, ios[i].id, "ios");
        lua_pop(L, 1);
    }
}

static void script_build_params(const script_push_t *sp)
{
    lua_State *L = sp->L;
    size_t count = 0;
    const nmo_script_param_t *params = nmo_script_model_params(sp->model, &count);
    for (size_t i = 0; i < count; i++) {
        const nmo_script_param_t *param = &params[i];
        if (nmo_script_model_find_param(sp->model, param->id) != param) {
            continue; /* a second holder of the parameter */
        }
        script_new(sp, "Param", 0, 20);
        script_set_integer(L, "id", (lua_Integer)param->id);
        script_set_string(L, "name", param->name);
        script_set_string(L, "role", nmo_script_param_role_name(param->role));
        script_set_integer(L, "index", (lua_Integer)param->index + 1);
        script_set_string(L, "type", param->type_name);
        script_set_guid(L, "type_guid", param->type_guid);
        script_set_boolean(L, "setting", param->is_setting);
        script_set_boolean(L, "shared", param->is_shared);
        script_set_boolean(L, "disabled", param->is_disabled);
        script_set_boolean(L, "external", false);
        script_set_list(L, "in_edges");
        script_set_list(L, "out_edges");
        script_set_value(sp, param->id);
        script_register(sp, param->id, "params");
        lua_pop(L, 1);
    }
}

static void script_build_operations(const script_push_t *sp)
{
    lua_State *L = sp->L;
    size_t count = 0;
    const nmo_script_operation_t *ops = nmo_script_model_operations(sp->model, &count);
    for (size_t i = 0; i < count; i++) {
        script_new(sp, "Operation", 0, 10);
        script_set_integer(L, "id", (lua_Integer)ops[i].id);
        script_set_string(L, "name", ops[i].operation_name);
        script_set_label(sp, ops[i].id);
        script_set_guid(L, "guid", ops[i].operation_guid);
        script_set_list(L, "params");
        script_register(sp, ops[i].id, "operations");
        lua_pop(L, 1);
    }
}

static void script_build_links(const script_push_t *sp)
{
    lua_State *L = sp->L;
    size_t count = 0;
    const nmo_script_link_t *links = nmo_script_model_links(sp->model, &count);
    for (size_t i = 0; i < count; i++) {
        const nmo_script_link_t *link = &links[i];
        script_new(sp, "Link", 0, 8);
        script_set_integer(L, "id", (lua_Integer)link->id);
        script_set_item(sp, "graph", link->graph_id);
        script_set_item(sp, "source", link->source_io_id);
        script_set_item(sp, "target", link->target_io_id);
        script_set_integer(L, "delay", (lua_Integer)link->activation_delay);
        script_set_integer(L, "initial_delay", (lua_Integer)link->initial_activation_delay);
        script_register(sp, link->id, "links");
        /* the target IO lists it as incoming */
        script_push_item(sp, link->target_io_id);
        if (!lua_isnil(L, -1)) {
            lua_pushvalue(L, -2);
            script_append(L, -2, "incoming");
        }
        lua_pop(L, 2);
    }
}

static void script_wire_nodes(const script_push_t *sp)
{
    lua_State *L = sp->L;
    size_t count = 0;
    const nmo_script_node_t *nodes = nmo_script_model_nodes(sp->model, &count);
    const nmo_object_id_t *children = nmo_script_model_children(sp->model, NULL);
    const nmo_script_io_t *ios = nmo_script_model_ios(sp->model, NULL);
    const nmo_script_param_t *params = nmo_script_model_params(sp->model, NULL);
    const nmo_script_operation_t *ops = nmo_script_model_operations(sp->model, NULL);
    const nmo_script_link_t *links = nmo_script_model_links(sp->model, NULL);
    for (size_t i = 0; i < count; i++) {
        const nmo_script_node_t *node = &nodes[i];
        script_push_item(sp, node->id);
        script_set_item(sp, "parent", node->parent_id);
        const nmo_script_node_t *root = node;
        while (root->parent_id != 0 &&
               nmo_script_model_find_node(sp->model, root->parent_id) != NULL) {
            root = nmo_script_model_find_node(sp->model, root->parent_id);
        }
        script_set_item(sp, "root", root->id);
        script_set_object(sp, "owner", node->owner_object_id);
        for (size_t c = 0; c < node->child_count; c++) {
            script_append_item(sp, "children", children[node->first_child + c]);
        }
        for (size_t k = 0; k < node->input_count + node->output_count; k++) {
            const nmo_script_io_t *io = &ios[node->first_io + k];
            script_append_item(sp, io->is_output ? "outputs" : "inputs", io->id);
        }
        for (size_t p = 0; p < node->param_count; p++) {
            const nmo_script_param_t *param = &params[node->first_param + p];
            switch (param->role) {
            case NMO_SCRIPT_PARAM_TARGET:
                script_set_item(sp, "target", param->id);
                break;
            case NMO_SCRIPT_PARAM_INPUT:
                script_append_item(sp, "pins", param->id);
                break;
            case NMO_SCRIPT_PARAM_OUTPUT:
                script_append_item(sp, "pouts", param->id);
                break;
            case NMO_SCRIPT_PARAM_LOCAL:
                script_append_item(sp, param->is_setting ? "settings" : "locals", param->id);
                break;
            default:
                break;
            }
        }
        for (size_t o = 0; o < node->operation_count; o++) {
            script_append_item(sp, "operations", ops[node->first_operation + o].id);
        }
        for (size_t l = 0; l < node->link_count; l++) {
            script_append_item(sp, "links", links[node->first_link + l].id);
        }
        lua_pop(L, 1);
    }
}

static void script_wire_ios(const script_push_t *sp)
{
    lua_State *L = sp->L;
    size_t count = 0;
    const nmo_script_io_t *ios = nmo_script_model_ios(sp->model, &count);
    for (size_t i = 0; i < count; i++) {
        script_push_item(sp, ios[i].id);
        script_set_item(sp, "node", ios[i].node_id);
        size_t link_count = 0;
        const nmo_script_link_t *const *links =
            nmo_script_model_links_from_io(sp->model, ios[i].id, &link_count);
        for (size_t l = 0; l < link_count; l++) {
            script_append_item(sp, "links", links[l]->id);
        }
        lua_pop(L, 1);
    }
}

static void script_wire_params(const script_push_t *sp)
{
    lua_State *L = sp->L;
    size_t count = 0;
    const nmo_script_param_t *params = nmo_script_model_params(sp->model, &count);
    for (size_t i = 0; i < count; i++) {
        const nmo_script_param_t *param = &params[i];
        if (nmo_script_model_find_param(sp->model, param->id) != param) {
            continue;
        }
        script_push_item(sp, param->id);
        script_set_item(sp, "owner", param->owner_id);
        script_push_param(sp, param->source_id);
        lua_setfield(L, -2, "source");
        script_set_origin(sp, param->id);
        lua_pop(L, 1);
    }
}

static void script_wire_operations(const script_push_t *sp)
{
    lua_State *L = sp->L;
    size_t count = 0;
    const nmo_script_operation_t *ops = nmo_script_model_operations(sp->model, &count);
    const nmo_script_param_t *params = nmo_script_model_params(sp->model, NULL);
    for (size_t i = 0; i < count; i++) {
        const nmo_script_operation_t *op = &ops[i];
        script_push_item(sp, op->id);
        script_set_item(sp, "graph", op->graph_id);
        script_push_param(sp, op->input1_id);
        lua_setfield(L, -2, "in1");
        script_push_param(sp, op->input2_id);
        lua_setfield(L, -2, "in2");
        script_push_param(sp, op->output_id);
        lua_setfield(L, -2, "out");
        for (size_t p = 0; p < op->param_count; p++) {
            script_append_item(sp, "params", params[op->first_param + p].id);
        }
        lua_pop(L, 1);
    }
}

static void script_build_edges(const script_push_t *sp)
{
    lua_State *L = sp->L;
    size_t count = 0;
    const nmo_script_data_edge_t *edges = nmo_script_model_data_edges(sp->model, &count);
    for (size_t i = 0; i < count; i++) {
        const nmo_script_data_edge_t *edge = &edges[i];
        script_new(sp, "Edge", 0, 10);
        script_set_item(sp, "graph", edge->graph_id);
        script_set_string(L, "kind", edge->kind == NMO_SCRIPT_DATA_WRITE ? "write" : "read");
        script_push_param(sp, edge->source_id);
        lua_setfield(L, -2, "source");
        script_push_param(sp, edge->target_id);
        lua_setfield(L, -2, "target");
        script_set_item(sp, "source_owner", edge->source_owner_id);
        script_set_item(sp, "target_owner", edge->target_owner_id);
        script_set_string(L, "source_reach", nmo_script_reach_name(edge->source_reach));
        script_set_string(L, "target_reach", nmo_script_reach_name(edge->target_reach));
        script_set_string(L, "type", nmo_field_type_name(sp->registry, edge->type_guid));
        script_set_boolean(L, "shared", edge->is_shared);
        script_register(sp, 0, "edges");
        script_push_item(sp, edge->graph_id);
        if (!lua_isnil(L, -1)) {
            lua_pushvalue(L, -2);
            script_append(L, -2, "edges");
        }
        lua_pop(L, 1);
        script_push_param(sp, edge->source_id);
        if (!lua_isnil(L, -1)) {
            lua_pushvalue(L, -2);
            script_append(L, -2, "out_edges");
        }
        lua_pop(L, 1);
        script_push_param(sp, edge->target_id);
        if (!lua_isnil(L, -1)) {
            lua_pushvalue(L, -2);
            script_append(L, -2, "in_edges");
        }
        lua_pop(L, 2);
    }
}

static void script_build_uses(const script_push_t *sp)
{
    lua_State *L = sp->L;
    size_t count = 0;
    const nmo_script_use_t *uses = nmo_script_index_uses(sp->index, &count);
    for (size_t i = 0; i < count; i++) {
        const nmo_script_use_t *use = &uses[i];
        script_new(sp, "Use", 0, 16);
        lua_pushvalue(L, sp->model_table);
        lua_setfield(L, -2, "model");
        script_set_string(L, "kind", nmo_script_use_kind_name(use->kind));
        script_set_item(sp, "node", use->node_id);
        script_set_item(sp, "graph", use->graph_id);
        script_set_item(sp, "root", use->root_id);
        script_set_item(sp, "key_param", use->key_param_id);
        script_set_string(L, "key_value", script_value_kind_name(use->key_value));
        script_set_string(L, "message", use->message);
        script_set_object(sp, "object", use->object_id);
        script_set_string(L, "object_name", use->object_name);
        if (use->column >= 0) {
            script_set_integer(L, "column", (lua_Integer)use->column);
        }
        script_set_string(L, "column_name", use->column_name);
        if (use->route != NMO_SCRIPT_ROUTE_NONE) {
            script_set_string(L, "route", nmo_script_route_name(use->route));
            /* the object it sends to, or receives the messages of */
            script_set_object(sp, use->kind == NMO_SCRIPT_USE_MESSAGE_SEND ? "dest" : "listener",
                              use->route_object_id);
            script_set_string(L, "route_name", use->route_object_name);
        }
        if (use->route_class_id != 0) {
            script_set_string(L, "broadcast_class",
                              nmo_type_query_class_name_from_id(sp->registry,
                                                                use->route_class_id));
        }
        script_register(sp, 0, "uses");
        script_push_item(sp, use->node_id);
        if (!lua_isnil(L, -1)) {
            lua_pushvalue(L, -2);
            script_append(L, -2, "uses");
        }
        lua_pop(L, 2);
    }
}

/* lua_CFunction: build the model table of the script_push_t light userdata at 1. */
static int script_build(lua_State *L)
{
    script_push_t *sp = (script_push_t *)lua_touserdata(L, 1);
    sp->L = L;
    lua_settop(L, 0);
    script_push_classes(L);
    sp->classes = lua_gettop(L);
    lua_newtable(L);
    sp->by_id = lua_gettop(L);
    lua_newtable(L);
    sp->objects = lua_gettop(L);

    script_new(sp, "Model", 0, 16);
    sp->model_table = lua_gettop(L);
    static const char *const lists[] = {"nodes", "roots", "ios", "params", "operations",
                                        "links", "edges", "uses"};
    for (size_t l = 0; l < sizeof(lists) / sizeof(lists[0]); l++) {
        script_set_list(L, lists[l]);
    }
    lua_pushvalue(L, sp->by_id);
    lua_setfield(L, sp->model_table, "by_id");
    lua_pushvalue(L, sp->objects);
    lua_setfield(L, sp->model_table, "objects");

    script_build_nodes(sp);
    script_build_ios(sp);
    script_build_params(sp);
    script_build_operations(sp);
    script_build_links(sp);
    script_wire_nodes(sp);
    script_wire_ios(sp);
    script_wire_params(sp);
    script_wire_operations(sp);
    script_build_edges(sp);
    script_build_uses(sp);

    size_t root_count = 0;
    const nmo_object_id_t *roots = nmo_script_model_roots(sp->model, &root_count);
    for (size_t i = 0; i < root_count; i++) {
        script_push_item(sp, roots[i]);
        script_append(L, sp->model_table, "roots");
    }
    lua_pushvalue(L, sp->model_table);
    return 1;
}

nmo_status_t nmo_lua_push_script_model(lua_State *state, nmo_document_t *document)
{
    if (state == NULL || document == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Lua state and document must be non-null");
    }
    script_push_t sp;
    memset(&sp, 0, sizeof(sp));
    sp.repo = nmo_document_internal_repository(document);
    sp.registry = nmo_document_internal_type_registry(document);
    nmo_script_model_t *model = NULL;
    nmo_script_index_t *index = NULL;
    nmo_status_t status = nmo_script_model_build(document, NULL, &model);
    if (status == NMO_OK) {
        status = nmo_script_index_build(document, model, &index);
    }
    if (status != NMO_OK) {
        nmo_script_model_destroy(model);
        NMO_RETURN_ERROR(status, NMO_SEVERITY_ERROR, "Failed to build the script model");
    }
    sp.model = model;
    sp.index = index;

    lua_pushcfunction(state, script_build);
    lua_pushlightuserdata(state, &sp);
    int rc = lua_pcall(state, 1, 1, 0);
    nmo_script_index_destroy(index);
    nmo_script_model_destroy(model);
    if (rc != LUA_OK) {
        const char *message = lua_tostring(state, -1);
        NMO_SET_LAST_ERROR(NMO_ERR_VALIDATION_FAILED, NMO_SEVERITY_ERROR,
                           "Failed to build the script model tables: %s",
                           message != NULL ? message : "unknown error");
        lua_pop(state, 1);
        return NMO_ERR_VALIDATION_FAILED;
    }
    /* m.catalog: blocks, operations and types by name, for edits */
    nmo_lua_script_push_catalog(state, nmo_document_get_context(document));
    lua_setfield(state, -2, "catalog");
    /* m.file_key: the same for every model of one document (a file before
       and after an edit's passes), another for another file's */
    lua_pushlightuserdata(state, document);
    lua_setfield(state, -2, "file_key");
    NMO_RETURN_OK();
}

/* ============================================================================
 * Module
 * ============================================================================ */

nmo_status_t nmo_lua_push_script_model_file(lua_State *state, nmo_document_t *document,
                                             nmo_lua_handle_scope_t *scope)
{
    if (scope == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "the model's file needs the scope it is valid in");
    }
    NMO_RETURN_IF_ERROR(nmo_lua_push_script_model(state, document));
    nmo_status_t status = nmo_lua_push_borrowed_handle(
        state, &NMO_LUA_DOCUMENT_HANDLE_DESCRIPTOR, document, scope, NULL);
    if (status != NMO_OK) {
        lua_pop(state, 1);
        return status;
    }
    lua_setfield(state, -2, "file");
    NMO_RETURN_OK();
}

static int nmo_lua_script_model(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_status_t status = nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }
    status = nmo_lua_push_script_model(state, document);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to build the script model");
    }
    /* m.file: the document, for the readers below (e:copy() from another file) */
    lua_pushvalue(state, 1);
    lua_setfield(state, -2, "file");
    return 1;
}

static int nmo_lua_open_script_module(lua_State *state)
{
    static const nmo_lua_function_entry_t functions[] = {
        { "model", nmo_lua_script_model },
        { "paths", nmo_lua_script_paths },
        { "objects_named", nmo_lua_script_objects_named },
        { "attribute_types", nmo_lua_script_attribute_types },
        { "stored", nmo_lua_script_stored },
        { "attributes", nmo_lua_script_attributes },
        { "layouts", nmo_lua_script_layouts },
    };
    const size_t function_count = sizeof(functions) / sizeof(functions[0]);

    lua_createtable(state, 0, (int)function_count + 9);
    nmo_lua_set_functions(state, functions, function_count);

    /* the classes, for scripts adding methods */
    script_push_classes(state);
    lua_pushnil(state);
    while (lua_next(state, -2) != 0) {
        lua_pushvalue(state, -2);
        lua_insert(state, -2);
        lua_settable(state, -5);
    }
    lua_pop(state, 1);
    return 1;
}

nmo_status_t nmo_lua_register_script_bindings(nmo_lua_runtime_t *runtime)
{
    const nmo_lua_module_t module = {
        .name = "nmo.script",
        .open_fn = nmo_lua_open_script_module
    };

    return nmo_lua_runtime_register_module(runtime, &module);
}

/* ============================================================================
 * Catalog: building blocks, operations and parameter types by name
 * ============================================================================ */

static const char script_catalog_meta[] = "nmo.script.catalog";

typedef struct script_catalog {
    nmo_context_t *ctx; /* retained */
} script_catalog_t;

static script_catalog_t *script_check_catalog(lua_State *L)
{
    script_catalog_t *catalog =
        (script_catalog_t *)luaL_checkudata(L, 1, script_catalog_meta);
    if (catalog->ctx == NULL) {
        luaL_error(L, "the catalog is closed");
    }
    return catalog;
}

static int script_catalog_gc(lua_State *L)
{
    script_catalog_t *catalog =
        (script_catalog_t *)luaL_checkudata(L, 1, script_catalog_meta);
    if (catalog->ctx != NULL) {
        nmo_context_release(catalog->ctx);
        catalog->ctx = NULL;
    }
    return 0;
}

static void script_push_guid_text(lua_State *L, nmo_guid_t guid)
{
    char text[NMO_GUID_STRING_SIZE];
    nmo_guid_format(guid, text, sizeof(text));
    lua_pushstring(L, text);
}

static void script_push_param_descs(lua_State *L,
                                    const nmo_type_registry_t *types,
                                    const nmo_behavior_param_desc_t *descs,
                                    uint32_t count)
{
    lua_createtable(L, (int)count, 0);
    for (uint32_t i = 0; i < count; i++) {
        lua_createtable(L, 0, 4);
        nmo_lua_set_string_field(
            L, "name", descs[i].name != NULL ? descs[i].name : "");
        script_push_guid_text(L, descs[i].type_guid);
        lua_setfield(L, -2, "type_guid");
        const char *type_name =
            nmo_type_registry_guid_to_name(types, descs[i].type_guid);
        nmo_lua_set_string_field(L, "type", type_name != NULL ? type_name : "?");
        if (descs[i].default_value != NULL) {
            nmo_lua_set_string_field(L, "default", descs[i].default_value);
        }
        lua_rawseti(L, -2, (lua_Integer)i + 1);
    }
}

static void script_push_names(lua_State *L, const char *const *names, uint32_t count)
{
    lua_createtable(L, (int)count, 0);
    for (uint32_t i = 0; i < count; i++) {
        lua_pushstring(L, names[i] != NULL ? names[i] : "");
        lua_rawseti(L, -2, (lua_Integer)i + 1);
    }
}

static void script_push_proto(lua_State *L,
                              const nmo_type_registry_t *types,
                              const nmo_behavior_proto_t *proto)
{
    lua_createtable(L, 0, 12);
    nmo_lua_set_string_field(L, "name", proto->name != NULL ? proto->name : "");
    script_push_guid_text(L, proto->guid);
    lua_setfield(L, -2, "guid");
    nmo_lua_set_string_field(
        L, "category", proto->category != NULL ? proto->category : "");
    nmo_lua_set_string_field(
        L, "description", proto->description != NULL ? proto->description : "");
    nmo_lua_set_integer_field(L, "version", (lua_Integer)proto->version);
    script_push_names(L, proto->inputs, proto->input_count);
    lua_setfield(L, -2, "inputs");
    script_push_names(L, proto->outputs, proto->output_count);
    lua_setfield(L, -2, "outputs");
    script_push_param_descs(L, types, proto->input_params, proto->input_param_count);
    lua_setfield(L, -2, "pins");
    script_push_param_descs(L, types, proto->output_params, proto->output_param_count);
    lua_setfield(L, -2, "pouts");
    script_push_param_descs(L, types, proto->local_params, proto->local_param_count);
    lua_setfield(L, -2, "locals");
    script_push_param_descs(L, types, proto->settings, proto->setting_count);
    lua_setfield(L, -2, "settings");

    nmo_lua_set_boolean_field(
        L, "targetable", (proto->behavior_flags & CKBEHAVIOR_TARGETABLE) != 0u);
    nmo_lua_set_integer_field(L, "flags", (lua_Integer)proto->behavior_flags);
    uint32_t class_id = proto->compatible_class_id != 0
        ? (uint32_t)proto->compatible_class_id
        : (uint32_t)NMO_CID_BEOBJECT;
    nmo_lua_set_integer_field(L, "class_id", (lua_Integer)class_id);
    if ((proto->behavior_flags & CKBEHAVIOR_TARGETABLE) != 0u && types != NULL) {
        /* the type of that target: the class the block applies to */
        nmo_guid_t target_type = NMO_GUID_NULL;
        if (nmo_type_registry_class_id_to_guid(types, class_id, &target_type) == NMO_OK) {
            script_push_guid_text(L, target_type);
            lua_setfield(L, -2, "target_type");
        }
    }

    /* block_locals: the locals and settings in the order a new block of it
     * has them (as nmo_script_edit_add_node() makes them), each with `setting` */
    uint32_t total = proto->local_param_count + proto->setting_count;
    bool ordered = proto->local_order != NULL && proto->local_order_count == total;
    uint32_t next_local = 0, next_setting = 0;
    lua_createtable(L, (int)total, 0);
    for (uint32_t i = 0; i < total; i++) {
        bool setting = ordered ? proto->local_order[i] != 0 : i >= proto->local_param_count;
        const nmo_behavior_param_desc_t *desc = setting
            ? (next_setting < proto->setting_count ? &proto->settings[next_setting++] : NULL)
            : (next_local < proto->local_param_count
                   ? &proto->local_params[next_local++]
                   : NULL);
        if (desc == NULL) {
            break;
        }
        script_push_param_descs(L, types, desc, 1u);
        lua_rawgeti(L, -1, 1);
        lua_remove(L, -2);
        nmo_lua_set_boolean_field(L, "setting", setting);
        lua_rawseti(L, -2, (lua_Integer)i + 1);
    }
    lua_setfield(L, -2, "block_locals");
}

typedef struct script_block_search {
    const char *name;
    const nmo_behavior_proto_t *found[8];
    size_t count;
} script_block_search_t;

static int script_block_search_visit(const nmo_behavior_proto_t *proto, void *user_data)
{
    script_block_search_t *search = (script_block_search_t *)user_data;
    if (proto->name != NULL && strcmp(proto->name, search->name) == 0) {
        if (search->count < sizeof(search->found) / sizeof(search->found[0])) {
            search->found[search->count] = proto;
        }
        search->count++;
    }
    return 0; /* nonzero stops the walk */
}

/* catalog:block(name or GUID): the prototype, or nil and why */
static int script_catalog_block(lua_State *L)
{
    script_catalog_t *catalog = script_check_catalog(L);
    const char *key = luaL_checkstring(L, 2);
    const nmo_behavior_registry_t *blocks = nmo_context_get_bb_registry(catalog->ctx);
    const nmo_type_registry_t *types = nmo_context_get_type_registry(catalog->ctx);
    if (blocks == NULL) {
        lua_pushnil(L);
        lua_pushstring(L, "the context has no building block registry (no data_dir?)");
        return 2;
    }
    nmo_guid_t guid = nmo_guid_parse(key);
    const nmo_behavior_proto_t *proto = nmo_guid_is_null(guid)
        ? NULL
        : nmo_behavior_registry_find(blocks, guid);
    if (proto == NULL) {
        script_block_search_t search = {.name = key};
        nmo_behavior_registry_foreach(blocks, script_block_search_visit, &search);
        if (search.count == 1) {
            proto = search.found[0];
        } else if (search.count > 1) {
            luaL_Buffer message;
            luaL_buffinit(L, &message);
            lua_pushfstring(L, "%d building blocks are named \"%s\"; name one by GUID:",
                            (int)search.count, key);
            luaL_addvalue(&message);
            size_t listed = search.count < 8 ? search.count : 8;
            for (size_t i = 0; i < listed; i++) {
                char text[NMO_GUID_STRING_SIZE];
                nmo_guid_format(search.found[i]->guid, text, sizeof(text));
                const char *cat =
                    search.found[i]->category != NULL ? search.found[i]->category : "?";
                lua_pushfstring(L, " %s (%s)", text, cat);
                luaL_addvalue(&message);
            }
            lua_pushnil(L);
            luaL_pushresult(&message);
            return 2;
        }
    }
    if (proto == NULL) {
        lua_pushnil(L);
        lua_pushfstring(L, "no building block named \"%s\"", key);
        return 2;
    }
    script_push_proto(L, types, proto);
    return 1;
}

/* catalog:operation(name) / catalog:type(name): the GUID of an operation or a
 * parameter type ("Subtraction", "Integer"), or nil and why */
static int script_catalog_guid(lua_State *L, const char *what)
{
    script_catalog_t *catalog = script_check_catalog(L);
    const char *name = luaL_checkstring(L, 2);
    nmo_guid_t guid = nmo_guid_parse(name);
    if (nmo_guid_is_null(guid) &&
        nmo_type_registry_name_to_guid(nmo_context_get_type_registry(catalog->ctx), name,
                                       &guid) != NMO_OK) {
        lua_pushnil(L);
        lua_pushfstring(L, "no %s named \"%s\"", what, name);
        return 2;
    }
    script_push_guid_text(L, guid);
    return 1;
}

static int script_catalog_operation(lua_State *L)
{
    return script_catalog_guid(L, "operation");
}

static int script_catalog_type(lua_State *L)
{
    return script_catalog_guid(L, "parameter type");
}

/* catalog:name(guid): the name a GUID has (a type, an operation, a block) */
static int script_catalog_name(lua_State *L)
{
    script_catalog_t *catalog = script_check_catalog(L);
    nmo_guid_t guid = nmo_guid_parse(luaL_checkstring(L, 2));
    const char *name =
        nmo_type_registry_guid_to_name(nmo_context_get_type_registry(catalog->ctx), guid);
    if (name == NULL && nmo_context_get_bb_registry(catalog->ctx) != NULL) {
        name = nmo_behavior_registry_get_name(
            nmo_context_get_bb_registry(catalog->ctx), guid);
    }
    if (name == NULL) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushstring(L, name);
    return 1;
}

static void nmo_lua_script_push_catalog(lua_State *state, nmo_context_t *ctx)
{
    script_catalog_t *catalog =
        (script_catalog_t *)lua_newuserdatauv(state, sizeof(*catalog), 0);
    catalog->ctx = NULL;
    if (luaL_newmetatable(state, script_catalog_meta)) {
        static const luaL_Reg methods[] = {
            {"block", script_catalog_block},
            {"operation", script_catalog_operation},
            {"type", script_catalog_type},
            {"name", script_catalog_name},
            {NULL, NULL},
        };
        lua_createtable(state, 0, 4);
        luaL_setfuncs(state, methods, 0);
        lua_setfield(state, -2, "__index");
        lua_pushcfunction(state, script_catalog_gc);
        lua_setfield(state, -2, "__gc");
    }
    lua_setmetatable(state, -2);
    if (ctx != NULL) {
        nmo_context_retain(ctx);
        catalog->ctx = ctx;
    }
}

/* ============================================================================
 * Readers of a model's file (m.file), for copies between files
 * ============================================================================ */

static nmo_document_t *script_check_file(lua_State *L, int index)
{
    nmo_document_t *document = NULL;
    nmo_status_t status = nmo_lua_check_document_handle(L, index, &document, NULL);
    if (status != NMO_OK) {
        nmo_lua_raise_last_error(L, status, "expected a model's file (m.file)");
    }
    return document;
}

/* Set t[id] = the path of `id`, when it has one */
static void script_set_path(lua_State *L,
                            const nmo_script_model_t *model,
                            nmo_document_t *document,
                            nmo_object_id_t id)
{
    char *path = nmo_script_model_path(model, document, id);
    if (path != NULL) {
        lua_pushstring(L, path);
        lua_rawseti(L, -2, (lua_Integer)id);
        free(path);
    }
}

/* script.paths(file): { [id] = path } for every node, IO, parameter,
   operation and link of the file's model, as patch anchors name them */
static int nmo_lua_script_paths(lua_State *L)
{
    nmo_document_t *document = script_check_file(L, 1);
    nmo_script_model_t *model = NULL;
    nmo_status_t status = nmo_script_model_build(document, NULL, &model);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(L, status, "Failed to build the script model");
    }
    lua_newtable(L);
    size_t count = 0;
    const nmo_script_node_t *nodes = nmo_script_model_nodes(model, &count);
    for (size_t i = 0; i < count; i++) {
        script_set_path(L, model, document, nodes[i].id);
    }
    const nmo_script_io_t *ios = nmo_script_model_ios(model, &count);
    for (size_t i = 0; i < count; i++) {
        script_set_path(L, model, document, ios[i].id);
    }
    const nmo_script_param_t *params = nmo_script_model_params(model, &count);
    for (size_t i = 0; i < count; i++) {
        script_set_path(L, model, document, params[i].id);
    }
    const nmo_script_operation_t *ops = nmo_script_model_operations(model, &count);
    for (size_t i = 0; i < count; i++) {
        script_set_path(L, model, document, ops[i].id);
    }
    const nmo_script_link_t *links = nmo_script_model_links(model, &count);
    for (size_t i = 0; i < count; i++) {
        script_set_path(L, model, document, links[i].id);
    }
    nmo_script_model_destroy(model);
    return 1;
}

/* script.objects_named(file, name): { { id =, class_id =, class = }, ... } in
   the file's order, every object so named (class: the class's name) */
static int nmo_lua_script_objects_named(lua_State *L)
{
    nmo_document_t *document = script_check_file(L, 1);
    size_t length = 0;
    const char *name = luaL_checklstring(L, 2, &length);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    const nmo_type_registry_t *registry = nmo_document_internal_type_registry(document);
    size_t count = repo != NULL ? nmo_object_repository_get_count(repo) : 0u;
    lua_newtable(L);
    for (size_t i = 0; i < count; i++) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        const char *object_name = object != NULL ? nmo_object_get_name(object) : NULL;
        if (object_name == NULL || strlen(object_name) != length ||
            memcmp(object_name, name, length) != 0) {
            continue;
        }
        lua_createtable(L, 0, 3);
        nmo_lua_set_integer_field(L, "id", (lua_Integer)nmo_object_get_id(object));
        nmo_lua_set_integer_field(
            L, "class_id", (lua_Integer)nmo_object_get_class_id(object));
        const char *class_name = registry != NULL
            ? nmo_type_query_class_name_from_id(registry, nmo_object_get_class_id(object))
            : NULL;
        if (class_name != NULL) {
            nmo_lua_set_string_field(L, "class", class_name);
        }
        lua_rawseti(L, -2, (lua_Integer)lua_rawlen(L, -2) + 1);
    }
    return 1;
}

/* `entry` = the name of attribute `index` of the file, when it has one */
static void script_set_attribute_entry(lua_State *L,
                                       nmo_document_t *document,
                                       uint32_t index)
{
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096u);
    nmo_attributemanager_state_t types;
    if (arena != NULL &&
        nmo_document_attribute_types(document, arena, &types) == NMO_OK &&
        index < types.attribute_count && types.attributes[index].present &&
        types.attributes[index].name != NULL) {
        nmo_lua_set_string_field(L, "entry", types.attributes[index].name);
    }
    nmo_arena_destroy(arena);
}

/* script.attribute_types(file): { [name] = index } of the file's attributes */
static int nmo_lua_script_attribute_types(lua_State *L)
{
    nmo_document_t *document = script_check_file(L, 1);
    nmo_attributemanager_state_t types;
    lua_newtable(L);
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096u);
    if (arena != NULL &&
        nmo_document_attribute_types(document, arena, &types) == NMO_OK) {
        for (uint32_t i = 0; i < types.attribute_count; i++) {
            if (types.attributes[i].present && types.attributes[i].name != NULL) {
                lua_pushinteger(L, (lua_Integer)i);
                lua_setfield(L, -2, types.attributes[i].name);
            }
        }
    }
    nmo_arena_destroy(arena);
    return 1;
}

/* script.stored(file, param_id): how the parameter stores its value:
   { mode = "buffer" | "object" | "manager" | "subchunk" | "none",
     manager = guid, value = n, entry = attribute name (a manager entry),
     chunk = bytes (a sub-chunk, as nmo_chunk_serialize_version1() writes it) } */
static int nmo_lua_script_stored(lua_State *L)
{
    nmo_document_t *document = script_check_file(L, 1);
    nmo_object_id_t id = (nmo_object_id_t)luaL_checkinteger(L, 2);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_object_t *object = repo != NULL ? nmo_object_repository_find_by_id(repo, id) : NULL;
    const nmo_parameter_state_t *state =
        object != NULL ? nmo_parameter_get_state(object) : NULL;
    if (state == NULL) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 5);
    switch (state->mode) {
    case CKPARAM_MODE_BUFFER:   nmo_lua_set_string_field(L, "mode", "buffer"); break;
    case CKPARAM_MODE_OBJECT:   nmo_lua_set_string_field(L, "mode", "object"); break;
    case CKPARAM_MODE_MANAGER:  nmo_lua_set_string_field(L, "mode", "manager"); break;
    case CKPARAM_MODE_SUBCHUNK: nmo_lua_set_string_field(L, "mode", "subchunk"); break;
    default:                    nmo_lua_set_string_field(L, "mode", "none"); break;
    }
    if (state->mode == CKPARAM_MODE_MANAGER) {
        script_push_guid_text(L, state->manager_guid);
        lua_setfield(L, -2, "manager");
        nmo_lua_set_integer_field(L, "value", (lua_Integer)state->manager_value);
        if (nmo_guid_equals(state->manager_guid, NMO_MANAGER_GUID_ATTRIBUTE)) {
            script_set_attribute_entry(L, document, state->manager_value);
        }
    }
    if (state->mode == CKPARAM_MODE_SUBCHUNK && state->subchunk != NULL) {
        nmo_arena_t *arena = nmo_arena_create(NULL, 4096u);
        void *bytes = NULL;
        size_t size = 0u;
        nmo_status_t status = arena != NULL
            ? nmo_chunk_serialize_version1(state->subchunk, &bytes, &size, arena)
            : NMO_ERR_NOMEM;
        if (status == NMO_OK) {
            lua_pushlstring(L, (const char *)bytes, size);
            lua_setfield(L, -2, "chunk");
        }
        nmo_arena_destroy(arena);
        if (status != NMO_OK) {
            return nmo_lua_raise_last_error(L, status, "cannot serialize the sub-chunk");
        }
    }
    return 1;
}

/* script.attributes(file, id): the attributes of a behavior, IO or input,
   as plan.set_attributes() takes them */
static int nmo_lua_script_attributes(lua_State *L)
{
    nmo_document_t *document = script_check_file(L, 1);
    nmo_object_id_t id = (nmo_object_id_t)luaL_checkinteger(L, 2);
    nmo_script_edit_attributes_t a;
    nmo_status_t status = nmo_script_edit_get_attributes(document, id, &a);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(L, status, "no attributes");
    }
    lua_createtable(L, 0, 10);
    static const char *const kinds[] = {"behavior", "io", "input"};
    nmo_lua_set_string_field(L, "kind", kinds[a.kind]);
    if (a.kind == NMO_SCRIPT_EDIT_ATTRIBUTES_BEHAVIOR) {
        nmo_lua_set_integer_field(L, "flags", (lua_Integer)a.flags);
        nmo_lua_set_integer_field(L, "priority", (lua_Integer)a.priority);
        nmo_lua_set_integer_field(
            L, "compatible_class", (lua_Integer)a.compatible_class_id);
        nmo_lua_set_integer_field(L, "block_version", (lua_Integer)a.block_version);
        nmo_lua_set_integer_field(L, "runtime_flags", (lua_Integer)a.runtime_flags);
        nmo_lua_set_integer_field(
            L, "activity_flags", (lua_Integer)a.single_activity_flags);
        nmo_lua_set_boolean_field(L, "has_activity", a.has_single_activity);
    } else if (a.kind == NMO_SCRIPT_EDIT_ATTRIBUTES_IO) {
        nmo_lua_set_boolean_field(L, "active", a.active);
    } else {
        nmo_lua_set_boolean_field(L, "disabled", a.disabled);
    }
    return 1;
}

/* script.layouts(file, behavior_id): the editor layouts of the behavior and
   every behavior in it (bytes) and the labels a copy's objects pair with, as
   plan.set_interface() takes them */
static int nmo_lua_script_layouts(lua_State *L)
{
    nmo_document_t *document = script_check_file(L, 1);
    nmo_object_id_t id = (nmo_object_id_t)luaL_checkinteger(L, 2);
    uint8_t *layouts = NULL;
    size_t size = 0u;
    nmo_object_id_t *labels = NULL;
    size_t label_count = 0u;
    nmo_status_t status = nmo_script_edit_export_layouts(
        document, id, &layouts, &size, &labels, &label_count);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(L, status, "cannot export the layouts");
    }
    lua_pushlstring(L, (const char *)layouts, size);
    lua_createtable(L, (int)label_count, 0);
    for (size_t i = 0; i < label_count; i++) {
        lua_pushinteger(L, (lua_Integer)labels[i]);
        lua_rawseti(L, -2, (lua_Integer)i + 1);
    }
    free(layouts);
    free(labels);
    return 2;
}
