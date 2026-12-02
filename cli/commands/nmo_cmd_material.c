/**
 * @file nmo_cmd_material.c
 * @brief CLI material command group implementation
 */

#include "nmo_cmd_material.h"

#include "../nmo_cmd_ctx.h"
#include "../nmo_cmd_core.h"
#include "../nmo_cli_output.h"
#include "../nmo_cli_record.h"
#include "../nmo_cli_write.h"
#include "../nmo_opt.h"
#include "../nmo_tool_common.h"

#include "nmo.h"
#include "object/nmo_class_ids.h"
#include "object/builtin/nmo_material_schemas.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Helpers
 * ============================================================================ */

static uint32_t count_texture_refs(const nmo_material_state_t *state) {
    uint32_t n = 0;
    for (size_t i = 0; i < 4; ++i) {
        if (nmo_material_texture_id(state, i) != 0) ++n;
    }
    return n;
}

static int material_list_build_row(const nmo_cmd_ctx_t *c,
                                   nmo_object_t *obj,
                                   nmo_cli_record_t *rec,
                                   void *user_data)
{
    (void)c;
    (void)user_data;
    const char *name = nmo_object_get_name(obj);
    bool ok = nmo_cli_record_uint(rec, "id", "ID", nmo_object_get_id(obj));
    ok = ok && nmo_cli_record_str_dash(rec, "name", "NAME", name);

    const nmo_material_state_t *ms =
        (const nmo_material_state_t *)nmo_object_get_state(obj);
    if (ms) {
        ok = ok && nmo_cli_record_hex32(rec, "diffuse", "DIFFUSE", nmo_material_color_argb(&ms->diffuse));
        ok = ok && nmo_cli_record_uint(rec, "texture_count", "TEXTURES",
                                       count_texture_refs(ms));
    } else {
        ok = ok && nmo_cli_record_text(rec, "DIFFUSE", "-");
        ok = ok && nmo_cli_record_text(rec, "TEXTURES", "-");
    }
    return ok ? 1 : -1;
}

static const nmo_cli_table_col_t material_list_columns[] = {
    {"ID",       NMO_CLI_ALIGN_RIGHT, 6,  0},
    {"NAME",     NMO_CLI_ALIGN_LEFT,  24, 50},
    {"DIFFUSE",  NMO_CLI_ALIGN_LEFT,  12, 0},
    {"TEXTURES", NMO_CLI_ALIGN_RIGHT, 8,  0},
};

static const nmo_core_object_list_spec_t material_list_spec = {
    .command_name = "material.list",
    .title_prefix = "Materials",
    .array_key = "materials",
    .columns = material_list_columns,
    .column_count = sizeof(material_list_columns) / sizeof(material_list_columns[0]),
    .build_row = material_list_build_row,
};

static int material_list_run(nmo_cmd_ctx_t *c) {
    nmo_object_query_t query = {0};
    nmo_core_query_set_class_id(&query, NMO_CID_MATERIAL, false);
    return nmo_core_run_object_list(c, &query, &material_list_spec);
}

/* ============================================================================
 * material list
 * ============================================================================ */

int nmo_cmd_material_list(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    nmo_object_query_t query = {0};
    nmo_core_query_set_class_id(&query, NMO_CID_MATERIAL, false);
    return nmo_core_cmd_object_list(argc, argv, global, "nmo material list <file>",
                                    &query, &material_list_spec);
}

/* ============================================================================
 * material show
 * ============================================================================ */

typedef struct material_show_args {
    nmo_core_object_selector_t selector;
} material_show_args_t;

static int material_show_parse(nmo_cmd_ctx_t *c,
                               int argc,
                               char **argv,
                               bool in_session,
                               material_show_args_t *args) {
    static const nmo_core_show_selector_spec_t spec = {
        .id_short = "-i",
        .id_help = "Material object ID",
        .name_help = "Material object name",
        .required_base_class = NMO_CID_MATERIAL,
        .selector_label = "Material",
        .type_label = "CKMaterial",
        .in_session_usage = "Usage: material show [--id <id> | --name <name> | <id>]",
    };
    return nmo_core_parse_show_selector(c, argc, argv, in_session, &spec,
                                        &args->selector);
}

/* Color as "0x%08X" in JSON and "0x%08X  (r, g, b, a)" in text. */
static bool material_record_color(nmo_cli_record_t *rec, const char *key,
                                  const char *label, uint32_t argb)
{
    unsigned a = (argb >> 24) & 0xFFu;
    unsigned r = (argb >> 16) & 0xFFu;
    unsigned g = (argb >> 8) & 0xFFu;
    unsigned b = argb & 0xFFu;
    return nmo_cli_record_hex32(rec, key, label, argb) &&
           nmo_cli_record_set_text_fmt(rec, "0x%08X  (%u, %u, %u, %u)", argb, r, g, b, a);
}

static bool material_show_build_record(const nmo_cmd_ctx_t *c,
                                       nmo_cli_record_t *rec,
                                       nmo_object_id_t obj_id,
                                       const char *name,
                                       const nmo_material_state_t *ms)
{
    bool ok = nmo_cli_record_title(rec, "Material Details");
    ok = ok && nmo_cli_record_uint(rec, "id", NULL, obj_id);
    ok = ok && nmo_cli_record_str(rec, "name", NULL, name);
    ok = ok && nmo_cli_record_text_fmt(rec, "ID / Name", "#%u (%s)", obj_id,
                                       (name && name[0]) ? name : "(unnamed)");
    if (!ok) {
        return false;
    }
    if (!ms) {
        return nmo_cli_record_null(rec, "state", NULL, NULL) &&
               nmo_cli_record_raw(rec, "\n  (no deserialized state)\n");
    }

    ok = material_record_color(rec, "diffuse_color", "Diffuse", nmo_material_color_argb(&ms->diffuse));
    ok = ok && material_record_color(rec, "ambient_color", "Ambient", nmo_material_color_argb(&ms->ambient));
    ok = ok && material_record_color(rec, "specular_color", "Specular", nmo_material_color_argb(&ms->specular));
    ok = ok && material_record_color(rec, "emissive_color", "Emissive", nmo_material_color_argb(&ms->emissive));
    ok = ok && nmo_cli_record_real(rec, "specular_power", "Specular Power",
                                   (double)ms->power, "%.4f");

    nmo_cli_record_array_t *textures = nmo_cli_record_array(rec, "textures", NULL);
    ok = ok && textures != NULL &&
         nmo_cli_record_array_set_heading(textures, "Textures:") &&
         nmo_cli_record_array_set_empty_text(textures, "  (none)");
    for (int ti = 0; ok && ti < 4; ++ti) {
        const nmo_object_id_t texture_id = nmo_material_texture_id(ms, (size_t)ti);
        if (!texture_id) {
            continue;
        }
        const char *tn = nmo_core_object_name(c, texture_id);
        nmo_cli_record_t *entry = nmo_cli_record_new();
        ok = entry != NULL &&
             nmo_cli_record_uint(entry, "slot", NULL, (uint64_t)ti) &&
             nmo_cli_record_ref(entry, "id", "name", NULL, texture_id, tn, NULL) &&
             ((tn && tn[0])
                  ? nmo_cli_record_set_summary_fmt(entry, "  [%d] #%u (%s)", ti, texture_id, tn)
                  : nmo_cli_record_set_summary_fmt(entry, "  [%d] #%u", ti, texture_id)) &&
             nmo_cli_record_array_add(textures, entry);
    }

    ok = ok && nmo_cli_record_hex32(rec, "packed_modes", "Packed Modes", nmo_material_packed_modes(ms));
    ok = ok && nmo_cli_record_hex32(rec, "packed_flags", "Packed Flags", nmo_material_packed_flags(ms));
    if (ms->has_effect) {
        ok = ok && nmo_cli_record_uint(rec, "effect", "Effect", ms->effect);
    }
    return ok;
}

static int material_show_run(nmo_cmd_ctx_t *c, const material_show_args_t *args) {
    nmo_object_t *obj = NULL;
    nmo_object_id_t obj_id = 0;
    int rc = nmo_core_resolve_one_object(c, &args->selector, &obj, &obj_id);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        fprintf(stderr, "Usage: nmo material show [--id <id> | --name <name> | <id>] <file>\n");
        return rc;
    }

    const char *name = nmo_object_get_name(obj);
    const nmo_material_state_t *ms =
        (const nmo_material_state_t *)nmo_object_get_state(obj);

    nmo_cli_record_t *rec = nmo_cli_record_new();
    if (!rec || !material_show_build_record(c, rec, obj_id, name, ms)) {
        nmo_cli_record_free(rec);
        fprintf(stderr, "Error: Out of memory while describing material %u\n", obj_id);
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    return nmo_cmd_ctx_emit_record(c, rec, "material.show", 20, c->colorize);
}

int nmo_cmd_material_show(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    nmo_cmd_ctx_t c;
    nmo_cmd_ctx_begin(&c, global);
    material_show_args_t args;
    int rc = material_show_parse(&c, argc, argv, false, &args);
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        rc = nmo_cmd_ctx_open(&c);
    }
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        rc = material_show_run(&c, &args);
    }
    return nmo_cmd_ctx_done(&c, rc);
}

int nmo_cmd_material_in_session(nmo_cmd_ctx_t *ctx, int argc, char **argv)
{
    if (!ctx || argc < 1 || !argv || !argv[0]) {
        fprintf(stderr, "Usage: material list|show ...\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    if (strcmp(argv[0], "list") == 0 || strcmp(argv[0], "ls") == 0) {
        return material_list_run(ctx);
    }
    if (strcmp(argv[0], "show") == 0 || strcmp(argv[0], "s") == 0) {
        material_show_args_t args;
        int rc = material_show_parse(ctx, argc, argv, true, &args);
        if (rc != NMO_CLI_EXIT_SUCCESS) return rc;
        return material_show_run(ctx, &args);
    }

    fprintf(stderr, "Unsupported material read action in session: %s\n", argv[0]);
    return NMO_CLI_EXIT_ARG_ERROR;
}

/* ============================================================================
 * material set
 * ============================================================================ */

typedef struct material_set_args {
    nmo_core_object_selector_t selector;
    nmo_object_id_t object_id;
    nmo_field_set_entry_t entries[5];
    size_t entry_count;
    char *colors[5]; /* the rounded color text each color entry points at */
    nmo_field_set_result_t result;
} material_set_args_t;

/* Rounds each color entry to the ARGB bytes a file stores, each channel to the nearest byte as this
   command always wrote it; the save then writes those bytes back unchanged. An entry that is no color
   keeps its text, for the field set to report. */
static int material_round_colors(nmo_cmd_ctx_t *c, material_set_args_t *args)
{
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(c->registry, CKPGUID_COLOR);
    for (size_t i = 0; i < args->entry_count; i++) {
        nmo_field_set_entry_t *entry = &args->entries[i];
        if (strcmp(entry->field_name, "power") == 0) continue;
        nmo_color_t color;
        if (type == NULL || type->size != sizeof(color) ||
            nmo_type_value_from_string(&color, type, c->registry, entry->value_str) != NMO_OK) {
            continue;
        }
        args->colors[i] = nmo_tool_strdup_fmt("0x%08X", (unsigned)nmo_color_to_argb32(&color));
        if (args->colors[i] == NULL) return NMO_CLI_EXIT_INTERNAL_ERROR;
        entry->value_str = args->colors[i];
    }
    return NMO_CLI_EXIT_SUCCESS;
}

static int material_set_mutate(
    nmo_cmd_ctx_t *c,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    (void)output_path;
    material_set_args_t *args = (material_set_args_t *)user_data;
    if (c == NULL || args == NULL || args->entry_count == 0) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    nmo_object_t *obj = NULL;
    nmo_object_id_t object_id = 0;
    int rc = nmo_core_resolve_one_object(c, &args->selector, &obj, &object_id);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        fprintf(stderr, "Usage: nmo material set [--id <id> | --name <name> | <id>] [options] <file> -o <output>\n");
        return rc;
    }
    args->object_id = object_id;

    rc = material_round_colors(c, args);
    if (rc != NMO_CLI_EXIT_SUCCESS) return rc;
    rc = nmo_core_set_fields(
        c,
        args->object_id,
        args->entries,
        args->entry_count,
        dry_run,
        &args->result);
    nmo_core_field_set_preview(c, "Material", args->object_id, &args->result,
                               dry_run);
    return rc;
}

static int material_set_report(
    nmo_cmd_ctx_t *c,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    material_set_args_t *args = (material_set_args_t *)user_data;
    if (c == NULL || args == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    return nmo_core_field_set_report(c, "material.set", args->object_id,
                                     &args->result, dry_run, output_path);
}

int nmo_cmd_material_set(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    static const nmo_opt_def_t opts[] = {
        NMO_OPT_DEF_OUTPUT,
        {"--diffuse",  NULL, NMO_OPT_STRING, "Diffuse color (ARGB hex)"},
        {"--ambient",  NULL, NMO_OPT_STRING, "Ambient color (ARGB hex)"},
        {"--specular", NULL, NMO_OPT_STRING, "Specular color (ARGB hex)"},
        {"--emissive", NULL, NMO_OPT_STRING, "Emissive color (ARGB hex)"},
        {"--power",    NULL, NMO_OPT_STRING, "Specular power (float)"},
        NMO_OPT_DEF_DRY_RUN,
        {"--id",       NULL, NMO_OPT_UINT,   "Material object ID"},
        {"--name",     "-n", NMO_OPT_STRING, "Material object name"},
    };
    enum { OPT_OUTPUT, OPT_DIFFUSE, OPT_AMBIENT, OPT_SPECULAR,
           OPT_EMISSIVE, OPT_POWER, OPT_DRYRUN, OPT_ID, OPT_NAME, OPT_COUNT };

    nmo_cli_global_opts_t local_global = *global;
    nmo_opt_val_t vals[OPT_COUNT];
    const char *pos[16];
    nmo_opt_result_t r = NMO_OPT_RESULT(vals, pos);
    if (nmo_cli_parse_args(argc, argv, opts, OPT_COUNT, &r, &local_global) != NMO_CLI_EXIT_SUCCESS)
        return NMO_CLI_EXIT_ARG_ERROR;

    const char *output = nmo_opt_str(&vals[OPT_OUTPUT]);
    bool dry_run = nmo_opt_flag(&vals[OPT_DRYRUN]);

    nmo_core_object_selector_t selector = {0};
    const char *file_path = NULL;
    if (nmo_cli_prepare_write_selector(
            &vals[OPT_ID], &vals[OPT_NAME], &r, 0u,
            NMO_CID_MATERIAL, "Material", "CKMaterial",
            "Usage: nmo material set [--id <id> | --name <name> | <id>] [options] <file> -o <output>",
            &selector, NULL, &file_path) != NMO_CLI_EXIT_SUCCESS) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    /* Build field entries from provided options */
    material_set_args_t args = {
        .selector = selector,
        .entry_count = 0,
    };

    if (vals[OPT_DIFFUSE].present)
        args.entries[args.entry_count++] =
            (nmo_field_set_entry_t){"diffuse", vals[OPT_DIFFUSE].val.str};
    if (vals[OPT_AMBIENT].present)
        args.entries[args.entry_count++] =
            (nmo_field_set_entry_t){"ambient", vals[OPT_AMBIENT].val.str};
    if (vals[OPT_SPECULAR].present)
        args.entries[args.entry_count++] =
            (nmo_field_set_entry_t){"specular", vals[OPT_SPECULAR].val.str};
    if (vals[OPT_EMISSIVE].present)
        args.entries[args.entry_count++] =
            (nmo_field_set_entry_t){"emissive", vals[OPT_EMISSIVE].val.str};
    if (vals[OPT_POWER].present)
        args.entries[args.entry_count++] =
            (nmo_field_set_entry_t){"power", vals[OPT_POWER].val.str};

    if (args.entry_count == 0) {
        fprintf(stderr, "Error: No properties specified. Use --diffuse, --ambient, --specular, --emissive, or --power\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    const nmo_cli_write_spec_t spec = {
        .command_name = "material.set",
        .output_required_unless_dry_run = true,
    };
    int rc = nmo_cli_run_write_command(
        file_path,
        output,
        dry_run,
        &local_global,
        &spec,
        material_set_mutate,
        material_set_report,
        &args);
    nmo_field_set_result_free(&args.result);
    for (size_t i = 0; i < 5; i++) free(args.colors[i]);
    return rc;
}
