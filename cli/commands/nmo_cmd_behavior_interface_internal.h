/**
 * @file nmo_cmd_behavior_interface_internal.h
 * @brief Types, macros and helpers the behavior interface command files share.
 */

#ifndef NMO_CMD_BEHAVIOR_INTERFACE_INTERNAL_H
#define NMO_CMD_BEHAVIOR_INTERFACE_INTERNAL_H

#include "nmo_cmd_behavior.h"
#include "nmo_cmd_behavior_internal.h"
#include "../nmo_cmd_ctx.h"
#include "../nmo_cmd_core.h"
#include "../nmo_cli_output.h"
#include "../nmo_cli_write.h"
#include "../nmo_tool_common.h"
#include "../nmo_opt.h"
#include "nmo.h"
#include "edit/nmo_behavior_edit.h"
#include "edit/nmo_script_edit.h"
#include "object/nmo_context.h"
#include "core/nmo_array.h"
#include "core/nmo_parse.h"
#include "format/nmo_interface_chunk.h"
#include "format/nmo_interface_edit.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_types.h"
#include "object/nmo_object_repository.h"
#include "type/nmo_type_system.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ================================================================
 * Interface edit: verb handlers (now public sub-action handlers)
 * ================================================================ */

typedef int (*iface_mutate_fn)(
    nmo_cmd_ctx_t *c,
    nmo_object_t *beh_obj,
    nmo_interface_data_t *idata,
    bool dry_run,
    void *payload);

typedef struct iface_write_parsed {
    nmo_cli_global_opts_t global;
    const char *output_path;
    bool dry_run;
    nmo_opt_val_t target_id_val;
    nmo_opt_val_t target_name_val;
    nmo_core_object_selector_t target_selector;
    const char *file_path;
    const char *pos_args[16];
    size_t pos_count;
    int value_offset;
} iface_write_parsed_t;

typedef struct iface_resolving_write_args {
    const nmo_core_object_selector_t *selector;
    uint32_t *target_id;
    void *payload;
    iface_mutate_fn mutate;
    nmo_cli_write_report_fn report;
    const char *usage;
} iface_resolving_write_args_t;

/* Target behavior selector options; pair with OPT_TARGET_ID, OPT_TARGET_NAME */
#define IFACE_OPT_DEFS_TARGET_SELECTOR                                         \
    {"--id",   NULL, NMO_OPT_STRING, "Behavior object ID"},                    \
    {"--name", "-n", NMO_OPT_STRING, "Behavior object name"}

const char *iface_root_kind_name(const nmo_interface_data_t *idata);
bool iface_is_sectioned(const nmo_interface_data_t *idata);
bool iface_color_is_present(const nmo_interface_data_t *idata);
bool iface_validate_behavior_id(nmo_cmd_ctx_t *c, uint32_t beh_id);
bool iface_parse_f32_arg(const char *text, float *out_value);
bool iface_parse_optional_body_opt(const nmo_opt_val_t *body_val,
                                   bool *out_has_body,
                                   uint32_t *out_body_id);
nmo_cli_record_t *iface_report_new(bool dry_run);
int iface_report_emit(
    nmo_cmd_ctx_t *c,
    nmo_cli_record_t *rec,
    bool ok,
    bool dry_run,
    const char *output_path,
    const char *command);
int iface_prepare_parsed_selector(
    iface_write_parsed_t *parsed,
    int positional_tail_count,
    const char *usage);
int iface_parse_write_args(
    int argc,
    char **argv,
    const nmo_cli_global_opts_t *global,
    const nmo_opt_def_t *extra_opts,
    size_t extra_opt_count,
    nmo_opt_val_t *extra_vals,
    int positional_tail_count,
    const char *usage,
    iface_write_parsed_t *out_parsed);
int iface_run_write(
    const iface_write_parsed_t *parsed,
    const char *command_name,
    const char *usage,
    uint32_t *target_id,
    void *payload,
    iface_mutate_fn mutate,
    nmo_cli_write_report_fn report);

/* Sub-action handlers of the table in nmo_cmd_behavior_interface.c that
   nmo_cmd_behavior.h does not declare. */
int nmo_cmd_behavior_iface_set_comment_text(int argc, char **argv, const nmo_cli_global_opts_t *global);
int nmo_cmd_behavior_iface_move_comment(int argc, char **argv, const nmo_cli_global_opts_t *global);
int nmo_cmd_behavior_iface_set_comment_style(int argc, char **argv, const nmo_cli_global_opts_t *global);
int nmo_cmd_behavior_iface_add_point(int argc, char **argv, const nmo_cli_global_opts_t *global);
int nmo_cmd_behavior_iface_clear_points(int argc, char **argv, const nmo_cli_global_opts_t *global);
int nmo_cmd_behavior_iface_remove_point(int argc, char **argv, const nmo_cli_global_opts_t *global);
int nmo_cmd_behavior_iface_move_point(int argc, char **argv, const nmo_cli_global_opts_t *global);
int nmo_cmd_behavior_iface_set_link_highlight(int argc, char **argv, const nmo_cli_global_opts_t *global);
int nmo_cmd_behavior_iface_move_op(int argc, char **argv, const nmo_cli_global_opts_t *global);
int nmo_cmd_behavior_iface_move_param(int argc, char **argv, const nmo_cli_global_opts_t *global);
int nmo_cmd_behavior_iface_set_param_style(int argc, char **argv, const nmo_cli_global_opts_t *global);
int nmo_cmd_behavior_iface_resize(int argc, char **argv, const nmo_cli_global_opts_t *global);
int nmo_cmd_behavior_iface_set_expand(int argc, char **argv, const nmo_cli_global_opts_t *global);
int nmo_cmd_behavior_iface_set_viewport(int argc, char **argv, const nmo_cli_global_opts_t *global);
int nmo_cmd_behavior_iface_set_graph_io(int argc, char **argv, const nmo_cli_global_opts_t *global);
int nmo_cmd_behavior_iface_translate(int argc, char **argv, const nmo_cli_global_opts_t *global);

#endif /* NMO_CMD_BEHAVIOR_INTERFACE_INTERNAL_H */
