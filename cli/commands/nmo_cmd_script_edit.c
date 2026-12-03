/**
 * @file nmo_cmd_script_edit.c
 * @brief nmo script node, io and link: edit the nodes, IOs and links of a script.
 */

#include "nmo_cmd_script_internal.h"

typedef struct script_node_add_args {
    script_command_common_t common;
    uint32_t parent_id;
    nmo_guid_t bb_guid;
    const char *name;
    nmo_manager_entry_options_t manager_entry;
    bool has_manager_entry;
    nmo_object_id_t node_id;
} script_node_add_args_t;

typedef struct script_node_remove_args {
    script_command_common_t common;
    uint32_t parent_id;
    uint32_t node_id;
    nmo_script_edit_interface_mode_t interface_mode;
} script_node_remove_args_t;

typedef struct script_io_add_args {
    script_command_common_t common;
    uint32_t behavior_id;
    nmo_script_edit_io_kind_t kind;
    const char *name;
    nmo_object_id_t io_id;
} script_io_add_args_t;

typedef struct script_io_rename_args {
    script_command_common_t common;
    uint32_t io_id;
    const char *name;
} script_io_rename_args_t;

typedef struct script_io_remove_args {
    script_command_common_t common;
    uint32_t io_id;
    nmo_script_edit_interface_mode_t interface_mode;
} script_io_remove_args_t;

typedef struct script_link_add_args {
    script_command_common_t common;
    uint32_t parent_id;
    uint32_t from_id;
    uint32_t to_id;
    uint32_t delay;
    nmo_object_id_t link_id;
} script_link_add_args_t;

typedef struct script_link_rewire_args {
    script_command_common_t common;
    uint32_t link_id;
    uint32_t from_id;
    uint32_t to_id;
} script_link_rewire_args_t;

typedef struct script_link_set_delay_args {
    script_command_common_t common;
    uint32_t link_id;
    uint32_t delay;
} script_link_set_delay_args_t;

typedef struct script_link_remove_args {
    script_command_common_t common;
    uint32_t parent_id;
    uint32_t link_id;
    nmo_script_edit_interface_mode_t interface_mode;
} script_link_remove_args_t;

static nmo_status_t script_node_add_execute(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    script_node_add_args_t *args = (script_node_add_args_t *)user_data;
    if (!args || executor == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing script node add arguments");
    }

    nmo_edit_plan_t *plan = NULL;
    nmo_status_t rc = nmo_edit_plan_create(&plan);
    if (rc == NMO_OK) {
        nmo_add_node_options_t options = {
            .manager_entry = args->manager_entry,
        };
        rc = nmo_edit_plan_add_node_ex(
            plan, args->parent_id, args->bb_guid, args->name,
            args->has_manager_entry ? &options : NULL);
    }
    return script_exec_plan_and_destroy(executor, &args->common, plan, rc,
                                        &args->node_id);
}

static int script_node_add_report(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    script_node_add_args_t *args = (script_node_add_args_t *)user_data;
    if (!args) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = script_report_new(ctx, &args->common, dry_run, output_path);
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "parent_id", NULL, args->parent_id) &&
              nmo_cli_record_uint(rec, "node_id", NULL, args->node_id);
    if (args->has_manager_entry) {
        ok = ok && script_add_manager_entry(rec, &args->manager_entry);
    }
    ok = ok && nmo_cli_record_raw_fmt(rec, "Created script node #%u in behavior #%u\n",
                                      args->node_id, args->parent_id);
    return script_report_emit(ctx, rec, ok, dry_run, output_path, "script.node.add");
}

static nmo_status_t script_node_remove_execute(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    script_node_remove_args_t *args = (script_node_remove_args_t *)user_data;
    nmo_document_t *document = NULL;
    nmo_edit_plan_t *plan = NULL;
    nmo_status_t rc = NMO_OK;

    if (!args || executor == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing script node remove arguments");
    }
    document = nmo_behavior_execution_document(executor);

    if (args->interface_mode == NMO_SCRIPT_EDIT_INTERFACE_PRESERVE) {
        rc = script_check_node_removal_preserves_interface(
            document, args->parent_id, args->node_id,
            "--interface canonicalize to drop them, or --interface remove to drop the interface");
        if (rc != NMO_OK) {
            return rc;
        }
    }

    rc = nmo_edit_plan_create(&plan);
    if (rc == NMO_OK) {
        rc = nmo_edit_plan_add_remove_node(
            plan, args->parent_id, args->node_id, 0u);
    }
    if (rc == NMO_OK &&
        args->interface_mode != NMO_SCRIPT_EDIT_INTERFACE_PRESERVE) {
        rc = nmo_edit_plan_add_interface_policy(
            plan, args->parent_id, args->interface_mode);
    }
    return script_exec_plan_and_destroy(executor, &args->common, plan, rc, NULL);
}

static int script_node_remove_report(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    script_node_remove_args_t *args = (script_node_remove_args_t *)user_data;
    if (!args) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = script_report_new(ctx, &args->common, dry_run, output_path);
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "parent_id", NULL, args->parent_id) &&
              nmo_cli_record_uint(rec, "node_id", NULL, args->node_id) &&
              script_record_str_or_null(rec, "interface_mode",
                                        script_interface_mode_string(args->interface_mode)) &&
              nmo_cli_record_raw_fmt(rec, "Removed script node #%u from behavior #%u\n",
                                     args->node_id, args->parent_id) &&
              nmo_cli_record_raw_fmt(rec, "Interface mode: %s\n",
                                     script_interface_mode_string(args->interface_mode));
    return script_report_emit(ctx, rec, ok, dry_run, output_path, "script.node.remove");
}

static nmo_status_t script_io_add_execute(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    script_io_add_args_t *args = (script_io_add_args_t *)user_data;
    if (!args || executor == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing script io add arguments");
    }

    nmo_edit_plan_t *plan = NULL;
    nmo_status_t rc = nmo_edit_plan_create(&plan);
    if (rc == NMO_OK) {
        rc = nmo_edit_plan_add_io(
            plan, args->behavior_id, args->kind, args->name);
    }
    return script_exec_plan_and_destroy(executor, &args->common, plan, rc,
                                        &args->io_id);
}

static int script_io_add_report(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    script_io_add_args_t *args = (script_io_add_args_t *)user_data;
    if (!args) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = script_report_new(ctx, &args->common, dry_run, output_path);
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "behavior_id", NULL, args->behavior_id) &&
              nmo_cli_record_uint(rec, "io_id", NULL, args->io_id) &&
              nmo_cli_record_raw_fmt(rec, "Created IO #%u on behavior #%u\n",
                                     args->io_id, args->behavior_id);
    return script_report_emit(ctx, rec, ok, dry_run, output_path, "script.io.add");
}

static nmo_status_t script_io_rename_execute(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    script_io_rename_args_t *args = (script_io_rename_args_t *)user_data;
    if (!args || executor == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing script io rename arguments");
    }

    nmo_edit_plan_t *plan = NULL;
    nmo_status_t rc = nmo_edit_plan_create(&plan);
    if (rc == NMO_OK) {
        rc = nmo_edit_plan_add_rename_io(plan, args->io_id, args->name);
    }
    return script_exec_plan_and_destroy(executor, &args->common, plan, rc, NULL);
}

static int script_io_rename_report(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    script_io_rename_args_t *args = (script_io_rename_args_t *)user_data;
    if (!args) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = script_report_new(ctx, &args->common, dry_run, output_path);
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "io_id", NULL, args->io_id) &&
              nmo_cli_record_raw_fmt(rec, "Renamed IO #%u\n", args->io_id);
    return script_report_emit(ctx, rec, ok, dry_run, output_path, "script.io.rename");
}

static nmo_status_t script_io_remove_execute(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    script_io_remove_args_t *args = (script_io_remove_args_t *)user_data;
    nmo_document_t *document = NULL;
    nmo_edit_plan_t *plan = NULL;
    nmo_status_t rc = NMO_OK;
    nmo_object_id_t interface_behavior_id = 0u;

    if (!args || executor == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing script io remove arguments");
    }
    document = nmo_behavior_execution_document(executor);
    interface_behavior_id = script_interface_root_for_object(document,
                                                                       args->io_id);
    if (interface_behavior_id == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Failed to resolve script interface root");
    }

    rc = nmo_edit_plan_create(&plan);
    if (rc == NMO_OK) {
        rc = nmo_edit_plan_add_remove_io(plan, args->io_id, false);
    }
    if (rc == NMO_OK &&
        args->interface_mode != NMO_SCRIPT_EDIT_INTERFACE_PRESERVE) {
        rc = nmo_edit_plan_add_interface_policy(
            plan, interface_behavior_id, args->interface_mode);
    }
    return script_exec_plan_and_destroy(executor, &args->common, plan, rc, NULL);
}

static int script_io_remove_report(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    script_io_remove_args_t *args = (script_io_remove_args_t *)user_data;
    if (!args) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = script_report_new(ctx, &args->common, dry_run, output_path);
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "io_id", NULL, args->io_id) &&
              script_record_str_or_null(rec, "interface_mode",
                                        script_interface_mode_string(args->interface_mode)) &&
              nmo_cli_record_raw_fmt(rec, "Removed IO #%u\n", args->io_id) &&
              nmo_cli_record_raw_fmt(rec, "Interface mode: %s\n",
                                     script_interface_mode_string(args->interface_mode));
    return script_report_emit(ctx, rec, ok, dry_run, output_path, "script.io.remove");
}

static nmo_status_t script_link_add_execute(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    script_link_add_args_t *args = (script_link_add_args_t *)user_data;
    if (!args || executor == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing script link add arguments");
    }

    nmo_edit_plan_t *plan = NULL;
    nmo_status_t rc = nmo_edit_plan_create(&plan);
    if (rc == NMO_OK) {
        rc = nmo_edit_plan_add_behavior_link(
            plan,
            args->parent_id,
            args->from_id,
            NULL,
            args->to_id,
            NULL,
            args->delay);
    }
    return script_exec_plan_and_destroy(executor, &args->common, plan, rc,
                                        &args->link_id);
}

static int script_link_add_report(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    script_link_add_args_t *args = (script_link_add_args_t *)user_data;
    if (!args) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = script_report_new(ctx, &args->common, dry_run, output_path);
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "parent_id", NULL, args->parent_id) &&
              nmo_cli_record_uint(rec, "link_id", NULL, args->link_id) &&
              nmo_cli_record_uint(rec, "from_id", NULL, args->from_id) &&
              nmo_cli_record_uint(rec, "to_id", NULL, args->to_id) &&
              nmo_cli_record_uint(rec, "delay", NULL, args->delay) &&
              nmo_cli_record_raw_fmt(rec, "Created link #%u: #%u -> #%u in behavior #%u\n",
                                     args->link_id, args->from_id, args->to_id, args->parent_id);
    return script_report_emit(ctx, rec, ok, dry_run, output_path, "script.link.add");
}

static nmo_status_t script_link_rewire_execute(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    script_link_rewire_args_t *args = (script_link_rewire_args_t *)user_data;
    if (!args || executor == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing script link rewire arguments");
    }

    nmo_edit_plan_t *plan = NULL;
    nmo_status_t rc = nmo_edit_plan_create(&plan);
    if (rc == NMO_OK) {
        rc = nmo_edit_plan_add_rewire_behavior_link(
            plan, args->link_id, args->from_id, args->to_id);
    }
    return script_exec_plan_and_destroy(executor, &args->common, plan, rc, NULL);
}

static int script_link_rewire_report(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    script_link_rewire_args_t *args = (script_link_rewire_args_t *)user_data;
    if (!args) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = script_report_new(ctx, &args->common, dry_run, output_path);
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "link_id", NULL, args->link_id);
    if (args->from_id != 0u) {
        ok = ok && nmo_cli_record_uint(rec, "from_id", NULL, args->from_id);
    }
    if (args->to_id != 0u) {
        ok = ok && nmo_cli_record_uint(rec, "to_id", NULL, args->to_id);
    }
    ok = ok && nmo_cli_record_raw_fmt(rec, "Rewired link #%u\n", args->link_id);
    return script_report_emit(ctx, rec, ok, dry_run, output_path, "script.link.rewire");
}

static nmo_status_t script_link_set_delay_execute(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    script_link_set_delay_args_t *args =
        (script_link_set_delay_args_t *)user_data;
    if (!args || executor == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing script link set-delay arguments");
    }

    nmo_edit_plan_t *plan = NULL;
    nmo_status_t rc = nmo_edit_plan_create(&plan);
    if (rc == NMO_OK) {
        rc = nmo_edit_plan_add_set_behavior_link_delay(
            plan, args->link_id, args->delay);
    }
    return script_exec_plan_and_destroy(executor, &args->common, plan, rc, NULL);
}

static int script_link_set_delay_report(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    script_link_set_delay_args_t *args =
        (script_link_set_delay_args_t *)user_data;
    if (!args) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = script_report_new(ctx, &args->common, dry_run, output_path);
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "link_id", NULL, args->link_id) &&
              nmo_cli_record_uint(rec, "delay", NULL, args->delay) &&
              nmo_cli_record_raw_fmt(rec, "Set link #%u delay to %u\n",
                                     args->link_id, args->delay);
    return script_report_emit(ctx, rec, ok, dry_run, output_path, "script.link.set-delay");
}

static nmo_status_t script_link_remove_execute(
    nmo_behavior_execution_t *executor,
    void *user_data)
{
    script_link_remove_args_t *args = (script_link_remove_args_t *)user_data;
    nmo_edit_plan_t *plan = NULL;
    nmo_status_t rc = NMO_OK;

    if (!args || executor == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Missing script link remove arguments");
    }
    rc = nmo_edit_plan_create(&plan);
    if (rc == NMO_OK) {
        rc = nmo_edit_plan_add_remove_behavior_link(
            plan, args->parent_id, args->link_id);
    }
    if (rc == NMO_OK) {
        rc = nmo_edit_plan_add_interface_policy(
            plan, args->parent_id, args->interface_mode);
    }
    return script_exec_plan_and_destroy(executor, &args->common, plan, rc, NULL);
}

static int script_link_remove_report(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    script_link_remove_args_t *args = (script_link_remove_args_t *)user_data;
    if (!args) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = script_report_new(ctx, &args->common, dry_run, output_path);
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "parent_id", NULL, args->parent_id) &&
              nmo_cli_record_uint(rec, "link_id", NULL, args->link_id) &&
              script_record_str_or_null(rec, "interface_mode",
                                        script_interface_mode_string(args->interface_mode)) &&
              nmo_cli_record_raw_fmt(rec, "Removed link #%u from behavior #%u\n",
                                     args->link_id, args->parent_id) &&
              nmo_cli_record_raw_fmt(rec, "Interface mode: %s\n",
                                     script_interface_mode_string(args->interface_mode));
    return script_report_emit(ctx, rec, ok, dry_run, output_path, "script.link.remove");
}

int nmo_cmd_script_node(int argc, char **argv, const nmo_cli_global_opts_t *global)
{
    if (argc < 2 || !argv || !argv[1]) {
        return script_report_unknown_command("node", "add|remove", argc, argv);
    }

    if (strcmp(argv[1], "add") == 0) {
        static const nmo_opt_def_t opts[] = {
            {"--parent", NULL, NMO_OPT_UINT, "Parent behavior ID"},
            {"--bb-guid", NULL, NMO_OPT_STRING, "Building block GUID"},
            {"--name", NULL, NMO_OPT_STRING, "Behavior name"},
            SCRIPT_OPT_DEFS_MANAGER_ENTRY,
        };
        nmo_opt_val_t vals[7];
        script_write_parsed_t p;
        script_node_add_args_t args = {0};
        if (script_parse_write_args(argc, argv, global, opts, 7, vals,
                                    (1u << 0) | (1u << 1), &p) != NMO_CLI_EXIT_SUCCESS ||
            !script_parse_manager_entry_opts(&vals[3], &args.manager_entry,
                                             &args.has_manager_entry)) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        args.parent_id = vals[0].val.u;
        args.bb_guid = nmo_guid_parse(vals[1].val.str);
        args.name = nmo_opt_str(&vals[2]);
        if (nmo_guid_is_null(args.bb_guid)) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        return script_run_write_parsed(
            &p, "script.node", "script node add",
            nmo_behavior_execute_options_default().validation_flags,
            script_node_add_execute, script_node_add_report, &args, &args.common);
    }

    if (strcmp(argv[1], "remove") == 0) {
        static const nmo_opt_def_t opts[] = {
            {"--parent", NULL, NMO_OPT_UINT, "Parent behavior ID"},
            {"--node", NULL, NMO_OPT_UINT, "Node ID"},
            {"--interface", NULL, NMO_OPT_STRING,
             "Interface mode: preserve|canonicalize|remove"},
        };
        nmo_opt_val_t vals[3];
        script_write_parsed_t p;
        script_node_remove_args_t args = {0};
        if (script_parse_write_args(argc, argv, global, opts, 3, vals,
                                    (1u << 0) | (1u << 1), &p) != NMO_CLI_EXIT_SUCCESS ||
            !script_parse_optional_interface_mode(&vals[2], &args.interface_mode)) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        args.parent_id = vals[0].val.u;
        args.node_id = vals[1].val.u;
        return script_run_write_parsed(
            &p, "script.node", "script node remove", 0u,
            script_node_remove_execute, script_node_remove_report, &args, &args.common);
    }

    return script_report_unknown_command("node", "add|remove", argc, argv);
}

int nmo_cmd_script_io(int argc, char **argv, const nmo_cli_global_opts_t *global)
{
    if (argc < 2 || !argv || !argv[1]) {
        return script_report_unknown_command("io", "add|rename|remove", argc, argv);
    }
    const uint32_t default_flags = nmo_behavior_execute_options_default().validation_flags;

    if (strcmp(argv[1], "add") == 0) {
        static const nmo_opt_def_t opts[] = {
            {"--behavior", NULL, NMO_OPT_UINT, "Owner behavior ID"},
            {"--kind", NULL, NMO_OPT_STRING, "input|output"},
            {"--name", NULL, NMO_OPT_STRING, "IO name"},
        };
        nmo_opt_val_t vals[3];
        script_write_parsed_t p;
        if (script_parse_write_args(argc, argv, global, opts, 3, vals,
                                    (1u << 0) | (1u << 1) | (1u << 2), &p) != NMO_CLI_EXIT_SUCCESS) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        script_io_add_args_t args = {
            .behavior_id = vals[0].val.u,
            .kind = strcmp(vals[1].val.str, "output") == 0
                ? NMO_SCRIPT_EDIT_IO_OUTPUT
                : NMO_SCRIPT_EDIT_IO_INPUT,
            .name = vals[2].val.str,
        };
        return script_run_write_parsed(
            &p, "script.io", "script io add", default_flags,
            script_io_add_execute, script_io_add_report, &args, &args.common);
    }

    if (strcmp(argv[1], "rename") == 0) {
        static const nmo_opt_def_t opts[] = {
            {"--io", NULL, NMO_OPT_UINT, "IO ID"},
            {"--name", NULL, NMO_OPT_STRING, "New IO name"},
        };
        nmo_opt_val_t vals[2];
        script_write_parsed_t p;
        if (script_parse_write_args(argc, argv, global, opts, 2, vals,
                                    (1u << 0) | (1u << 1), &p) != NMO_CLI_EXIT_SUCCESS) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        script_io_rename_args_t args = {
            .io_id = vals[0].val.u,
            .name = vals[1].val.str,
        };
        return script_run_write_parsed(
            &p, "script.io", "script io rename", default_flags,
            script_io_rename_execute, script_io_rename_report, &args, &args.common);
    }

    if (strcmp(argv[1], "remove") == 0) {
        static const nmo_opt_def_t opts[] = {
            {"--io", NULL, NMO_OPT_UINT, "IO ID"},
            {"--interface", NULL, NMO_OPT_STRING,
             "Interface mode: preserve|canonicalize|remove"},
        };
        nmo_opt_val_t vals[2];
        script_write_parsed_t p;
        script_io_remove_args_t args = {0};
        if (script_parse_write_args(argc, argv, global, opts, 2, vals,
                                    (1u << 0), &p) != NMO_CLI_EXIT_SUCCESS ||
            !script_parse_optional_interface_mode(&vals[1], &args.interface_mode)) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        args.io_id = vals[0].val.u;
        return script_run_write_parsed(
            &p, "script.io", "script io remove", 0u,
            script_io_remove_execute, script_io_remove_report, &args, &args.common);
    }

    return script_report_unknown_command("io", "add|rename|remove", argc, argv);
}

int nmo_cmd_script_link(int argc, char **argv, const nmo_cli_global_opts_t *global)
{
    if (argc < 2 || !argv || !argv[1]) {
        return script_report_unknown_command("link", "add|rewire|set-delay|remove", argc, argv);
    }

    if (strcmp(argv[1], "add") == 0) {
        static const nmo_opt_def_t opts[] = {
            {"--parent", NULL, NMO_OPT_UINT, "Parent behavior ID"},
            {"--from", NULL, NMO_OPT_UINT, "Source IO ID"},
            {"--to", NULL, NMO_OPT_UINT, "Target IO ID"},
            {"--delay", NULL, NMO_OPT_UINT, "Activation delay"},
        };
        nmo_opt_val_t vals[4];
        script_write_parsed_t p;
        if (script_parse_write_args(argc, argv, global, opts, 4, vals,
                                    (1u << 0) | (1u << 1) | (1u << 2), &p) != NMO_CLI_EXIT_SUCCESS) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        script_link_add_args_t args = {
            .parent_id = vals[0].val.u,
            .from_id = vals[1].val.u,
            .to_id = vals[2].val.u,
            .delay = nmo_opt_uint_or(&vals[3], 1u),
        };
        return script_run_write_parsed(
            &p, "script.link", "script link add", 0u,
            script_link_add_execute, script_link_add_report, &args, &args.common);
    }

    if (strcmp(argv[1], "rewire") == 0) {
        static const nmo_opt_def_t opts[] = {
            {"--link", NULL, NMO_OPT_UINT, "Link ID"},
            {"--from", NULL, NMO_OPT_UINT, "Source IO ID"},
            {"--to", NULL, NMO_OPT_UINT, "Target IO ID"},
        };
        nmo_opt_val_t vals[3];
        script_write_parsed_t p;
        if (script_parse_write_args(argc, argv, global, opts, 3, vals,
                                    (1u << 0), &p) != NMO_CLI_EXIT_SUCCESS ||
            (!vals[1].present && !vals[2].present)) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        script_link_rewire_args_t args = {
            .link_id = vals[0].val.u,
            .from_id = nmo_opt_uint_or(&vals[1], 0u),
            .to_id = nmo_opt_uint_or(&vals[2], 0u),
        };
        return script_run_write_parsed(
            &p, "script.link", "script link rewire", 0u,
            script_link_rewire_execute, script_link_rewire_report, &args, &args.common);
    }

    if (strcmp(argv[1], "set-delay") == 0) {
        static const nmo_opt_def_t opts[] = {
            {"--link", NULL, NMO_OPT_UINT, "Link ID"},
            {"--delay", NULL, NMO_OPT_UINT, "Activation delay"},
        };
        nmo_opt_val_t vals[2];
        script_write_parsed_t p;
        if (script_parse_write_args(argc, argv, global, opts, 2, vals,
                                    (1u << 0) | (1u << 1), &p) != NMO_CLI_EXIT_SUCCESS) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        script_link_set_delay_args_t args = {
            .link_id = vals[0].val.u,
            .delay = vals[1].val.u,
        };
        return script_run_write_parsed(
            &p, "script.link", "script link set-delay", 0u,
            script_link_set_delay_execute, script_link_set_delay_report, &args, &args.common);
    }

    if (strcmp(argv[1], "remove") == 0) {
        static const nmo_opt_def_t opts[] = {
            {"--parent", NULL, NMO_OPT_UINT, "Parent behavior ID"},
            {"--link", NULL, NMO_OPT_UINT, "Link ID"},
            {"--interface", NULL, NMO_OPT_STRING,
             "Interface mode: preserve|canonicalize|remove"},
        };
        nmo_opt_val_t vals[3];
        script_write_parsed_t p;
        script_link_remove_args_t args = {0};
        if (script_parse_write_args(argc, argv, global, opts, 3, vals,
                                    (1u << 0) | (1u << 1), &p) != NMO_CLI_EXIT_SUCCESS ||
            !script_parse_optional_interface_mode(&vals[2], &args.interface_mode)) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        args.parent_id = vals[0].val.u;
        args.link_id = vals[1].val.u;
        return script_run_write_parsed(
            &p, "script.link", "script link remove", 0u,
            script_link_remove_execute, script_link_remove_report, &args, &args.common);
    }

    return script_report_unknown_command("link", "add|rewire|set-delay|remove", argc, argv);
}
