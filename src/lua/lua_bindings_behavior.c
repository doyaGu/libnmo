#include "lua_bindings_behavior_internal.h"

#include "behavior/nmo_behavior_analyze.h"
#include "behavior/nmo_behavior_query.h"
#include "behavior/nmo_behavior_view.h"
#include "core/nmo_error.h"
#include "edit/nmo_behavior_execute.h"
#include "lua/nmo_lua_behavior.h"

#include "lauxlib.h"

#include <stdlib.h>
#include <string.h>

typedef struct nmo_lua_dump_buffer {
    char *data;
    size_t size;
    size_t capacity;
} nmo_lua_dump_buffer_t;

typedef struct nmo_lua_behavior_execute_action {
    char *dumped_chunk;
    size_t dumped_size;
    nmo_edit_report_t *edit_report;
    bool dry_run;
    uint32_t validation_flags;
} nmo_lua_behavior_execute_action_t;

static nmo_status_t nmo_lua_behavior_query_count_scripts(
    nmo_document_t *document,
    size_t *out_count)
{
    return document != NULL && out_count != NULL
        ? nmo_behavior_query_count_scripts(document, out_count)
        : NMO_ERR_INVALID_ARGUMENT;
}

static nmo_status_t nmo_lua_behavior_query_script_at(
    nmo_document_t *document,
    size_t index,
    nmo_behavior_script_view_t *out_view)
{
    return document != NULL && out_view != NULL
        ? nmo_behavior_query_script_at(document, index, out_view)
        : NMO_ERR_INVALID_ARGUMENT;
}

static nmo_status_t nmo_lua_behavior_query_script_from_id(
    nmo_document_t *document,
    nmo_object_id_t script_id,
    nmo_behavior_script_view_t *out_view)
{
    return document != NULL && out_view != NULL
        ? nmo_behavior_query_script_from_script_id(document, script_id, out_view)
        : NMO_ERR_INVALID_ARGUMENT;
}

static const char *nmo_lua_behavior_step_kind_name(
    nmo_behavior_trace_step_kind_t kind)
{
    switch (kind) {
        case NMO_BEHAVIOR_TRACE_STEP_KIND_SHARED_SOURCE:
            return "shared_source";
        case NMO_BEHAVIOR_TRACE_STEP_KIND_DIRECT_SOURCE:
            return "direct_source";
        case NMO_BEHAVIOR_TRACE_STEP_KIND_START:
        default:
            return "start";
    }
}

static void nmo_lua_behavior_push_trace_chain_view(
    lua_State *state,
    const nmo_behavior_trace_chain_view_t *view)
{
    lua_createtable(state, (int)view->step_count, 0);
    for (size_t i = 0u; i < view->step_count; ++i) {
        lua_createtable(state, 0, 4);
        nmo_lua_set_integer_field(state, "id", (lua_Integer)view->steps[i].id);
        lua_pushstring(state,
                       nmo_lua_behavior_step_kind_name(view->steps[i].step_kind));
        lua_setfield(state, -2, "step_type");
        nmo_lua_set_integer_field(
            state, "owner_id", (lua_Integer)view->steps[i].owner_id);
        nmo_lua_set_integer_field(
            state, "class_id", (lua_Integer)view->steps[i].class_id);
        lua_rawseti(state, -2, (lua_Integer)i + 1);
    }
}

static void nmo_lua_behavior_push_script_tree_view(
    lua_State *state,
    const nmo_behavior_tree_view_t *view)
{
    lua_createtable(state, (int)view->node_count, 0);
    for (size_t i = 0u; i < view->node_count; ++i) {
        lua_createtable(state, 0, 5);
        nmo_lua_set_integer_field(
            state, "behavior_id", (lua_Integer)view->nodes[i].behavior_id);
        nmo_lua_set_integer_field(
            state, "depth", (lua_Integer)view->nodes[i].depth);
        nmo_lua_set_boolean_field(
            state, "is_building_block", view->nodes[i].is_building_block);
        nmo_lua_set_optional_string_field(state, "name", view->nodes[i].name);
        nmo_lua_set_integer_field(
            state, "class_id", (lua_Integer)view->nodes[i].class_id);
        lua_rawseti(state, -2, (lua_Integer)i + 1);
    }
}

static void nmo_lua_behavior_reset_empty_edit_report(
    nmo_edit_report_t *report,
    bool dry_run)
{
    if (report == NULL) {
        return;
    }
    nmo_edit_report_dispose(report);
    (void)nmo_edit_report_init(report);
    report->ok = true;
    report->dry_run = dry_run;
    report->status = NMO_OK;
    report->validation.final_status = NMO_OK;
}

static void nmo_lua_behavior_move_edit_report(
    nmo_edit_report_t *dst,
    nmo_edit_report_t *src)
{
    if (dst == NULL || src == NULL) {
        return;
    }
    nmo_edit_report_dispose(dst);
    *dst = *src;
    memset(src, 0, sizeof(*src));
}

static int nmo_lua_behavior_traceback(lua_State *state)
{
    const char *message = lua_tostring(state, 1);
    if (message == NULL) {
        if (!lua_isnoneornil(state, 1) && luaL_callmeta(state, 1, "__tostring")) {
            message = lua_tostring(state, -1);
        } else {
            lua_pushliteral(state, "(error object is not a string)");
            message = lua_tostring(state, -1);
        }
    }

    luaL_traceback(state, state, message, 1);
    return 1;
}

static int nmo_lua_behavior_dump_writer(lua_State *state,
                                        const void *chunk,
                                        size_t size,
                                        void *user_data)
{
    nmo_lua_dump_buffer_t *buffer = (nmo_lua_dump_buffer_t *)user_data;
    size_t required = 0u;
    char *new_data = NULL;

    (void)state;

    if (buffer == NULL || (chunk == NULL && size != 0u)) {
        return 1;
    }

    required = buffer->size + size;
    if (required > buffer->capacity) {
        size_t new_capacity = buffer->capacity == 0u ? 256u : buffer->capacity;
        while (new_capacity < required) {
            new_capacity *= 2u;
        }

        new_data = (char *)realloc(buffer->data, new_capacity);
        if (new_data == NULL) {
            return 1;
        }
        buffer->data = new_data;
        buffer->capacity = new_capacity;
    }

    if (size != 0u) {
        memcpy(buffer->data + buffer->size, chunk, size);
        buffer->size += size;
    }
    return 0;
}

static void nmo_lua_behavior_dump_buffer_clear(nmo_lua_dump_buffer_t *buffer)
{
    if (buffer != NULL) {
        free(buffer->data);
        buffer->data = NULL;
        buffer->size = 0u;
        buffer->capacity = 0u;
    }
}

static nmo_status_t nmo_lua_behavior_execute_lua_callback(
    nmo_behavior_execution_t *executor,
    const nmo_lua_behavior_execute_action_t *action)
{
    lua_State *state = NULL;
    int traceback_index = 0;
    nmo_context_t *context = NULL;
    nmo_lua_runtime_t *runtime = NULL;
    nmo_document_t *document = NULL;
    nmo_script_edit_tx_t *tx = NULL;
    nmo_lua_handle_scope_t *context_scope = NULL;
    nmo_lua_handle_scope_t *document_scope = NULL;
    nmo_lua_handle_scope_t *runtime_scope = NULL;
    nmo_lua_handle_scope_t *tx_scope = NULL;
    nmo_lua_script_edit_tx_handle_data_t tx_data = {0};
    nmo_edit_plan_t *callback_plan = NULL;
    nmo_status_t status = NMO_OK;

    if (executor == NULL || action == NULL || action->dumped_chunk == NULL ||
        action->dumped_size == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Lua executor callback requires dumped Lua bytecode");
    }

    state = nmo_lua_runtime_state(nmo_behavior_execution_lua_runtime(executor));
    if (state == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Behavior execution has no active Lua state");
    }
    context = nmo_behavior_execution_context(executor);
    runtime = nmo_behavior_execution_lua_runtime(executor);
    document = nmo_behavior_execution_document(executor);
    tx = nmo_behavior_execution_transaction(executor);
    if (context == NULL || runtime == NULL ||
        document == NULL || tx == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Script executor callback is missing active state");
    }

    lua_settop(state, 0);
    lua_pushcfunction(state, nmo_lua_behavior_traceback);
    traceback_index = lua_gettop(state);

    if (luaL_loadbuffer(state,
                        action->dumped_chunk,
                        action->dumped_size,
                        "behavior.execute") != LUA_OK) {
        const char *message = lua_tostring(state, -1);
        NMO_RETURN_ERROR(NMO_ERR_VALIDATION_FAILED, NMO_SEVERITY_ERROR,
                         "Lua executor callback load failed: %s",
                         message != NULL ? message : "unknown load error");
    }

    context_scope = nmo_lua_handle_scope_create();
    document_scope = nmo_lua_handle_scope_create();
    runtime_scope = nmo_lua_handle_scope_create();
    tx_scope = nmo_lua_handle_scope_create();
    if (context_scope == NULL || document_scope == NULL || runtime_scope == NULL ||
        tx_scope == NULL) {
        lua_settop(state, 0);
        status = NMO_ERR_NOMEM;
        goto cleanup;
    }

    status = nmo_lua_push_borrowed_handle(state,
                                          &NMO_LUA_CONTEXT_HANDLE_DESCRIPTOR,
                                          context,
                                          context_scope,
                                          NULL);
    if (status != NMO_OK) {
        lua_settop(state, 0);
        goto cleanup;
    }
    status = nmo_lua_push_borrowed_handle(state,
                                          &NMO_LUA_DOCUMENT_HANDLE_DESCRIPTOR,
                                          document,
                                          document_scope,
                                          context_scope);
    if (status != NMO_OK) {
        lua_settop(state, 0);
        goto cleanup;
    }
    status = nmo_lua_push_borrowed_handle(state,
                                          &NMO_LUA_RUNTIME_HANDLE_DESCRIPTOR,
                                          runtime,
                                          runtime_scope,
                                          document_scope);
    if (status != NMO_OK) {
        lua_settop(state, 0);
        goto cleanup;
    }
    status = nmo_edit_plan_create(&callback_plan);
    if (status != NMO_OK) {
        lua_settop(state, 0);
        goto cleanup;
    }
    tx_data.tx = tx;
    tx_data.document = document;
    tx_data.plan = callback_plan;
    tx_data.finished = false;
    tx_data.dry_run_report = action->dry_run;
    tx_data.validation_flags = action->validation_flags;
    status = nmo_lua_push_borrowed_handle(state,
                                          &NMO_LUA_SCRIPT_EDIT_TX_HANDLE_DESCRIPTOR,
                                          &tx_data,
                                          tx_scope,
                                          document_scope);
    if (status != NMO_OK) {
        lua_settop(state, 0);
        goto cleanup;
    }

    if (lua_pcall(state, 4, 0, traceback_index) != LUA_OK) {
        const char *message = lua_tostring(state, -1);
        lua_settop(state, 0);
        status = NMO_ERR_VALIDATION_FAILED;
        NMO_SET_LAST_ERROR(status, NMO_SEVERITY_ERROR,
                           "Lua executor callback failed: %s",
                           message != NULL ? message : "unknown execution error");
        goto cleanup;
    }

    lua_settop(state, 0);
    if (tx_data.executed) {
        if (action->edit_report != NULL) {
            if (tx_data.has_report) {
                nmo_lua_behavior_move_edit_report(
                    action->edit_report, &tx_data.report);
                tx_data.has_report = false;
            } else {
                nmo_lua_behavior_reset_empty_edit_report(
                    action->edit_report, action->dry_run);
            }
        }
        status = NMO_OK;
    } else {
        nmo_edit_executor_options_t edit_options =
            nmo_edit_executor_options_default();
        edit_options.dry_run = action->dry_run;
        edit_options.validation_flags = action->validation_flags;
        status = nmo_edit_executor_execute_transaction(
            tx, callback_plan, &edit_options, action->edit_report);
    }

cleanup:
    if (tx_data.has_report) {
        nmo_edit_report_dispose(&tx_data.report);
        tx_data.has_report = false;
    }
    if (callback_plan != NULL && callback_plan == tx_data.plan) {
        nmo_edit_plan_destroy(callback_plan);
    }
    if (tx_scope != NULL) {
        nmo_lua_handle_scope_invalidate(tx_scope);
        nmo_lua_handle_scope_release(tx_scope);
    }
    if (runtime_scope != NULL) {
        nmo_lua_handle_scope_invalidate(runtime_scope);
        nmo_lua_handle_scope_release(runtime_scope);
    }
    if (document_scope != NULL) {
        nmo_lua_handle_scope_invalidate(document_scope);
        nmo_lua_handle_scope_release(document_scope);
    }
    if (context_scope != NULL) {
        nmo_lua_handle_scope_invalidate(context_scope);
        nmo_lua_handle_scope_release(context_scope);
    }
    return status;
}

static nmo_status_t nmo_lua_behavior_execute_action_fn(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    return nmo_lua_behavior_execute_lua_callback(
        executor, (const nmo_lua_behavior_execute_action_t *)user_data);
}

static int nmo_lua_behavior_script_count(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    size_t count = 0u;
    status = nmo_lua_behavior_query_count_scripts(document, &count);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to count scripts");
    }

    lua_pushinteger(state, (lua_Integer)count);
    return 1;
}

static int nmo_lua_behavior_script_at(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    lua_Integer lua_index = luaL_checkinteger(state, 2);
    if (lua_index < 1) {
        return luaL_error(state, "script index must be 1-based");
    }

    nmo_behavior_script_view_t view = {0};
    status = nmo_lua_behavior_query_script_at(document, (size_t)(lua_index - 1), &view);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to inspect script");
    }

    nmo_lua_push_behavior_script_view(state, &view);
    return 1;
}

static int nmo_lua_behavior_script_from_id(lua_State *state)
{
    nmo_document_t *document = NULL;
    size_t count = 0u;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    nmo_object_id_t script_id = (nmo_object_id_t)luaL_checkinteger(state, 2);
    nmo_behavior_script_view_t view = {0};
    status = nmo_lua_behavior_query_script_from_id(document, script_id, &view);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK && script_id != 0u) {
        status = nmo_lua_behavior_query_count_scripts(document, &count);
        if (status != NMO_OK) {
            return nmo_lua_raise_last_error(state, status, "Failed to inspect script");
        }

        for (size_t index = 0u; index < count; ++index) {
            status = nmo_lua_behavior_query_script_at(document, index, &view);
            if (status != NMO_OK) {
                return nmo_lua_raise_last_error(state, status, "Failed to inspect script");
            }
            if (view.script_id == script_id) {
                status = NMO_OK;
                break;
            }
        }
    }
    if (status == NMO_ERR_NOT_FOUND || (status == NMO_OK && view.script_id != script_id)) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to inspect script");
    }

    nmo_lua_push_behavior_script_view(state, &view);
    return 1;
}

static int nmo_lua_behavior_view(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    nmo_object_id_t behavior_id = (nmo_object_id_t)luaL_checkinteger(state, 2);
    nmo_behavior_view_t view = {0};
    status = nmo_behavior_view_from_behavior(document, behavior_id, &view);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to inspect behavior");
    }

    nmo_lua_push_behavior_view(state, &view);
    return 1;
}

static int nmo_lua_behavior_inspect(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_object_id_t behavior_id = 0u;
    uint32_t boundary_depth = UINT32_MAX;
    uint32_t tree_depth = UINT32_MAX;
    nmo_behavior_view_t behavior_view = {0};
    nmo_behavior_boundary_view_t boundary_view = {0};
    nmo_behavior_tree_view_t tree_view = {0};
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    behavior_id = (nmo_object_id_t)luaL_checkinteger(state, 2);
    if (!lua_isnoneornil(state, 3)) {
        boundary_depth = (uint32_t)luaL_checkinteger(state, 3);
    }
    if (!lua_isnoneornil(state, 4)) {
        tree_depth = (uint32_t)luaL_checkinteger(state, 4);
    }

    status = nmo_behavior_view_from_behavior(document, behavior_id, &behavior_view);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to inspect behavior");
    }

    status = nmo_behavior_view_describe_boundary(document,
                                                 behavior_id,
                                                 boundary_depth,
                                                 &boundary_view);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to inspect behavior boundary");
    }

    memset(&tree_view, 0, sizeof(tree_view));
    status = nmo_behavior_trace_script_tree(
        document, behavior_id, tree_depth, &tree_view);
    if (status != NMO_OK) {
        nmo_behavior_tree_view_destroy(&tree_view);
        return nmo_lua_raise_last_error(state, status, "Failed to inspect script tree");
    }

    lua_createtable(state, 0, 4);
    nmo_lua_push_behavior_view(state, &behavior_view);
    lua_setfield(state, -2, "view");
    nmo_lua_push_behavior_boundary_view(state, &boundary_view);
    lua_setfield(state, -2, "boundary");
    if (behavior_view.interface_available) {
        nmo_lua_push_interface_view(state, &behavior_view.interface_view);
    } else {
        lua_pushnil(state);
    }
    lua_setfield(state, -2, "interface");
    nmo_lua_behavior_push_script_tree_view(state, &tree_view);
    lua_setfield(state, -2, "tree");
    nmo_behavior_tree_view_destroy(&tree_view);
    return 1;
}

static int nmo_lua_behavior_execute(lua_State *state)
{
    const char *input_path = NULL;
    const char *output_path = NULL;
    nmo_behavior_execute_options_t options = nmo_behavior_execute_options_default();
    nmo_edit_report_t edit_report;
    bool edit_report_init = false;
    nmo_context_t *context = NULL;
    nmo_lua_behavior_execute_action_t action = {0};
    nmo_lua_dump_buffer_t dump_buffer = {0};
    nmo_status_t status = NMO_OK;

    input_path = luaL_checkstring(state, 1);
    if (!lua_isnoneornil(state, 2)) {
        output_path = luaL_checkstring(state, 2);
    }
    if (!lua_isnoneornil(state, 3)) {
        if (!lua_istable(state, 3)) {
            return luaL_error(state, "executor options must be a table");
        }

        lua_getfield(state, 3, "label");
        if (!lua_isnoneornil(state, -1)) {
            options.label = luaL_checkstring(state, -1);
        }
        lua_pop(state, 1);

        lua_getfield(state, 3, "dry_run");
        if (!lua_isnoneornil(state, -1)) {
            options.dry_run = lua_toboolean(state, -1) != 0;
        }
        lua_pop(state, 1);

        lua_getfield(state, 3, "validation_flags");
        if (!lua_isnoneornil(state, -1)) {
            options.validation_flags = (uint32_t)luaL_checkinteger(state, -1);
        }
        lua_pop(state, 1);
    }

    luaL_checktype(state, 4, LUA_TFUNCTION);
    if (lua_iscfunction(state, 4)) {
        return luaL_error(state, "behavior.execute callback must be a Lua function");
    }

    lua_pushvalue(state, 4);
    if (lua_dump(state, nmo_lua_behavior_dump_writer, &dump_buffer, 0) != 0) {
        lua_pop(state, 1);
        nmo_lua_behavior_dump_buffer_clear(&dump_buffer);
        return nmo_lua_raise_last_error(state,
                                        NMO_ERR_VALIDATION_FAILED,
                                        "Failed to serialize executor callback");
    }
    lua_pop(state, 1);

    action.dumped_chunk = dump_buffer.data;
    action.dumped_size = dump_buffer.size;
    action.dry_run = options.dry_run;
    action.validation_flags = options.validation_flags;

    status = nmo_edit_report_init(&edit_report);
    if (status != NMO_OK) {
        nmo_lua_behavior_dump_buffer_clear(&dump_buffer);
        return nmo_lua_raise_last_error(state, status, "Failed to create edit report");
    }
    edit_report_init = true;
    action.edit_report = &edit_report;

    context = nmo_context_create(NULL);
    if (context == NULL) {
        nmo_edit_report_dispose(&edit_report);
        nmo_lua_behavior_dump_buffer_clear(&dump_buffer);
        return nmo_lua_raise_last_error(state, NMO_ERR_NOMEM, "Failed to create executor context");
    }

    status = nmo_behavior_execute(context,
                                  input_path,
                                  output_path,
                                  &options,
                                  nmo_lua_behavior_execute_action_fn,
                                  &action,
                                  NULL);
    nmo_context_release(context);
    nmo_lua_behavior_dump_buffer_clear(&dump_buffer);
    if (status != NMO_OK) {
        if (edit_report_init) {
            nmo_edit_report_dispose(&edit_report);
        }
        return nmo_lua_raise_last_error(state, status, "Lua behavior executor failed");
    }
    if (!options.dry_run && output_path != NULL && edit_report.output_path == NULL) {
        (void)nmo_edit_report_set_output_path(&edit_report, output_path);
    }

    nmo_lua_push_edit_report(state, &edit_report);
    nmo_edit_report_dispose(&edit_report);
    return 1;
}

static int nmo_lua_behavior_describe_boundary(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    nmo_object_id_t behavior_id = (nmo_object_id_t)luaL_checkinteger(state, 2);
    uint32_t max_depth = UINT32_MAX;
    if (!lua_isnoneornil(state, 3)) {
        max_depth = (uint32_t)luaL_checkinteger(state, 3);
    }

    nmo_behavior_boundary_view_t view = {0};
    status = nmo_behavior_view_describe_boundary(document, behavior_id, max_depth, &view);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Failed to inspect behavior boundary");
    }

    nmo_lua_push_behavior_boundary_view(state, &view);
    return 1;
}

static int nmo_lua_behavior_trace_parameter_chain(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_object_id_t parameter_id = 0u;
    uint32_t max_depth = 32u;
    nmo_behavior_trace_chain_view_t view;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    parameter_id = (nmo_object_id_t)luaL_checkinteger(state, 2);
    if (!lua_isnoneornil(state, 3)) {
        max_depth = (uint32_t)luaL_checkinteger(state, 3);
    }

    memset(&view, 0, sizeof(view));
    status = nmo_behavior_trace_parameter_chain(document, parameter_id, max_depth, &view);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        nmo_behavior_trace_chain_view_destroy(&view);
        return nmo_lua_raise_last_error(state, status, "Failed to trace parameter chain");
    }

    nmo_lua_behavior_push_trace_chain_view(state, &view);
    nmo_behavior_trace_chain_view_destroy(&view);
    return 1;
}

static int nmo_lua_behavior_script_tree(lua_State *state)
{
    nmo_document_t *document = NULL;
    nmo_object_id_t root_behavior_id = 0u;
    uint32_t max_depth = UINT32_MAX;
    nmo_behavior_tree_view_t view;
    nmo_status_t status =
        nmo_lua_check_document_handle(state, 1, &document, NULL);
    if (status != NMO_OK) {
        return nmo_lua_raise_last_error(state, status, "Invalid document handle");
    }

    root_behavior_id = (nmo_object_id_t)luaL_checkinteger(state, 2);
    if (!lua_isnoneornil(state, 3)) {
        max_depth = (uint32_t)luaL_checkinteger(state, 3);
    }

    memset(&view, 0, sizeof(view));
    status = nmo_behavior_trace_script_tree(document, root_behavior_id, max_depth, &view);
    if (status == NMO_ERR_NOT_FOUND) {
        lua_pushnil(state);
        return 1;
    }
    if (status != NMO_OK) {
        nmo_behavior_tree_view_destroy(&view);
        return nmo_lua_raise_last_error(state, status, "Failed to inspect script tree");
    }

    nmo_lua_behavior_push_script_tree_view(state, &view);
    nmo_behavior_tree_view_destroy(&view);
    return 1;
}

static int nmo_lua_open_behavior_module(lua_State *state)
{
    static const nmo_lua_function_entry_t query_functions[] = {
        { "script_count", nmo_lua_behavior_script_count },
        { "script_at", nmo_lua_behavior_script_at },
        { "script_from_id", nmo_lua_behavior_script_from_id },
        { "view", nmo_lua_behavior_view },
        { "inspect", nmo_lua_behavior_inspect },
        { "describe_boundary", nmo_lua_behavior_describe_boundary },
        { "trace_parameter_chain", nmo_lua_behavior_trace_parameter_chain },
        { "script_tree", nmo_lua_behavior_script_tree },
        { "execute", nmo_lua_behavior_execute },
    };
    const size_t query_count =
        sizeof(query_functions) / sizeof(query_functions[0]);
    size_t edit_count = 0u;
    size_t graph_count = 0u;
    const nmo_lua_function_entry_t *edit_functions =
        nmo_lua_behavior_edit_functions(&edit_count);
    const nmo_lua_function_entry_t *graph_functions =
        nmo_lua_behavior_graph_functions(&graph_count);

    lua_createtable(state, 0, (int)(query_count + edit_count + 5u));
    nmo_lua_set_functions(state, query_functions, query_count);
    nmo_lua_set_functions(state, edit_functions, edit_count);

    lua_createtable(state, 0, (int)graph_count);
    nmo_lua_set_functions(state, graph_functions, graph_count);
    lua_setfield(state, -2, "graph");

    nmo_lua_behavior_push_validation_flags(state);
    lua_setfield(state, -2, "validation_flags");

    nmo_lua_behavior_push_operation_slot_flags(state);
    lua_setfield(state, -2, "operation_slot_flags");

    nmo_lua_behavior_push_graph_handle_kinds(state);
    lua_setfield(state, -2, "graph_handle_kinds");

    nmo_lua_behavior_push_graph_op_kinds(state);
    lua_setfield(state, -2, "graph_op_kinds");

    return 1;
}

nmo_status_t nmo_lua_register_behavior_bindings(nmo_lua_runtime_t *runtime)
{
    const nmo_lua_module_t module = {
        .name = "nmo.behavior",
        .open_fn = nmo_lua_open_behavior_module
    };

    return nmo_lua_runtime_register_module(runtime, &module);
}
