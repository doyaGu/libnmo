#include "lua_bindings_behavior_internal.h"

#include "core/nmo_error.h"
#include "core/nmo_guid.h"
#include "../edit/edit_op_kind_internal.h"

#include "lauxlib.h"

#include <string.h>

nmo_status_t nmo_lua_behavior_parse_guid_arg(lua_State *state,
                                             int index,
                                             nmo_guid_t *out_guid)
{
    const char *guid_text = luaL_checkstring(state, index);
    nmo_guid_t guid = nmo_guid_parse(guid_text);
    if (nmo_guid_is_null(guid)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid GUID string '%s'", guid_text);
    }
    *out_guid = guid;
    NMO_RETURN_OK();
}

static nmo_status_t nmo_lua_behavior_parse_io_kind(
    lua_State *state,
    int index,
    nmo_script_edit_io_kind_t *out_kind)
{
    const char *kind_text = luaL_checkstring(state, index);
    if (strcmp(kind_text, "input") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_IO_INPUT;
        NMO_RETURN_OK();
    }
    if (strcmp(kind_text, "output") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_IO_OUTPUT;
        NMO_RETURN_OK();
    }
    NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                     "Invalid io kind '%s'", kind_text);
}

static nmo_status_t nmo_lua_behavior_parse_parameter_kind(
    lua_State *state,
    int index,
    nmo_script_edit_parameter_kind_t *out_kind)
{
    const char *kind_text = luaL_checkstring(state, index);
    if (strcmp(kind_text, "in") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_PARAM_IN;
        NMO_RETURN_OK();
    }
    if (strcmp(kind_text, "out") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_PARAM_OUT;
        NMO_RETURN_OK();
    }
    if (strcmp(kind_text, "local") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_PARAM_LOCAL;
        NMO_RETURN_OK();
    }
    if (strcmp(kind_text, "shared") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_PARAM_SHARED;
        NMO_RETURN_OK();
    }
    NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                     "Invalid parameter kind '%s'", kind_text);
}

static nmo_status_t nmo_lua_behavior_parse_interface_mode(
    lua_State *state,
    int index,
    nmo_script_edit_interface_mode_t *out_mode)
{
    const char *mode_text = luaL_checkstring(state, index);
    if (strcmp(mode_text, "preserve") == 0) {
        *out_mode = NMO_SCRIPT_EDIT_INTERFACE_PRESERVE;
        NMO_RETURN_OK();
    }
    if (strcmp(mode_text, "canonicalize") == 0) {
        *out_mode = NMO_SCRIPT_EDIT_INTERFACE_CANONICALIZE;
        NMO_RETURN_OK();
    }
    if (strcmp(mode_text, "remove") == 0) {
        *out_mode = NMO_SCRIPT_EDIT_INTERFACE_REMOVE;
        NMO_RETURN_OK();
    }
    NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                     "Invalid interface mode '%s'", mode_text);
}

uint32_t nmo_lua_behavior_optional_flags(lua_State *state,
                                         int index,
                                         uint32_t default_value)
{
    if (lua_isnoneornil(state, index)) {
        return default_value;
    }
    return (uint32_t)luaL_checkinteger(state, index);
}

static nmo_object_id_t nmo_lua_behavior_optional_object_id(lua_State *state,
                                                           int index)
{
    if (lua_isnoneornil(state, index)) {
        return 0u;
    }
    return (nmo_object_id_t)luaL_checkinteger(state, index);
}

typedef struct nmo_lua_behavior_pending_ref {
    nmo_object_id_t id;
    size_t operation_index;
    const char *handle_name;
    bool has_ref;
} nmo_lua_behavior_pending_ref_t;

static nmo_status_t nmo_lua_behavior_parse_object_ref(
    lua_State *state,
    int index,
    bool optional,
    nmo_lua_behavior_pending_ref_t *out_ref)
{
    if (out_ref == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    memset(out_ref, 0, sizeof(*out_ref));
    if (optional && lua_isnoneornil(state, index)) {
        NMO_RETURN_OK();
    }
    if (lua_istable(state, index)) {
        lua_getfield(state, index, "operation");
        lua_Integer operation = luaL_checkinteger(state, -1);
        lua_pop(state, 1);
        lua_getfield(state, index, "handle");
        const char *handle = luaL_checkstring(state, -1);
        lua_pop(state, 1);
        if (operation <= 0 || handle == NULL || handle[0] == '\0') {
            return NMO_ERR_INVALID_ARGUMENT;
        }
        out_ref->operation_index = (size_t)(operation - 1);
        out_ref->handle_name = handle;
        out_ref->has_ref = true;
        NMO_RETURN_OK();
    }
    out_ref->id = (nmo_object_id_t)luaL_checkinteger(state, index);
    NMO_RETURN_OK();
}

static nmo_edit_handle_ref_t nmo_lua_behavior_edit_handle_ref(
    const nmo_lua_behavior_pending_ref_t *ref)
{
    return (nmo_edit_handle_ref_t){
        .has_ref = ref != NULL && ref->has_ref,
        .operation_index = ref != NULL ? ref->operation_index : 0u,
        .handle_name = ref != NULL ? ref->handle_name : NULL,
    };
}

static int nmo_lua_behavior_invalidate_tx_handle(
    lua_State *state,
    int index,
    nmo_lua_script_edit_tx_handle_data_t *handle)
{
    nmo_lua_handle_scope_t *tx_scope = NULL;
    nmo_status_t status = nmo_lua_handle_get_scope(
        state, index, &NMO_LUA_SCRIPT_EDIT_TX_HANDLE_DESCRIPTOR, &tx_scope);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(
            state, status, "Invalid script edit handle scope");
    }

    handle->tx = NULL;
    handle->finished = true;
    nmo_lua_handle_scope_invalidate(tx_scope);
    return 0;
}

nmo_status_t nmo_lua_behavior_check_active_edit_handle(
    lua_State *state,
    int index,
    nmo_lua_script_edit_tx_handle_data_t **out_handle)
{
    nmo_lua_script_edit_tx_handle_data_t *handle = NULL;
    nmo_status_t status =
        nmo_lua_check_script_edit_tx_handle(state, index, &handle);
    if (status != NMO_OK) {
        return status;
    }
    if (handle->executed || handle->plan == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Lua script edit transaction handle is closed");
    }
    if (out_handle != NULL) {
        *out_handle = handle;
    }
    NMO_RETURN_OK();
}

static int nmo_lua_behavior_push_pending_handle(
    lua_State *state,
    const nmo_edit_plan_t *plan,
    nmo_edit_op_kind_t kind)
{
    const char *handle_name = nmo_edit_op_kind_result_handle(kind);
    if (handle_name == NULL) {
        return 0;
    }
    lua_createtable(state, 0, 2);
    nmo_lua_set_integer_field(
        state, "operation", (lua_Integer)nmo_edit_plan_count(plan));
    nmo_lua_set_string_field(state, "handle", handle_name);
    return 1;
}

static int nmo_lua_behavior_begin_edit(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_lua_handle_scope_t *document_scope = NULL;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, &document_scope);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    const char *label = luaL_optstring(state, 2, "lua-script-edit");
    (void)label;
    nmo_edit_plan_t *plan = NULL;
    status = nmo_edit_plan_create(&plan);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to begin script edit");
    }

    status = nmo_lua_push_script_edit_tx_handle(state, document, plan, document_scope);
    if (status != NMO_OK) {
        nmo_edit_plan_destroy(plan);
        return nmo_lua_raise_last_error(state, status, "Failed to push script edit handle");
    }

    return 1;
}

static int nmo_lua_behavior_report(lua_State *state)
{
    nmo_lua_script_edit_tx_handle_data_t *handle = NULL;
    nmo_status_t status = nmo_lua_check_script_edit_tx_handle(state, 1, &handle);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid script edit handle");
    }

    if (handle->has_report) {
        nmo_lua_push_edit_report(state, &handle->report);
        return 1;
    }
    if (handle->plan != NULL) {
        nmo_lua_push_pending_edit_plan_report(state, handle->plan);
        return 1;
    }
    return luaL_error(state, "script edit transaction report is unavailable");
}

static int nmo_lua_behavior_rollback(lua_State *state)
{
    nmo_lua_script_edit_tx_handle_data_t *handle = NULL;
    nmo_status_t status = nmo_lua_behavior_check_active_edit_handle(state, 1, &handle);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid script edit handle");
    }

    if (handle->plan != NULL) {
        nmo_edit_plan_destroy(handle->plan);
        handle->plan = NULL;
    }
    if (handle->has_report) {
        nmo_edit_report_dispose(&handle->report);
        handle->has_report = false;
    }
    handle->executed = true;
    return nmo_lua_behavior_invalidate_tx_handle(state, 1, handle);
}

static int nmo_lua_behavior_validate(lua_State *state)
{
    nmo_lua_script_edit_tx_handle_data_t *handle = NULL;
    uint32_t flags = NMO_SCRIPT_EDIT_VALIDATE_REFERENCES |
                     NMO_SCRIPT_EDIT_VALIDATE_BEHAVIOR_INDEX |
                     NMO_SCRIPT_EDIT_VALIDATE_INTERFACE |
                     NMO_SCRIPT_EDIT_VALIDATE_ROUNDTRIP_READY;
    nmo_status_t status = nmo_lua_behavior_check_active_edit_handle(state, 1, &handle);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid script edit handle");
    }

    flags = nmo_lua_behavior_optional_flags(state, 2, flags);
    nmo_edit_executor_options_t options = nmo_edit_executor_options_default();
    options.dry_run = true;
    options.validation_flags = flags;
    nmo_edit_report_t report;
    status = nmo_edit_report_init(&report);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to create validation report");
    }
    status = nmo_edit_executor_execute(handle->document, handle->plan, &options, &report);
    nmo_edit_report_dispose(&report);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Script validation failed");
    }
    return 0;
}

static int nmo_lua_behavior_mark(lua_State *state)
{
    nmo_lua_script_edit_tx_handle_data_t *handle = NULL;
    uint32_t flags = 0u;
    nmo_status_t status = nmo_lua_behavior_check_active_edit_handle(state, 1, &handle);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid script edit handle");
    }

    flags = (uint32_t)luaL_checkinteger(state, 2);
    (void)handle;
    (void)flags;
    return 0;
}

static int nmo_lua_behavior_validate_interface_refs(lua_State *state)
{
    nmo_lua_script_edit_tx_handle_data_t *handle = NULL;
    nmo_object_id_t behavior_id = 0u;
    nmo_status_t status = nmo_lua_behavior_check_active_edit_handle(state, 1, &handle);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid script edit handle");
    }

    behavior_id = (nmo_object_id_t)luaL_checkinteger(state, 2);
    (void)behavior_id;
    nmo_edit_executor_options_t options = nmo_edit_executor_options_default();
    options.dry_run = true;
    options.validation_flags = NMO_SCRIPT_EDIT_VALIDATE_INTERFACE;
    nmo_edit_report_t report;
    status = nmo_edit_report_init(&report);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to create validation report");
    }
    status = nmo_edit_executor_execute(handle->document, handle->plan, &options, &report);
    nmo_edit_report_dispose(&report);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Interface reference validation failed");
    }
    return 0;
}

static int nmo_lua_behavior_apply_interface_policy(lua_State *state)
{
    nmo_lua_script_edit_tx_handle_data_t *handle = NULL;
    nmo_object_id_t behavior_id = 0u;
    nmo_script_edit_interface_mode_t mode = NMO_SCRIPT_EDIT_INTERFACE_PRESERVE;
    nmo_status_t status = nmo_lua_behavior_check_active_edit_handle(state, 1, &handle);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid script edit handle");
    }

    behavior_id = (nmo_object_id_t)luaL_checkinteger(state, 2);
    status = nmo_lua_behavior_parse_interface_mode(state, 3, &mode);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid interface mode");
    }

    status = nmo_edit_plan_add_interface_policy(handle->plan, behavior_id, mode);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to apply interface policy");
    }
    return 0;
}

static int nmo_lua_behavior_commit(lua_State *state)
{
    nmo_lua_script_edit_tx_handle_data_t *handle = NULL;
    nmo_status_t status = nmo_lua_behavior_check_active_edit_handle(state, 1, &handle);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid script edit handle");
    }

    if (handle->has_report) {
        nmo_edit_report_dispose(&handle->report);
        handle->has_report = false;
    }
    status = nmo_edit_report_init(&handle->report);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to create edit report");
    }
    handle->has_report = true;
    nmo_edit_executor_options_t options = nmo_edit_executor_options_default();
    options.dry_run = handle->dry_run_report;
    if (handle->validation_flags != 0u) {
        options.validation_flags = handle->validation_flags;
    }
    if (handle->tx != NULL) {
        status = nmo_edit_executor_execute_transaction(
            handle->tx, handle->plan, &options, &handle->report);
    } else {
        status = nmo_edit_executor_execute(
            handle->document, handle->plan, &options, &handle->report);
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to commit script edit");
    }
    if (handle->tx == NULL) {
        nmo_edit_plan_destroy(handle->plan);
        handle->plan = NULL;
    }
    handle->executed = true;
    nmo_lua_push_edit_report(state, &handle->report);
    return 1;
}

static int nmo_lua_behavior_add_node(lua_State *state)
{
    nmo_lua_script_edit_tx_handle_data_t *handle = NULL;
    nmo_guid_t bb_guid = NMO_GUID_NULL;
    nmo_object_id_t parent_behavior_id = 0u;
    const char *name = NULL;
    nmo_add_node_options_t options = {0};
    options.manager_entry = nmo_manager_entry_options_default();
    bool has_options = false;
    nmo_status_t status = nmo_lua_behavior_check_active_edit_handle(state, 1, &handle);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid script edit handle");
    }

    parent_behavior_id = (nmo_object_id_t)luaL_checkinteger(state, 2);
    status = nmo_lua_behavior_parse_guid_arg(state, 3, &bb_guid);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid building-block GUID");
    }
    name = luaL_checkstring(state, 4);
    if (!lua_isnoneornil(state, 5)) {
        luaL_checktype(state, 5, LUA_TTABLE);
        lua_getfield(state, 5, "manager_entry");
        if (!lua_isnil(state, -1)) {
            int rc = nmo_lua_parse_manager_entry_options(
                state, lua_gettop(state), &options.manager_entry);
            if (rc != 0) {
                return rc;
            }
        }
        lua_pop(state, 1);
        has_options = true;
    }

    status = nmo_edit_plan_add_node_ex(handle->plan,
                                       parent_behavior_id,
                                       bb_guid,
                                       name,
                                       has_options ? &options : NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to add behavior node");
    }

    return nmo_lua_behavior_push_pending_handle(
        state, handle->plan, NMO_EDIT_OP_ADD_NODE);
}

#include "lua_bindings_behavior_ops.generated.inc"

static int nmo_lua_behavior_add_io(lua_State *state)
{
    nmo_lua_script_edit_tx_handle_data_t *handle = NULL;
    nmo_object_id_t behavior_id = 0u;
    nmo_script_edit_io_kind_t kind = NMO_SCRIPT_EDIT_IO_INPUT;
    const char *name = NULL;
    nmo_status_t status = nmo_lua_behavior_check_active_edit_handle(state, 1, &handle);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid script edit handle");
    }

    behavior_id = (nmo_object_id_t)luaL_checkinteger(state, 2);
    status = nmo_lua_behavior_parse_io_kind(state, 3, &kind);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid io kind");
    }
    name = luaL_checkstring(state, 4);

    status = nmo_edit_plan_add_io(handle->plan, behavior_id, kind, name);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to add io");
    }
    return nmo_lua_behavior_push_pending_handle(
        state, handle->plan, NMO_EDIT_OP_ADD_IO);
}

static int nmo_lua_behavior_add_parameter(lua_State *state)
{
    nmo_lua_script_edit_tx_handle_data_t *handle = NULL;
    nmo_object_id_t owner_behavior_id = 0u;
    nmo_script_edit_parameter_kind_t kind = NMO_SCRIPT_EDIT_PARAM_LOCAL;
    nmo_guid_t type_guid = NMO_GUID_NULL;
    const char *name = NULL;
    nmo_status_t status = nmo_lua_behavior_check_active_edit_handle(state, 1, &handle);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid script edit handle");
    }

    owner_behavior_id = (nmo_object_id_t)luaL_checkinteger(state, 2);
    status = nmo_lua_behavior_parse_parameter_kind(state, 3, &kind);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid parameter kind");
    }
    status = nmo_lua_behavior_parse_guid_arg(state, 4, &type_guid);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid parameter type GUID");
    }
    name = luaL_checkstring(state, 5);

    status = nmo_edit_plan_add_parameter(handle->plan,
                                         owner_behavior_id,
                                         kind,
                                         type_guid,
                                         name);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to add parameter");
    }
    return nmo_lua_behavior_push_pending_handle(
        state, handle->plan, NMO_EDIT_OP_ADD_PARAMETER);
}

static int nmo_lua_behavior_set_parameter_value(lua_State *state)
{
    nmo_lua_script_edit_tx_handle_data_t *handle = NULL;
    nmo_lua_behavior_pending_ref_t parameter = {0};
    const char *value_text = NULL;
    nmo_parameter_write_options_t options;
    bool has_options = false;
    nmo_status_t status = nmo_lua_behavior_check_active_edit_handle(state, 1, &handle);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid script edit handle");
    }

    status = nmo_lua_behavior_parse_object_ref(state, 2, false, &parameter);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid parameter reference");
    }
    value_text = luaL_checkstring(state, 3);
    int option_rc = nmo_lua_parse_parameter_write_options(
        state, 4, &options, &has_options);
    if (option_rc != 0) {
        return option_rc;
    }
    nmo_edit_handle_ref_t parameter_ref =
        nmo_lua_behavior_edit_handle_ref(&parameter);
    status = nmo_edit_plan_add_set_parameter_value(
        handle->plan,
        parameter.id,
        parameter.has_ref ? &parameter_ref : NULL,
        value_text,
        has_options ? &options : NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to set parameter value");
    }
    return 0;
}

static int nmo_lua_behavior_set_parameter_bytes(lua_State *state)
{
    nmo_lua_script_edit_tx_handle_data_t *handle = NULL;
    nmo_lua_behavior_pending_ref_t parameter = {0};
    size_t byte_count = 0u;
    const char *bytes = NULL;
    nmo_parameter_write_options_t options;
    bool has_options = false;
    nmo_status_t status = nmo_lua_behavior_check_active_edit_handle(state, 1, &handle);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid script edit handle");
    }

    status = nmo_lua_behavior_parse_object_ref(state, 2, false, &parameter);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid parameter reference");
    }
    bytes = luaL_checklstring(state, 3, &byte_count);
    int option_rc = nmo_lua_parse_parameter_write_options(
        state, 4, &options, &has_options);
    if (option_rc != 0) {
        return option_rc;
    }
    nmo_edit_handle_ref_t parameter_ref =
        nmo_lua_behavior_edit_handle_ref(&parameter);
    status = nmo_edit_plan_add_set_parameter_bytes(
        handle->plan,
        parameter.id,
        parameter.has_ref ? &parameter_ref : NULL,
        (const uint8_t *)bytes,
        byte_count,
        has_options ? &options : NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to set parameter bytes");
    }
    return 0;
}

static int nmo_lua_behavior_connect_parameter(lua_State *state)
{
    nmo_lua_script_edit_tx_handle_data_t *handle = NULL;
    nmo_lua_behavior_pending_ref_t source_parameter = {0};
    nmo_lua_behavior_pending_ref_t target_parameter = {0};
    nmo_status_t status = nmo_lua_behavior_check_active_edit_handle(state, 1, &handle);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid script edit handle");
    }
    status = nmo_lua_behavior_parse_object_ref(state, 2, false, &source_parameter);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid source parameter reference");
    }
    status = nmo_lua_behavior_parse_object_ref(state, 3, false, &target_parameter);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid target parameter reference");
    }
    nmo_edit_handle_ref_t source_ref =
        nmo_lua_behavior_edit_handle_ref(&source_parameter);
    nmo_edit_handle_ref_t target_ref =
        nmo_lua_behavior_edit_handle_ref(&target_parameter);
    status = nmo_edit_plan_add_connect_parameter_ex(
        handle->plan,
        source_parameter.id,
        source_parameter.has_ref ? &source_ref : NULL,
        target_parameter.id,
        target_parameter.has_ref ? &target_ref : NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to connect parameter");
    }
    return 0;
}

static int nmo_lua_behavior_add_link(lua_State *state)
{
    nmo_lua_script_edit_tx_handle_data_t *handle = NULL;
    nmo_object_id_t parent_behavior_id = 0u;
    nmo_lua_behavior_pending_ref_t from_io = {0};
    nmo_lua_behavior_pending_ref_t to_io = {0};
    uint32_t activation_delay = 0u;
    nmo_status_t status = nmo_lua_behavior_check_active_edit_handle(state, 1, &handle);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid script edit handle");
    }
    parent_behavior_id = (nmo_object_id_t)luaL_checkinteger(state, 2);
    status = nmo_lua_behavior_parse_object_ref(state, 3, false, &from_io);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid source io reference");
    }
    status = nmo_lua_behavior_parse_object_ref(state, 4, false, &to_io);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid target io reference");
    }
    activation_delay = nmo_lua_behavior_optional_flags(state, 5, 0u);
    nmo_edit_handle_ref_t from_ref =
        nmo_lua_behavior_edit_handle_ref(&from_io);
    nmo_edit_handle_ref_t to_ref =
        nmo_lua_behavior_edit_handle_ref(&to_io);
    status = nmo_edit_plan_add_behavior_link(
        handle->plan,
        parent_behavior_id,
        from_io.id,
        from_io.has_ref ? &from_ref : NULL,
        to_io.id,
        to_io.has_ref ? &to_ref : NULL,
        activation_delay);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to add link");
    }
    return nmo_lua_behavior_push_pending_handle(
        state, handle->plan, NMO_EDIT_OP_ADD_BEHAVIOR_LINK);
}

static int nmo_lua_behavior_add_operation(lua_State *state)
{
    nmo_lua_script_edit_tx_handle_data_t *handle = NULL;
    nmo_object_id_t parent_behavior_id = 0u;
    nmo_guid_t operation_guid = NMO_GUID_NULL;
    nmo_lua_behavior_pending_ref_t in1 = {0};
    nmo_lua_behavior_pending_ref_t in2 = {0};
    nmo_lua_behavior_pending_ref_t out = {0};
    nmo_status_t status = nmo_lua_behavior_check_active_edit_handle(state, 1, &handle);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid script edit handle");
    }
    parent_behavior_id = (nmo_object_id_t)luaL_checkinteger(state, 2);
    status = nmo_lua_behavior_parse_guid_arg(state, 3, &operation_guid);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid operation GUID");
    }
    status = nmo_lua_behavior_parse_object_ref(state, 4, true, &in1);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid first input parameter reference");
    }
    status = nmo_lua_behavior_parse_object_ref(state, 5, true, &in2);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid second input parameter reference");
    }
    status = nmo_lua_behavior_parse_object_ref(state, 6, true, &out);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid output parameter reference");
    }
    nmo_edit_handle_ref_t in1_ref =
        nmo_lua_behavior_edit_handle_ref(&in1);
    nmo_edit_handle_ref_t in2_ref =
        nmo_lua_behavior_edit_handle_ref(&in2);
    nmo_edit_handle_ref_t out_ref =
        nmo_lua_behavior_edit_handle_ref(&out);
    status = nmo_edit_plan_add_operation(
        handle->plan,
        parent_behavior_id,
        operation_guid,
        in1.id,
        in1.has_ref ? &in1_ref : NULL,
        in2.id,
        in2.has_ref ? &in2_ref : NULL,
        out.id,
        out.has_ref ? &out_ref : NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to add operation");
    }
    return nmo_lua_behavior_push_pending_handle(
        state, handle->plan, NMO_EDIT_OP_ADD_OPERATION);
}

static int nmo_lua_behavior_rewire_operation(lua_State *state)
{
    nmo_lua_script_edit_tx_handle_data_t *handle = NULL;
    nmo_object_id_t operation_id = 0u;
    uint32_t slot_flags = 0u;
    nmo_object_id_t in1_parameter_id = 0u;
    nmo_object_id_t in2_parameter_id = 0u;
    nmo_object_id_t out_parameter_id = 0u;
    nmo_status_t status = nmo_lua_behavior_check_active_edit_handle(state, 1, &handle);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid script edit handle");
    }
    operation_id = (nmo_object_id_t)luaL_checkinteger(state, 2);
    slot_flags = (uint32_t)luaL_checkinteger(state, 3);
    in1_parameter_id = nmo_lua_behavior_optional_object_id(state, 4);
    in2_parameter_id = nmo_lua_behavior_optional_object_id(state, 5);
    out_parameter_id = nmo_lua_behavior_optional_object_id(state, 6);
    status = nmo_edit_plan_add_rewire_operation(handle->plan,
                                                operation_id,
                                                slot_flags,
                                                in1_parameter_id,
                                                NULL,
                                                in2_parameter_id,
                                                NULL,
                                                out_parameter_id,
                                                NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to rewire operation");
    }
    return 0;
}

void nmo_lua_behavior_push_validation_flags(lua_State *state)
{
    static const nmo_lua_integer_entry_t entries[] = {
        { "references", (lua_Integer)NMO_SCRIPT_EDIT_VALIDATE_REFERENCES },
        { "behavior_index", (lua_Integer)NMO_SCRIPT_EDIT_VALIDATE_BEHAVIOR_INDEX },
        { "interface", (lua_Integer)NMO_SCRIPT_EDIT_VALIDATE_INTERFACE },
        { "roundtrip_ready", (lua_Integer)NMO_SCRIPT_EDIT_VALIDATE_ROUNDTRIP_READY },
    };
    nmo_lua_push_integer_table(state, entries, sizeof(entries) / sizeof(entries[0]));
}

void nmo_lua_behavior_push_operation_slot_flags(lua_State *state)
{
    static const nmo_lua_integer_entry_t entries[] = {
        { "in1", (lua_Integer)NMO_SCRIPT_EDIT_OP_SLOT_IN1 },
        { "in2", (lua_Integer)NMO_SCRIPT_EDIT_OP_SLOT_IN2 },
        { "out", (lua_Integer)NMO_SCRIPT_EDIT_OP_SLOT_OUT },
    };
    nmo_lua_push_integer_table(state, entries, sizeof(entries) / sizeof(entries[0]));
}

const nmo_lua_function_entry_t *nmo_lua_behavior_edit_functions(
    size_t *out_count)
{
    static const nmo_lua_function_entry_t edit_functions[] = {
        { "begin_edit", nmo_lua_behavior_begin_edit },
        { "validate", nmo_lua_behavior_validate },
        { "commit", nmo_lua_behavior_commit },
        { "mark", nmo_lua_behavior_mark },
        { "validate_interface_refs", nmo_lua_behavior_validate_interface_refs },
        { "apply_interface_policy", nmo_lua_behavior_apply_interface_policy },
        { "add_node", nmo_lua_behavior_add_node },
        { "remove_node", nmo_lua_behavior_remove_node },
        { "add_io", nmo_lua_behavior_add_io },
        { "rename_io", nmo_lua_behavior_rename_io },
        { "remove_io", nmo_lua_behavior_remove_io },
        { "add_parameter", nmo_lua_behavior_add_parameter },
        { "set_parameter_value", nmo_lua_behavior_set_parameter_value },
        { "set_parameter_bytes", nmo_lua_behavior_set_parameter_bytes },
        { "connect_parameter", nmo_lua_behavior_connect_parameter },
        { "disconnect_parameter", nmo_lua_behavior_disconnect_parameter },
        { "remove_parameter", nmo_lua_behavior_remove_parameter },
        { "add_link", nmo_lua_behavior_add_link },
        { "rewire_link", nmo_lua_behavior_rewire_link },
        { "set_link_delay", nmo_lua_behavior_set_link_delay },
        { "remove_link", nmo_lua_behavior_remove_link },
        { "add_operation", nmo_lua_behavior_add_operation },
        { "rewire_operation", nmo_lua_behavior_rewire_operation },
        { "remove_operation", nmo_lua_behavior_remove_operation },
        { "report", nmo_lua_behavior_report },
        { "rollback", nmo_lua_behavior_rollback },
    };
    if (out_count != NULL) {
        *out_count = sizeof(edit_functions) / sizeof(edit_functions[0]);
    }
    return edit_functions;
}
