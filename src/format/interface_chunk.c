/**
 * @file interface_chunk.c
 * @brief CKBehavior interface chunk parser implementation
 */

#include "format/nmo_interface_chunk.h"
#include "format/nmo_chunk_api.h"
#include "core/nmo_error.h"
#include "core/nmo_arena.h"
#include "core/nmo_utils.h"

#include <limits.h>
#include <string.h>


#include "interface_chunk_internal.h"

/* ================================================================
 * Internal helpers
 * ================================================================ */

/* FNV-1a over the descriptor and the decoded pixels of the script snapshot. */
uint64_t nmo_interface_snapshot_pixel_hash(const nmo_image_desc_t *desc, const void *pixels, size_t size)
{
    uint64_t hash = 14695981039346656037ull;
    const int32_t dims[2] = {(int32_t)desc->width, (int32_t)desc->height};
    const uint8_t *dim_bytes = (const uint8_t *)dims;
    for (size_t i = 0; i < sizeof(dims); ++i) {
        hash = (hash ^ dim_bytes[i]) * 1099511628211ull;
    }
    const uint8_t *bytes = (const uint8_t *)pixels;
    for (size_t i = 0; bytes != NULL && i < size; ++i) {
        hash = (hash ^ bytes[i]) * 1099511628211ull;
    }
    return hash;
}

static nmo_status_t parse_script_header(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    uint32_t version,
    bool use_sectioned,
    const nmo_interface_parse_ctx_t *ctx,
    nmo_interface_script_header_t *out,
    uint32_t *format_flags);

static nmo_status_t parse_sub_behavior(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    uint32_t version,
    const nmo_interface_parse_ctx_t *ctx,
    size_t behavior_index,
    nmo_interface_behavior_t *out);

static nmo_status_t parse_body(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    uint32_t version,
    const nmo_interface_parse_ctx_t *ctx,
    nmo_object_id_t behavior_id,
    size_t behavior_index,
    bool is_script,
    bool use_sectioned,
    nmo_interface_body_t *out);


static nmo_status_t parse_parameter_section(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    uint32_t version,
    bool shared,
    nmo_interface_param_set_t *params);


static bool folded_script_body_is_omitted(nmo_chunk_t *chunk);

nmo_status_t nmo_interface_optional_seek_identifier(
    nmo_chunk_t *chunk,
    uint32_t id,
    bool *found)
{
    if (!chunk || !found) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "interface chunk: optional seek NULL argument");
    }

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    nmo_chunk_parser_state_t saved_state = {0};
    if (state) {
        saved_state = *state;
    }

    nmo_status_t st = nmo_chunk_seek_identifier(chunk, id);
    if (st == NMO_OK) {
        *found = true;
        return NMO_OK;
    }

    if (state) {
        *state = saved_state;
    }
    *found = false;

    if (st == NMO_ERR_NOT_FOUND) {
        return NMO_OK;
    }

    return st;
}


/* ================================================================
 * Public API
 * ================================================================ */

static nmo_status_t nmo_interface_chunk_parse_impl(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    const nmo_interface_parse_ctx_t *ctx,
    nmo_interface_data_t *out)
{
    if (!chunk || !arena || !out) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "interface_chunk_parse: NULL argument");
    }

    memset(out, 0, sizeof(*out));

    nmo_status_t st = nmo_chunk_start_read(chunk);
    NMO_RETURN_IF_ERROR(st);

    /* Read version: Dev.exe probes the sectioned marker first, then the
     * legacy marker used by non-sectioned/inline interface chunks. */
    uint32_t version = 0;
    uint32_t candidate_version = 0;
    bool found = false;
    st = nmo_interface_optional_seek_identifier(chunk, DEV_SECTION_TOP_MARKER, &found);
    NMO_RETURN_IF_ERROR(st);
    if (found) {
        st = nmo_chunk_read_dword(chunk, &candidate_version);
        NMO_RETURN_IF_ERROR(st);
        if (nmo_interface_version_is_supported(candidate_version)) {
            version = candidate_version;
        }
    }

    if (version == 0) {
        st = nmo_interface_optional_seek_identifier(chunk, DEV_LEGACY_TOP_MARKER, &found);
        NMO_RETURN_IF_ERROR(st);
        if (found) {
            st = nmo_chunk_read_dword(chunk, &candidate_version);
            NMO_RETURN_IF_ERROR(st);
            version = candidate_version;
        }
    }

    if (!nmo_interface_version_is_supported(version)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "interface chunk version 0x%08X out of range "
                         "[0x%02X, 0x%02X]",
                         version, NMO_INTERFACE_VERSION_MIN,
                         NMO_INTERFACE_VERSION_MAX);
    }

    /* Detect sectioned layout.  Dev.exe writes script-type identifiers
     * before the behavior count.  Standard Virtools files only have
     * version identifiers (1 / 0xB0000001).
     *
     * The reference Save path writes DEV_SECTION_SCRIPT_MARKER (0xB0000002)
     * and DEV_SECTION_GRAPH_MARKER (0xB0000000), while its Load path seeks
     * plain 2/3.  We probe both sets for maximum compatibility. */
    uint32_t format_flags = 0;
    st = nmo_interface_optional_seek_identifier(chunk, DEV_SECTION_SCRIPT_MARKER, &found);
    NMO_RETURN_IF_ERROR(st);
    if (!found) {
        st = nmo_interface_optional_seek_identifier(chunk, DEV_LEGACY_SCRIPT_MARKER, &found);
        NMO_RETURN_IF_ERROR(st);
    }
    if (found) {
        format_flags |= NMO_INTERFACE_FORMAT_SECTIONED |
                        NMO_INTERFACE_FORMAT_SECTION_PRESENCE;
    } else {
        st = nmo_interface_optional_seek_identifier(chunk, DEV_SECTION_GRAPH_MARKER, &found);
        NMO_RETURN_IF_ERROR(st);
        if (!found) {
            st = nmo_interface_optional_seek_identifier(chunk, DEV_LEGACY_GRAPH_MARKER, &found);
            NMO_RETURN_IF_ERROR(st);
        }
        if (found) {
            format_flags |= NMO_INTERFACE_FORMAT_SECTIONED |
                            NMO_INTERFACE_FORMAT_SECTION_PRESENCE |
                            NMO_INTERFACE_FORMAT_ROOT_GRAPH;
        }
    }

    /* Read total behavior count */
    int32_t total_count = 0;
    st = nmo_chunk_read_int(chunk, &total_count);
    NMO_RETURN_IF_ERROR(st);

    if (total_count < 1 || total_count > 100000) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "interface chunk behavior count %d out of range",
                         total_count);
    }

    out->version = version;
    out->format_flags = format_flags;
    out->sub_count = (total_count > 1) ? (size_t)(total_count - 1) : 0;

    /* Seek to script header section (sectioned layout only).
     * For inline layout the header follows sequentially. */
    bool use_sectioned = (format_flags & NMO_INTERFACE_FORMAT_SECTIONED) != 0u;
    if (use_sectioned) {
        st = nmo_interface_optional_seek_identifier(chunk,
            (format_flags & NMO_INTERFACE_FORMAT_ROOT_GRAPH)
                ? DEV_SECTION_HEADER
                : DEV_SECTION_SCRIPT_HEADER,
            &found);
        NMO_RETURN_IF_ERROR(st);
    }
    st = parse_script_header(chunk, arena, version, use_sectioned, ctx,
                             &out->script, &out->format_flags);
    NMO_RETURN_IF_ERROR(st);

    /* Script body (the body of a graph that is not a script has graph IO) */
    if (out->script.body.has_body) {
        st = parse_body(chunk, arena, version, ctx,
                        out->script.behavior_id, 0, !out->script.graph_root,
                        use_sectioned, &out->script.body);
        NMO_RETURN_IF_ERROR(st);
    }

    /* Sub-behavior loop */
    if (out->sub_count > 0) {
        const size_t available_dwords = use_sectioned
            ? chunk->data.count
            : nmo_chunk_identifier_remaining_dwords(chunk);
        if (out->sub_count > available_dwords / 9u) {
            return NMO_ERR_TRUNCATED_CHUNK;
        }
        out->subs = nmo_arena_alloc(arena,
            out->sub_count * sizeof(nmo_interface_behavior_t),
            alignof(nmo_interface_behavior_t));
        if (!out->subs) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "interface chunk: cannot allocate sub-behaviors");
        }
        memset(out->subs, 0, out->sub_count * sizeof(nmo_interface_behavior_t));

        for (size_t i = 0; i < out->sub_count; i++) {
            uint32_t layout_index = (uint32_t)(i + 1);
            if (use_sectioned) {
                st = nmo_interface_optional_seek_identifier(chunk,
                    DEV_SECTION_HEADER + layout_index, &found);
                NMO_RETURN_IF_ERROR(st);
            }
            st = parse_sub_behavior(chunk, arena, version, ctx,
                                    layout_index, &out->subs[i]);
            NMO_RETURN_IF_ERROR(st);

            /* Sub-behavior body */
            if (out->subs[i].body.has_body) {
                st = parse_body(chunk, arena, version, ctx,
                                out->subs[i].behavior_id, layout_index,
                                false, use_sectioned, &out->subs[i].body);
                NMO_RETURN_IF_ERROR(st);
            }
        }
    } else {
        out->subs = NULL;
    }

    /* Extra data section */
    st = nmo_interface_parse_extra_data(chunk, arena, &out->extra);
    NMO_RETURN_IF_ERROR(st);

    return NMO_OK;
}

nmo_status_t nmo_interface_chunk_parse(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    const nmo_interface_parse_ctx_t *ctx,
    nmo_interface_data_t *out)
{
    if (!out) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_interface_data_t parsed;
    memset(&parsed, 0, sizeof(parsed));
    nmo_status_t status = nmo_interface_chunk_parse_impl(
        chunk, arena, ctx, &parsed);
    if (status != NMO_OK) {
        memset(out, 0, sizeof(*out));
        return status;
    }
    *out = parsed;
    return NMO_OK;
}

static nmo_status_t parse_parameter_section(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    uint32_t version,
    bool shared,
    nmo_interface_param_set_t *params)
{
    int32_t count = 0;
    NMO_RETURN_IF_ERROR(nmo_chunk_read_int(chunk, &count));
    if (count < 0 || count > 100000) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "interface chunk: sectioned parameter count %d out of range", count);
    }
    const size_t mapping_dwords = shared
        ? (version >= 0x15 ? 1u : 3u) : 0u;
    const size_t minimum_dwords_per_item = 3u + mapping_dwords;
    if ((size_t)count >
        nmo_chunk_identifier_remaining_dwords(chunk) /
            minimum_dwords_per_item) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }

    nmo_interface_param_t **items = shared ? &params->shared : &params->locals;
    size_t *item_count = shared ? &params->shared_count : &params->local_count;
    *item_count = (size_t)count;
    *items = NULL;
    if (count == 0) return NMO_OK;

    *items = nmo_arena_alloc(arena, (size_t)count * sizeof(**items),
                             alignof(nmo_interface_param_t));
    if (!*items) return NMO_ERR_NOMEM;
    memset(*items, 0, (size_t)count * sizeof(**items));

    for (int32_t i = 0; i < count; ++i) {
        NMO_RETURN_IF_ERROR(nmo_chunk_read_int(chunk, &(*items)[i].h_pos));
        NMO_RETURN_IF_ERROR(nmo_chunk_read_int(chunk, &(*items)[i].v_pos));
    }
    for (int32_t i = 0; i < count; ++i) {
        int32_t style = 0;
        NMO_RETURN_IF_ERROR(nmo_chunk_read_int(chunk, &style));
        (*items)[i].style = (uint32_t)style;
    }

    if (shared) {
        for (int32_t i = 0; i < count; ++i) {
            nmo_interface_param_t *item = &(*items)[i];
            if (version >= 0x15) {
                NMO_RETURN_IF_ERROR(nmo_chunk_read_object_id(
                    chunk, &item->mapping_tag0));
                item->source_id = item->mapping_tag0;
                item->mapping_field_count = 1;
            } else {
                NMO_RETURN_IF_ERROR(nmo_chunk_read_object_id(
                    chunk, &item->mapping_tag0));
                NMO_RETURN_IF_ERROR(nmo_chunk_read_object_id(
                    chunk, &item->mapping_tag1));
                NMO_RETURN_IF_ERROR(nmo_chunk_read_int(
                    chunk, &item->mapping_value));
                item->source_id = item->mapping_tag1;
                item->mapping_field_count = 3;
            }
        }
    }
    return NMO_OK;
}

/* ================================================================
 * Script header
 * ================================================================ */

static nmo_status_t parse_script_header(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    uint32_t version,
    bool use_sectioned,
    const nmo_interface_parse_ctx_t *ctx,
    nmo_interface_script_header_t *out,
    uint32_t *format_flags)
{
    nmo_status_t st;

    /* behavior_id */
    st = nmo_chunk_read_object_id(chunk, &out->behavior_id);
    NMO_RETURN_IF_ERROR(st);

    /* flags */
    st = nmo_chunk_read_dword(chunk, &out->flags);
    NMO_RETURN_IF_ERROR(st);

    /* script_index */
    st = nmo_chunk_read_dword(chunk, &out->script_index);
    NMO_RETURN_IF_ERROR(st);

    /* Common behavior rect position (read for all entries) */
    st = nmo_chunk_read_float(chunk, &out->h_pos);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_read_float(chunk, &out->v_pos);
    NMO_RETURN_IF_ERROR(st);

    /* The root of a behavior that is not a script has the header of a
       sub-behavior: sizes instead of the start position, no snapshot, no color. */
    if (!use_sectioned && ctx != NULL && ctx->is_script != NULL &&
        !ctx->is_script(out->behavior_id, ctx->user_data)) {
        out->graph_root = true;
        st = nmo_chunk_read_float(chunk, &out->h_size);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_read_float(chunk, &out->v_size);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_read_float(chunk, &out->h_expand_size);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_read_float(chunk, &out->v_expand_size);
        NMO_RETURN_IF_ERROR(st);
        if (format_flags) {
            *format_flags &= ~NMO_INTERFACE_FORMAT_COLOR_PRESENT;
        }
        out->body.has_body = !(out->flags & NMO_INTERFACE_FLAG_HEADER_ONLY);
        return NMO_OK;
    }

    /* Script-specific: h_start_pos, v_start_pos, v_size */
    st = nmo_chunk_read_float(chunk, &out->h_start_pos);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_read_float(chunk, &out->v_start_pos);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_read_float(chunk, &out->v_size);
    NMO_RETURN_IF_ERROR(st);

    /*
     * Bitmap (snapshot): legacy format, two ints for sizes, then payload.
     * For empty bitmaps both sizes are 0 and ReadBitmap returns immediately.
     * We use nmo_chunk_read_bitmap_legacy which handles all cases.
     * We store the raw pixel data if present, otherwise NULL/0.
     */
    nmo_image_desc_t bitmap_desc;
    uint8_t *bitmap_pixels = NULL;
    nmo_bitmap_properties_t bitmap_props;
    memset(&bitmap_desc, 0, sizeof(bitmap_desc));
    memset(&bitmap_props, 0, sizeof(bitmap_props));

    const size_t bitmap_start = nmo_chunk_get_position(chunk);
    st = nmo_chunk_read_bitmap_legacy(chunk, &bitmap_desc, &bitmap_pixels,
                                      &bitmap_props);
    NMO_RETURN_IF_ERROR(st);
    const size_t bitmap_end = nmo_chunk_get_position(chunk);

    out->snapshot_desc = bitmap_desc;
    out->snapshot_props = bitmap_props;
    if (bitmap_pixels && bitmap_desc.width > 0 && bitmap_desc.height > 0) {
        out->snapshot_data = bitmap_pixels;
        out->snapshot_size = (size_t)bitmap_desc.width * (size_t)bitmap_desc.height * 4u;
        out->has_snapshot = true;
        out->snapshot_raw = NULL;
        out->snapshot_raw_dwords = 0;
        if (arena != NULL && bitmap_end > bitmap_start && bitmap_end <= chunk->data.count) {
            uint32_t *raw = nmo_arena_alloc(arena, (bitmap_end - bitmap_start) * sizeof(uint32_t),
                                            _Alignof(uint32_t));
            if (raw != NULL) {
                memcpy(raw, (const uint32_t *)chunk->data.data + bitmap_start,
                       (bitmap_end - bitmap_start) * sizeof(uint32_t));
                out->snapshot_raw = raw;
                out->snapshot_raw_dwords = bitmap_end - bitmap_start;
                out->snapshot_raw_hash = nmo_interface_snapshot_pixel_hash(&out->snapshot_desc,
                                                              out->snapshot_data, out->snapshot_size);
            }
        }
    } else {
        memset(&out->snapshot_desc, 0, sizeof(out->snapshot_desc));
        memset(&out->snapshot_props, 0, sizeof(out->snapshot_props));
        out->snapshot_data = NULL;
        out->snapshot_size = 0;
        out->has_snapshot = false;
    }

    if (format_flags) {
        *format_flags &= ~NMO_INTERFACE_FORMAT_COLOR_PRESENT;
    }
    if (use_sectioned) {
        out->color = NMO_INTERFACE_DEFAULT_HEADER_COLOR;
    } else if (version >= 0x14) {
        st = nmo_chunk_read_dword(chunk, &out->color);
        NMO_RETURN_IF_ERROR(st);
        if (format_flags) {
            *format_flags |= NMO_INTERFACE_FORMAT_COLOR_PRESENT;
        }
    } else {
        out->color = 0;
    }

    /* Determine whether body is present (caller will parse it) */
    out->body.has_body = !(out->flags & NMO_INTERFACE_FLAG_HEADER_ONLY);
    if (out->body.has_body &&
        (out->flags & NMO_INTERFACE_FLAG_FOLDED) &&
        folded_script_body_is_omitted(chunk)) {
        out->body.has_body = false;
    }

    return NMO_OK;
}

static bool folded_script_body_is_omitted(nmo_chunk_t *chunk)
{
    size_t pos = nmo_chunk_get_position(chunk);
    if (pos == (size_t)-1) {
        return false;
    }

    size_t readable_dwords = nmo_chunk_get_data_size(chunk) / sizeof(uint32_t);
    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    if (state && state->data_size < readable_dwords) {
        readable_dwords = state->data_size;
    }

    if (pos >= readable_dwords) {
        return true;
    }

    if (!nmo_chunk_has_read_capacity(chunk, 1)) {
        return false;
    }

    uint32_t next = 0;
    if (nmo_chunk_read_dword(chunk, &next) != NMO_OK) {
        (void)nmo_chunk_goto(chunk, pos);
        return false;
    }
    (void)nmo_chunk_goto(chunk, pos);

    return next == NMO_INTERFACE_EXTRA_ID_V1 ||
           next == NMO_INTERFACE_EXTRA_ID_V2 ||
           next == NMO_INTERFACE_EXTRA_ID_V3;
}

/* ================================================================
 * Sub-behavior header + body
 * ================================================================ */

static nmo_status_t parse_sub_behavior(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    uint32_t version,
    const nmo_interface_parse_ctx_t *ctx,
    size_t behavior_index,
    nmo_interface_behavior_t *out)
{
    (void)arena; (void)version; (void)ctx; (void)behavior_index;
    nmo_status_t st;

    /* behavior_id */
    st = nmo_chunk_read_object_id(chunk, &out->behavior_id);
    NMO_RETURN_IF_ERROR(st);

    /* flags */
    st = nmo_chunk_read_dword(chunk, &out->flags);
    NMO_RETURN_IF_ERROR(st);

    /* depth */
    st = nmo_chunk_read_dword(chunk, &out->depth);
    NMO_RETURN_IF_ERROR(st);

    /* 6 floats: h_pos, v_pos, h_size, v_size, h_expand_size, v_expand_size */
    st = nmo_chunk_read_float(chunk, &out->h_pos);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_read_float(chunk, &out->v_pos);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_read_float(chunk, &out->h_size);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_read_float(chunk, &out->v_size);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_read_float(chunk, &out->h_expand_size);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_read_float(chunk, &out->v_expand_size);
    NMO_RETURN_IF_ERROR(st);

    /* Determine whether body is present (caller will parse it) */
    out->body.has_body = !(out->flags & NMO_INTERFACE_FLAG_HEADER_ONLY);

    return NMO_OK;
}

/* ================================================================
 * Body (shared between script and sub-behaviors)
 * ================================================================ */

static nmo_status_t parse_body(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    uint32_t version,
    const nmo_interface_parse_ctx_t *ctx,
    nmo_object_id_t behavior_id,
    size_t behavior_index,
    bool is_script,
    bool use_sectioned,
    nmo_interface_body_t *out)
{
    nmo_status_t st;

    if (use_sectioned) {
        /* ---- Sectioned layout (Dev.exe files) ----
         * Each body table is behind its own identifier. */
        bool found = false;

        out->has_links_section = false;
        out->has_operations_section = false;
        out->has_comments_section = false;
        out->has_unknown_flag_section = false;
        out->has_local_params_section = false;
        out->has_shared_params_section = false;
        out->has_graph_inputs_section = false;
        out->has_graph_outputs_section = false;
        out->unknown_flag = 0;

        st = nmo_interface_optional_seek_identifier(chunk,
            nmo_interface_behavior_section_id(behavior_index, DEV_SECTION_LINKS), &found);
        NMO_RETURN_IF_ERROR(st);
        if (found) {
            out->has_links_section = true;
            st = nmo_interface_parse_links(chunk, arena, out, true);
            NMO_RETURN_IF_ERROR(st);
        }

        st = nmo_interface_optional_seek_identifier(chunk,
            nmo_interface_behavior_section_id(behavior_index, DEV_SECTION_OPERATIONS), &found);
        NMO_RETURN_IF_ERROR(st);
        if (found) {
            out->has_operations_section = true;
            st = nmo_interface_parse_operations(chunk, arena, out);
            NMO_RETURN_IF_ERROR(st);
        }

        st = nmo_interface_optional_seek_identifier(chunk,
            nmo_interface_behavior_section_id(behavior_index, DEV_SECTION_COMMENTS), &found);
        NMO_RETURN_IF_ERROR(st);
        if (found) {
            out->has_comments_section = true;
            st = nmo_interface_parse_comments(chunk, arena, version, out);
            NMO_RETURN_IF_ERROR(st);
        }

        memset(&out->params, 0, sizeof(out->params));
        out->has_params = false;
        out->graph_io = NULL;
        out->has_graph_io = false;

        st = nmo_interface_optional_seek_identifier(chunk,
            nmo_interface_behavior_section_id(behavior_index, DEV_SECTION_LOCAL_PARAMS), &found);
        NMO_RETURN_IF_ERROR(st);
        if (found) {
            out->has_local_params_section = true;
            out->has_params = true;
            st = parse_parameter_section(chunk, arena, version, false, &out->params);
            NMO_RETURN_IF_ERROR(st);
        }

        st = nmo_interface_optional_seek_identifier(chunk,
            nmo_interface_behavior_section_id(behavior_index, DEV_SECTION_SHARED_PARAMS), &found);
        NMO_RETURN_IF_ERROR(st);
        if (found) {
            out->has_shared_params_section = true;
            out->has_params = true;
            st = parse_parameter_section(chunk, arena, version, true, &out->params);
            NMO_RETURN_IF_ERROR(st);
        }

        st = nmo_interface_optional_seek_identifier(chunk,
            nmo_interface_behavior_section_id(behavior_index, DEV_SECTION_GRAPH_INPUTS), &found);
        NMO_RETURN_IF_ERROR(st);
        if (found) {
            out->has_graph_inputs_section = true;
            out->has_graph_io = true;
            out->graph_io = nmo_arena_alloc(arena, sizeof(*out->graph_io),
                                            alignof(nmo_interface_graph_io_t));
            if (!out->graph_io) return NMO_ERR_NOMEM;
            memset(out->graph_io, 0, sizeof(*out->graph_io));
            st = nmo_interface_parse_graph_io_section(chunk, arena, false, out->graph_io);
            NMO_RETURN_IF_ERROR(st);
        }

        st = nmo_interface_optional_seek_identifier(chunk,
            nmo_interface_behavior_section_id(behavior_index, DEV_SECTION_GRAPH_OUTPUTS), &found);
        NMO_RETURN_IF_ERROR(st);
        if (found) {
            out->has_graph_outputs_section = true;
            out->has_graph_io = true;
            if (!out->graph_io) {
                out->graph_io = nmo_arena_alloc(arena, sizeof(*out->graph_io),
                                                alignof(nmo_interface_graph_io_t));
                if (!out->graph_io) return NMO_ERR_NOMEM;
                memset(out->graph_io, 0, sizeof(*out->graph_io));
            }
            st = nmo_interface_parse_graph_io_section(chunk, arena, true, out->graph_io);
            NMO_RETURN_IF_ERROR(st);
        }

        st = nmo_interface_optional_seek_identifier(chunk,
            nmo_interface_behavior_section_id(behavior_index, DEV_SECTION_UNKNOWN_FLAG),
            &found);
        NMO_RETURN_IF_ERROR(st);
        if (found) {
            out->has_unknown_flag_section = true;
            st = nmo_chunk_read_int(chunk, &out->unknown_flag);
            NMO_RETURN_IF_ERROR(st);
        }

        return NMO_OK;
    }

    /* ---- Inline layout (standard Virtools files) ----
     * Body sections are sequential: links, ops, comments, params, graph IO. */

    out->has_links_section = true;
    out->has_operations_section = true;
    out->has_comments_section = true;
    out->has_unknown_flag_section = false;
    out->unknown_flag = 0;

    st = nmo_interface_parse_links(chunk, arena, out, false);
    NMO_RETURN_IF_ERROR(st);

    st = nmo_interface_parse_operations(chunk, arena, out);
    NMO_RETURN_IF_ERROR(st);

    st = nmo_interface_parse_comments(chunk, arena, version, out);
    NMO_RETURN_IF_ERROR(st);

    bool is_building_block = false;
    if (ctx && ctx->is_building_block) {
        is_building_block = ctx->is_building_block(behavior_id, ctx->user_data);
    }

    if (!is_building_block && ctx && ctx->is_known &&
        !ctx->is_known(behavior_id, ctx->user_data)) {
        /* A behavior the file no longer has: take its parameters if there are
           any that the rest of the chunk can hold. */
        nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
        const size_t saved = state ? state->current_pos : 0;
        out->has_params = true;
        st = nmo_interface_parse_parameters(chunk, arena, version, &out->params);
        if (st != NMO_OK) {
            if (state) state->current_pos = saved;
            out->has_params = false;
            memset(&out->params, 0, sizeof(out->params));
            is_building_block = true;
        }
    } else if (!is_building_block) {
        out->has_params = true;
        st = nmo_interface_parse_parameters(chunk, arena, version, &out->params);
        NMO_RETURN_IF_ERROR(st);
    } else {
        out->has_params = false;
        memset(&out->params, 0, sizeof(out->params));
    }

    out->graph_io = NULL;
    out->has_graph_io = false;
    if (!is_script) {
        bool need_graph_io = false;
        if (version == NMO_INTERFACE_VERSION_MIN) {
            need_graph_io = true;
        } else if (ctx && !is_building_block) {
            need_graph_io = true;
        }
        if (need_graph_io) {
            nmo_interface_graph_io_t *gio = nmo_arena_alloc(
                arena, sizeof(nmo_interface_graph_io_t),
                alignof(nmo_interface_graph_io_t));
            if (!gio) {
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "interface chunk: cannot allocate graph IO");
            }
            memset(gio, 0, sizeof(*gio));
            st = nmo_interface_parse_graph_io(chunk, arena, gio);
            NMO_RETURN_IF_ERROR(st);
            out->graph_io = gio;
            out->has_graph_io = true;
        }
    }

    return NMO_OK;
}

