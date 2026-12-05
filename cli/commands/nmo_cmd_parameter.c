/**
 * @file nmo_cmd_parameter.c
 * @brief CLI parameter command group implementation
 */

#include "nmo_cmd_parameter.h"

#include "nmo_cmd_behavior_internal.h"
#include "nmo_cmd_object.h"
#include "nmo_cmd_object_internal.h"

#include "../nmo_cmd_ctx.h"
#include "../nmo_cmd_core.h"
#include "../nmo_cli_record.h"
#include "../nmo_edit_report_json.h"
#include "../nmo_cli_write.h"
#include "../nmo_tool_common.h"
#include "../nmo_opt.h"

#include "nmo.h"
#include "behavior/nmo_behavior_analyze.h"
#include "edit/nmo_edit_plan.h"
#include "object/nmo_context.h"
#include "behavior/nmo_behavior_view.h"
#include "object/nmo_object_types.h"
#include "object/nmo_class_ids.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "format/nmo_object.h"
#include "type/nmo_type_system.h"
#include "type/nmo_type_string.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/nmo_object_repository.h"
#include "core/nmo_parse.h"
#include "core/nmo_string.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int is_parameter_class(const nmo_type_registry_t *registry, nmo_class_id_t class_id) {
    if (!registry) {
        return 0;
    }

    if (nmo_type_registry_is_class_derived_from(
            registry, (uint32_t)class_id, (uint32_t)NMO_CID_PARAMETER)) {
        return 1;
    }

    return class_id == NMO_CID_PARAMETERIN ||
           class_id == NMO_CID_PARAMETEROUT ||
           class_id == NMO_CID_PARAMETEROPERATION;
}

static int parameter_list_build_row(const nmo_cmd_ctx_t *c,
                                    nmo_object_t *obj,
                                    nmo_cli_record_t *rec,
                                    void *user_data)
{
    (void)user_data;
    nmo_class_id_t class_id = nmo_object_get_class_id(obj);
    const char *class_name = nmo_cli_class_name_from_id(c->ctx, class_id);
    const char *name = nmo_object_get_name(obj);

    bool ok = nmo_cli_record_uint(rec, "id", "ID", nmo_object_get_id(obj)) &&
              nmo_cli_record_uint(rec, "class_id", NULL, class_id);
    if (class_name) {
        ok = ok && nmo_cli_record_str(rec, "class_name", "Class", class_name);
    } else {
        ok = ok && nmo_cli_record_text(rec, "Class", "-");
    }
    ok = ok && nmo_cli_record_str_opt(rec, "name", "Name", name, "-");
    return ok ? 1 : -1;
}

static const char *parameter_trace_step_type_name(nmo_behavior_trace_step_type_t type) {
    switch (type) {
        case NMO_BEHAVIOR_TRACE_STEP_START:
            return "start";
        case NMO_BEHAVIOR_TRACE_STEP_SHARED_SOURCE:
            return "shared_source";
        case NMO_BEHAVIOR_TRACE_STEP_DIRECT_SOURCE:
            return "direct_source";
        default:
            return "unknown";
    }
}

/*
 * The steps a ParameterIn's value is traced through. JSON: "source_chain".
 * Text: a "Source Chain:" list, one numbered step per line.
 */
static bool parameter_add_source_chain(nmo_cli_record_t *rec,
                                       const nmo_array_t *chain,
                                       nmo_object_repository_t *repo,
                                       const nmo_type_registry_t *registry)
{
    const nmo_behavior_trace_step_t *steps =
        (const nmo_behavior_trace_step_t *)chain->data;

    bool ok = nmo_cli_record_raw(rec, "Source Chain:\n");
    nmo_cli_record_array_t *arr = ok ? nmo_cli_record_array(rec, "source_chain", NULL) : NULL;
    ok = arr != NULL;
    if (ok) {
        nmo_cli_record_array_omit_heading(arr);
    }
    for (size_t i = 0; ok && i < chain->count; ++i) {
        const char *step_name = parameter_trace_step_type_name(steps[i].type);
        const char *name = resolve_name(repo, steps[i].id);
        nmo_object_t *obj = nmo_object_repository_find_by_id(repo, steps[i].id);
        nmo_guid_t type_guid = get_param_type_guid(obj);
        bool has_type = !nmo_guid_is_null(type_guid);
        const char *type_name = has_type ? resolve_type(registry, type_guid) : "";

        nmo_cli_record_t *step = nmo_cli_record_new();
        ok = step != NULL &&
             nmo_cli_record_uint(step, "id", NULL, steps[i].id) &&
             nmo_cli_record_uint(step, "class_id", NULL, steps[i].class_id) &&
             nmo_cli_record_str(step, "step", NULL, step_name) &&
             nmo_cli_record_str(step, "name", NULL, name) &&
             nmo_cli_record_uint(step, "owner_id", NULL, steps[i].owner_id) &&
             nmo_cli_record_str(step, "owner_name", NULL,
                                resolve_name(repo, steps[i].owner_id));
        if (has_type) {
            ok = ok && nmo_cli_record_guid(step, "type_guid", NULL, type_guid) &&
                 nmo_cli_record_str(step, "type_name", NULL, type_name);
        }
        ok = ok && nmo_cli_record_set_summary_fmt(
            step, "  %zu. #%u %s%s%s%s (%s)", i, steps[i].id, name,
            has_type ? " [" : "", type_name, has_type ? "]" : "", step_name);
        if (!ok) {
            nmo_cli_record_free(step);
        } else {
            ok = nmo_cli_record_array_add(arr, step);
        }
    }
    return ok;
}

/*
 * The object a ParameterIn chain ends at. JSON: the resolved_* fields. Text:
 * a "Resolved: #<id> <name> = <value>" line when the source has a value.
 */
static bool parameter_add_resolved_source(nmo_cli_record_t *rec,
                                          nmo_context_t *ctx,
                                          nmo_object_repository_t *repo,
                                          nmo_object_t *resolved,
                                          const nmo_type_registry_t *registry,
                                          const nmo_document_t *document)
{
    nmo_object_id_t resolved_id = nmo_object_get_id(resolved);
    nmo_class_id_t resolved_class = nmo_object_get_class_id(resolved);
    const char *class_name = ctx ? nmo_cli_class_name_from_id(ctx, resolved_class) : NULL;

    bool ok = nmo_cli_record_uint(rec, "resolved_source_id", NULL, resolved_id) &&
              nmo_cli_record_uint(rec, "resolved_class_id", NULL, resolved_class);
    if (class_name) {
        ok = ok && nmo_cli_record_str(rec, "resolved_class_name", NULL, class_name);
    }
    ok = ok && nmo_cli_record_str_opt(rec, "resolved_name", NULL,
                                      nmo_object_get_name(resolved), NULL);

    nmo_guid_t type_guid = get_param_type_guid(resolved);
    if (!nmo_guid_is_null(type_guid)) {
        ok = ok && nmo_cli_record_guid(rec, "resolved_type_guid", NULL, type_guid) &&
             nmo_cli_record_str(rec, "resolved_type_name", NULL,
                                resolve_type(registry, type_guid));
    }

    const nmo_parameter_state_t *pstate = nmo_parameter_get_state(resolved);
    if (!ok || !pstate) {
        return ok;
    }

    ok = nmo_cli_record_str(rec, "resolved_mode", NULL,
                            nmo_behavior_param_mode_to_string(pstate->mode));
    char *value = registry
        ? nmo_core_param_value_dup(pstate, registry, document)
        : NULL;
    if (value) {
        ok = ok && nmo_cli_record_str_opt(rec, "resolved_value", NULL, value, NULL) &&
             nmo_cli_record_raw_fmt(rec, "Resolved: #%u %s = %s\n", resolved_id,
                                    resolve_name(repo, resolved_id), value);
        free(value);
    }
    if (pstate->buffer_data.data) {
        ok = ok && nmo_cli_record_uint(rec, "resolved_buffer_size", NULL,
                                       (uint64_t)pstate->buffer_data.count);
    }
    return ok;
}

/* JSON keys for one ParameterOperation operand. */
typedef struct parameter_operand_keys {
    const char *id;
    const char *name;
    const char *type_guid;
    const char *type_name;
} parameter_operand_keys_t;

static const parameter_operand_keys_t parameter_in1_keys = {
    "in1_id", "in1_name", "in1_type_guid", "in1_type_name"};
static const parameter_operand_keys_t parameter_in2_keys = {
    "in2_id", "in2_name", "in2_type_guid", "in2_type_name"};
static const parameter_operand_keys_t parameter_out_keys = {
    "out_id", "out_name", "out_type_guid", "out_type_name"};

/* One operand. Text: "<label>: #<id> <name> [<type>]". */
static bool parameter_add_operation_param(nmo_cli_record_t *rec,
                                          nmo_object_repository_t *repo,
                                          const nmo_type_registry_t *registry,
                                          const parameter_operand_keys_t *keys,
                                          const char *label,
                                          nmo_object_id_t param_id)
{
    if (param_id == 0) {
        return true;
    }

    nmo_object_t *param = repo ? nmo_object_repository_find_by_id(repo, param_id) : NULL;
    nmo_guid_t type_guid = get_param_type_guid(param);
    bool has_type = !nmo_guid_is_null(type_guid);
    const char *name = repo ? resolve_name(repo, param_id) : "";
    const char *type_name = has_type ? resolve_type(registry, type_guid) : "";

    bool ok = true;
    if (repo) {
        ok = nmo_cli_record_uint(rec, keys->id, NULL, param_id) &&
             nmo_cli_record_str(rec, keys->name, NULL, name);
        if (has_type) {
            ok = ok && nmo_cli_record_guid(rec, keys->type_guid, NULL, type_guid) &&
                 nmo_cli_record_str(rec, keys->type_name, NULL, type_name);
        }
    }
    return ok && nmo_cli_record_raw_fmt(rec, "%s: #%u%s%s%s%s%s\n", label, param_id,
                                        repo ? " " : "", name,
                                        has_type ? " [" : "", type_name,
                                        has_type ? "]" : "");
}

/* A ParameterOperation's GUID, owner, and operands. */
static bool parameter_add_operation(nmo_cli_record_t *rec,
                                    nmo_object_repository_t *repo,
                                    const nmo_type_registry_t *registry,
                                    const nmo_parameteroperation_state_t *op)
{
    char guid_buf[NMO_GUID_STRING_SIZE];
    nmo_guid_format(op->operation_guid, guid_buf, sizeof(guid_buf));
    const char *operation_name =
        nmo_type_registry_guid_to_name(registry, op->operation_guid);
    bool named = operation_name && operation_name[0];

    bool ok = nmo_cli_record_guid(rec, "operation_guid", NULL, op->operation_guid) &&
              nmo_cli_record_str_opt(rec, "operation_name", NULL, operation_name, NULL) &&
              nmo_cli_record_raw_fmt(rec, "Operation GUID: %s%s%s%s\n", guid_buf,
                                     named ? " (" : "", named ? operation_name : "",
                                     named ? ")" : "");

    if (op->has_owner) {
        nmo_object_id_t owner_id = nmo_parameteroperation_owner_id(op);
        const char *owner_name = repo ? resolve_name(repo, owner_id) : "";
        ok = ok && nmo_cli_record_uint(rec, "owner_id", NULL, owner_id);
        if (repo) {
            ok = ok && nmo_cli_record_str(rec, "owner_name", NULL, owner_name);
        }
        ok = ok && nmo_cli_record_raw_fmt(rec, "Owner: #%u%s%s\n", owner_id,
                                          repo ? " " : "", owner_name);
    }
    if (op->has_in1) {
        ok = ok && parameter_add_operation_param(rec, repo, registry, &parameter_in1_keys,
                                                 "Input 1", nmo_parameteroperation_in1_id(op));
    }
    if (op->has_in2) {
        ok = ok && parameter_add_operation_param(rec, repo, registry, &parameter_in2_keys,
                                                 "Input 2", nmo_parameteroperation_in2_id(op));
    }
    if (op->has_out) {
        ok = ok && parameter_add_operation_param(rec, repo, registry, &parameter_out_keys,
                                                 "Output", nmo_parameteroperation_out_id(op));
    }
    return ok;
}

/*
 * Where a ParameterIn gets its value: the source chain, then the resolved
 * source or, in JSON, why the chain did not resolve.
 */
static bool parameter_add_parameterin_resolution(nmo_cli_record_t *rec,
                                                 nmo_context_t *ctx,
                                                 nmo_document_t *document,
                                                 nmo_object_repository_t *repo,
                                                 const nmo_type_registry_t *registry,
                                                 nmo_object_id_t param_id)
{
    if (!document || !repo || param_id == 0) {
        return true;
    }

    nmo_array_t chain;
    if (nmo_array_init(&chain, sizeof(nmo_behavior_trace_step_t), 8, NULL) != NMO_OK) {
        return true;
    }

    bool ok = true;
    if (nmo_behavior_analyze_trace_param_chain(document, param_id,
                                               &chain, 32) == NMO_OK &&
        chain.count > 0) {
        ok = parameter_add_source_chain(rec, &chain, repo, registry);

        const nmo_behavior_trace_step_t *steps =
            (const nmo_behavior_trace_step_t *)chain.data;
        nmo_object_t *resolved =
            nmo_object_repository_find_by_id(repo, steps[chain.count - 1].id);
        if (resolved && nmo_object_get_class_id(resolved) != NMO_CID_PARAMETERIN) {
            ok = ok && parameter_add_resolved_source(rec, ctx, repo, resolved,
                                                     registry, document);
        } else {
            const char *reason =
                (chain.count == 1) ? "no_source" : "chain_ended_at_parameter_in";
            ok = ok && nmo_cli_record_str(rec, "unresolved_reason", NULL, reason);
        }
    }

    nmo_array_dispose(&chain);
    return ok;
}

static bool parameter_query_predicate(const nmo_object_t *obj, void *user_data) {
    const nmo_type_registry_t *registry = (const nmo_type_registry_t *)user_data;
    return obj && is_parameter_class(registry, nmo_object_get_class_id(obj)) != 0;
}

static int parameter_list_build_cb(nmo_cmd_ctx_t *c, void *user_data,
                                   nmo_cli_record_t **out_rec)
{
    (void)user_data;
    static const nmo_cli_table_col_t columns[] = {
        {"ID", NMO_CLI_ALIGN_RIGHT, 5, 0},
        {"Class", NMO_CLI_ALIGN_LEFT, 20, 30},
        {"Name", NMO_CLI_ALIGN_LEFT, 20, 50},
    };
    if (!c->registry) {
        fprintf(stderr, "Error: Type registry unavailable\n");
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }
    nmo_object_query_t query = {
        .predicate = parameter_query_predicate,
        .predicate_user_data = (void *)c->registry,
    };
    const nmo_core_object_list_spec_t spec = {
        .command_name = "parameter.list",
        .title_prefix = "Parameters",
        .array_key = "objects",
        .columns = columns,
        .column_count = sizeof(columns) / sizeof(columns[0]),
        .build_row = parameter_list_build_row,
    };
    int rc = nmo_core_build_object_list_record(c, &query, &spec, out_rec);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        fprintf(stderr, "Error: %s\n",
                rc == NMO_CLI_EXIT_INTERNAL_ERROR ? "Out of memory" : "Failed to query objects");
    }
    return rc;
}

int nmo_cmd_parameter_list(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    if (global->batch_mode) {
        return nmo_cmd_batch_run_record_files(
            argc, argv, global,
            "nmo --batch parameter list <file1> <file2> ...",
            "parameter.list", 0, parameter_list_build_cb, NULL);
    }

    nmo_cmd_ctx_t c;
    nmo_cmd_ctx_begin_readonly(&c, global);
    int rc = nmo_cmd_ctx_open_without_args(&c, argc, argv, "nmo parameter list <file>");
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        nmo_cli_record_t *rec = NULL;
        rc = parameter_list_build_cb(&c, NULL, &rec);
        if (rc == NMO_CLI_EXIT_SUCCESS) {
            rc = nmo_cmd_ctx_emit_record(&c, rec, "parameter.list", 0, c.colorize);
        }
    }
    return nmo_cmd_ctx_done(&c, rc);
}

typedef struct parameter_inspect_info {
    nmo_class_id_t class_id;
    const nmo_parameter_state_t *pstate;
    const nmo_parameteroperation_state_t *op_state;
    nmo_guid_t type_guid;
    nmo_object_id_t owner_id;
    nmo_object_id_t source_id;
    uint8_t is_shared;
    uint32_t destination_count;
} parameter_inspect_info_t;

static const void *parameter_inspect_extract(nmo_object_t *obj,
                                             parameter_inspect_info_t *info)
{
    memset(info, 0, sizeof(*info));
    info->type_guid = NMO_GUID_NULL;
    info->class_id = nmo_object_get_class_id(obj);
    const void *state = nmo_object_get_state(obj);
    if (!state) return NULL;

    if (info->class_id == NMO_CID_PARAMETERIN) {
        const nmo_parameterin_state_t *pin = (const nmo_parameterin_state_t *)state;
        info->type_guid = pin->type_guid;
        info->owner_id = nmo_parameterin_owner_id(pin);
        info->source_id = nmo_parameterin_source_id(pin);
        info->is_shared = pin->is_shared;
    } else if (info->class_id == NMO_CID_PARAMETEROPERATION) {
        info->op_state = (const nmo_parameteroperation_state_t *)state;
    } else {
        info->pstate = (const nmo_parameter_state_t *)state;
        info->type_guid = info->pstate->type_guid;
        if (info->class_id == NMO_CID_PARAMETEROUT) {
            const nmo_parameterout_state_t *pout = (const nmo_parameterout_state_t *)state;
            info->owner_id = nmo_parameterout_owner_id(pout);
            info->destination_count = nmo_parameterout_valid_destination_count(pout);
        } else if (info->class_id == NMO_CID_PARAMETERLOCAL) {
            info->owner_id = nmo_parameterlocal_owner_id(
                (const nmo_parameterlocal_state_t *)state);
        }
    }
    return state;
}

static bool parameter_add_header(nmo_cli_record_t *rec,
                                 const nmo_cmd_ctx_t *c,
                                 nmo_object_t *obj,
                                 const char *title_fmt,
                                 const char *indent)
{
    nmo_object_id_t object_id = nmo_object_get_id(obj);
    nmo_class_id_t class_id = nmo_object_get_class_id(obj);
    const char *class_name = nmo_cli_class_name_from_id(c->ctx, class_id);
    const char *name = nmo_object_get_name(obj);

    bool ok = nmo_cli_record_raw_fmt(rec, title_fmt, object_id) &&
              nmo_cli_record_raw_fmt(rec, "%sClass: %s (CID %u)\n", indent,
                                     class_name ? class_name : "?", class_id) &&
              nmo_cli_record_uint(rec, "id", NULL, object_id) &&
              nmo_cli_record_uint(rec, "class_id", NULL, class_id);
    if (class_name) {
        ok = ok && nmo_cli_record_str(rec, "class_name", NULL, class_name);
    }
    if (name && name[0]) {
        ok = ok && nmo_cli_record_str(rec, "name", NULL, name) &&
             nmo_cli_record_raw_fmt(rec, "%sName:  %s\n", indent, name);
    }
    return ok;
}

static bool parameter_add_relations(nmo_cli_record_t *rec,
                                    const nmo_cmd_ctx_t *c,
                                    nmo_object_repository_t *repo,
                                    nmo_object_id_t object_id,
                                    const parameter_inspect_info_t *info,
                                    const char *indent)
{
    bool ok = true;
    if (info->owner_id != 0) {
        nmo_object_t *owner_obj = repo
            ? nmo_object_repository_find_by_id(repo, info->owner_id) : NULL;
        const char *owner_name = owner_obj ? nmo_object_get_name(owner_obj) : NULL;
        bool named = owner_name && owner_name[0];
        ok = nmo_cli_record_uint(rec, "owner_id", NULL, info->owner_id) &&
             nmo_cli_record_raw_fmt(rec, "%sOwner: #%u%s%s%s\n", indent,
                                    info->owner_id, named ? " (" : "",
                                    named ? owner_name : "", named ? ")" : "");
    }
    if (ok && info->source_id != 0) {
        ok = nmo_cli_record_uint(rec, "source_id", NULL, info->source_id) &&
             nmo_cli_record_bool(rec, "is_shared", NULL, info->is_shared != 0) &&
             nmo_cli_record_raw_fmt(rec, "%sSource: #%u%s\n", indent, info->source_id,
                                    info->is_shared ? " (shared)" : " (direct)");
    }
    if (ok && info->class_id == NMO_CID_PARAMETERIN) {
        ok = parameter_add_parameterin_resolution(
            rec, c->ctx, c->document, repo, c->registry, object_id);
    }
    if (ok && info->op_state != NULL) {
        ok = parameter_add_operation(rec, repo, c->registry, info->op_state);
    }
    if (ok && info->destination_count > 0) {
        ok = nmo_cli_record_uint(rec, "destination_count", NULL, info->destination_count) &&
             nmo_cli_record_raw_fmt(rec, "%sDestinations: %u\n", indent, info->destination_count);
    }
    return ok;
}

static int parameter_show_run(nmo_cmd_ctx_t *c, uint32_t object_id,
                              int argc, char **argv,
                              const nmo_cli_global_opts_t *global,
                              bool from_cli)
{
    nmo_object_repository_t *repo = nmo_tool_owner_repository(c->document);
    nmo_object_t *obj = repo ? nmo_object_repository_find_by_id(repo, object_id) : NULL;
    if (!obj) {
        fprintf(stderr, "Error: Object #%u not found\n", object_id);
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    nmo_class_id_t cid = nmo_object_get_class_id(obj);
    if (!is_parameter_class(c->registry, cid)) {
        if (from_cli) {
            nmo_cmd_ctx_done(c, NMO_CLI_EXIT_SUCCESS);
            return nmo_cmd_object_show(argc, argv, global);
        }
        return nmo_cmd_object_show_in_session(c, argc, argv);
    }

    parameter_inspect_info_t info;
    parameter_inspect_extract(obj, &info);
    const nmo_parameter_state_t *pstate = info.pstate;

    char *value_buf = NULL;
    if (pstate && c->registry) {
        value_buf = nmo_core_param_value_dup(pstate, c->registry, c->document);
    }

    size_t summary_size = 8192;
    char *summary_buf = (char *)malloc(summary_size);
    if (!summary_buf) {
        free(value_buf);
        fprintf(stderr, "Error: Memory allocation failed\n");
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }
    summary_buf[0] = '\0';
    if (pstate && c->registry) {
        nmo_behavior_param_format_summary(
            pstate, (nmo_type_registry_t *)c->registry, c->document,
            summary_buf, summary_size);
    }

    char hex_buf[256] = "";
    if (pstate && pstate->mode == CKPARAM_MODE_BUFFER &&
        pstate->buffer_data.data != NULL &&
        pstate->buffer_data.count > 0 && pstate->buffer_data.count < 64) {
        nmo_format_hex(pstate->buffer_data.data, pstate->buffer_data.count, 0,
                       hex_buf, sizeof(hex_buf));
    }

    const char *type_name_display = NULL;
    if (cid == NMO_CID_PARAMETERIN && c->registry && !nmo_guid_is_null(info.type_guid)) {
        type_name_display = nmo_type_registry_guid_to_name(
            (nmo_type_registry_t *)c->registry, info.type_guid);
    } else if (pstate && cid != NMO_CID_PARAMETERLOCAL) {
        type_name_display = nmo_behavior_param_type_name(
            pstate, (nmo_type_registry_t *)c->registry);
    }

    nmo_cli_record_t *rec = nmo_cli_record_new();
    bool ok = rec != NULL &&
              parameter_add_header(rec, c, obj, "Parameter #%u\n", "  ");
    if (ok && type_name_display) {
        ok = nmo_cli_record_str(rec, "type", NULL, type_name_display) &&
             nmo_cli_record_raw_fmt(rec, "  Type:  %s\n", type_name_display);
    }
    if (ok && pstate) {
        const char *mode = nmo_behavior_param_mode_to_string(pstate->mode);
        ok = nmo_cli_record_str(rec, "mode", NULL, mode) &&
             nmo_cli_record_raw_fmt(rec, "  Mode:  %s\n", mode) &&
             nmo_cli_record_str_opt(rec, "value", NULL, value_buf, NULL);
        if (ok && pstate->buffer_data.data) {
            ok = nmo_cli_record_uint(rec, "buffer_size", NULL,
                                     (uint64_t)pstate->buffer_data.count);
        }
        ok = ok && nmo_cli_record_str_opt(rec, "hex", NULL, hex_buf[0] ? hex_buf : NULL, NULL);
    }
    ok = ok && parameter_add_relations(rec, c, repo, object_id, &info, "  ");
    if (ok && summary_buf[0]) {
        ok = nmo_cli_record_raw_fmt(rec, "  Value: %s\n", summary_buf);
    }
    if (ok && pstate && pstate->buffer_data.data) {
        ok = nmo_cli_record_raw_fmt(rec, "  Buffer: %zu bytes\n",
                                    pstate->buffer_data.count);
    }
    if (ok && hex_buf[0]) {
        ok = nmo_cli_record_raw_fmt(rec, "  Hex:   %s\n", hex_buf);
    }

    free(value_buf);
    free(summary_buf);
    return nmo_cmd_ctx_emit_checked_record(c, rec, ok, "parameter.show", 0, c->colorize);
}

static int parameter_show_parse_id(nmo_cmd_ctx_t *c, int argc, char **argv,
                                   bool expect_file_operand,
                                   uint32_t *object_id, const char *usage)
{
    const char *pos[16];
    nmo_opt_result_t r = NMO_OPT_RESULT(NULL, pos);
    int rc = nmo_cmd_ctx_parse(c, argc, argv, NULL, 0, &r);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }

    if ((expect_file_operand && r.pos_count != 2) || (!expect_file_operand && r.pos_count != 1)) {
        fprintf(stderr, "Usage: %s\n", usage);
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    const char *id_str = r.pos_args[0];
    if (!id_str || !nmo_tool_parse_u32(id_str, object_id)) {
        fprintf(stderr, "Error: Invalid object ID '%s'\n", id_str ? id_str : "(null)");
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    return NMO_CLI_EXIT_SUCCESS;
}

int nmo_cmd_parameter_show(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    const char *usage = "nmo parameter show <id> <file>";
    uint32_t object_id = 0;
    nmo_cmd_ctx_t c;
    nmo_cmd_ctx_begin_readonly(&c, global);
    int rc = parameter_show_parse_id(&c, argc, argv, true, &object_id, usage);
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        rc = nmo_cmd_ctx_open(&c);
    }
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        rc = parameter_show_run(&c, object_id, argc, argv, global, true);
    }
    return nmo_cmd_ctx_done(&c, rc);
}

static int nmo_cmd_parameter_show_in_session(nmo_cmd_ctx_t *ctx, int argc, char **argv) {
    const char *usage = "parameter show <id>";
    uint32_t object_id = 0;
    int rc = parameter_show_parse_id(ctx, argc, argv, false, &object_id, usage);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }

    return parameter_show_run(ctx, object_id, argc, argv, NULL, false);
}

/*
 * "Buffer mode" bytes as the dump shows them: "xx " per byte, 16 per line,
 * at most 64 bytes, then a total when the buffer is longer.
 */
static bool parameter_dump_add_hex(nmo_cli_record_t *rec, const uint8_t *data, size_t size)
{
    size_t display_len = size > 64 ? 64 : size;
    bool ok = nmo_cli_record_raw(rec, "Hex:   ");
    for (size_t row = 0; ok && row < display_len; row += 16) {
        size_t n = display_len - row < 16 ? display_len - row : 16;
        char line[64];
        nmo_format_hex(data + row, n, 0, line, sizeof(line));
        ok = nmo_cli_record_raw_fmt(rec, "%s%s ", row ? "\n       " : "", line);
    }
    if (ok && size > 64) {
        ok = nmo_cli_record_raw_fmt(rec, "\n       ... (%zu bytes total)", size);
    }
    return ok && nmo_cli_record_raw(rec, "\n");
}

/* One parameter with its decoded value, owner, and specialized fields. */
static bool parameter_dump_build_record(const nmo_cmd_ctx_t *c,
                                        nmo_object_repository_t *repo,
                                        nmo_object_t *obj,
                                        nmo_cli_record_t *rec)
{
    nmo_type_registry_t *registry = (nmo_type_registry_t *)c->registry;
    nmo_object_id_t object_id = nmo_object_get_id(obj);
    parameter_inspect_info_t info;
    bool ok = parameter_add_header(rec, c, obj, "=== Parameter #%u ===\n", "");
    if (!parameter_inspect_extract(obj, &info)) {
        return ok && nmo_cli_record_raw(rec, "No state available\n\n");
    }

    const nmo_parameter_state_t *pstate = info.pstate;
    const char *type_name = NULL;
    if (info.class_id == NMO_CID_PARAMETERIN && !nmo_guid_is_null(info.type_guid)) {
        type_name = nmo_type_registry_guid_to_name(registry, info.type_guid);
    } else if (pstate) {
        type_name = nmo_behavior_param_type_name(pstate, registry);
    }
    if (ok && type_name) {
        ok = nmo_cli_record_str(rec, "type_name", NULL, type_name) &&
             nmo_cli_record_raw_fmt(rec, "Type:  %s\n", type_name);
    }
    if (ok && !nmo_guid_is_null(info.type_guid)) {
        char guid_str[NMO_GUID_STRING_SIZE];
        nmo_guid_format(info.type_guid, guid_str, sizeof(guid_str));
        ok = nmo_cli_record_guid(rec, "type_guid", NULL, info.type_guid) &&
             nmo_cli_record_raw_fmt(rec, "GUID:  %s\n", guid_str);
    }

    const char *mode = pstate ? nmo_behavior_param_mode_to_string(pstate->mode) : "none";
    ok = ok && nmo_cli_record_raw_fmt(rec, "Mode:  %s\n", mode);
    char *value = NULL;
    if (ok && pstate) {
        value = nmo_core_param_value_dup(pstate, c->registry, c->document);
        ok = nmo_cli_record_str(rec, "mode", NULL, mode);
        if (ok && value) {
            ok = nmo_cli_record_str(rec, "value", NULL, value);
        }
        if (ok && pstate->buffer_data.data) {
            ok = nmo_cli_record_uint(rec, "buffer_size", NULL,
                                     (uint64_t)pstate->buffer_data.count);
        }
    }

    ok = ok && parameter_add_relations(rec, c, repo, object_id, &info, "");

    if (ok && pstate) {
        if (value) {
            ok = nmo_cli_record_raw_fmt(rec, "Value: %s\n", value);
        }
        if (ok && pstate->buffer_data.data) {
            ok = nmo_cli_record_raw_fmt(rec, "Buffer: %zu bytes\n",
                                        pstate->buffer_data.count);
        }
        if (ok && pstate->mode == CKPARAM_MODE_BUFFER && pstate->buffer_data.data &&
            pstate->buffer_data.count > 0) {
            ok = parameter_dump_add_hex(rec, (const uint8_t *)pstate->buffer_data.data,
                                        pstate->buffer_data.count);
        }
    }
    free(value);

    return ok && nmo_cli_record_raw(rec, "\n");
}

typedef struct parameter_dump_args {
    bool dump_all;
    bool has_filter;
    nmo_guid_t filter_guid;
    uint32_t object_id;
} parameter_dump_args_t;

static int parameter_dump_parse(nmo_cmd_ctx_t *c, int argc, char **argv,
                                bool expect_file_operand,
                                parameter_dump_args_t *args, const char *usage)
{
    memset(args, 0, sizeof(*args));
    args->filter_guid = NMO_GUID_NULL;

    static const nmo_opt_def_t opts[] = {
        {"--all",  "-a", NMO_OPT_FLAG,   "Dump all parameters"},
        {"--type", NULL, NMO_OPT_STRING, "Filter by type GUID"},
    };
    nmo_opt_val_t vals[2];
    const char *pos[16];
    nmo_opt_result_t r = NMO_OPT_RESULT(vals, pos);
    int rc = nmo_cmd_ctx_parse(c, argc, argv, opts, 2, &r);
    if (rc != NMO_CLI_EXIT_SUCCESS) return rc;

    bool dump_all = nmo_opt_flag(&vals[0]);
    const char *type_guid_str = nmo_opt_str(&vals[1]);
    const char *id_str = NULL;
    args->dump_all = dump_all;

    if (dump_all) {
        if ((expect_file_operand && r.pos_count != 1) ||
            (!expect_file_operand && r.pos_count != 0)) {
            fprintf(stderr, "Usage: %s\n", usage);
            return NMO_CLI_EXIT_ARG_ERROR;
        }
    } else {
        if ((expect_file_operand && r.pos_count != 2) ||
            (!expect_file_operand && r.pos_count != 1)) {
            fprintf(stderr, "Usage: %s\n", usage);
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        id_str = r.pos_args[0];
    }

    uint32_t object_id = 0;
    if (!dump_all) {
        if (!id_str || !nmo_tool_parse_u32(id_str, &object_id)) {
            fprintf(stderr, "Error: Invalid object ID '%s'\n", id_str ? id_str : "(null)");
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        args->object_id = object_id;
    }

    nmo_guid_t filter_guid = NMO_GUID_NULL;
    bool has_filter = false;
    if (type_guid_str) {
        filter_guid = nmo_guid_parse(type_guid_str);
        if (nmo_guid_is_null(filter_guid)) {
            fprintf(stderr, "Error: Invalid GUID '%s'\n", type_guid_str);
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        has_filter = true;
    }
    args->filter_guid = filter_guid;
    args->has_filter = has_filter;
    return NMO_CLI_EXIT_SUCCESS;
}

typedef struct parameter_dump_visit {
    const nmo_cmd_ctx_t *c;
    nmo_object_repository_t *repo;
    bool has_filter;
    nmo_guid_t filter_guid;
    nmo_core_record_list_t list;
} parameter_dump_visit_t;

static int parameter_dump_visitor(size_t index, nmo_object_t *obj,
                                  const nmo_cmd_ctx_t *c, void *user)
{
    (void)index;
    (void)c;
    parameter_dump_visit_t *st = (parameter_dump_visit_t *)user;
    if (st->has_filter) {
        nmo_class_id_t class_id = nmo_object_get_class_id(obj);
        const void *ptr = nmo_object_get_state(obj);
        nmo_guid_t obj_type_guid = NMO_GUID_NULL;
        if (class_id == NMO_CID_PARAMETERIN) {
            const nmo_parameterin_state_t *pin = (const nmo_parameterin_state_t *)ptr;
            if (pin) obj_type_guid = pin->type_guid;
        } else if (ptr) {
            obj_type_guid = ((const nmo_parameter_state_t *)ptr)->type_guid;
        }
        if (!nmo_guid_equals(obj_type_guid, st->filter_guid)) {
            return 0;
        }
    }
    nmo_cli_record_t *item = nmo_cli_record_new();
    bool ok = item != NULL && parameter_dump_build_record(st->c, st->repo, obj, item);
    nmo_core_record_list_push(&st->list, item, ok);
    return st->list.out_of_memory ? 1 : 0;
}

static int parameter_dump_run(nmo_cmd_ctx_t *c, const parameter_dump_args_t *args)
{
    nmo_object_repository_t *repo = nmo_tool_owner_repository(c->document);
    parameter_dump_visit_t st = {
        .c = c,
        .repo = repo,
        .has_filter = args->has_filter,
        .filter_guid = args->filter_guid,
    };

    if (args->dump_all) {
        nmo_object_query_t query = {
            .predicate = parameter_query_predicate,
            .predicate_user_data = (void *)c->registry,
        };
        int rc = nmo_core_object_query_run(c, &query, parameter_dump_visitor, &st, NULL);
        if (rc != NMO_CLI_EXIT_SUCCESS || st.list.out_of_memory) {
            nmo_core_record_list_free(&st.list);
            fprintf(stderr, "Error: Failed to collect parameters\n");
            return NMO_CLI_EXIT_INTERNAL_ERROR;
        }
    } else {
        nmo_object_t *single = repo
            ? nmo_object_repository_find_by_id(repo, args->object_id) : NULL;
        if (!single) {
            fprintf(stderr, "Error: Object #%u not found\n", args->object_id);
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        nmo_class_id_t cid = nmo_object_get_class_id(single);
        if (!is_parameter_class(c->registry, cid)) {
            fprintf(stderr, "Error: Object #%u is not a parameter (class %u)\n",
                    args->object_id, cid);
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        parameter_dump_visitor(0, single, c, &st);
        if (st.list.out_of_memory) {
            nmo_core_record_list_free(&st.list);
            return NMO_CLI_EXIT_INTERNAL_ERROR;
        }
        if (st.list.count == 0) {
            fprintf(stderr, "Error: Parameter #%u type does not match filter\n", args->object_id);
            return NMO_CLI_EXIT_ARG_ERROR;
        }
    }

    nmo_cli_record_t *rec = nmo_cli_record_new();
    bool ok = rec != NULL && nmo_cli_record_uint(rec, "count", NULL, (uint64_t)st.list.count);
    nmo_cli_record_array_t *params = ok ? nmo_cli_record_array(rec, "parameters", NULL) : NULL;
    ok = params != NULL;
    if (ok) {
        nmo_cli_record_array_omit_heading(params);
        nmo_cli_record_array_inline_items(params);
    }
    for (size_t i = 0; i < st.list.count; ++i) {
        ok = nmo_cli_record_array_add(ok ? params : NULL, st.list.items[i]);
    }
    free(st.list.items);
    return nmo_cmd_ctx_emit_checked_record(c, rec, ok, "parameter.dump", 0, c->colorize);
}

int nmo_cmd_parameter_dump(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    const char *usage =
        "nmo parameter dump [--all] [--type <guid>] <id> <file>\n"
        "       nmo parameter dump --all [--type <guid>] <file>";
    parameter_dump_args_t args;
    nmo_cmd_ctx_t c;
    nmo_cmd_ctx_begin_readonly(&c, global);
    int rc = parameter_dump_parse(&c, argc, argv, true, &args, usage);
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        rc = nmo_cmd_ctx_open(&c);
    }
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        rc = parameter_dump_run(&c, &args);
    }
    return nmo_cmd_ctx_done(&c, rc);
}

static int nmo_cmd_parameter_dump_in_session(nmo_cmd_ctx_t *ctx, int argc, char **argv) {
    const char *usage =
        "parameter dump [--all] [--type <guid>] [<id>]\n"
        "       parameter dump --all [--type <guid>]";
    parameter_dump_args_t args;
    int rc = parameter_dump_parse(ctx, argc, argv, false, &args, usage);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }

    return parameter_dump_run(ctx, &args);
}

static nmo_object_t *find_param_by_owner_name(
    nmo_object_repository_t *repo,
    nmo_object_t *owner_obj,
    const char *param_name)
{
    if (!repo || !owner_obj || !param_name) return NULL;
    const nmo_behavior_state_t *bstate =
        (const nmo_behavior_state_t *)nmo_object_get_state(owner_obj);
    if (!bstate) return NULL;

    const nmo_array_t *arrays[] = {
        &bstate->in_parameters, &bstate->out_parameters, &bstate->local_parameters,
    };
    for (int a = 0; a < 3; a++) {
        const nmo_array_t *arr = arrays[a];
        if (!arr->data || arr->count == 0) continue;
        for (size_t i = 0; i < arr->count; i++) {
            nmo_object_t *pobj = nmo_object_repository_find_by_id(
                repo, nmo_behavior_ref_array_get_id(arr, i));
            if (!pobj) continue;
            const char *pname = nmo_object_get_name(pobj);
            if (pname && strcmp(pname, param_name) == 0) {
                return nmo_object_get_class_id(pobj) == NMO_CID_PARAMETERIN ? NULL : pobj;
            }
        }
    }
    return NULL;
}

/**
 * @brief Find a parameter by owner behavior + flat index.
 *
 * Index counts across out_parameters then local_parameters (skips
 * in_parameters since they have no buffer data).
 */
static nmo_object_t *find_param_by_owner_index(
    nmo_object_repository_t *repo,
    const nmo_type_registry_t *registry,
    nmo_object_t *owner_obj,
    uint32_t flat_index)
{
    const void *owner_state = nmo_object_get_state(owner_obj);
    if (!owner_state) return NULL;

    const nmo_behavior_state_t *bstate = (const nmo_behavior_state_t *)owner_state;

    const nmo_array_t *arrays[] = {
        &bstate->out_parameters,
        &bstate->local_parameters,
    };

    uint32_t running = 0;
    for (int a = 0; a < 2; a++) {
        const nmo_array_t *arr = arrays[a];
        if (!arr->data || arr->count == 0) continue;
        for (size_t i = 0; i < arr->count; i++) {
            nmo_object_id_t id = nmo_behavior_ref_array_get_id(arr, i);
            nmo_object_t *pobj = nmo_object_repository_find_by_id(repo, id);
            if (!pobj) continue;
            nmo_class_id_t pcid = nmo_object_get_class_id(pobj);
            if (!is_parameter_class(registry, pcid)) continue;
            if (pcid == NMO_CID_PARAMETERIN) continue;

            if (running == flat_index) {
                return pobj;
            }
            running++;
        }
    }
    return NULL;
}

typedef struct parameter_set_args {
    bool has_direct_id;
    uint32_t direct_id;
    const char *id_str;
    const char *owner_str;
    const char *name_str;
    const char *value_str;
    uint32_t param_index;
    bool has_index;
    bool hex_mode;
    nmo_object_id_t param_id;
    const char *param_name;
    const char *type_name;
    const char *mode_name;
    char *old_value_str;
    char *new_value_str;
    nmo_edit_plan_t *edit_plan;
    nmo_edit_report_t edit_report;
    bool edit_report_ready;
} parameter_set_args_t;

static void parameter_set_args_cleanup(parameter_set_args_t *args)
{
    if (args == NULL) {
        return;
    }
    free(args->old_value_str);
    free(args->new_value_str);
    args->old_value_str = NULL;
    args->new_value_str = NULL;
    nmo_edit_plan_destroy(args->edit_plan);
    args->edit_plan = NULL;
    if (args->edit_report_ready) {
        nmo_edit_report_dispose(&args->edit_report);
        args->edit_report_ready = false;
    }
}

static int parameter_set_exit_code(nmo_status_t status)
{
    switch (status) {
    case NMO_ERR_INVALID_ARGUMENT:
    case NMO_ERR_NOT_FOUND:
    case NMO_ERR_OUT_OF_BOUNDS:
        return NMO_CLI_EXIT_ARG_ERROR;
    default:
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }
}

static int parameter_set_execute_plan(
    nmo_cmd_ctx_t *c,
    parameter_set_args_t *args,
    bool dry_run)
{
    nmo_status_t rc = nmo_edit_report_init(&args->edit_report);
    if (rc != NMO_OK) {
        fprintf(stderr, "Error: Failed to initialize parameter set report: %s\n",
                nmo_error_string(rc));
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }
    args->edit_report_ready = true;

    nmo_edit_executor_options_t options = nmo_edit_executor_options_default();
    options.dry_run = dry_run;
    rc = nmo_edit_executor_execute(
        c->document, args->edit_plan, &options, &args->edit_report);
    if (rc != NMO_OK) {
        fprintf(stderr, "Error: Failed to set parameter value: %s\n",
                nmo_error_string(rc));
        return parameter_set_exit_code(rc);
    }
    return NMO_CLI_EXIT_SUCCESS;
}

static int parameter_set_mutate(
    nmo_cmd_ctx_t *c,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    (void)output_path;
    parameter_set_args_t *args = (parameter_set_args_t *)user_data;
    if (c == NULL || args == NULL || args->value_str == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    if (!c->registry) {
        fprintf(stderr, "Error: Type registry unavailable\n");
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_object_repository_t *repo = nmo_tool_owner_repository(c->document);
    nmo_object_t *param_obj = NULL;

    if (args->owner_str != NULL) {
        uint32_t owner_id;
        if (!nmo_tool_parse_u32(args->owner_str, &owner_id)) {
            fprintf(stderr, "Error: Invalid owner ID '%s'\n", args->owner_str);
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        nmo_object_t *owner_obj = repo ? nmo_object_repository_find_by_id(repo, owner_id) : NULL;
        if (!owner_obj) {
            fprintf(stderr, "Error: Owner object #%u not found\n", owner_id);
            return NMO_CLI_EXIT_NOT_FOUND;
        }
        nmo_class_id_t owner_cid = nmo_object_get_class_id(owner_obj);
        if (!is_behavior_class(c->registry, owner_cid) && owner_cid != NMO_CID_BEHAVIOR) {
            fprintf(stderr, "Error: Owner object #%u is not a CKBehavior (class %u)\n",
                    owner_id, owner_cid);
            return NMO_CLI_EXIT_ARG_ERROR;
        }

        if (args->name_str) {
            param_obj = find_param_by_owner_name(repo, owner_obj, args->name_str);
            if (!param_obj) {
                fprintf(stderr, "Error: No parameter named '%s' in owner #%u\n",
                        args->name_str, owner_id);
                return NMO_CLI_EXIT_NOT_FOUND;
            }
        } else if (args->has_index) {
            param_obj = find_param_by_owner_index(
                repo, c->registry, owner_obj, args->param_index);
            if (!param_obj) {
                fprintf(stderr, "Error: Parameter index %u out of range in owner #%u\n",
                        args->param_index, owner_id);
                return NMO_CLI_EXIT_NOT_FOUND;
            }
        } else {
            fprintf(stderr, "Error: --owner requires --name or --index\n");
            return NMO_CLI_EXIT_ARG_ERROR;
        }
    } else {
        uint32_t param_id = args->direct_id;
        if (!args->has_direct_id && !nmo_tool_parse_u32(args->id_str, &param_id)) {
            fprintf(stderr, "Error: Invalid parameter ID '%s'\n", args->id_str);
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        param_obj = repo ? nmo_object_repository_find_by_id(repo, param_id) : NULL;
        if (!param_obj) {
            fprintf(stderr, "Error: Object #%u not found\n", param_id);
            return NMO_CLI_EXIT_NOT_FOUND;
        }
        nmo_class_id_t cid = nmo_object_get_class_id(param_obj);
        if (!is_parameter_class(c->registry, cid)) {
            fprintf(stderr, "Error: Object #%u is not a parameter (class %u)\n",
                    param_id, cid);
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        if (cid == NMO_CID_PARAMETERIN) {
            fprintf(stderr, "Error: ParameterIn objects have no buffer data to set\n");
            return NMO_CLI_EXIT_ARG_ERROR;
        }
    }

    nmo_parameter_state_t *pstate = nmo_parameter_get_mutable_state(param_obj);
    if (!pstate) {
        fprintf(stderr, "Error: Cannot access parameter state\n");
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    args->param_id = nmo_object_get_id(param_obj);
    args->old_value_str = nmo_core_param_value_dup(pstate, c->registry, c->document);
    args->param_name = nmo_object_get_name(param_obj);
    args->type_name = nmo_behavior_param_type_name(pstate, (nmo_type_registry_t *)c->registry);
    args->mode_name = nmo_behavior_param_mode_to_string(pstate->mode);

    nmo_status_t plan_rc = nmo_edit_plan_create(&args->edit_plan);
    if (plan_rc != NMO_OK) {
        fprintf(stderr, "Error: Failed to create parameter edit plan: %s\n",
                nmo_error_string(plan_rc));
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    if (args->hex_mode) {
        if (pstate->mode != CKPARAM_MODE_BUFFER) {
            fprintf(stderr, "Error: --hex only supported for MODE_BUFFER parameters\n");
            return NMO_CLI_EXIT_ARG_ERROR;
        }

        size_t max_len = strlen(args->value_str) / 2 + 1;
        uint8_t *hex_buf = (uint8_t *)malloc(max_len);
        if (!hex_buf) {
            fprintf(stderr, "Error: Out of memory\n");
            return NMO_CLI_EXIT_INTERNAL_ERROR;
        }

        size_t hex_len = 0;
        nmo_status_t parse_rc =
            nmo_parse_hex_bytes(args->value_str, hex_buf, max_len, &hex_len);
        if (parse_rc != NMO_OK) {
            fprintf(stderr, "Error: Invalid hex string '%s'\n", args->value_str);
            free(hex_buf);
            return NMO_CLI_EXIT_ARG_ERROR;
        }

        plan_rc = nmo_edit_plan_add_set_parameter_bytes(
            args->edit_plan, args->param_id, NULL, hex_buf, hex_len, NULL);
        free(hex_buf);
        if (plan_rc != NMO_OK) {
            fprintf(stderr, "Error: Failed to add raw parameter write op: %s\n",
                    nmo_error_string(plan_rc));
            return parameter_set_exit_code(plan_rc);
        }
    } else if (pstate->mode == CKPARAM_MODE_BUFFER) {
        const nmo_type_descriptor_t *type_desc =
            nmo_type_registry_find_by_guid(c->registry, pstate->type_guid);
        if (!type_desc) {
            fprintf(stderr, "Error: Unknown parameter type\n");
            return NMO_CLI_EXIT_INTERNAL_ERROR;
        }

        if (!pstate->buffer_data.data || pstate->buffer_data.count == 0) {
            fprintf(stderr, "Error: Parameter has no buffer data\n");
            return NMO_CLI_EXIT_INTERNAL_ERROR;
        }

        (void)type_desc;
        plan_rc = nmo_edit_plan_add_set_parameter_value(
            args->edit_plan, args->param_id, NULL, args->value_str, NULL);
        if (plan_rc != NMO_OK) {
            fprintf(stderr, "Error: Failed to add parameter value write op: %s\n",
                    nmo_error_string(plan_rc));
            return parameter_set_exit_code(plan_rc);
        }
    } else if (pstate->mode == CKPARAM_MODE_OBJECT) {
        uint32_t ref_id = 0;
        if (args->value_str[0] == '#') {
            if (!nmo_tool_parse_u32(args->value_str + 1, &ref_id)) {
                fprintf(stderr, "Error: Invalid object ID '%s'\n", args->value_str);
                return NMO_CLI_EXIT_ARG_ERROR;
            }
        } else {
            nmo_object_t *ref_obj = nmo_object_repository_find_by_name(repo, args->value_str);
            if (!ref_obj) {
                if (nmo_tool_parse_u32(args->value_str, &ref_id)) {
                    /* parsed below */
                } else {
                    fprintf(stderr, "Error: Object '%s' not found\n", args->value_str);
                    return NMO_CLI_EXIT_NOT_FOUND;
                }
            } else {
                ref_id = nmo_object_get_id(ref_obj);
            }
        }
        char *ref_text = nmo_tool_strdup_fmt("%u", ref_id);
        if (!ref_text) {
            fprintf(stderr, "Error: Out of memory\n");
            return NMO_CLI_EXIT_INTERNAL_ERROR;
        }
        plan_rc = nmo_edit_plan_add_set_parameter_value(
            args->edit_plan, args->param_id, NULL, ref_text, NULL);
        free(ref_text);
        if (plan_rc != NMO_OK) {
            fprintf(stderr, "Error: Failed to add object reference write op: %s\n",
                    nmo_error_string(plan_rc));
            return parameter_set_exit_code(plan_rc);
        }
    } else {
        fprintf(stderr, "Error: Unsupported parameter mode '%s'\n", args->mode_name);
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    int exec_rc = parameter_set_execute_plan(c, args, dry_run);
    if (exec_rc != NMO_CLI_EXIT_SUCCESS) {
        return exec_rc;
    }

    if (dry_run) {
        args->new_value_str = nmo_tool_strdup(args->value_str);
    } else {
        args->new_value_str = nmo_core_param_value_dup(pstate, c->registry, c->document);
    }
    if (!args->new_value_str) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    return NMO_CLI_EXIT_SUCCESS;
}

typedef struct parameter_set_report_json_ctx {
    const nmo_edit_report_t *report;
    bool dry_run;
} parameter_set_report_json_ctx_t;

static bool parameter_set_edit_report_json(yyjson_mut_doc *doc,
                                           yyjson_mut_val *obj,
                                           const void *data)
{
    const parameter_set_report_json_ctx_t *ctx =
        (const parameter_set_report_json_ctx_t *)data;
    nmo_cli_edit_report_add_schema_v2_json(doc, obj, ctx->report, ctx->dry_run);
    return true;
}

static int parameter_set_report(
    nmo_cmd_ctx_t *c,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    parameter_set_args_t *args = (parameter_set_args_t *)user_data;
    if (c == NULL || args == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    if (c->is_json && args->edit_report_ready && !dry_run && output_path != NULL) {
        (void)nmo_edit_report_set_output_path(&args->edit_report, output_path);
    }
    parameter_set_report_json_ctx_t report_ctx = {
        .report = args->edit_report_ready ? &args->edit_report : NULL,
        .dry_run = dry_run,
    };
    bool named = args->param_name && args->param_name[0];

    nmo_cli_record_t *rec = nmo_cli_record_new();
    bool ok = rec != NULL &&
              nmo_cli_record_json(rec, parameter_set_edit_report_json, &report_ctx) &&
              nmo_cli_record_uint(rec, "id", NULL, args->param_id) &&
              nmo_cli_record_raw_fmt(rec, "Parameter #%u%s%s%s\n", args->param_id,
                                     named ? " (" : "", named ? args->param_name : "",
                                     named ? ")" : "");
    if (named) {
        ok = ok && nmo_cli_record_str(rec, "name", NULL, args->param_name);
    }
    if (args->type_name) {
        ok = ok && nmo_cli_record_str(rec, "type", NULL, args->type_name) &&
             nmo_cli_record_raw_fmt(rec, "  Type:  %s\n", args->type_name);
    }
    ok = ok && nmo_cli_record_str(rec, "mode", NULL, args->mode_name);
    if (args->old_value_str) {
        ok = ok && nmo_cli_record_str(rec, "old_value", NULL, args->old_value_str);
    }
    if (args->new_value_str) {
        ok = ok && nmo_cli_record_str(rec, "new_value", NULL, args->new_value_str);
    }
    ok = ok && nmo_cli_record_raw_fmt(rec, "  Old:   %s\n",
                                      args->old_value_str ? args->old_value_str : "(none)") &&
         nmo_cli_record_raw_fmt(rec, "  New:   %s\n",
                                args->new_value_str ? args->new_value_str : "(none)");

    return nmo_cli_write_emit_record(
        c, rec, ok, dry_run, "  (dry run - not saved)\n", output_path,
        "parameter.set", c->colorize);
}

static const nmo_opt_def_t s_parameter_set_opts[] = {
    NMO_OPT_DEF_WRITE_OUTPUT,
    {"--owner",   "-b", NMO_OPT_STRING, "Owner behavior/object ID"},
    {"--name",    "-n", NMO_OPT_STRING, "Parameter name within owner"},
    {"--index",   "-i", NMO_OPT_UINT,   "Parameter index within owner"},
    {"--hex",     NULL, NMO_OPT_FLAG,   "Value is raw hex bytes"},
    {"--dry-run", NULL, NMO_OPT_FLAG,   "Show old/new without saving"},
    {"--id",      NULL, NMO_OPT_UINT,   "Parameter object ID"},
};
enum { PSET_OPT_OUTPUT, PSET_OPT_OWNER, PSET_OPT_NAME, PSET_OPT_INDEX,
       PSET_OPT_HEX, PSET_OPT_DRYRUN, PSET_OPT_ID, PSET_OPT_COUNT };

static int parameter_set_parse(int argc, char **argv,
                               nmo_cli_global_opts_t *local_global,
                               bool expect_file,
                               parameter_set_args_t *out_args,
                               const char **out_output_path,
                               const char **out_file_path,
                               bool *out_dry_run)
{
    nmo_opt_val_t vals[PSET_OPT_COUNT];
    const char *pos[16];
    nmo_opt_result_t r = NMO_OPT_RESULT(vals, pos);
    int parse_rc = expect_file
        ? nmo_cli_parse_args(argc, argv, s_parameter_set_opts, PSET_OPT_COUNT, &r, local_global)
        : (nmo_opt_parse(argc, argv, s_parameter_set_opts, PSET_OPT_COUNT, &r) < 0
               ? NMO_CLI_EXIT_ARG_ERROR : NMO_CLI_EXIT_SUCCESS);
    if (parse_rc != NMO_CLI_EXIT_SUCCESS) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    if (!expect_file &&
        nmo_cli_reject_in_session_output_option(vals[PSET_OPT_OUTPUT].present) !=
            NMO_CLI_EXIT_SUCCESS) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    bool dry_run = nmo_opt_flag(&vals[PSET_OPT_DRYRUN]);
    *out_dry_run = dry_run;
    if (out_output_path) *out_output_path = nmo_opt_str(&vals[PSET_OPT_OUTPUT]);
    const char *owner_str = nmo_opt_str(&vals[PSET_OPT_OWNER]);
    bool has_direct_id = vals[PSET_OPT_ID].present;

    const char *id_str = NULL;
    const char *value_str = NULL;
    if (owner_str != NULL) {
        if ((expect_file && r.pos_count < 2) || (!expect_file && r.pos_count != 1)) {
            fprintf(stderr, "Usage: %s\n",
                    expect_file
                        ? "nmo parameter set --owner <beh-id> [--name <name> | "
                          "--index <n>] <value> <file> -o <output>"
                        : "parameter set --owner <object-id> [--name <name> | "
                          "--index <n>] <value>");
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        value_str = r.pos_args[0];
    } else {
        size_t need = (has_direct_id ? 1u : 2u) + (expect_file ? 1u : 0u);
        if ((expect_file && r.pos_count < need) || (!expect_file && r.pos_count != need)) {
            fprintf(stderr, "Usage: %s\n",
                    expect_file
                        ? "nmo parameter set [--id <param-id> | <param-id>] "
                          "<value> <file> -o <output>"
                        : "parameter set [--id <param-id> | <param-id>] <value>");
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        if (!has_direct_id) id_str = r.pos_args[0];
        value_str = has_direct_id ? r.pos_args[0] : r.pos_args[1];
    }
    if (out_file_path) {
        *out_file_path = r.pos_args[r.pos_count - 1];
    }
    *out_args = (parameter_set_args_t){
        .has_direct_id = has_direct_id,
        .direct_id = has_direct_id ? vals[PSET_OPT_ID].val.u : 0u,
        .id_str = id_str,
        .owner_str = owner_str,
        .name_str = nmo_opt_str(&vals[PSET_OPT_NAME]),
        .value_str = value_str,
        .param_index = nmo_opt_uint_or(&vals[PSET_OPT_INDEX], 0),
        .has_index = vals[PSET_OPT_INDEX].present,
        .hex_mode = nmo_opt_flag(&vals[PSET_OPT_HEX]),
    };
    return NMO_CLI_EXIT_SUCCESS;
}

int nmo_cmd_parameter_set(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    nmo_cli_global_opts_t local_global = *global;
    parameter_set_args_t args;
    const char *output_path = NULL;
    const char *file_path = NULL;
    bool dry_run = false;
    int rc = parameter_set_parse(argc, argv, &local_global, true, &args,
                                 &output_path, &file_path, &dry_run);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }

    const nmo_cli_write_spec_t spec = {
        .command_name = "parameter.set",
        .output_required_unless_dry_run = true,
    };
    rc = nmo_cli_run_write_command(
        file_path, output_path, dry_run, &local_global, &spec,
        parameter_set_mutate, parameter_set_report, &args);
    parameter_set_args_cleanup(&args);
    return rc;
}

int nmo_cmd_parameter_set_in_session(nmo_cmd_ctx_t *ctx, int argc, char **argv,
                                     nmo_cmd_in_session_result_t *result)
{
    if (result != NULL) {
        memset(result, 0, sizeof(*result));
    }

    parameter_set_args_t args;
    bool dry_run = false;
    int rc = parameter_set_parse(argc, argv, NULL, false, &args,
                                 NULL, NULL, &dry_run);
    if (result != NULL) {
        result->dry_run = dry_run;
    }
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }

    rc = parameter_set_mutate(ctx, dry_run, NULL, &args);
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        rc = parameter_set_report(ctx, dry_run, NULL, &args);
    }
    if (result != NULL && rc == NMO_CLI_EXIT_SUCCESS && !dry_run) {
        result->changed = true;
    }
    parameter_set_args_cleanup(&args);
    return rc;
}

int nmo_cmd_parameter_in_session(nmo_cmd_ctx_t *ctx, int argc, char **argv)
{
    if (!ctx || argc < 1 || !argv || !argv[0]) {
        fprintf(stderr, "Usage: parameter list|show|dump ...\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    if (strcmp(argv[0], "show") == 0 || strcmp(argv[0], "s") == 0) {
        return nmo_cmd_parameter_show_in_session(ctx, argc, argv);
    }
    if (strcmp(argv[0], "dump") == 0 || strcmp(argv[0], "d") == 0) {
        return nmo_cmd_parameter_dump_in_session(ctx, argc, argv);
    }
    if (strcmp(argv[0], "list") == 0 || strcmp(argv[0], "ls") == 0) {
        nmo_cli_record_t *rec = NULL;
        int rc = parameter_list_build_cb(ctx, NULL, &rec);
        if (rc == NMO_CLI_EXIT_SUCCESS) {
            rc = nmo_cmd_ctx_emit_record(ctx, rec, "parameter.list", 0, ctx->colorize);
        }
        return rc;
    }

    fprintf(stderr, "Unsupported parameter read action in session: %s\n", argv[0]);
    return NMO_CLI_EXIT_ARG_ERROR;
}
