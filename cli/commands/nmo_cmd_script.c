/**
 * @file nmo_cmd_script.c
 * @brief Helpers the script commands share: documents, edit plans, reports, interface modes.
 */

#include "nmo_cmd_script_internal.h"

nmo_status_t behavior_execute_cli_action_trampoline(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    behavior_execute_cli_action_state_t *state =
        (behavior_execute_cli_action_state_t *)user_data;
    nmo_status_t status = NMO_OK;

    if (state == NULL || state->action == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing behavior execute CLI action");
    }

    status = state->action(executor, state->action_user_data);
    if (status != NMO_OK) {
        nmo_error_code_t error_code = nmo_last_error_code();
        /* Copy the message first: setting the error below overwrites it. */
        const char *message = nmo_last_error_message();
        char *error_message =
            (message && message[0] != '\0') ? nmo_tool_strdup(message) : NULL;
        nmo_last_error_setf(
            error_code != NMO_OK ? error_code : (nmo_error_code_t)status,
            NMO_SEVERITY_ERROR,
            __FILE__,
            __LINE__,
            "%s",
            error_message ? error_message : nmo_error_string(status));
        free(error_message);
    }
    return status;
}

int script_report_unknown_command(const char *group, const char *commands,
                                  int argc, char **argv)
{
    if (argc < 2 || !argv || !argv[1]) {
        fprintf(stderr, "Error: Missing script %s command\n", group);
    } else {
        fprintf(stderr, "Error: Unknown script %s command '%s'\n", group, argv[1]);
    }
    fprintf(stderr, "Usage: nmo script %s %s ...\n", group, commands);
    return NMO_CLI_EXIT_ARG_ERROR;
}

int behavior_execute_cli_run_write_command(
    const char *input_path,
    const char *output_path,
    bool dry_run,
    const nmo_cli_global_opts_t *global,
    const nmo_cli_write_spec_t *spec,
    const char *label,
    uint32_t validation_flags,
    behavior_execute_cli_action_fn action,
    nmo_cli_write_report_fn report,
    void *user_data,
    script_command_common_t *common)
{
    nmo_cmd_ctx_t ctx;
    nmo_context_t *executor_ctx = NULL;
    nmo_behavior_execute_options_t options = nmo_behavior_execute_options_default();
    behavior_execute_cli_action_state_t state = {
        .action = action,
        .action_user_data = user_data,
    };
    nmo_status_t status = NMO_OK;
    int rc = NMO_CLI_EXIT_SUCCESS;

    if (input_path == NULL || spec == NULL || action == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    if (spec->output_required_unless_dry_run && !dry_run && output_path == NULL) {
        nmo_cli_print_missing_output(global, "-o/--output is required (or use --dry-run)");
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    if (common != NULL) {
        memset(common, 0, sizeof(*common));
        common->dry_run = dry_run;
        (void)nmo_edit_report_init(&common->edit_report);
    }

    rc = nmo_cmd_ctx_init_no_file(&ctx, global);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }
    ctx.file_path = input_path;

    if (!nmo_tool_open_context(&executor_ctx, NULL)) {
        fprintf(stderr, "Error: Failed to create libnmo context\n");
        rc = NMO_CLI_EXIT_INTERNAL_ERROR;
        goto cleanup;
    }
    ctx.ctx = executor_ctx;
    ctx.registry = nmo_context_get_type_registry(executor_ctx);

    options.label = label;
    options.dry_run = dry_run;
    options.validation_flags = validation_flags;
    status = nmo_behavior_execute(executor_ctx,
                                         input_path,
                                         output_path,
                                         &options,
                                         behavior_execute_cli_action_trampoline,
                                         &state,
                                         NULL);
    if (status != NMO_OK) {
        const char *message = nmo_last_error_message();
        fprintf(stderr, "Error: %s\n",
                (message != NULL && message[0] != '\0')
                    ? message
                    : nmo_error_string(status));
        rc = NMO_CLI_EXIT_INTERNAL_ERROR;
        goto cleanup;
    }

    if (report != NULL) {
        rc = report(&ctx, dry_run, output_path, user_data);
        goto cleanup;
    }

cleanup:
    if (common != NULL) {
        nmo_edit_report_dispose(&common->edit_report);
    }
    if (executor_ctx != NULL) {
        nmo_context_release(executor_ctx);
        ctx.ctx = NULL;
        ctx.registry = NULL;
    }
    return nmo_cmd_ctx_done(&ctx, rc);
}

/* JSON only: `value` as a string, or null when it is NULL. */
bool script_record_str_or_null(nmo_cli_record_t *rec,
                               const char *key,
                               const char *value)
{
    return value != NULL ? nmo_cli_record_str(rec, key, NULL, value)
                         : nmo_cli_record_null(rec, key, NULL, NULL);
}

bool script_edit_report_json(yyjson_mut_doc *doc,
                             yyjson_mut_val *obj,
                             const void *data)
{
    const script_command_common_t *common = (const script_command_common_t *)data;
    nmo_cli_edit_report_add_schema_v2_json(doc, obj, &common->edit_report,
                                           common->dry_run);
    return true;
}

/*
 * A script edit command report, opened with the schema v2 edit report.
 * `common` must outlive the record. NULL on allocation failure.
 */
nmo_cli_record_t *script_report_new(nmo_cmd_ctx_t *ctx,
                                    script_command_common_t *common,
                                    bool dry_run,
                                    const char *output_path)
{
    if (ctx->is_json && !dry_run && output_path != NULL &&
        common->edit_report.output_path == NULL) {
        (void)nmo_edit_report_set_output_path(&common->edit_report, output_path);
    }
    nmo_cli_record_t *rec = nmo_cli_record_new();
    if (rec != NULL && !nmo_cli_record_json(rec, script_edit_report_json, common)) {
        nmo_cli_record_free(rec);
        return NULL;
    }
    return rec;
}

/* Close a script command report with where it was saved, then write it. */
int script_report_emit(nmo_cmd_ctx_t *ctx,
                       nmo_cli_record_t *rec,
                       bool ok,
                       bool dry_run,
                       const char *output_path,
                       const char *cmd_name)
{
    if (!dry_run && output_path) {
        ok = ok && nmo_cli_record_str(rec, "output", NULL, output_path) &&
             nmo_cli_record_raw_fmt(rec, "Saved to: %s\n", output_path);
    }
    if (!ok) {
        nmo_cli_record_free(rec);
        rec = NULL;
    }
    return nmo_cmd_ctx_emit_record(ctx, rec, cmd_name, 0, false);
}

const char *script_manager_entry_policy_name(
    nmo_manager_entry_policy_t policy)
{
    return policy == NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING
               ? "create_missing"
               : "require_existing";
}

const char *script_manager_entry_schema_name(
    nmo_manager_entry_schema_t schema)
{
    switch (schema) {
        case NMO_MANAGER_ENTRY_SCHEMA_MESSAGE:
            return "message";
        case NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE:
            return "attribute";
        case NMO_MANAGER_ENTRY_SCHEMA_AUTO:
        default:
            return "auto";
    }
}

bool script_parse_manager_entry_policy_cli(
    const char *text,
    nmo_manager_entry_policy_t *out_policy)
{
    if (text == NULL || out_policy == NULL) {
        return false;
    }
    if (strcmp(text, "require-existing") == 0 ||
        strcmp(text, "require_existing") == 0) {
        *out_policy = NMO_MANAGER_ENTRY_POLICY_REQUIRE_EXISTING;
        return true;
    }
    if (strcmp(text, "create-missing") == 0 ||
        strcmp(text, "create_missing") == 0) {
        *out_policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING;
        return true;
    }
    return false;
}

bool script_parse_manager_entry_schema_cli(
    const char *text,
    nmo_manager_entry_schema_t *out_schema)
{
    if (text == NULL || out_schema == NULL) {
        return false;
    }
    if (strcmp(text, "auto") == 0) {
        *out_schema = NMO_MANAGER_ENTRY_SCHEMA_AUTO;
        return true;
    }
    if (strcmp(text, "message") == 0) {
        *out_schema = NMO_MANAGER_ENTRY_SCHEMA_MESSAGE;
        return true;
    }
    if (strcmp(text, "attribute") == 0) {
        *out_schema = NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE;
        return true;
    }
    return false;
}

bool script_add_manager_entry(
    nmo_cli_record_t *rec,
    const nmo_manager_entry_options_t *manager_entry)
{
    nmo_cli_record_t *entry = nmo_cli_record_object(rec, "manager_entry");
    bool ok = entry != NULL &&
              nmo_cli_record_str(entry, "policy", NULL,
                                 script_manager_entry_policy_name(manager_entry->policy)) &&
              nmo_cli_record_str(entry, "schema", NULL,
                                 script_manager_entry_schema_name(manager_entry->schema));
    if (!nmo_guid_is_null(manager_entry->manager_guid)) {
        ok = ok && nmo_cli_record_guid(entry, "manager_guid", NULL,
                                       manager_entry->manager_guid);
    }
    return ok && script_record_str_or_null(entry, "key", manager_entry->key);
}

const char *script_interface_mode_string(
    nmo_script_edit_interface_mode_t mode)
{
    switch (mode) {
    case NMO_SCRIPT_EDIT_INTERFACE_PRESERVE:
        return "preserve";
    case NMO_SCRIPT_EDIT_INTERFACE_CANONICALIZE:
        return "canonicalize";
    case NMO_SCRIPT_EDIT_INTERFACE_REMOVE:
        return "remove";
    }
    return "unknown";
}

bool parse_script_interface_mode(
    const char *text,
    nmo_script_edit_interface_mode_t *out_mode)
{
    if (!text || !out_mode) {
        return false;
    }
    if (strcmp(text, "preserve") == 0) {
        *out_mode = NMO_SCRIPT_EDIT_INTERFACE_PRESERVE;
        return true;
    }
    if (strcmp(text, "canonicalize") == 0) {
        *out_mode = NMO_SCRIPT_EDIT_INTERFACE_CANONICALIZE;
        return true;
    }
    if (strcmp(text, "remove") == 0) {
        *out_mode = NMO_SCRIPT_EDIT_INTERFACE_REMOVE;
        return true;
    }
    return false;
}

/* How many of the entries an interface error names before it only counts the rest. */
#define SCRIPT_INTERFACE_REFS_NAMED 8u

static char *script_append_interface_ref(
    char *text,
    const nmo_script_edit_interface_ref_t *ref,
    bool new_owner)
{
    char *prefix = new_owner
        ? nmo_tool_strdup_fmt("%s%sin the interface of behavior #%u, ",
                              text,
                              text[0] != '\0' ? "; " : "",
                              (unsigned)ref->interface_owner_id)
        : nmo_tool_strdup_fmt("%s, ", text);
    char *entry = NULL;
    free(text);
    if (prefix == NULL) {
        return NULL;
    }
    if (ref->kind == NMO_SCRIPT_EDIT_INTERFACE_REF_BEHAVIOR) {
        entry = nmo_tool_strdup_fmt("%sbehavior %u", prefix, (unsigned)ref->entry_id);
    } else if (ref->entry_id != 0u) {
        entry = nmo_tool_strdup_fmt("%slink %u (%u -> %u)", prefix,
                                    (unsigned)ref->entry_id,
                                    (unsigned)ref->from_id,
                                    (unsigned)ref->to_id);
    } else {
        entry = nmo_tool_strdup_fmt("%sparameter link (%u -> %u)", prefix,
                                    (unsigned)ref->from_id,
                                    (unsigned)ref->to_id);
    }
    free(prefix);
    return entry;
}

nmo_status_t script_check_node_removal_preserves_interface(
    nmo_document_t *document,
    nmo_object_id_t parent_behavior_id,
    nmo_object_id_t node_id,
    const char *fix_hint)
{
    nmo_script_edit_interface_ref_t *refs = NULL;
    size_t count = 0u;
    size_t named = 0u;
    char *entries = NULL;
    nmo_status_t rc = nmo_script_edit_find_node_interface_refs(
        document, parent_behavior_id, node_id, NULL, 0u, &count);
    if (rc == NMO_ERR_NOT_FOUND) {
        /* Not a behavior: the removal itself reports that. */
        return NMO_OK;
    }
    if (rc != NMO_OK) {
        NMO_RETURN_ERROR(rc, NMO_SEVERITY_ERROR,
                         "Failed to inspect the script interface of behavior #%u",
                         (unsigned)parent_behavior_id);
    }
    if (count == 0u) {
        return NMO_OK;
    }

    named = count < SCRIPT_INTERFACE_REFS_NAMED ? count : SCRIPT_INTERFACE_REFS_NAMED;
    refs = (nmo_script_edit_interface_ref_t *)calloc(named, sizeof(*refs));
    rc = refs != NULL
        ? nmo_script_edit_find_node_interface_refs(
              document, parent_behavior_id, node_id, refs, named, &count)
        : NMO_ERR_NOMEM;
    entries = rc == NMO_OK ? nmo_tool_strdup("") : NULL;
    for (size_t i = 0; entries != NULL && i < named; ++i) {
        entries = script_append_interface_ref(
            entries, &refs[i],
            i == 0u || refs[i].interface_owner_id != refs[i - 1u].interface_owner_id);
    }
    free(refs);
    if (entries != NULL && count > named) {
        char *more = nmo_tool_strdup_fmt("%s, and %zu more", entries, count - named);
        free(entries);
        entries = more;
    }
    if (entries == NULL) {
        NMO_RETURN_ERROR(rc != NMO_OK ? rc : NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "Failed to inspect the script interface of behavior #%u",
                         (unsigned)parent_behavior_id);
    }

    nmo_last_error_setf(
        NMO_ERR_VALIDATION_FAILED, NMO_SEVERITY_ERROR, __FILE__, __LINE__,
        "Cannot preserve the script interface: removing node #%u from behavior #%u "
        "would leave %zu interface entr%s pointing at nothing (IDs as the interface "
        "stores them): %s. Use %s",
        (unsigned)node_id, (unsigned)parent_behavior_id,
        count, count == 1u ? "y" : "ies",
        entries,
        fix_hint != NULL ? fix_hint : "another interface mode");
    free(entries);
    return NMO_ERR_VALIDATION_FAILED;
}

nmo_object_id_t script_interface_root_for_object(
    nmo_document_t *document,
    nmo_object_id_t object_id)
{
    const nmo_behavior_index_t *index = NULL;
    const nmo_port_owner_t *owner = NULL;
    nmo_object_repository_t *repo = NULL;
    nmo_object_id_t behavior_id = 0u;
    bool found_parent = false;

    if (!document || object_id == 0u) {
        return 0u;
    }
    if (nmo_tool_owner_ensure_behavior_acceleration(document) != NMO_OK) {
        return 0u;
    }

    index = nmo_tool_owner_behavior_index(document);
    owner = index ? nmo_behavior_index_find(index, object_id) : NULL;
    if (!owner) {
        return 0u;
    }

    behavior_id = owner->owner_id;
    repo = nmo_tool_owner_repository(document);
    if (!repo) {
        return behavior_id;
    }

    do {
        found_parent = false;
        for (size_t i = 0; i < nmo_object_repository_get_count(repo); ++i) {
            nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
            nmo_behavior_state_t *state = NULL;
            nmo_object_id_t parent_id = 0u;

            if (!object || nmo_object_get_class_id(object) != NMO_CID_BEHAVIOR) {
                continue;
            }

            state = (nmo_behavior_state_t *)nmo_object_get_state(object);
            if (!state || !nmo_behavior_ref_array_find(
                    &state->sub_behaviors, behavior_id, NULL)) {
                continue;
            }

            parent_id = nmo_object_get_id(object);
            if (parent_id != 0u && parent_id != behavior_id) {
                behavior_id = parent_id;
                found_parent = true;
            }
            break;
        }
    } while (found_parent);

    return behavior_id;
}

nmo_status_t script_execute_edit_plan(
    nmo_behavior_execution_t *executor,
    script_command_common_t *common,
    nmo_edit_plan_t *plan)
{
    if (!executor || !common || !plan) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_edit_executor_options_t options = nmo_edit_executor_options_default();
    options.dry_run = common->dry_run;
    options.validation_flags = 0u;
    return nmo_edit_executor_execute_transaction(
        nmo_behavior_execution_transaction(executor),
        plan,
        &options,
        &common->edit_report);
}

nmo_object_id_t script_common_result_id(
    const script_command_common_t *common,
    size_t operation_index)
{
    if (!common || !common->edit_report.operations ||
        operation_index >= common->edit_report.operation_count) {
        return 0u;
    }
    return common->edit_report.operations[operation_index].result_id;
}

int script_parse_write_args(
    int argc,
    char **argv,
    const nmo_cli_global_opts_t *global,
    const nmo_opt_def_t *extra_opts,
    size_t extra_opt_count,
    nmo_opt_val_t *extra_vals,
    uint32_t required_mask,
    script_write_parsed_t *out_parsed)
{
    if (!global || !out_parsed || extra_opt_count > 14u ||
        (extra_opt_count > 0u && !extra_opts)) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    *out_parsed = (script_write_parsed_t){.global = *global};

    nmo_opt_def_t all_opts[16];
    nmo_opt_val_t vals[16];
    const char *pos[16];
    size_t idx = 0u;
    for (size_t i = 0u; i < extra_opt_count; ++i) {
        all_opts[idx++] = extra_opts[i];
    }
    size_t out_idx = idx;
    all_opts[idx++] = (nmo_opt_def_t)NMO_OPT_DEF_OUTPUT;
    size_t dry_idx = idx;
    all_opts[idx++] = (nmo_opt_def_t)NMO_OPT_DEF_DRY_RUN;

    nmo_opt_result_t r = NMO_OPT_RESULT(vals, pos);
    if (nmo_cli_parse_args(argc - 1, argv + 1, all_opts, idx, &r,
                           &out_parsed->global) != NMO_CLI_EXIT_SUCCESS ||
        r.pos_count != 1u) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    for (size_t i = 0u; i < extra_opt_count; ++i) {
        if ((required_mask & (1u << i)) != 0u && !vals[i].present) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        if (extra_vals != NULL) {
            extra_vals[i] = vals[i];
        }
    }

    out_parsed->file_path = r.pos_args[0];
    out_parsed->output_path = nmo_opt_str(&vals[out_idx]);
    out_parsed->dry_run = nmo_opt_flag(&vals[dry_idx]);
    return NMO_CLI_EXIT_SUCCESS;
}

int script_run_write_parsed(
    const script_write_parsed_t *parsed,
    const char *command_name,
    const char *label,
    uint32_t validation_flags,
    behavior_execute_cli_action_fn action,
    nmo_cli_write_report_fn report,
    void *user_data,
    script_command_common_t *common)
{
    if (!parsed) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    const nmo_cli_write_spec_t spec = {
        .command_name = command_name,
        .output_required_unless_dry_run = true,
    };
    return behavior_execute_cli_run_write_command(
        parsed->file_path,
        parsed->output_path,
        parsed->dry_run,
        &parsed->global,
        &spec,
        label,
        validation_flags,
        action,
        report,
        user_data,
        common);
}

bool script_parse_manager_entry_opts(
    const nmo_opt_val_t vals[4],
    nmo_manager_entry_options_t *out_opts,
    bool *out_has_entry)
{
    if (!vals || !out_opts || !out_has_entry) {
        return false;
    }
    *out_opts = nmo_manager_entry_options_default();
    *out_has_entry =
        vals[0].present || vals[1].present || vals[2].present || vals[3].present;
    if (vals[0].present &&
        !script_parse_manager_entry_policy_cli(vals[0].val.str, &out_opts->policy)) {
        return false;
    }
    if (vals[1].present &&
        !script_parse_manager_entry_schema_cli(vals[1].val.str, &out_opts->schema)) {
        return false;
    }
    if (vals[2].present) {
        out_opts->manager_guid = nmo_guid_parse(vals[2].val.str);
        if (nmo_guid_is_null(out_opts->manager_guid)) {
            return false;
        }
    }
    if (vals[3].present) {
        out_opts->key = vals[3].val.str;
    }
    return true;
}

bool script_parse_optional_interface_mode(
    const nmo_opt_val_t *val,
    nmo_script_edit_interface_mode_t *out_mode)
{
    if (!out_mode) {
        return false;
    }
    *out_mode = NMO_SCRIPT_EDIT_INTERFACE_PRESERVE;
    if (val != NULL && val->present &&
        !parse_script_interface_mode(val->val.str, out_mode)) {
        return false;
    }
    return true;
}

nmo_status_t script_exec_plan_and_destroy(
    nmo_behavior_execution_t *executor,
    script_command_common_t *common,
    nmo_edit_plan_t *plan,
    nmo_status_t build_rc,
    nmo_object_id_t *out_result_id)
{
    nmo_status_t rc = build_rc;
    if (rc == NMO_OK) {
        rc = script_execute_edit_plan(executor, common, plan);
    }
    if (out_result_id != NULL) {
        *out_result_id = script_common_result_id(common, 0u);
    }
    nmo_edit_plan_destroy(plan);
    return rc;
}

nmo_status_t script_plan_add_interface_policy_for_object(
    nmo_document_t *document,
    nmo_edit_plan_t *plan,
    nmo_object_id_t object_id,
    nmo_script_edit_interface_mode_t mode)
{
    nmo_object_id_t interface_behavior_id =
        script_interface_root_for_object(document, object_id);
    if (interface_behavior_id == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Failed to resolve script interface root");
    }
    return nmo_edit_plan_add_interface_policy(plan, interface_behavior_id, mode);
}
