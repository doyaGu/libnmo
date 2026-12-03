/**
 * @file nmo_cmd_texture.c
 * @brief CLI texture command group implementation
 */

#include "nmo_cmd_texture.h"
#include "nmo_cmd_object_internal.h"

#include "../nmo_cmd_ctx.h"
#include "../nmo_cmd_core.h"
#include "../nmo_cli_write.h"
#include "../nmo_cli_output.h"
#include "../nmo_cli_record.h"
#include "../nmo_cli_sort.h"
#include "../nmo_opt.h"
#include "../nmo_tool_common.h"

#include "nmo.h"
#include "object/nmo_asset_edit.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_object_repository.h"
#include "object/builtin/nmo_texture_schemas.h"
#include "format/nmo_stb_adapter.h"
#include "format/nmo_image.h"
#include "core/nmo_arena.h"
#include "document/nmo_document_save.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>

/* ============================================================================
 * Helpers
 * ============================================================================ */

static const char *bitmap_kind_str(CKTEXTURE_BITMAP_KIND kind) {
    switch (kind) {
    case CKTEXTURE_BITMAP_READER:  return "reader";
    case CKTEXTURE_BITMAP_RAW:     return "raw";
    case CKTEXTURE_BITMAP_BITMAP2: return "bitmap2";
    case CKTEXTURE_BITMAP_NONE:    return "none";
    default:                       return "unknown";
    }
}

/* The save options are the enumeration CK_TEXTURE_SAVEOPTIONS, not a mask. */
static const char *save_options_str(uint32_t opts) {
    switch (opts) {
    case NMO_CKTEXTURE_EXTERNAL:            return "external";
    case NMO_CKTEXTURE_IMAGEFORMAT:         return "imageformat";
    case NMO_CKTEXTURE_USEGLOBAL:           return "use_global";
    case NMO_CKTEXTURE_INCLUDEORIGINALFILE: return "include_original";
    default:                                return "rawdata";
    }
}

/* A texture is external when it keeps only file names and embeds no bitmap.
 * The save option does not say so: CKTEXTURE_USEGLOBAL and the others choose
 * what a later save writes, while the slots say what this file holds. */
static bool is_external_texture(const nmo_texture_state_t *ts) {
    return ts->bitmap_kind == CKTEXTURE_BITMAP_NONE &&
           ts->has_slot_filenames && ts->slot_count > 0u;
}

static const char *format_label(const nmo_texture_state_t *ts) {
    return is_external_texture(ts) ? "(external)" : bitmap_kind_str(ts->bitmap_kind);
}

/**
 * Output file name for a texture: "<name>_<id>.<ext>" with /\\:*?"<>| and
 * control characters replaced by '_', or "texture_<id>.<ext>" when unnamed.
 * malloc'd to the exact length; NULL on OOM.
 */
static char *tex_filename_dup(const char *name, nmo_object_id_t id, const char *ext) {
    if (!name || !name[0]) {
        return nmo_tool_strdup_fmt("texture_%u.%s", id, ext);
    }
    char *safe = nmo_tool_sanitize_filename_dup(name, id);
    char *fname = safe ? nmo_tool_strdup_fmt("%s_%u.%s", safe, id, ext) : NULL;
    free(safe);
    return fname;
}

static void texture_display_dimensions(const nmo_texture_state_t *ts,
                                       int32_t *out_width,
                                       int32_t *out_height) {
    int32_t width = 0;
    int32_t height = 0;
    if (ts != NULL) {
        width = ts->reader_width;
        height = ts->reader_height;
        if ((width <= 0 || height <= 0) &&
            ts->bitmap_kind == CKTEXTURE_BITMAP_RAW &&
            ts->raw_slots != NULL &&
            ts->slot_count > 0) {
            width = ts->raw_slots[0].width;
            height = ts->raw_slots[0].height;
        }
        if ((width <= 0 || height <= 0) &&
            ts->user_mipmaps != NULL &&
            ts->user_mipmap_count > 0) {
            width = ts->user_mipmaps[0].width;
            height = ts->user_mipmaps[0].height;
        }
    }
    if (out_width != NULL) {
        *out_width = width;
    }
    if (out_height != NULL) {
        *out_height = height;
    }
}

static void resolve_output_format(const char *name,
                                  nmo_bitmap_format_t *out_fmt,
                                  const char **out_ext) {
    static const struct {
        const char *name;
        const char *ext;
        nmo_bitmap_format_t fmt;
    } map[] = {
        {"png",  "png", NMO_BITMAP_FORMAT_PNG},
        {"bmp",  "bmp", NMO_BITMAP_FORMAT_BMP},
        {"tga",  "tga", NMO_BITMAP_FORMAT_TGA},
        {"jpg",  "jpg", NMO_BITMAP_FORMAT_JPG},
        {"jpeg", "jpg", NMO_BITMAP_FORMAT_JPG},
    };
    *out_fmt = NMO_BITMAP_FORMAT_PNG;
    *out_ext = "png";
    for (size_t i = 0; name && i < sizeof(map) / sizeof(map[0]); ++i) {
        if (nmo_tool_streq_ci(name, map[i].name)) {
            *out_fmt = map[i].fmt;
            *out_ext = map[i].ext;
            return;
        }
    }
}

/* One texture row. JSON key order and text column order differ historically
 * (name is second in JSON, last in text), so name is added twice. */
static bool texture_list_build_record(nmo_object_t *obj, nmo_cli_record_t *rec)
{
    const char *name = nmo_object_get_name(obj);
    bool ok = nmo_cli_record_uint(rec, "id", "ID", nmo_object_get_id(obj));
    ok = ok && nmo_cli_record_str_opt(rec, "name", NULL, name, NULL);

    nmo_chunk_t *chunk = nmo_object_get_chunk(obj);
    if (chunk) {
        ok = ok && nmo_cli_record_uint(rec, "size", "SIZE",
                                       (uint64_t)nmo_chunk_get_data_size(chunk));
    } else {
        ok = ok && nmo_cli_record_text(rec, "SIZE", "-");
    }

    const nmo_texture_state_t *ts =
        (const nmo_texture_state_t *)nmo_object_get_state(obj);
    if (ts) {
        int32_t width = 0;
        int32_t height = 0;
        texture_display_dimensions(ts, &width, &height);
        ok = ok && nmo_cli_record_int(rec, "width", NULL, width);
        ok = ok && nmo_cli_record_int(rec, "height", NULL, height);
        ok = ok && ((width > 0 && height > 0)
                        ? nmo_cli_record_text_fmt(rec, "DIMS", "%dx%d", width, height)
                        : nmo_cli_record_text(rec, "DIMS", "-"));
        ok = ok && nmo_cli_record_str(rec, "bitmap_kind", NULL,
                                      bitmap_kind_str(ts->bitmap_kind));
        ok = ok && nmo_cli_record_text(rec, "FORMAT", format_label(ts));
        ok = ok && nmo_cli_record_uint(rec, "slot_count", "SLOTS", ts->slot_count);
        ok = ok && nmo_cli_record_bool(rec, "is_external", NULL, is_external_texture(ts));
    } else {
        ok = ok && nmo_cli_record_text(rec, "DIMS", "-");
        ok = ok && nmo_cli_record_text(rec, "FORMAT", "-");
        ok = ok && nmo_cli_record_text(rec, "SLOTS", "-");
    }
    ok = ok && nmo_cli_record_text(rec, "NAME", (name && name[0]) ? name : "-");
    return ok;
}

/* ============================================================================
 * texture list
 * ============================================================================ */

int nmo_cmd_texture_list(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    static const nmo_opt_def_t opts[] = {
        {"--sort",    "-s", NMO_OPT_STRING, "Sort by: id, name, size"},
        {"--top",     "-t", NMO_OPT_UINT,   "Show only top N textures"},
        {"--reverse", "-r", NMO_OPT_FLAG,   "Reverse sort order"},
    };
    nmo_opt_val_t vals[3];
    const char *pos[16];
    nmo_opt_result_t r = NMO_OPT_RESULT(vals, pos);
    nmo_cmd_ctx_t c;
    nmo_cmd_ctx_begin(&c, global);
    int rc = nmo_cmd_ctx_parse_and_open(&c, argc, argv, opts, 3, &r);
    if (rc) return nmo_cmd_ctx_done(&c, rc);

    const char *sort_by = nmo_opt_str(&vals[0]);
    uint32_t top_n = nmo_opt_uint_or(&vals[1], 0);
    bool reverse = vals[2].val.flag;

    /* Collect texture objects */
    nmo_object_query_t query = {0};
    nmo_core_query_set_class_id(&query, NMO_CID_TEXTURE, true);

    nmo_core_object_vec_t tl = {0};
    nmo_core_iter_result_t iter_result = {0};
    nmo_core_object_query_collect(&c, &query, &tl, &iter_result);

    /* Sort if requested */
    if (sort_by && tl.count > 1) {
        nmo_cli_sort_key_t sk = nmo_cli_parse_sort_key(sort_by);
        if (sk != NMO_CLI_SORT_NAME && sk != NMO_CLI_SORT_SIZE) {
            sk = NMO_CLI_SORT_ID;
        }
        nmo_cli_object_sort_opts_t sort_opts = {
            .key = sk,
            .reverse = reverse,
            .case_insensitive_name = true,
            .stable = true,
        };
        nmo_cli_sort_objects(tl.objects, tl.count, &sort_opts);
    }

    size_t display_count = tl.count;
    if (top_n > 0 && (size_t)top_n < display_count) {
        display_count = (size_t)top_n;
    }

    static const nmo_cli_table_col_t columns[] = {
        {"ID",     NMO_CLI_ALIGN_RIGHT, 5,  0},
        {"SIZE",   NMO_CLI_ALIGN_RIGHT, 8,  0},
        {"DIMS",   NMO_CLI_ALIGN_LEFT,  11, 0},
        {"FORMAT", NMO_CLI_ALIGN_LEFT,  10, 0},
        {"SLOTS",  NMO_CLI_ALIGN_RIGHT, 5,  0},
        {"NAME",   NMO_CLI_ALIGN_LEFT,  20, 50},
    };

    nmo_cli_record_t *rec = nmo_cli_record_new();
    nmo_cli_record_uint(rec, "count", NULL, (uint64_t)display_count);
    nmo_cli_record_uint(rec, "total", NULL, (uint64_t)tl.count);
    if (display_count < tl.count) {
        nmo_cli_record_raw_fmt(rec, "Textures: %zu (of %zu total)\n\n",
                               display_count, tl.count);
    } else {
        nmo_cli_record_raw_fmt(rec, "Textures: %zu\n\n", display_count);
    }
    nmo_cli_record_array_t *arr = nmo_cli_record_array(rec, "textures", NULL);
    nmo_cli_record_array_set_table(arr, columns, sizeof(columns) / sizeof(columns[0]));

    for (size_t i = 0; i < display_count; ++i) {
        nmo_cli_record_t *item = nmo_cli_record_new();
        if (item) {
            nmo_cli_record_array_add(
                texture_list_build_record(tl.objects[i], item) ? arr : NULL, item);
        }
    }

    nmo_core_object_vec_free(&tl);
    rc = nmo_cmd_ctx_emit_record(&c, rec, "texture.list", 0, c.colorize);
    return nmo_cmd_ctx_done(&c, rc);
}

static bool texture_record_yes_no(nmo_cli_record_t *rec, const char *key,
                                  const char *label, bool value)
{
    return nmo_cli_record_bool(rec, key, label, value) &&
           nmo_cli_record_set_text(rec, value ? "yes" : "no");
}

/* Per-slot details: JSON "slots" array, text "Slots:" block. */
static bool texture_record_slots(nmo_cli_record_t *rec, const nmo_texture_state_t *ts)
{
    nmo_cli_record_array_t *slots = nmo_cli_record_array(rec, "slots", NULL);
    bool ok = slots != NULL;
    if (ok && ts->slot_count > 0) {
        ok = nmo_cli_record_raw(rec, "\nSlots:\n");
    }
    for (uint32_t i = 0; ok && i < ts->slot_count; ++i) {
        nmo_cli_record_t *slot = nmo_cli_record_new();
        ok = slot != NULL && nmo_cli_record_uint(slot, "index", NULL, i) &&
             nmo_cli_record_raw_fmt(rec, "  Slot %u:\n", i);
        if (!ok) {
            nmo_cli_record_free(slot);
            break;
        }
        switch (ts->bitmap_kind) {
        case CKTEXTURE_BITMAP_READER:
            if (ts->reader_slots) {
                const nmo_texture_reader_slot_t *rs = &ts->reader_slots[i];
                ok = nmo_cli_record_str(slot, "type", NULL, "reader") &&
                     nmo_cli_record_uint(slot, "data_size", NULL, rs->data_size) &&
                     nmo_cli_record_uint(slot, "format_type", NULL, rs->format_type) &&
                     nmo_cli_record_uint(slot, "extension", NULL, rs->extension) &&
                     nmo_cli_record_raw_fmt(rec,
                                         "    type:       reader\n"
                                         "    data_size:  %u\n"
                                         "    format:     %u\n"
                                         "    extension:  %u\n",
                                         rs->data_size, rs->format_type, rs->extension);
                if (ok && rs->alpha_plane_size > 0) {
                    ok = nmo_cli_record_uint(slot, "alpha_plane_size", NULL,
                                             rs->alpha_plane_size) &&
                         nmo_cli_record_raw_fmt(rec,
                                             "    alpha_size: %u\n", rs->alpha_plane_size);
                }
            }
            break;
        case CKTEXTURE_BITMAP_RAW:
            if (ts->raw_slots) {
                const nmo_texture_raw_slot_t *rs = &ts->raw_slots[i];
                ok = nmo_cli_record_str(slot, "type", NULL, "raw") &&
                     nmo_cli_record_int(slot, "width", NULL, rs->width) &&
                     nmo_cli_record_int(slot, "height", NULL, rs->height) &&
                     nmo_cli_record_int(slot, "bits_per_pixel", NULL, rs->bits_per_pixel);
                ok = ok && nmo_cli_record_hex32(slot, "red_mask", NULL, rs->red_mask) &&
                     nmo_cli_record_hex32(slot, "green_mask", NULL, rs->green_mask) &&
                     nmo_cli_record_hex32(slot, "blue_mask", NULL, rs->blue_mask) &&
                     nmo_cli_record_hex32(slot, "alpha_mask", NULL, rs->alpha_mask);
                ok = ok && nmo_cli_record_uint(slot, "red_size", NULL, rs->red_size) &&
                     nmo_cli_record_uint(slot, "green_size", NULL, rs->green_size) &&
                     nmo_cli_record_uint(slot, "blue_size", NULL, rs->blue_size) &&
                     nmo_cli_record_uint(slot, "alpha_size", NULL, rs->alpha_size);
                ok = ok && nmo_cli_record_raw_fmt(rec,
                        "    type:       raw\n"
                        "    dims:       %dx%d @ %d bpp\n"
                        "    masks:      R=0x%08X G=0x%08X B=0x%08X A=0x%08X\n"
                        "    channels:   R=%u G=%u B=%u A=%u bytes\n",
                        rs->width, rs->height, rs->bits_per_pixel,
                        rs->red_mask, rs->green_mask, rs->blue_mask, rs->alpha_mask,
                        rs->red_size, rs->green_size, rs->blue_size, rs->alpha_size);
            }
            break;
        case CKTEXTURE_BITMAP_BITMAP2:
            if (ts->bitmap2_slots) {
                const nmo_texture_bitmap2_slot_t *bs = &ts->bitmap2_slots[i];
                ok = nmo_cli_record_str(slot, "type", NULL, "bitmap2") &&
                     nmo_cli_record_uint(slot, "buffer_size", NULL, bs->buffer_size) &&
                     nmo_cli_record_raw_fmt(rec,
                                         "    type:       bitmap2\n"
                                         "    buf_size:   %u\n", bs->buffer_size);
            }
            break;
        default:
            ok = nmo_cli_record_str(slot, "type", NULL, "none") &&
                 nmo_cli_record_raw_fmt(rec, "    type:       none\n");
            break;
        }
        ok = nmo_cli_record_array_add(slots, slot) && ok;
    }
    return ok;
}

static bool texture_show_build_record(const nmo_cmd_ctx_t *c,
                                      nmo_cli_record_t *rec,
                                      nmo_object_id_t object_id,
                                      nmo_class_id_t class_id,
                                      const char *name,
                                      const nmo_texture_state_t *ts)
{
    const char *class_name = nmo_core_class_name(c, class_id);

    bool ok = nmo_cli_record_uint(rec, "id", NULL, object_id);
    ok = ok && nmo_cli_record_str_opt(rec, "name", NULL, name, NULL);
    ok = ok && nmo_cli_record_text_fmt(rec, "ID / Name", "#%u (%s)", object_id,
                                       (name && name[0]) ? name : "(unnamed)");
    ok = ok && nmo_cli_record_uint(rec, "class_id", NULL, class_id);
    ok = ok && nmo_cli_record_str_opt(rec, "class_name", NULL, class_name, NULL);
    ok = ok && nmo_cli_record_text_fmt(rec, "Class", "#%u (%s)", class_id,
                                       class_name ? class_name : "-");
    if (!ok) {
        return false;
    }
    if (!ts) {
        return nmo_cli_record_null(rec, "state", NULL, NULL);
    }

    /* Only a reader texture has the dimensions in the state; a raw texture
     * has them in its first slot. */
    int32_t shown_width = ts->reader_width;
    int32_t shown_height = ts->reader_height;
    int32_t shown_bpp = ts->reader_bpp;
    if (ts->bitmap_kind == CKTEXTURE_BITMAP_RAW && ts->raw_slots != NULL &&
        ts->slot_count > 0u) {
        shown_width = ts->raw_slots[0].width;
        shown_height = ts->raw_slots[0].height;
        shown_bpp = ts->raw_slots[0].bits_per_pixel;
    }
    ok = nmo_cli_record_int(rec, "reader_width", NULL, ts->reader_width);
    ok = ok && nmo_cli_record_int(rec, "reader_height", NULL, ts->reader_height);
    ok = ok && ((shown_width > 0 && shown_height > 0)
                    ? nmo_cli_record_text_fmt(rec, "Dimensions", "%dx%d",
                                              shown_width, shown_height)
                    : nmo_cli_record_text(rec, "Dimensions", "-"));
    ok = ok && nmo_cli_record_int(rec, "reader_bpp", NULL, ts->reader_bpp);
    ok = ok && nmo_cli_record_text_fmt(rec, "BPP", "%d", shown_bpp);
    ok = ok && nmo_cli_record_str(rec, "bitmap_kind", "Bitmap Kind",
                                  bitmap_kind_str(ts->bitmap_kind));
    ok = ok && nmo_cli_record_uint(rec, "slot_count", NULL, ts->slot_count);
    ok = ok && nmo_cli_record_str(rec, "save_options", "Save Options",
                                  save_options_str(ts->save_options));
    ok = ok && nmo_cli_record_uint(rec, "save_options_raw", NULL, ts->save_options);
    ok = ok && nmo_cli_record_text_fmt(rec, "Slot Count", "%u", ts->slot_count);
    ok = ok && nmo_cli_record_uint(rec, "mipmap_level", "Mipmap Level", ts->mipmap_level);
    ok = ok && texture_record_yes_no(rec, "is_transparent", "Transparent",
                                     ts->is_transparent != 0);
    ok = ok && texture_record_yes_no(rec, "is_cubemap", "Cubemap", ts->is_cubemap != 0);
    ok = ok && texture_record_yes_no(rec, "is_external", "External",
                                     is_external_texture(ts));

    if (ts->has_desired_video_format) {
        ok = ok && nmo_cli_record_uint(rec, "desired_video_format", "Video Format",
                                       ts->desired_video_format);
    }
    if (ts->has_transparent_color) {
        ok = ok && nmo_cli_record_hex32(rec, "transparent_color", "Transp. Color",
                                        ts->transparent_color);
    }
    if (ts->has_current_slot) {
        ok = ok && nmo_cli_record_int(rec, "current_slot", "Current Slot", ts->current_slot);
    }
    if (ts->has_pick_threshold) {
        ok = ok && nmo_cli_record_int(rec, "pick_threshold", "Pick Threshold",
                                      ts->pick_threshold);
    }
    if (ts->has_movie_filename && ts->movie_filename) {
        ok = ok && nmo_cli_record_str(rec, "movie_filename", "Movie File", ts->movie_filename);
    }

    if (ok && ts->has_slot_filenames && ts->slot_filenames) {
        ok = nmo_cli_record_raw(rec, "\nSlot Filenames:\n");
        for (uint32_t i = 0; ok && i < ts->slot_count; ++i) {
            ok = nmo_cli_record_raw_fmt(rec, "  [%u] %s\n", i,
                                     ts->slot_filenames[i] ? ts->slot_filenames[i] : "(null)");
        }
        ok = ok && nmo_cli_record_str_list(rec, "slot_filenames", NULL,
                                           (const char *const *)ts->slot_filenames,
                                           ts->slot_count, NULL);
    }

    ok = ok && texture_record_slots(rec, ts);
    return ok;
}

/* ============================================================================
 * texture show
 * ============================================================================ */

int nmo_cmd_texture_show(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    static const nmo_core_show_selector_spec_t spec = {
        .id_help = "Texture object ID",
        .name_help = "Texture object name",
        .required_base_class = NMO_CID_TEXTURE,
        .selector_label = "Texture",
        .type_label = "CKTexture",
    };
    nmo_cmd_ctx_t c;
    nmo_cmd_ctx_begin(&c, global);
    nmo_core_object_selector_t selector = {0};
    int rc = nmo_core_parse_show_selector(&c, argc, argv, false, &spec, &selector);
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        rc = nmo_cmd_ctx_open(&c);
    }
    if (rc) return nmo_cmd_ctx_done(&c, rc);

    nmo_object_t *obj = NULL;
    nmo_object_id_t object_id = 0;
    rc = nmo_core_resolve_one_object(&c, &selector, &obj, &object_id);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        fprintf(stderr, "Usage: nmo texture show [--id <id> | --name <name> | <id>] <file>\n");
        return nmo_cmd_ctx_done(&c, rc);
    }

    nmo_class_id_t class_id = nmo_object_get_class_id(obj);
    const char *name = nmo_object_get_name(obj);
    const nmo_texture_state_t *ts =
        (const nmo_texture_state_t *)nmo_object_get_state(obj);

    nmo_cli_record_t *rec = nmo_cli_record_new();
    if (!rec || !nmo_cli_record_title(rec, "Texture Details") ||
        !texture_show_build_record(&c, rec, object_id, class_id, name, ts)) {
        nmo_cli_record_free(rec);
        fprintf(stderr, "Error: Out of memory while describing texture %u\n", object_id);
        return nmo_cmd_ctx_done(&c, NMO_CLI_EXIT_INTERNAL_ERROR);
    }
    if (!ts) {
        nmo_cli_record_raw(rec, "\n  (no deserialized state)\n");
    }

    rc = nmo_cmd_ctx_emit_record(&c, rec, "texture.show", 18, c.colorize);
    return nmo_cmd_ctx_done(&c, rc);
}

/* ============================================================================
 * texture extract
 * ============================================================================ */

typedef struct texture_extract_args {
    const char *out_dir;
    bool has_id;
    uint32_t id;
    const char *name_pat;
    nmo_bitmap_format_t out_format;
    const char *ext;
    uint32_t quality;
    bool overwrite;
} texture_extract_args_t;

static int texture_extract_parse(nmo_cmd_ctx_t *c, int argc, char **argv,
                                 bool expect_file_operand,
                                 texture_extract_args_t *args,
                                 const char *usage) {
    memset(args, 0, sizeof(*args));

    static const nmo_opt_def_t opts[] = {
        {"--out-dir",   "-d", NMO_OPT_STRING, "Output directory"},
        {"--id",        NULL,  NMO_OPT_UINT,   "Extract single texture by ID"},
        {"--name",      "-n", NMO_OPT_STRING, "Filter by name wildcard"},
        {"--format",    "-f", NMO_OPT_STRING, "Output format: png, bmp, tga, jpg (default: png)"},
        {"--quality",   "-q", NMO_OPT_UINT,   "JPEG quality (1-100, default: 90)"},
        {"--overwrite", NULL,  NMO_OPT_FLAG,   "Overwrite existing files"},
    };
    nmo_opt_val_t vals[6];
    const char *pos[16];
    nmo_opt_result_t r = NMO_OPT_RESULT(vals, pos);
    int rc = nmo_cmd_ctx_parse(c, argc, argv, opts, 6, &r);
    if (rc != NMO_CLI_EXIT_SUCCESS) return rc;

    if (!expect_file_operand && r.pos_count != 0) {
        fprintf(stderr, "Error: Unexpected argument '%s'\n", r.pos_args[0]);
        fprintf(stderr, "Usage: %s\n", usage);
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    args->out_dir = nmo_opt_str(&vals[0]);
    args->has_id = vals[1].present;
    args->id = nmo_opt_uint_or(&vals[1], 0);
    args->name_pat = nmo_opt_str(&vals[2]);
    const char *fmt_str   = nmo_opt_str(&vals[3]);
    args->quality = nmo_opt_uint_or(&vals[4], 90);
    args->overwrite = nmo_opt_flag(&vals[5]);

    if (!args->out_dir || !*args->out_dir) {
        fprintf(stderr, "Error: Missing --out-dir\n");
        fprintf(stderr, "Usage: %s\n", usage);
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    resolve_output_format(fmt_str, &args->out_format, &args->ext);

    if (args->quality < 1) args->quality = 1;
    if (args->quality > 100) args->quality = 100;

    return NMO_CLI_EXIT_SUCCESS;
}

/* Start an extract entry holding the id, name and (when known) output path. */
static nmo_cli_record_t *texture_extract_entry_new(nmo_object_id_t id,
                                                   const char *name,
                                                   const char *path)
{
    nmo_cli_record_t *e = nmo_cli_record_new();
    nmo_cli_record_uint(e, "id", NULL, id);
    nmo_cli_record_str(e, "name", NULL, name ? name : "");
    if (path) {
        nmo_cli_record_str(e, "path", NULL, path);
    }
    return e;
}

static void texture_extract_entry_status(nmo_cli_record_t *e, const char *status,
                                         const char *reason)
{
    nmo_cli_record_str(e, "status", NULL, status);
    nmo_cli_record_str(e, "reason", NULL, reason);
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 7, 8)))
#endif
static void texture_extract_push_status(
    nmo_core_record_list_t *list,
    nmo_object_id_t id,
    const char *name,
    const char *path,
    const char *status,
    const char *reason,
    const char *summary_fmt,
    ...)
{
    nmo_cli_record_t *e = texture_extract_entry_new(id, name, path);
    if (!e) {
        nmo_core_record_list_push(list, NULL, false);
        return;
    }
    texture_extract_entry_status(e, status, reason);
    char summary[512];
    va_list ap;
    va_start(ap, summary_fmt);
    vsnprintf(summary, sizeof(summary), summary_fmt, ap);
    va_end(ap);
    nmo_cli_record_set_summary_fmt(e, "%s", summary);
    nmo_core_record_list_push(list, e, true);
}

static int texture_extract_exec(nmo_cmd_ctx_t *c, int argc, char **argv,
                                bool expect_file) {
    texture_extract_args_t args;
    const char *usage = expect_file
        ? "nmo texture extract --out-dir <dir> [options] <file>"
        : "texture extract --out-dir <dir> [options]";
    int rc = texture_extract_parse(c, argc, argv, expect_file, &args, usage);
    if (rc == NMO_CLI_EXIT_SUCCESS && expect_file) {
        rc = nmo_cmd_ctx_open(c);
    }
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }

    if (!nmo_tool_ensure_directory_logged(args.out_dir, "Failed to create directory")) {
        return NMO_CLI_EXIT_IO_ERROR;
    }

    /* Collect textures */
    nmo_object_query_t query = {0};
    nmo_core_query_set_class_id(&query, NMO_CID_TEXTURE, true);
    if (args.has_id) {
        nmo_core_query_set_object_id(&query, args.id);
    }
    if (args.name_pat) {
        nmo_core_query_set_name_wildcard(&query, args.name_pat);
    }

    nmo_core_object_vec_t tl = {0};
    nmo_core_iter_result_t iter_result = {0};
    nmo_core_object_query_collect(c, &query, &tl, &iter_result);

    if (tl.count == 0) {
        if (args.has_id) {
            fprintf(stderr, "Error: Texture %u not found\n", args.id);
        } else {
            fprintf(stderr, "No textures found\n");
        }
        nmo_core_object_vec_free(&tl);
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    nmo_arena_t *arena = nmo_tool_owner_arena(c->document);

    uint32_t extracted = 0;
    uint32_t skipped = 0;
    uint32_t warnings = 0;
    nmo_core_record_list_t entry_list = {0};

    for (size_t ti = 0; ti < tl.count; ++ti) {
        nmo_object_t *obj = tl.objects[ti];
        nmo_object_id_t id = nmo_object_get_id(obj);
        const char *name = nmo_object_get_name(obj);
        const char *label = (name && name[0]) ? name : "(unnamed)";

        const nmo_texture_state_t *ts =
            (const nmo_texture_state_t *)nmo_object_get_state(obj);

        /* No state? */
        if (!ts) {
            skipped++;
            texture_extract_push_status(&entry_list, id, name, NULL, "skip", "no_state",
                                        "  [SKIP] %u %s -> no state", id, label);
            continue;
        }

        /* External textures */
        if (ts->bitmap_kind == CKTEXTURE_BITMAP_NONE && is_external_texture(ts)) {
            skipped++;
            texture_extract_push_status(&entry_list, id, name, NULL, "skip", "external",
                                        "  [SKIP] %u %s -> external texture", id, label);
            continue;
        }

        /* No slots */
        if (ts->slot_count == 0) {
            skipped++;
            texture_extract_push_status(&entry_list, id, name, NULL, "skip", "no_slots",
                                        "  [SKIP] %u %s -> no slots", id, label);
            continue;
        }

        /* Decode slot 0 (primary) */
        nmo_texture_image_t image = {0};
        const char *skip_reason = NULL;
        (void)nmo_texture_decode_slot(ts, 0u, arena, &image, &skip_reason);
        uint8_t *pixels = image.rgba;
        int w = image.width, h = image.height, ch = 4;

        if (!pixels || w <= 0 || h <= 0) {
            if (!skip_reason) skip_reason = "decode_failed";
            warnings++;
            texture_extract_push_status(&entry_list, id, name, NULL, "warn", skip_reason,
                                        "  [WARN] %u %s -> %s", id, label, skip_reason);
            continue;
        }

        /* Encode to output format */
        size_t out_size = 0;
        uint8_t *encoded = nmo_stbi_write_to_memory(
            arena, args.out_format, w, h, ch, pixels, (int)args.quality, &out_size);

        if (!encoded || out_size == 0) {
            warnings++;
            texture_extract_push_status(&entry_list, id, name, NULL, "warn", "encode_failed",
                                        "  [WARN] %u %s -> encode failed", id, label);
            continue;
        }

        /* Write to file */
        char *fname = tex_filename_dup(name, id, args.ext);
        char *path = fname ? nmo_tool_join_path(args.out_dir, fname) : NULL;
        if (!path) {
            free(fname);
            warnings++;
            continue;
        }

        if (!args.overwrite && nmo_tool_file_exists(path)) {
            skipped++;
            texture_extract_push_status(&entry_list, id, name, path, "skip", "exists",
                                        "  [SKIP] %u %s -> exists (use --overwrite)", id, label);
            free(path);
            free(fname);
            continue;
        }

        FILE *fp = fopen(path, "wb");
        if (!fp) {
            warnings++;
            texture_extract_push_status(&entry_list, id, name, path, "warn", "open_failed",
                                        "  [WARN] %u %s -> open failed (%s)", id, label, strerror(errno));
            free(path);
            free(fname);
            continue;
        }

        size_t written = fwrite(encoded, 1, out_size, fp);
        fclose(fp);

        if (written != out_size) {
            warnings++;
            texture_extract_push_status(&entry_list, id, name, path, "warn", "write_failed",
                                        "  [WARN] %u %s -> write failed", id, label);
            free(path);
            free(fname);
            continue;
        }

        extracted++;
        nmo_cli_record_t *e = texture_extract_entry_new(id, name, path);
        nmo_cli_record_int(e, "width", NULL, w);
        nmo_cli_record_int(e, "height", NULL, h);
        nmo_cli_record_uint(e, "file_size", NULL, (uint64_t)out_size);
        nmo_cli_record_str(e, "status", NULL, "ok");
        nmo_cli_record_set_summary_fmt(e, "  [OK]   %u %s -> %s (%dx%d, %zu bytes)",
                                       id, label, fname, w, h, out_size);
        nmo_core_record_list_push(&entry_list, e, e != NULL);
        free(path);
        free(fname);
    }

    nmo_core_object_vec_free(&tl);
    if (entry_list.out_of_memory) {
        nmo_core_record_list_free(&entry_list);
        fprintf(stderr, "Error: Out of memory\n");
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    int exit_code = (warnings > 0 && extracted == 0)
        ? NMO_CLI_EXIT_IO_ERROR : NMO_CLI_EXIT_SUCCESS;

    nmo_cli_record_t *rec = nmo_cli_record_new();
    nmo_cli_record_str(rec, "out_dir", NULL, args.out_dir);
    nmo_cli_record_str(rec, "format", NULL, args.ext);
    nmo_cli_record_raw_fmt(rec, "Extracting textures to: %s (format: %s)\n",
                           args.out_dir, args.ext);
    nmo_cli_record_uint(rec, "extracted", NULL, extracted);
    nmo_cli_record_uint(rec, "skipped", NULL, skipped);
    nmo_cli_record_uint(rec, "warnings", NULL, warnings);
    nmo_cli_record_array_t *arr = nmo_cli_record_array(rec, "entries", NULL);
    nmo_cli_record_array_omit_heading(arr);
    for (size_t k = 0; k < entry_list.count; ++k) {
        nmo_cli_record_array_add(arr, entry_list.items[k]);
    }
    free(entry_list.items);
    nmo_cli_record_raw_fmt(rec, "\nExtracted: %u, Skipped: %u, Warnings: %u\n",
                           extracted, skipped, warnings);

    int emit_rc = nmo_cmd_ctx_emit_record(c, rec, "texture.extract", 0, false);
    return emit_rc != NMO_CLI_EXIT_SUCCESS ? emit_rc : exit_code;
}

int nmo_cmd_texture_extract(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    nmo_cmd_ctx_t c;
    nmo_cmd_ctx_begin(&c, global);
    int rc = texture_extract_exec(&c, argc, argv, true);
    return nmo_cmd_ctx_done(&c, rc);
}

int nmo_cmd_texture_in_session(nmo_cmd_ctx_t *ctx, int argc, char **argv)
{
    if (!ctx || argc < 1 || !argv || !argv[0]) {
        fprintf(stderr, "Usage: texture list|show|extract ...\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    if (strcmp(argv[0], "list") == 0 || strcmp(argv[0], "ls") == 0) {
        return nmo_cmd_object_list_class_in_session(ctx, argc, argv, "CKTexture");
    }
    if (strcmp(argv[0], "show") == 0 || strcmp(argv[0], "s") == 0) {
        return nmo_cmd_object_show_class_in_session(
            ctx, argc, argv, NMO_CID_TEXTURE, "CKTexture");
    }
    if (strcmp(argv[0], "extract") == 0 || strcmp(argv[0], "x") == 0) {
        return texture_extract_exec(ctx, argc, argv, false);
    }

    fprintf(stderr, "Unsupported texture read action in session: %s\n", argv[0]);
    return NMO_CLI_EXIT_ARG_ERROR;
}

/* ============================================================================
 * texture replace
 * ============================================================================ */

int nmo_cmd_texture_replace(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    static const nmo_opt_def_t opts[] = {
        {"--file",    "-f", NMO_OPT_STRING, "Image file to load"},
        NMO_OPT_DEF_WRITE_OUTPUT,
        NMO_OPT_DEF_DRY_RUN,
        {"--id",      NULL,  NMO_OPT_UINT,   "Texture object ID"},
        {"--name",    "-n", NMO_OPT_STRING, "Texture object name"},
    };
    enum { OPT_FILE, OPT_OUTPUT, OPT_DRYRUN, OPT_ID, OPT_NAME, OPT_COUNT };

    nmo_cli_global_opts_t local_global = *global;
    nmo_opt_val_t vals[OPT_COUNT];
    const char *pos[16];
    nmo_opt_result_t r = NMO_OPT_RESULT(vals, pos);
    if (nmo_cli_parse_args(argc, argv, opts, OPT_COUNT, &r, &local_global) != NMO_CLI_EXIT_SUCCESS)
        return NMO_CLI_EXIT_ARG_ERROR;

    const char *image_path  = nmo_opt_str(&vals[OPT_FILE]);
    const char *output_path = nmo_opt_str(&vals[OPT_OUTPUT]);
    bool dry_run            = nmo_opt_flag(&vals[OPT_DRYRUN]);
    static const char *const usage =
        "Usage: nmo texture replace [--id <id> | --name <name> | <id>] --file <image> <nmo-file> -o <output>";

    const char *file_path = NULL;
    nmo_core_object_selector_t selector;
    int rc = nmo_cli_prepare_write_selector(
        &vals[OPT_ID], &vals[OPT_NAME], &r, 0u, NMO_CID_TEXTURE,
        "Texture", "CKTexture", usage, &selector, NULL, &file_path);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }
    if (!image_path) {
        fprintf(stderr, "Error: --file is required\n%s\n", usage);
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    if (!dry_run && !output_path) {
        nmo_cli_print_missing_output(&local_global, "-o/--output is required (or use --dry-run)");
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    /* Read image file from disk */
    uint8_t *img_data = NULL;
    size_t img_file_size = 0;
    rc = nmo_tool_read_file_logged(image_path, 256u * 1024u * 1024u, false, false,
                                   "image file", &img_data, &img_file_size);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }

    /* Open session */
    nmo_cmd_ctx_t c;
    rc = nmo_cli_write_init_ctx(&c, file_path, &local_global);
    if (rc) { free(img_data); return rc; }

    nmo_arena_t *arena = nmo_tool_owner_arena(c.document);

    /* Decode image via stb_image (force RGBA) */
    int img_w = 0, img_h = 0, img_ch = 0;
    uint8_t *pixels = nmo_stbi_load_from_memory(
        arena, img_data, (int)img_file_size, &img_w, &img_h, &img_ch, 4);
    free(img_data);

    if (!pixels || img_w <= 0 || img_h <= 0) {
        fprintf(stderr, "Error: Failed to decode image '%s'\n", image_path);
        return nmo_cmd_ctx_done(&c, NMO_CLI_EXIT_IO_ERROR);
    }

    nmo_object_t *obj = NULL;
    nmo_object_id_t object_id = 0;
    rc = nmo_core_resolve_one_object(&c, &selector, &obj, &object_id);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        fprintf(stderr, "%s\n", usage);
        return nmo_cmd_ctx_done(&c, rc);
    }

    nmo_texture_state_t *ts =
        (nmo_texture_state_t *)nmo_object_get_state(obj);
    if (!ts) {
        fprintf(stderr, "Error: No texture state for object %u\n", object_id);
        return nmo_cmd_ctx_done(&c, NMO_CLI_EXIT_INTERNAL_ERROR);
    }

    /* Record old dimensions for display */
    int32_t old_w = ts->reader_width;
    int32_t old_h = ts->reader_height;
    CKTEXTURE_BITMAP_KIND old_kind = ts->bitmap_kind;

    nmo_document_edit_t *edit = NULL;
    nmo_status_t edit_rc = nmo_document_edit_begin(c.document, "texture.replace", &edit);
    if (edit_rc != NMO_OK) {
        fprintf(stderr, "Error: Failed to begin texture edit: %s\n",
                nmo_error_string(edit_rc));
        return nmo_cmd_ctx_done(&c, NMO_CLI_EXIT_INTERNAL_ERROR);
    }
    nmo_status_t replace_rc = nmo_asset_edit_set_texture_rgba(
        edit, object_id, pixels, (uint32_t)img_w, (uint32_t)img_h);
    /* Read encoded_size before nmo_cli_write_finish_edit so dry-run rollback
     * cannot clear ts->reader_slots[0].data_size before reporting it. */
    size_t encoded_size = (replace_rc == NMO_OK && ts->reader_slots)
        ? ts->reader_slots[0].data_size : 0;
    rc = nmo_cli_write_finish_edit(edit, replace_rc, dry_run, "replace bitmap");
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return nmo_cmd_ctx_done(&c, rc);
    }

    const char *name = nmo_object_get_name(obj);
    int exit_code = NMO_CLI_EXIT_SUCCESS;

    /* Save */
    bool saved = false;
    if (!dry_run && output_path) {
        nmo_save_options_t save_opts = nmo_tool_owner_save_options_default();
        int save_rc = nmo_cli_save_document(c.document, output_path, &save_opts);
        if (save_rc != NMO_CLI_EXIT_SUCCESS) {
            exit_code = save_rc;
        } else {
            saved = true;
        }
    }

    /* Output */
    nmo_cli_record_t *rec = nmo_cli_record_new();
    nmo_cli_record_uint(rec, "id", NULL, object_id);
    nmo_cli_record_str(rec, "name", NULL, name);
    if (name && name[0]) {
        nmo_cli_record_raw_fmt(rec, "Texture #%u (%s)\n", object_id, name);
    } else {
        nmo_cli_record_raw_fmt(rec, "Texture #%u\n", object_id);
    }
    nmo_cli_record_str(rec, "image_file", NULL, image_path);
    nmo_cli_record_raw_fmt(rec, "  Image:    %s\n", image_path);

    nmo_cli_record_t *old_dims = nmo_cli_record_object(rec, "old");
    nmo_cli_record_int(old_dims, "width", NULL, old_w);
    nmo_cli_record_int(old_dims, "height", NULL, old_h);
    nmo_cli_record_str(old_dims, "bitmap_kind", NULL, bitmap_kind_str(old_kind));
    nmo_cli_record_raw_fmt(rec, "  Old dims: %dx%d (%s)\n", old_w, old_h,
                           bitmap_kind_str(old_kind));

    nmo_cli_record_t *new_dims = nmo_cli_record_object(rec, "new");
    nmo_cli_record_int(new_dims, "width", NULL, img_w);
    nmo_cli_record_int(new_dims, "height", NULL, img_h);
    nmo_cli_record_uint(new_dims, "encoded_size", NULL, (uint64_t)encoded_size);
    nmo_cli_record_str(new_dims, "bitmap_kind", NULL, "reader");
    nmo_cli_record_raw_fmt(rec, "  New dims: %dx%d (reader, %zu bytes PNG)\n",
                           img_w, img_h, encoded_size);

    nmo_cli_record_bool(rec, "dry_run", NULL, dry_run);
    if (dry_run) {
        nmo_cli_record_raw(rec, "  (dry run - not saved)\n");
    } else if (output_path) {
        nmo_cli_record_str(rec, "output", NULL, output_path);
    }
    if (saved) {
        nmo_cli_record_raw_fmt(rec, "Saved to: %s\n", output_path);
    }

    int emit_rc = nmo_cmd_ctx_emit_record(&c, rec, "texture.replace", 0, false);
    if (emit_rc != NMO_CLI_EXIT_SUCCESS && exit_code == NMO_CLI_EXIT_SUCCESS) {
        exit_code = emit_rc;
    }

    return nmo_cmd_ctx_done(&c, exit_code);
}
