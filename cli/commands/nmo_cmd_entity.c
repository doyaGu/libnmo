/**
 * @file nmo_cmd_entity.c
 * @brief CLI 3D entity command group implementation
 */

#include "nmo_cmd_entity.h"

#include "../nmo_cmd_ctx.h"
#include "../nmo_cmd_core.h"
#include "../nmo_cli_output.h"
#include "../nmo_cli_record.h"
#include "../nmo_cli_write.h"
#include "../nmo_opt.h"
#include "../nmo_tool_common.h"

#include "nmo.h"
#include "core/nmo_parse.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_edit.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_light_schemas.h"
#include "object/builtin/nmo_targetcamera_schemas.h"
#include "object/builtin/nmo_targetlight_schemas.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* ============================================================================
 * Helpers
 * ============================================================================ */

static const char *light_type_str(VXLIGHT_TYPE type) {
    switch (type) {
    case VX_LIGHTPOINT: return "point";
    case VX_LIGHTSPOT:  return "spot";
    case VX_LIGHTDIREC: return "directional";
    case VX_LIGHTPARA:  return "parallel";
    default:            return "unknown";
    }
}

/* RCKCamera tells the two apart by the low bit of the projection type. */
static const char *projection_type_str(uint32_t type) {
    return (type & 1u) != 0u ? "perspective" : "orthographic";
}

/* RGBA colour as "(r, g, b, a)" on both sides. */
static bool entity_record_color_rgba(nmo_cli_record_t *rec, const char *key,
                                     const char *label, const nmo_color_t *color) {
    return nmo_cli_record_str_fmt(rec, key, label, "(%.3f, %.3f, %.3f, %.3f)",
                                  (double)color->r, (double)color->g,
                                  (double)color->b, (double)color->a);
}

static bool entity_record_real4(nmo_cli_record_t *rec, const char *key,
                                const char *label, float value) {
    return nmo_cli_record_real(rec, key, label, (double)value, "%.4f");
}

/* "(r, g, b, a)" or ARGB hex, through the color type's parser. */
static nmo_status_t parse_color_rgba(const nmo_type_registry_t *registry,
                                     const char *text, nmo_color_t *out_color) {
    const nmo_type_descriptor_t *type =
        nmo_type_registry_find_by_guid(registry, CKPGUID_COLOR);
    if (!text || !out_color || !type) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return nmo_type_value_from_string(out_color, type, registry, text);
}

static int entity_list_build_row(const nmo_cmd_ctx_t *c,
                                 nmo_object_t *obj,
                                 nmo_cli_record_t *rec,
                                 void *user_data)
{
    (void)user_data;
    nmo_class_id_t cid = nmo_object_get_class_id(obj);
    const char *name = nmo_object_get_name(obj);

    bool ok = nmo_cli_record_uint(rec, "id", "ID", nmo_object_get_id(obj));
    ok = ok && nmo_cli_record_str_opt(rec, "class", "CLASS",
                                      nmo_core_class_name(c, cid), "-");
    ok = ok && nmo_cli_record_str_dash(rec, "name", "NAME", name);

    const nmo_3dentity_state_t *es =
        (const nmo_3dentity_state_t *)nmo_object_get_state(obj);
    if (es) {
        const double pos[3] = {
            (double)es->world_matrix[12],
            (double)es->world_matrix[13],
            (double)es->world_matrix[14],
        };
        ok = ok && nmo_cli_record_real_list(rec, "position", "POSITION", pos, 3, NULL) &&
             nmo_cli_record_set_text_fmt(rec, "(%.2f, %.2f, %.2f)", pos[0], pos[1], pos[2]);
        nmo_object_id_t mesh_id = nmo_ref_runtime_id(&es->current_mesh);
        ok = ok && nmo_cli_record_ref_opt(rec, "mesh_id", "mesh", "MESH", mesh_id,
                                          nmo_core_object_name(c, mesh_id), "-");
    } else {
        ok = ok && nmo_cli_record_text(rec, "POSITION", "-");
        ok = ok && nmo_cli_record_text(rec, "MESH", "-");
    }
    return ok ? 1 : -1;
}

static const nmo_cli_table_col_t entity_list_columns[] = {
    {"ID",       NMO_CLI_ALIGN_RIGHT, 6,  0},
    {"CLASS",    NMO_CLI_ALIGN_LEFT,  14, 0},
    {"NAME",     NMO_CLI_ALIGN_LEFT,  20, 40},
    {"POSITION", NMO_CLI_ALIGN_LEFT,  24, 0},
    {"MESH",     NMO_CLI_ALIGN_LEFT,  20, 40},
};

/* ============================================================================
 * entity list
 * ============================================================================ */

static int entity_list_parse(nmo_cmd_ctx_t *c, int argc, char **argv,
                             const char **class_filter) {
    static const nmo_opt_def_t opts[] = {
        {"--class", "-c", NMO_OPT_STRING, "Filter by class name (e.g. CKCamera, CKLight)"},
    };
    nmo_opt_val_t vals[1];
    const char *pos[16];
    nmo_opt_result_t r = NMO_OPT_RESULT(vals, pos);
    int rc = nmo_cmd_ctx_parse(c, argc, argv, opts, 1, &r);
    if (rc != NMO_CLI_EXIT_SUCCESS) return rc;

    *class_filter = nmo_opt_str(&vals[0]);
    return NMO_CLI_EXIT_SUCCESS;
}

static int entity_list_run(nmo_cmd_ctx_t *c, const char *class_filter) {
    nmo_object_query_t entity_query = {0};
    nmo_core_query_set_class_id(&entity_query, NMO_CID_3DENTITY, true);

    bool class_filter_is_entity = true;
    if (class_filter != NULL) {
        nmo_core_query_build_options_t query_opts = {
            .class_name = class_filter,
            .include_derived_classes = true,
        };
        int rc = nmo_core_query_build(c, &entity_query, &query_opts);
        if (rc != NMO_CLI_EXIT_SUCCESS) {
            return rc;
        }
        class_filter_is_entity =
            nmo_core_class_derives(c, entity_query.class_id, NMO_CID_3DENTITY);
    }

    const nmo_core_object_list_spec_t spec = {
        .command_name = "entity.list",
        .title_prefix = "3D Entities",
        .array_key = "entities",
        .columns = entity_list_columns,
        .column_count = sizeof(entity_list_columns) / sizeof(entity_list_columns[0]),
        .build_row = entity_list_build_row,
    };
    return nmo_core_run_object_list(
        c, class_filter_is_entity ? &entity_query : NULL, &spec);
}

int nmo_cmd_entity_list(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    nmo_cmd_ctx_t c;
    nmo_cmd_ctx_begin(&c, global);
    const char *class_filter = NULL;
    int rc = entity_list_parse(&c, argc, argv, &class_filter);
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        rc = nmo_cmd_ctx_open(&c);
    }
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        rc = entity_list_run(&c, class_filter);
    }
    return nmo_cmd_ctx_done(&c, rc);
}

/* ============================================================================
 * entity show
 * ============================================================================ */

static const nmo_core_show_selector_spec_t entity_show_spec = {
    .id_short = "-i",
    .id_help = "Entity object ID",
    .name_help = "Entity object name",
    .required_base_class = NMO_CID_3DENTITY,
    .selector_label = "Entity",
    .type_label = "CK3dEntity",
    .in_session_usage = "Usage: entity show [--id <id> | --name <name> | <id>]",
};

/* "\n<Heading> (<count>):\n" plus one "  [i] #id (name)" line per valid reference. */
/* JSON: array of valid ids. Text: heading with the raw count and named lines. */
static bool entity_record_ref_list(const nmo_cmd_ctx_t *c,
                                   nmo_cli_record_t *rec,
                                   const char *key,
                                   const char *heading,
                                   const nmo_ref_t *refs,
                                   uint32_t count)
{
    uint64_t *ids = (uint64_t *)malloc(count * sizeof(uint64_t));
    size_t n = 0;
    bool ok = ids != NULL;

    ok = ok && nmo_cli_record_raw_fmt(rec, "\n%s (%u):\n", heading, count);
    for (uint32_t i = 0; ok && i < count; ++i) {
        const nmo_object_id_t id = nmo_ref_runtime_id(&refs[i]);
        if (id == NMO_OBJECT_ID_NONE) continue;
        ids[n++] = id;
        const char *rn = nmo_core_object_name(c, id);
        ok = (rn && rn[0])
                 ? nmo_cli_record_raw_fmt(rec, "  [%u] #%u (%s)\n", i, id, rn)
                 : nmo_cli_record_raw_fmt(rec, "  [%u] #%u\n", i, id);
    }
    ok = ok && nmo_cli_record_uint_list(rec, key, NULL, ids, n, NULL);
    free(ids);
    return ok;
}

static bool entity_show_build_record(const nmo_cmd_ctx_t *c,
                                     nmo_cli_record_t *rec,
                                     nmo_object_t *obj,
                                     nmo_object_id_t obj_id)
{
    nmo_class_id_t class_id = nmo_object_get_class_id(obj);
    const char *name = nmo_object_get_name(obj);
    const char *class_name = nmo_core_class_name(c, class_id);
    const nmo_3dentity_state_t *es =
        (const nmo_3dentity_state_t *)nmo_object_get_state(obj);
    bool ok = nmo_cli_record_title(rec, "3D Entity Details");
    ok = ok && nmo_cli_record_uint(rec, "id", NULL, obj_id);
    ok = ok && nmo_cli_record_str(rec, "name", NULL, name);
    ok = ok && nmo_cli_record_text_fmt(rec, "ID / Name", "#%u (%s)", obj_id,
                                       (name && name[0]) ? name : "(unnamed)");
    ok = ok && nmo_cli_record_str_opt(rec, "class", NULL, class_name, NULL);
    ok = ok && nmo_cli_record_text_fmt(rec, "Class", "#%u (%s)", class_id,
                                       class_name ? class_name : "-");
    if (!ok) {
        return false;
    }
    if (!es) {
        return nmo_cli_record_null(rec, "state", NULL, NULL) &&
               nmo_cli_record_raw(rec, "\n  (no deserialized state)\n");
    }

    const double pos[3] = {
        (double)es->world_matrix[12],
        (double)es->world_matrix[13],
        (double)es->world_matrix[14],
    };
    ok = nmo_cli_record_real_list(rec, "position", "Position", pos, 3, NULL) &&
         nmo_cli_record_set_text_fmt(rec, "(%.2f, %.2f, %.2f)", pos[0], pos[1], pos[2]);

    double matrix[16];
    for (int mi = 0; mi < 16; ++mi) {
        matrix[mi] = (double)es->world_matrix[mi];
    }
    ok = ok && nmo_cli_record_real_list(rec, "world_matrix", NULL, matrix, 16, NULL);

    ok = ok && nmo_cli_record_uint(rec, "entity_flags", "Entity Flags", es->entity_flags);
    ok = ok && nmo_cli_record_set_text_fmt(rec, "0x%08X", es->entity_flags);
    ok = ok && nmo_cli_record_uint(rec, "moveable_flags", "Moveable Flags",
                                   es->moveable_flags);
    ok = ok && nmo_cli_record_set_text_fmt(rec, "0x%08X", es->moveable_flags);

    nmo_object_id_t mesh_id = nmo_ref_runtime_id(&es->current_mesh);
    ok = ok && nmo_cli_record_ref(rec, "current_mesh_id", "current_mesh",
                                  "Current Mesh", mesh_id, nmo_core_object_name(c, mesh_id),
                                  "(none)");

    if (ok && es->mesh_count > 0 && es->mesh_ids) {
        ok = entity_record_ref_list(c, rec, "mesh_ids", "Meshes",
                                    es->mesh_ids, es->mesh_count);
    }
    if (ok && es->animation_count > 0 && es->animation_ids) {
        ok = entity_record_ref_list(c, rec, "animation_ids", "Animations",
                                    es->animation_ids, es->animation_count);
    }

    nmo_object_id_t parent_id = nmo_ref_runtime_id(&es->parent);
    ok = ok && nmo_cli_record_ref(rec, "parent_id", "parent", "Parent", parent_id,
                                  nmo_core_object_name(c, parent_id), "(none)");

    /* Text-only matrix block (JSON carries it as "world_matrix" above). */
    ok = ok && nmo_cli_record_raw(rec, "\nWorld Matrix:\n");
    for (int row = 0; ok && row < 4; ++row) {
        ok = nmo_cli_record_raw_fmt(rec, "  [%8.4f %8.4f %8.4f %8.4f]\n",
                                    (double)es->world_matrix[row * 4 + 0],
                                    (double)es->world_matrix[row * 4 + 1],
                                    (double)es->world_matrix[row * 4 + 2],
                                    (double)es->world_matrix[row * 4 + 3]);
    }

    if (class_id == NMO_CID_CAMERA || class_id == NMO_CID_TARGETCAMERA) {
        const nmo_camera_state_t *cs =
            (const nmo_camera_state_t *)nmo_object_get_state(obj);
        if (cs) {
            ok = ok && nmo_cli_record_raw(rec, "\nCamera:\n");
            ok = ok && nmo_cli_record_str(rec, "projection_type", "  Projection",
                                          projection_type_str(cs->projection_type));
            ok = ok && nmo_cli_record_real(rec, "fov", "  FOV", (double)cs->fov, NULL);
            ok = ok && nmo_cli_record_set_text_fmt(rec, "%.4f rad (%.1f deg)",
                                                   (double)cs->fov,
                                                   (double)(cs->fov * 180.0f / 3.14159265f));
            ok = ok && entity_record_real4(rec, "orthographic_zoom", "  Ortho Zoom", cs->orthographic_zoom) &&
                 entity_record_real4(rec, "near_plane", "  Near Plane", cs->near_plane) &&
                 entity_record_real4(rec, "far_plane", "  Far Plane", cs->far_plane) &&
                 nmo_cli_record_int(rec, "aspect_width", NULL, cs->aspect_width) &&
                 nmo_cli_record_int(rec, "aspect_height", NULL, cs->aspect_height) &&
                 nmo_cli_record_text_fmt(rec, "  Aspect", "%d:%d",
                                         cs->aspect_width, cs->aspect_height);
        }
    }

    if (class_id == NMO_CID_LIGHT || class_id == NMO_CID_TARGETLIGHT) {
        const nmo_light_state_t *ls =
            (const nmo_light_state_t *)nmo_object_get_state(obj);
        if (ls) {
            ok = ok && nmo_cli_record_raw(rec, "\nLight:\n") &&
                 nmo_cli_record_str(rec, "light_type", "  Type", light_type_str(ls->light_data.type)) &&
                 entity_record_color_rgba(rec, "light_diffuse", "  Diffuse", &ls->light_data.diffuse) &&
                 /* specular and ambient are runtime values of the engine, not
                  * stored in the file; the flags are what the file says. */
                 nmo_cli_record_bool(rec, "light_active", "  Active", (ls->flags & NMO_LIGHT_FLAG_ACTIVE) != 0u) &&
                 nmo_cli_record_bool(rec, "light_specular_flag", "  Specular", (ls->flags & NMO_LIGHT_FLAG_SPECULAR) != 0u) &&
                 entity_record_real4(rec, "light_range", "  Range", ls->light_data.range) &&
                 nmo_cli_record_real(rec, "attenuation0", NULL, (double)ls->light_data.attenuation0, NULL) &&
                 nmo_cli_record_real(rec, "attenuation1", NULL, (double)ls->light_data.attenuation1, NULL) &&
                 nmo_cli_record_real(rec, "attenuation2", NULL, (double)ls->light_data.attenuation2, NULL) &&
                 nmo_cli_record_text_fmt(rec, "  Attenuation", "(%.4f, %.4f, %.4f)",
                                         (double)ls->light_data.attenuation0,
                                         (double)ls->light_data.attenuation1,
                                         (double)ls->light_data.attenuation2);
            if (ls->light_data.type == VX_LIGHTSPOT) {
                ok = ok && entity_record_real4(rec, "light_inner_cone", "  Inner Cone", ls->light_data.inner_spot_cone) &&
                     entity_record_real4(rec, "light_outer_cone", "  Outer Cone", ls->light_data.outer_spot_cone) &&
                     entity_record_real4(rec, "light_falloff", "  Falloff", ls->light_data.falloff);
            }
            ok = ok && entity_record_real4(rec, "light_power", "  Power", ls->light_power);
        }
    }
    return ok;
}

static int entity_show_run(nmo_cmd_ctx_t *ctx, const nmo_core_object_selector_t *selector)
{
    if (ctx == NULL || selector == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    nmo_object_t *obj = NULL;
    nmo_object_id_t obj_id = 0;
    int rc = nmo_core_resolve_one_object(ctx, selector, &obj, &obj_id);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        fprintf(stderr, "Usage: nmo entity show [--id <id> | --name <name> | <id>] <file>\n");
        return rc;
    }

    nmo_cli_record_t *rec = nmo_cli_record_new();
    if (!rec || !entity_show_build_record(ctx, rec, obj, obj_id)) {
        nmo_cli_record_free(rec);
        fprintf(stderr, "Error: Out of memory while describing entity %u\n", obj_id);
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    return nmo_cmd_ctx_emit_record(ctx, rec, "entity.show", 20, ctx->colorize);
}

int nmo_cmd_entity_show(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    nmo_cmd_ctx_t c;
    nmo_cmd_ctx_begin(&c, global);
    nmo_core_object_selector_t selector = {0};
    int rc = nmo_core_parse_show_selector(&c, argc, argv, false, &entity_show_spec, &selector);
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        rc = nmo_cmd_ctx_open(&c);
    }
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        rc = entity_show_run(&c, &selector);
    }
    return nmo_cmd_ctx_done(&c, rc);
}

int nmo_cmd_entity_in_session(nmo_cmd_ctx_t *ctx, int argc, char **argv)
{
    if (!ctx || argc < 1 || !argv || !argv[0]) {
        fprintf(stderr, "Usage: entity list|show ...\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    if (strcmp(argv[0], "list") == 0 || strcmp(argv[0], "ls") == 0) {
        const char *class_filter = NULL;
        int rc = entity_list_parse(ctx, argc, argv, &class_filter);
        if (rc != NMO_CLI_EXIT_SUCCESS) return rc;
        return entity_list_run(ctx, class_filter);
    }
    if (strcmp(argv[0], "show") == 0 || strcmp(argv[0], "s") == 0) {
        nmo_core_object_selector_t selector = {0};
        int rc = nmo_core_parse_show_selector(ctx, argc, argv, true, &entity_show_spec, &selector);
        if (rc != NMO_CLI_EXIT_SUCCESS) return rc;
        return entity_show_run(ctx, &selector);
    }

    fprintf(stderr, "Unsupported entity read action in session: %s\n", argv[0]);
    return NMO_CLI_EXIT_ARG_ERROR;
}

/* ============================================================================
 * entity set-position - Set world_matrix translation through session edit
 * ============================================================================ */

typedef struct entity_set_position_args {
    nmo_core_object_selector_t selector;
    uint32_t object_id;
    float new_x;
    float new_y;
    float new_z;
    float old_x;
    float old_y;
    float old_z;
} entity_set_position_args_t;

typedef struct entity_write_info {
    size_t tail_count;
    nmo_class_id_t required_class;
    const char *selector_label;
    const char *type_label;
    const char *id_help;
    const char *name_help;
    const char *usage;
    const char *command_name;
} entity_write_info_t;

static const entity_write_info_t ENTITY_WRITE_POS = {
    3u, NMO_CID_3DENTITY, "Entity", "CK3dEntity",
    "Entity object ID", "Entity object name",
    "Usage: nmo entity set-position [--id <id> | --name <name> | <id>] <x> <y> <z> <file> -o <output>",
    "entity.set-position",
};
static const entity_write_info_t ENTITY_WRITE_PARENT = {
    1u, NMO_CID_3DENTITY, "Entity", "CK3dEntity",
    "Entity object ID", "Entity object name",
    "Usage: nmo entity set-parent [--id <id> | --name <name> | <id>] <parent-id> <file> -o <output>",
    "entity.set-parent",
};
static const entity_write_info_t ENTITY_WRITE_FIELD_TARGETS[2] = {
    {
        0u, NMO_CID_CAMERA, "Camera", "CKCamera",
        "Camera object ID", "Camera object name",
        "Usage: nmo entity set-camera [--id <id> | --name <name> | <id>] [--fov <f>] [--near <f>] [--far <f>] <file> -o <output>",
        "entity.set-camera",
    },
    {
        0u, NMO_CID_LIGHT, "Light", "CKLight",
        "Light object ID", "Light object name",
        "Usage: nmo entity set-light [--id <id> | --name <name> | <id>] [--diffuse <color>] [--range <f>] <file> -o <output>",
        "entity.set-light",
    },
};

typedef struct entity_write_parsed {
    nmo_cli_global_opts_t global;
    const char *output;
    bool dry_run;
    nmo_core_object_selector_t selector;
    const char *pos_args[16];
    int value_offset;
    const char *file_path;
} entity_write_parsed_t;

static int entity_parse_write_args(
    int argc, char **argv, const nmo_cli_global_opts_t *global,
    const nmo_opt_def_t *extra_opts, size_t extra_count, nmo_opt_val_t *extra_vals,
    const entity_write_info_t *info, entity_write_parsed_t *out)
{
    *out = (entity_write_parsed_t){.global = *global};
    nmo_opt_def_t opts[12];
    nmo_opt_val_t vals[12];
    size_t idx = 0u;
    opts[idx++] = (nmo_opt_def_t)NMO_OPT_DEF_OUTPUT;
    size_t extra_start = idx;
    for (size_t i = 0u; i < extra_count; ++i) opts[idx++] = extra_opts[i];
    size_t dry_idx = idx;
    opts[idx++] = (nmo_opt_def_t)NMO_OPT_DEF_DRY_RUN;
    size_t id_idx = idx;
    opts[idx++] = (nmo_opt_def_t){"--id", NULL, NMO_OPT_UINT, info->id_help};
    size_t name_idx = idx;
    opts[idx++] = (nmo_opt_def_t){"--name", "-n", NMO_OPT_STRING, info->name_help};

    nmo_opt_result_t r = {
        .vals = vals,
        .pos_args = out->pos_args,
        .pos_capacity = sizeof(out->pos_args) / sizeof(out->pos_args[0]),
    };
    if (nmo_cli_parse_args(argc, argv, opts, idx, &r, &out->global) != NMO_CLI_EXIT_SUCCESS)
        return NMO_CLI_EXIT_ARG_ERROR;
    out->output = nmo_opt_str(&vals[0]);
    out->dry_run = nmo_opt_flag(&vals[dry_idx]);
    for (size_t i = 0u; i < extra_count; ++i) extra_vals[i] = vals[extra_start + i];
    return nmo_cli_prepare_write_selector(
        &vals[id_idx], &vals[name_idx], &r, info->tail_count,
        info->required_class, info->selector_label, info->type_label, info->usage,
        &out->selector, &out->value_offset, &out->file_path);
}

static int entity_run_write(
    const entity_write_parsed_t *p,
    const entity_write_info_t *info,
    nmo_cli_write_mutate_fn mutate,
    nmo_cli_write_report_fn report,
    void *args)
{
    const nmo_cli_write_spec_t spec = {
        .command_name = info->command_name,
        .output_required_unless_dry_run = true,
    };
    return nmo_cli_run_write_command(
        p->file_path, p->output, p->dry_run, &p->global, &spec,
        mutate, report, args);
}

static int entity_resolve_write_target(
    nmo_cmd_ctx_t *c,
    const nmo_core_object_selector_t *selector,
    const char *usage,
    nmo_object_t **out_obj,
    uint32_t *out_object_id)
{
    nmo_object_t *obj = NULL;
    nmo_object_id_t object_id = 0;
    int rc = nmo_core_resolve_one_object(c, selector, &obj, &object_id);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        fprintf(stderr, "%s\n", usage);
        return rc;
    }
    *out_obj = obj;
    *out_object_id = object_id;
    return NMO_CLI_EXIT_SUCCESS;
}

static int entity_set_position_mutate(nmo_cmd_ctx_t *c, bool dry_run,
                                      const char *output_path, void *user_data)
{
    (void)output_path;
    entity_set_position_args_t *args = (entity_set_position_args_t *)user_data;
    if (c == NULL || args == NULL) return NMO_CLI_EXIT_ARG_ERROR;

    nmo_object_t *obj = NULL;
    int resolve_rc = entity_resolve_write_target(
        c, &args->selector, ENTITY_WRITE_POS.usage, &obj, &args->object_id);
    if (resolve_rc != NMO_CLI_EXIT_SUCCESS) return resolve_rc;

    nmo_3dentity_state_t *estate = (nmo_3dentity_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            nmo_context_get_type_registry(c->ctx), obj, CKPGUID_3DENTITY);
    if (!estate) {
        fprintf(stderr, "Error: Object #%u has no deserialized state\n", args->object_id);
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_3dentity_get_position(estate, &args->old_x, &args->old_y, &args->old_z);

    float matrix[16];
    memcpy(matrix, estate->world_matrix, sizeof(matrix));
    matrix[12] = args->new_x;
    matrix[13] = args->new_y;
    matrix[14] = args->new_z;
    nmo_document_edit_t *edit = NULL;
    nmo_status_t rc = nmo_document_edit_begin(c->document, "entity set-position", &edit);
    if (rc == NMO_OK) {
        rc = nmo_entity_edit_set_world_matrix(edit, args->object_id, matrix);
    }
    return nmo_cli_write_finish_edit(edit, rc, dry_run, "set position");
}

static int entity_set_position_report(
    nmo_cmd_ctx_t *c,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    entity_set_position_args_t *args = (entity_set_position_args_t *)user_data;
    if (c == NULL || args == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    nmo_field_set_result_t result = {0};
    if (!nmo_field_set_result_add(
            &result, "position",
            nmo_tool_strdup_fmt("(%.4f, %.4f, %.4f)", (double)args->old_x,
                                (double)args->old_y, (double)args->old_z),
            nmo_tool_strdup_fmt("(%.4f, %.4f, %.4f)", (double)args->new_x,
                                (double)args->new_y, (double)args->new_z))) {
        fprintf(stderr, "Error: Out of memory\n");
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }
    nmo_core_field_set_preview(c, "Entity", args->object_id, &result, dry_run);
    int rc = nmo_core_field_set_report(c, "entity.set-position", args->object_id,
                                       &result, dry_run, output_path);
    nmo_field_set_result_free(&result);
    return rc;
}

int nmo_cmd_entity_set_position(int argc, char **argv,
                                const nmo_cli_global_opts_t *global)
{
    entity_write_parsed_t p;
    if (entity_parse_write_args(argc, argv, global, NULL, 0u, NULL,
                                &ENTITY_WRITE_POS, &p) != NMO_CLI_EXIT_SUCCESS) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    float new_x = 0.0f;
    float new_y = 0.0f;
    float new_z = 0.0f;
    if (nmo_parse_f32(p.pos_args[p.value_offset], &new_x) != NMO_OK ||
        nmo_parse_f32(p.pos_args[p.value_offset + 1], &new_y) != NMO_OK ||
        nmo_parse_f32(p.pos_args[p.value_offset + 2], &new_z) != NMO_OK) {
        fprintf(stderr, "Error: Invalid position coordinates\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    entity_set_position_args_t args = {
        .selector = p.selector,
        .new_x = new_x,
        .new_y = new_y,
        .new_z = new_z,
    };
    return entity_run_write(&p, &ENTITY_WRITE_POS,
                            entity_set_position_mutate, entity_set_position_report, &args);
}

/* ============================================================================
 * entity set-parent - Set parent entity through session edit
 * ============================================================================ */

typedef struct entity_set_parent_args {
    nmo_core_object_selector_t selector;
    uint32_t object_id;
    uint32_t parent_id;
} entity_set_parent_args_t;

static int entity_set_parent_mutate(nmo_cmd_ctx_t *c, bool dry_run,
                                    const char *output_path, void *user_data)
{
    (void)output_path;
    entity_set_parent_args_t *args = (entity_set_parent_args_t *)user_data;
    if (c == NULL || args == NULL) return NMO_CLI_EXIT_ARG_ERROR;

    nmo_object_t *obj = NULL;
    int resolve_rc = entity_resolve_write_target(
        c, &args->selector, ENTITY_WRITE_PARENT.usage, &obj, &args->object_id);
    if (resolve_rc != NMO_CLI_EXIT_SUCCESS) return resolve_rc;

    if (args->parent_id != 0) {
        if (args->parent_id == args->object_id) {
            fprintf(stderr, "Error: Cannot parent entity to itself\n");
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        nmo_object_t *parent = nmo_core_find_by_id(c, args->parent_id);
        if (!parent) {
            fprintf(stderr, "Error: Parent object #%u not found\n", args->parent_id);
            return NMO_CLI_EXIT_NOT_FOUND;
        }
    }

    if (!c->is_json) {
        fprintf(c->out, "Entity #%u:\n", args->object_id);
    }

    nmo_document_edit_t *edit = NULL;
    nmo_status_t rc = nmo_document_edit_begin(c->document, "entity set-parent", &edit);
    if (rc == NMO_OK) {
        rc = nmo_entity_edit_set_parent(edit, args->object_id, args->parent_id);
    }
    return nmo_cli_write_finish_edit(edit, rc, dry_run, "set parent");
}

static int entity_set_parent_report(
    nmo_cmd_ctx_t *c,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    entity_set_parent_args_t *args = (entity_set_parent_args_t *)user_data;
    if (c == NULL || args == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    bool saved = !dry_run && output_path != NULL;
    if (!c->is_json) {
        if (saved) {
            fprintf(c->out, "Saved to: %s\n", output_path);
        }
        return NMO_CLI_EXIT_SUCCESS;
    }

    nmo_cli_record_t *rec = nmo_cli_record_new();
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "id", NULL, args->object_id) &&
              nmo_cli_record_uint(rec, "parent_id", NULL, args->parent_id) &&
              nmo_cli_record_bool(rec, "dry_run", NULL, dry_run) &&
              (!saved || nmo_cli_record_str(rec, "output", NULL, output_path));
    if (!ok) {
        nmo_cli_record_free(rec);
        rec = NULL;
    }
    return nmo_cmd_ctx_emit_record(c, rec, "entity.set-parent", 0, c->colorize);
}

int nmo_cmd_entity_set_parent(int argc, char **argv,
                              const nmo_cli_global_opts_t *global)
{
    entity_write_parsed_t p;
    if (entity_parse_write_args(argc, argv, global, NULL, 0u, NULL,
                                &ENTITY_WRITE_PARENT, &p) != NMO_CLI_EXIT_SUCCESS) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    const char *parent_id_str = p.pos_args[p.value_offset];
    uint32_t parent_id;
    if (!nmo_tool_parse_u32(parent_id_str, &parent_id)) {
        fprintf(stderr, "Error: Invalid parent ID '%s'\n", parent_id_str);
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    entity_set_parent_args_t args = {
        .selector = p.selector,
        .parent_id = parent_id,
    };
    return entity_run_write(&p, &ENTITY_WRITE_PARENT,
                            entity_set_parent_mutate, entity_set_parent_report, &args);
}

/* ============================================================================
 * entity set-camera - Set camera fields (fov, near, far)
 * ============================================================================ */

typedef enum entity_field_target {
    ENTITY_FIELD_TARGET_CAMERA,
    ENTITY_FIELD_TARGET_LIGHT,
} entity_field_target_t;

typedef struct entity_set_fields_args {
    nmo_core_object_selector_t selector;
    uint32_t object_id;
    entity_field_target_t target;
    nmo_field_set_entry_t entries[3];
    size_t entry_count;
    nmo_field_set_result_t result;
} entity_set_fields_args_t;

static int entity_add_change(entity_set_fields_args_t *args, const char *field,
                             char *old_value, char *new_value)
{
    if (!nmo_field_set_result_add(&args->result, field, old_value, new_value)) {
        fprintf(stderr, "Error: Out of memory\n");
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }
    return NMO_CLI_EXIT_SUCCESS;
}

static int entity_apply_camera_fields(entity_set_fields_args_t *args,
                                      const nmo_camera_state_t *camera,
                                      nmo_entity_camera_settings_t *settings)
{
    settings->fov = camera->fov;
    settings->near_plane = camera->near_plane;
    settings->far_plane = camera->far_plane;
    for (size_t i = 0; i < args->entry_count; ++i) {
        const char *field = args->entries[i].field_name;
        const char *value = args->entries[i].value_str;
        float parsed;
        float *target = NULL;
        if (strcmp(field, "fov") == 0) {
            target = &settings->fov;
        } else if (strcmp(field, "near_plane") == 0) {
            target = &settings->near_plane;
        } else if (strcmp(field, "far_plane") == 0) {
            target = &settings->far_plane;
        }
        if (target == NULL || nmo_parse_f32(value, &parsed) != NMO_OK) {
            fprintf(stderr, "Error: Failed to set '%s' = '%s'\n", field, value);
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        float old_value = *target;
        *target = parsed;
        int rc = entity_add_change(args, field,
                                   nmo_tool_strdup_fmt("%.9g", old_value),
                                   nmo_tool_strdup_fmt("%.9g", parsed));
        if (rc != NMO_CLI_EXIT_SUCCESS) {
            return rc;
        }
    }
    return NMO_CLI_EXIT_SUCCESS;
}

static int entity_apply_light_fields(const nmo_cmd_ctx_t *c,
                                     entity_set_fields_args_t *args,
                                     const nmo_light_state_t *light,
                                     nmo_entity_light_settings_t *settings)
{
    nmo_color_t diffuse = light->light_data.diffuse;
    settings->range = light->light_data.range;
    settings->type = light->light_data.type;
    for (size_t i = 0; i < args->entry_count; ++i) {
        const char *field = args->entries[i].field_name;
        const char *value = args->entries[i].value_str;
        char *old_text;
        char *new_text;
        if (strcmp(field, "diffuse_color") == 0) {
            nmo_color_t parsed;
            if (parse_color_rgba(c->registry, value, &parsed) != NMO_OK) {
                fprintf(stderr, "Error: Failed to set '%s' = '%s'\n", field, value);
                return NMO_CLI_EXIT_ARG_ERROR;
            }
            old_text = nmo_tool_strdup_fmt("0x%08X", nmo_color_to_argb32_opaque(&diffuse));
            new_text = nmo_tool_strdup_fmt("0x%08X", nmo_color_to_argb32_opaque(&parsed));
            diffuse = parsed;
        } else if (strcmp(field, "range") == 0) {
            float parsed;
            if (nmo_parse_f32(value, &parsed) != NMO_OK) {
                fprintf(stderr, "Error: Failed to set '%s' = '%s'\n", field, value);
                return NMO_CLI_EXIT_ARG_ERROR;
            }
            old_text = nmo_tool_strdup_fmt("%.9g", settings->range);
            new_text = nmo_tool_strdup_fmt("%.9g", parsed);
            settings->range = parsed;
        } else {
            fprintf(stderr, "Error: Unsupported light field '%s'\n", field);
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        int rc = entity_add_change(args, field, old_text, new_text);
        if (rc != NMO_CLI_EXIT_SUCCESS) {
            return rc;
        }
    }
    settings->diffuse[0] = diffuse.r;
    settings->diffuse[1] = diffuse.g;
    settings->diffuse[2] = diffuse.b;
    settings->diffuse[3] = diffuse.a;
    return NMO_CLI_EXIT_SUCCESS;
}

static int entity_set_fields_mutate(
    nmo_cmd_ctx_t *c,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    (void)output_path;
    entity_set_fields_args_t *args = (entity_set_fields_args_t *)user_data;
    if (c == NULL || args == NULL || args->entry_count == 0) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    const entity_write_info_t *info = &ENTITY_WRITE_FIELD_TARGETS[args->target];
    nmo_object_t *obj = NULL;
    int resolve_rc = entity_resolve_write_target(
        c, &args->selector, info->usage, &obj, &args->object_id);
    if (resolve_rc != NMO_CLI_EXIT_SUCCESS) return resolve_rc;

    nmo_class_id_t class_id = nmo_object_get_class_id(obj);
    void *state = nmo_object_get_state(obj);
    if (state == NULL) {
        fprintf(stderr, "Error: Object #%u has no typed state\n", args->object_id);
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    const char *label = (args->target == ENTITY_FIELD_TARGET_CAMERA) ? "Camera" : "Light";
    bool class_ok = (args->target == ENTITY_FIELD_TARGET_CAMERA)
        ? (class_id == NMO_CID_CAMERA || class_id == NMO_CID_TARGETCAMERA)
        : (class_id == NMO_CID_LIGHT || class_id == NMO_CID_TARGETLIGHT);
    if (!class_ok) {
        fprintf(stderr,
                args->target == ENTITY_FIELD_TARGET_CAMERA
                    ? "Error: Object #%u is not a CKCamera or CKTargetCamera (class %u)\n"
                    : "Error: Object #%u is not a CKLight or CKTargetLight (class %u)\n",
                args->object_id, class_id);
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    nmo_entity_camera_settings_t camera_settings;
    nmo_entity_light_settings_t light_settings;
    int rc;
    if (args->target == ENTITY_FIELD_TARGET_CAMERA) {
        const nmo_camera_state_t *camera =
            (class_id == NMO_CID_TARGETCAMERA)
                ? &((const nmo_targetcamera_state_t *)state)->base
                : (const nmo_camera_state_t *)state;
        rc = entity_apply_camera_fields(args, camera, &camera_settings);
    } else {
        const nmo_light_state_t *light =
            (class_id == NMO_CID_TARGETLIGHT)
                ? &((const nmo_targetlight_state_t *)state)->base
                : (const nmo_light_state_t *)state;
        rc = entity_apply_light_fields(c, args, light, &light_settings);
    }
    nmo_core_field_set_preview(c, label, args->object_id, &args->result, dry_run);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }

    nmo_document_edit_t *edit = NULL;
    nmo_status_t status = nmo_document_edit_begin(
        c->document,
        args->target == ENTITY_FIELD_TARGET_CAMERA ? "entity set-camera"
                                                   : "entity set-light",
        &edit);
    if (status == NMO_OK) {
        status = args->target == ENTITY_FIELD_TARGET_CAMERA
            ? nmo_entity_edit_set_camera_settings(edit, args->object_id, &camera_settings)
            : nmo_entity_edit_set_light_settings(edit, args->object_id, &light_settings);
    }
    return nmo_cli_write_finish_edit(
        edit, status, dry_run,
        args->target == ENTITY_FIELD_TARGET_CAMERA ? "set camera fields"
                                                   : "set light fields");
}

static int entity_set_fields_report(
    nmo_cmd_ctx_t *c,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    entity_set_fields_args_t *args = (entity_set_fields_args_t *)user_data;
    if (c == NULL || args == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    return nmo_core_field_set_report(
        c,
        args->target == ENTITY_FIELD_TARGET_CAMERA ? "entity.set-camera"
                                                   : "entity.set-light",
        args->object_id, &args->result, dry_run, output_path);
}

static int entity_cmd_set_fields(int argc, char **argv,
                                 const nmo_cli_global_opts_t *global,
                                 entity_field_target_t target)
{
    static const nmo_opt_def_t camera_opts[] = {
        {"--fov",  NULL, NMO_OPT_STRING, "Field of view (radians)"},
        {"--near", NULL, NMO_OPT_STRING, "Near clipping plane"},
        {"--far",  NULL, NMO_OPT_STRING, "Far clipping plane"},
    };
    static const char *const camera_fields[] = {"fov", "near_plane", "far_plane"};
    static const nmo_opt_def_t light_opts[] = {
        {"--diffuse", NULL, NMO_OPT_STRING, "Diffuse color (ARGB hex or (r, g, b, a))"},
        {"--range",   NULL, NMO_OPT_STRING, "Light range"},
    };
    static const char *const light_fields[] = {"diffuse_color", "range"};

    const bool is_camera = (target == ENTITY_FIELD_TARGET_CAMERA);
    const entity_write_info_t *info = &ENTITY_WRITE_FIELD_TARGETS[target];
    nmo_opt_val_t extra_vals[3];
    entity_write_parsed_t p;
    if (entity_parse_write_args(
            argc, argv, global,
            is_camera ? camera_opts : light_opts, is_camera ? 3u : 2u, extra_vals,
            info, &p) != NMO_CLI_EXIT_SUCCESS) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    entity_set_fields_args_t args = {.selector = p.selector, .target = target};
    const char *const *fields = is_camera ? camera_fields : light_fields;
    for (size_t i = 0u; i < (is_camera ? 3u : 2u); ++i) {
        if (extra_vals[i].present) {
            args.entries[args.entry_count++] =
                (nmo_field_set_entry_t){fields[i], extra_vals[i].val.str};
        }
    }
    if (args.entry_count == 0u) {
        fprintf(stderr, "%s\n", is_camera
            ? "Error: No camera properties specified. Use --fov, --near, or --far"
            : "Error: No light properties specified. Use --diffuse or --range");
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    int rc = entity_run_write(&p, info, entity_set_fields_mutate, entity_set_fields_report, &args);
    nmo_field_set_result_free(&args.result);
    return rc;
}

int nmo_cmd_entity_set_camera(int argc, char **argv,
                              const nmo_cli_global_opts_t *global)
{
    return entity_cmd_set_fields(argc, argv, global, ENTITY_FIELD_TARGET_CAMERA);
}

int nmo_cmd_entity_set_light(int argc, char **argv,
                             const nmo_cli_global_opts_t *global)
{
    return entity_cmd_set_fields(argc, argv, global, ENTITY_FIELD_TARGET_LIGHT);
}
