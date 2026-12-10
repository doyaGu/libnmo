#include "nmo_cli_write.h"

#include "nmo_cmd_ctx.h"

#include "core/nmo_error.h"
#include "core/nmo_parse.h"
#include "document/nmo_save_options.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int nmo_cli_write_init_ctx(
    nmo_cmd_ctx_t *ctx,
    const char *input_path,
    const nmo_cli_global_opts_t *global)
{
    if (ctx == NULL || input_path == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    return nmo_cmd_ctx_init_with_file(ctx, input_path, global);
}

int nmo_cli_save_document(
    nmo_document_t *document,
    const char *output_path,
    const nmo_save_options_t *save_opts)
{
    if (document == NULL || output_path == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    int save_rc = nmo_document_save_file(document, output_path, save_opts);
    if (save_rc != NMO_OK) {
        const char *detail = nmo_last_error_message();
        fprintf(stderr, "Error saving file: %s", nmo_error_string(save_rc));
        if (detail != NULL && detail[0] != '\0') {
            fprintf(stderr, ": %s", detail);
        }
        fputc('\n', stderr);
        return NMO_CLI_EXIT_IO_ERROR;
    }

    return NMO_CLI_EXIT_SUCCESS;
}

int nmo_cli_run_write_command(
    const char *input_path,
    const char *output_path,
    bool dry_run,
    const nmo_cli_global_opts_t *global,
    const nmo_cli_write_spec_t *spec,
    nmo_cli_write_mutate_fn mutate,
    nmo_cli_write_report_fn report,
    void *user_data)
{
    if (input_path == NULL || spec == NULL || mutate == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    if (spec->output_required_unless_dry_run && !dry_run && output_path == NULL) {
        nmo_cli_print_missing_output(global, "-o/--output is required (or use --dry-run)");
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    nmo_cmd_ctx_t ctx;
    int rc = nmo_cli_write_init_ctx(&ctx, input_path, global);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }

    rc = mutate(&ctx, dry_run, output_path, user_data);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return nmo_cmd_ctx_done(&ctx, rc);
    }

    bool should_save = !dry_run && output_path != NULL;
    if (should_save && spec->should_save != NULL) {
        should_save = spec->should_save(dry_run, output_path, user_data);
    }

    if (should_save) {
        nmo_save_options_t save_opts = nmo_tool_owner_save_options_default();
        int save_rc = nmo_cli_save_document(ctx.document, output_path, &save_opts);
        if (save_rc != NMO_CLI_EXIT_SUCCESS) {
            return nmo_cmd_ctx_done(&ctx, save_rc);
        }
    }

    if (report != NULL) {
        rc = report(&ctx, dry_run, output_path, user_data);
        if (rc != NMO_CLI_EXIT_SUCCESS) {
            return nmo_cmd_ctx_done(&ctx, rc);
        }
    }

    return nmo_cmd_ctx_done(&ctx, NMO_CLI_EXIT_SUCCESS);
}

int nmo_cli_write_finish_edit(
    nmo_document_edit_t *edit,
    nmo_status_t op_rc,
    bool dry_run,
    const char *action_desc)
{
    if (op_rc != NMO_OK) {
        if (edit != NULL) {
            nmo_document_edit_rollback(edit);
        }
        fprintf(stderr, "Error: Failed to %s: %s\n",
                action_desc ? action_desc : "apply edit", nmo_error_string(op_rc));
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }
    if (dry_run) {
        if (edit != NULL) {
            nmo_document_edit_rollback(edit);
        }
        return NMO_CLI_EXIT_SUCCESS;
    }
    nmo_status_t rc = nmo_document_edit_commit(edit);
    if (rc != NMO_OK) {
        fprintf(stderr, "Error: Failed to commit edit: %s\n", nmo_error_string(rc));
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }
    return NMO_CLI_EXIT_SUCCESS;
}

int nmo_cli_prepare_write_selector(
    const nmo_opt_val_t *id_val,
    const nmo_opt_val_t *name_val,
    const nmo_opt_result_t *r,
    size_t positional_tail_count,
    nmo_class_id_t required_base_class,
    const char *selector_label,
    const char *type_label,
    const char *usage,
    nmo_core_object_selector_t *out_selector,
    int *out_value_offset,
    const char **out_file_path)
{
    if (id_val == NULL || name_val == NULL || r == NULL ||
        out_selector == NULL || out_file_path == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    bool has_selector_opt = id_val->present || name_val->present;
    size_t min_pos = positional_tail_count + 1u + (has_selector_opt ? 0u : 1u);
    if (r->pos_count < min_pos) {
        if (usage != NULL) {
            fprintf(stderr, "%s\n", usage);
        }
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    const char *positional_id = has_selector_opt ? NULL : r->pos_args[0];
    if (out_value_offset != NULL) {
        *out_value_offset = has_selector_opt ? 0 : 1;
    }
    *out_file_path = r->pos_args[r->pos_count - 1];
    *out_selector = (nmo_core_object_selector_t){
        .has_id = id_val->present,
        .id = nmo_opt_uint_or(id_val, 0),
        .positional_id = positional_id,
        .name = nmo_opt_str(name_val),
        .required_base_class = required_base_class,
        .selector_label = selector_label,
        .type_label = type_label,
    };
    return NMO_CLI_EXIT_SUCCESS;
}

int nmo_cli_reject_in_session_output_option(bool present)
{
    if (!present) {
        return NMO_CLI_EXIT_SUCCESS;
    }
    fprintf(stderr,
            "Error: REPL mutations update the loaded session; use 'save <path>' to write a file\n");
    return NMO_CLI_EXIT_ARG_ERROR;
}

int nmo_cli_write_emit_record(
    nmo_cmd_ctx_t *c,
    nmo_cli_record_t *rec,
    bool ok,
    bool dry_run,
    const char *dry_run_suffix,
    const char *output_path,
    const char *cmd_name,
    bool colorize)
{
    if (!dry_run && output_path) {
        ok = ok && nmo_cli_record_str(rec, "output", NULL, output_path);
        ok = ok && nmo_cli_record_raw_fmt(rec, "Saved to: %s\n", output_path);
    } else if (dry_run && dry_run_suffix && dry_run_suffix[0] != '\0') {
        ok = ok && nmo_cli_record_raw_fmt(rec, "%s", dry_run_suffix);
    }
    return nmo_cmd_ctx_emit_checked_record(c, rec, ok, cmd_name, 0, colorize);
}

int nmo_cli_edit_status_to_exit_code(nmo_status_t status)
{
    return (status == NMO_ERR_INVALID_ARGUMENT || status == NMO_ERR_NOT_FOUND)
        ? NMO_CLI_EXIT_ARG_ERROR
        : NMO_CLI_EXIT_INTERNAL_ERROR;
}

void nmo_cli_print_edit_op_failure(
    const char *prefix,
    nmo_status_t status,
    const nmo_edit_operation_result_t *failed_op)
{
    fprintf(stderr, "Error: %s: %s",
            prefix ? prefix : "edit operation failed",
            nmo_error_string(status));
    if (failed_op && failed_op->diagnostic_code) {
        fprintf(stderr, " (%s)", failed_op->diagnostic_code);
    }
    if (failed_op && failed_op->diagnostic_message) {
        fprintf(stderr, ": %s", failed_op->diagnostic_message);
    }
    fputc('\n', stderr);
}

nmo_status_t nmo_cli_execute_edit_plan(
    nmo_document_t *document,
    const nmo_edit_plan_t *plan,
    bool dry_run,
    nmo_edit_report_t *out_report,
    bool *out_report_ready)
{
    if (out_report != NULL) {
        nmo_status_t init_status = nmo_edit_report_init(out_report);
        if (init_status != NMO_OK) {
            return init_status;
        }
        if (out_report_ready != NULL) {
            *out_report_ready = true;
        }
    }
    nmo_edit_executor_options_t options = nmo_edit_executor_options_default();
    options.dry_run = dry_run;
    return nmo_edit_executor_execute(document, plan, &options, out_report);
}

bool nmo_cli_parse_compress_option(const char *str, nmo_save_options_t *opts)
{
    int32_t val = 0;
    if (str == NULL || nmo_parse_i32_range(str, 0, 9, &val) != NMO_OK) {
        fprintf(stderr, "Error: Invalid compression level '%s' (must be 0-9)\n",
                str ? str : "");
        return false;
    }
    if (opts != NULL) {
        opts->compression_level = (int)val;
        if (val == 0) {
            opts->flags &= ~(uint32_t)NMO_SAVE_COMPRESSED;
            opts->compress_header = false;
            opts->compress_data = false;
        } else {
            opts->flags |= NMO_SAVE_COMPRESSED;
            opts->compress_header = true;
            opts->compress_data = true;
        }
    }
    return true;
}

void nmo_cli_group_list_free(nmo_cli_group_list_t *list)
{
    if (list == NULL) {
        return;
    }
    free(list->names);
    free(list->storage);
    list->names = NULL;
    list->storage = NULL;
    list->count = 0u;
}

bool nmo_cli_parse_group_csv(const char *csv, nmo_cli_group_list_t *out)
{
    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    if (csv == NULL || csv[0] == '\0') {
        return true;
    }
    size_t len = strlen(csv);
    char *copy = (char *)malloc(len + 1u);
    if (!copy) {
        fprintf(stderr, "Error: Out of memory parsing group list\n");
        return false;
    }
    memcpy(copy, csv, len + 1u);

    size_t max_items = 1u;
    for (size_t i = 0u; i < len; ++i) {
        if (copy[i] == ',') {
            max_items++;
        }
    }
    const char **names = (const char **)malloc(max_items * sizeof(*names));
    if (!names) {
        free(copy);
        fprintf(stderr, "Error: Out of memory parsing group list\n");
        return false;
    }

    size_t count = 0u;
    char *p = copy;
    while (*p != '\0') {
        char *comma = strchr(p, ',');
        if (comma != NULL) {
            *comma = '\0';
        }
        while (*p == ' ' || *p == '\t') p++;
        size_t slen = strlen(p);
        while (slen > 0u && (p[slen - 1u] == ' ' || p[slen - 1u] == '\t')) {
            p[--slen] = '\0';
        }
        if (slen > 0u) {
            names[count++] = p;
        }
        if (comma == NULL) {
            break;
        }
        p = comma + 1;
    }
    out->storage = copy;
    out->names = names;
    out->count = count;
    return true;
}

bool nmo_cli_build_optimize_options(
    const char *keep_unique_csv,
    const char *collider_csv,
    bool has_normal_tol,
    float normal_tol,
    nmo_cli_group_list_t *keep_unique_buf,
    nmo_cli_group_list_t *collider_buf,
    nmo_document_optimize_options_t *out_opts)
{
    if (!keep_unique_buf || !collider_buf || !out_opts) {
        return false;
    }
    memset(keep_unique_buf, 0, sizeof(*keep_unique_buf));
    memset(collider_buf, 0, sizeof(*collider_buf));
    /* Scripts observe mesh identity and index vertices, faces, corners and materials. */
    *out_opts = (nmo_document_optimize_options_t){
        .mesh = {
            .omit_derivable_normals = true,
            .normal_tolerance = NMO_MESH_OPTIMIZE_DEFAULT_NORMAL_TOLERANCE,
        },
    };

    if (has_normal_tol) {
        if (!isfinite(normal_tol) || normal_tol < 0.0f) {
            fprintf(stderr, "Error: Invalid --normal-tol (must be finite and >= 0)\n");
            return false;
        }
        out_opts->mesh.normal_tolerance = normal_tol;
    }
    if (!nmo_cli_parse_group_csv(keep_unique_csv, keep_unique_buf)) {
        return false;
    }
    if (!nmo_cli_parse_group_csv(collider_csv, collider_buf)) {
        nmo_cli_group_list_free(keep_unique_buf);
        return false;
    }
    out_opts->keep_unique_groups = keep_unique_buf->names;
    out_opts->keep_unique_group_count = keep_unique_buf->count;
    out_opts->collider_groups = collider_buf->names;
    out_opts->collider_group_count = collider_buf->count;
    return true;
}
