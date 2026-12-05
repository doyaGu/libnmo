/**
 * @file nmo_cmd_behavior.c
 * @brief CLI behavior command group -- shared helpers, list, and stats
 */

#include "nmo_cmd_behavior.h"
#include "nmo_cmd_behavior_internal.h"
#include "nmo_cmd_behavior_rewrite.h"
#include "nmo_cmd_object_internal.h"

#include "../nmo_cmd_ctx.h"
#include "../nmo_cmd_core.h"
#include "../nmo_cli_output.h"
#include "../nmo_cli_record.h"
#include "../nmo_tool_common.h"
#include "../nmo_opt.h"

#include "nmo.h"
#include "object/nmo_context.h"
#include "format/nmo_interface_chunk.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/builtin/nmo_behaviorlink_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_types.h"
#include "object/nmo_object_repository.h"
#include "type/nmo_reflection.h"
#include "type/nmo_type_system.h"
#include "extension/nmo_behavior_registry.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int nmo_cmd_behavior_in_session(nmo_cmd_ctx_t *ctx, int argc, char **argv)
{
    if (!ctx || argc < 1 || !argv || !argv[0]) {
        fprintf(stderr, "Usage: behavior list|stats|show|graph|dump|find|trace|run|interface show ...\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    if (strcmp(argv[0], "list") == 0 || strcmp(argv[0], "ls") == 0) {
        return nmo_cmd_object_list_class_in_session(ctx, argc, argv, "CKBehavior");
    }
    if (strcmp(argv[0], "stats") == 0 || strcmp(argv[0], "st") == 0) {
        nmo_object_query_t query = {0};
        nmo_core_query_set_class_id(&query, NMO_CID_BEHAVIOR, true);
        nmo_core_iter_result_t result = {0};
        int rc = nmo_core_object_query_run(ctx, &query, NULL, NULL, &result);
        if (rc != NMO_CLI_EXIT_SUCCESS) return rc;
        fprintf(ctx->out, "Behaviors: %zu\n", result.matched);
        return NMO_CLI_EXIT_SUCCESS;
    }
    if (strcmp(argv[0], "show") == 0 || strcmp(argv[0], "s") == 0 ||
        strcmp(argv[0], "dump") == 0 || strcmp(argv[0], "d") == 0 ||
        strcmp(argv[0], "trace") == 0 || strcmp(argv[0], "tr") == 0) {
        return nmo_cmd_object_show_class_in_session(
            ctx, argc, argv, NMO_CID_BEHAVIOR, "CKBehavior");
    }
    if (strcmp(argv[0], "find") == 0 || strcmp(argv[0], "f") == 0) {
        return nmo_cmd_object_find_class_in_session(ctx, argc, argv, "CKBehavior");
    }
    if (strcmp(argv[0], "graph") == 0 || strcmp(argv[0], "g") == 0) {
        return nmo_cmd_behavior_graph_in_session(ctx, argc, argv);
    }
    if (strcmp(argv[0], "run") == 0) {
        return nmo_cmd_behavior_run_in_session(ctx, argc, argv);
    }
    if (strcmp(argv[0], "graph-boundary") == 0) {
        return nmo_cmd_behavior_graph_boundary_in_session(ctx, argc, argv);
    }
    if (strcmp(argv[0], "fold-candidates") == 0) {
        return nmo_cmd_behavior_fold_candidates_in_session(ctx, argc, argv);
    }
    if (strcmp(argv[0], "interface") == 0 || strcmp(argv[0], "iface") == 0) {
        return nmo_cmd_behavior_interface_in_session(ctx, argc, argv);
    }

    fprintf(stderr, "Unsupported behavior read action in session: %s\n", argv[0]);
    return NMO_CLI_EXIT_ARG_ERROR;
}

/* ============================================================================
 * Shared helpers (declared in nmo_cmd_behavior_internal.h)
 * ============================================================================ */

int is_behavior_class(const nmo_type_registry_t *registry, nmo_class_id_t class_id) {
    if (!registry) {
        return 0;
    }
    return nmo_type_registry_is_class_derived_from(
        registry, (uint32_t)class_id, (uint32_t)NMO_CID_BEHAVIOR) ? 1 : 0;
}

const char *resolve_name(nmo_object_repository_t *repo, nmo_object_id_t id) {
    if (id == 0) return "(none)";
    nmo_object_t *obj = nmo_object_repository_find_by_id(repo, id);
    if (!obj) return "(missing)";
    const char *n = nmo_object_get_name(obj);
    return (n && n[0]) ? n : "(unnamed)";
}

const char *resolve_type(const nmo_type_registry_t *reg, nmo_guid_t guid) {
    if (nmo_guid_is_null(guid)) return "?";
    const char *n = nmo_field_type_name(reg, guid);
    return n ? n : "?";
}

nmo_guid_t get_param_type_guid(nmo_object_t *obj) {
    if (!obj || !obj->state) return (nmo_guid_t){0, 0};
    nmo_class_id_t cid = nmo_object_get_class_id(obj);
    if (cid == NMO_CID_PARAMETERIN) {
        const nmo_parameterin_state_t *s = (const nmo_parameterin_state_t *)obj->state;
        return s->type_guid;
    }
    if (cid == NMO_CID_PARAMETEROUT || cid == NMO_CID_PARAMETERLOCAL || cid == NMO_CID_PARAMETER) {
        const nmo_parameter_state_t *s = (const nmo_parameter_state_t *)obj->state;
        return s->type_guid;
    }
    return (nmo_guid_t){0, 0};
}

const nmo_interface_behavior_t *find_interface_sub(
    const nmo_interface_data_t *idata, nmo_object_id_t behavior_id)
{
    if (!idata) return NULL;
    for (size_t i = 0; i < idata->sub_count; i++) {
        if (idata->subs[i].behavior_id == behavior_id)
            return &idata->subs[i];
    }
    return NULL;
}

bool find_interface_position(const nmo_interface_data_t *idata,
                             nmo_object_id_t behavior_id,
                             float *out_x, float *out_y) {
    if (!idata) return false;
    if (idata->script.behavior_id == behavior_id) {
        *out_x = idata->script.h_pos;
        *out_y = idata->script.v_pos;
        return true;
    }
    const nmo_interface_behavior_t *sub = find_interface_sub(idata, behavior_id);
    if (!sub) return false;
    *out_x = sub->h_pos;
    *out_y = sub->v_pos;
    return true;
}

bool find_operation_position(const nmo_interface_data_t *idata,
                             nmo_object_id_t op_id,
                             float *out_x, float *out_y) {
    if (!idata) return false;
    for (size_t s = 0; s <= idata->sub_count; s++) {
        const nmo_interface_body_t *body =
            s == 0 ? &idata->script.body : &idata->subs[s - 1].body;
        for (size_t i = 0; i < body->operation_count; i++) {
            if (body->operations[i].id == op_id) {
                *out_x = body->operations[i].h_pos;
                *out_y = body->operations[i].v_pos;
                return true;
            }
        }
    }
    return false;
}

const nmo_interface_link_t *find_interface_link(
    const nmo_interface_data_t *idata, nmo_object_id_t link_id)
{
    if (!idata || link_id == 0) return NULL;
    for (size_t s = 0; s <= idata->sub_count; s++) {
        const nmo_interface_body_t *body =
            s == 0 ? &idata->script.body : &idata->subs[s - 1].body;
        for (size_t i = 0; i < body->link_count; i++) {
            if (body->links[i].link_id == link_id)
                return &body->links[i];
        }
    }
    return NULL;
}

void nmo_cmd_behavior_add_interface_diagnostics_json(
    yyjson_mut_doc *doc,
    yyjson_mut_val *data,
    nmo_document_t *document)
{
    if (!doc || !data || !document) {
        return;
    }

    nmo_behavior_interface_diagnostics_t diag;
    nmo_tool_owner_behavior_interface_diagnostics(document, &diag);

    yyjson_mut_obj_add_bool(doc, data, "interface_available",
                            diag.attempted ? diag.available : false);

    yyjson_mut_val *obj = yyjson_mut_obj(doc);
    yyjson_mut_obj_add_bool(doc, obj, "attempted", diag.attempted != 0);
    yyjson_mut_obj_add_bool(doc, obj, "available", diag.available != 0);
    yyjson_mut_obj_add_int(doc, obj, "status", diag.status);
    nmo_cli_json_add_str_safe(doc, obj, "status_name",
                              nmo_error_string(diag.status));
    yyjson_mut_obj_add_uint(doc, obj, "attempted_count",
                            (uint64_t)diag.attempted_count);
    yyjson_mut_obj_add_uint(doc, obj, "parsed_count",
                            (uint64_t)diag.parsed_count);
    yyjson_mut_obj_add_uint(doc, obj, "failed_count",
                            (uint64_t)diag.failed_count);
    yyjson_mut_obj_add_uint(doc, obj, "skipped_no_arena_count",
                            (uint64_t)diag.skipped_no_arena_count);
    yyjson_mut_obj_add_uint(doc, obj, "allocation_failure_count",
                            (uint64_t)diag.allocation_failure_count);
    if (diag.status != NMO_OK) {
        yyjson_mut_obj_add_uint(doc, obj, "first_error_object_id",
                                diag.first_error_object_id);
        yyjson_mut_obj_add_uint(doc, obj, "first_error_file_id",
                                diag.first_error_file_id);
        yyjson_mut_obj_add_uint(doc, obj, "first_error_chunk_version",
                                diag.first_error_chunk_version);
        yyjson_mut_obj_add_uint(doc, obj, "first_error_data_version",
                                diag.first_error_data_version);
        yyjson_mut_obj_add_uint(doc, obj, "first_error_reader_offset",
                                (uint64_t)diag.first_error_reader_offset);
        yyjson_mut_obj_add_uint(doc, obj, "first_error_chunk_dwords",
                                (uint64_t)diag.first_error_chunk_dwords);
    }
    yyjson_mut_obj_add_val(doc, data, "interface_parse", obj);
}

/* Text: the failed-parse summary line, when an interface parse failed. */
static bool behavior_add_interface_diagnostics_text(nmo_cli_record_t *rec,
                                                    nmo_document_t *document)
{
    nmo_behavior_interface_diagnostics_t diag;
    nmo_tool_owner_behavior_interface_diagnostics(document, &diag);
    if (!diag.attempted || diag.status == NMO_OK) {
        return true;
    }

    bool ok = nmo_cli_record_raw_fmt(
        rec, "Interface parse diagnostics: status=%s(%d), parsed=%zu/%zu, failed=%zu",
        nmo_error_string(diag.status),
        diag.status,
        diag.parsed_count,
        diag.attempted_count,
        diag.failed_count);
    if (diag.first_error_object_id != 0 || diag.first_error_file_id != 0) {
        ok = ok && nmo_cli_record_raw_fmt(
            rec,
            ", first_error_object=%u, file_id=%u, chunk_version=%u, data_version=%u, offset=%zu/%zu dwords",
            diag.first_error_object_id,
            diag.first_error_file_id,
            diag.first_error_chunk_version,
            diag.first_error_data_version,
            diag.first_error_reader_offset,
            diag.first_error_chunk_dwords);
    }
    return ok && nmo_cli_record_raw(rec, "\n");
}

static bool behavior_interface_diagnostics_json(yyjson_mut_doc *doc,
                                                yyjson_mut_val *obj,
                                                const void *data)
{
    nmo_cmd_behavior_add_interface_diagnostics_json(doc, obj, (nmo_document_t *)data);
    return true;
}

bool nmo_cmd_behavior_add_interface_diagnostics(nmo_cli_record_t *rec,
                                                nmo_document_t *document,
                                                bool show_text)
{
    if (!rec || !document) {
        return rec != NULL;
    }
    bool ok = nmo_cli_record_json(rec, behavior_interface_diagnostics_json, document);
    return ok && (!show_text || behavior_add_interface_diagnostics_text(rec, document));
}

void nmo_cmd_behavior_print_interface_diagnostics(
    FILE *out,
    nmo_document_t *document)
{
    if (!out || !document) {
        return;
    }

    nmo_cli_record_t *rec = nmo_cli_record_new();
    if (rec && behavior_add_interface_diagnostics_text(rec, document)) {
        nmo_cli_record_print_kv(rec, out, 0, false);
    }
    nmo_cli_record_free(rec);
}

/* ============================================================================
 * behavior list
 * ============================================================================ */

/*
 * One behavior: JSON id/class_id/class_name/name; text columns ID, TYPE, IO,
 * PIN, POUT, SUB, NAME.
 */
static int behavior_list_build_row(const nmo_cmd_ctx_t *c, nmo_object_t *obj,
                                   nmo_cli_record_t *rec, void *user_data)
{
    (void)user_data;
    const nmo_behavior_state_t *bs =
        (const nmo_behavior_state_t *)nmo_object_get_state(obj);
    nmo_class_id_t class_id = nmo_object_get_class_id(obj);
    const char *class_name = nmo_cli_class_name_from_id(c->ctx, class_id);
    const char *name = nmo_object_get_name(obj);

    const char *type_str = "Graph";
    if (bs) {
        if (bs->flags & CKBEHAVIOR_SCRIPT) type_str = "Script";
        else if (bs->flags & CKBEHAVIOR_BUILDINGBLOCK) type_str = "BB";
    }

    size_t n_io = bs ? (bs->inputs.count + bs->outputs.count) : 0;

    bool ok = nmo_cli_record_uint(rec, "id", "ID", nmo_object_get_id(obj)) &&
              nmo_cli_record_text(rec, "TYPE", type_str) &&
              nmo_cli_record_text_fmt(rec, "IO", "%zu", n_io) &&
              nmo_cli_record_text_fmt(rec, "PIN", "%zu", bs ? bs->in_parameters.count : (size_t)0) &&
              nmo_cli_record_text_fmt(rec, "POUT", "%zu", bs ? bs->out_parameters.count : (size_t)0) &&
              nmo_cli_record_text_fmt(rec, "SUB", "%zu", bs ? bs->sub_behaviors.count : (size_t)0) &&
              nmo_cli_record_uint(rec, "class_id", NULL, class_id);
    if (ok && class_name) {
        ok = nmo_cli_record_str(rec, "class_name", NULL, class_name);
    }
    ok = ok && nmo_cli_record_str_opt(rec, "name", "NAME", name, "-");
    return ok ? 1 : -1;
}

static int behavior_list_build_cb(nmo_cmd_ctx_t *c, void *user_data,
                                  nmo_cli_record_t **out_rec)
{
    (void)user_data;
    static const nmo_cli_table_col_t columns[] = {
        {"ID",   NMO_CLI_ALIGN_RIGHT, 5, 0},
        {"TYPE", NMO_CLI_ALIGN_LEFT,  6, 0},
        {"IO",   NMO_CLI_ALIGN_RIGHT, 5, 0},
        {"PIN",  NMO_CLI_ALIGN_RIGHT, 4, 0},
        {"POUT", NMO_CLI_ALIGN_RIGHT, 4, 0},
        {"SUB",  NMO_CLI_ALIGN_RIGHT, 4, 0},
        {"NAME", NMO_CLI_ALIGN_LEFT, 24, 50},
    };
    if (!c->registry) {
        fprintf(stderr, "Error: Type registry unavailable\n");
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }
    nmo_object_query_t query = {0};
    nmo_core_query_set_class_id(&query, NMO_CID_BEHAVIOR, true);
    const nmo_core_object_list_spec_t spec = {
        .command_name = "behavior.list",
        .title_prefix = "Behaviors",
        .array_key = "objects",
        .columns = columns,
        .column_count = sizeof(columns) / sizeof(columns[0]),
        .build_row = behavior_list_build_row,
    };
    int rc = nmo_core_build_object_list_record(c, &query, &spec, out_rec);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        fprintf(stderr, "Error: %s\n",
                rc == NMO_CLI_EXIT_INTERNAL_ERROR ? "Out of memory" : "Failed to query objects");
    }
    return rc;
}

int nmo_cmd_behavior_list(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    if (global->batch_mode) {
        return nmo_cmd_batch_run_record_files(
            argc, argv, global,
            "nmo --batch behavior list <file1> <file2> ...",
            "behavior.list", 0, behavior_list_build_cb, NULL);
    }

    nmo_cmd_ctx_t c;
    nmo_cmd_ctx_begin_readonly(&c, global);
    int rc = nmo_cmd_ctx_open_without_args(&c, argc, argv, "nmo behavior list <file>");
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        nmo_cli_record_t *rec = NULL;
        rc = behavior_list_build_cb(&c, NULL, &rec);
        if (rc == NMO_CLI_EXIT_SUCCESS) {
            rc = nmo_cmd_ctx_emit_record(&c, rec, "behavior.list", 0, c.colorize);
        }
    }
    return nmo_cmd_ctx_done(&c, rc);
}

/* ============================================================================
 * behavior stats
 * ============================================================================ */

typedef struct {
    nmo_guid_t guid;
    const char *name; /* Borrowed from registry */
    size_t count;
} nmo_cli_guid_count_t;

typedef struct {
    nmo_cli_guid_count_t *items;
    size_t count;
    size_t cap;
} guid_count_list_t;

typedef struct {
    uint32_t *items;
    size_t count;
    size_t cap;
} u32_vec_t;

typedef struct {
    size_t count;
    uint32_t max;
    uint32_t p95;
    double avg;
} nmo_cli_u32_distribution_t;

static int guid_count_cmp_desc(const void *a, const void *b) {
    const nmo_cli_guid_count_t *aa = (const nmo_cli_guid_count_t *)a;
    const nmo_cli_guid_count_t *bb = (const nmo_cli_guid_count_t *)b;
    if (aa->count != bb->count) {
        return (aa->count < bb->count) ? 1 : -1;
    }
    return 0;
}

static int uint32_cmp_asc(const void *a, const void *b) {
    uint32_t aa = *(const uint32_t *)a;
    uint32_t bb = *(const uint32_t *)b;
    if (aa < bb) return -1;
    if (aa > bb) return 1;
    return 0;
}

static nmo_cli_u32_distribution_t compute_u32_distribution(uint32_t *values,
                                                           size_t count)
{
    nmo_cli_u32_distribution_t dist = {0};
    dist.count = count;
    if (!values || count == 0) {
        return dist;
    }

    uint64_t sum = 0;
    for (size_t i = 0; i < count; i++) {
        sum += values[i];
    }
    qsort(values, count, sizeof(*values), uint32_cmp_asc);

    size_t p95_index = (count * 95 + 99) / 100;
    if (p95_index == 0) {
        p95_index = 1;
    }
    p95_index--;
    if (p95_index >= count) {
        p95_index = count - 1;
    }

    dist.max = values[count - 1];
    dist.p95 = values[p95_index];
    dist.avg = (double)sum / (double)count;
    return dist;
}

typedef struct behavior_stats_data {
    const nmo_type_registry_t *registry;
    const nmo_behavior_registry_t *bb_reg;
    nmo_object_repository_t *repo;
    size_t total_behaviors;
    size_t n_scripts;
    size_t n_graphs;
    size_t n_bbs;
    size_t n_parameters;
    size_t n_links;
    size_t n_operations;
    size_t n_with_interface;
    size_t n_total_comments;
    size_t n_total_routing_points;
    size_t n_folded;
    size_t n_with_snapshot;
    guid_count_list_t protos;
    guid_count_list_t parameter_types;
    guid_count_list_t operation_types;
    u32_vec_t script_ids;
    u32_vec_t script_sub_counts;
    size_t link_delay_zero;
    size_t link_delay_next_frame;
    size_t link_delay_multi_frame;
    size_t broken_behavior_links;
    size_t broken_sub_behaviors;
    bool oom;
} behavior_stats_data_t;

static void u32_vec_push(u32_vec_t *vec, uint32_t value, bool *oom)
{
    if (vec->count == vec->cap) {
        size_t new_cap = (vec->cap == 0) ? 16 : (vec->cap * 2);
        uint32_t *na = (uint32_t *)realloc(vec->items, new_cap * sizeof(*na));
        if (!na) {
            *oom = true;
            return;
        }
        vec->items = na;
        vec->cap = new_cap;
    }
    vec->items[vec->count++] = value;
}

static void behavior_stats_add_guid_count(guid_count_list_t *list,
                                          nmo_guid_t guid,
                                          const char *name,
                                          bool *oom)
{
    if (nmo_guid_is_null(guid)) {
        return;
    }
    for (size_t i = 0; i < list->count; i++) {
        if (list->items[i].guid.d1 == guid.d1 &&
            list->items[i].guid.d2 == guid.d2) {
            list->items[i].count++;
            return;
        }
    }

    if (list->count == list->cap) {
        size_t new_cap = (list->cap == 0) ? 64 : (list->cap * 2);
        nmo_cli_guid_count_t *na =
            (nmo_cli_guid_count_t *)realloc(list->items, new_cap * sizeof(*na));
        if (!na) {
            *oom = true;
            return;
        }
        list->items = na;
        list->cap = new_cap;
    }

    list->items[list->count++] = (nmo_cli_guid_count_t){
        .guid = guid,
        .name = name,
        .count = 1,
    };
}

static void behavior_stats_count_link_delay(behavior_stats_data_t *stats,
                                            const nmo_behaviorlink_state_t *link)
{
    int32_t delay = 0;
    if (link) {
        delay = link->initial_activation_delay != 0
            ? link->initial_activation_delay
            : link->activation_delay;
    }

    if (delay == 0) {
        stats->link_delay_zero++;
    } else if (delay == 1) {
        stats->link_delay_next_frame++;
    } else {
        stats->link_delay_multi_frame++;
    }
}

typedef struct behavior_stats_table_spec {
    const char *array_key;
    const char *heading;
    const char *name_key;
    const char *guid_key;
    bool omit_null_json_name;
    nmo_cli_table_col_t columns[2];
} behavior_stats_table_spec_t;

static const behavior_stats_table_spec_t s_proto_table_spec = {
    "top_bb_prototypes", "Top BB Prototypes", "name", "guid", true,
    {{"Name", NMO_CLI_ALIGN_LEFT, 28, 50}, {"Count", NMO_CLI_ALIGN_RIGHT, 6, 0}},
};
static const behavior_stats_table_spec_t s_param_table_spec = {
    "parameter_types_top", "Top Parameter Types", "type_name", "type_guid", false,
    {{"Type", NMO_CLI_ALIGN_LEFT, 28, 50}, {"Count", NMO_CLI_ALIGN_RIGHT, 6, 0}},
};
static const behavior_stats_table_spec_t s_op_table_spec = {
    "operation_types_top", "Top Operation Types", "operation_name", "operation_guid", false,
    {{"Operation", NMO_CLI_ALIGN_LEFT, 28, 50}, {"Count", NMO_CLI_ALIGN_RIGHT, 6, 0}},
};

static bool behavior_stats_add_guid_counts(nmo_cli_record_t *rec,
                                           const behavior_stats_table_spec_t *spec,
                                           const guid_count_list_t *list)
{
    const char *col_header = spec->columns[0].header;
    bool ok = true;
    if (list->count > 0) {
        ok = nmo_cli_record_heading(rec, spec->heading) &&
             nmo_cli_record_raw(rec, "\n");
    }
    nmo_cli_record_array_t *arr =
        ok ? nmo_cli_record_array(rec, spec->array_key, NULL) : NULL;
    ok = arr != NULL;
    if (ok && list->count > 0) {
        ok = nmo_cli_record_array_set_table(arr, spec->columns, 2);
    }
    size_t top_n = list->count < 10 ? list->count : 10;
    for (size_t i = 0; ok && i < top_n; i++) {
        const nmo_cli_guid_count_t *item_src = &list->items[i];
        nmo_cli_record_t *item = nmo_cli_record_new();
        ok = item != NULL;
        bool has_name = spec->omit_null_json_name
            ? (item_src->name != NULL)
            : (item_src->name != NULL && item_src->name[0] != '\0');
        if (ok && has_name) {
            ok = nmo_cli_record_str(item, spec->name_key, col_header, item_src->name);
        } else if (ok) {
            if (!spec->omit_null_json_name) {
                ok = nmo_cli_record_str_fmt(item, spec->name_key, NULL, "%08X-%08X",
                                            item_src->guid.d1, item_src->guid.d2);
            }
            ok = ok && nmo_cli_record_text_fmt(item, col_header, "{%08X-%08X}",
                                               item_src->guid.d1, item_src->guid.d2);
        }
        ok = ok &&
             nmo_cli_record_str_fmt(item, spec->guid_key, NULL, "%08X-%08X",
                                    item_src->guid.d1, item_src->guid.d2) &&
             nmo_cli_record_uint(item, "count", "Count", (uint64_t)item_src->count);
        ok = nmo_cli_record_array_add(ok ? arr : NULL, item);
    }
    return ok;
}

/* JSON-only {count, max, avg, p95} object. */
static bool behavior_stats_add_distribution(nmo_cli_record_t *rec,
                                            const char *key,
                                            nmo_cli_u32_distribution_t dist)
{
    nmo_cli_record_t *obj = nmo_cli_record_object(rec, key);
    return obj != NULL &&
           nmo_cli_record_uint(obj, "count", NULL, (uint64_t)dist.count) &&
           nmo_cli_record_uint(obj, "max", NULL, (uint64_t)dist.max) &&
           nmo_cli_record_real(obj, "avg", NULL, dist.avg, NULL) &&
           nmo_cli_record_uint(obj, "p95", NULL, (uint64_t)dist.p95);
}

static size_t count_broken_refs(nmo_object_repository_t *repo,
                                const nmo_array_t *refs)
{
    size_t broken = 0;
    if (!repo || !refs || !refs->data) return 0;
    for (size_t i = 0; i < refs->count; i++) {
        nmo_object_id_t id = nmo_behavior_ref_array_get_id(refs, i);
        if (id == 0 || nmo_object_repository_find_by_id(repo, id) == NULL) {
            broken++;
        }
    }
    return broken;
}

static void behavior_stats_consume_object(behavior_stats_data_t *stats,
                                          nmo_object_t *obj)
{
    nmo_class_id_t cid = nmo_object_get_class_id(obj);

    if (cid == NMO_CID_PARAMETERIN || cid == NMO_CID_PARAMETEROUT ||
        cid == NMO_CID_PARAMETERLOCAL || cid == NMO_CID_PARAMETER) {
        stats->n_parameters++;
        nmo_guid_t type_guid = get_param_type_guid(obj);
        behavior_stats_add_guid_count(
            &stats->parameter_types, type_guid,
            resolve_type(stats->registry, type_guid), &stats->oom);
        return;
    }
    if (cid == NMO_CID_BEHAVIORLINK) {
        stats->n_links++;
        const nmo_behaviorlink_state_t *link =
            (const nmo_behaviorlink_state_t *)nmo_object_get_state(obj);
        behavior_stats_count_link_delay(stats, link);
        return;
    }
    if (cid == NMO_CID_PARAMETEROPERATION) {
        stats->n_operations++;
        const nmo_parameteroperation_state_t *op =
            (const nmo_parameteroperation_state_t *)nmo_object_get_state(obj);
        if (op) {
            behavior_stats_add_guid_count(
                &stats->operation_types, op->operation_guid,
                nmo_type_registry_guid_to_name(stats->registry, op->operation_guid),
                &stats->oom);
        }
        return;
    }
    if (!is_behavior_class(stats->registry, cid)) {
        return;
    }

    stats->total_behaviors++;
    const nmo_behavior_state_t *bs =
        (const nmo_behavior_state_t *)nmo_object_get_state(obj);
    if (!bs) return;

    if (bs->interface_data) {
        stats->n_with_interface++;
        const nmo_interface_data_t *id = bs->interface_data;
        if (id->script.has_snapshot) stats->n_with_snapshot++;
        for (size_t s = 0; s <= id->sub_count; s++) {
            const nmo_interface_body_t *body =
                s == 0 ? &id->script.body : &id->subs[s - 1].body;
            uint32_t iflags =
                s == 0 ? id->script.flags : id->subs[s - 1].flags;
            stats->n_total_comments += body->comment_count;
            if (iflags & NMO_INTERFACE_FLAG_FOLDED) stats->n_folded++;
            for (size_t l = 0; l < body->link_count; l++) {
                stats->n_total_routing_points += body->links[l].point_count;
            }
        }
    }

    if (bs->flags & CKBEHAVIOR_SCRIPT) {
        stats->n_scripts++;
        u32_vec_push(&stats->script_ids, nmo_object_get_id(obj), &stats->oom);
        u32_vec_push(&stats->script_sub_counts,
                     (uint32_t)bs->sub_behaviors.count, &stats->oom);
    } else if (bs->flags & CKBEHAVIOR_BUILDINGBLOCK) {
        stats->n_bbs++;
        if (!nmo_guid_is_null(bs->block_guid)) {
            behavior_stats_add_guid_count(
                &stats->protos, bs->block_guid,
                nmo_behavior_registry_get_name(stats->bb_reg, bs->block_guid),
                &stats->oom);
        }
    } else {
        stats->n_graphs++;
    }

    stats->broken_behavior_links +=
        count_broken_refs(stats->repo, &bs->sub_behavior_links);
    stats->broken_sub_behaviors +=
        count_broken_refs(stats->repo, &bs->sub_behaviors);
}

static int behavior_stats_core_visitor(size_t index,
                                       nmo_object_t *obj,
                                       const nmo_cmd_ctx_t *c,
                                       void *user)
{
    (void)index;
    (void)c;

    behavior_stats_data_t *stats = (behavior_stats_data_t *)user;
    behavior_stats_consume_object(stats, obj);
    return stats->oom ? 1 : 0;
}

/* Compute max depth of behavior tree rooted at beh_id */
static uint32_t compute_tree_depth(nmo_object_repository_t *repo,
                                   const nmo_type_registry_t *registry,
                                   nmo_object_id_t beh_id,
                                   uint32_t cur_depth) {
    if (cur_depth > 256) return cur_depth;
    nmo_object_t *obj = nmo_object_repository_find_by_id(repo, beh_id);
    if (!obj || !is_behavior_class(registry, nmo_object_get_class_id(obj)))
        return cur_depth;
    const nmo_behavior_state_t *bs =
        (const nmo_behavior_state_t *)nmo_object_get_state(obj);
    if (!bs || (bs->flags & CKBEHAVIOR_BUILDINGBLOCK)) return cur_depth;

    uint32_t max_d = cur_depth;
    if (bs->sub_behaviors.data) {
        for (size_t i = 0; i < bs->sub_behaviors.count; i++) {
            nmo_object_id_t id = nmo_behavior_ref_array_get_id(
                &bs->sub_behaviors, i);
            if (id == 0) continue;
            uint32_t d = compute_tree_depth(repo, registry, id, cur_depth + 1);
            if (d > max_d) max_d = d;
        }
    }
    return max_d;
}

static void behavior_stats_data_free(behavior_stats_data_t *stats)
{
    free(stats->protos.items);
    free(stats->parameter_types.items);
    free(stats->operation_types.items);
    free(stats->script_ids.items);
    free(stats->script_sub_counts.items);
}

static bool behavior_stats_build(nmo_cli_record_t *rec,
                                 const behavior_stats_data_t *stats,
                                 nmo_cli_u32_distribution_t tree_depth_dist,
                                 nmo_cli_u32_distribution_t script_sub_dist,
                                 nmo_document_t *document)
{
    bool ok = nmo_cli_record_title(rec, "Behavior Statistics") &&
              nmo_cli_record_raw(rec, "\n") &&
              nmo_cli_record_uint(rec, "total", "Total behaviors",
                                  (uint64_t)stats->total_behaviors) &&
              nmo_cli_record_uint(rec, "scripts", "Scripts", (uint64_t)stats->n_scripts) &&
              nmo_cli_record_uint(rec, "graphs", "Graphs", (uint64_t)stats->n_graphs) &&
              nmo_cli_record_uint(rec, "building_blocks", "Building Blocks",
                                  (uint64_t)stats->n_bbs) &&
              behavior_stats_add_guid_counts(rec, &s_proto_table_spec, &stats->protos) &&
              behavior_stats_add_guid_counts(rec, &s_param_table_spec,
                                             &stats->parameter_types) &&
              behavior_stats_add_guid_counts(rec, &s_op_table_spec,
                                             &stats->operation_types) &&
              nmo_cli_record_raw(rec, "\n") &&
              nmo_cli_record_uint(rec, "total_parameters", "Parameters",
                                  (uint64_t)stats->n_parameters) &&
              nmo_cli_record_uint(rec, "total_links", "Links", (uint64_t)stats->n_links) &&
              nmo_cli_record_uint(rec, "total_operations", "Operations",
                                  (uint64_t)stats->n_operations) &&
              nmo_cli_record_uint(rec, "max_tree_depth", "Max tree depth",
                                  (uint64_t)tree_depth_dist.max) &&
              nmo_cli_record_text_fmt(rec, "Tree depth avg/p95", "%.2f / %u",
                                      tree_depth_dist.avg, tree_depth_dist.p95) &&
              nmo_cli_record_text_fmt(rec, "Script sub avg/p95", "%.2f / %u",
                                      script_sub_dist.avg, script_sub_dist.p95) &&
              behavior_stats_add_distribution(rec, "tree_depth", tree_depth_dist) &&
              behavior_stats_add_distribution(rec, "script_sub_behavior_counts",
                                              script_sub_dist) &&
              nmo_cli_record_heading(rec, "Link Delay Distribution") &&
              nmo_cli_record_raw(rec, "\n");

    nmo_cli_record_t *link_delays =
        ok ? nmo_cli_record_object(rec, "link_delay_distribution") : NULL;
    ok = link_delays != NULL &&
         nmo_cli_record_uint(link_delays, "zero_delay", "Zero delay",
                             (uint64_t)stats->link_delay_zero) &&
         nmo_cli_record_uint(link_delays, "next_frame", "Next frame",
                             (uint64_t)stats->link_delay_next_frame) &&
         nmo_cli_record_uint(link_delays, "multi_frame", "Multi frame",
                             (uint64_t)stats->link_delay_multi_frame) &&
         nmo_cli_record_heading(rec, "Broken References") &&
         nmo_cli_record_raw(rec, "\n");

    nmo_cli_record_t *broken =
        ok ? nmo_cli_record_object(rec, "broken_references") : NULL;
    ok = broken != NULL &&
         nmo_cli_record_uint(broken, "behavior_links", "Behavior links",
                             (uint64_t)stats->broken_behavior_links) &&
         nmo_cli_record_uint(broken, "sub_behaviors", "Sub behaviors",
                             (uint64_t)stats->broken_sub_behaviors) &&
         nmo_cmd_behavior_add_interface_diagnostics(rec, document, false);

    if (ok && stats->n_with_interface > 0) {
        ok = nmo_cli_record_heading(rec, "Interface Layout") &&
             nmo_cli_record_raw(rec, "\n");
        nmo_cli_record_t *iface =
            ok ? nmo_cli_record_object(rec, "interface_layout") : NULL;
        ok = iface != NULL &&
             nmo_cli_record_uint(iface, "with_interface_data", "With interface data",
                                 (uint64_t)stats->n_with_interface) &&
             nmo_cli_record_set_text_fmt(iface, "%zu / %zu", stats->n_with_interface,
                                         stats->total_behaviors) &&
             nmo_cli_record_uint(iface, "comments", "Comments",
                                 (uint64_t)stats->n_total_comments) &&
             nmo_cli_record_uint(iface, "folded", "Folded behaviors",
                                 (uint64_t)stats->n_folded) &&
             nmo_cli_record_uint(iface, "routing_points", "Link routing points",
                                 (uint64_t)stats->n_total_routing_points) &&
             nmo_cli_record_uint(iface, "with_snapshot", "With snapshot",
                                 (uint64_t)stats->n_with_snapshot);
    }
    return ok;
}

/* Gather the statistics of c's document into a new record in *out_rec. */
static int behavior_stats_run(nmo_cmd_ctx_t *c, void *user_data,
                              nmo_cli_record_t **out_rec)
{
    (void)user_data;
    *out_rec = NULL;
    if (!c->registry) {
        fprintf(stderr, "Error: Type registry unavailable\n");
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_object_repository_t *repo = nmo_tool_owner_repository(c->document);
    if (!repo) {
        fprintf(stderr, "Error: Failed to get object repository\n");
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }
    if (nmo_tool_owner_ensure_behavior_acceleration(c->document) != NMO_OK) {
        fprintf(stderr, "Error: Failed to build behavior acceleration\n");
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    behavior_stats_data_t stats = {
        .registry = c->registry,
        .bb_reg = nmo_context_get_bb_registry(c->ctx),
        .repo = repo,
    };
    int rc = nmo_core_object_query_run(c, NULL,
                                       behavior_stats_core_visitor, &stats, NULL);
    if (rc != NMO_CLI_EXIT_SUCCESS || stats.oom) {
        behavior_stats_data_free(&stats);
        fprintf(stderr, "Error: Failed to query objects\n");
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    guid_count_list_t *sort_lists[] = {
        &stats.protos, &stats.parameter_types, &stats.operation_types,
    };
    for (size_t i = 0; i < sizeof(sort_lists) / sizeof(sort_lists[0]); i++) {
        if (sort_lists[i]->count > 1) {
            qsort(sort_lists[i]->items, sort_lists[i]->count,
                  sizeof(sort_lists[i]->items[0]), guid_count_cmp_desc);
        }
    }

    /* Compute max tree depth across all scripts */
    uint32_t *tree_depths = NULL;
    if (stats.script_ids.count > 0) {
        tree_depths = (uint32_t *)malloc(stats.script_ids.count * sizeof(*tree_depths));
        if (!tree_depths) {
            behavior_stats_data_free(&stats);
            fprintf(stderr, "Error: Out of memory\n");
            return NMO_CLI_EXIT_INTERNAL_ERROR;
        }
    }
    for (size_t i = 0; i < stats.script_ids.count; i++) {
        tree_depths[i] = compute_tree_depth(repo, c->registry, stats.script_ids.items[i], 0);
    }
    nmo_cli_u32_distribution_t tree_depth_dist =
        compute_u32_distribution(tree_depths, stats.script_ids.count);
    nmo_cli_u32_distribution_t script_sub_dist =
        compute_u32_distribution(stats.script_sub_counts.items, stats.script_sub_counts.count);

    nmo_cli_record_t *rec = nmo_cli_record_new();
    bool ok = rec != NULL &&
              behavior_stats_build(rec, &stats, tree_depth_dist, script_sub_dist,
                                   c->document);
    free(tree_depths);
    behavior_stats_data_free(&stats);
    if (!ok) {
        nmo_cli_record_free(rec);
        fprintf(stderr, "Error: Out of memory\n");
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }
    *out_rec = rec;
    return NMO_CLI_EXIT_SUCCESS;
}

int nmo_cmd_behavior_stats(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    if (global->batch_mode) {
        return nmo_cmd_batch_run_record_files(
            argc, argv, global,
            "nmo --batch behavior stats <file1> <file2> ...",
            "behavior.stats", 22, behavior_stats_run, NULL);
    }

    nmo_cmd_ctx_t c;
    nmo_cmd_ctx_begin_readonly(&c, global);
    int rc = nmo_cmd_ctx_open_without_args(&c, argc, argv, "nmo behavior stats <file>");
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        nmo_cli_record_t *rec = NULL;
        rc = behavior_stats_run(&c, NULL, &rec);
        if (rc == NMO_CLI_EXIT_SUCCESS) {
            rc = nmo_cmd_ctx_emit_record(&c, rec, "behavior.stats", 22, c.colorize);
        }
    }
    return nmo_cmd_ctx_done(&c, rc);
}
