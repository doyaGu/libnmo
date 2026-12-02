/**
 * @file interface_chunk_write.c
 * @brief CKBehavior interface chunk serialization implementation.
 */

#include "interface_chunk_internal.h"
#include "core/nmo_error.h"
#include "core/nmo_arena.h"
#include "core/nmo_utils.h"

#include <limits.h>
#include <string.h>

/* ================================================================
 * Writer helpers
 * ================================================================ */

static nmo_status_t write_empty_legacy_bitmap(nmo_chunk_t *chunk)
{
    nmo_status_t st;
    st = nmo_chunk_write_int(chunk, 0);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_write_int(chunk, 0);
    NMO_RETURN_IF_ERROR(st);
    return NMO_OK;
}

static nmo_status_t write_endpoint_data(nmo_chunk_t *chunk,
                                        const nmo_interface_endpoint_t *ep)
{
    nmo_status_t st;
    st = nmo_chunk_write_object_id(chunk, ep->id);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_write_int(chunk, ep->index);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_write_dword(chunk, ep->type);
    NMO_RETURN_IF_ERROR(st);
    return NMO_OK;
}

static nmo_status_t write_links(nmo_chunk_t *chunk,
                                const nmo_interface_body_t *body,
                                bool split_type_and_highlight)
{
    if (body->link_count > (size_t)INT32_MAX ||
        (body->link_count > 0 && body->links == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    for (size_t i = 0; i < body->link_count; ++i) {
        if (body->links[i].point_count > (size_t)INT32_MAX ||
            (body->links[i].point_count > 0 &&
             body->links[i].points == NULL)) {
            return NMO_ERR_INVALID_ARGUMENT;
        }
    }
    nmo_status_t st;
    st = nmo_chunk_write_int(chunk, (int32_t)body->link_count);
    NMO_RETURN_IF_ERROR(st);

    for (size_t i = 0; i < body->link_count; i++) {
        const nmo_interface_link_t *link = &body->links[i];

        if (split_type_and_highlight) {
            st = nmo_chunk_write_int(chunk, link->highlight ? 1 : 0);
            NMO_RETURN_IF_ERROR(st);
            st = nmo_chunk_write_int(chunk, (int32_t)link->type);
            NMO_RETURN_IF_ERROR(st);
        } else {
            uint32_t raw_type = link->type;
            if (link->highlight) {
                raw_type |= NMO_INTERFACE_LINK_HIGHLIGHT_FLAG;
            }
            st = nmo_chunk_write_dword(chunk, raw_type);
            NMO_RETURN_IF_ERROR(st);
        }

        st = nmo_chunk_write_object_id(chunk, link->link_id);
        NMO_RETURN_IF_ERROR(st);

        st = write_endpoint_data(chunk, &link->start);
        NMO_RETURN_IF_ERROR(st);

        st = nmo_chunk_write_int(chunk, (int32_t)link->point_count);
        NMO_RETURN_IF_ERROR(st);

        for (size_t j = 0; j < link->point_count; j++) {
            st = nmo_chunk_write_float(chunk, link->points[j * 2]);
            NMO_RETURN_IF_ERROR(st);
            st = nmo_chunk_write_float(chunk, link->points[j * 2 + 1]);
            NMO_RETURN_IF_ERROR(st);
        }

        st = write_endpoint_data(chunk, &link->end);
        NMO_RETURN_IF_ERROR(st);
    }

    return NMO_OK;
}

static nmo_status_t write_operations(nmo_chunk_t *chunk,
                                     const nmo_interface_body_t *body)
{
    if (body->operation_count > (size_t)INT32_MAX ||
        (body->operation_count > 0 && body->operations == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_status_t st;
    st = nmo_chunk_write_int(chunk, (int32_t)body->operation_count);
    NMO_RETURN_IF_ERROR(st);

    for (size_t i = 0; i < body->operation_count; i++) {
        st = nmo_chunk_write_object_id(chunk, body->operations[i].id);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_write_float(chunk, body->operations[i].h_pos);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_write_float(chunk, body->operations[i].v_pos);
        NMO_RETURN_IF_ERROR(st);
    }

    return NMO_OK;
}

static nmo_status_t write_comments(nmo_chunk_t *chunk,
                                   uint32_t version,
                                   const nmo_interface_body_t *body)
{
    if (body->comment_count > (size_t)INT32_MAX ||
        (body->comment_count > 0 && body->comments == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_status_t st;
    st = nmo_chunk_write_int(chunk, (int32_t)body->comment_count);
    NMO_RETURN_IF_ERROR(st);

    for (size_t i = 0; i < body->comment_count; i++) {
        const nmo_interface_comment_t *c = &body->comments[i];
        st = nmo_chunk_write_float(chunk, c->left);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_write_float(chunk, c->top);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_write_float(chunk, c->right);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_write_float(chunk, c->bottom);
        NMO_RETURN_IF_ERROR(st);

        st = nmo_chunk_write_string(chunk, c->text);
        NMO_RETURN_IF_ERROR(st);

        if (version >= 0x16) {
            st = nmo_chunk_write_dword(chunk, c->style_flags);
            NMO_RETURN_IF_ERROR(st);
        }
    }

    return NMO_OK;
}

static nmo_status_t write_parameters(nmo_chunk_t *chunk,
                                     uint32_t version,
                                     const nmo_interface_param_set_t *params)
{
    if (params->local_count > (size_t)INT32_MAX ||
        params->shared_count > (size_t)INT32_MAX ||
        (params->local_count > 0 && params->locals == NULL) ||
        (params->shared_count > 0 && params->shared == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_status_t st;

    /* Local parameters */
    st = nmo_chunk_write_int(chunk, (int32_t)params->local_count);
    NMO_RETURN_IF_ERROR(st);

    for (size_t i = 0; i < params->local_count; i++) {
        st = nmo_chunk_write_int(chunk, params->locals[i].h_pos);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_write_int(chunk, params->locals[i].v_pos);
        NMO_RETURN_IF_ERROR(st);
    }
    for (size_t i = 0; i < params->local_count; i++) {
        st = nmo_chunk_write_int(chunk, (int32_t)params->locals[i].style);
        NMO_RETURN_IF_ERROR(st);
    }

    /* Shared parameters */
    st = nmo_chunk_write_int(chunk, (int32_t)params->shared_count);
    NMO_RETURN_IF_ERROR(st);

    for (size_t i = 0; i < params->shared_count; i++) {
        st = nmo_chunk_write_int(chunk, params->shared[i].h_pos);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_write_int(chunk, params->shared[i].v_pos);
        NMO_RETURN_IF_ERROR(st);
    }
    for (size_t i = 0; i < params->shared_count; i++) {
        st = nmo_chunk_write_int(chunk, (int32_t)params->shared[i].style);
        NMO_RETURN_IF_ERROR(st);
    }
    for (size_t i = 0; i < params->shared_count; i++) {
        if (version >= 0x15) {
            nmo_object_id_t tag = params->shared[i].mapping_field_count == 1
                ? params->shared[i].mapping_tag0 : params->shared[i].source_id;
            st = nmo_chunk_write_object_id(chunk, tag);
            NMO_RETURN_IF_ERROR(st);
        } else {
            /* Legacy 3-field format: ignored_id, source_id, ignored_int */
            nmo_object_id_t tag0 = params->shared[i].mapping_field_count == 3
                ? params->shared[i].mapping_tag0 : 0;
            nmo_object_id_t tag1 = params->shared[i].mapping_field_count == 3
                ? params->shared[i].mapping_tag1 : params->shared[i].source_id;
            int32_t value = params->shared[i].mapping_field_count == 3
                ? params->shared[i].mapping_value : 0;
            st = nmo_chunk_write_object_id(chunk, tag0);
            NMO_RETURN_IF_ERROR(st);
            st = nmo_chunk_write_object_id(chunk, tag1);
            NMO_RETURN_IF_ERROR(st);
            st = nmo_chunk_write_int(chunk, value);
            NMO_RETURN_IF_ERROR(st);
        }
    }

    return NMO_OK;
}

static nmo_status_t write_parameter_section(
    nmo_chunk_t *chunk,
    uint32_t version,
    bool shared,
    const nmo_interface_param_set_t *params)
{
    const nmo_interface_param_t *items = shared ? params->shared : params->locals;
    size_t count = shared ? params->shared_count : params->local_count;
    if (count > (size_t)INT32_MAX || (count > 0 && items == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    NMO_RETURN_IF_ERROR(nmo_chunk_write_int(chunk, (int32_t)count));
    for (size_t i = 0; i < count; ++i) {
        NMO_RETURN_IF_ERROR(nmo_chunk_write_int(chunk, items[i].h_pos));
        NMO_RETURN_IF_ERROR(nmo_chunk_write_int(chunk, items[i].v_pos));
    }
    for (size_t i = 0; i < count; ++i) {
        NMO_RETURN_IF_ERROR(nmo_chunk_write_int(chunk, (int32_t)items[i].style));
    }
    if (shared) {
        for (size_t i = 0; i < count; ++i) {
            if (version >= 0x15) {
                nmo_object_id_t tag = items[i].mapping_field_count == 1
                    ? items[i].mapping_tag0 : items[i].source_id;
                NMO_RETURN_IF_ERROR(nmo_chunk_write_object_id(chunk, tag));
            } else {
                nmo_object_id_t tag0 = items[i].mapping_field_count == 3
                    ? items[i].mapping_tag0 : 0;
                nmo_object_id_t tag1 = items[i].mapping_field_count == 3
                    ? items[i].mapping_tag1 : items[i].source_id;
                int32_t value = items[i].mapping_field_count == 3
                    ? items[i].mapping_value : 0;
                NMO_RETURN_IF_ERROR(nmo_chunk_write_object_id(chunk, tag0));
                NMO_RETURN_IF_ERROR(nmo_chunk_write_object_id(chunk, tag1));
                NMO_RETURN_IF_ERROR(nmo_chunk_write_int(chunk, value));
            }
        }
    }
    return NMO_OK;
}

static nmo_status_t write_graph_io(nmo_chunk_t *chunk,
                                   const nmo_interface_graph_io_t *gio)
{
    nmo_status_t st;

    /* 4 arrays, each: count + (value, marker) pairs.
     * Markers: -1 for inputs, +1 for outputs. */
    struct {
        const int32_t *data;
        size_t count;
        const int32_t *tags;
        int32_t default_tag;
    } arrays[4] = {
        { gio->inward_inputs, gio->inward_input_count, gio->inward_input_tags, -1 },
        { gio->outward_inputs, gio->outward_input_count, gio->outward_input_tags, -1 },
        { gio->inward_outputs, gio->inward_output_count, gio->inward_output_tags, 1 },
        { gio->outward_outputs, gio->outward_output_count, gio->outward_output_tags, 1 },
    };

    for (int a = 0; a < 4; a++) {
        if (arrays[a].count > (size_t)INT32_MAX ||
            (arrays[a].count > 0 && arrays[a].data == NULL)) {
            return NMO_ERR_INVALID_ARGUMENT;
        }
        st = nmo_chunk_write_int(chunk, (int32_t)arrays[a].count);
        NMO_RETURN_IF_ERROR(st);
        for (size_t i = 0; i < arrays[a].count; i++) {
            st = nmo_chunk_write_int(chunk, arrays[a].data[i]);
            NMO_RETURN_IF_ERROR(st);
            st = nmo_chunk_write_int(chunk, arrays[a].tags
                ? arrays[a].tags[i] : arrays[a].default_tag);
            NMO_RETURN_IF_ERROR(st);
        }
    }

    return NMO_OK;
}

static nmo_status_t write_graph_io_section(
    nmo_chunk_t *chunk,
    bool outputs,
    const nmo_interface_graph_io_t *gio)
{
    const int32_t *values[2];
    const int32_t *tags[2];
    size_t counts[2];
    int32_t default_tag = outputs ? 1 : -1;
    if (outputs) {
        values[0] = gio ? gio->inward_outputs : NULL;
        values[1] = gio ? gio->outward_outputs : NULL;
        tags[0] = gio ? gio->inward_output_tags : NULL;
        tags[1] = gio ? gio->outward_output_tags : NULL;
        counts[0] = gio ? gio->inward_output_count : 0;
        counts[1] = gio ? gio->outward_output_count : 0;
    } else {
        values[0] = gio ? gio->inward_inputs : NULL;
        values[1] = gio ? gio->outward_inputs : NULL;
        tags[0] = gio ? gio->inward_input_tags : NULL;
        tags[1] = gio ? gio->outward_input_tags : NULL;
        counts[0] = gio ? gio->inward_input_count : 0;
        counts[1] = gio ? gio->outward_input_count : 0;
    }
    for (size_t a = 0; a < 2; ++a) {
        if (counts[a] > (size_t)INT32_MAX ||
            (counts[a] > 0 && values[a] == NULL)) {
            return NMO_ERR_INVALID_ARGUMENT;
        }
        NMO_RETURN_IF_ERROR(nmo_chunk_write_int(chunk, (int32_t)counts[a]));
        for (size_t i = 0; i < counts[a]; ++i) {
            NMO_RETURN_IF_ERROR(nmo_chunk_write_int(chunk, values[a][i]));
            NMO_RETURN_IF_ERROR(nmo_chunk_write_int(
                chunk, tags[a] ? tags[a][i] : default_tag));
        }
    }
    return NMO_OK;
}

/* ================================================================
 * Script header writer
 * ================================================================ */

static nmo_status_t write_script_header(
    nmo_chunk_t *chunk,
    const nmo_interface_data_t *data)
{
    nmo_status_t st;
    const nmo_interface_script_header_t *hdr = &data->script;

    st = nmo_chunk_write_object_id(chunk, hdr->behavior_id);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_write_dword(chunk, hdr->flags);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_write_dword(chunk, hdr->script_index);
    NMO_RETURN_IF_ERROR(st);

    st = nmo_chunk_write_float(chunk, hdr->h_pos);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_write_float(chunk, hdr->v_pos);
    NMO_RETURN_IF_ERROR(st);

    if (hdr->graph_root) {
        st = nmo_chunk_write_float(chunk, hdr->h_size);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_write_float(chunk, hdr->v_size);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_write_float(chunk, hdr->h_expand_size);
        NMO_RETURN_IF_ERROR(st);
        st = nmo_chunk_write_float(chunk, hdr->v_expand_size);
        NMO_RETURN_IF_ERROR(st);
        return NMO_OK;
    }

    st = nmo_chunk_write_float(chunk, hdr->h_start_pos);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_write_float(chunk, hdr->v_start_pos);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_write_float(chunk, hdr->v_size);
    NMO_RETURN_IF_ERROR(st);

    /* Bitmap (snapshot): use original codec properties for round-trip fidelity */
    if (hdr->has_snapshot && hdr->snapshot_data && hdr->snapshot_raw != NULL &&
        nmo_interface_snapshot_pixel_hash(&hdr->snapshot_desc, hdr->snapshot_data, hdr->snapshot_size) ==
            hdr->snapshot_raw_hash) {
        /* Unchanged pixels: the block the chunk held. */
        st = nmo_chunk_write_buffer_no_size(chunk, hdr->snapshot_raw,
                                            hdr->snapshot_raw_dwords * sizeof(uint32_t));
        NMO_RETURN_IF_ERROR(st);
    } else if (hdr->has_snapshot && hdr->snapshot_data) {
        nmo_image_desc_t desc = hdr->snapshot_desc;
        desc.image_data = (uint8_t *)hdr->snapshot_data;
        st = nmo_chunk_write_bitmap_legacy(chunk, &desc, &hdr->snapshot_props);
        NMO_RETURN_IF_ERROR(st);
    } else {
        st = write_empty_legacy_bitmap(chunk);
        NMO_RETURN_IF_ERROR(st);
    }

    /* Dev 2.5 sectioned headers omit color and use the editor default. */
    if (data->version >= 0x14 && !interface_is_sectioned(data)) {
        st = nmo_chunk_write_dword(chunk, hdr->color);
        NMO_RETURN_IF_ERROR(st);
    }

    return NMO_OK;
}

/* ================================================================
 * Sub-behavior header writer
 * ================================================================ */

static nmo_status_t write_sub_header(
    nmo_chunk_t *chunk,
    const nmo_interface_behavior_t *sub)
{
    nmo_status_t st;

    st = nmo_chunk_write_object_id(chunk, sub->behavior_id);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_write_dword(chunk, sub->flags);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_write_dword(chunk, sub->depth);
    NMO_RETURN_IF_ERROR(st);

    st = nmo_chunk_write_float(chunk, sub->h_pos);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_write_float(chunk, sub->v_pos);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_write_float(chunk, sub->h_size);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_write_float(chunk, sub->v_size);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_write_float(chunk, sub->h_expand_size);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_write_float(chunk, sub->v_expand_size);
    NMO_RETURN_IF_ERROR(st);

    return NMO_OK;
}

/* ================================================================
 * Body writer
 * ================================================================ */

static nmo_status_t write_body(
    nmo_chunk_t *chunk,
    const nmo_interface_data_t *data,
    const nmo_interface_parse_ctx_t *ctx,
    const nmo_interface_body_t *body,
    nmo_object_id_t behavior_id,
    size_t behavior_index,
    bool is_script)
{
    nmo_status_t st;
    uint32_t version = data->version;

    if (interface_is_sectioned(data)) {
        /* ---- Sectioned layout (Dev.exe files) ---- */
        bool preserve = (data->format_flags & NMO_INTERFACE_FORMAT_SECTION_PRESENCE) != 0;
#define WRITE_SECTION_IF(_present, _base, _call) \
        do { \
            if (!preserve || (_present)) { \
                NMO_RETURN_IF_ERROR(nmo_chunk_write_identifier( \
                    chunk, nmo_interface_behavior_section_id(behavior_index, (_base)))); \
                NMO_RETURN_IF_ERROR((_call)); \
            } \
        } while (0)

        WRITE_SECTION_IF(body->has_links_section, DEV_SECTION_LINKS,
                         write_links(chunk, body, true));
        WRITE_SECTION_IF(body->has_operations_section, DEV_SECTION_OPERATIONS,
                         write_operations(chunk, body));
        WRITE_SECTION_IF(body->has_comments_section, DEV_SECTION_COMMENTS,
                         write_comments(chunk, version, body));
        WRITE_SECTION_IF(body->has_local_params_section, DEV_SECTION_LOCAL_PARAMS,
                         write_parameter_section(chunk, version, false, &body->params));
        WRITE_SECTION_IF(body->has_shared_params_section, DEV_SECTION_SHARED_PARAMS,
                         write_parameter_section(chunk, version, true, &body->params));
        WRITE_SECTION_IF(body->has_graph_inputs_section, DEV_SECTION_GRAPH_INPUTS,
                         write_graph_io_section(chunk, false, body->graph_io));
        WRITE_SECTION_IF(body->has_graph_outputs_section, DEV_SECTION_GRAPH_OUTPUTS,
                         write_graph_io_section(chunk, true, body->graph_io));
        if (!preserve || body->has_unknown_flag_section) {
            NMO_RETURN_IF_ERROR(nmo_chunk_write_identifier(
                chunk, nmo_interface_behavior_section_id(behavior_index, DEV_SECTION_UNKNOWN_FLAG)));
            NMO_RETURN_IF_ERROR(nmo_chunk_write_int(
                chunk, body->has_unknown_flag_section
                    ? body->unknown_flag : DEV_UNKNOWN_FLAG_VALUE));
        }
#undef WRITE_SECTION_IF

        return NMO_OK;
    }

    /* ---- Inline layout ---- */
    st = write_links(chunk, body, false);
    NMO_RETURN_IF_ERROR(st);

    st = write_operations(chunk, body);
    NMO_RETURN_IF_ERROR(st);

    st = write_comments(chunk, version, body);
    NMO_RETURN_IF_ERROR(st);

    (void)ctx; (void)behavior_id; (void)is_script;

    if (body->has_params) {
        st = write_parameters(chunk, version, &body->params);
        NMO_RETURN_IF_ERROR(st);
    }

    if (body->has_graph_io && body->graph_io) {
        st = write_graph_io(chunk, body->graph_io);
        NMO_RETURN_IF_ERROR(st);
    }

    return NMO_OK;
}

/* ================================================================
 * Extra data writer
 * ================================================================ */

static nmo_status_t write_extra_data(nmo_chunk_t *chunk,
                                     const nmo_interface_extra_t *extra)
{
    nmo_status_t st;

    if (!extra->present) {
        return NMO_OK;
    }
    if (extra->version < 1 || extra->version > 3 ||
        extra->entry_count > (size_t)INT32_MAX ||
        (extra->entry_count > 0 && extra->entries == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (extra->version >= 2) {
        for (size_t i = 0; i < extra->entry_count; ++i) {
            const nmo_interface_extra_entry_t *entry = &extra->entries[i];
            if (entry->sub_count > (size_t)INT32_MAX ||
                (entry->sub_count > 0 && entry->sub_entries == NULL)) {
                return NMO_ERR_INVALID_ARGUMENT;
            }
            for (size_t j = 0; j < entry->sub_count; ++j) {
                const nmo_interface_extra_sub_t *sub =
                    &entry->sub_entries[j];
                if (!nmo_interface_extra_sub_has_id2(sub->value1) &&
                    (sub->data_size > UINT32_MAX ||
                     (sub->data_size > 0 && sub->data == NULL))) {
                    return NMO_ERR_INVALID_ARGUMENT;
                }
            }
        }
    }

    /* Write identifier */
    uint32_t id;
    switch (extra->version) {
    case 3: id = NMO_INTERFACE_EXTRA_ID_V3; break;
    case 2: id = NMO_INTERFACE_EXTRA_ID_V2; break;
    case 1: id = NMO_INTERFACE_EXTRA_ID_V1; break;
    default: return NMO_ERR_INVALID_ARGUMENT;
    }

    st = nmo_chunk_write_identifier(chunk, id);
    NMO_RETURN_IF_ERROR(st);

    /* Entry count */
    st = nmo_chunk_write_int(chunk, (int32_t)extra->entry_count);
    NMO_RETURN_IF_ERROR(st);

    for (size_t i = 0; i < extra->entry_count; i++) {
        const nmo_interface_extra_entry_t *entry = &extra->entries[i];

        st = nmo_chunk_write_dword(chunk, entry->type);
        NMO_RETURN_IF_ERROR(st);

        switch (entry->type) {
        case 1: /* fall through */
        case 2:
            st = nmo_chunk_write_object_id(chunk, entry->id1);
            NMO_RETURN_IF_ERROR(st);
            break;
        case 3:
            st = nmo_chunk_write_object_id(chunk, entry->id1);
            NMO_RETURN_IF_ERROR(st);
            st = nmo_chunk_write_object_id(chunk, entry->id2);
            NMO_RETURN_IF_ERROR(st);
            break;
        case 4:
            st = nmo_chunk_write_int(chunk, entry->value);
            NMO_RETURN_IF_ERROR(st);
            break;
        default:
            break;
        }

        /* Sub-entries for version >= 2 */
        if (extra->version >= 2) {
            st = nmo_chunk_write_int(chunk, (int32_t)entry->sub_count);
            NMO_RETURN_IF_ERROR(st);

            for (size_t j = 0; j < entry->sub_count; j++) {
                const nmo_interface_extra_sub_t *sub = &entry->sub_entries[j];

                /* Reverse v2 adjustment: value1 >= 6 -> value1 - 2 */
                int32_t write_value1 = sub->value1;
                if (extra->version == 2 && write_value1 >= 6) {
                    write_value1 -= 2;
                }

                st = nmo_chunk_write_int(chunk, write_value1);
                NMO_RETURN_IF_ERROR(st);
                st = nmo_chunk_write_int(chunk, sub->value2);
                NMO_RETURN_IF_ERROR(st);
                st = nmo_chunk_write_object_id(chunk, sub->id1);
                NMO_RETURN_IF_ERROR(st);

                if (nmo_interface_extra_sub_has_id2(sub->value1)) {
                    st = nmo_chunk_write_object_id(chunk, sub->id2);
                    NMO_RETURN_IF_ERROR(st);
                } else {
                    st = nmo_chunk_write_buffer(chunk,
                        sub->data, sub->data_size);
                    NMO_RETURN_IF_ERROR(st);
                }
            }
        }
    }

    return NMO_OK;
}

/* ================================================================
 * Public writer
 * ================================================================ */

static nmo_status_t nmo_interface_chunk_write_internal(
    nmo_chunk_t *chunk,
    const nmo_interface_data_t *data,
    const nmo_interface_parse_ctx_t *ctx)
{
    if (!chunk || !data) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "interface_chunk_write: NULL argument");
    }
    if (!nmo_interface_version_is_supported(data->version)) {
        return NMO_ERR_INVALID_FORMAT;
    }
    if (data->sub_count > (size_t)INT32_MAX - 1u ||
        (data->sub_count > 0 && data->subs == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_status_t st = nmo_chunk_start_write(chunk);
    NMO_RETURN_IF_ERROR(st);

    /* Version identifier */
    st = nmo_chunk_write_identifier(chunk,
        interface_is_sectioned(data) ? DEV_SECTION_TOP_MARKER : DEV_LEGACY_TOP_MARKER);
    NMO_RETURN_IF_ERROR(st);
    st = nmo_chunk_write_dword(chunk, data->version);
    NMO_RETURN_IF_ERROR(st);

    /* Script marker for sectioned layout */
    if (interface_is_sectioned(data)) {
        st = nmo_chunk_write_identifier(chunk,
            interface_root_is_graph(data)
                ? DEV_SECTION_GRAPH_MARKER
                : DEV_SECTION_SCRIPT_MARKER);
        NMO_RETURN_IF_ERROR(st);
    }

    /* Total behavior count */
    int32_t total_count = (int32_t)(1 + data->sub_count);
    st = nmo_chunk_write_int(chunk, total_count);
    NMO_RETURN_IF_ERROR(st);

    /* Script header section identifier (sectioned only) */
    if (interface_is_sectioned(data)) {
        st = nmo_chunk_write_identifier(chunk,
            interface_root_is_graph(data)
                ? DEV_SECTION_HEADER
                : DEV_SECTION_SCRIPT_HEADER);
        NMO_RETURN_IF_ERROR(st);
    }

    /* Script header */
    st = write_script_header(chunk, data);
    NMO_RETURN_IF_ERROR(st);

    /* Script body */
    if (data->script.body.has_body) {
        st = write_body(chunk, data, ctx, &data->script.body,
                        data->script.behavior_id, 0, !data->script.graph_root);
        NMO_RETURN_IF_ERROR(st);
    }

    /* Sub-behaviors */
    for (size_t i = 0; i < data->sub_count; i++) {
        uint32_t layout_index = (uint32_t)(i + 1);

        if (interface_is_sectioned(data)) {
            st = nmo_chunk_write_identifier(chunk,
                DEV_SECTION_HEADER + layout_index);
            NMO_RETURN_IF_ERROR(st);
        }

        st = write_sub_header(chunk, &data->subs[i]);
        NMO_RETURN_IF_ERROR(st);

        if (data->subs[i].body.has_body) {
            st = write_body(chunk, data, ctx, &data->subs[i].body,
                            data->subs[i].behavior_id, layout_index, false);
            NMO_RETURN_IF_ERROR(st);
        }
    }

    /* Extra data */
    st = write_extra_data(chunk, &data->extra);
    NMO_RETURN_IF_ERROR(st);

    nmo_chunk_close(chunk);
    return NMO_OK;
}

nmo_status_t nmo_interface_chunk_write(
    nmo_chunk_t *chunk,
    const nmo_interface_data_t *data,
    const nmo_interface_parse_ctx_t *ctx)
{
    if (!chunk || !data || !chunk->arena) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_chunk_t *staged = nmo_chunk_create(chunk->arena);
    if (!staged) return NMO_ERR_NOMEM;
    staged->class_id = chunk->class_id;
    staged->data_version = chunk->data_version;
    staged->chunk_version = chunk->chunk_version;
    staged->chunk_class_id = chunk->chunk_class_id;
    staged->chunk_options = chunk->chunk_options;
    staged->file_context = chunk->file_context;

    nmo_status_t result = nmo_interface_chunk_write_internal(
        staged, data, ctx);
    if (result != NMO_OK) return result;
    *chunk = *staged;
    return NMO_OK;
}
