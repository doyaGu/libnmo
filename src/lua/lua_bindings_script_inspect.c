/**
 * @file lua_bindings_script_inspect.c
 * @brief Script catalog metadata and file-level inspection readers for nmo.script
 */

#include "lua_bindings_internal.h"

#include "behavior/nmo_script_model.h"
#include "core/nmo_guid.h"
#include "extension/nmo_behavior_registry.h"
#include "format/nmo_chunk.h"
#include "object/builtin/nmo_attributemanager_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_manager_guids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_system.h"

#include <stdlib.h>
#include <string.h>

#include "lauxlib.h"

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

void nmo_lua_script_push_catalog(lua_State *state, nmo_context_t *ctx)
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
int nmo_lua_script_paths(lua_State *L)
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
int nmo_lua_script_objects_named(lua_State *L)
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
int nmo_lua_script_attribute_types(lua_State *L)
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
int nmo_lua_script_stored(lua_State *L)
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
int nmo_lua_script_attributes(lua_State *L)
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
int nmo_lua_script_layouts(lua_State *L)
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
