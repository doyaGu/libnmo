/**
 * @file nmo_cmd_script_run.c
 * @brief nmo script run: run a Lua script against a file through the behavior execution.
 */

#include "nmo_cmd_script_internal.h"

#include "edit/nmo_edit_plan_json.h"
#include "../nmo_patch_anchor.h"
#include "io/nmo_txn.h"
#include "lua/nmo_lua_script.h"
#include "behavior/nmo_script_model.h"

typedef struct script_run_args {
    const char *script_path;
    const char *input_path;
    const char *output_path;
    const char *emit_patch_path;
    const char *const *script_args; /* after "--": the script's arg[1]... */
    size_t script_arg_count;
    bool dry_run;
    nmo_behavior_execution_t *execution;
    nmo_edit_plan_t *pending_plan;
    nmo_lua_handle_scope_t *plan_scope; /* the nmo.plan handles of exec.plan() */
    nmo_edit_report_t edit_report;      /* every pass's, merged */
    bool edit_report_ready;
    size_t pass_count;                  /* plans run so far (exec.commit() and the end) */
    nmo_patch_anchor_base_t *anchor_base; /* --emit-patch: the input before the first pass */
    yyjson_mut_doc *patch_doc;          /* --emit-patch: the passes' steps, joined */
    char *pending_patch_json;           /* --emit-patch: serialized patch staged until save */
    nmo_cli_global_opts_t file_global;  /* exec.open(): how other files are opened */
    nmo_lua_handle_scope_t *file_scope; /* the m.file handles of the run's models */
    nmo_cmd_ctx_t **opened;             /* exec.open()'s files, open until the run ends */
    size_t opened_count;
} script_run_args_t;

/* The registry key of exec.open()'s models by path */
static const char script_run_opened_key[] = "nmo.script_run.opened";

static script_run_args_t *g_script_run_args = NULL;

/* The end of the run: its models' file handles go stale */
static void script_run_end_files(script_run_args_t *args)
{
    if (args->file_scope != NULL) {
        nmo_lua_handle_scope_invalidate(args->file_scope);
        nmo_lua_handle_scope_release(args->file_scope);
        args->file_scope = NULL;
    }
}

/* The end of the command: exec.open()'s files close (after the run's error,
   if any, is reported: closing them sets the last error) */
static void script_run_close_files(script_run_args_t *args)
{
    script_run_end_files(args);
    for (size_t i = 0; i < args->opened_count; i++) {
        nmo_cmd_ctx_done(args->opened[i], 0);
        free(args->opened[i]);
    }
    free(args->opened);
    args->opened = NULL;
    args->opened_count = 0u;
}

static void script_run_reset_args(script_run_args_t *args)
{
    if (args == NULL) {
        return;
    }
    script_run_close_files(args);

    nmo_edit_plan_destroy(args->pending_plan);
    if (args->edit_report_ready) {
        nmo_edit_report_dispose(&args->edit_report);
    }
    nmo_patch_anchor_base_free(args->anchor_base);
    args->anchor_base = NULL;
    yyjson_mut_doc_free(args->patch_doc);
    args->patch_doc = NULL;
    free(args->pending_patch_json);
    args->pending_patch_json = NULL;
    args->pass_count = 0u;

    args->execution = NULL;
    args->pending_plan = NULL;
    args->edit_report_ready = false;
}

static script_run_args_t *script_run_current_args(lua_State *state)
{
    (void)state;
    if (g_script_run_args == NULL || g_script_run_args->execution == NULL) {
        luaL_error(state, "behavior execution state is unavailable");
        return NULL;
    }
    return g_script_run_args;
}

static nmo_behavior_state_t *script_run_find_behavior_state(
    nmo_document_t *document,
    nmo_object_id_t behavior_id)
{
    nmo_object_repository_t *repo = NULL;
    nmo_object_t *object = NULL;

    if (document == NULL || behavior_id == 0u) {
        return NULL;
    }

    repo = nmo_tool_owner_repository(document);
    object = repo ? nmo_object_repository_find_by_id(repo, behavior_id) : NULL;
    if (object == NULL || nmo_object_get_class_id(object) != NMO_CID_BEHAVIOR) {
        return NULL;
    }

    return (nmo_behavior_state_t *)nmo_object_get_state(object);
}

static int script_run_lua_root_script_id(lua_State *state)
{
    script_run_args_t *args = script_run_current_args(state);
    nmo_document_t *document = nmo_behavior_execution_document(args->execution);
    nmo_behavior_script_view_t view = {0};
    nmo_status_t status = NMO_OK;

    if (document == NULL) {
        return luaL_error(state, "%s",
                          nmo_last_error_message() != NULL
                              ? nmo_last_error_message()
                              : "failed to resolve document");
    }
    status = nmo_behavior_query_script_at(document, 0u, &view);
    if (status != NMO_OK) {
        return luaL_error(state, "%s",
                          nmo_last_error_message() != NULL
                              ? nmo_last_error_message()
                              : "failed to resolve root script");
    }

    lua_pushinteger(state, (lua_Integer)view.script_id);
    return 1;
}

/* The script model of the file the script runs on, as nmo.script.model()
 * builds it: object ids in it are the ids the executor functions take. */
/* m.path, the path given, and m.name, its file name, of the model on top */
static void script_run_set_model_path(lua_State *state, const char *path)
{
    if (path == NULL) {
        return;
    }
    lua_pushstring(state, path);
    lua_setfield(state, -2, "path");
    const char *name = path;
    for (const char *p = path; *p != '\0'; p++) {
        if (*p == '/' || *p == '\\') {
            name = p + 1;
        }
    }
    lua_pushstring(state, name);
    lua_setfield(state, -2, "name");
}

static nmo_lua_handle_scope_t *script_run_file_scope(script_run_args_t *args)
{
    if (args->file_scope == NULL) {
        args->file_scope = nmo_lua_handle_scope_create();
    }
    return args->file_scope;
}

static int script_run_lua_model(lua_State *state)
{
    script_run_args_t *args = script_run_current_args(state);
    nmo_lua_handle_scope_t *scope = script_run_file_scope(args);
    if (scope == NULL) {
        return luaL_error(state, "out of memory");
    }
    nmo_status_t status = nmo_lua_push_script_model_file(
        state, nmo_behavior_execution_document(args->execution), scope);
    if (status != NMO_OK) {
        return luaL_error(state, "%s",
                          nmo_last_error_message() != NULL
                              ? nmo_last_error_message()
                              : "failed to build the script model");
    }
    script_run_set_model_path(state, args->input_path);
    return 1;
}

/* exec.open(path): the script model of another file, opened read-only until
 * the run ends (the same model for the same path), to copy from: m.path is
 * the path given, m.name its file name */
static int script_run_lua_open(lua_State *state)
{
    script_run_args_t *args = script_run_current_args(state);
    const char *path = luaL_checkstring(state, 1);
    if (lua_getfield(state, LUA_REGISTRYINDEX, script_run_opened_key) != LUA_TTABLE) {
        lua_pop(state, 1);
        lua_newtable(state);
        lua_pushvalue(state, -1);
        lua_setfield(state, LUA_REGISTRYINDEX, script_run_opened_key);
    }
    if (lua_getfield(state, -1, path) == LUA_TTABLE) {
        return 1;
    }
    lua_pop(state, 1);
    nmo_lua_handle_scope_t *scope = script_run_file_scope(args);
    nmo_cmd_ctx_t **opened = (nmo_cmd_ctx_t **)realloc(
        args->opened, (args->opened_count + 1u) * sizeof(*opened));
    if (scope == NULL || opened == NULL) {
        return luaL_error(state, "out of memory");
    }
    args->opened = opened;
    nmo_cmd_ctx_t *c = (nmo_cmd_ctx_t *)calloc(1, sizeof(*c));
    if (c == NULL) {
        return luaL_error(state, "out of memory");
    }
    if (nmo_cmd_ctx_init_with_file(c, path, &args->file_global) != NMO_CLI_EXIT_SUCCESS) {
        free(c);
        return luaL_error(state, "cannot open %s", path);
    }
    args->opened[args->opened_count++] = c;
    nmo_status_t status = nmo_lua_push_script_model_file(state, c->document, scope);
    if (status != NMO_OK) {
        return luaL_error(state, "%s: %s", path,
                          nmo_last_error_message() != NULL ? nmo_last_error_message()
                                                           : nmo_error_string(status));
    }
    script_run_set_model_path(state, path);
    lua_pushvalue(state, -1);
    lua_setfield(state, -3, path);
    return 1;
}

static nmo_status_t script_run_ensure_pending_plan(script_run_args_t *args);
static int script_run_lua_commit(lua_State *state);

/* exec.plan(): the run's plan as an nmo.plan handle; nmo.plan and the
 * executor functions add to the same steps. */
static int script_run_lua_plan(lua_State *state)
{
    script_run_args_t *args = script_run_current_args(state);
    nmo_status_t status = script_run_ensure_pending_plan(args);
    if (status == NMO_OK && args->plan_scope == NULL) {
        args->plan_scope = nmo_lua_handle_scope_create();
        status = args->plan_scope != NULL ? NMO_OK : NMO_ERR_NOMEM;
    }
    if (status == NMO_OK) {
        status = nmo_lua_push_edit_plan_borrowed(state, args->pending_plan, args->plan_scope);
    }
    if (status != NMO_OK) {
        return luaL_error(state, "cannot give the run's plan to the script");
    }
    return 1;
}

/* exec.edit(): exec.model():edit(exec.plan()) */
static int script_run_lua_edit(lua_State *state)
{
    script_run_lua_model(state);           /* model */
    lua_getfield(state, -1, "edit");       /* model, edit */
    lua_insert(state, -2);                 /* edit, model */
    script_run_lua_plan(state);            /* edit, model, plan */
    lua_call(state, 2, 1);
    /* e:commit() runs the steps so far and moves the edit to the file they made */
    lua_pushcfunction(state, script_run_lua_commit);
    lua_setfield(state, -2, "flush");
    return 1;
}

static int script_run_lua_io_at(lua_State *state)
{
    script_run_args_t *args = script_run_current_args(state);
    nmo_document_t *document = nmo_behavior_execution_document(args->execution);
    nmo_object_id_t behavior_id = (nmo_object_id_t)luaL_checkinteger(state, 1);
    const char *kind_text = luaL_checkstring(state, 2);
    lua_Integer lua_index = luaL_checkinteger(state, 3);
    const nmo_array_t *ports = NULL;
    nmo_behavior_state_t *state_data = NULL;

    if (lua_index < 1) {
        return luaL_error(state, "io index must be 1-based");
    }

    state_data = script_run_find_behavior_state(document, behavior_id);
    if (state_data == NULL) {
        return luaL_error(state, "failed to resolve behavior state");
    }

    if (strcmp(kind_text, "input") == 0) {
        ports = &state_data->inputs;
    } else if (strcmp(kind_text, "output") == 0) {
        ports = &state_data->outputs;
    } else {
        return luaL_error(state, "io kind must be 'input' or 'output'");
    }

    if ((size_t)(lua_index - 1) >= ports->count) {
        lua_pushnil(state);
        return 1;
    }

    lua_pushinteger(
        state,
        (lua_Integer)nmo_behavior_ref_array_get_id(
            ports, (size_t)(lua_index - 1)));
    return 1;
}

static int script_run_lua_interface_sub_at(lua_State *state)
{
    script_run_args_t *args = script_run_current_args(state);
    nmo_document_t *document = nmo_behavior_execution_document(args->execution);
    nmo_object_id_t behavior_id = (nmo_object_id_t)luaL_checkinteger(state, 1);
    lua_Integer lua_index = luaL_checkinteger(state, 2);
    nmo_behavior_state_t *state_data = NULL;

    if (lua_index < 1) {
        return luaL_error(state, "sub-behavior index must be 1-based");
    }

    state_data = script_run_find_behavior_state(document, behavior_id);
    if (state_data == NULL || state_data->interface_data == NULL) {
        lua_pushnil(state);
        return 1;
    }

    if ((size_t)(lua_index - 1) >= state_data->interface_data->sub_count) {
        lua_pushnil(state);
        return 1;
    }

    /* An interface loaded from a file names behaviors by the file's IDs; the other
       executor calls take runtime IDs. */
    nmo_object_id_t sub_id =
        state_data->interface_data->subs[(size_t)(lua_index - 1)].behavior_id;
    if (!state_data->interface_ids_are_runtime) {
        nmo_object_t *sub = nmo_object_repository_find_by_file_id(
            nmo_tool_owner_repository(document), sub_id);
        if (sub != NULL) {
            sub_id = nmo_object_get_id(sub);
        }
    }
    lua_pushinteger(state, (lua_Integer)sub_id);
    return 1;
}

static nmo_status_t script_run_ensure_pending_plan(script_run_args_t *args)
{
    if (args == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (args->pending_plan != NULL) {
        return NMO_OK;
    }
    return nmo_edit_plan_create(&args->pending_plan);
}

/* --emit-patch: add the pending plan's steps to the patch, their references
 * to earlier steps moved past the steps of the passes before */
static nmo_status_t script_run_patch_append(script_run_args_t *args)
{
    char *json = NULL;
    nmo_status_t status = nmo_edit_plan_manifest_json_write(
        args->pending_plan, args->input_path, args->output_path, &json);
    if (status != NMO_OK) {
        return status;
    }
    yyjson_doc *read = yyjson_read(json, strlen(json), YYJSON_READ_ALLOW_INVALID_UNICODE);
    nmo_edit_plan_manifest_json_free(json);
    if (read == NULL) {
        return NMO_ERR_NOMEM;
    }
    if (args->patch_doc == NULL) {
        args->patch_doc = yyjson_doc_mut_copy(read, NULL);
        yyjson_doc_free(read);
        return args->patch_doc != NULL ? NMO_OK : NMO_ERR_NOMEM;
    }
    yyjson_mut_val *ops = yyjson_mut_obj_get(yyjson_mut_doc_get_root(args->patch_doc), "operations");
    uint64_t offset = yyjson_mut_arr_size(ops);
    size_t index, max;
    yyjson_val *op;
    bool ok = ops != NULL;
    yyjson_arr_foreach(yyjson_obj_get(yyjson_doc_get_root(read), "operations"), index, max, op) {
        yyjson_mut_val *copy = ok ? yyjson_val_mut_copy(args->patch_doc, op) : NULL;
        ok = copy != NULL;
        size_t key_index, key_max;
        yyjson_mut_val *key, *value;
        yyjson_mut_obj_foreach(copy, key_index, key_max, key, value) {
            const char *name = yyjson_mut_get_str(key);
            size_t length = name != NULL ? strlen(name) : 0u;
            if (length > 10u && strcmp(name + length - 10u, "_operation") == 0 &&
                yyjson_mut_is_uint(value)) {
                yyjson_mut_set_uint(value, yyjson_mut_get_uint(value) + offset);
            }
        }
        ok = ok && yyjson_mut_arr_append(ops, copy);
    }
    yyjson_doc_free(read);
    return ok ? NMO_OK : NMO_ERR_NOMEM;
}

/* Run the steps the script added since the last pass, in the run's
 * transaction: the file the next exec.model() builds has them. */
static nmo_status_t script_run_flush(script_run_args_t *args)
{
    nmo_status_t status = NMO_OK;

    if (args == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (!args->edit_report_ready) {
        status = nmo_edit_report_init(&args->edit_report);
        if (status != NMO_OK) {
            return status;
        }
        args->edit_report_ready = true;
        args->edit_report.ok = true;
        args->edit_report.dry_run = args->dry_run;
        args->edit_report.status = NMO_OK;
        args->edit_report.validation.final_status = NMO_OK;
    }
    if (args->plan_scope != NULL) {
        /* the plan runs now; handles the script kept stop working */
        nmo_lua_handle_scope_invalidate(args->plan_scope);
        nmo_lua_handle_scope_release(args->plan_scope);
        args->plan_scope = NULL;
    }
    if (args->pending_plan == NULL || nmo_edit_plan_count(args->pending_plan) == 0u) {
        return NMO_OK;
    }

    nmo_document_t *document = nmo_behavior_execution_document(args->execution);
    if (args->emit_patch_path != NULL) {
        if (args->anchor_base == NULL) {
            status = nmo_patch_anchor_base_capture(document, &args->anchor_base);
        }
        if (status == NMO_OK) {
            status = script_run_patch_append(args);
        }
        if (status != NMO_OK) {
            return status;
        }
    }

    nmo_edit_report_t pass;
    status = nmo_edit_report_init(&pass);
    if (status != NMO_OK) {
        return status;
    }
    nmo_edit_executor_options_t options = nmo_edit_executor_options_default();
    options.dry_run = args->dry_run;
    options.validation_flags = 0u;
    status = nmo_edit_executor_execute_transaction(
        nmo_behavior_execution_transaction(args->execution), args->pending_plan, &options, &pass);
    if (status != NMO_OK) {
        /* why the steps were rejected, when the checks say */
        for (size_t i = 0; i < pass.semantic_risk_count; i++) {
            const nmo_behavior_semantic_risk_t *risk = &pass.semantic_risks[i];
            if (risk->severity == NMO_BEHAVIOR_SEMANTIC_RISK_REJECT) {
                fprintf(stderr, "Error: %s: %s (#%u)\n", risk->code != NULL ? risk->code : "rejected",
                        risk->message != NULL ? risk->message : "", (unsigned)risk->object_id);
            }
        }
        /* which check of the result failed */
        const nmo_edit_validation_report_t *v = &pass.validation;
        const struct { const char *name; nmo_status_t status; } checks[] = {
            {"round trip", v->roundtrip_status}, {"references", v->reference_status},
            {"behavior index", v->behavior_index_status}, {"interface", v->interface_status},
        };
        for (size_t i = 0; i < sizeof(checks) / sizeof(checks[0]); i++) {
            if (checks[i].status != NMO_OK) {
                fprintf(stderr, "Error: the edited file fails its %s check (%s)\n", checks[i].name,
                        nmo_error_string(checks[i].status));
            }
        }
        for (size_t i = 0; i < pass.operation_count; i++) {
            if (pass.operations[i].status != NMO_OK) {
                const char *why = pass.operations[i].diagnostic_message;
                if (why == NULL && nmo_last_error_message() != NULL &&
                    nmo_last_error_message()[0] != '\0') {
                    why = nmo_last_error_message(); /* the step's own error */
                }
                fprintf(stderr, "Error: step %zu (%s) failed: %s%s%s\n", i + 1u,
                        nmo_edit_op_kind_name(pass.operations[i].kind),
                        nmo_error_string(pass.operations[i].status), why != NULL ? ": " : "",
                        why != NULL ? why : "");
            }
        }
    }
    if (status == NMO_OK) {
        status = nmo_edit_report_merge(&args->edit_report, &pass);
    }
    nmo_edit_report_dispose(&pass);
    nmo_edit_plan_destroy(args->pending_plan);
    args->pending_plan = NULL;
    args->pass_count++;
    return status;
}

/* exec.commit(): run the steps so far; exec.model() then sees what they made */
static int script_run_lua_commit(lua_State *state)
{
    script_run_args_t *args = script_run_current_args(state);
    nmo_status_t status = script_run_flush(args);
    if (status == NMO_OK && !args->edit_report.ok) {
        return luaL_error(state, "the edit failed: %s",
                          nmo_error_string(args->edit_report.validation.final_status != NMO_OK
                                               ? args->edit_report.validation.final_status
                                               : args->edit_report.status));
    }
    if (status != NMO_OK) {
        return luaL_error(state, "%s",
                          nmo_last_error_message() != NULL ? nmo_last_error_message()
                                                           : nmo_error_string(status));
    }
    return 0;
}

static int script_run_lua_remove_io(lua_State *state)
{
    script_run_args_t *args = script_run_current_args(state);
    nmo_document_t *document = nmo_behavior_execution_document(args->execution);
    nmo_object_id_t io_id = (nmo_object_id_t)luaL_checkinteger(state, 1);
    const char *mode_text = luaL_optstring(state, 2, "preserve");
    nmo_script_edit_interface_mode_t mode = NMO_SCRIPT_EDIT_INTERFACE_PRESERVE;
    nmo_object_id_t interface_behavior_id = 0u;
    nmo_status_t status = NMO_OK;

    if (strcmp(mode_text, "preserve") == 0) {
        mode = NMO_SCRIPT_EDIT_INTERFACE_PRESERVE;
    } else if (strcmp(mode_text, "canonicalize") == 0) {
        mode = NMO_SCRIPT_EDIT_INTERFACE_CANONICALIZE;
    } else if (strcmp(mode_text, "remove") == 0) {
        mode = NMO_SCRIPT_EDIT_INTERFACE_REMOVE;
    } else {
        return luaL_error(state,
                          "interface mode must be 'preserve', 'canonicalize', or 'remove'");
    }

    interface_behavior_id = script_interface_root_for_object(document, io_id);
    if (mode != NMO_SCRIPT_EDIT_INTERFACE_PRESERVE && interface_behavior_id == 0u) {
        return luaL_error(state, "failed to resolve script interface root");
    }

    status = script_run_ensure_pending_plan(args);
    if (status == NMO_OK) {
        status = nmo_edit_plan_add_remove_io(args->pending_plan, io_id, false);
    }
    if (status == NMO_OK && mode != NMO_SCRIPT_EDIT_INTERFACE_PRESERVE) {
        status = nmo_edit_plan_add_interface_policy(
            args->pending_plan, interface_behavior_id, mode);
    }
    if (status != NMO_OK) {
        return luaL_error(state, "%s",
                          nmo_last_error_message() != NULL
                              ? nmo_last_error_message()
                              : "failed to enqueue script io removal");
    }

    return 0;
}


static int script_run_lua_remove_node(lua_State *state)
{
    script_run_args_t *args = script_run_current_args(state);
    nmo_document_t *document = nmo_behavior_execution_document(args->execution);
    nmo_object_id_t parent_id = (nmo_object_id_t)luaL_checkinteger(state, 1);
    nmo_object_id_t node_id = (nmo_object_id_t)luaL_checkinteger(state, 2);
    const char *mode_text = luaL_optstring(state, 3, "preserve");
    nmo_script_edit_interface_mode_t mode = NMO_SCRIPT_EDIT_INTERFACE_PRESERVE;
    nmo_status_t status = NMO_OK;

    if (strcmp(mode_text, "preserve") == 0) {
        mode = NMO_SCRIPT_EDIT_INTERFACE_PRESERVE;
    } else if (strcmp(mode_text, "canonicalize") == 0) {
        mode = NMO_SCRIPT_EDIT_INTERFACE_CANONICALIZE;
    } else if (strcmp(mode_text, "remove") == 0) {
        mode = NMO_SCRIPT_EDIT_INTERFACE_REMOVE;
    } else {
        return luaL_error(state,
                          "interface mode must be 'preserve', 'canonicalize', or 'remove'");
    }

    if (mode == NMO_SCRIPT_EDIT_INTERFACE_PRESERVE &&
        script_check_node_removal_preserves_interface(
            document, parent_id, node_id,
            "interface mode \"canonicalize\" to drop them, or \"remove\" to drop the interface") !=
            NMO_OK) {
        return luaL_error(state, "%s",
                          nmo_last_error_message() != NULL
                              ? nmo_last_error_message()
                              : "Cannot preserve the script interface");
    }

    status = script_run_ensure_pending_plan(args);
    if (status == NMO_OK) {
        status = nmo_edit_plan_add_remove_node(
            args->pending_plan, parent_id, node_id, 0u);
    }
    if (status == NMO_OK && mode != NMO_SCRIPT_EDIT_INTERFACE_PRESERVE) {
        status = nmo_edit_plan_add_interface_policy(
            args->pending_plan, parent_id, mode);
    }
    if (status != NMO_OK) {
        return luaL_error(state, "%s",
                          nmo_last_error_message() != NULL
                              ? nmo_last_error_message()
                              : "failed to enqueue script node removal");
    }

    return 0;
}

typedef struct script_run_lua_pending_ref {
    nmo_object_id_t id;
    size_t operation_index;
    const char *handle_name;
    bool has_ref;
} script_run_lua_pending_ref_t;

static int script_run_lua_open_executor_module(lua_State *state)
{
    lua_createtable(state, 0, 32);

    lua_pushcfunction(state, script_run_lua_model);
    lua_setfield(state, -2, "model");

    lua_pushcfunction(state, script_run_lua_open);
    lua_setfield(state, -2, "open");

    lua_pushcfunction(state, script_run_lua_plan);
    lua_setfield(state, -2, "plan");

    lua_pushcfunction(state, script_run_lua_edit);
    lua_setfield(state, -2, "edit");

    lua_pushcfunction(state, script_run_lua_commit);
    lua_setfield(state, -2, "commit");

    lua_pushcfunction(state, script_run_lua_root_script_id);
    lua_setfield(state, -2, "root_script_id");

    lua_pushcfunction(state, script_run_lua_io_at);
    lua_setfield(state, -2, "io_at");

    lua_pushcfunction(state, script_run_lua_interface_sub_at);
    lua_setfield(state, -2, "interface_sub_at");

    lua_pushcfunction(state, script_run_lua_remove_io);
    lua_setfield(state, -2, "remove_io");

    lua_pushcfunction(state, script_run_lua_remove_node);
    lua_setfield(state, -2, "remove_node");

    /* The steps: nmo.plan's builders on the run's plan, each returning its step number */
    static const char delegate[] =
        "local exec, plan = ...\n"
        "local function fix(message)\n"
        "    -- nmo.plan counts the plan as argument 1\n"
        "    return (tostring(message):gsub('bad argument #(%d+)', function(n)\n"
        "        return 'bad argument #' .. (tonumber(n) - 1) end))\n"
        "end\n"
        "for _, name in ipairs{ 'add_io', 'add_node', 'add_graph', 'rename_io', 'add_behavior_link',\n"
        "        'rewire_behavior_link', 'set_behavior_link_delay', 'remove_behavior_link',\n"
        "        'add_parameter', 'connect_parameter', 'connect_parameter_to_handle',\n"
        "        'disconnect_parameter', 'remove_parameter', 'add_operation', 'rewire_operation',\n"
        "        'remove_operation', 'replace_bb', 'fold', 'set_parameter_value',\n"
        "        'set_parameter_value_from_handle', 'set_parameter_bytes',\n"
        "        'set_parameter_bytes_from_handle', 'set_data_cell', 'set_parameter_type',\n"
        "        'copy_parameter_value', 'copy_attributes', 'copy_interface',\n"
        "        'list_parameter', 'move_node', 'set_parameter_object',\n"
        "        'set_parameter_subchunk', 'set_attributes', 'set_interface' } do\n"
        "    local builder = plan[name]\n"
        "    exec[name] = function(...)\n"
        "        local p = exec.plan()\n"
        "        local ok, message = pcall(builder, p, ...)\n"
        "        if not ok then error(fix(message), 2) end\n"
        "        return plan.count(p)\n"
        "    end\n"
        "end\n";
    if (luaL_loadbufferx(state, delegate, sizeof(delegate) - 1u, "=nmo._executor", "t") != LUA_OK) {
        return lua_error(state);
    }
    lua_pushvalue(state, -2);              /* the module */
    lua_getglobal(state, "require");
    lua_pushstring(state, "nmo.plan");
    lua_call(state, 1, 1);
    lua_call(state, 2, 0);
    return 1;
}

/* print() writes to stderr: stdout is the command's report (JSON with -f json). */
static int script_run_lua_print(lua_State *state)
{
    int count = lua_gettop(state);
    for (int i = 1; i <= count; i++) {
        size_t length = 0;
        const char *text = luaL_tolstring(state, i, &length);
        if (i > 1) {
            fputc('\t', stderr);
        }
        fwrite(text, 1, length, stderr);
        lua_pop(state, 1);
    }
    fputc('\n', stderr);
    return 0;
}

/* --emit-patch: the steps of every pass as one patch manifest that nmo patch
 * diff and nmo patch apply replay (input the file the script ran on, output the
 * -o path), with anchors placing the objects it names in the input as it was
 * before the first pass. The text is heap memory for free(). */
static nmo_status_t script_run_patch_json(script_run_args_t *args, char **out_json)
{
    nmo_status_t status = NMO_OK;
    *out_json = NULL;
    if (args->patch_doc == NULL) {
        /* no step at all: an empty patch */
        nmo_edit_plan_t *empty_plan = NULL;
        char *json = NULL;
        status = nmo_edit_plan_create(&empty_plan);
        if (status == NMO_OK) {
            status = nmo_edit_plan_manifest_json_write(empty_plan, args->input_path,
                                                       args->output_path, &json);
        }
        nmo_edit_plan_destroy(empty_plan);
        if (status != NMO_OK) {
            return status;
        }
        yyjson_doc *read = yyjson_read(json, strlen(json), YYJSON_READ_ALLOW_INVALID_UNICODE);
        nmo_edit_plan_manifest_json_free(json);
        args->patch_doc = read != NULL ? yyjson_doc_mut_copy(read, NULL) : NULL;
        yyjson_doc_free(read);
        if (args->patch_doc == NULL) {
            return NMO_ERR_NOMEM;
        }
    }
    nmo_document_t *document = nmo_behavior_execution_document(args->execution);
    yyjson_mut_val *root = yyjson_mut_doc_get_root(args->patch_doc);
    status = args->anchor_base != NULL
        ? nmo_patch_anchors_add_from_base(args->patch_doc, root, args->anchor_base, document)
        : nmo_patch_anchors_add(args->patch_doc, root, document);
    if (status == NMO_OK) {
        /* strict JSON: names that are not UTF-8 are {"text", "raw_hex"} objects */
        *out_json = yyjson_mut_write(args->patch_doc, YYJSON_WRITE_PRETTY_TWO_SPACES, NULL);
        status = *out_json != NULL ? NMO_OK : NMO_ERR_NOMEM;
    }
    return status;
}

static nmo_status_t script_run_write_patch(const char *path, const char *json)
{
    nmo_txn_desc_t desc = {
        .path = path,
        .durability = NMO_TXN_NONE,
        .staging_dir = NULL,
    };
    nmo_txn_handle_t *txn = nmo_txn_open(&desc);
    if (txn == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_CANT_OPEN_FILE, NMO_SEVERITY_ERROR,
                         "Cannot write the patch: %s", path);
    }
    nmo_status_t status = nmo_txn_write(txn, json, strlen(json));
    if (status == NMO_OK) {
        status = nmo_txn_write(txn, "\n", 1u);
    }
    if (status == NMO_OK) {
        status = nmo_txn_commit(txn);
    }
    if (status != NMO_OK) {
        (void)nmo_txn_rollback(txn);
        nmo_txn_close(txn);
        NMO_RETURN_ERROR(NMO_ERR_CANT_WRITE_FILE, NMO_SEVERITY_ERROR,
                         "Cannot write the patch: %s", path);
    }
    nmo_txn_close(txn);
    NMO_RETURN_OK();
}

static nmo_status_t script_run_executor_action(nmo_behavior_execution_t *executor,
                                               void *user_data)
{
    static const nmo_lua_module_t executor_module = {
        .name = "nmo._executor",
        .open_fn = script_run_lua_open_executor_module
    };
    script_run_args_t *args = (script_run_args_t *)user_data;
    nmo_lua_runtime_t *runtime = NULL;
    nmo_status_t status = NMO_OK;

    if (args == NULL || args->script_path == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing script-run action arguments");
    }

    runtime = nmo_behavior_execution_lua_runtime(executor);
    status = nmo_lua_runtime_register_module(runtime, &executor_module);
    if (status != NMO_OK) {
        return status;
    }
    lua_pushcfunction(nmo_lua_runtime_state(runtime), script_run_lua_print);
    lua_setglobal(nmo_lua_runtime_state(runtime), "print");

    if (g_script_run_args != NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Nested behavior execute runs are not supported");
    }

    args->execution = executor;
    g_script_run_args = args;
    /* run as a file, so that errors name the script and its line */
    status = nmo_lua_runtime_execute_file(runtime, args->script_path, args->script_args,
                                          args->script_arg_count);
    g_script_run_args = NULL;
    lua_pushnil(nmo_lua_runtime_state(runtime));
    lua_setfield(nmo_lua_runtime_state(runtime), LUA_REGISTRYINDEX, script_run_opened_key);
    if (status == NMO_OK) {
        /* the steps since the last exec.commit() */
        status = script_run_flush(args);
    } else if (args->plan_scope != NULL) {
        nmo_lua_handle_scope_invalidate(args->plan_scope);
        nmo_lua_handle_scope_release(args->plan_scope);
        args->plan_scope = NULL;
    }
    if (status == NMO_OK && args->emit_patch_path != NULL && args->edit_report.ok) {
        free(args->pending_patch_json);
        args->pending_patch_json = NULL;
        status = script_run_patch_json(args, &args->pending_patch_json);
    }
    script_run_end_files(args);
    args->execution = NULL;
    return status;
}

static bool script_run_should_save(bool dry_run,
                                   const char *output_path,
                                   void *user_data)
{
    (void)dry_run;
    (void)output_path;
    (void)user_data;
    return false;
}

static int script_run_mutate(nmo_cmd_ctx_t *ctx,
                             bool dry_run,
                             const char *output_path,
                             void *user_data)
{
    script_run_args_t *args = (script_run_args_t *)user_data;
    nmo_behavior_execute_options_t options = nmo_behavior_execute_options_default();
    nmo_status_t status = NMO_OK;

    if (ctx == NULL || args == NULL) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    script_run_reset_args(args);
    args->dry_run = dry_run;
    args->input_path = ctx->file_path;
    args->output_path = output_path;
    /* exec.open()'s files share the command output, which is the run's */
    args->file_global = *ctx->global;
    args->file_global.output_path = NULL;

    options.label = "cli-script-run";
    options.dry_run = dry_run;

    status = nmo_behavior_execute(ctx->ctx,
                                         ctx->file_path,
                                         output_path,
                                         &options,
                                         script_run_executor_action,
                                         args,
                                         NULL);
    if (status != NMO_OK) {
        const char *message = nmo_last_error_message();
        fprintf(stderr, "Error: %s\n",
                (message != NULL && message[0] != '\0')
                    ? message
                    : nmo_error_string(status));
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    if (args->emit_patch_path != NULL && args->pending_patch_json != NULL) {
        status = script_run_write_patch(args->emit_patch_path, args->pending_patch_json);
        if (status != NMO_OK) {
            const char *message = nmo_last_error_message();
            fprintf(stderr, "Error: %s\n",
                    (message != NULL && message[0] != '\0')
                        ? message
                        : nmo_error_string(status));
            return NMO_CLI_EXIT_IO_ERROR;
        }
    }

    return NMO_CLI_EXIT_SUCCESS;
}

static bool script_run_edit_report_json(yyjson_mut_doc *doc,
                                        yyjson_mut_val *obj,
                                        const void *data)
{
    const script_run_args_t *args = (const script_run_args_t *)data;
    nmo_cli_edit_report_add_schema_v2_json(
        doc, obj, args->edit_report_ready ? &args->edit_report : NULL,
        args->dry_run);
    return true;
}

static int script_run_report(nmo_cmd_ctx_t *ctx,
                             bool dry_run,
                             const char *output_path,
                             void *user_data)
{
    script_run_args_t *args = (script_run_args_t *)user_data;
    nmo_status_t final_status = NMO_OK;

    if (ctx == NULL || args == NULL) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    if (ctx->is_json && args->edit_report_ready && !dry_run && output_path != NULL &&
        args->edit_report.output_path == NULL) {
        (void)nmo_edit_report_set_output_path(&args->edit_report, output_path);
    }
    if (args->edit_report_ready) {
        final_status = args->edit_report.validation.final_status;
        if (final_status == NMO_OK && args->edit_report.status != NMO_OK) {
            final_status = args->edit_report.status;
        }
    }

    nmo_cli_record_t *rec = nmo_cli_record_new();
    bool ok = rec != NULL &&
              nmo_cli_record_json(rec, script_run_edit_report_json, args) &&
              script_record_str_or_null(rec, "script_file", args->script_path) &&
              nmo_cli_record_raw_fmt(rec, "Script: %s\n", args->script_path) &&
              nmo_cli_record_raw_fmt(rec, "Operations: %zu\n",
                                     args->edit_report_ready ?
                                         args->edit_report.operation_count : 0u) &&
              nmo_cli_record_raw_fmt(rec, "Final status: %s\n",
                                     nmo_error_string(final_status));
    if (dry_run) {
        ok = ok && nmo_cli_record_raw(rec, "Dry-run: yes\n");
    }
    return script_report_emit(ctx, rec, ok, dry_run, output_path, "script.run");
}

int nmo_cmd_script_run(int argc,
                       char **argv,
                       const nmo_cli_global_opts_t *global)
{
    static const nmo_cli_write_spec_t spec = {
        .command_name = "script.run",
        .output_required_unless_dry_run = true,
        .should_save = script_run_should_save,
    };
    static const nmo_opt_def_t opts[] = {
        NMO_OPT_DEF_OUTPUT,
        NMO_OPT_DEF_DRY_RUN,
        {"--emit-patch", NULL, NMO_OPT_STRING,
         "Also write the edits as a patch for nmo patch diff/apply (needs -o)"},
    };
    enum { OPT_OUTPUT, OPT_DRY_RUN, OPT_EMIT_PATCH, OPT_COUNT };
    nmo_opt_val_t vals[OPT_COUNT];
    const char *pos[16];
    nmo_opt_result_t result = NMO_OPT_RESULT(vals, pos);
    script_run_args_t args = {0};
    int rc = 0;

    if (argc < 2 || argv == NULL || argv[1] == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    nmo_cli_global_opts_t local_global = *global;
    /* the arguments after "--" are the script's */
    int split = argc;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--") == 0) {
            split = i;
            break;
        }
    }
    if (nmo_cli_parse_args(split, argv, opts, OPT_COUNT, &result, &local_global) !=
            NMO_CLI_EXIT_SUCCESS ||
        result.pos_count != 2) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    args.script_path = result.pos_args[0];
    args.script_args = (const char *const *)&argv[split < argc ? split + 1 : argc];
    args.script_arg_count = split < argc ? (size_t)(argc - split - 1) : 0u;
    args.emit_patch_path = nmo_opt_str(&vals[OPT_EMIT_PATCH]);
    if (args.emit_patch_path != NULL && nmo_opt_str(&vals[OPT_OUTPUT]) == NULL) {
        fprintf(stderr, "Error: --emit-patch needs -o, the patch's output file\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    rc = nmo_cli_run_write_command(result.pos_args[1],
                                   nmo_opt_str(&vals[OPT_OUTPUT]),
                                   nmo_opt_flag(&vals[OPT_DRY_RUN]),
                                   &local_global,
                                   &spec,
                                   script_run_mutate,
                                   script_run_report,
                                   &args);
    script_run_reset_args(&args);
    return rc;
}
