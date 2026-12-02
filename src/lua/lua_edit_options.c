#include "lua_bindings_internal.h"

#include "core/nmo_guid.h"
#include "edit/nmo_edit_plan.h"

#include "lauxlib.h"

#include <stdio.h>
#include <string.h>

static int nmo_lua_parse_manager_entry_policy(
    lua_State *state,
    int index,
    nmo_manager_entry_policy_t *out_policy)
{
    const char *policy = luaL_checkstring(state, index);
    if (strcmp(policy, "require_existing") == 0) {
        *out_policy = NMO_MANAGER_ENTRY_POLICY_REQUIRE_EXISTING;
        return 0;
    }
    if (strcmp(policy, "create_missing") == 0) {
        *out_policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING;
        return 0;
    }
    return luaL_error(
        state,
        "manager_entry.policy must be 'require_existing' or 'create_missing'");
}

static int nmo_lua_check_manager_entry_fields(lua_State *state, int index)
{
    static const char *const allowed[] = {
        "policy", "schema", "manager_guid", "key", "create", NULL
    };
    index = lua_absindex(state, index);
    lua_pushnil(state);
    while (lua_next(state, index) != 0) {
        const char *key = lua_tostring(state, -2);
        bool known = false;
        for (size_t i = 0u; allowed[i] != NULL; ++i) {
            if (key != NULL && strcmp(key, allowed[i]) == 0) {
                known = true;
                break;
            }
        }
        if (!known) {
            return luaL_error(state,
                              "Unknown manager_entry field '%s'",
                              key != NULL ? key : "(non-string)");
        }
        lua_pop(state, 1);
    }
    return 0;
}

int nmo_lua_parse_manager_entry_options(
    lua_State *state,
    int index,
    nmo_manager_entry_options_t *out_options)
{
    if (out_options == NULL) {
        return luaL_error(state, "invalid manager entry options output");
    }
    *out_options = nmo_manager_entry_options_default();
    if (lua_isnoneornil(state, index)) {
        return 0;
    }
    luaL_checktype(state, index, LUA_TTABLE);
    int field_rc = nmo_lua_check_manager_entry_fields(state, index);
    if (field_rc != 0) {
        return field_rc;
    }
    lua_getfield(state, index, "policy");
    if (!lua_isnil(state, -1)) {
        int rc = nmo_lua_parse_manager_entry_policy(
            state, lua_gettop(state), &out_options->policy);
        if (rc != 0) {
            return rc;
        }
    }
    lua_pop(state, 1);
    lua_getfield(state, index, "schema");
    if (!lua_isnil(state, -1)) {
        const char *schema = luaL_checkstring(state, -1);
        if (strcmp(schema, "auto") == 0) {
            out_options->schema = NMO_MANAGER_ENTRY_SCHEMA_AUTO;
        } else if (strcmp(schema, "message") == 0) {
            out_options->schema = NMO_MANAGER_ENTRY_SCHEMA_MESSAGE;
        } else if (strcmp(schema, "attribute") == 0) {
            out_options->schema = NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE;
        } else {
            return luaL_error(
                state,
                "manager_entry.schema must be 'auto', 'message', or 'attribute'");
        }
    }
    lua_pop(state, 1);
    lua_getfield(state, index, "manager_guid");
    if (!lua_isnil(state, -1)) {
        out_options->manager_guid = nmo_guid_parse(luaL_checkstring(state, -1));
        if (nmo_guid_is_null(out_options->manager_guid)) {
            return luaL_error(state, "manager_entry.manager_guid must be a GUID");
        }
    }
    lua_pop(state, 1);
    lua_getfield(state, index, "key");
    if (!lua_isnil(state, -1)) {
        out_options->key = luaL_checkstring(state, -1);
    }
    lua_pop(state, 1);
    lua_getfield(state, index, "create");
    if (!lua_isnil(state, -1)) {
        luaL_checktype(state, -1, LUA_TTABLE);
        out_options->create.enabled = true;
        lua_getfield(state, -1, "attribute_type_guid");
        if (!lua_isnil(state, -1)) {
            out_options->create.attribute_type_guid =
                nmo_guid_parse(luaL_checkstring(state, -1));
            if (nmo_guid_is_null(out_options->create.attribute_type_guid)) {
                return luaL_error(
                    state,
                    "manager_entry.create.attribute_type_guid must be a GUID");
            }
        }
        lua_pop(state, 1);
        lua_getfield(state, -1, "category");
        if (!lua_isnil(state, -1)) {
            out_options->create.category = luaL_checkstring(state, -1);
        }
        lua_pop(state, 1);
        lua_getfield(state, -1, "compatible_class_id");
        if (!lua_isnil(state, -1)) {
            out_options->create.has_compatible_class_id = true;
            out_options->create.compatible_class_id =
                (uint32_t)luaL_checkinteger(state, -1);
        }
        lua_pop(state, 1);
        lua_getfield(state, -1, "flags");
        if (!lua_isnil(state, -1)) {
            out_options->create.has_flags = true;
            out_options->create.flags = (uint32_t)luaL_checkinteger(state, -1);
        }
        lua_pop(state, 1);
    }
    lua_pop(state, 1);
    return 0;
}

int nmo_lua_parse_parameter_write_options(
    lua_State *state,
    int index,
    nmo_parameter_write_options_t *out_options,
    bool *out_has_options)
{
    if (out_options == NULL || out_has_options == NULL) {
        return luaL_error(state, "invalid parameter write options output");
    }
    memset(out_options, 0, sizeof(*out_options));
    out_options->manager_entry = nmo_manager_entry_options_default();
    *out_has_options = false;
    if (lua_isnoneornil(state, index)) {
        return 0;
    }
    luaL_checktype(state, index, LUA_TTABLE);
    *out_has_options = true;

    lua_getfield(state, index, "resize");
    if (!lua_isnil(state, -1)) {
        out_options->resize = lua_toboolean(state, -1) != 0;
    }
    lua_pop(state, 1);

    lua_getfield(state, index, "manager_entry");
    if (!lua_isnil(state, -1)) {
        int rc = nmo_lua_parse_manager_entry_options(
            state, lua_gettop(state), &out_options->manager_entry);
        if (rc != 0) {
            return rc;
        }
    }
    lua_pop(state, 1);
    return 0;
}

typedef struct nmo_lua_enum_map {
    const char *name;
    int value;
} nmo_lua_enum_map_t;

static int nmo_lua_lookup_enum(const nmo_lua_enum_map_t *entries,
                               const char *text,
                               int fallback)
{
    for (const nmo_lua_enum_map_t *e = entries; e->name != NULL; ++e) {
        if (strcmp(e->name, text) == 0) {
            return e->value;
        }
    }
    return fallback;
}

static nmo_probe_selector_mode_t nmo_lua_plan_probe_mode_from_string(
    const char *mode)
{
    static const nmo_lua_enum_map_t k_modes[] = {
        {"auto", NMO_PROBE_SELECTOR_MODE_AUTO},
        {"explicit_node", NMO_PROBE_SELECTOR_MODE_EXPLICIT_NODE},
        {"explicit_link", NMO_PROBE_SELECTOR_MODE_EXPLICIT_LINK},
        {"explicit_operation", NMO_PROBE_SELECTOR_MODE_EXPLICIT_OPERATION},
        {"explicit_data_cell", NMO_PROBE_SELECTOR_MODE_EXPLICIT_DATA_CELL},
        {"explicit", NMO_PROBE_SELECTOR_MODE_EXPLICIT},
        {NULL, 0},
    };
    return (nmo_probe_selector_mode_t)nmo_lua_lookup_enum(
        k_modes, mode, (int)NMO_PROBE_SELECTOR_MODE_UNSPECIFIED);
}

static nmo_probe_selector_status_t nmo_lua_plan_probe_status_from_string(
    const char *status)
{
    static const nmo_lua_enum_map_t k_statuses[] = {
        {"selected", NMO_PROBE_SELECTOR_STATUS_SELECTED},
        {"none", NMO_PROBE_SELECTOR_STATUS_NONE},
        {"ambiguous", NMO_PROBE_SELECTOR_STATUS_AMBIGUOUS},
        {"unsafe", NMO_PROBE_SELECTOR_STATUS_UNSAFE},
        {NULL, 0},
    };
    return (nmo_probe_selector_status_t)nmo_lua_lookup_enum(
        k_statuses, status, (int)NMO_PROBE_SELECTOR_STATUS_UNSPECIFIED);
}

static nmo_probe_candidate_role_t nmo_lua_plan_probe_role_from_string(
    const char *role)
{
    static const nmo_lua_enum_map_t k_roles[] = {
        {"message", NMO_PROBE_CANDIDATE_MESSAGE},
        {"sender", NMO_PROBE_CANDIDATE_MESSAGE_SENDER},
        {"waiter", NMO_PROBE_CANDIDATE_MESSAGE_WAITER},
        {"receiver", NMO_PROBE_CANDIDATE_MESSAGE_RECEIVER},
        {"data_writer", NMO_PROBE_CANDIDATE_DATA_WRITER},
        {"data_write_operation", NMO_PROBE_CANDIDATE_DATA_WRITE_OPERATION},
        {"data_write_link", NMO_PROBE_CANDIDATE_DATA_WRITE_LINK},
        {NULL, 0},
    };
    return (nmo_probe_candidate_role_t)nmo_lua_lookup_enum(
        k_roles, role, (int)NMO_PROBE_CANDIDATE_UNKNOWN);
}

static nmo_object_id_t nmo_lua_plan_optional_object_id_field(
    lua_State *state,
    int table_index,
    const char *name)
{
    lua_getfield(state, table_index, name);
    nmo_object_id_t id = lua_isnil(state, -1)
        ? 0u
        : (nmo_object_id_t)luaL_checkinteger(state, -1);
    lua_pop(state, 1);
    return id;
}

int nmo_lua_plan_set_probe_selector_analysis(lua_State *state)
{
    nmo_edit_plan_t *plan = NULL;
    nmo_status_t status = nmo_lua_check_edit_plan_handle(state, 1, &plan);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid edit plan handle");
    }
    luaL_checktype(state, 2, LUA_TTABLE);

    nmo_probe_selector_result_t analysis;
    nmo_probe_selector_result_init(&analysis);
    lua_getfield(state, 2, "mode");
    analysis.mode = nmo_lua_plan_probe_mode_from_string(
        luaL_checkstring(state, -1));
    lua_pop(state, 1);
    lua_getfield(state, 2, "status");
    analysis.status = nmo_lua_plan_probe_status_from_string(
        luaL_checkstring(state, -1));
    lua_pop(state, 1);
    if (analysis.mode == NMO_PROBE_SELECTOR_MODE_UNSPECIFIED ||
        analysis.status == NMO_PROBE_SELECTOR_STATUS_UNSPECIFIED) {
        return luaL_error(state, "probe selector analysis requires valid mode and status");
    }
    lua_getfield(state, 2, "rejection_code");
    if (!lua_isnil(state, -1)) {
        snprintf(analysis.rejection_code,
                 sizeof(analysis.rejection_code),
                 "%s",
                 luaL_checkstring(state, -1));
    }
    lua_pop(state, 1);
    analysis.selected_node_id =
        nmo_lua_plan_optional_object_id_field(state, 2, "selected_node_id");
    analysis.selected_link_id =
        nmo_lua_plan_optional_object_id_field(state, 2, "selected_link_id");
    analysis.selected_operation_id =
        nmo_lua_plan_optional_object_id_field(state, 2, "selected_operation_id");

    lua_getfield(state, 2, "candidates");
    if (!lua_isnil(state, -1)) {
        luaL_checktype(state, -1, LUA_TTABLE);
        int candidates_index = lua_gettop(state);
        lua_Integer count = luaL_len(state, candidates_index);
        for (lua_Integer i = 1; i <= count; ++i) {
            lua_rawgeti(state, candidates_index, i);
            luaL_checktype(state, -1, LUA_TTABLE);
            int candidate_index = lua_gettop(state);
            nmo_probe_selector_candidate_t candidate = {0};
            candidate.node_id =
                nmo_lua_plan_optional_object_id_field(state, candidate_index, "node_id");
            candidate.parent_id =
                nmo_lua_plan_optional_object_id_field(state, candidate_index, "parent_id");
            candidate.boundary_behavior_id =
                nmo_lua_plan_optional_object_id_field(state, candidate_index, "boundary_behavior_id");
            candidate.link_id =
                nmo_lua_plan_optional_object_id_field(state, candidate_index, "link_id");
            candidate.operation_id =
                nmo_lua_plan_optional_object_id_field(state, candidate_index, "operation_id");
            candidate.source_parameter_id =
                nmo_lua_plan_optional_object_id_field(state, candidate_index, "source_parameter_id");
            candidate.value_parameter_id =
                nmo_lua_plan_optional_object_id_field(state, candidate_index, "value_parameter_id");
            candidate.dataarray_id =
                nmo_lua_plan_optional_object_id_field(state, candidate_index, "dataarray_id");
            lua_getfield(state, candidate_index, "role");
            if (!lua_isnil(state, -1)) {
                candidate.role = nmo_lua_plan_probe_role_from_string(
                    luaL_checkstring(state, -1));
            }
            lua_pop(state, 1);
            lua_getfield(state, candidate_index, "rejection_code");
            if (!lua_isnil(state, -1)) {
                snprintf(candidate.rejection_code,
                         sizeof(candidate.rejection_code),
                         "%s",
                         luaL_checkstring(state, -1));
            }
            lua_pop(state, 1);
            status = nmo_probe_selector_result_add_candidate(
                &analysis, &candidate);
            lua_pop(state, 1);
            if (status != NMO_OK) {
                nmo_probe_analysis_dispose(&analysis);
                return nmo_lua_raise_last_error(
                    state, status, "Failed to add probe candidate");
            }
        }
    }
    lua_pop(state, 1);

    status = nmo_edit_plan_set_probe_selector_analysis(plan, &analysis);
    nmo_probe_analysis_dispose(&analysis);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(
            state, status, "Failed to set probe selector analysis");
    }
    return 0;
}
