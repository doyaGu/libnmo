/**
 * @file nmo_cmd_script_internal.h
 * @brief Types and helpers the script command files share.
 */

#ifndef NMO_CMD_SCRIPT_INTERNAL_H
#define NMO_CMD_SCRIPT_INTERNAL_H

#include "nmo_cmd_script.h"
#include "../nmo_cli_json.h"
#include "../nmo_edit_report_json.h"
#include "../nmo_cli_write.h"
#include "../nmo_cmd_core.h"
#include "../nmo_opt.h"
#include "../nmo_tool_common.h"
#include "../nmo_tool_owner.h"
#include "../nmo_tool_session.h"
#include "behavior/nmo_behavior_view.h"
#include "edit/nmo_behavior_execute.h"
#include "behavior/nmo_behavior_analyze.h"
#include "behavior/nmo_behavior_query.h"
#include "edit/nmo_edit_plan.h"
#include "edit/nmo_script_edit.h"
#include "behavior/nmo_script_edit_graph.h"
#include "core/nmo_array.h"
#include "core/nmo_error.h"
#include "core/nmo_guid.h"
#include "format/nmo_interface_chunk.h"
#include "format/nmo_interface_view.h"
#include "lua/nmo_lua_fold_map_parser.h"
#include "nmo_lua.h"
#include "object/nmo_object_repository.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/nmo_context.h"
#include "type/nmo_operation_system.h"
#include "type/nmo_type_system.h"
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lauxlib.h"

/* Task 2 freezes the future script write option spellings in
 * tests/fixtures/script_edit_reports.md. Keep CLI long options aligned with
 * Lua option-table fields through the direct kebab-case -> snake_case mapping.
 */

typedef struct script_command_common {
    bool dry_run;
    nmo_edit_report_t edit_report;
} script_command_common_t;

typedef nmo_status_t (*behavior_execute_cli_action_fn)(
    nmo_behavior_execution_t *execution,
    void *user_data);

typedef struct behavior_execute_cli_action_state {
    behavior_execute_cli_action_fn action;
    void *action_user_data;
} behavior_execute_cli_action_state_t;

nmo_status_t behavior_execute_cli_action_trampoline(
    nmo_behavior_execution_t *executor,
    void *user_data);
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
    script_command_common_t *common);

typedef struct script_write_parsed {
    nmo_cli_global_opts_t global;
    const char *file_path;
    const char *output_path;
    bool dry_run;
} script_write_parsed_t;

#define SCRIPT_OPT_DEFS_MANAGER_ENTRY                                          \
    {"--manager-entry", NULL, NMO_OPT_STRING,                                  \
     "Manager entry policy: require-existing|create-missing"},                 \
    {"--manager-entry-schema", NULL, NMO_OPT_STRING,                           \
     "Manager entry schema: auto|message|attribute"},                          \
    {"--manager-entry-guid", NULL, NMO_OPT_STRING,                             \
     "Explicit manager GUID for manager entry lookup"},                        \
    {"--manager-entry-key", NULL, NMO_OPT_STRING,                              \
     "Manager entry lookup/create key"}

int script_parse_write_args(
    int argc,
    char **argv,
    const nmo_cli_global_opts_t *global,
    const nmo_opt_def_t *extra_opts,
    size_t extra_opt_count,
    nmo_opt_val_t *extra_vals,
    uint32_t required_mask,
    script_write_parsed_t *out_parsed);

int script_run_write_parsed(
    const script_write_parsed_t *parsed,
    const char *command_name,
    const char *label,
    uint32_t validation_flags,
    behavior_execute_cli_action_fn action,
    nmo_cli_write_report_fn report,
    void *user_data,
    script_command_common_t *common);

bool script_parse_manager_entry_opts(
    const nmo_opt_val_t vals[4],
    nmo_manager_entry_options_t *out_opts,
    bool *out_has_entry);

bool script_parse_optional_interface_mode(
    const nmo_opt_val_t *val,
    nmo_script_edit_interface_mode_t *out_mode);

nmo_status_t script_exec_plan_and_destroy(
    nmo_behavior_execution_t *executor,
    script_command_common_t *common,
    nmo_edit_plan_t *plan,
    nmo_status_t build_rc,
    nmo_object_id_t *out_result_id);

nmo_status_t script_plan_add_interface_policy_for_object(
    nmo_document_t *document,
    nmo_edit_plan_t *plan,
    nmo_object_id_t object_id,
    nmo_script_edit_interface_mode_t mode);

/* Report a missing or unknown `script <group>` command; returns ARG_ERROR. */
int script_report_unknown_command(const char *group, const char *commands,
                                  int argc, char **argv);
bool script_record_str_or_null(nmo_cli_record_t *rec,
                               const char *key,
                               const char *value);
bool script_edit_report_json(yyjson_mut_doc *doc,
                             yyjson_mut_val *obj,
                             const void *data);
nmo_cli_record_t *script_report_new(nmo_cmd_ctx_t *ctx,
                                    script_command_common_t *common,
                                    bool dry_run,
                                    const char *output_path);
int script_report_emit(nmo_cmd_ctx_t *ctx,
                       nmo_cli_record_t *rec,
                       bool ok,
                       bool dry_run,
                       const char *output_path,
                       const char *cmd_name);
const char *script_manager_entry_policy_name(
    nmo_manager_entry_policy_t policy);
const char *script_manager_entry_schema_name(
    nmo_manager_entry_schema_t schema);
bool script_parse_manager_entry_policy_cli(
    const char *text,
    nmo_manager_entry_policy_t *out_policy);
bool script_parse_manager_entry_schema_cli(
    const char *text,
    nmo_manager_entry_schema_t *out_schema);
bool script_add_manager_entry(
    nmo_cli_record_t *rec,
    const nmo_manager_entry_options_t *manager_entry);
const char *script_interface_mode_string(
    nmo_script_edit_interface_mode_t mode);
bool parse_script_interface_mode(
    const char *text,
    nmo_script_edit_interface_mode_t *out_mode);
/* Fails with an error naming the interface entries that still point at node_id,
   because removing the node would leave them pointing at nothing. fix_hint says
   which interface modes avoid that. */
nmo_status_t script_check_node_removal_preserves_interface(
    nmo_document_t *document,
    nmo_object_id_t parent_behavior_id,
    nmo_object_id_t node_id,
    const char *fix_hint);
nmo_object_id_t script_interface_root_for_object(
    nmo_document_t *document,
    nmo_object_id_t object_id);
nmo_status_t script_execute_edit_plan(
    nmo_behavior_execution_t *executor,
    script_command_common_t *common,
    nmo_edit_plan_t *plan);
nmo_object_id_t script_common_result_id(
    const script_command_common_t *common,
    size_t operation_index);

#endif /* NMO_CMD_SCRIPT_INTERNAL_H */
