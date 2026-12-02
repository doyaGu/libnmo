/**
 * @file interface_chunk_sections.c
 * @brief CKBehavior interface chunk section parsers (links, ops, comments, params, graph IO, extra).
 */

#include "interface_chunk_internal.h"
#include "core/nmo_error.h"
#include "core/nmo_arena.h"
#include "core/nmo_utils.h"

#include <limits.h>
#include <string.h>

/* ================================================================
 * Links
 * ================================================================ */

nmo_status_t nmo_interface_parse_links(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    nmo_interface_body_t *body,
    bool split_type_and_highlight)
{
    nmo_status_t st;

    int32_t count = 0;
    st = nmo_chunk_read_int(chunk, &count);
    NMO_RETURN_IF_ERROR(st);

    if (count < 0 || count > 100000) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "interface chunk: link count %d out of range", count);
    }
    const size_t minimum_dwords_per_link =
        split_type_and_highlight ? 10u : 9u;
    if ((size_t)count >
        nmo_chunk_identifier_remaining_dwords(chunk) /
            minimum_dwords_per_link) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }
    body->link_count = (size_t)count;

    if (body->link_count == 0) {
        body->links = NULL;
        return NMO_OK;
    }

    body->links = nmo_arena_alloc(arena,
        body->link_count * sizeof(nmo_interface_link_t),
        alignof(nmo_interface_link_t));
    if (!body->links) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "interface chunk: cannot allocate links");
    }
    memset(body->links, 0, body->link_count * sizeof(nmo_interface_link_t));

    for (size_t i = 0; i < body->link_count; i++) {
        nmo_interface_link_t *link = &body->links[i];

        if (split_type_and_highlight) {
            int32_t highlight = 0;
            int32_t link_type = 0;
            st = nmo_chunk_read_int(chunk, &highlight);
            NMO_RETURN_IF_ERROR(st);
            st = nmo_chunk_read_int(chunk, &link_type);
            NMO_RETURN_IF_ERROR(st);
            link->type = (uint32_t)link_type;
            link->highlight = highlight != 0;
        } else {
            /* raw_type: low 16 bits = type, bit 0x10000 = highlight */
            uint32_t raw_type = 0;
            st = nmo_chunk_read_dword(chunk, &raw_type);
            NMO_RETURN_IF_ERROR(st);

            link->type = raw_type & 0xFFFF;
            link->highlight = (raw_type & NMO_INTERFACE_LINK_HIGHLIGHT_FLAG) != 0;
        }

        /* link_id */
        st = nmo_chunk_read_object_id(chunk, &link->link_id);
        NMO_RETURN_IF_ERROR(st);

        /* start endpoint */
        st = nmo_chunk_read_object_id(chunk, &link->start.id);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_read_int(chunk, &link->start.index);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_read_dword(chunk, &link->start.type);
        NMO_RETURN_IF_ERROR(st);

        /* routing points */
        int32_t point_count = 0;
        st = nmo_chunk_read_int(chunk, &point_count);
        NMO_RETURN_IF_ERROR(st);

        if (point_count < 0 || point_count > 10000) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "interface chunk: point count %d out of range", point_count);
        }
        const size_t remaining_dwords =
            nmo_chunk_identifier_remaining_dwords(chunk);
        if (remaining_dwords < 3u ||
            (size_t)point_count > (remaining_dwords - 3u) / 2u) {
            return NMO_ERR_TRUNCATED_CHUNK;
        }
        link->point_count = (size_t)point_count;

        if (link->point_count > 0) {
            link->points = nmo_arena_alloc(arena,
                link->point_count * 2 * sizeof(float),
                alignof(float));
            if (!link->points) {
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "interface chunk: cannot allocate link points");
            }

            for (size_t j = 0; j < link->point_count; j++) {
                st = nmo_chunk_read_float(chunk, &link->points[j * 2]);
                NMO_RETURN_IF_ERROR(st);
                st = nmo_chunk_read_float(chunk, &link->points[j * 2 + 1]);
                NMO_RETURN_IF_ERROR(st);
            }
        } else {
            link->points = NULL;
        }

        /* end endpoint */
        st = nmo_chunk_read_object_id(chunk, &link->end.id);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_read_int(chunk, &link->end.index);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_read_dword(chunk, &link->end.type);
        NMO_RETURN_IF_ERROR(st);
    }

    return NMO_OK;
}

/* ================================================================
 * Operations
 * ================================================================ */

nmo_status_t nmo_interface_parse_operations(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    nmo_interface_body_t *body)
{
    nmo_status_t st;

    int32_t count = 0;
    st = nmo_chunk_read_int(chunk, &count);
    NMO_RETURN_IF_ERROR(st);

    if (count < 0 || count > 100000) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "interface chunk: operation count %d out of range", count);
    }
    if ((size_t)count > nmo_chunk_identifier_remaining_dwords(chunk) / 3u) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }
    body->operation_count = (size_t)count;

    if (body->operation_count == 0) {
        body->operations = NULL;
        return NMO_OK;
    }

    body->operations = nmo_arena_alloc(arena,
        body->operation_count * sizeof(nmo_interface_operation_t),
        alignof(nmo_interface_operation_t));
    if (!body->operations) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "interface chunk: cannot allocate operations");
    }

    for (size_t i = 0; i < body->operation_count; i++) {
        st = nmo_chunk_read_object_id(chunk, &body->operations[i].id);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_read_float(chunk, &body->operations[i].h_pos);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_read_float(chunk, &body->operations[i].v_pos);
        NMO_RETURN_IF_ERROR(st);
    }

    return NMO_OK;
}

/* ================================================================
 * Comments
 * ================================================================ */

static nmo_status_t read_interface_string(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    const char **out)
{
    if (!chunk || !arena || !out) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "interface chunk: string reader NULL argument");
    }

    size_t start_pos = nmo_chunk_get_position(chunk);
    if (start_pos == (size_t)-1) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "interface chunk: string reader has no parser state");
    }

    uint32_t size = 0;
    nmo_status_t st = nmo_chunk_read_dword(chunk, &size);
    NMO_RETURN_IF_ERROR(st);

    if (size == 0) {
        *out = NULL;
        return NMO_OK;
    }

    size_t payload_dwords = nmo_bytes_to_dwords(size);
    if (payload_dwords > nmo_chunk_identifier_remaining_dwords(chunk)) {
        (void)nmo_chunk_goto(chunk, start_pos);
        NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR,
                         "interface chunk: truncated string payload");
    }

    char *text = nmo_arena_alloc(arena, (size_t)size, 1);
    if (!text) {
        (void)nmo_chunk_goto(chunk, start_pos);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "interface chunk: cannot allocate string");
    }

    nmo_chunk_parser_state_t *state = nmo_chunk_get_parser_state(chunk);
    uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    memcpy(text, &data[state->current_pos], (size_t)size);
    text[size - 1u] = '\0';
    state->current_pos += payload_dwords;

    *out = text;
    return NMO_OK;
}

static nmo_status_t read_interface_buffer(
    nmo_chunk_t *chunk,
    void **out_data,
    size_t *out_size)
{
    if (!chunk || !out_data || !out_size || !chunk->parser_state) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    const size_t remaining = nmo_chunk_identifier_remaining_dwords(chunk);
    if (remaining < 1u) return NMO_ERR_TRUNCATED_CHUNK;

    const nmo_chunk_parser_state_t *state =
        (const nmo_chunk_parser_state_t *)chunk->parser_state;
    const uint32_t *data =
        NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    const uint32_t size = data[state->current_pos];
    const size_t payload_dwords = nmo_bytes_to_dwords(size);
    if (payload_dwords > remaining - 1u) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }

    void *parsed_data = NULL;
    size_t parsed_size = 0;
    nmo_status_t st = nmo_chunk_read_buffer(
        chunk, &parsed_data, &parsed_size);
    NMO_RETURN_IF_ERROR(st);
    *out_data = parsed_data;
    *out_size = parsed_size;
    return NMO_OK;
}

nmo_status_t nmo_interface_parse_comments(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    uint32_t version,
    nmo_interface_body_t *body)
{
    nmo_status_t st;

    int32_t count = 0;
    st = nmo_chunk_read_int(chunk, &count);
    NMO_RETURN_IF_ERROR(st);

    if (count < 0 || count > 100000) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "interface chunk: comment count %d out of range", count);
    }
    const size_t minimum_dwords_per_comment = version >= 0x16 ? 6u : 5u;
    if ((size_t)count >
        nmo_chunk_identifier_remaining_dwords(chunk) /
            minimum_dwords_per_comment) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }
    body->comment_count = (size_t)count;

    if (body->comment_count == 0) {
        body->comments = NULL;
        return NMO_OK;
    }

    body->comments = nmo_arena_alloc(arena,
        body->comment_count * sizeof(nmo_interface_comment_t),
        alignof(nmo_interface_comment_t));
    if (!body->comments) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "interface chunk: cannot allocate comments");
    }
    memset(body->comments, 0, body->comment_count * sizeof(nmo_interface_comment_t));

    for (size_t i = 0; i < body->comment_count; i++) {
        nmo_interface_comment_t *c = &body->comments[i];

        /* rect: left, top, right, bottom */
        st = nmo_chunk_read_float(chunk, &c->left);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_read_float(chunk, &c->top);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_read_float(chunk, &c->right);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_read_float(chunk, &c->bottom);
        NMO_RETURN_IF_ERROR(st);

        st = read_interface_string(chunk, arena, &c->text);
        NMO_RETURN_IF_ERROR(st);

        /* style flags (v >= 0x16) */
        if (version >= 0x16) {
            st = nmo_chunk_read_dword(chunk, &c->style_flags);
            NMO_RETURN_IF_ERROR(st);
        } else {
            c->style_flags = 0;
        }
    }

    return NMO_OK;
}

/* ================================================================
 * Parameters (local + shared) — inline layout only
 * ================================================================ */

nmo_status_t nmo_interface_parse_parameters(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    uint32_t version,
    nmo_interface_param_set_t *params)
{
    nmo_status_t st;

    int32_t local_count = 0;
    st = nmo_chunk_read_int(chunk, &local_count);
    NMO_RETURN_IF_ERROR(st);

    if (local_count < 0 || local_count > 100000) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "interface chunk: local param count %d out of range", local_count);
    }
    const size_t local_remaining =
        nmo_chunk_identifier_remaining_dwords(chunk);
    if (local_remaining < 1u ||
        (size_t)local_count > (local_remaining - 1u) / 3u) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }
    params->local_count = (size_t)local_count;

    if (params->local_count > 0) {
        params->locals = nmo_arena_alloc(arena,
            params->local_count * sizeof(nmo_interface_param_t),
            alignof(nmo_interface_param_t));
        if (!params->locals) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "interface chunk: cannot allocate local params");
        }
        memset(params->locals, 0, params->local_count * sizeof(nmo_interface_param_t));

        for (size_t i = 0; i < params->local_count; i++) {
            st = nmo_chunk_read_int(chunk, &params->locals[i].h_pos);
            NMO_RETURN_IF_ERROR(st);
            st = nmo_chunk_read_int(chunk, &params->locals[i].v_pos);
            NMO_RETURN_IF_ERROR(st);
        }
        for (size_t i = 0; i < params->local_count; i++) {
            int32_t style = 0;
            st = nmo_chunk_read_int(chunk, &style);
            NMO_RETURN_IF_ERROR(st);
            params->locals[i].style = (uint32_t)style;
            params->locals[i].source_id = 0;
        }
    } else {
        params->locals = NULL;
    }

    int32_t shared_count = 0;
    st = nmo_chunk_read_int(chunk, &shared_count);
    NMO_RETURN_IF_ERROR(st);

    if (shared_count < 0 || shared_count > 100000) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "interface chunk: shared param count %d out of range", shared_count);
    }
    const size_t shared_dwords_per_item = version >= 0x15 ? 4u : 6u;
    if ((size_t)shared_count >
        nmo_chunk_identifier_remaining_dwords(chunk) /
            shared_dwords_per_item) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }
    params->shared_count = (size_t)shared_count;

    if (params->shared_count > 0) {
        params->shared = nmo_arena_alloc(arena,
            params->shared_count * sizeof(nmo_interface_param_t),
            alignof(nmo_interface_param_t));
        if (!params->shared) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "interface chunk: cannot allocate shared params");
        }
        memset(params->shared, 0, params->shared_count * sizeof(nmo_interface_param_t));

        for (size_t i = 0; i < params->shared_count; i++) {
            st = nmo_chunk_read_int(chunk, &params->shared[i].h_pos);
            NMO_RETURN_IF_ERROR(st);
            st = nmo_chunk_read_int(chunk, &params->shared[i].v_pos);
            NMO_RETURN_IF_ERROR(st);
        }
        for (size_t i = 0; i < params->shared_count; i++) {
            int32_t style = 0;
            st = nmo_chunk_read_int(chunk, &style);
            NMO_RETURN_IF_ERROR(st);
            params->shared[i].style = (uint32_t)style;
        }
        for (size_t i = 0; i < params->shared_count; i++) {
            if (version >= 0x15) {
                st = nmo_chunk_read_object_id(chunk, &params->shared[i].source_id);
                NMO_RETURN_IF_ERROR(st);
            } else {
                nmo_object_id_t ignored_id = 0;
                int32_t ignored_int = 0;
                st = nmo_chunk_read_object_id(chunk, &ignored_id);
                NMO_RETURN_IF_ERROR(st);
                st = nmo_chunk_read_object_id(chunk, &params->shared[i].source_id);
                NMO_RETURN_IF_ERROR(st);
                st = nmo_chunk_read_int(chunk, &ignored_int);
                NMO_RETURN_IF_ERROR(st);
            }
        }
    } else {
        params->shared = NULL;
    }

    return NMO_OK;
}

/* ================================================================
 * Graph IO (port ordering) — inline layout only
 * ================================================================ */

static nmo_status_t parse_graph_io_array(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    int32_t **out_array,
    size_t *out_count,
    int32_t **out_tags)
{
    nmo_status_t st;
    int32_t count = 0;
    st = nmo_chunk_read_int(chunk, &count);
    NMO_RETURN_IF_ERROR(st);

    if (count < 0 || count > 100000) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "interface chunk: graph IO array count %d out of range", count);
    }
    if ((size_t)count > nmo_chunk_identifier_remaining_dwords(chunk) / 2u) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }
    *out_count = (size_t)count;
    if (count == 0) {
        *out_array = NULL;
        if (out_tags) *out_tags = NULL;
        return NMO_OK;
    }

    *out_array = nmo_arena_alloc(arena, (size_t)count * sizeof(int32_t), alignof(int32_t));
    if (!*out_array) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "interface chunk: cannot allocate graph IO array");
    }
    if (out_tags) {
        *out_tags = nmo_arena_alloc(arena, (size_t)count * sizeof(int32_t),
                                    alignof(int32_t));
        if (!*out_tags) return NMO_ERR_NOMEM;
    }
    for (int32_t i = 0; i < count; i++) {
        st = nmo_chunk_read_int(chunk, &(*out_array)[i]);
        NMO_RETURN_IF_ERROR(st);
        int32_t ignored = 0;
        st = nmo_chunk_read_int(chunk, out_tags ? &(*out_tags)[i] : &ignored);
        NMO_RETURN_IF_ERROR(st);
    }
    return NMO_OK;
}

nmo_status_t nmo_interface_parse_graph_io(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    nmo_interface_graph_io_t *out)
{
    nmo_status_t st;
    st = parse_graph_io_array(chunk, arena, &out->inward_inputs,
                              &out->inward_input_count, &out->inward_input_tags);
    NMO_RETURN_IF_ERROR(st);
    st = parse_graph_io_array(chunk, arena, &out->outward_inputs,
                              &out->outward_input_count, &out->outward_input_tags);
    NMO_RETURN_IF_ERROR(st);
    st = parse_graph_io_array(chunk, arena, &out->inward_outputs,
                              &out->inward_output_count, &out->inward_output_tags);
    NMO_RETURN_IF_ERROR(st);
    st = parse_graph_io_array(chunk, arena, &out->outward_outputs,
                              &out->outward_output_count, &out->outward_output_tags);
    NMO_RETURN_IF_ERROR(st);
    return NMO_OK;
}

nmo_status_t nmo_interface_parse_graph_io_section(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    bool outputs,
    nmo_interface_graph_io_t *out)
{
    if (outputs) {
        NMO_RETURN_IF_ERROR(parse_graph_io_array(
            chunk, arena, &out->inward_outputs, &out->inward_output_count,
            &out->inward_output_tags));
        return parse_graph_io_array(
            chunk, arena, &out->outward_outputs, &out->outward_output_count,
            &out->outward_output_tags);
    }
    NMO_RETURN_IF_ERROR(parse_graph_io_array(
        chunk, arena, &out->inward_inputs, &out->inward_input_count,
        &out->inward_input_tags));
    return parse_graph_io_array(
        chunk, arena, &out->outward_inputs, &out->outward_input_count,
        &out->outward_input_tags);
}

/* ================================================================
 * Extra data section
 * ================================================================ */

static uint32_t match_extra_identifier(uint32_t value)
{
    if (value == NMO_INTERFACE_EXTRA_ID_V3) return 3;
    if (value == NMO_INTERFACE_EXTRA_ID_V2) return 2;
    if (value == NMO_INTERFACE_EXTRA_ID_V1) return 1;
    return 0;
}

nmo_status_t nmo_interface_parse_extra_data(
    nmo_chunk_t *chunk,
    nmo_arena_t *arena,
    nmo_interface_extra_t *out)
{
    nmo_status_t st;

    /*
     * Extra data follows immediately after all behaviors.
     * Try seek_identifier first (works for proper identifier chains).
     * If that fails, try reading the next DWORD directly; it may be
     * the identifier value followed by its next-pointer.
     */
    uint32_t extra_version = 0;

    bool found = false;
    st = nmo_interface_optional_seek_identifier(
        chunk, NMO_INTERFACE_EXTRA_ID_V3, &found);
    NMO_RETURN_IF_ERROR(st);
    if (found) {
        extra_version = 3;
    } else {
        st = nmo_interface_optional_seek_identifier(
            chunk, NMO_INTERFACE_EXTRA_ID_V2, &found);
        NMO_RETURN_IF_ERROR(st);
        if (found) {
            extra_version = 2;
        } else {
            st = nmo_interface_optional_seek_identifier(
                chunk, NMO_INTERFACE_EXTRA_ID_V1, &found);
            NMO_RETURN_IF_ERROR(st);
            if (found) {
                extra_version = 1;
            }
        }
    }

    /* Fallback: peek at current position for identifier value */
    if (extra_version == 0 && nmo_chunk_has_read_capacity(chunk, 2)) {
        uint32_t peek_val = 0;
        size_t pos_before = nmo_chunk_get_position(chunk);
        st = nmo_chunk_read_dword(chunk, &peek_val);
        NMO_RETURN_IF_ERROR(st);
        extra_version = match_extra_identifier(peek_val);
        if (extra_version > 0) {
            /* Skip the next-pointer DWORD */
            st = nmo_chunk_skip(chunk, 1);
            NMO_RETURN_IF_ERROR(st);
        } else {
            /* Not an identifier, restore position */
            st = nmo_chunk_goto(chunk, pos_before);
            NMO_RETURN_IF_ERROR(st);
        }
    }

    if (extra_version == 0) {
        out->present = false;
        out->version = 0;
        out->entries = NULL;
        out->entry_count = 0;
        return NMO_OK;
    }

    out->present = true;
    out->version = extra_version;

    /* Read entry count */
    int32_t entry_count = 0;
    st = nmo_chunk_read_int(chunk, &entry_count);
    NMO_RETURN_IF_ERROR(st);

    if (entry_count < 0 || entry_count > 100000) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "interface chunk: extra entry count %d out of range",
                         entry_count);
    }
    const size_t minimum_dwords_per_entry = extra_version >= 2 ? 2u : 1u;
    if ((size_t)entry_count >
        nmo_chunk_identifier_remaining_dwords(chunk) /
            minimum_dwords_per_entry) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }
    out->entry_count = (size_t)entry_count;

    if (out->entry_count == 0) {
        out->entries = NULL;
        return NMO_OK;
    }

    out->entries = nmo_arena_alloc(arena,
        out->entry_count * sizeof(nmo_interface_extra_entry_t),
        alignof(nmo_interface_extra_entry_t));
    if (!out->entries) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "interface chunk: cannot allocate extra entries");
    }
    memset(out->entries, 0, out->entry_count * sizeof(nmo_interface_extra_entry_t));

    for (size_t i = 0; i < out->entry_count; i++) {
        nmo_interface_extra_entry_t *entry = &out->entries[i];

        /* type */
        st = nmo_chunk_read_dword(chunk, &entry->type);
        NMO_RETURN_IF_ERROR(st);

        /* type-specific fields */
        switch (entry->type) {
        case 1: /* fall through */
        case 2:
            st = nmo_chunk_read_object_id(chunk, &entry->id1);
            NMO_RETURN_IF_ERROR(st);
            break;
        case 3:
            st = nmo_chunk_read_object_id(chunk, &entry->id1);
            NMO_RETURN_IF_ERROR(st);
            st = nmo_chunk_read_object_id(chunk, &entry->id2);
            NMO_RETURN_IF_ERROR(st);
            break;
        case 4:
            st = nmo_chunk_read_int(chunk, &entry->value);
            NMO_RETURN_IF_ERROR(st);
            break;
        default:
            break;
        }

        /* Sub-entries for version >= 2 */
        if (extra_version >= 2) {
            int32_t sub_count = 0;
            st = nmo_chunk_read_int(chunk, &sub_count);
            NMO_RETURN_IF_ERROR(st);

            if (sub_count < 0 || sub_count > 100000) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                                 "interface chunk: extra sub-entry count %d out of range",
                                 sub_count);
            }
            if ((size_t)sub_count >
                nmo_chunk_identifier_remaining_dwords(chunk) / 4u) {
                return NMO_ERR_TRUNCATED_CHUNK;
            }
            entry->sub_count = (size_t)sub_count;

            if (entry->sub_count > 0) {
                entry->sub_entries = nmo_arena_alloc(arena,
                    entry->sub_count * sizeof(nmo_interface_extra_sub_t),
                    alignof(nmo_interface_extra_sub_t));
                if (!entry->sub_entries) {
                    NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                     "interface chunk: cannot allocate extra sub-entries");
                }
                memset(entry->sub_entries, 0,
                    entry->sub_count * sizeof(nmo_interface_extra_sub_t));

                for (size_t j = 0; j < entry->sub_count; j++) {
                    nmo_interface_extra_sub_t *sub = &entry->sub_entries[j];

                    st = nmo_chunk_read_int(chunk, &sub->value1);
                    NMO_RETURN_IF_ERROR(st);

                    /* Version 2 adjustment: value1 >= 4 -> value1 += 2 */
                    if (extra_version == 2 && sub->value1 >= 4) {
                        sub->value1 += 2;
                    }

                    st = nmo_chunk_read_int(chunk, &sub->value2);
                    NMO_RETURN_IF_ERROR(st);

                    st = nmo_chunk_read_object_id(chunk, &sub->id1);
                    NMO_RETURN_IF_ERROR(st);

                    if (nmo_interface_extra_sub_has_id2(sub->value1)) {
                        st = nmo_chunk_read_object_id(chunk, &sub->id2);
                        NMO_RETURN_IF_ERROR(st);
                        sub->data = NULL;
                        sub->data_size = 0;
                    } else {
                        sub->id2 = 0;
                        st = read_interface_buffer(chunk,
                            &sub->data, &sub->data_size);
                        NMO_RETURN_IF_ERROR(st);
                    }
                }
            } else {
                entry->sub_entries = NULL;
            }
        } else {
            entry->sub_entries = NULL;
            entry->sub_count = 0;
        }
    }

    return NMO_OK;
}

