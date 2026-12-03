/**
 * @file nmo_cmd_script_param.c
 * @brief nmo script param and op: edit the parameters and operations of a script.
 */

#include "nmo_cmd_script_internal.h"

typedef struct script_param_add_args {
    script_command_common_t common;
    uint32_t owner_id;
    const char *kind;
    const char *type_name;
    const char *name;
    nmo_object_id_t param_id;
} script_param_add_args_t;

typedef struct script_param_set_args {
    script_command_common_t common;
    uint32_t param_id;
    const char *value_str;
    nmo_manager_entry_options_t manager_entry;
    bool has_manager_entry;
    char *old_value;
    char *new_value;
} script_param_set_args_t;

typedef struct script_param_connect_args {
    script_command_common_t common;
    uint32_t source_id;
    uint32_t target_id;
} script_param_connect_args_t;

typedef struct script_param_disconnect_args {
    script_command_common_t common;
    uint32_t target_id;
} script_param_disconnect_args_t;

typedef struct script_param_remove_args {
    script_command_common_t common;
    uint32_t param_id;
    bool detach;
    nmo_script_edit_interface_mode_t interface_mode;
} script_param_remove_args_t;

typedef struct script_op_add_args {
    script_command_common_t common;
    uint32_t parent_id;
    nmo_guid_t op_guid;
    uint32_t in1_id;
    uint32_t in2_id;
    uint32_t out_id;
    nmo_object_id_t op_id;
} script_op_add_args_t;

typedef struct script_op_rewire_args {
    script_command_common_t common;
    uint32_t op_id;
    uint32_t slot_flags;
    uint32_t in1_id;
    uint32_t in2_id;
    uint32_t out_id;
} script_op_rewire_args_t;

typedef struct script_op_remove_args {
    script_command_common_t common;
    uint32_t op_id;
    nmo_script_edit_interface_mode_t interface_mode;
} script_op_remove_args_t;

static char *script_format_parameter_value_with_registry(
    const nmo_type_registry_t *registry,
    nmo_document_t *document,
    nmo_object_id_t param_id)
{
    nmo_object_repository_t *repo = NULL;
    nmo_object_t *object = NULL;
    const nmo_parameter_state_t *state = NULL;

    if (!document || !registry || param_id == 0u) {
        return NULL;
    }

    repo = nmo_tool_owner_repository(document);
    object = repo ? nmo_object_repository_find_by_id(repo, param_id) : NULL;
    state = object ? nmo_parameter_get_state(object) : NULL;
    if (!state) {
        return NULL;
    }

    return nmo_core_param_value_dup(state, registry, document);
}

static void script_param_set_args_cleanup(script_param_set_args_t *args)
{
    if (!args) {
        return;
    }
    free(args->old_value);
    free(args->new_value);
    args->old_value = NULL;
    args->new_value = NULL;
}

static bool script_parse_parameter_kind(
    const char *text,
    nmo_script_edit_parameter_kind_t *out_kind)
{
    if (!text || !out_kind) {
        return false;
    }
    if (strcmp(text, "in") == 0 || strcmp(text, "input") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_PARAM_IN;
        return true;
    }
    if (strcmp(text, "out") == 0 || strcmp(text, "output") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_PARAM_OUT;
        return true;
    }
    if (strcmp(text, "local") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_PARAM_LOCAL;
        return true;
    }
    if (strcmp(text, "shared") == 0) {
        *out_kind = NMO_SCRIPT_EDIT_PARAM_SHARED;
        return true;
    }
    return false;
}

static bool script_try_resolve_parameter_type_name(
    const nmo_type_registry_t *registry,
    const char *type_name,
    nmo_guid_t *out_guid)
{
    const char *lookup_name = type_name;

    if (!registry || !type_name || !out_guid) {
        return false;
    }

    if (nmo_type_registry_name_to_guid(registry, lookup_name, out_guid) == NMO_OK) {
        return true;
    }

    if (strncmp(type_name, "CKPGUID_", 8) == 0) {
        lookup_name = type_name + 8;
        if (lookup_name[0] != '\0') {
            char *alias = nmo_tool_strdup(lookup_name);
            if (!alias) {
                return false;
            }
            for (char *p = alias; *p; ++p) {
                *p = (char)tolower((unsigned char)*p);
            }
            bool found =
                nmo_type_registry_name_to_guid(registry, alias, out_guid) == NMO_OK ||
                nmo_type_registry_name_to_guid(registry, lookup_name, out_guid) == NMO_OK;
            free(alias);
            if (found) {
                return true;
            }
        }
    }

    *out_guid = nmo_guid_parse(type_name);
    return !nmo_guid_is_null(*out_guid);
}

static nmo_status_t script_param_add_execute(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    script_param_add_args_t *args = (script_param_add_args_t *)user_data;
    nmo_script_edit_parameter_kind_t kind = NMO_SCRIPT_EDIT_PARAM_IN;
    const nmo_type_registry_t *registry = NULL;
    nmo_guid_t type_guid = NMO_GUID_NULL;
    nmo_edit_plan_t *plan = NULL;
    nmo_status_t rc = NMO_OK;
    if (!args || executor == NULL ||
        !script_parse_parameter_kind(args->kind, &kind)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing script param add arguments");
    }
    registry = nmo_context_get_type_registry(nmo_behavior_execution_context(executor));

    if (!script_try_resolve_parameter_type_name(registry, args->type_name,
                                                &type_guid)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Unknown parameter type '%s'", args->type_name);
    }

    rc = nmo_edit_plan_create(&plan);
    if (rc == NMO_OK) {
        rc = nmo_edit_plan_add_parameter(
            plan, args->owner_id, kind, type_guid, args->name);
    }
    return script_exec_plan_and_destroy(executor, &args->common, plan, rc,
                                        &args->param_id);
}

static int script_param_add_report(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    script_param_add_args_t *args = (script_param_add_args_t *)user_data;
    if (!ctx || !args) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = script_report_new(ctx, &args->common, dry_run, output_path);
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "owner_id", NULL, args->owner_id) &&
              nmo_cli_record_uint(rec, "param_id", NULL, args->param_id) &&
              script_record_str_or_null(rec, "kind", args->kind) &&
              script_record_str_or_null(rec, "type", args->type_name) &&
              script_record_str_or_null(rec, "name", args->name) &&
              nmo_cli_record_raw_fmt(rec, "Created script parameter #%u in behavior #%u\n",
                                     args->param_id, args->owner_id);
    return script_report_emit(ctx, rec, ok, dry_run, output_path, "script.param.add");
}

static nmo_status_t script_param_set_execute(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    script_param_set_args_t *args = (script_param_set_args_t *)user_data;
    const nmo_type_registry_t *registry = NULL;
    nmo_status_t rc = NMO_OK;

    if (!args || executor == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing script param set arguments");
    }
    registry = nmo_context_get_type_registry(nmo_behavior_execution_context(executor));

    args->old_value =
        script_format_parameter_value_with_registry(
            registry, nmo_behavior_execution_document(executor), args->param_id);
    nmo_edit_plan_t *plan = NULL;
    rc = nmo_edit_plan_create(&plan);
    if (rc == NMO_OK) {
        nmo_parameter_write_options_t options = {
            .manager_entry = args->manager_entry,
        };
        rc = nmo_edit_plan_add_set_parameter_value(
            plan,
            args->param_id,
            NULL,
            args->value_str,
            args->has_manager_entry ? &options : NULL);
    }
    rc = script_exec_plan_and_destroy(executor, &args->common, plan, rc, NULL);
    if (rc != NMO_OK) {
        return rc;
    }

    args->new_value =
        script_format_parameter_value_with_registry(
            registry, nmo_behavior_execution_document(executor), args->param_id);
    return NMO_OK;
}

static int script_param_set_report(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    script_param_set_args_t *args = (script_param_set_args_t *)user_data;
    if (!ctx || !args) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = script_report_new(ctx, &args->common, dry_run, output_path);
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "param_id", NULL, args->param_id);
    if (args->has_manager_entry) {
        ok = ok && script_add_manager_entry(rec, &args->manager_entry);
    }
    if (args->old_value) {
        ok = ok && nmo_cli_record_str(rec, "old_value", NULL, args->old_value);
    }
    if (args->new_value) {
        ok = ok && nmo_cli_record_str(rec, "new_value", NULL, args->new_value);
    }
    ok = ok && nmo_cli_record_raw_fmt(rec, "Updated script parameter #%u\n",
                                      args->param_id);
    if (args->old_value) {
        ok = ok && nmo_cli_record_raw_fmt(rec, "  Old: %s\n", args->old_value);
    }
    if (args->new_value) {
        ok = ok && nmo_cli_record_raw_fmt(rec, "  New: %s\n", args->new_value);
    }
    return script_report_emit(ctx, rec, ok, dry_run, output_path, "script.param.set");
}

static nmo_status_t script_param_connect_execute(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    script_param_connect_args_t *args = (script_param_connect_args_t *)user_data;
    if (!args || executor == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing script param connect arguments");
    }

    nmo_edit_plan_t *plan = NULL;
    nmo_status_t rc = nmo_edit_plan_create(&plan);
    if (rc == NMO_OK) {
        rc = nmo_edit_plan_add_connect_parameter(
            plan, args->source_id, args->target_id, NULL);
    }
    return script_exec_plan_and_destroy(executor, &args->common, plan, rc, NULL);
}

static int script_param_connect_report(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    script_param_connect_args_t *args = (script_param_connect_args_t *)user_data;
    if (!ctx || !args) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = script_report_new(ctx, &args->common, dry_run, output_path);
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "source_id", NULL, args->source_id) &&
              nmo_cli_record_uint(rec, "target_id", NULL, args->target_id) &&
              nmo_cli_record_raw_fmt(rec, "Connected parameter #%u -> #%u\n",
                                     args->source_id, args->target_id);
    return script_report_emit(ctx, rec, ok, dry_run, output_path, "script.param.connect");
}

static nmo_status_t script_param_disconnect_execute(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    script_param_disconnect_args_t *args =
        (script_param_disconnect_args_t *)user_data;
    if (!args || executor == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing script param disconnect arguments");
    }

    nmo_edit_plan_t *plan = NULL;
    nmo_status_t rc = nmo_edit_plan_create(&plan);
    if (rc == NMO_OK) {
        rc = nmo_edit_plan_add_disconnect_parameter(plan, args->target_id);
    }
    return script_exec_plan_and_destroy(executor, &args->common, plan, rc, NULL);
}

static int script_param_disconnect_report(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    script_param_disconnect_args_t *args =
        (script_param_disconnect_args_t *)user_data;
    if (!ctx || !args) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = script_report_new(ctx, &args->common, dry_run, output_path);
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "target_id", NULL, args->target_id) &&
              nmo_cli_record_raw_fmt(rec, "Disconnected parameter #%u\n", args->target_id);
    return script_report_emit(ctx, rec, ok, dry_run, output_path, "script.param.disconnect");
}

static nmo_status_t script_param_remove_execute(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    script_param_remove_args_t *args = (script_param_remove_args_t *)user_data;
    nmo_document_t *document = NULL;
    nmo_edit_plan_t *plan = NULL;
    nmo_status_t rc = NMO_OK;

    if (!args || executor == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing script param remove arguments");
    }
    document = nmo_behavior_execution_document(executor);

    rc = nmo_edit_plan_create(&plan);
    if (rc == NMO_OK) {
        rc = nmo_edit_plan_add_remove_parameter(
            plan, args->param_id, args->detach);
    }
    if (rc == NMO_OK) {
        rc = script_plan_add_interface_policy_for_object(
            document, plan, args->param_id, args->interface_mode);
    }
    return script_exec_plan_and_destroy(executor, &args->common, plan, rc, NULL);
}

static int script_param_remove_report(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    script_param_remove_args_t *args = (script_param_remove_args_t *)user_data;
    if (!ctx || !args) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = script_report_new(ctx, &args->common, dry_run, output_path);
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "param_id", NULL, args->param_id) &&
              nmo_cli_record_bool(rec, "detach", NULL, args->detach) &&
              script_record_str_or_null(rec, "interface_mode",
                                        script_interface_mode_string(args->interface_mode)) &&
              nmo_cli_record_raw_fmt(rec, "Removed script parameter #%u\n",
                                     args->param_id) &&
              nmo_cli_record_raw_fmt(rec, "Interface mode: %s\n",
                                     script_interface_mode_string(args->interface_mode));
    return script_report_emit(ctx, rec, ok, dry_run, output_path, "script.param.remove");
}

static nmo_status_t script_op_add_execute(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    script_op_add_args_t *args = (script_op_add_args_t *)user_data;
    if (!args || executor == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing script op add arguments");
    }

    nmo_edit_plan_t *plan = NULL;
    nmo_status_t rc = nmo_edit_plan_create(&plan);
    if (rc == NMO_OK) {
        rc = nmo_edit_plan_add_operation(
            plan,
            args->parent_id,
            args->op_guid,
            args->in1_id,
            NULL,
            args->in2_id,
            NULL,
            args->out_id,
            NULL);
    }
    return script_exec_plan_and_destroy(executor, &args->common, plan, rc,
                                        &args->op_id);
}

static int script_op_add_report(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    script_op_add_args_t *args = (script_op_add_args_t *)user_data;
    if (!ctx || !args) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = script_report_new(ctx, &args->common, dry_run, output_path);
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "parent_id", NULL, args->parent_id) &&
              nmo_cli_record_uint(rec, "op_id", NULL, args->op_id) &&
              nmo_cli_record_str_fmt(rec, "operation_guid", NULL, "%08X-%08X",
                                     args->op_guid.d1, args->op_guid.d2);
    if (args->in1_id != 0u) {
        ok = ok && nmo_cli_record_uint(rec, "in1_id", NULL, args->in1_id);
    }
    if (args->in2_id != 0u) {
        ok = ok && nmo_cli_record_uint(rec, "in2_id", NULL, args->in2_id);
    }
    if (args->out_id != 0u) {
        ok = ok && nmo_cli_record_uint(rec, "out_id", NULL, args->out_id);
    }
    ok = ok && nmo_cli_record_raw_fmt(rec, "Created script operation #%u in behavior #%u\n",
                                      args->op_id, args->parent_id);
    return script_report_emit(ctx, rec, ok, dry_run, output_path, "script.op.add");
}

static nmo_status_t script_op_rewire_execute(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    script_op_rewire_args_t *args = (script_op_rewire_args_t *)user_data;
    if (!args || executor == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing script op rewire arguments");
    }

    nmo_edit_plan_t *plan = NULL;
    nmo_status_t rc = nmo_edit_plan_create(&plan);
    if (rc == NMO_OK) {
        rc = nmo_edit_plan_add_rewire_operation(
            plan,
            args->op_id,
            args->slot_flags,
            args->in1_id,
            NULL,
            args->in2_id,
            NULL,
            args->out_id,
            NULL);
    }
    return script_exec_plan_and_destroy(executor, &args->common, plan, rc, NULL);
}

static int script_op_rewire_report(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    script_op_rewire_args_t *args = (script_op_rewire_args_t *)user_data;
    if (!ctx || !args) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = script_report_new(ctx, &args->common, dry_run, output_path);
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "op_id", NULL, args->op_id);
    if ((args->slot_flags & NMO_SCRIPT_EDIT_OP_SLOT_IN1) != 0u) {
        ok = ok && nmo_cli_record_uint(rec, "in1_id", NULL, args->in1_id);
    }
    if ((args->slot_flags & NMO_SCRIPT_EDIT_OP_SLOT_IN2) != 0u) {
        ok = ok && nmo_cli_record_uint(rec, "in2_id", NULL, args->in2_id);
    }
    if ((args->slot_flags & NMO_SCRIPT_EDIT_OP_SLOT_OUT) != 0u) {
        ok = ok && nmo_cli_record_uint(rec, "out_id", NULL, args->out_id);
    }
    ok = ok && nmo_cli_record_raw_fmt(rec, "Rewired script operation #%u\n", args->op_id);
    return script_report_emit(ctx, rec, ok, dry_run, output_path, "script.op.rewire");
}

static nmo_status_t script_op_remove_execute(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    script_op_remove_args_t *args = (script_op_remove_args_t *)user_data;
    nmo_document_t *document = NULL;
    nmo_edit_plan_t *plan = NULL;
    nmo_status_t rc = NMO_OK;

    if (!args || executor == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing script op remove arguments");
    }
    document = nmo_behavior_execution_document(executor);

    rc = nmo_edit_plan_create(&plan);
    if (rc == NMO_OK) {
        rc = nmo_edit_plan_add_remove_operation(plan, args->op_id);
    }
    if (rc == NMO_OK) {
        rc = script_plan_add_interface_policy_for_object(
            document, plan, args->op_id, args->interface_mode);
    }
    return script_exec_plan_and_destroy(executor, &args->common, plan, rc, NULL);
}

static int script_op_remove_report(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    script_op_remove_args_t *args = (script_op_remove_args_t *)user_data;
    if (!ctx || !args) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = script_report_new(ctx, &args->common, dry_run, output_path);
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "op_id", NULL, args->op_id) &&
              script_record_str_or_null(rec, "interface_mode",
                                        script_interface_mode_string(args->interface_mode)) &&
              nmo_cli_record_raw_fmt(rec, "Removed script operation #%u\n", args->op_id) &&
              nmo_cli_record_raw_fmt(rec, "Interface mode: %s\n",
                                     script_interface_mode_string(args->interface_mode));
    return script_report_emit(ctx, rec, ok, dry_run, output_path, "script.op.remove");
}

int nmo_cmd_script_param(int argc, char **argv, const nmo_cli_global_opts_t *global)
{
    if (argc < 2 || !argv || !argv[1]) {
        return script_report_unknown_command("param", "add|set|connect|disconnect|remove", argc, argv);
    }

    if (strcmp(argv[1], "add") == 0) {
        static const nmo_opt_def_t opts[] = {
            {"--owner", NULL, NMO_OPT_UINT, "Owner behavior ID"},
            {"--kind", NULL, NMO_OPT_STRING, "in|out|local|shared"},
            {"--type", NULL, NMO_OPT_STRING, "Parameter type name or GUID"},
            {"--name", NULL, NMO_OPT_STRING, "Parameter name"},
        };
        nmo_opt_val_t vals[4];
        script_write_parsed_t p;
        if (script_parse_write_args(argc, argv, global, opts, 4, vals,
                                    (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3), &p) != NMO_CLI_EXIT_SUCCESS) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        script_param_add_args_t args = {
            .owner_id = vals[0].val.u,
            .kind = vals[1].val.str,
            .type_name = vals[2].val.str,
            .name = vals[3].val.str,
        };
        return script_run_write_parsed(
            &p, "script.param", "script param add", 0u,
            script_param_add_execute, script_param_add_report, &args, &args.common);
    }

    if (strcmp(argv[1], "set") == 0) {
        static const nmo_opt_def_t opts[] = {
            {"--param", NULL, NMO_OPT_UINT, "Parameter ID"},
            {"--value", NULL, NMO_OPT_STRING, "Typed parameter value"},
            SCRIPT_OPT_DEFS_MANAGER_ENTRY,
        };
        nmo_opt_val_t vals[6];
        script_write_parsed_t p;
        script_param_set_args_t args = {0};
        if (script_parse_write_args(argc, argv, global, opts, 6, vals,
                                    (1u << 0) | (1u << 1), &p) != NMO_CLI_EXIT_SUCCESS ||
            !script_parse_manager_entry_opts(&vals[2], &args.manager_entry,
                                             &args.has_manager_entry)) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        args.param_id = vals[0].val.u;
        args.value_str = vals[1].val.str;
        int rc = script_run_write_parsed(
            &p, "script.param", "script param set", 0u,
            script_param_set_execute, script_param_set_report, &args, &args.common);
        script_param_set_args_cleanup(&args);
        return rc;
    }

    if (strcmp(argv[1], "connect") == 0) {
        static const nmo_opt_def_t opts[] = {
            {"--from", NULL, NMO_OPT_UINT, "Source parameter ID"},
            {"--to", NULL, NMO_OPT_UINT, "Target ParameterIn ID"},
        };
        nmo_opt_val_t vals[2];
        script_write_parsed_t p;
        if (script_parse_write_args(argc, argv, global, opts, 2, vals,
                                    (1u << 0) | (1u << 1), &p) != NMO_CLI_EXIT_SUCCESS) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        script_param_connect_args_t args = {
            .source_id = vals[0].val.u,
            .target_id = vals[1].val.u,
        };
        return script_run_write_parsed(
            &p, "script.param", "script param connect", 0u,
            script_param_connect_execute, script_param_connect_report, &args, &args.common);
    }

    if (strcmp(argv[1], "disconnect") == 0) {
        static const nmo_opt_def_t opts[] = {
            {"--to", NULL, NMO_OPT_UINT, "Target ParameterIn ID"},
        };
        nmo_opt_val_t vals[1];
        script_write_parsed_t p;
        if (script_parse_write_args(argc, argv, global, opts, 1, vals,
                                    (1u << 0), &p) != NMO_CLI_EXIT_SUCCESS) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        script_param_disconnect_args_t args = {.target_id = vals[0].val.u};
        return script_run_write_parsed(
            &p, "script.param", "script param disconnect", 0u,
            script_param_disconnect_execute, script_param_disconnect_report, &args, &args.common);
    }

    if (strcmp(argv[1], "remove") == 0) {
        static const nmo_opt_def_t opts[] = {
            {"--param", NULL, NMO_OPT_UINT, "Parameter ID"},
            {"--detach", NULL, NMO_OPT_FLAG, "Detach data-flow references first"},
            {"--interface", NULL, NMO_OPT_STRING,
             "Interface mode: preserve|canonicalize|remove"},
        };
        nmo_opt_val_t vals[3];
        script_write_parsed_t p;
        script_param_remove_args_t args = {0};
        if (script_parse_write_args(argc, argv, global, opts, 3, vals,
                                    (1u << 0), &p) != NMO_CLI_EXIT_SUCCESS ||
            !script_parse_optional_interface_mode(&vals[2], &args.interface_mode)) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        args.param_id = vals[0].val.u;
        args.detach = nmo_opt_flag(&vals[1]);
        return script_run_write_parsed(
            &p, "script.param", "script param remove", 0u,
            script_param_remove_execute, script_param_remove_report, &args, &args.common);
    }

    return script_report_unknown_command("param", "add|set|connect|disconnect|remove", argc, argv);
}

int nmo_cmd_script_op(int argc, char **argv, const nmo_cli_global_opts_t *global)
{
    if (argc < 2 || !argv || !argv[1]) {
        return script_report_unknown_command("op", "add|rewire|remove", argc, argv);
    }

    if (strcmp(argv[1], "add") == 0) {
        static const nmo_opt_def_t opts[] = {
            {"--parent", NULL, NMO_OPT_UINT, "Owner behavior ID"},
            {"--op-guid", NULL, NMO_OPT_STRING, "Operation GUID"},
            {"--in1", NULL, NMO_OPT_UINT, "Input 1 parameter ID"},
            {"--in2", NULL, NMO_OPT_UINT, "Input 2 parameter ID"},
            {"--out", NULL, NMO_OPT_UINT, "Output parameter ID"},
        };
        nmo_opt_val_t vals[5];
        script_write_parsed_t p;
        if (script_parse_write_args(argc, argv, global, opts, 5, vals,
                                    (1u << 0) | (1u << 1), &p) != NMO_CLI_EXIT_SUCCESS) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        script_op_add_args_t args = {
            .parent_id = vals[0].val.u,
            .op_guid = nmo_guid_parse(vals[1].val.str),
            .in1_id = nmo_opt_uint_or(&vals[2], 0u),
            .in2_id = nmo_opt_uint_or(&vals[3], 0u),
            .out_id = nmo_opt_uint_or(&vals[4], 0u),
        };
        if (nmo_guid_is_null(args.op_guid)) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        return script_run_write_parsed(
            &p, "script.op", "script op add", 0u,
            script_op_add_execute, script_op_add_report, &args, &args.common);
    }

    if (strcmp(argv[1], "rewire") == 0) {
        static const nmo_opt_def_t opts[] = {
            {"--op", NULL, NMO_OPT_UINT, "Operation ID"},
            {"--in1", NULL, NMO_OPT_UINT, "Input 1 parameter ID (0 clears)"},
            {"--in2", NULL, NMO_OPT_UINT, "Input 2 parameter ID (0 clears)"},
            {"--out", NULL, NMO_OPT_UINT, "Output parameter ID (0 clears)"},
        };
        nmo_opt_val_t vals[4];
        script_write_parsed_t p;
        if (script_parse_write_args(argc, argv, global, opts, 4, vals,
                                    (1u << 0), &p) != NMO_CLI_EXIT_SUCCESS ||
            (!vals[1].present && !vals[2].present && !vals[3].present)) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        script_op_rewire_args_t args = {.op_id = vals[0].val.u};
        if (vals[1].present) {
            args.slot_flags |= NMO_SCRIPT_EDIT_OP_SLOT_IN1;
            args.in1_id = vals[1].val.u;
        }
        if (vals[2].present) {
            args.slot_flags |= NMO_SCRIPT_EDIT_OP_SLOT_IN2;
            args.in2_id = vals[2].val.u;
        }
        if (vals[3].present) {
            args.slot_flags |= NMO_SCRIPT_EDIT_OP_SLOT_OUT;
            args.out_id = vals[3].val.u;
        }
        return script_run_write_parsed(
            &p, "script.op", "script op rewire", 0u,
            script_op_rewire_execute, script_op_rewire_report, &args, &args.common);
    }

    if (strcmp(argv[1], "remove") == 0) {
        static const nmo_opt_def_t opts[] = {
            {"--op", NULL, NMO_OPT_UINT, "Operation ID"},
            {"--interface", NULL, NMO_OPT_STRING,
             "Interface mode: preserve|canonicalize|remove"},
        };
        nmo_opt_val_t vals[2];
        script_write_parsed_t p;
        script_op_remove_args_t args = {0};
        if (script_parse_write_args(argc, argv, global, opts, 2, vals,
                                    (1u << 0), &p) != NMO_CLI_EXIT_SUCCESS ||
            !script_parse_optional_interface_mode(&vals[1], &args.interface_mode)) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        args.op_id = vals[0].val.u;
        return script_run_write_parsed(
            &p, "script.op", "script op remove", 0u,
            script_op_remove_execute, script_op_remove_report, &args, &args.common);
    }

    return script_report_unknown_command("op", "add|rewire|remove", argc, argv);
}
