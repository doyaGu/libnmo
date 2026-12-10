/**
 * @file nmo_cmd_patch.c
 * @brief Strict patch apply/diff commands.
 */

#include "nmo_cmd_patch.h"

#include "../nmo_cmd_ctx.h"
#include "../nmo_cli_json.h"
#include "../nmo_cli_record.h"
#include "../nmo_edit_report_json.h"
#include "../nmo_cli_write.h"
#include "../nmo_opt.h"
#include "../nmo_patch_anchor.h"
#include "../nmo_tool_session.h"

#include "edit/nmo_edit_plan.h"
#include "edit/nmo_edit_plan_json.h"
#include "behavior/nmo_script_model.h"
#include "extension/nmo_behavior_registry.h"
#include "type/nmo_type_system.h"
#include "type/nmo_reflection.h"
#include "core/nmo_error.h"
#include "project/nmo_asset_plan.h"
#include "project/nmo_project_executor.h"
#include "project/nmo_project_manifest_json.h"
#include "document/nmo_save_options.h"
#include "object/nmo_context.h"
#include "object/nmo_mesh_optimize.h"
#include "yyjson.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct patch_plan {
    nmo_edit_plan_manifest_t manifest;
    const char *input;
    const char *output;
    nmo_edit_plan_t *edit_plan;
} patch_plan_t;

typedef struct patch_apply_args {
    bool dry_run;
    const char *patch_path;
    const char *project_path;
    const char *output_path;
    const char *compress_str;
    bool fast_save;
    bool optimize;
    const char *keep_unique_groups;
    const char *collider_groups;
    bool has_normal_tol;
    float normal_tol;
} patch_apply_args_t;

static void patch_add_normalized_manifest_json(yyjson_mut_doc *doc,
                                               yyjson_mut_val *data,
                                               const patch_plan_t *plan) {
    if (!doc || !data || !plan || !plan->edit_plan) {
        return;
    }

    char *json = NULL;
    if (nmo_edit_plan_manifest_json_write(
            plan->edit_plan, plan->input, plan->output, &json) != NMO_OK ||
        json == NULL) {
        return;
    }

    /* embedded as written: names that are not UTF-8 stay {"text", "raw_hex"} objects */
    yyjson_doc *manifest_doc =
        yyjson_read(json, strlen(json), YYJSON_READ_ALLOW_INVALID_UNICODE);
    nmo_edit_plan_manifest_json_free(json);
    if (manifest_doc == NULL) {
        return;
    }

    yyjson_val *manifest_root = yyjson_doc_get_root(manifest_doc);
    yyjson_mut_val *manifest = yyjson_val_mut_copy(doc, manifest_root);
    yyjson_doc_free(manifest_doc);
    if (manifest != NULL) {
        yyjson_mut_obj_add_val(doc, data, "manifest", manifest);
    }
}

static void patch_add_edit_report_json(
    yyjson_mut_doc *doc,
    yyjson_mut_val *data,
    const patch_plan_t *plan,
    nmo_edit_report_t *report,
    bool dry_run) {
    if (plan != NULL && plan->output != NULL && report != NULL &&
        report->output_path == NULL) {
        (void)nmo_edit_report_set_output_path(report, plan->output);
    }
    nmo_cli_edit_report_add_schema_v2_json(doc, data, report, dry_run);
    if (plan != NULL) {
        nmo_cli_json_add_str_safe(doc, data, "input", plan->input);
        nmo_cli_json_add_str_safe(doc, data, "output", plan->output);
        patch_add_normalized_manifest_json(doc, data, plan);
    }
}

typedef struct patch_edit_report_splice {
    const patch_plan_t *plan;
    nmo_edit_report_t *report;
    bool dry_run;
} patch_edit_report_splice_t;

static bool patch_edit_report_json(yyjson_mut_doc *doc,
                                   yyjson_mut_val *obj,
                                   const void *data) {
    const patch_edit_report_splice_t *splice =
        (const patch_edit_report_splice_t *)data;
    patch_add_edit_report_json(doc, obj, splice->plan, splice->report,
                               splice->dry_run);
    return true;
}

/*
 * The edit report record: the schema v2 report in JSON; the caller adds the
 * text lines. `splice` must outlive the record.
 */
static nmo_cli_record_t *patch_edit_report_record_new(
    patch_edit_report_splice_t *splice,
    const patch_plan_t *plan,
    nmo_edit_report_t *report,
    bool dry_run) {
    splice->plan = plan;
    splice->report = report;
    splice->dry_run = dry_run;
    nmo_cli_record_t *rec = nmo_cli_record_new();
    if (rec && !nmo_cli_record_json(rec, patch_edit_report_json, splice)) {
        nmo_cli_record_free(rec);
        return NULL;
    }
    return rec;
}

static void patch_plan_free(patch_plan_t *plan) {
    if (!plan) {
        return;
    }
    nmo_edit_plan_manifest_dispose(&plan->manifest);
    memset(plan, 0, sizeof(*plan));
}

static int patch_print_status_error(nmo_status_t st, int exit_code) {
    const char *message = nmo_last_error_message();
    fprintf(stderr, "Error: %s\n",
            message != NULL && message[0] != '\0'
                ? message
                : nmo_error_string(st));
    return exit_code;
}

static int patch_parse_plan(const char *path, patch_plan_t *out_plan) {
    if (!path || !out_plan) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    memset(out_plan, 0, sizeof(*out_plan));

    nmo_status_t read_status =
        nmo_edit_plan_manifest_json_read_file(path, &out_plan->manifest);
    if (read_status != NMO_OK) {
        int rc = read_status == NMO_ERR_NOMEM
            ? NMO_CLI_EXIT_INTERNAL_ERROR
            : NMO_CLI_EXIT_ARG_ERROR;
        patch_plan_free(out_plan);
        return patch_print_status_error(read_status, rc);
    }

    out_plan->input = out_plan->manifest.input_path;
    out_plan->output = out_plan->manifest.output_path;
    out_plan->edit_plan = out_plan->manifest.plan;
    if (out_plan->input == NULL || out_plan->output == NULL ||
        out_plan->edit_plan == NULL) {
        fprintf(stderr, "Error: Edit plan manifest requires input and output\n");
        patch_plan_free(out_plan);
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    return NMO_CLI_EXIT_SUCCESS;
}


/* ---- patch diff text: each operation in words, objects by name ---- */

typedef struct patch_describe {
    nmo_cli_record_t *rec;
    const nmo_script_model_t *model; /* the input file before the patch */
    const nmo_edit_plan_t *plan;
    const nmo_type_registry_t *types;
    const nmo_behavior_registry_t *blocks;
    const nmo_edit_report_t *report; /* the dry run: what each step made */
} patch_describe_t;

static const char *patch_or(const char *text, const char *fallback)
{
    return text != NULL && text[0] != '\0' ? text : fallback;
}

/* "Name#id" as nmo script view writes it. */
static bool patch_describe_object(patch_describe_t *d, nmo_object_id_t id)
{
    if (id == 0u) {
        return nmo_cli_record_raw(d->rec, "(none)");
    }
    size_t length = nmo_script_model_label(d->model, id, NULL, 0u);
    char *label = malloc(length + 1u);
    if (label == NULL) {
        return false;
    }
    nmo_script_model_label(d->model, id, label, length + 1u);
    bool ok = nmo_cli_record_raw(d->rec, label);
    free(label);
    return ok;
}

static const char *patch_step_name(const patch_describe_t *d, size_t index);

/* An object an earlier step made (a later pass names those by id): "Name[step].Port" */
static bool patch_describe_made(patch_describe_t *d, nmo_object_id_t id, bool *out_done)
{
    *out_done = false;
    for (size_t i = 0; d->report != NULL && i < d->report->operation_count; i++) {
        const nmo_edit_operation_result_t *op = &d->report->operations[i];
        for (size_t h = 0; h < op->handle_count; h++) {
            if (op->handles[h].id != id || op->handles[h].name == NULL) {
                continue;
            }
            *out_done = true;
            const char *port = strchr(op->handles[h].name, ':');
            return nmo_cli_record_raw_fmt(d->rec, "%s[%zu]", patch_step_name(d, i), i + 1u) &&
                   (port == NULL || nmo_cli_record_raw_fmt(d->rec, ".%s", port + 1));
        }
    }
    return true;
}

/* An object of the input file: IOs and parameters as Owner#id.Name. */
static bool patch_describe_id(patch_describe_t *d, nmo_object_id_t id)
{
    const nmo_script_io_t *io = nmo_script_model_find_io(d->model, id);
    const nmo_script_param_t *param = io ? NULL : nmo_script_model_find_param(d->model, id);
    if (id != 0u && io == NULL && param == NULL &&
        nmo_script_model_find_node(d->model, id) == NULL &&
        nmo_script_model_find_operation(d->model, id) == NULL) {
        bool done = false;
        bool ok = patch_describe_made(d, id, &done);
        if (done || !ok) {
            return ok;
        }
    }
    if (io != NULL) {
        return patch_describe_object(d, io->node_id) &&
               nmo_cli_record_raw_fmt(d->rec, ".%s", patch_or(io->name, "(unnamed)"));
    }
    if (param != NULL && param->owner_id != 0u) {
        return patch_describe_object(d, param->owner_id) &&
               nmo_cli_record_raw_fmt(d->rec, ".%s", patch_or(param->name, "(unnamed)"));
    }
    return patch_describe_object(d, id);
}

/* What step `index` (0-based) of the patch makes, as "Name[step]". */
static const char *patch_step_name(const patch_describe_t *d, size_t index)
{
    const nmo_edit_op_t *op = nmo_edit_plan_get(d->plan, index);
    if (op == NULL) {
        return "?";
    }
    switch (op->kind) {
    case NMO_EDIT_OP_ADD_NODE:
        return patch_or(op->data.add_node.name,
                        patch_or(nmo_behavior_registry_get_name(d->blocks, op->data.add_node.bb_guid),
                                 "node"));
    case NMO_EDIT_OP_ADD_GRAPH:
        return patch_or(op->data.add_node.name, "graph");
    case NMO_EDIT_OP_ADD_PARAMETER:
        return patch_or(op->data.add_parameter.name, "parameter");
    case NMO_EDIT_OP_ADD_IO:
        return patch_or(op->data.add_io.name, "io");
    case NMO_EDIT_OP_ADD_OPERATION:
        return patch_or(nmo_type_registry_guid_to_name(d->types, op->data.add_operation.operation_guid),
                        "operation");
    case NMO_EDIT_OP_ADD_BEHAVIOR_LINK:
        return "link";
    default:
        return nmo_edit_op_kind_name(op->kind);
    }
}

/* An object the patch makes: "Name[step].Port", the port without its handle kind. */
static bool patch_describe_step(patch_describe_t *d, const nmo_edit_handle_ref_t *ref)
{
    if (!nmo_cli_record_raw_fmt(d->rec, "%s[%zu]", patch_step_name(d, ref->operation_index),
                                ref->operation_index + 1u)) {
        return false;
    }
    const char *handle = ref->handle_name != NULL ? ref->handle_name : "";
    const char *port = strchr(handle, ':');
    if (port != NULL) {
        return nmo_cli_record_raw_fmt(d->rec, ".%s", port + 1);
    }
    /* a port by position ("input_param#2"): its name from the block's prototype */
    const char *hash = strchr(handle, '#');
    const nmo_edit_op_t *made_by = nmo_edit_plan_get(d->plan, ref->operation_index);
    if (hash != NULL && made_by != NULL && made_by->kind == NMO_EDIT_OP_ADD_NODE) {
        const nmo_behavior_proto_t *proto =
            nmo_behavior_registry_find(d->blocks, made_by->data.add_node.bb_guid);
        unsigned long k = strtoul(hash + 1, NULL, 10);
        size_t prefix = (size_t)(hash - handle);
        const char *name = NULL;
        if (proto != NULL && k > 0u) {
            if (prefix == 5u && strncmp(handle, "input", 5u) == 0 && k <= proto->input_count) {
                name = proto->inputs[k - 1u];
            } else if (prefix == 6u && strncmp(handle, "output", 6u) == 0 && k <= proto->output_count) {
                name = proto->outputs[k - 1u];
            } else if (strncmp(handle, "input_param", 11u) == 0 && k <= proto->input_param_count) {
                name = proto->input_params[k - 1u].name;
            } else if (strncmp(handle, "output_param", 12u) == 0 && k <= proto->output_param_count) {
                name = proto->output_params[k - 1u].name;
            }
        }
        if (name != NULL && name[0] != '\0') {
            return nmo_cli_record_raw_fmt(d->rec, ".%s%s", name,
                                          strncmp(handle, "input_param_source", 18u) == 0
                                              ? " (its value)" : "");
        }
        return nmo_cli_record_raw_fmt(d->rec, ".%.*s %lu", (int)prefix, handle, k);
    }
    /* a step's result handle ("node", "parameter", ...) is the object itself;
       an operation's slots are "in1", "in2", "out" */
    static const char *const results[] = {"node", "io", "link", "parameter", "operation"};
    for (size_t i = 0; i < sizeof(results) / sizeof(results[0]); ++i) {
        if (strcmp(handle, results[i]) == 0) {
            return true;
        }
    }
    return handle[0] == '\0' || nmo_cli_record_raw_fmt(d->rec, ".%s", handle);
}

static bool patch_describe_ref(patch_describe_t *d, nmo_object_id_t id,
                               const nmo_edit_handle_ref_t *ref)
{
    return ref != NULL && ref->has_ref ? patch_describe_step(d, ref) : patch_describe_id(d, id);
}

static bool patch_describe_pair(patch_describe_t *d,
                                const char *prefix,
                                nmo_object_id_t id1,
                                const nmo_edit_handle_ref_t *ref1,
                                const char *mid,
                                nmo_object_id_t id2,
                                const nmo_edit_handle_ref_t *ref2)
{
    return nmo_cli_record_raw(d->rec, prefix) &&
           patch_describe_ref(d, id1, ref1) &&
           nmo_cli_record_raw(d->rec, mid) &&
           patch_describe_ref(d, id2, ref2);
}

static bool patch_describe_link_id(patch_describe_t *d, nmo_object_id_t link_id)
{
    size_t count = 0u;
    const nmo_script_link_t *links = nmo_script_model_links(d->model, &count);
    for (size_t i = 0; i < count; ++i) {
        if (links[i].id == link_id) {
            return patch_describe_id(d, links[i].source_io_id) &&
                   nmo_cli_record_raw(d->rec, " -> ") &&
                   patch_describe_id(d, links[i].target_io_id);
        }
    }
    return nmo_cli_record_raw_fmt(d->rec, "link #%u", (unsigned)link_id);
}

static bool patch_describe_op(patch_describe_t *d, size_t index,
                              const nmo_edit_operation_result_t *result)
{
    const nmo_edit_op_t *op = nmo_edit_plan_get(d->plan, index);
    nmo_cli_record_t *rec = d->rec;
    if (op == NULL || !nmo_cli_record_raw_fmt(rec, "%3zu  ", index + 1u)) {
        return false;
    }
    bool ok = true;
    switch (op->kind) {
    case NMO_EDIT_OP_SET_PARAMETER_VALUE:
        ok = nmo_cli_record_raw(rec, "set ") &&
             patch_describe_ref(d, op->primary_id, &op->data.set_value.parameter_ref) &&
             nmo_cli_record_raw_fmt(rec, " = %s", op->data.set_value.value ? op->data.set_value.value : "");
        break;
    case NMO_EDIT_OP_SET_PARAMETER_BYTES:
        ok = nmo_cli_record_raw(rec, "set ") &&
             patch_describe_ref(d, op->primary_id, &op->data.set_bytes.parameter_ref) &&
             nmo_cli_record_raw_fmt(rec, " = %zu bytes", op->data.set_bytes.byte_count);
        break;
    case NMO_EDIT_OP_ADD_NODE:
        ok = nmo_cli_record_raw_fmt(
                 rec, "add %s \"%s\" to ",
                 patch_or(nmo_behavior_registry_get_name(d->blocks, op->data.add_node.bb_guid), "block"),
                 patch_step_name(d, index)) &&
             patch_describe_ref(d, op->data.add_node.parent_behavior_id,
                                &op->data.add_node.parent_ref);
        break;
    case NMO_EDIT_OP_ADD_GRAPH:
        if (op->data.add_node.parent_behavior_id == 0u && !op->data.add_node.parent_ref.has_ref) {
            ok = nmo_cli_record_raw_fmt(rec, "add script \"%s\" of no object",
                                        patch_step_name(d, index));
            break;
        }
        ok = nmo_cli_record_raw_fmt(rec, "add graph \"%s\" to ", patch_step_name(d, index)) &&
             patch_describe_ref(d, op->data.add_node.parent_behavior_id,
                                &op->data.add_node.parent_ref);
        break;
    case NMO_EDIT_OP_REMOVE_NODE:
        ok = nmo_cli_record_raw(rec, "remove ") &&
             patch_describe_id(d, op->data.remove_node.node_id) &&
             (op->data.remove_node.parent_behavior_id == 0u
                  ? nmo_cli_record_raw(rec, ", a script of no object")
                  : nmo_cli_record_raw(rec, " from ") &&
                        patch_describe_id(d, op->data.remove_node.parent_behavior_id));
        break;
    case NMO_EDIT_OP_ADD_IO:
        ok = nmo_cli_record_raw_fmt(rec, "add %s \"%s\" to ",
                                    op->data.add_io.kind == NMO_SCRIPT_EDIT_IO_OUTPUT ? "output" : "input",
                                    patch_or(op->data.add_io.name, "")) &&
             patch_describe_ref(d, op->data.add_io.behavior_id, &op->data.add_io.behavior_ref);
        break;
    case NMO_EDIT_OP_RENAME_IO:
        ok = nmo_cli_record_raw(rec, "rename ") && patch_describe_id(d, op->data.rename_io.io_id) &&
             nmo_cli_record_raw_fmt(rec, " to \"%s\"", patch_or(op->data.rename_io.name, ""));
        break;
    case NMO_EDIT_OP_REMOVE_IO:
        ok = nmo_cli_record_raw(rec, "remove ") &&
             patch_describe_ref(d, op->data.remove_io.io_id, &op->data.remove_io.io_ref);
        break;
    case NMO_EDIT_OP_ADD_BEHAVIOR_LINK:
        ok = nmo_cli_record_raw(rec, "link ") &&
             patch_describe_ref(d, op->data.add_link.from_io_id, &op->data.add_link.from_io_ref) &&
             nmo_cli_record_raw(rec, " -> ") &&
             patch_describe_ref(d, op->data.add_link.to_io_id, &op->data.add_link.to_io_ref) &&
             (op->data.add_link.activation_delay == 0u ||
              nmo_cli_record_raw_fmt(rec, " (delay %u)", (unsigned)op->data.add_link.activation_delay)) &&
             (!op->data.add_link.parent_ref.has_ref ||
              (nmo_cli_record_raw(rec, " in ") &&
               patch_describe_step(d, &op->data.add_link.parent_ref)));
        break;
    case NMO_EDIT_OP_REWIRE_BEHAVIOR_LINK:
        ok = nmo_cli_record_raw(rec, "rewire ") && patch_describe_link_id(d, op->data.rewire_link.link_id) &&
             nmo_cli_record_raw(rec, " to ") &&
             patch_describe_ref(d, op->data.rewire_link.from_io_id, &op->data.rewire_link.from_io_ref) &&
             nmo_cli_record_raw(rec, " -> ") &&
             patch_describe_ref(d, op->data.rewire_link.to_io_id, &op->data.rewire_link.to_io_ref);
        break;
    case NMO_EDIT_OP_SET_BEHAVIOR_LINK_DELAY:
        ok = nmo_cli_record_raw(rec, "delay ") && patch_describe_link_id(d, op->data.set_link_delay.link_id) &&
             nmo_cli_record_raw_fmt(rec, " by %u", (unsigned)op->data.set_link_delay.activation_delay);
        break;
    case NMO_EDIT_OP_REMOVE_BEHAVIOR_LINK:
        ok = nmo_cli_record_raw(rec, "unlink ") && patch_describe_link_id(d, op->data.remove_link.link_id);
        break;
    case NMO_EDIT_OP_ADD_PARAMETER:
        ok = nmo_cli_record_raw_fmt(
                 rec, "add %s \"%s\" (%s) to ",
                 op->data.add_parameter.kind == NMO_SCRIPT_EDIT_PARAM_LOCAL ? "local"
                 : op->data.add_parameter.kind == NMO_SCRIPT_EDIT_PARAM_SETTING ? "setting"
                 : op->data.add_parameter.kind == NMO_SCRIPT_EDIT_PARAM_THIS ? "this local"
                 : op->data.add_parameter.kind == NMO_SCRIPT_EDIT_PARAM_OUT ? "output parameter"
                                                                            : "input parameter",
                 patch_or(op->data.add_parameter.name, ""),
                 patch_or(nmo_field_type_name(d->types, op->data.add_parameter.type_guid), "?")) &&
             patch_describe_ref(d, op->data.add_parameter.owner_behavior_id, &op->data.add_parameter.owner_ref);
        break;
    case NMO_EDIT_OP_CONNECT_PARAMETER:
        ok = nmo_cli_record_raw(rec, "connect ") &&
             patch_describe_ref(d, op->data.connect_parameter.source_parameter_id,
                                &op->data.connect_parameter.source_parameter_ref) &&
             nmo_cli_record_raw(rec, " -> ") &&
             patch_describe_ref(d, op->data.connect_parameter.target_parameter_id,
                                &op->data.connect_parameter.target_parameter_ref);
        break;
    case NMO_EDIT_OP_DISCONNECT_PARAMETER:
        ok = nmo_cli_record_raw(rec, "disconnect ") &&
             patch_describe_ref(d, op->data.disconnect_parameter.target_parameter_id,
                                &op->data.disconnect_parameter.target_parameter_ref);
        break;
    case NMO_EDIT_OP_REMOVE_PARAMETER:
        ok = nmo_cli_record_raw(rec, "remove ") &&
             patch_describe_ref(d, op->data.remove_parameter.parameter_id,
                                &op->data.remove_parameter.parameter_ref);
        break;
    case NMO_EDIT_OP_ADD_OPERATION:
        ok = nmo_cli_record_raw_fmt(rec, "add %s(", patch_step_name(d, index)) &&
             patch_describe_ref(d, op->data.add_operation.in1_parameter_id,
                                &op->data.add_operation.in1_parameter_ref) &&
             nmo_cli_record_raw(rec, ", ") &&
             patch_describe_ref(d, op->data.add_operation.in2_parameter_id,
                                &op->data.add_operation.in2_parameter_ref) &&
             nmo_cli_record_raw(rec, ") to ") &&
             patch_describe_ref(d, op->data.add_operation.parent_behavior_id,
                                &op->data.add_operation.parent_ref);
        break;
    case NMO_EDIT_OP_REWIRE_OPERATION:
        ok = nmo_cli_record_raw(rec, "rewire ") &&
             patch_describe_id(d, op->data.rewire_operation.operation_id);
        break;
    case NMO_EDIT_OP_REMOVE_OPERATION:
        ok = nmo_cli_record_raw(rec, "remove ") &&
             patch_describe_id(d, op->data.remove_operation.operation_id);
        break;
    case NMO_EDIT_OP_SET_DATA_CELL:
        ok = nmo_cli_record_raw(rec, "set ") &&
             patch_describe_id(d, op->data.data_cell.dataarray_id) &&
             nmo_cli_record_raw_fmt(rec, "[%u][%u] = %s", (unsigned)op->data.data_cell.row,
                                    (unsigned)op->data.data_cell.col,
                                    op->data.data_cell.value ? op->data.data_cell.value : "");
        break;
    case NMO_EDIT_OP_MOVE_NODE:
        ok = patch_describe_pair(
            d, "move ", op->primary_id, &op->data.copy_value.target_ref,
            " before ", op->data.copy_value.source_id, &op->data.copy_value.source_ref);
        break;
    case NMO_EDIT_OP_SET_PARAMETER_OBJECT:
        ok = patch_describe_pair(
            d, "set ", op->primary_id, &op->data.copy_value.target_ref,
            " = ", op->data.copy_value.source_id, &op->data.copy_value.source_ref);
        break;
    case NMO_EDIT_OP_SET_PARAMETER_SUBCHUNK:
        ok = nmo_cli_record_raw(rec, "set ") &&
             patch_describe_ref(d, op->primary_id, &op->data.set_bytes.parameter_ref) &&
             nmo_cli_record_raw_fmt(rec, " = a sub-chunk of %zu bytes", op->data.set_bytes.byte_count);
        break;
    case NMO_EDIT_OP_SET_ATTRIBUTES: {
        const nmo_script_edit_attributes_t *a = &op->data.set_attributes.attributes;
        ok = nmo_cli_record_raw(rec, "give ") &&
             patch_describe_ref(d, op->primary_id, &op->data.set_attributes.target_ref);
        if (a->kind == NMO_SCRIPT_EDIT_ATTRIBUTES_BEHAVIOR) {
            ok = ok && nmo_cli_record_raw_fmt(
                           rec, " flags 0x%x, priority %d, class %d, version 0x%x",
                           (unsigned)a->flags, (int)a->priority, (int)a->compatible_class_id,
                           (unsigned)a->block_version);
        } else if (a->kind == NMO_SCRIPT_EDIT_ATTRIBUTES_IO) {
            ok = ok && nmo_cli_record_raw(rec, a->active ? " active" : " inactive");
        } else {
            ok = ok && nmo_cli_record_raw(rec, a->disabled ? " disabled" : " enabled");
        }
        break;
    }
    case NMO_EDIT_OP_SET_INTERFACE:
        ok = nmo_cli_record_raw(rec, "give ") &&
             patch_describe_ref(d, op->primary_id, &op->data.set_interface.node_ref) &&
             nmo_cli_record_raw_fmt(rec, " the editor layout of its original (%zu objects)",
                                    op->data.set_interface.label_count);
        break;
    case NMO_EDIT_OP_LIST_PARAMETER:
        ok = patch_describe_pair(
            d, "list ", op->data.copy_value.source_id, &op->data.copy_value.source_ref,
            " among the parameters of ", op->primary_id, &op->data.copy_value.target_ref);
        break;
    case NMO_EDIT_OP_COPY_ATTRIBUTES:
    case NMO_EDIT_OP_COPY_INTERFACE:
        ok = patch_describe_pair(d, "give ", op->primary_id, &op->data.copy_value.target_ref,
                                 op->kind == NMO_EDIT_OP_COPY_INTERFACE
                                     ? " the editor layout of "
                                     : " the attributes of ",
                                 op->data.copy_value.source_id, &op->data.copy_value.source_ref);
        break;
    case NMO_EDIT_OP_COPY_PARAMETER_VALUE:
        ok = patch_describe_pair(
            d, "set ", op->primary_id, &op->data.copy_value.target_ref,
            " = the value of ", op->data.copy_value.source_id, &op->data.copy_value.source_ref);
        break;
    case NMO_EDIT_OP_SET_PARAMETER_TYPE:
        ok = nmo_cli_record_raw(rec, "retype ") &&
             patch_describe_ref(d, op->primary_id, &op->data.set_type.parameter_ref) &&
             nmo_cli_record_raw_fmt(
                 rec, " to %s",
                 patch_or(nmo_field_type_name(d->types, op->data.set_type.type_guid), "?"));
        break;
    case NMO_EDIT_OP_REPLACE_BB: {
        const nmo_behavior_replace_bb_desc_t *desc = &op->data.replace_bb.desc;
        ok = nmo_cli_record_raw(rec, "replace ") && patch_describe_id(d, desc->behavior_id) &&
             nmo_cli_record_raw_fmt(
                 rec, " with %s",
                 patch_or(nmo_behavior_registry_get_name(d->blocks, desc->block_guid), "a block")) &&
             (desc->name == NULL || desc->name[0] == '\0' ||
              nmo_cli_record_raw_fmt(rec, " \"%s\"", desc->name));
        break;
    }
    case NMO_EDIT_OP_FOLD: {
        const nmo_behavior_fold_desc_t *desc = &op->data.fold.desc;
        ok = nmo_cli_record_raw_fmt(rec, "fold %zu node(s) of ", desc->node_count) &&
             patch_describe_id(d, desc->parent_id) &&
             nmo_cli_record_raw_fmt(
                 rec, " into %s \"%s\"",
                 patch_or(nmo_behavior_registry_get_name(d->blocks, desc->block_guid), "a block"),
                 patch_or(desc->name, ""));
        break;
    }
    default:
        ok = nmo_cli_record_raw_fmt(rec, "%s ", nmo_edit_op_kind_name(op->kind)) &&
             patch_describe_id(d, op->primary_id);
        break;
    }
    if (ok && result != NULL && result->status != NMO_OK) {
        ok = nmo_cli_record_raw_fmt(rec, "  [%s]", nmo_error_string(result->status));
    }
    return ok && nmo_cli_record_raw(rec, "\n");
}

static int patch_apply_plan(patch_plan_t *plan,
                            const char *patch_path,
                            bool dry_run,
                            const nmo_cli_global_opts_t *global,
                            bool emit_diff) {
    nmo_cmd_ctx_t ctx;
    int rc = nmo_cli_write_init_ctx(&ctx, plan->input, global);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }

    nmo_script_model_t *model = NULL;
    nmo_edit_report_t edit_report;
    bool report_ready = false;

    /* A patch with anchors applies only to the file it was made for */
    if (patch_path != NULL && !nmo_patch_anchors_check(patch_path, ctx.document)) {
        rc = NMO_CLI_EXIT_ARG_ERROR;
        goto cleanup;
    }

    nmo_status_t st = nmo_cli_execute_edit_plan(
        ctx.document, plan->edit_plan, emit_diff ? true : dry_run,
        &edit_report, &report_ready);
    if (!report_ready) {
        rc = NMO_CLI_EXIT_INTERNAL_ERROR;
        goto cleanup;
    }
    if (st != NMO_OK) {
        int exit_code = nmo_cli_edit_status_to_exit_code(st);
        if (emit_diff) {
            fprintf(stderr, "Error: patch diff failed: %s\n",
                    nmo_error_string(st));
            rc = exit_code;
            goto cleanup;
        }
        if (ctx.is_json) {
            patch_edit_report_splice_t splice;
            nmo_cli_record_t *rec = patch_edit_report_record_new(
                &splice, plan, &edit_report, dry_run);
            int json_rc = nmo_cmd_ctx_emit_record(&ctx, rec, "patch.apply",
                                                  0, false);
            rc = json_rc == NMO_CLI_EXIT_SUCCESS ? exit_code : json_rc;
            goto cleanup;
        }
        size_t failed_index = 0;
        for (size_t i = 0; i < edit_report.operation_count; ++i) {
            if (edit_report.operations[i].status != NMO_OK) {
                failed_index = i;
                break;
            }
        }
        const nmo_edit_op_t *edit_op =
            nmo_edit_plan_get(plan->edit_plan, failed_index);
        const nmo_edit_operation_result_t *failed_op =
            failed_index < edit_report.operation_count
                ? &edit_report.operations[failed_index]
                : NULL;
        if (edit_op) {
            char prefix[128];
            snprintf(prefix, sizeof(prefix), "%s #%u failed",
                     nmo_edit_op_kind_name(edit_op->kind), edit_op->primary_id);
            nmo_cli_print_edit_op_failure(prefix, st, failed_op);
        } else {
            nmo_cli_print_edit_op_failure("patch operation failed", st, NULL);
        }
        rc = exit_code;
        goto cleanup;
    }

    if (emit_diff) {
        /* Model of input built after rolled-back dry-run because model borrows names. */
        if (nmo_script_model_build(ctx.document, NULL, &model) != NMO_OK) {
            model = NULL;
        }
        patch_edit_report_splice_t splice;
        nmo_cli_record_t *rec = patch_edit_report_record_new(
            &splice, plan, &edit_report, true);
        patch_describe_t describe = {
            .rec = rec,
            .model = model,
            .plan = plan->edit_plan,
            .types = nmo_context_get_type_registry(ctx.ctx),
            .blocks = nmo_context_get_bb_registry(ctx.ctx),
            .report = &edit_report,
        };
        size_t count = nmo_edit_plan_count(plan->edit_plan);
        bool ok = rec != NULL && nmo_cli_record_raw_fmt(
            rec, "%s -> %s: %zu operation(s)\n", plan->input, plan->output, count);
        for (size_t i = 0; ok && i < count; ++i) {
            ok = patch_describe_op(
                &describe, i,
                i < edit_report.operation_count ? &edit_report.operations[i] : NULL);
        }
        rc = nmo_cmd_ctx_emit_checked_record(&ctx, rec, ok, "patch.diff", 0, false);
        goto cleanup;
    }

    if (!dry_run) {
        nmo_save_options_t save_opts = nmo_tool_owner_save_options_default();
        int save_rc = nmo_cli_save_document(ctx.document, plan->output,
                                           &save_opts);
        if (save_rc != NMO_CLI_EXIT_SUCCESS) {
            rc = save_rc;
            goto cleanup;
        }
    }

    patch_edit_report_splice_t splice;
    nmo_cli_record_t *rec = patch_edit_report_record_new(
        &splice, plan, &edit_report, dry_run);
    bool ok = rec != NULL &&
              nmo_cli_record_raw_fmt(rec, "%sApplied %zu operation(s)\n",
                                     dry_run ? "[dry-run] " : "",
                                     nmo_edit_plan_count(plan->edit_plan));
    if (ok && !dry_run) {
        ok = nmo_cli_record_raw_fmt(rec, "Saved to: %s\n", plan->output);
    }
    rc = nmo_cmd_ctx_emit_checked_record(&ctx, rec, ok, "patch.apply", 0, false);

cleanup:
    if (report_ready) {
        nmo_edit_report_dispose(&edit_report);
    }
    nmo_script_model_destroy(model);
    return nmo_cmd_ctx_done(&ctx, rc);
}

static int patch_read_file(const char *path, char **out_text, size_t *out_size)
{
    if (!path || !out_text || !out_size) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    *out_text = NULL;
    *out_size = 0u;
    uint8_t *bytes = NULL;
    size_t size = 0u;
    nmo_tool_read_file_status_t st = nmo_tool_read_file_alloc(
        path, 0u, true, true, &bytes, &size, NULL);
    if (st != NMO_TOOL_READ_OK) {
        if (st == NMO_TOOL_READ_NOMEM) {
            fprintf(stderr, "Error: Failed to allocate project manifest buffer\n");
            return NMO_CLI_EXIT_INTERNAL_ERROR;
        }
        fprintf(stderr,
                st == NMO_TOOL_READ_OPEN_FAILED
                    ? "Error: Failed to open project manifest: %s\n"
                    : "Error: Failed to read project manifest: %s\n",
                path);
        return NMO_CLI_EXIT_IO_ERROR;
    }
    *out_text = (char *)bytes;
    *out_size = size;
    return NMO_CLI_EXIT_SUCCESS;
}

static bool patch_path_is_absolute(const char *path)
{
    if (!path || !path[0]) {
        return false;
    }
    if (path[0] == '/' || path[0] == '\\') {
        return true;
    }
    return ((path[0] >= 'A' && path[0] <= 'Z') ||
            (path[0] >= 'a' && path[0] <= 'z')) &&
           path[1] == ':';
}

static char *patch_manifest_base_dir(const char *manifest_path)
{
    if (!manifest_path) {
        return NULL;
    }
    const char *slash = strrchr(manifest_path, '/');
    const char *bslash = strrchr(manifest_path, '\\');
    const char *sep = (!slash || (bslash && bslash > slash)) ? bslash : slash;
    if (!sep) {
        return NULL;
    }
    size_t len = (size_t)(sep - manifest_path);
    char *dir = (char *)malloc(len + 1u);
    if (dir) {
        memcpy(dir, manifest_path, len);
        dir[len] = '\0';
    }
    return dir;
}

static char *patch_join_manifest_path(const char *base_dir, const char *path)
{
    if (!path) {
        return NULL;
    }
    if (patch_path_is_absolute(path) || !base_dir || !base_dir[0]) {
        return nmo_tool_strdup(path);
    }
    size_t base_len = strlen(base_dir);
    bool needs_sep = base_dir[base_len - 1u] != '/' && base_dir[base_len - 1u] != '\\';
    return nmo_tool_strdup_fmt("%s%s%s", base_dir, needs_sep ? "/" : "", path);
}

static nmo_status_t patch_resolve_rel_path(
    const char *base_dir,
    const char *path,
    char **out_resolved)
{
    *out_resolved = NULL;
    if (!path || patch_path_is_absolute(path)) {
        return NMO_OK;
    }
    *out_resolved = patch_join_manifest_path(base_dir, path);
    return *out_resolved ? NMO_OK : NMO_ERR_NOMEM;
}

static nmo_status_t patch_resolve_project_manifest_paths(
    nmo_project_manifest_t *manifest,
    const char *base_dir)
{
    if (!manifest || !manifest->plan || !base_dir || !base_dir[0]) {
        return NMO_OK;
    }

    size_t asset_count = nmo_project_plan_asset_count(manifest->plan);
    for (size_t i = 0u; i < asset_count; ++i) {
        nmo_project_asset_desc_t asset = {0};
        NMO_RETURN_IF_ERROR(nmo_project_plan_get_asset(manifest->plan, i, &asset));
        if (asset.has_external_mesh) {
            char *resolved = NULL;
            NMO_RETURN_IF_ERROR(patch_resolve_rel_path(
                base_dir, asset.external_mesh_path, &resolved));
            if (resolved) {
                nmo_status_t st = nmo_project_plan_set_external_mesh(
                    manifest->plan, asset.object_handle, resolved);
                free(resolved);
                NMO_RETURN_IF_ERROR(st);
            }
        }
        /* An external texture keeps the name the engine resolves. */
        if (asset.has_material_texture && !asset.material_texture_external) {
            for (uint32_t slot = 0u; slot < 4u; ++slot) {
                const char *tex_path = asset.has_material_texture_slots[slot]
                    ? asset.material_texture_paths[slot]
                    : (slot == 0u ? asset.material_texture_path : NULL);
                if (!tex_path) {
                    continue;
                }
                char *resolved = NULL;
                NMO_RETURN_IF_ERROR(patch_resolve_rel_path(
                    base_dir, tex_path, &resolved));
                if (resolved) {
                    nmo_status_t st = nmo_project_plan_set_material_texture_slot(
                        manifest->plan, asset.object_handle, slot, resolved);
                    free(resolved);
                    NMO_RETURN_IF_ERROR(st);
                }
            }
        }
        size_t obj_material_count =
            nmo_project_plan_obj_material_count(manifest->plan, asset.object_handle);
        for (size_t m = 0u; m < obj_material_count; ++m) {
            nmo_project_material_spec_t material = {0};
            NMO_RETURN_IF_ERROR(nmo_project_plan_get_obj_material(
                manifest->plan, asset.object_handle, m, &material));
            if (!material.texture_external) {
                for (uint32_t slot = 0u; slot < 4u; ++slot) {
                    const char *tex_path = material.has_texture_slots[slot]
                        ? material.texture_paths[slot]
                        : (slot == 0u && material.has_texture ? material.texture_path : NULL);
                    if (!tex_path) {
                        continue;
                    }
                    char *resolved = NULL;
                    NMO_RETURN_IF_ERROR(patch_resolve_rel_path(
                        base_dir, tex_path, &resolved));
                    if (resolved) {
                        nmo_status_t st = nmo_project_plan_set_obj_material_texture_slot(
                            manifest->plan, asset.object_handle, m, slot, resolved);
                        free(resolved);
                        NMO_RETURN_IF_ERROR(st);
                    }
                }
            }
        }
    }
    size_t shared_count = nmo_project_plan_shared_material_count(manifest->plan);
    for (size_t i = 0u; i < shared_count; ++i) {
        nmo_project_material_spec_t material = {0};
        NMO_RETURN_IF_ERROR(nmo_project_plan_get_shared_material(manifest->plan, i, &material));
        if (!material.texture_external) {
            for (uint32_t slot = 0u; slot < 4u; ++slot) {
                const char *tex_path = material.has_texture_slots[slot]
                    ? material.texture_paths[slot]
                    : (slot == 0u && material.has_texture ? material.texture_path : NULL);
                if (!tex_path) {
                    continue;
                }
                char *resolved = NULL;
                NMO_RETURN_IF_ERROR(patch_resolve_rel_path(
                    base_dir, tex_path, &resolved));
                if (resolved) {
                    nmo_status_t st = nmo_project_plan_set_shared_material_texture_slot(
                        manifest->plan, i, slot, resolved);
                    free(resolved);
                    NMO_RETURN_IF_ERROR(st);
                }
            }
        }
    }
    size_t object_count = nmo_project_plan_object_count(manifest->plan);
    for (size_t i = 0u; i < object_count; ++i) {
        nmo_project_object_desc_t object = {0};
        NMO_RETURN_IF_ERROR(nmo_project_plan_get_object(manifest->plan, i, &object));
        if (object.has_sound) {
            char *resolved = NULL;
            NMO_RETURN_IF_ERROR(patch_resolve_rel_path(
                base_dir, object.sound_file_path, &resolved));
            if (resolved) {
                nmo_status_t st = nmo_project_plan_set_wavesound_file(
                    manifest->plan, object.handle, resolved);
                free(resolved);
                NMO_RETURN_IF_ERROR(st);
            }
        }
    }
    return NMO_OK;
}

static yyjson_mut_val *patch_project_name_list_json(
    yyjson_mut_doc *doc,
    const nmo_project_report_name_list_t *list)
{
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    if (!arr) {
        return NULL;
    }
    if (!list) {
        return arr;
    }
    for (size_t i = 0u; i < list->count; ++i) {
        if (!nmo_cli_json_add_str_safe_to_arr(doc, arr, list->names[i])) {
            return NULL;
        }
    }
    return arr;
}

static void patch_project_report_add_created_list(
    yyjson_mut_doc *doc,
    yyjson_mut_val *created,
    const char *key,
    const nmo_project_report_diff_t *diff)
{
    yyjson_mut_val *arr = patch_project_name_list_json(
        doc,
        diff ? &diff->created : NULL);
    if (arr) {
        nmo_cli_json_add_val_safe(doc, created, key, arr);
    }
}

static void patch_add_project_validation_json(
    yyjson_mut_doc *doc,
    yyjson_mut_val *data,
    const nmo_project_validation_report_t *validation)
{
    yyjson_mut_val *validation_obj = yyjson_mut_obj(doc);
    yyjson_mut_val *issues = yyjson_mut_arr(doc);
    if (!validation_obj || !issues) {
        return;
    }

    nmo_cli_json_add_bool_safe(doc, validation_obj, "ok", validation ? validation->ok : false);
    for (size_t i = 0u; validation && i < validation->issue_count; ++i) {
        const nmo_project_validation_issue_t *issue = &validation->issues[i];
        yyjson_mut_val *issue_obj = yyjson_mut_obj(doc);
        if (!issue_obj) continue;
        nmo_cli_json_add_str_safe(doc, issue_obj, "code", issue->code);
        nmo_cli_json_add_str_safe(doc, issue_obj, "message", issue->message);
        nmo_cli_json_add_str_safe(doc, issue_obj, "subject_kind", issue->subject_kind);
        nmo_cli_json_add_str_safe(doc, issue_obj, "subject_name", issue->subject_name);
        nmo_cli_json_add_str_safe(doc, issue_obj, "source_path", issue->source_path);
        yyjson_mut_arr_append(issues, issue_obj);
    }
    nmo_cli_json_add_val_safe(doc, validation_obj, "issues", issues);
    nmo_cli_json_add_val_safe(doc, data, "validation", validation_obj);
}

static yyjson_mut_val *patch_append_item(yyjson_mut_doc *doc, yyjson_mut_val *arr)
{
    yyjson_mut_val *item = yyjson_mut_obj(doc);
    if (item) yyjson_mut_arr_append(arr, item);
    return item;
}

static void patch_add_project_evidence_json(
    yyjson_mut_doc *doc,
    yyjson_mut_val *data,
    const nmo_project_report_evidence_t *evidence)
{
    yyjson_mut_val *ev = yyjson_mut_obj(doc);
    if (!ev) return;

    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    if (arr) {
        for (size_t i = 0u; evidence && i < evidence->object_count; ++i) {
            const nmo_project_report_object_evidence_t *o = &evidence->objects[i];
            yyjson_mut_val *item = patch_append_item(doc, arr);
            if (!item) continue;
            nmo_cli_json_add_uint_safe(doc, item, "plan_handle", (uint64_t)o->plan_handle);
            nmo_cli_json_add_uint_safe(doc, item, "id", (uint64_t)o->object_id);
            nmo_cli_json_add_uint_safe(doc, item, "class_id", (uint64_t)o->class_id);
            nmo_cli_json_add_str_safe(doc, item, "name", o->name);
        }
        nmo_cli_json_add_val_safe(doc, ev, "generated_objects", arr);
    }
    if ((arr = yyjson_mut_arr(doc)) != NULL) {
        for (size_t i = 0u; evidence && i < evidence->asset_binding_count; ++i) {
            const nmo_project_report_asset_binding_evidence_t *b = &evidence->asset_bindings[i];
            yyjson_mut_val *item = patch_append_item(doc, arr);
            if (!item) continue;
            nmo_cli_json_add_str_safe(doc, item, "owner", b->owner_name);
            nmo_cli_json_add_str_safe(doc, item, "asset", b->asset_name);
            nmo_cli_json_add_str_safe(doc, item, "kind", b->kind);
        }
        nmo_cli_json_add_val_safe(doc, ev, "asset_bindings", arr);
    }
    if ((arr = yyjson_mut_arr(doc)) != NULL) {
        for (size_t i = 0u; evidence && i < evidence->material_texture_slot_count; ++i) {
            const nmo_project_report_material_texture_slot_evidence_t *s =
                &evidence->material_texture_slots[i];
            yyjson_mut_val *item = patch_append_item(doc, arr);
            if (!item) continue;
            nmo_cli_json_add_str_safe(doc, item, "material", s->material_name);
            nmo_cli_json_add_uint_safe(doc, item, "slot", (uint64_t)s->slot);
            nmo_cli_json_add_str_safe(doc, item, "texture", s->texture_name);
            nmo_cli_json_add_str_safe(doc, item, "source_path", s->source_path);
        }
        nmo_cli_json_add_val_safe(doc, ev, "material_texture_slots", arr);
    }
    if ((arr = yyjson_mut_arr(doc)) != NULL) {
        for (size_t i = 0u; evidence && i < evidence->material_channel_count; ++i) {
            const nmo_project_report_material_channel_evidence_t *c =
                &evidence->material_channels[i];
            yyjson_mut_val *item = patch_append_item(doc, arr);
            if (!item) continue;
            nmo_cli_json_add_str_safe(doc, item, "material", c->material_name);
            nmo_cli_json_add_bool_safe(doc, item, "diffuse", c->has_diffuse);
            nmo_cli_json_add_bool_safe(doc, item, "ambient", c->has_ambient);
            nmo_cli_json_add_bool_safe(doc, item, "specular", c->has_specular);
            nmo_cli_json_add_bool_safe(doc, item, "emissive", c->has_emissive);
            nmo_cli_json_add_bool_safe(doc, item, "specular_power", c->has_specular_power);
        }
        nmo_cli_json_add_val_safe(doc, ev, "material_channels", arr);
    }
    if ((arr = yyjson_mut_arr(doc)) != NULL) {
        for (size_t i = 0u; evidence && i < evidence->script_count; ++i) {
            const nmo_project_report_script_evidence_t *s = &evidence->scripts[i];
            yyjson_mut_val *item = patch_append_item(doc, arr);
            if (!item) continue;
            nmo_cli_json_add_str_safe(doc, item, "name", s->name);
            nmo_cli_json_add_uint_safe(doc, item, "step_count", (uint64_t)s->step_count);
            nmo_cli_json_add_bool_safe(doc, item, "validation_ok", s->validation_ok);
        }
        nmo_cli_json_add_val_safe(doc, ev, "scripts", arr);
    }
    if ((arr = yyjson_mut_arr(doc)) != NULL) {
        for (size_t i = 0u; evidence && i < evidence->sound_binding_count; ++i) {
            const nmo_project_report_sound_binding_evidence_t *s = &evidence->sound_bindings[i];
            yyjson_mut_val *item = patch_append_item(doc, arr);
            if (!item) continue;
            nmo_cli_json_add_str_safe(doc, item, "name", s->name);
            nmo_cli_json_add_str_safe(doc, item, "file", s->file);
            nmo_cli_json_add_str_safe(doc, item, "attached_object", s->attached_object_name);
        }
        nmo_cli_json_add_val_safe(doc, ev, "sound_bindings", arr);
    }
    if ((arr = yyjson_mut_arr(doc)) != NULL) {
        for (size_t i = 0u; evidence && i < evidence->animation_binding_count; ++i) {
            const nmo_project_report_animation_binding_evidence_t *a =
                &evidence->animation_bindings[i];
            yyjson_mut_val *item = patch_append_item(doc, arr);
            if (!item) continue;
            nmo_cli_json_add_str_safe(doc, item, "name", a->name);
            nmo_cli_json_add_str_safe(doc, item, "target", a->target_name);
            nmo_cli_json_add_uint_safe(doc, item, "format", (uint64_t)a->format);
            nmo_cli_json_add_bool_safe(doc, item, "has_length", a->has_length);
            if (a->has_length) nmo_cli_json_add_real_safe(doc, item, "length", a->length);
            nmo_cli_json_add_uint_safe(
                doc, item, "controller_count", (uint64_t)a->controller_count);
            yyjson_mut_val *controllers = yyjson_mut_arr(doc);
            if (controllers) {
                for (size_t ci = 0u; ci < a->controller_count; ++ci) {
                    yyjson_mut_val *ctrl = patch_append_item(doc, controllers);
                    if (!ctrl) continue;
                    nmo_cli_json_add_uint_safe(
                        doc, ctrl, "type", (uint64_t)a->controllers[ci].type);
                    nmo_cli_json_add_uint_safe(
                        doc, ctrl, "data_size", (uint64_t)a->controllers[ci].data_size);
                }
                nmo_cli_json_add_val_safe(doc, item, "controllers", controllers);
            }
            nmo_cli_json_add_uint_safe(doc, item, "morph_key_count", (uint64_t)a->morph_key_count);
            yyjson_mut_val *morphs = yyjson_mut_arr(doc);
            if (morphs) {
                for (size_t mi = 0u; mi < a->morph_key_count; ++mi) {
                    yyjson_mut_val *mk = patch_append_item(doc, morphs);
                    if (!mk) continue;
                    nmo_cli_json_add_real_safe(doc, mk, "time", a->morph_keys[mi].time_step);
                    nmo_cli_json_add_uint_safe(
                        doc, mk, "data_size", (uint64_t)a->morph_keys[mi].data_size);
                }
                nmo_cli_json_add_val_safe(doc, item, "morph_keys", morphs);
            }
        }
        nmo_cli_json_add_val_safe(doc, ev, "animation_bindings", arr);
    }

    nmo_cli_json_add_bool_safe(doc, ev, "post_save_validate_checked",
                               evidence ? evidence->post_save_validate_checked : false);
    nmo_cli_json_add_bool_safe(doc, ev, "post_save_validate_ok",
                               evidence ? evidence->post_save_validate_ok : false);
    nmo_cli_json_add_bool_safe(doc, ev, "post_load_checked",
                               evidence ? evidence->post_load_checked : false);
    nmo_cli_json_add_bool_safe(doc, ev, "post_load_ok",
                               evidence ? evidence->post_load_ok : false);
    nmo_cli_json_add_val_safe(doc, data, "evidence", ev);
}

static void patch_add_optimize_stats_json(
    yyjson_mut_doc *doc,
    yyjson_mut_val *data,
    const nmo_document_optimize_stats_t *stats)
{
    yyjson_mut_val *os = yyjson_mut_obj(doc);
    if (!os) {
        return;
    }
    nmo_cli_json_add_uint_safe(doc, os, "meshes_visited", (uint64_t)stats->meshes_visited);
    nmo_cli_json_add_uint_safe(doc, os, "meshes_modified", (uint64_t)stats->meshes_modified);
    nmo_cli_json_add_uint_safe(doc, os, "meshes_normals_omitted", (uint64_t)stats->meshes_normals_omitted);
    nmo_cli_json_add_uint_safe(doc, os, "meshes_deduplicated", (uint64_t)stats->meshes_deduplicated);
    nmo_cli_json_add_uint_safe(doc, os, "vertices_before", stats->vertices_before);
    nmo_cli_json_add_uint_safe(doc, os, "vertices_after", stats->vertices_after);
    nmo_cli_json_add_uint_safe(doc, os, "material_groups_before", stats->material_groups_before);
    nmo_cli_json_add_uint_safe(doc, os, "material_groups_after", stats->material_groups_after);
    nmo_cli_json_add_uint_safe(doc, os, "material_switches_before", stats->material_switches_before);
    nmo_cli_json_add_uint_safe(doc, os, "material_switches_after", stats->material_switches_after);
    nmo_cli_json_add_val_safe(doc, data, "optimize_stats", os);
}

static void patch_add_project_report_json(
    yyjson_mut_doc *doc,
    yyjson_mut_val *data,
    const nmo_project_report_t *report,
    const nmo_document_optimize_stats_t *optimize_stats,
    bool requested_dry_run,
    const char *manifest_path,
    const char *output_path)
{
    nmo_cli_json_add_bool_safe(doc, data, "ok", report ? report->ok : false);
    nmo_cli_json_add_bool_safe(doc, data, "dry_run", report ? report->dry_run : requested_dry_run);
    nmo_cli_json_add_str_safe(doc, data, "manifest", manifest_path);
    nmo_cli_json_add_str_safe(doc, data, "output", output_path);

    yyjson_mut_val *diffs = yyjson_mut_obj(doc);
    yyjson_mut_val *created = yyjson_mut_obj(doc);
    if (diffs && created) {
        const struct {
            const char *key;
            const nmo_project_report_diff_t *diff;
        } diff_entries[] = {
            {"documents", report ? &report->document_diff : NULL},
            {"scenes",    report ? &report->scene_diff : NULL},
            {"objects",   report ? &report->object_diff : NULL},
            {"assets",    report ? &report->asset_diff : NULL},
            {"scripts",   report ? &report->script_diff : NULL},
            {"groups",    report ? &report->group_diff : NULL},
            {"managers",  report ? &report->manager_diff : NULL},
        };
        for (size_t i = 0u; i < sizeof(diff_entries) / sizeof(diff_entries[0]); ++i) {
            patch_project_report_add_created_list(
                doc, created, diff_entries[i].key, diff_entries[i].diff);
        }
        nmo_cli_json_add_val_safe(doc, diffs, "created", created);
        nmo_cli_json_add_val_safe(doc, data, "diffs", diffs);
    }

    patch_add_project_validation_json(doc, data, report ? &report->validation : NULL);
    patch_add_project_evidence_json(doc, data, report ? &report->evidence : NULL);
    if (optimize_stats != NULL) {
        patch_add_optimize_stats_json(doc, data, optimize_stats);
    }
}

typedef struct patch_project_report_splice {
    const nmo_project_report_t *report;
    const nmo_document_optimize_stats_t *optimize_stats;
    bool requested_dry_run;
    const char *manifest_path;
    const char *output_path;
} patch_project_report_splice_t;

static bool patch_project_report_json(yyjson_mut_doc *doc,
                                      yyjson_mut_val *obj,
                                      const void *data)
{
    const patch_project_report_splice_t *splice =
        (const patch_project_report_splice_t *)data;
    patch_add_project_report_json(doc,
                                  obj,
                                  splice->report,
                                  splice->optimize_stats,
                                  splice->requested_dry_run,
                                  splice->manifest_path,
                                  splice->output_path);
    return true;
}

/*
 * Emit the project report: the full report in JSON; in text, the generated
 * and saved lines when `show_text` (a failed run reports on stderr instead).
 */
static int patch_emit_project_report(
    nmo_cmd_ctx_t *ctx,
    const nmo_project_report_t *report,
    const nmo_document_optimize_stats_t *optimize_stats,
    bool requested_dry_run,
    const char *manifest_path,
    const char *output_path,
    bool show_text)
{
    patch_project_report_splice_t splice = {
        .report = report,
        .optimize_stats = optimize_stats,
        .requested_dry_run = requested_dry_run,
        .manifest_path = manifest_path,
        .output_path = output_path,
    };
    nmo_cli_record_t *rec = nmo_cli_record_new();
    if (rec && !nmo_cli_record_json(rec, patch_project_report_json, &splice)) {
        nmo_cli_record_free(rec);
        rec = NULL;
    }
    if (show_text) {
        nmo_cli_record_raw_fmt(rec, "Generated project from: %s\n", manifest_path);
        if (requested_dry_run) {
            nmo_cli_record_raw_fmt(rec, "[dry-run] Output not written: %s\n",
                                   output_path);
        } else {
            nmo_cli_record_raw_fmt(rec, "Saved to: %s\n", output_path);
            if (optimize_stats != NULL) {
                nmo_cli_record_raw_fmt(
                    rec,
                    "Optimized: %zu/%zu mesh(es), verts %" PRIu64 " -> %" PRIu64
                    ", switches %" PRIu64 " -> %" PRIu64
                    ", normals omitted %zu, deduplicated %zu\n",
                    optimize_stats->meshes_modified,
                    optimize_stats->meshes_visited,
                    optimize_stats->vertices_before,
                    optimize_stats->vertices_after,
                    optimize_stats->material_switches_before,
                    optimize_stats->material_switches_after,
                    optimize_stats->meshes_normals_omitted,
                    optimize_stats->meshes_deduplicated);
            }
        }
    }
    return nmo_cmd_ctx_emit_record(ctx, rec, "patch.apply", 0, false);
}

static void patch_print_project_validation_issues(
    FILE *out,
    const nmo_project_validation_report_t *validation)
{
    if (!out || !validation) {
        return;
    }
    for (size_t i = 0u; i < validation->issue_count; ++i) {
        const nmo_project_validation_issue_t *issue = &validation->issues[i];
        fprintf(out,
                "Validation: %s: %s",
                issue->code ? issue->code : "project_validation",
                issue->message ? issue->message : "Validation failed");
        if (issue->subject_kind || issue->subject_name ||
            issue->source_path) {
            fputs(" (", out);
            bool needs_comma = false;
            if (issue->subject_kind || issue->subject_name) {
                fprintf(out,
                        "%s%s%s",
                        issue->subject_kind ? issue->subject_kind : "subject",
                        issue->subject_name ? " " : "",
                        issue->subject_name ? issue->subject_name : "");
                needs_comma = true;
            }
            if (issue->source_path) {
                fprintf(out,
                        "%s%s",
                        needs_comma ? ", " : "",
                        issue->source_path);
            }
            fputs(")", out);
        }
        fputc('\n', out);
    }
}

static int patch_apply_project_manifest(
    const patch_apply_args_t *args,
    const nmo_cli_global_opts_t *global)
{
    nmo_cmd_ctx_t ctx;
    int rc = nmo_cmd_ctx_init_no_file(&ctx, global);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }

    nmo_project_manifest_t manifest;
    nmo_project_manifest_init(&manifest);
    nmo_project_report_t report;
    nmo_project_report_init(&report);
    char *manifest_base_dir = NULL;
    char *resolved_manifest_output = NULL;
    char *json = NULL;
    size_t json_size = 0u;

    rc = patch_read_file(args->project_path, &json, &json_size);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        goto cleanup;
    }

    nmo_status_t st = nmo_project_manifest_json_read_manifest(json, json_size, &manifest);
    free(json);
    if (st != NMO_OK) {
        rc = patch_print_status_error(
            st, st == NMO_ERR_NOMEM ? NMO_CLI_EXIT_INTERNAL_ERROR : NMO_CLI_EXIT_ARG_ERROR);
        goto cleanup;
    }

    manifest_base_dir = patch_manifest_base_dir(args->project_path);
    st = patch_resolve_project_manifest_paths(&manifest, manifest_base_dir);
    if (st != NMO_OK) {
        rc = patch_print_status_error(
            st, st == NMO_ERR_NOMEM ? NMO_CLI_EXIT_INTERNAL_ERROR : NMO_CLI_EXIT_ARG_ERROR);
        goto cleanup;
    }

    const char *output_path = args->output_path ? args->output_path : manifest.output_path;
    if (!args->output_path && output_path && manifest_base_dir &&
        !patch_path_is_absolute(output_path)) {
        resolved_manifest_output = patch_join_manifest_path(manifest_base_dir, output_path);
        if (!resolved_manifest_output) {
            rc = NMO_CLI_EXIT_INTERNAL_ERROR;
            goto cleanup;
        }
        output_path = resolved_manifest_output;
    }
    if (!output_path || output_path[0] == '\0') {
        fprintf(stderr,
                "Error: Project manifest output requires -o/--output or output\n");
        rc = NMO_CLI_EXIT_ARG_ERROR;
        goto cleanup;
    }

    nmo_save_options_t save_opts = nmo_save_options_default();
    save_opts.compress_header = false;
    save_opts.compress_data = false;
    bool use_save_opts = false;
    if (args->fast_save) {
        save_opts.durability = NMO_SAVE_DURABILITY_FAST;
        use_save_opts = true;
    }
    if (args->compress_str != NULL) {
        if (!nmo_cli_parse_compress_option(args->compress_str, &save_opts)) {
            rc = NMO_CLI_EXIT_ARG_ERROR;
            goto cleanup;
        }
        use_save_opts = true;
    }

    nmo_cli_group_list_t keep_unique_buf = {0};
    nmo_cli_group_list_t collider_buf = {0};
    nmo_document_optimize_options_t opt_opts;
    nmo_document_optimize_stats_t opt_stats;
    memset(&opt_stats, 0, sizeof(opt_stats));
    if (args->optimize) {
        if (!nmo_cli_build_optimize_options(
                args->keep_unique_groups, args->collider_groups,
                args->has_normal_tol, args->normal_tol,
                &keep_unique_buf, &collider_buf, &opt_opts)) {
            rc = NMO_CLI_EXIT_ARG_ERROR;
            goto cleanup;
        }
        save_opts.flags |= NMO_SAVE_CLUSTER_MESHES;
        use_save_opts = true;
    }

    /* the catalogs found as every command finds them, not only through $NMO_DATA_DIR */
    nmo_context_t *project_ctx = NULL;
    if (!args->dry_run && !nmo_tool_open_context(&project_ctx, NULL)) {
        nmo_cli_group_list_free(&keep_unique_buf);
        nmo_cli_group_list_free(&collider_buf);
        fprintf(stderr, "Error: Failed to create libnmo context\n");
        rc = NMO_CLI_EXIT_INTERNAL_ERROR;
        goto cleanup;
    }
    st = args->dry_run
        ? nmo_project_executor_execute_dry_run(manifest.plan, &report)
        : nmo_project_executor_execute_to_file_ex(
              project_ctx,
              manifest.plan,
              output_path,
              use_save_opts ? &save_opts : NULL,
              args->optimize ? &opt_opts : NULL,
              args->optimize ? &opt_stats : NULL,
              &report);
    nmo_cli_group_list_free(&keep_unique_buf);
    nmo_cli_group_list_free(&collider_buf);
    if (project_ctx != NULL) {
        nmo_context_release(project_ctx);
    }
    if (st != NMO_OK) {
        rc = (st == NMO_ERR_INVALID_ARGUMENT ||
              st == NMO_ERR_VALIDATION_FAILED ||
              st == NMO_ERR_NOT_FOUND)
            ? NMO_CLI_EXIT_ARG_ERROR
            : NMO_CLI_EXIT_INTERNAL_ERROR;
        if (ctx.is_json) {
            (void)patch_emit_project_report(
                &ctx, &report, NULL, args->dry_run, args->project_path, output_path, false);
        } else {
            (void)patch_print_status_error(st, rc);
            patch_print_project_validation_issues(stderr, &report.validation);
        }
        goto cleanup;
    }

    rc = patch_emit_project_report(
        &ctx,
        &report,
        (args->optimize && !args->dry_run) ? &opt_stats : NULL,
        args->dry_run,
        args->project_path,
        output_path,
        true);

cleanup:
    nmo_project_report_dispose(&report);
    free(resolved_manifest_output);
    free(manifest_base_dir);
    nmo_project_manifest_dispose(&manifest);
    return nmo_cmd_ctx_done(&ctx, rc);
}

static int patch_run_plan_file(const char *path,
                               bool dry_run,
                               const nmo_cli_global_opts_t *global,
                               bool emit_diff)
{
    patch_plan_t plan;
    int rc = patch_parse_plan(path, &plan);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }
    rc = patch_apply_plan(&plan, path, dry_run, global, emit_diff);
    patch_plan_free(&plan);
    return rc;
}

static int patch_parse_apply_args(int argc,
                                  char **argv,
                                  nmo_cli_global_opts_t *global,
                                  patch_apply_args_t *out_args) {
    static const nmo_opt_def_t opts[] = {
        NMO_OPT_DEF_DRY_RUN,
        {"--project",            NULL, NMO_OPT_STRING, "Project manifest to generate"},
        {"--output",             "-o", NMO_OPT_STRING, "Output file for project generation"},
        {"--compress",           NULL, NMO_OPT_STRING, "Compression level for project output (0-9)"},
        {"--optimize",           NULL, NMO_OPT_FLAG,   "Optimize mesh storage and cluster for zlib while preserving indices and mesh references"},
        {"--keep-unique-groups", NULL, NMO_OPT_STRING, "Comma-separated CKGroup names whose meshes are exempt from collider simplification"},
        {"--collider-groups",    NULL, NMO_OPT_STRING, "Comma-separated CKGroup names whose exclusive meshes optimize as colliders"},
        {"--normal-tol",         NULL, NMO_OPT_FLOAT,  "Accepted for compatibility (finite, >= 0). Omitted normals must match bit for bit"},
        NMO_OPT_DEF_FAST_SAVE,
    };
    enum {
        OPT_DRY_RUN, OPT_PROJECT, OPT_OUTPUT, OPT_COMPRESS,
        OPT_OPTIMIZE, OPT_KEEP_UNIQUE, OPT_COLLIDER, OPT_NORMAL_TOL, OPT_FAST_SAVE, OPT_COUNT
    };

    nmo_opt_val_t vals[OPT_COUNT];
    const char *pos[4];
    nmo_opt_result_t r = NMO_OPT_RESULT(vals, pos);
    if (nmo_cli_parse_args(argc, argv, opts, OPT_COUNT, &r, global) !=
            NMO_CLI_EXIT_SUCCESS ||
        ((vals[OPT_PROJECT].present && r.pos_count != 0) ||
         (!vals[OPT_PROJECT].present && r.pos_count != 1)) ||
        (!vals[OPT_PROJECT].present &&
         (vals[OPT_OUTPUT].present || vals[OPT_COMPRESS].present ||
          vals[OPT_OPTIMIZE].present || vals[OPT_KEEP_UNIQUE].present ||
          vals[OPT_COLLIDER].present || vals[OPT_NORMAL_TOL].present ||
          vals[OPT_FAST_SAVE].present))) {
        fprintf(stderr,
                "Usage: nmo patch apply <patch.json> [--dry-run]\n"
                "       nmo patch apply --project <manifest.json> -o <output.cmo> [--dry-run] [--compress 0-9] [--optimize] [--fast-save]\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    if (!vals[OPT_OPTIMIZE].present &&
        (vals[OPT_KEEP_UNIQUE].present || vals[OPT_COLLIDER].present ||
         vals[OPT_NORMAL_TOL].present)) {
        fprintf(stderr,
                "Error: --keep-unique-groups, --collider-groups, and --normal-tol require --optimize\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    memset(out_args, 0, sizeof(*out_args));
    out_args->dry_run = nmo_opt_flag(&vals[OPT_DRY_RUN]);
    out_args->patch_path = r.pos_count == 1 ? r.pos_args[0] : NULL;
    out_args->project_path = nmo_opt_str(&vals[OPT_PROJECT]);
    out_args->output_path = nmo_opt_str(&vals[OPT_OUTPUT]);
    out_args->compress_str = nmo_opt_str(&vals[OPT_COMPRESS]);
    out_args->fast_save = nmo_opt_flag(&vals[OPT_FAST_SAVE]);
    out_args->optimize = nmo_opt_flag(&vals[OPT_OPTIMIZE]);
    out_args->keep_unique_groups = nmo_opt_str(&vals[OPT_KEEP_UNIQUE]);
    out_args->collider_groups = nmo_opt_str(&vals[OPT_COLLIDER]);
    out_args->has_normal_tol = vals[OPT_NORMAL_TOL].present;
    out_args->normal_tol = nmo_opt_float_or(&vals[OPT_NORMAL_TOL], NMO_MESH_OPTIMIZE_DEFAULT_NORMAL_TOLERANCE);
    return NMO_CLI_EXIT_SUCCESS;
}

int nmo_cmd_patch_apply(int argc,
                        char **argv,
                        const nmo_cli_global_opts_t *global) {
    nmo_cli_global_opts_t local_global = *global;
    patch_apply_args_t args;
    int rc = patch_parse_apply_args(argc, argv, &local_global, &args);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }
    if (args.project_path) {
        return patch_apply_project_manifest(&args, &local_global);
    }
    return patch_run_plan_file(args.patch_path, args.dry_run, &local_global, false);
}

int nmo_cmd_patch_diff(int argc,
                       char **argv,
                       const nmo_cli_global_opts_t *global) {
    nmo_cli_global_opts_t local_global = *global;
    const char *pos[4];
    nmo_opt_result_t r = NMO_OPT_RESULT(NULL, pos);
    if (!argv ||
        nmo_cli_parse_args(argc, argv, NULL, 0, &r, &local_global) !=
            NMO_CLI_EXIT_SUCCESS ||
        r.pos_count != 1) {
        fprintf(stderr, "Usage: nmo patch diff <patch.json>\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    return patch_run_plan_file(r.pos_args[0], true, &local_global, true);
}

