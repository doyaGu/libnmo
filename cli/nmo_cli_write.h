#ifndef NMO_CLI_WRITE_H
#define NMO_CLI_WRITE_H

#include "nmo_cli_common.h"
#include "nmo_cmd_core.h"
#include "nmo_opt.h"

#include "document/nmo_document_edit.h"
#include "document/nmo_document_save.h"
#include "edit/nmo_edit_plan.h"
#include "object/nmo_mesh_optimize.h"

#include <stdbool.h>
#include <stddef.h>

typedef struct nmo_cmd_ctx nmo_cmd_ctx_t;

typedef int (*nmo_cli_write_mutate_fn)(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data);

typedef int (*nmo_cli_write_report_fn)(
    nmo_cmd_ctx_t *ctx,
    bool dry_run,
    const char *output_path,
    void *user_data);

typedef bool (*nmo_cli_write_should_save_fn)(
    bool dry_run,
    const char *output_path,
    void *user_data);

typedef struct nmo_cli_write_spec {
    const char *command_name;
    bool output_required_unless_dry_run;
    nmo_cli_write_should_save_fn should_save;
} nmo_cli_write_spec_t;

int nmo_cli_run_write_command(
    const char *input_path,
    const char *output_path,
    bool dry_run,
    const nmo_cli_global_opts_t *global,
    const nmo_cli_write_spec_t *spec,
    nmo_cli_write_mutate_fn mutate,
    nmo_cli_write_report_fn report,
    void *user_data);

int nmo_cli_write_init_ctx(
    nmo_cmd_ctx_t *ctx,
    const char *input_path,
    const nmo_cli_global_opts_t *global);

int nmo_cli_save_document(
    nmo_document_t *document,
    const char *output_path,
    const nmo_save_options_t *save_opts);

int nmo_cli_write_finish_edit(
    nmo_document_edit_t *edit,
    nmo_status_t op_rc,
    bool dry_run,
    const char *action_desc);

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
    const char **out_file_path);

int nmo_cli_reject_in_session_output_option(bool present);

int nmo_cli_write_emit_record(
    nmo_cmd_ctx_t *c,
    nmo_cli_record_t *rec,
    bool ok,
    bool dry_run,
    const char *dry_run_suffix,
    const char *output_path,
    const char *cmd_name,
    bool colorize);

int nmo_cli_edit_status_to_exit_code(nmo_status_t status);

void nmo_cli_print_edit_op_failure(
    const char *prefix,
    nmo_status_t status,
    const nmo_edit_operation_result_t *failed_op);

nmo_status_t nmo_cli_execute_edit_plan(
    nmo_document_t *document,
    const nmo_edit_plan_t *plan,
    bool dry_run,
    nmo_edit_report_t *out_report,
    bool *out_report_ready);

typedef struct nmo_cli_group_list {
    char *storage;
    const char **names;
    size_t count;
} nmo_cli_group_list_t;

bool nmo_cli_parse_compress_option(const char *str, nmo_save_options_t *opts);
bool nmo_cli_parse_group_csv(const char *csv, nmo_cli_group_list_t *out);
void nmo_cli_group_list_free(nmo_cli_group_list_t *list);
bool nmo_cli_build_optimize_options(
    const char *keep_unique_csv,
    const char *collider_csv,
    bool has_normal_tol,
    float normal_tol,
    nmo_cli_group_list_t *keep_unique_buf,
    nmo_cli_group_list_t *collider_buf,
    nmo_document_optimize_options_t *out_opts);

#endif /* NMO_CLI_WRITE_H */
