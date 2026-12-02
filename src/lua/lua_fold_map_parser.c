#include "lua/nmo_lua_fold_map_parser.h"
#include "lua_bindings_internal.h"

#include "core/nmo_guid.h"
#include "lauxlib.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void nmo_lua_fold_map_free(nmo_behavior_fold_map_t *maps, size_t count)
{
    if (maps == NULL) {
        return;
    }
    for (size_t i = 0; i < count; ++i) {
        free((void *)maps[i].label);
        maps[i].label = NULL;
    }
    free(maps);
}

static bool nmo_lua_fold_map_read_u32_field(lua_State *state,
                                            int table_index,
                                            const char *name,
                                            bool required,
                                            uint32_t *out_value,
                                            const char **out_error)
{
    table_index = lua_absindex(state, table_index);
    lua_getfield(state, table_index, name);
    if (lua_isnil(state, -1)) {
        lua_pop(state, 1);
        if (!required) {
            return true;
        }
        *out_error = name;
        return false;
    }
    if (!lua_isinteger(state, -1)) {
        lua_pop(state, 1);
        *out_error = name;
        return false;
    }
    lua_Integer value = lua_tointeger(state, -1);
    lua_pop(state, 1);
    if (value < 0 || value > (lua_Integer)UINT32_MAX) {
        *out_error = name;
        return false;
    }
    *out_value = (uint32_t)value;
    return true;
}

static bool nmo_lua_fold_map_read_u32_alias_field(lua_State *state,
                                                  int table_index,
                                                  const char *primary_name,
                                                  const char *alias_name,
                                                  uint32_t *out_value,
                                                  const char **out_error)
{
    table_index = lua_absindex(state, table_index);
    lua_getfield(state, table_index, primary_name);
    bool has_primary = !lua_isnil(state, -1);
    lua_pop(state, 1);
    if (has_primary) {
        return nmo_lua_fold_map_read_u32_field(
            state, table_index, primary_name, false, out_value, out_error);
    }
    return nmo_lua_fold_map_read_u32_field(
        state, table_index, alias_name, false, out_value, out_error);
}

static const char *nmo_lua_fold_map_old_id_alias(
    nmo_behavior_fold_map_kind_t kind)
{
    return kind == NMO_BEHAVIOR_FOLD_MAP_PARAMETER
        ? "old_parameter_id"
        : "old_io_id";
}

static const char *nmo_lua_fold_map_new_id_alias(
    nmo_behavior_fold_map_kind_t kind)
{
    return kind == NMO_BEHAVIOR_FOLD_MAP_PARAMETER
        ? "new_parameter_id"
        : "new_io_id";
}

bool nmo_lua_fold_map_parse(lua_State *state,
                            int options_index,
                            const char *field_name,
                            nmo_behavior_fold_map_kind_t kind,
                            nmo_behavior_fold_map_t **out_maps,
                            size_t *out_count,
                            const char **out_error)
{
    *out_maps = NULL;
    *out_count = 0u;
    options_index = lua_absindex(state, options_index);
    lua_getfield(state, options_index, field_name);
    if (lua_isnil(state, -1)) {
        lua_pop(state, 1);
        return true;
    }
    if (!lua_istable(state, -1)) {
        lua_pop(state, 1);
        *out_error = field_name;
        return false;
    }

    int maps_index = lua_absindex(state, -1);
    size_t count = lua_rawlen(state, maps_index);
    if (count == 0u) {
        lua_pop(state, 1);
        return true;
    }
    nmo_behavior_fold_map_t *maps =
        (nmo_behavior_fold_map_t *)calloc(count, sizeof(*maps));
    if (maps == NULL) {
        lua_pop(state, 1);
        *out_error = "out_of_memory";
        return false;
    }

    for (size_t i = 0; i < count; ++i) {
        lua_rawgeti(state, maps_index, (lua_Integer)i + 1);
        if (!lua_istable(state, -1)) {
            nmo_lua_fold_map_free(maps, i);
            lua_pop(state, 2);
            *out_error = field_name;
            return false;
        }
        int item_index = lua_absindex(state, -1);
        maps[i].kind = kind;
        if (!nmo_lua_fold_map_read_u32_field(
                state, item_index, "old_index", true, &maps[i].old_index,
                out_error) ||
            !nmo_lua_fold_map_read_u32_field(
                state, item_index, "new_index", true, &maps[i].new_index,
                out_error) ||
            !nmo_lua_fold_map_read_u32_alias_field(
                state, item_index, "old_id",
                nmo_lua_fold_map_old_id_alias(kind),
                &maps[i].old_id, out_error) ||
            !nmo_lua_fold_map_read_u32_alias_field(
                state, item_index, "new_id",
                nmo_lua_fold_map_new_id_alias(kind),
                &maps[i].new_id, out_error)) {
            nmo_lua_fold_map_free(maps, i);
            lua_pop(state, 2);
            return false;
        }
        lua_getfield(state, item_index, "label");
        if (!lua_isnil(state, -1)) {
            if (lua_type(state, -1) != LUA_TSTRING) {
                nmo_lua_fold_map_free(maps, i);
                lua_pop(state, 3);
                *out_error = "label";
                return false;
            }
            size_t len = 0u;
            const char *raw = lua_tolstring(state, -1, &len);
            char *copy = (char *)malloc(len + 1u);
            if (copy == NULL) {
                nmo_lua_fold_map_free(maps, i);
                lua_pop(state, 3);
                *out_error = "out_of_memory";
                return false;
            }
            if (len > 0u) {
                memcpy(copy, raw, len);
            }
            copy[len] = '\0';
            maps[i].label = copy;
        }
        lua_pop(state, 2);
    }

    lua_pop(state, 1);
    *out_maps = maps;
    *out_count = count;
    return true;
}

static void nmo_lua_plan_free_fold_inputs(nmo_object_id_t *node_ids,
                                          nmo_behavior_fold_map_t *input_maps,
                                          size_t input_count,
                                          nmo_behavior_fold_map_t *output_maps,
                                          size_t output_count,
                                          nmo_behavior_fold_map_t *parameter_maps,
                                          size_t parameter_count)
{
    free(node_ids);
    nmo_lua_fold_map_free(input_maps, input_count);
    nmo_lua_fold_map_free(output_maps, output_count);
    nmo_lua_fold_map_free(parameter_maps, parameter_count);
}

int nmo_lua_plan_fold(lua_State *state)
{
    nmo_edit_plan_t *plan = NULL;
    nmo_status_t status = nmo_lua_check_edit_plan_handle(state, 1, &plan);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid edit plan handle");
    }

    nmo_behavior_fold_desc_t desc = {0};
    nmo_behavior_fold_map_t *input_maps = NULL;
    nmo_behavior_fold_map_t *output_maps = NULL;
    nmo_behavior_fold_map_t *parameter_maps = NULL;
    const char *error = NULL;
    desc.parent_id = (nmo_object_id_t)luaL_checkinteger(state, 2);
    luaL_checktype(state, 3, LUA_TTABLE);
    size_t node_count = lua_rawlen(state, 3);
    if (node_count == 0u) {
        return luaL_error(state, "fold requires at least one node id");
    }
    const char *guid_text = luaL_checkstring(state, 4);
    desc.block_guid = nmo_guid_parse(guid_text);
    if (nmo_guid_is_null(desc.block_guid)) {
        return luaL_error(state, "invalid building block GUID");
    }
    desc.name = luaL_checkstring(state, 5);
    desc.block_version = 65536u;
    desc.interface_mode = NMO_BEHAVIOR_FOLD_INTERFACE_PRESERVE;

    nmo_object_id_t *node_ids =
        (nmo_object_id_t *)calloc(node_count, sizeof(*node_ids));
    if (node_ids == NULL) {
        return nmo_lua_raise_last_error(state, NMO_ERR_NOMEM,
                                        "Failed to allocate fold node ids");
    }
    for (size_t i = 0; i < node_count; ++i) {
        lua_rawgeti(state, 3, (lua_Integer)i + 1);
        if (!lua_isinteger(state, -1)) {
            lua_pop(state, 1);
            free(node_ids);
            return luaL_error(state, "fold node ids must be integers");
        }
        lua_Integer node_id = lua_tointeger(state, -1);
        lua_pop(state, 1);
        if (node_id <= 0) {
            free(node_ids);
            return luaL_error(state, "fold node ids must be positive");
        }
        node_ids[i] = (nmo_object_id_t)node_id;
    }
    desc.node_ids = node_ids;
    desc.node_count = node_count;

    if (lua_istable(state, 6)) {
        int options_index = lua_absindex(state, 6);
        lua_getfield(state, 6, "anchor");
        if (!lua_isnil(state, -1)) {
            if (!lua_isinteger(state, -1)) {
                lua_pop(state, 1);
                free(node_ids);
                return luaL_error(state, "fold anchor must be an integer");
            }
            desc.anchor_id = (nmo_object_id_t)lua_tointeger(state, -1);
        }
        lua_pop(state, 1);
        lua_getfield(state, 6, "version");
        if (!lua_isnil(state, -1)) {
            if (!lua_isinteger(state, -1)) {
                lua_pop(state, 1);
                free(node_ids);
                return luaL_error(state, "fold version must be an integer");
            }
            desc.block_version = (uint32_t)lua_tointeger(state, -1);
        }
        lua_pop(state, 1);
        lua_getfield(state, 6, "preserve_boundary");
        if (!lua_isnil(state, -1)) {
            desc.preserve_boundary = lua_toboolean(state, -1) != 0;
        }
        lua_pop(state, 1);
        lua_getfield(state, 6, "preserve_links");
        if (!lua_isnil(state, -1)) {
            desc.preserve_links = lua_toboolean(state, -1) != 0;
        }
        lua_pop(state, 1);
        lua_getfield(state, 6, "preserve_params");
        if (!lua_isnil(state, -1)) {
            desc.preserve_params = lua_toboolean(state, -1) != 0;
        }
        lua_pop(state, 1);
        lua_getfield(state, 6, "interface");
        if (!lua_isnil(state, -1)) {
            if (lua_type(state, -1) != LUA_TSTRING) {
                lua_pop(state, 1);
                free(node_ids);
                return luaL_error(state, "fold interface mode must be a string");
            }
            const char *mode = lua_tostring(state, -1);
            if (strcmp(mode, "preserve") == 0) {
                desc.interface_mode = NMO_BEHAVIOR_FOLD_INTERFACE_PRESERVE;
            } else if (strcmp(mode, "canonicalize") == 0) {
                desc.interface_mode = NMO_BEHAVIOR_FOLD_INTERFACE_CANONICALIZE;
            } else if (strcmp(mode, "remove") == 0) {
                desc.interface_mode = NMO_BEHAVIOR_FOLD_INTERFACE_REMOVE;
            } else {
                lua_pop(state, 1);
                free(node_ids);
                return luaL_error(state, "invalid fold interface mode");
            }
        }
        lua_pop(state, 1);
        if (!nmo_lua_fold_map_parse(
                state, options_index, "inputs", NMO_BEHAVIOR_FOLD_MAP_INPUT,
                &input_maps, &desc.input_map_count, &error) ||
            !nmo_lua_fold_map_parse(
                state, options_index, "outputs", NMO_BEHAVIOR_FOLD_MAP_OUTPUT,
                &output_maps, &desc.output_map_count, &error) ||
            !nmo_lua_fold_map_parse(
                state, options_index, "parameters",
                NMO_BEHAVIOR_FOLD_MAP_PARAMETER, &parameter_maps,
                &desc.parameter_map_count, &error)) {
            nmo_lua_plan_free_fold_inputs(
                node_ids,
                input_maps, desc.input_map_count,
                output_maps, desc.output_map_count,
                parameter_maps, desc.parameter_map_count);
            return luaL_error(state, "invalid fold map field '%s'",
                              error != NULL ? error : "unknown");
        }
    }
    if (desc.preserve_boundary) {
        desc.preserve_links = true;
        desc.preserve_params = true;
    }
    desc.input_maps = input_maps;
    desc.output_maps = output_maps;
    desc.parameter_maps = parameter_maps;

    status = nmo_edit_plan_add_fold(plan, &desc);
    nmo_lua_plan_free_fold_inputs(
        node_ids,
        input_maps, desc.input_map_count,
        output_maps, desc.output_map_count,
        parameter_maps, desc.parameter_map_count);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(
            state, status, "Failed to add fold op");
    }
    return 0;
}
