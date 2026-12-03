/**
 * @file nmo_cmd_debug.c
 * @brief CLI debug command group implementation (non-interactive diagnostics)
 */

#include "nmo_cmd_debug.h"

#include "../nmo_cmd_core.h"
#include "../nmo_cmd_ctx.h"
#include "../nmo_cli_output.h"
#include "../nmo_cli_record.h"
#include "../nmo_edit_report_json.h"
#include "../nmo_cli_write.h"
#include "../nmo_tool_common.h"
#include "../nmo_tool_session.h"
#include "../nmo_opt.h"

#include "edit/nmo_edit_plan.h"
#include "extension/nmo_behavior_registry.h"
#include "edit/nmo_probe_analyzer.h"
#include "nmo.h"
#include "document/nmo_document_stats.h"
#include "document/nmo_document_save.h"
#include "object/nmo_context.h"
#include "core/nmo_error.h"
#include "core/nmo_guid.h"
#include "object/builtin/nmo_behaviorlink_schemas.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_object_repository.h"
#include "format/nmo_object.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

typedef struct nmo_debug_probe_args {
    const char *kind;
    nmo_object_id_t behavior_id;
    nmo_object_id_t remove_link_id;
    nmo_object_id_t from_io_id;
    nmo_object_id_t to_io_id;
    nmo_object_id_t message_node_id;
    nmo_object_id_t write_node_id;
    nmo_object_id_t write_operation_id;
    nmo_object_id_t write_link_id;
    nmo_object_id_t parameter_id;
    nmo_object_id_t dataarray_id;
    uint32_t data_row;
    uint32_t data_col;
    bool has_data_row;
    bool has_data_col;
    uint32_t delay;
    bool has_delay;
    const char *name;
    const char *text;
    bool has_selector_analysis;
    nmo_probe_selector_result_t selector_analysis;
    nmo_edit_report_t report;
    bool report_ready;
} nmo_debug_probe_args_t;

typedef struct debug_probe_kind_spec {
    const char *kind;
    nmo_guid_t bb_guid;
    const char *input_handle;
    const char *output_handle;
    const char *text_handle;
    bool connects_parameter;
    bool logs_data_cell;
    bool has_selector;
    nmo_probe_selector_kind_t selector_kind;
} debug_probe_kind_spec_t;

static const debug_probe_kind_spec_t debug_probe_kind_specs[] = {
    {
        "2d-text",
        NMO_GUID_INIT(0x055B29FEu, 0x662D5CA0u),
        "input:On",
        "output:Exit On",
        "input_param:Text",
        false,
        false,
        false,
        NMO_PROBE_SELECTOR_MESSAGE,
    },
    {
        "console",
        NMO_GUID_INIT(0x18655B3Fu, 0x68291DC3u),
        "input:In",
        "output:Out",
        "input_param:String",
        false,
        false,
        false,
        NMO_PROBE_SELECTOR_MESSAGE,
    },
    {
        "debug-output",
        NMO_GUID_INIT(0x18655B3Fu, 0x68291DC3u),
        "input:In",
        "output:Out",
        "input_param:String",
        false,
        false,
        false,
        NMO_PROBE_SELECTOR_MESSAGE,
    },
    {
        "message-logger",
        NMO_GUID_INIT(0x18655B3Fu, 0x68291DC3u),
        "input:In",
        "output:Out",
        "input_param:String",
        false,
        false,
        true,
        NMO_PROBE_SELECTOR_MESSAGE,
    },
    {
        "parameter-logger",
        NMO_GUID_INIT(0x18655B3Fu, 0x68291DC3u),
        "input:In",
        "output:Out",
        "input_param:String",
        true,
        false,
        false,
        NMO_PROBE_SELECTOR_MESSAGE,
    },
    {
        "data-cell-logger",
        NMO_GUID_INIT(0x18655B3Fu, 0x68291DC3u),
        "input:In",
        "output:Out",
        "input_param:String",
        false,
        true,
        true,
        NMO_PROBE_SELECTOR_DATA_CELL_WRITE,
    },
    {
        "control-marker",
        NMO_GUID_INIT(0x302561C4u, 0x0D282980u),
        "input:In 0",
        "output:Out 0",
        NULL,
        false,
        false,
        false,
        NMO_PROBE_SELECTOR_MESSAGE,
    },
};

static const debug_probe_kind_spec_t *debug_probe_find_kind(const char *kind);
static nmo_status_t debug_probe_infer_removed_link_endpoints(
    nmo_cmd_ctx_t *ctx,
    nmo_debug_probe_args_t *args);
static nmo_status_t debug_probe_reconcile_saved_link_ids(
    nmo_cmd_ctx_t *ctx,
    const char *output_path,
    nmo_debug_probe_args_t *args);

typedef struct debug_probe_report_json_ctx {
    const nmo_edit_report_t *report;
    bool dry_run;
} debug_probe_report_json_ctx_t;

static bool debug_probe_edit_report_json(yyjson_mut_doc *doc,
                                         yyjson_mut_val *obj,
                                         const void *data)
{
    const debug_probe_report_json_ctx_t *ctx =
        (const debug_probe_report_json_ctx_t *)data;
    nmo_cli_edit_report_add_schema_v2_json(doc, obj, ctx->report, ctx->dry_run);
    return true;
}

static bool debug_probe_opt_u32(const nmo_opt_val_t *val,
                                const char *option,
                                uint32_t *out_value,
                                bool *out_present)
{
    if (!val->present) {
        return true;
    }
    if (!nmo_tool_parse_u32_dec(val->val.str, out_value)) {
        fprintf(stderr, "Error: Invalid %s '%s'\n", option, val->val.str);
        return false;
    }
    if (out_present != NULL) {
        *out_present = true;
    }
    return true;
}

static int debug_probe_parse(int argc,
                             char **argv,
                             nmo_cli_global_opts_t *global,
                             nmo_debug_probe_args_t *args,
                             const char **out_input_path,
                             const char **out_output_path,
                             bool *out_dry_run)
{
    static const nmo_opt_def_t opts[] = {
        {"--behavior",        NULL,             NMO_OPT_STRING, "Parent behavior receiving the probe"},
        {"--remove-link",     NULL,             NMO_OPT_STRING, "Existing link removed before inserting the probe"},
        {"--from-io",         NULL,             NMO_OPT_STRING, "Existing source IO linked to the probe input"},
        {"--to-io",           NULL,             NMO_OPT_STRING, "Existing target IO linked from the probe output"},
        {"--message-node",    NULL,             NMO_OPT_STRING, "Message BB selected by message-logger probes"},
        {"--write-node",      NULL,             NMO_OPT_STRING, "Explicit data write behavior for data-cell-logger"},
        {"--write-operation", NULL,             NMO_OPT_STRING, "Explicit data write operation for data-cell-logger"},
        {"--write-link",      NULL,             NMO_OPT_STRING, "Explicit data write control link for data-cell-logger"},
        {"--parameter",       "--source-param", NMO_OPT_STRING, "Source parameter connected to parameter-logger text input"},
        {"--dataarray",       "--data-array",   NMO_OPT_STRING, "Data array id tagged by data-cell-logger"},
        {"--row",             NULL,             NMO_OPT_STRING, "Data array row tagged by data-cell-logger"},
        {"--col",             NULL,             NMO_OPT_STRING, "Data array column tagged by data-cell-logger"},
        {"--delay",           NULL,             NMO_OPT_STRING, "Activation delay for the first generated probe link"},
        {"--name",            NULL,             NMO_OPT_STRING, "Probe node name (default: nmo debug probe)"},
        {"--text",            NULL,             NMO_OPT_STRING,
         "Probe text for 2d-text, console, debug-output, message-logger, or data-cell-logger"},
        NMO_OPT_DEF_OUTPUT,
        NMO_OPT_DEF_DRY_RUN,
    };
    enum {
        OPT_BEHAVIOR,
        OPT_REMOVE_LINK,
        OPT_FROM_IO,
        OPT_TO_IO,
        OPT_MESSAGE_NODE,
        OPT_WRITE_NODE,
        OPT_WRITE_OPERATION,
        OPT_WRITE_LINK,
        OPT_PARAMETER,
        OPT_DATAARRAY,
        OPT_ROW,
        OPT_COL,
        OPT_DELAY,
        OPT_NAME,
        OPT_TEXT,
        OPT_OUTPUT,
        OPT_DRY_RUN,
        OPT_COUNT
    };
    nmo_opt_val_t vals[OPT_COUNT];
    const char *pos[16];
    nmo_opt_result_t r = NMO_OPT_RESULT(vals, pos);

    if (argc < 2 || argv == NULL || args == NULL || out_input_path == NULL ||
        out_output_path == NULL || out_dry_run == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    memset(args, 0, sizeof(*args));
    args->kind = argv[1];
    args->name = "nmo debug probe";
    *out_input_path = NULL;
    *out_output_path = NULL;
    *out_dry_run = false;

    /* argv[1] is the probe kind */
    if (nmo_cli_parse_args(argc - 1, argv + 1, opts, OPT_COUNT, &r, global) !=
        NMO_CLI_EXIT_SUCCESS) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    const struct {
        int opt;
        uint32_t *dst;
        bool *present;
    } u32_fields[] = {
        {OPT_BEHAVIOR,        &args->behavior_id,        NULL},
        {OPT_REMOVE_LINK,     &args->remove_link_id,     NULL},
        {OPT_FROM_IO,         &args->from_io_id,         NULL},
        {OPT_TO_IO,           &args->to_io_id,           NULL},
        {OPT_MESSAGE_NODE,    &args->message_node_id,    NULL},
        {OPT_WRITE_NODE,      &args->write_node_id,      NULL},
        {OPT_WRITE_OPERATION, &args->write_operation_id, NULL},
        {OPT_WRITE_LINK,      &args->write_link_id,      NULL},
        {OPT_PARAMETER,       &args->parameter_id,       NULL},
        {OPT_DATAARRAY,       &args->dataarray_id,       NULL},
        {OPT_ROW,             &args->data_row,           &args->has_data_row},
        {OPT_COL,             &args->data_col,           &args->has_data_col},
        {OPT_DELAY,           &args->delay,              &args->has_delay},
    };
    for (size_t i = 0; i < sizeof(u32_fields) / sizeof(u32_fields[0]); ++i) {
        int opt = u32_fields[i].opt;
        if (!debug_probe_opt_u32(&vals[opt], opts[opt].long_name,
                                 u32_fields[i].dst, u32_fields[i].present)) {
            return NMO_CLI_EXIT_ARG_ERROR;
        }
    }
    if (vals[OPT_NAME].present) {
        args->name = vals[OPT_NAME].val.str;
    }
    args->text = nmo_opt_str(&vals[OPT_TEXT]);
    *out_output_path = nmo_opt_str(&vals[OPT_OUTPUT]);
    *out_dry_run = nmo_opt_flag(&vals[OPT_DRY_RUN]);
    if (r.pos_count > 0) {
        *out_input_path = r.pos_args[r.pos_count - 1];
    }

    const debug_probe_kind_spec_t *spec = debug_probe_find_kind(args->kind);
    if (spec == NULL) {
        fprintf(stderr, "Error: Unsupported debug probe kind '%s'\n",
                args->kind);
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    if (args->text != NULL && spec->text_handle == NULL) {
        fprintf(stderr,
                "Error: --text is only supported for 2d-text, console, and "
                "debug-output/message/data-cell logger probes\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    if (args->message_node_id != 0u &&
        (!spec->has_selector || spec->selector_kind != NMO_PROBE_SELECTOR_MESSAGE)) {
        fprintf(stderr,
                "Error: --message-node is only supported for message-logger probes\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    if ((args->write_node_id != 0u ||
         args->write_operation_id != 0u ||
         args->write_link_id != 0u) &&
        !spec->logs_data_cell) {
        fprintf(stderr,
                "Error: --write-node/--write-operation/--write-link are only supported for data-cell-logger probes\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    if (args->parameter_id != 0u && !spec->connects_parameter) {
        fprintf(stderr,
                "Error: --parameter is only supported for parameter-logger probes\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    if (spec->connects_parameter && args->parameter_id == 0u) {
        fprintf(stderr,
                "Error: parameter-logger requires --parameter <id>\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    if (spec->connects_parameter && args->text != NULL) {
        fprintf(stderr,
                "Error: parameter-logger uses --parameter, not --text\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    if (args->dataarray_id != 0u && !spec->logs_data_cell) {
        fprintf(stderr,
                "Error: --dataarray is only supported for data-cell-logger probes\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    if ((args->has_data_row || args->has_data_col) && !spec->logs_data_cell) {
        fprintf(stderr,
                "Error: --row/--col are only supported for data-cell-logger probes\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    if (spec->logs_data_cell &&
        (args->dataarray_id == 0u || !args->has_data_row ||
         !args->has_data_col)) {
        fprintf(stderr,
                "Error: data-cell-logger requires --dataarray <id> --row <n> --col <n>\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    if ((args->from_io_id != 0u && spec->input_handle == NULL) ||
        (args->to_io_id != 0u && spec->output_handle == NULL)) {
        fprintf(stderr, "Error: Probe kind '%s' has no known control IO handles\n",
                args->kind);
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    if (args->has_delay && args->from_io_id == 0u &&
        args->to_io_id == 0u && args->remove_link_id == 0u) {
        fprintf(stderr,
                "Error: --delay requires --from-io, --to-io, or --remove-link\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    if (args->behavior_id == 0u || *out_input_path == NULL) {
        fprintf(stderr,
                "Usage: nmo debug probe 2d-text|console|debug-output|message-logger|parameter-logger|data-cell-logger|control-marker "
                "--behavior <id> [--remove-link <id>] [--from-io <id>] [--to-io <id>] "
                "[--parameter <id>] [--dataarray <id> --row <n> --col <n>] "
                "[--write-node <id>|--write-operation <id>|--write-link <id>] "
                "[--delay <n>] [--name <name>] [--text <text>] [--dry-run] <file> "
                "-o <output>\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    return NMO_CLI_EXIT_SUCCESS;
}

static const debug_probe_kind_spec_t *debug_probe_find_kind(const char *kind)
{
    if (kind == NULL) {
        return NULL;
    }
    for (size_t i = 0;
         i < sizeof(debug_probe_kind_specs) / sizeof(debug_probe_kind_specs[0]);
         ++i) {
        if (strcmp(debug_probe_kind_specs[i].kind, kind) == 0) {
            return &debug_probe_kind_specs[i];
        }
    }
    return NULL;
}

static nmo_status_t debug_probe_infer_removed_link_endpoints(
    nmo_cmd_ctx_t *ctx,
    nmo_debug_probe_args_t *args)
{
    if (ctx == NULL || args == NULL || args->remove_link_id == 0u ||
        (args->from_io_id != 0u && args->to_io_id != 0u)) {
        return NMO_OK;
    }

    nmo_object_repository_t *repo = nmo_tool_owner_repository(ctx->document);
    nmo_object_t *link_obj = repo != NULL
        ? nmo_object_repository_find_by_id(repo, args->remove_link_id)
        : NULL;
    const nmo_behaviorlink_state_t *link_state = link_obj != NULL
        ? (const nmo_behaviorlink_state_t *)nmo_object_get_state(link_obj)
        : NULL;
    if (link_state == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (args->from_io_id == 0u) {
        args->from_io_id = nmo_behaviorlink_in_io_id(link_state);
    }
    if (args->to_io_id == 0u) {
        args->to_io_id = nmo_behaviorlink_out_io_id(link_state);
    }
    if (!args->has_delay && link_state->activation_delay > 0) {
        args->delay = (uint32_t)link_state->activation_delay;
        args->has_delay = true;
    }
    return NMO_OK;
}

static nmo_object_id_t debug_probe_find_matching_link(
    nmo_object_repository_t *repo,
    const nmo_behaviorlink_state_t *wanted)
{
    if (repo == NULL || wanted == NULL) {
        return 0u;
    }
    size_t object_count = nmo_object_repository_get_count(repo);
    for (size_t i = 0; i < object_count; ++i) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        if (object == NULL ||
            nmo_object_get_class_id(object) != NMO_CID_BEHAVIORLINK) {
            continue;
        }
        const nmo_behaviorlink_state_t *state =
            (const nmo_behaviorlink_state_t *)nmo_object_get_state(object);
        if (state != NULL &&
            nmo_behaviorlink_in_io_id(state) ==
                nmo_behaviorlink_in_io_id(wanted) &&
            nmo_behaviorlink_out_io_id(state) ==
                nmo_behaviorlink_out_io_id(wanted) &&
            state->activation_delay == wanted->activation_delay &&
            state->initial_activation_delay == wanted->initial_activation_delay) {
            return nmo_object_get_id(object);
        }
    }
    return 0u;
}

static bool debug_probe_is_parameter_reference_class(nmo_class_id_t class_id)
{
    return class_id == NMO_CID_PARAMETER ||
           class_id == NMO_CID_PARAMETERIN ||
           class_id == NMO_CID_PARAMETEROUT ||
           class_id == NMO_CID_PARAMETERLOCAL ||
           class_id == NMO_CID_PARAMETEROPERATION;
}

static bool debug_probe_is_message_behavior(
    const nmo_cmd_ctx_t *ctx,
    const nmo_behavior_state_t *state)
{
    if (state == NULL ||
        (state->flags & CKBEHAVIOR_BUILDINGBLOCK) == 0u) {
        return false;
    }
    const uint32_t message_flags =
        CKBEHAVIOR_WAITSFORMESSAGE |
        CKBEHAVIOR_MESSAGESENDER |
        CKBEHAVIOR_MESSAGERECEIVER;
    if ((state->flags & message_flags) != 0u) {
        return true;
    }
    const nmo_behavior_proto_t *proto =
        ctx != NULL && ctx->ctx != NULL
            ? nmo_behavior_registry_find(
                  nmo_context_get_bb_registry(ctx->ctx),
                  state->block_guid)
            : NULL;
    return proto != NULL && proto->category != NULL &&
           strcmp(proto->category, "Logics/Message") == 0;
}

static bool debug_probe_behavior_has_io(const nmo_behavior_state_t *state,
                                        nmo_object_id_t io_id)
{
    return state != NULL && io_id != 0u &&
           (nmo_behavior_ref_array_find(&state->inputs, io_id, NULL) ||
            nmo_behavior_ref_array_find(&state->outputs, io_id, NULL));
}

static void debug_probe_apply_selector_result(
    nmo_debug_probe_args_t *args,
    nmo_probe_selector_result_t *result,
    nmo_probe_selector_kind_t kind)
{
    if (args == NULL || result == NULL) {
        return;
    }
    nmo_probe_analysis_dispose(&args->selector_analysis);
    args->selector_analysis = *result;
    memset(result, 0, sizeof(*result));
    args->has_selector_analysis = true;

    const nmo_probe_selector_result_t *a = &args->selector_analysis;
    if (a->selected_link_id != 0u && args->remove_link_id == 0u) {
        args->remove_link_id = a->selected_link_id;
    }
    if (a->from_io_id != 0u && args->from_io_id == 0u) {
        args->from_io_id = a->from_io_id;
    }
    if (a->to_io_id != 0u && args->to_io_id == 0u) {
        args->to_io_id = a->to_io_id;
    }
    if (a->has_delay && !args->has_delay) {
        args->delay = a->delay;
        args->has_delay = true;
    }
    if (kind == NMO_PROBE_SELECTOR_MESSAGE &&
        a->selected_node_id != 0u && args->message_node_id == 0u) {
        args->message_node_id = a->selected_node_id;
    }
    if (kind == NMO_PROBE_SELECTOR_DATA_CELL_WRITE) {
        if (a->selected_node_id != 0u && args->write_node_id == 0u) {
            args->write_node_id = a->selected_node_id;
        }
        if (a->selected_operation_id != 0u && args->write_operation_id == 0u) {
            args->write_operation_id = a->selected_operation_id;
        }
    }
}

static nmo_status_t debug_probe_analyze_core_selector(
    nmo_cmd_ctx_t *ctx,
    nmo_debug_probe_args_t *args,
    nmo_probe_selector_kind_t kind)
{
    if (ctx == NULL || args == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_probe_selector_request_t request;
    nmo_probe_selector_result_t result;
    nmo_probe_selector_request_init(&request);
    nmo_probe_selector_result_init(&result);
    request.kind = kind;
    request.behavior_id = args->behavior_id;
    request.dataarray_id = args->dataarray_id;
    request.row = args->data_row;
    request.col = args->data_col;
    request.has_data_cell = args->has_data_row && args->has_data_col;
    request.message_node_id = args->message_node_id;
    request.write_node_id = args->write_node_id;
    request.write_operation_id = args->write_operation_id;
    request.write_link_id = args->write_link_id;
    request.remove_link_id = args->remove_link_id;
    request.from_io_id = args->from_io_id;
    request.to_io_id = args->to_io_id;
    request.has_delay = args->has_delay;
    request.delay = args->delay;

    nmo_status_t status =
        nmo_probe_analyze_selector(ctx->document, &request, &result);
    if (status != NMO_OK) {
        char message[sizeof(result.message)];
        snprintf(message,
                 sizeof(message),
                 "%s",
                 result.message[0] != '\0' ? result.message
                                           : "debug probe selector failed");
        nmo_probe_analysis_dispose(&result);
        NMO_RETURN_ERROR(
            status,
            NMO_SEVERITY_ERROR,
            "%s",
            message);
    }
    debug_probe_apply_selector_result(args, &result, kind);
    return NMO_OK;
}

static nmo_status_t debug_probe_validate_targets(
    nmo_cmd_ctx_t *ctx,
    nmo_debug_probe_args_t *args,
    const debug_probe_kind_spec_t *spec)
{
    if (ctx == NULL || args == NULL || spec == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_object_repository_t *repo = nmo_tool_owner_repository(ctx->document);
    if (repo == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_object_t *behavior =
        nmo_object_repository_find_by_id(repo, args->behavior_id);
    if (behavior == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                         "debug probe behavior not found");
    }
    if (nmo_object_get_class_id(behavior) != NMO_CID_BEHAVIOR) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "debug probe behavior target is not a behavior");
    }

    if (spec->connects_parameter) {
        nmo_object_t *parameter =
            nmo_object_repository_find_by_id(repo, args->parameter_id);
        if (parameter == NULL) {
            NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                             "debug probe parameter not found");
        }
        if (!debug_probe_is_parameter_reference_class(
                nmo_object_get_class_id(parameter))) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "debug probe parameter target is not a parameter");
        }
    }

    if (args->message_node_id != 0u) {
        nmo_object_t *message_node =
            nmo_object_repository_find_by_id(repo, args->message_node_id);
        if (message_node == NULL) {
            NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                             "debug probe message-node not found");
        }
        if (nmo_object_get_class_id(message_node) != NMO_CID_BEHAVIOR) {
            NMO_RETURN_ERROR(
                NMO_ERR_INVALID_ARGUMENT,
                NMO_SEVERITY_ERROR,
                "debug probe message-node target is not a behavior");
        }
        const nmo_behavior_state_t *message_state =
            (const nmo_behavior_state_t *)nmo_object_get_state(message_node);
        if (!debug_probe_is_message_behavior(ctx, message_state)) {
            NMO_RETURN_ERROR(
                NMO_ERR_INVALID_ARGUMENT,
                NMO_SEVERITY_ERROR,
                "debug probe message-node target is not a message behavior");
        }
        if (args->remove_link_id != 0u) {
            nmo_object_t *link_obj =
                nmo_object_repository_find_by_id(repo, args->remove_link_id);
            const nmo_behaviorlink_state_t *link_state = link_obj != NULL &&
                nmo_object_get_class_id(link_obj) == NMO_CID_BEHAVIORLINK
                    ? (const nmo_behaviorlink_state_t *)nmo_object_get_state(
                          link_obj)
                    : NULL;
            if (link_state == NULL ||
                (!debug_probe_behavior_has_io(
                     message_state, nmo_behaviorlink_in_io_id(link_state)) &&
                 !debug_probe_behavior_has_io(
                     message_state, nmo_behaviorlink_out_io_id(link_state)))) {
                NMO_RETURN_ERROR(
                    NMO_ERR_INVALID_ARGUMENT,
                    NMO_SEVERITY_ERROR,
                    "debug probe remove-link does not touch selected message-node");
            }
        } else if ((args->from_io_id != 0u || args->to_io_id != 0u) &&
                   !debug_probe_behavior_has_io(message_state,
                                                args->from_io_id) &&
                   !debug_probe_behavior_has_io(message_state,
                                                args->to_io_id)) {
            NMO_RETURN_ERROR(
                NMO_ERR_INVALID_ARGUMENT,
                NMO_SEVERITY_ERROR,
                "debug probe IO endpoint does not touch selected message-node");
        }
    }

    if (spec->logs_data_cell) {
        nmo_object_t *dataarray =
            nmo_object_repository_find_by_id(repo, args->dataarray_id);
        if (dataarray == NULL) {
            NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                             "debug probe data array not found");
        }
        if (nmo_object_get_class_id(dataarray) != NMO_CID_DATAARRAY) {
            NMO_RETURN_ERROR(
                NMO_ERR_INVALID_ARGUMENT,
                NMO_SEVERITY_ERROR,
                "debug probe data array target is not a CKDataArray");
        }
        const nmo_dataarray_state_t *state =
            (const nmo_dataarray_state_t *)nmo_object_get_state(dataarray);
        if (state == NULL ||
            args->data_row >= state->row_count ||
            args->data_col >= state->column_count ||
            state->rows == NULL ||
            args->data_col >= state->rows[args->data_row].column_count) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT,
                             NMO_SEVERITY_ERROR,
                             "debug probe data cell is out of range");
        }
    }

    NMO_RETURN_OK();
}

static void debug_probe_replace_report_id(nmo_edit_report_t *report,
                                          nmo_object_id_t old_id,
                                          nmo_object_id_t new_id)
{
    if (report == NULL || old_id == 0u || new_id == 0u || old_id == new_id) {
        return;
    }
    for (size_t i = 0; i < report->operation_count; ++i) {
        nmo_edit_operation_result_t *operation = &report->operations[i];
        if (operation->result_id == old_id) {
            operation->result_id = new_id;
        }
        for (size_t j = 0; j < operation->handle_count; ++j) {
            if (operation->handles[j].id == old_id) {
                operation->handles[j].id = new_id;
            }
        }
    }
    for (size_t i = 0; i < report->created_object_count; ++i) {
        if (report->created_objects[i].id == old_id) {
            report->created_objects[i].id = new_id;
        }
    }
}

static nmo_status_t debug_probe_reconcile_saved_link_ids(
    nmo_cmd_ctx_t *ctx,
    const char *output_path,
    nmo_debug_probe_args_t *args)
{
    if (ctx == NULL || output_path == NULL || args == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_context_t *saved_ctx = NULL;
    nmo_document_t *saved_document = NULL;
    if (!nmo_tool_open_document(output_path,
                                &saved_ctx,
                                &saved_document,
                                NULL)) {
        return NMO_ERR_CANT_OPEN_FILE;
    }

    nmo_object_repository_t *runtime_repo =
        nmo_tool_owner_repository(ctx->document);
    nmo_object_repository_t *saved_repo =
        nmo_tool_owner_repository(saved_document);
    for (size_t i = 0; i < args->report.operation_count; ++i) {
        nmo_edit_operation_result_t *operation = &args->report.operations[i];
        if (operation->kind != NMO_EDIT_OP_ADD_BEHAVIOR_LINK ||
            operation->result_id == 0u ||
            (saved_repo != NULL &&
             nmo_object_repository_find_by_id(saved_repo,
                                              operation->result_id) != NULL)) {
            continue;
        }
        nmo_object_t *runtime_link = runtime_repo != NULL
            ? nmo_object_repository_find_by_id(runtime_repo,
                                               operation->result_id)
            : NULL;
        const nmo_behaviorlink_state_t *runtime_state = runtime_link != NULL
            ? (const nmo_behaviorlink_state_t *)nmo_object_get_state(runtime_link)
            : NULL;
        nmo_object_id_t saved_id =
            debug_probe_find_matching_link(saved_repo, runtime_state);
        if (saved_id != 0u) {
            debug_probe_replace_report_id(
                &args->report, operation->result_id, saved_id);
        }
    }

    nmo_tool_close_document(saved_ctx, saved_document);
    return NMO_OK;
}

static nmo_edit_handle_ref_t debug_probe_handle_ref(size_t op_index,
                                                  const char *name)
{
    return (nmo_edit_handle_ref_t){
        .has_ref = true,
        .operation_index = op_index,
        .handle_name = name,
    };
}

static int debug_probe_mutate(nmo_cmd_ctx_t *ctx,
                              bool dry_run,
                              const char *output_path,
                              void *user_data)
{
    (void)output_path;
    nmo_debug_probe_args_t *args = (nmo_debug_probe_args_t *)user_data;
    nmo_edit_plan_t *plan = NULL;
    nmo_status_t status = NMO_OK;
    size_t node_op_index = 0u;
    char *data_cell_text = NULL;

    if (ctx == NULL || args == NULL) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    const debug_probe_kind_spec_t *spec = debug_probe_find_kind(args->kind);
    if (spec == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    nmo_edit_report_init(&args->report);
    args->report_ready = true;
    status = debug_probe_infer_removed_link_endpoints(ctx, args);
    if (status == NMO_OK) {
        status = debug_probe_validate_targets(ctx, args, spec);
    }
    if (status == NMO_OK && spec->has_selector) {
        status = debug_probe_analyze_core_selector(ctx, args, spec->selector_kind);
    }
    if (status == NMO_OK && args->remove_link_id != 0u) {
        status = debug_probe_validate_targets(ctx, args, spec);
    }
    if (status == NMO_OK) {
        status = nmo_edit_plan_create(&plan);
    }
    if (status == NMO_OK && args->has_selector_analysis) {
        status = nmo_edit_plan_set_probe_selector_analysis(
            plan, &args->selector_analysis);
    }
    if (status == NMO_OK && args->remove_link_id != 0u) {
        status = nmo_edit_plan_add_remove_behavior_link(
            plan, args->behavior_id, args->remove_link_id);
    }
    if (status == NMO_OK) {
        node_op_index = nmo_edit_plan_count(plan);
        status = nmo_edit_plan_add_node(
            plan, args->behavior_id, spec->bb_guid, args->name);
    }
    const char *probe_text = args->text;
    if (status == NMO_OK && spec->logs_data_cell && probe_text == NULL) {
        data_cell_text = nmo_tool_strdup_fmt("dataarray:%u[%u,%u]",
                                             (unsigned)args->dataarray_id,
                                             (unsigned)args->data_row,
                                             (unsigned)args->data_col);
        if (data_cell_text == NULL) {
            status = NMO_ERR_NOMEM;
        }
        probe_text = data_cell_text;
    }
    if (status == NMO_OK && probe_text != NULL && spec->text_handle != NULL) {
        nmo_edit_handle_ref_t text_ref = debug_probe_handle_ref(
            node_op_index, spec->text_handle);
        status = nmo_edit_plan_add_set_parameter_value(
            plan, 0u, &text_ref, probe_text, NULL);
    }
    if (status == NMO_OK && spec->connects_parameter &&
        args->parameter_id != 0u && spec->text_handle != NULL) {
        nmo_edit_handle_ref_t text_ref = debug_probe_handle_ref(
            node_op_index, spec->text_handle);
        status = nmo_edit_plan_add_connect_parameter(
            plan, args->parameter_id, 0u, &text_ref);
    }
    if (status == NMO_OK && args->from_io_id != 0u) {
        nmo_edit_handle_ref_t input_ref = debug_probe_handle_ref(
            node_op_index, spec->input_handle);
        status = nmo_edit_plan_add_behavior_link(
            plan, args->behavior_id, args->from_io_id, NULL, 0u,
            &input_ref, args->has_delay ? args->delay : 0u);
    }
    if (status == NMO_OK && args->to_io_id != 0u) {
        nmo_edit_handle_ref_t output_ref = debug_probe_handle_ref(
            node_op_index, spec->output_handle);
        status = nmo_edit_plan_add_behavior_link(
            plan, args->behavior_id, 0u, &output_ref, args->to_io_id, NULL,
            (args->from_io_id == 0u && args->has_delay) ? args->delay : 0u);
    }
    if (status == NMO_OK) {
        nmo_edit_executor_options_t options =
            nmo_edit_executor_options_default();
        options.dry_run = dry_run;
        status = nmo_edit_executor_execute(
            ctx->document, plan, &options, &args->report);
    }
    nmo_edit_plan_destroy(plan);
    free(data_cell_text);
    if (status != NMO_OK) {
        const char *message = nmo_last_error_message();
        fprintf(stderr, "Error: debug probe failed: %s\n",
                (message != NULL && message[0] != '\0')
                    ? message
                    : nmo_error_string(status));
        return nmo_cli_edit_status_to_exit_code(status);
    }
    return NMO_CLI_EXIT_SUCCESS;
}

static int debug_probe_report(nmo_cmd_ctx_t *ctx,
                              bool dry_run,
                              const char *output_path,
                              void *user_data)
{
    nmo_debug_probe_args_t *args = (nmo_debug_probe_args_t *)user_data;
    if (ctx == NULL || args == NULL) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }
    const debug_probe_kind_spec_t *spec = debug_probe_find_kind(args->kind);

    if (ctx->is_json && !dry_run && output_path != NULL) {
        (void)debug_probe_reconcile_saved_link_ids(ctx, output_path, args);
        if (args->report.output_path == NULL) {
            (void)nmo_edit_report_set_output_path(&args->report, output_path);
        }
    }

    const debug_probe_report_json_ctx_t report_json = {
        .report = &args->report,
        .dry_run = dry_run,
    };
    nmo_cli_record_t *rec = nmo_cli_record_new();
    bool ok = rec != NULL;
    ok = ok && nmo_cli_record_json(rec, debug_probe_edit_report_json,
                                   &report_json);
    if (args->kind != NULL) {
        ok = ok && nmo_cli_record_str(rec, "probe_kind", NULL, args->kind);
    } else {
        ok = ok && nmo_cli_record_null(rec, "probe_kind", NULL, NULL);
    }
    ok = ok && nmo_cli_record_uint(rec, "behavior_id", NULL, args->behavior_id);
    if (args->message_node_id != 0u) {
        ok = ok && nmo_cli_record_uint(rec, "message_node_id", NULL,
                                       args->message_node_id);
        ok = ok && nmo_cli_record_str(rec, "probe_selector", NULL,
                                      "message_flow");
    } else if (spec != NULL && spec->logs_data_cell) {
        ok = ok && nmo_cli_record_str(rec, "probe_selector", NULL,
                                      "data_cell_write");
    }
    ok = ok && nmo_cli_record_raw_fmt(
        rec, "%sInjected %zu debug probe operation(s)\n",
        dry_run ? "[dry-run] " : "", args->report.operation_count);
    if (!dry_run && output_path != NULL) {
        ok = ok && nmo_cli_record_raw_fmt(rec, "Saved to: %s\n", output_path);
    }

    return nmo_cmd_ctx_emit_checked_record(ctx, rec, ok, "debug.probe", 0, ctx->colorize);
}
static bool debug_add_load_phase_stats(nmo_cli_record_t *rec,
                                       const nmo_load_perf_stats_t *stats)
{
    nmo_cli_record_t *phase_stats = nmo_cli_record_object(rec, "phase_stats");
    bool ok = phase_stats != NULL;
    ok = ok && nmo_cli_record_uint(phase_stats, "packed_header1_bytes", NULL,
                                   stats->packed_header1_bytes);
    ok = ok && nmo_cli_record_uint(phase_stats, "unpacked_header1_bytes", NULL,
                                   stats->unpacked_header1_bytes);
    ok = ok && nmo_cli_record_uint(phase_stats, "packed_data_bytes", NULL,
                                   stats->packed_data_bytes);
    ok = ok && nmo_cli_record_uint(phase_stats, "unpacked_data_bytes", NULL,
                                   stats->unpacked_data_bytes);
    ok = ok && nmo_cli_record_raw_fmt(phase_stats,
                                      "\nPhase Timings:\n  %-28s %8s %12s\n",
                                      "phase", "calls", "ms");

    nmo_cli_record_t *phases =
        ok ? nmo_cli_record_object(phase_stats, "phases") : NULL;
    ok = phases != NULL;
    for (int i = 0; ok && i < NMO_LOAD_PERF_PHASE_COUNT; i++) {
        const nmo_phase_time_t *phase = &stats->phases[i];
        const char *name = nmo_load_perf_phase_name((nmo_load_perf_phase_t)i);
        nmo_cli_record_t *entry = nmo_cli_record_object(phases, name);
        ok = entry != NULL;
        ok = ok && nmo_cli_record_uint(entry, "calls", NULL, phase->calls);
        ok = ok && nmo_cli_record_real(entry, "milliseconds", NULL,
                                       phase->milliseconds, NULL);
        ok = ok && nmo_cli_record_raw_fmt(entry, "  %-28s %8llu %12.3f\n",
                                          name,
                                          (unsigned long long)phase->calls,
                                          phase->milliseconds);
    }

    ok = ok && nmo_cli_record_raw_fmt(phase_stats,
                                      "\nSection Bytes:\n"
                                      "  Header1: packed=%zu unpacked=%zu\n"
                                      "  Data:    packed=%zu unpacked=%zu\n",
                                      stats->packed_header1_bytes,
                                      stats->unpacked_header1_bytes,
                                      stats->packed_data_bytes,
                                      stats->unpacked_data_bytes);
    return ok;
}

typedef struct debug_load_profile_entry {
    const char *arg;
    const char *canonical;
    nmo_load_profile_t profile;
} debug_load_profile_entry_t;

static const debug_load_profile_entry_t s_debug_load_profiles[] = {
    {"full",        "full",        NMO_LOAD_PROFILE_FULL},
    {"metadata",    "metadata",    NMO_LOAD_PROFILE_METADATA},
    {"header",      "header-only", NMO_LOAD_PROFILE_HEADER_ONLY},
    {"header-only", "header-only", NMO_LOAD_PROFILE_HEADER_ONLY},
    {"objects",     "objects",     NMO_LOAD_PROFILE_OBJECTS},
};

static bool debug_load_profile_from_arg(const char *arg, nmo_load_profile_t *out_profile) {
    if (arg == NULL || out_profile == NULL) {
        return false;
    }
    for (size_t i = 0; i < sizeof(s_debug_load_profiles) / sizeof(s_debug_load_profiles[0]); ++i) {
        if (strcmp(arg, s_debug_load_profiles[i].arg) == 0) {
            *out_profile = s_debug_load_profiles[i].profile;
            return true;
        }
    }
    return false;
}

static const char *debug_load_profile_name(nmo_load_profile_t profile) {
    for (size_t i = 0; i < sizeof(s_debug_load_profiles) / sizeof(s_debug_load_profiles[0]); ++i) {
        if (s_debug_load_profiles[i].profile == profile) {
            return s_debug_load_profiles[i].canonical;
        }
    }
    return "unknown";
}

static int debug_parse_load_profile(nmo_cmd_ctx_t *c, int argc, char **argv,
                                    nmo_load_profile_t *profile)
{
    static const nmo_opt_def_t opts[] = {
        {"--profile",      NULL, NMO_OPT_STRING, "Load profile: full|objects|metadata|header-only"},
        {"--load-profile", NULL, NMO_OPT_STRING, "Same as --profile"},
    };
    nmo_opt_val_t vals[2];
    const char *pos[16];
    nmo_opt_result_t r = NMO_OPT_RESULT(vals, pos);
    int rc = nmo_cmd_ctx_parse(c, argc, argv, opts, 2, &r);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }

    *profile = NMO_LOAD_PROFILE_FULL;
    for (size_t i = 0; i < 2; i++) {
        const char *value = nmo_opt_str(&vals[i]);
        if (value != NULL && !debug_load_profile_from_arg(value, profile)) {
            fprintf(stderr, "Error: Invalid load profile '%s'\n", value);
            return NMO_CLI_EXIT_ARG_ERROR;
        }
    }
    return NMO_CLI_EXIT_SUCCESS;
}

static int debug_chunks_object(size_t index, nmo_object_t *obj,
                               const nmo_cmd_ctx_t *c, void *user)
{
    (void)index;

    nmo_core_record_list_t *items = (nmo_core_record_list_t *)user;
    if (!items || !obj) {
        return 0;
    }

    nmo_chunk_t *chunk = nmo_object_get_chunk(obj);
    if (!chunk) {
        return 0;
    }

    const char *class_name = nmo_cli_class_name_from_id(c->ctx, chunk->class_id);
    nmo_cli_record_t *item = nmo_cli_record_new();
    bool ok = item != NULL;
    ok = ok && nmo_cli_record_uint(item, "id", "ObjectID", nmo_object_get_id(obj));
    ok = ok && nmo_cli_record_uint(item, "class_id", "ClassID", chunk->class_id);
    ok = ok && nmo_cli_record_text(item, "Class", class_name ? class_name : "-");
    ok = ok && nmo_cli_record_uint(item, "data_size", "DataSize",
                                   nmo_chunk_get_data_size(chunk));
    ok = ok && nmo_cli_record_uint(item, "compressed_size", "PackSize",
                                   chunk->compressed_size);
    ok = ok && nmo_cli_record_uint(item, "options", "Options",
                                   chunk->chunk_options);
    if (ok && chunk->chunk_options == 0) {
        ok = nmo_cli_record_set_text(item, "-");
    } else if (ok) {
        char *opt = nmo_cli_chunk_options_dup(chunk->chunk_options);
        ok = nmo_cli_record_set_text_fmt(item, "%s (0x%04X)", opt ? opt : "",
                                         chunk->chunk_options);
        free(opt);
    }
    if (class_name) {
        ok = ok && nmo_cli_record_str(item, "class_name", NULL, class_name);
    }
    ok = ok && nmo_cli_record_str_opt(item, "name", NULL,
                                      nmo_object_get_name(obj), NULL);
    nmo_core_record_list_push(items, item, ok);
    return 0;
}

static int debug_objects_object(size_t index, nmo_object_t *obj,
                                const nmo_cmd_ctx_t *c, void *user)
{
    nmo_core_record_list_t *items = (nmo_core_record_list_t *)user;
    if (!items || !obj) {
        return 0;
    }

    nmo_chunk_t *chunk = nmo_object_get_chunk(obj);
    const char *class_name = nmo_cli_class_name_from_id(c->ctx, nmo_object_get_class_id(obj));
    const char *name = nmo_object_get_name(obj);

    nmo_cli_record_t *item = nmo_cli_record_new();
    bool ok = item != NULL;
    ok = ok && nmo_cli_record_uint(item, "index", "Idx", index);
    ok = ok && nmo_cli_record_uint(item, "id", "ID", nmo_object_get_id(obj));
    ok = ok && nmo_cli_record_uint(item, "class_id", NULL,
                                   nmo_object_get_class_id(obj));
    ok = ok && nmo_cli_record_uint(item, "flags", "Flags",
                                   nmo_object_get_flags(obj));
    ok = ok && nmo_cli_record_set_text_fmt(item, "0x%08X",
                                           nmo_object_get_flags(obj));
    ok = ok && nmo_cli_record_str_opt(item, "name", NULL, name, NULL);
    if (class_name) {
        ok = ok && nmo_cli_record_str(item, "class_name", NULL, class_name);
    }
    ok = ok && nmo_cli_record_text(item, "Class", class_name ? class_name : "-");
    ok = ok && nmo_cli_record_text(item, "Name", (name && name[0]) ? name : "-");
    ok = ok && nmo_cli_record_bool(item, "has_chunk", NULL, chunk != NULL);
    if (chunk) {
        ok = ok && nmo_cli_record_uint(item, "chunk_size", "Chunk",
                                       nmo_chunk_get_data_size(chunk));
    } else {
        ok = ok && nmo_cli_record_text(item, "Chunk", "-");
    }
    nmo_core_record_list_push(items, item, ok);
    return 0;
}

typedef struct nmo_debug_export_data {
    nmo_core_record_list_t items;
    bool include_data;
    size_t max_bytes;
} nmo_debug_export_data_t;

static int debug_export_object(size_t index, nmo_object_t *obj,
                               const nmo_cmd_ctx_t *c, void *user)
{
    nmo_debug_export_data_t *data = (nmo_debug_export_data_t *)user;
    if (!data || !obj) {
        return 0;
    }

    nmo_cli_record_t *item = nmo_cli_record_new();
    bool ok = item != NULL;
    ok = ok && nmo_cli_record_uint(item, "index", NULL, index);
    ok = ok && nmo_cli_record_uint(item, "id", NULL, nmo_object_get_id(obj));
    ok = ok && nmo_cli_record_uint(item, "class_id", NULL,
                                   nmo_object_get_class_id(obj));
    ok = ok && nmo_cli_record_uint(item, "flags", NULL,
                                   nmo_object_get_flags(obj));
    ok = ok && nmo_cli_record_str_opt(item, "name", NULL,
                                      nmo_object_get_name(obj), NULL);

    const char *class_name = nmo_cli_class_name_from_id(c->ctx, nmo_object_get_class_id(obj));
    if (class_name) {
        ok = ok && nmo_cli_record_str(item, "class_name", NULL, class_name);
    }

    nmo_chunk_t *chunk = nmo_object_get_chunk(obj);
    if (chunk) {
        nmo_cli_record_t *cv = ok ? nmo_cli_record_object(item, "chunk") : NULL;
        ok = cv != NULL;
        ok = ok && nmo_cli_record_uint(cv, "class_id", NULL, chunk->class_id);
        ok = ok && nmo_cli_record_uint(cv, "data_size", NULL,
                                       nmo_chunk_get_data_size(chunk));
        ok = ok && nmo_cli_record_uint(cv, "compressed_size", NULL,
                                       chunk->compressed_size);
        ok = ok && nmo_cli_record_uint(cv, "uncompressed_size", NULL,
                                       chunk->uncompressed_size);
        ok = ok && nmo_cli_record_uint(cv, "options", NULL,
                                       chunk->chunk_options);
        ok = ok && nmo_cli_record_uint(cv, "id_count", NULL,
                                       nmo_chunk_get_id_count(chunk));
        ok = ok && nmo_cli_record_uint(cv, "subchunk_count", NULL,
                                       nmo_chunk_get_sub_chunk_count(chunk));

        if (data->include_data) {
            size_t data_size = 0;
            const void *chunk_data = nmo_chunk_get_data(chunk, &data_size);
            ok = ok && nmo_cli_record_hex_bytes(cv, NULL, chunk_data,
                                                data_size, data->max_bytes);
        }
    }

    nmo_core_record_list_push(&data->items, item, ok);
    return 0;
}

/* ============================================================================
 * debug load-phases
 * ============================================================================ */

static int debug_load_phases_run(nmo_cmd_ctx_t *c,
                                 nmo_load_profile_t profile,
                                 const nmo_load_perf_stats_t *phase_stats)
{
    nmo_load_perf_stats_t empty_phase_stats;
    if (!phase_stats) {
        nmo_load_perf_stats_reset(&empty_phase_stats);
        phase_stats = &empty_phase_stats;
    }

    /* Get finish loading stats */
    nmo_runtime_load_stats_t stats;
    bool has_stats = (nmo_document_get_runtime_load_stats(c->document, &stats) == NMO_OK);

    nmo_cli_record_t *rec = nmo_cli_record_new();
    bool ok = rec != NULL;
    ok = ok && nmo_cli_record_title(rec, "Load Phases");
    ok = ok && nmo_cli_record_str(rec, "file", "File", c->file_path);
    ok = ok && nmo_cli_record_str(rec, "profile", "Profile",
                                  debug_load_profile_name(profile));
    ok = ok && nmo_cli_record_bool(rec, "stats_available", NULL, has_stats);

    if (!has_stats) {
        ok = ok && nmo_cli_record_raw(rec, "\nLoad statistics unavailable\n");
    } else {
        ok = ok && nmo_cli_record_raw(rec, "\n");
        ok = ok && nmo_cli_record_uint(rec, "total_objects", "Total Objects",
                                       stats.total_objects);

        ok = ok && nmo_cli_record_raw(rec, "\nReferences:\n");
        nmo_cli_record_t *refs = ok ? nmo_cli_record_object(rec, "references") : NULL;
        ok = refs != NULL;
        if (ok) {
            nmo_cli_record_set_key_width(refs, 14);
        }
        ok = ok && nmo_cli_record_uint(refs, "total", "  Total",
                                       stats.references.total);
        ok = ok && nmo_cli_record_uint(refs, "resolved", "  Resolved",
                                       stats.references.resolved);
        ok = ok && nmo_cli_record_uint(refs, "unresolved", "  Unresolved",
                                       stats.references.unresolved);
        ok = ok && nmo_cli_record_uint(refs, "ambiguous", "  Ambiguous",
                                       stats.references.ambiguous);

        ok = ok && nmo_cli_record_raw(rec, "\nIndexes:\n");
        nmo_cli_record_t *idx = ok ? nmo_cli_record_object(rec, "indexes") : NULL;
        ok = idx != NULL;
        if (ok) {
            nmo_cli_record_set_key_width(idx, 14);
        }
        ok = ok && nmo_cli_record_uint(idx, "class_entries", "  Classes",
                                       stats.indexes.class_entries);
        ok = ok && nmo_cli_record_uint(idx, "name_entries", "  Names",
                                       stats.indexes.name_entries);
        ok = ok && nmo_cli_record_uint(idx, "guid_entries", "  GUIDs",
                                       stats.indexes.guid_entries);
        ok = ok && nmo_cli_record_uint(idx, "memory_usage", "  Memory",
                                       stats.indexes.memory_usage);
        ok = ok && nmo_cli_record_set_text_fmt(idx, "%zu bytes",
                                               stats.indexes.memory_usage);

        ok = ok && nmo_cli_record_raw(rec, "\n");
        ok = ok && nmo_cli_record_uint(rec, "manager_errors", "Manager Errors",
                                       stats.manager_errors);
    }
    ok = ok && debug_add_load_phase_stats(rec, phase_stats);

    return nmo_cmd_ctx_emit_checked_record(
        c, rec, ok, "debug.load-phases", 16, c->colorize);
}

int nmo_cmd_debug_load_phases(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    nmo_cmd_ctx_t c;
    nmo_cmd_ctx_begin(&c, global);

    nmo_load_profile_t profile;
    int rc = debug_parse_load_profile(&c, argc, argv, &profile);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }

    nmo_load_perf_stats_t phase_stats;
    nmo_load_perf_stats_reset(&phase_stats);

    nmo_load_options_t load_opts = nmo_load_options_default();
    load_opts.profile = profile;
    load_opts.collect_perf_stats = true;
    load_opts.perf_stats = &phase_stats;

    c.load_options = &load_opts;
    rc = nmo_cmd_ctx_open(&c);
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        rc = debug_load_phases_run(&c, profile, &phase_stats);
    }
    return nmo_cmd_ctx_done(&c, rc);
}

static int debug_run_cli_no_args(int argc, char **argv,
                                 const nmo_cli_global_opts_t *global,
                                 const char *usage,
                                 int (*run_fn)(nmo_cmd_ctx_t *))
{
    nmo_cmd_ctx_t c;
    nmo_cmd_ctx_begin(&c, global);
    int rc = nmo_cmd_ctx_open_without_args(&c, argc, argv, usage);
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        rc = run_fn(&c);
    }
    return nmo_cmd_ctx_done(&c, rc);
}

/* ============================================================================
 * debug chunks - Iterate objects to list chunk debug info
 * ============================================================================ */

static int debug_chunks_run(nmo_cmd_ctx_t *c)
{
    static const nmo_cli_table_col_t columns[] = {
        {"ObjectID", NMO_CLI_ALIGN_RIGHT, 5, 0},
        {"ClassID", NMO_CLI_ALIGN_RIGHT, 5, 0},
        {"Class", NMO_CLI_ALIGN_LEFT, 15, 25},
        {"DataSize", NMO_CLI_ALIGN_RIGHT, 8, 0},
        {"PackSize", NMO_CLI_ALIGN_RIGHT, 8, 0},
        {"Options", NMO_CLI_ALIGN_LEFT, 8, 32},
    };

    nmo_core_record_list_t items = {0};
    nmo_core_iter_result_t result = {0};
    int rc = nmo_core_object_query_run(c, NULL, debug_chunks_object,
                                       &items, &result);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        nmo_core_record_list_free(&items);
        fprintf(stderr, "Error: Failed to query objects\n");
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    size_t chunk_count = items.count;
    nmo_cli_record_t *rec = nmo_cli_record_new();
    bool ok = rec != NULL &&
              nmo_cli_record_title(rec, "Chunk Debug Info") &&
              nmo_cli_record_uint(rec, "object_count", NULL, result.matched) &&
              nmo_cli_record_uint(rec, "chunk_count", NULL, chunk_count) &&
              nmo_cli_record_raw_fmt(rec, "Chunks: %zu (from %zu objects)\n\n",
                                     chunk_count, result.matched);
    ok = nmo_core_record_list_to_array(&items, ok ? rec : NULL, "chunks", columns,
                                       sizeof(columns) / sizeof(columns[0]));
    return nmo_cmd_ctx_emit_checked_record(
        c, rec, ok, "debug.chunks", 0, c->colorize);
}

int nmo_cmd_debug_chunks(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    return debug_run_cli_no_args(argc, argv, global,
                                 "nmo debug chunks <file>", debug_chunks_run);
}

/* ============================================================================
 * debug objects
 * ============================================================================ */

static int debug_objects_run(nmo_cmd_ctx_t *c)
{
    static const nmo_cli_table_col_t columns[] = {
        {"Idx", NMO_CLI_ALIGN_RIGHT, 4, 0},
        {"ID", NMO_CLI_ALIGN_RIGHT, 5, 0},
        {"Flags", NMO_CLI_ALIGN_RIGHT, 10, 0},
        {"Class", NMO_CLI_ALIGN_LEFT, 15, 25},
        {"Name", NMO_CLI_ALIGN_LEFT, 20, 40},
        {"Chunk", NMO_CLI_ALIGN_RIGHT, 8, 0},
    };

    nmo_core_record_list_t items = {0};
    nmo_core_iter_result_t result = {0};
    int rc = nmo_core_object_query_run(c, NULL, debug_objects_object,
                                       &items, &result);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        nmo_core_record_list_free(&items);
        fprintf(stderr, "Error: Failed to query objects\n");
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = nmo_cli_record_new();
    bool ok = rec != NULL &&
              nmo_cli_record_title(rec, "Object Debug Info") &&
              nmo_cli_record_uint(rec, "object_count", NULL, result.matched) &&
              nmo_cli_record_raw_fmt(rec, "Objects: %zu\n\n", result.matched);
    ok = nmo_core_record_list_to_array(&items, ok ? rec : NULL, "objects", columns,
                                       sizeof(columns) / sizeof(columns[0]));
    return nmo_cmd_ctx_emit_checked_record(
        c, rec, ok, "debug.objects", 0, c->colorize);
}

int nmo_cmd_debug_objects(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    return debug_run_cli_no_args(argc, argv, global,
                                 "nmo debug objects <file>", debug_objects_run);
}

/* ============================================================================
 * debug export
 * ============================================================================ */

static int debug_export_parse(nmo_cmd_ctx_t *c, int argc, char **argv,
                              bool *include_data,
                              size_t *max_bytes)
{
    static const nmo_opt_def_t opts[] = {
        {"--data",      "--include-data", NMO_OPT_FLAG, "Include chunk data"},
        {"--max-bytes", NULL,             NMO_OPT_UINT, "Max bytes for data dump (default: 4096)"},
    };
    nmo_opt_val_t vals[2];
    const char *pos[16];
    nmo_opt_result_t r = NMO_OPT_RESULT(vals, pos);
    int rc = nmo_cmd_ctx_parse(c, argc, argv, opts, 2, &r);
    if (rc) return rc;

    *include_data = vals[0].val.flag;
    *max_bytes = vals[1].present ? (size_t)vals[1].val.u : 4096;
    return NMO_CLI_EXIT_SUCCESS;
}

static int debug_export_run(nmo_cmd_ctx_t *c, bool include_data, size_t max_bytes)
{
    nmo_debug_export_data_t export_data = {
        .include_data = include_data,
        .max_bytes = max_bytes,
    };
    nmo_core_iter_result_t result = {0};
    int rc = nmo_core_object_query_run(c, NULL, debug_export_object,
                                       &export_data, &result);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        nmo_core_record_list_free(&export_data.items);
        fprintf(stderr, "Error: Failed to query objects\n");
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = nmo_cli_record_new();
    bool ok = rec != NULL &&
              nmo_cli_record_str(rec, "file", NULL, c->file_path) &&
              nmo_cli_record_bool(rec, "include_data", NULL, include_data) &&
              nmo_cli_record_uint(rec, "max_bytes", NULL, max_bytes) &&
              nmo_cli_record_uint(rec, "object_count", NULL, result.matched);
    ok = nmo_core_record_list_to_array(&export_data.items, ok ? rec : NULL,
                                       "objects", NULL, 0);

    /* The snapshot is JSON in every output format. */
    nmo_cmd_ctx_t json_ctx = *c;
    json_ctx.is_json = true;
    rc = nmo_cmd_ctx_emit_checked_record(
        &json_ctx, rec, ok, "debug.export", 0, json_ctx.colorize);

    if (rc == NMO_CLI_EXIT_SUCCESS && !c->is_json && c->global &&
        c->global->output_path) {
        fprintf(stdout, "Exported %zu objects to %s\n", result.matched, c->global->output_path);
    }
    return rc;
}

int nmo_cmd_debug_export(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    bool include_data = false;
    size_t max_bytes = 4096;
    nmo_cmd_ctx_t c;
    nmo_cmd_ctx_begin(&c, global);
    int rc = debug_export_parse(&c, argc, argv, &include_data, &max_bytes);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }

    rc = nmo_cmd_ctx_open(&c);
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        rc = debug_export_run(&c, include_data, max_bytes);
    }
    return nmo_cmd_ctx_done(&c, rc);
}

int nmo_cmd_debug_probe(int argc,
                        char **argv,
                        const nmo_cli_global_opts_t *global)
{
    nmo_cli_global_opts_t local_global = *global;
    nmo_debug_probe_args_t args;
    const char *input_path = NULL;
    const char *output_path = NULL;
    bool dry_run = false;
    int rc = debug_probe_parse(
        argc, argv, &local_global, &args, &input_path, &output_path, &dry_run);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }

    const nmo_cli_write_spec_t spec = {
        .command_name = "debug.probe",
        .output_required_unless_dry_run = true,
    };
    rc = nmo_cli_run_write_command(
        input_path, output_path, dry_run, &local_global, &spec,
        debug_probe_mutate, debug_probe_report, &args);
    if (args.report_ready) {
        nmo_edit_report_dispose(&args.report);
    }
    nmo_probe_analysis_dispose(&args.selector_analysis);
    return rc;
}

int nmo_cmd_debug_in_session(nmo_cmd_ctx_t *ctx, int argc, char **argv)
{
    if (!ctx || argc < 1 || !argv || !argv[0]) {
        fprintf(stderr, "Usage: debug load-phases|chunks|objects|export|probe ...\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    if (strcmp(argv[0], "load-phases") == 0 || strcmp(argv[0], "lp") == 0) {
        nmo_load_profile_t profile;
        int rc = debug_parse_load_profile(ctx, argc, argv, &profile);
        return rc == NMO_CLI_EXIT_SUCCESS
            ? debug_load_phases_run(ctx, profile, NULL)
            : rc;
    }
    if (strcmp(argv[0], "chunks") == 0 || strcmp(argv[0], "ch") == 0) {
        return debug_chunks_run(ctx);
    }
    if (strcmp(argv[0], "objects") == 0 || strcmp(argv[0], "obj") == 0) {
        return debug_objects_run(ctx);
    }
    if (strcmp(argv[0], "export") == 0 || strcmp(argv[0], "x") == 0) {
        bool include_data = false;
        size_t max_bytes = 4096;
        int rc = debug_export_parse(ctx, argc, argv, &include_data, &max_bytes);
        return rc == NMO_CLI_EXIT_SUCCESS
            ? debug_export_run(ctx, include_data, max_bytes)
            : rc;
    }

    fprintf(stderr, "Unsupported debug read action in session: %s\n", argv[0]);
    return NMO_CLI_EXIT_ARG_ERROR;
}

