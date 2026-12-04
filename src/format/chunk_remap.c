// chunk_remap.c - Object ID remapping
// Implements: remap_object_ids

#include "format/nmo_chunk_api.h"
#include "format/nmo_chunk.h"
#include "format/nmo_id_remap.h"
#include "core/nmo_utils.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define LIST_SEQUENCE_MARKER 0xFFFFFFFFu

// =============================================================================
// Internal Helpers
// =============================================================================

static nmo_status_t validate_remap_array(const nmo_chunk_array_t *array,
                                         const char *name,
                                         size_t *out_bytes) {
    if (!array || !name || !out_bytes) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments");
    }

    *out_bytes = 0;
    if (array->count == 0) {
        NMO_RETURN_OK();
    }
    if (array->data == NULL || array->count > array->capacity) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Malformed chunk %s array", name);
    }
    if (!nmo_safe_mul_size(array->count, sizeof(uint32_t), out_bytes)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Chunk %s array size overflow", name);
    }

    NMO_RETURN_OK();
}

static int dword_range_fits(size_t start, size_t count, size_t total) {
    return start <= total && count <= total - start;
}

/* The table, and what an id it does not hold becomes (kept when !drop) */
typedef struct chunk_remap_ctx {
    const nmo_id_remap_t *table;
    bool drop;
    nmo_object_id_t unmapped;
    bool allow_zero;
    bool mixed_mode;
    bool top_original_no_file;
    const nmo_id_remap_t *file_index_table;
    const nmo_id_remap_t *object_id_table;
} chunk_remap_ctx_t;

static int remap_single_id(nmo_object_id_t *id_ref, const chunk_remap_ctx_t *remap) {
    if (!id_ref) return 0;

    nmo_object_id_t old_id = *id_ref;
    if (remap->allow_zero && old_id == NMO_OBJECT_ID_INVALID) {
        return 0;
    }

    nmo_object_id_t new_id = 0;
    nmo_status_t result = nmo_id_remap_lookup_id(remap->table, old_id, &new_id);
    if (result == NMO_OK) {
        if ((remap->allow_zero || new_id != 0u) && new_id != old_id) {
            *id_ref = new_id;
            return 1;
        }
    } else if (remap->drop && (remap->allow_zero || old_id != 0u) &&
               old_id != remap->unmapped) {
        *id_ref = remap->unmapped;
        return 1;
    }

    return 0;
}

static int remap_legacy_markers(uint32_t *data, size_t size, const chunk_remap_ctx_t *remap)
{
    static const uint32_t scalar[] = {0xE32BC4C9u, 0x134212E3u, 0xFCBAE9DCu};
    static const uint32_t sequence[] = {0xE192BD47u, 0x13246628u, 0x13EAB3CEu, 0x7891AEFCu, 0x13984562u};
    int changed = 0;
    for (size_t i = 3; i < size; i++) {
        if (memcmp(data + i - 3, scalar, sizeof(scalar)) == 0) {
            changed += remap_single_id(&data[i], remap);
        }
    }
    for (size_t i = 5; i < size; i++) {
        if (memcmp(data + i - 5, sequence, sizeof(sequence)) != 0) continue;
        size_t count = data[i];
        if (!dword_range_fits(i + 1, count, size)) continue;
        for (size_t j = 0; j < count; j++) {
            changed += remap_single_id(&data[i + 1 + j], remap);
        }
    }
    return changed;
}

static nmo_status_t remap_chunk_data_recursive(uint32_t *chunk_data,
                                               size_t data_size,
                                               uint32_t *ids,
                                               size_t id_count,
                                               const chunk_remap_ctx_t *remap,
                                               int *remapped_count) {
    if (!chunk_data || !remap || !remapped_count) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments");
    }

    int local_count = 0;

    // Process object IDs using the ids list
    if (ids && id_count > 0) {
        size_t i = 0;
        while (i < id_count) {
            uint32_t entry = ids[i];

            if (entry != LIST_SEQUENCE_MARKER) {
                // Single object ID at this offset
                if ((size_t) entry >= data_size) {
                    NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                                     "Object ID offset out of bounds");
                }
                nmo_object_id_t *id_ref = (nmo_object_id_t *) &chunk_data[entry];
                local_count += remap_single_id(id_ref, remap);
                i++;
            } else {
                // Sequence of object IDs
                i++;
                if (i >= id_count) {
                    NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                                     "Malformed object ID sequence marker");
                }

                uint32_t sequence_header_offset = ids[i];
                if ((size_t) sequence_header_offset >= data_size) {
                    NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                                     "Object ID sequence offset out of bounds");
                }

                // Sequence format: [count, id1, id2, ...]
                uint32_t count = chunk_data[sequence_header_offset];
                size_t sequence_start = (size_t) sequence_header_offset + 1u;
                if (!dword_range_fits(sequence_start, (size_t) count, data_size)) {
                    NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR,
                                     "Object ID sequence truncated");
                }
                for (uint32_t k = 0; k < count; k++) {
                    nmo_object_id_t *id_ref =
                        (nmo_object_id_t *) &chunk_data[sequence_start + k];
                    local_count += remap_single_id(id_ref, remap);
                }
                i++;
            }
        }
    }

    *remapped_count += local_count;
    NMO_RETURN_OK();
}

typedef struct remap_offset_range {
    size_t start;
    size_t end;
} remap_offset_range_t;

static int cmp_remap_offset_range(const void *a, const void *b) {
    const remap_offset_range_t *ra = (const remap_offset_range_t *)a;
    const remap_offset_range_t *rb = (const remap_offset_range_t *)b;
    if (ra->start < rb->start) return -1;
    if (ra->start > rb->start) return 1;
    if (ra->end < rb->end) return -1;
    if (ra->end > rb->end) return 1;
    return 0;
}

static nmo_status_t remap_check_disjoint_ranges(remap_offset_range_t *ranges,
                                                size_t count) {
    if (count < 2u) {
        return NMO_OK;
    }
    qsort(ranges, count, sizeof(*ranges), cmp_remap_offset_range);
    for (size_t i = 1u; i < count; ++i) {
        if (ranges[i].start < ranges[i - 1u].end) {
            NMO_RETURN_ERROR(NMO_ERR_CORRUPT, NMO_SEVERITY_ERROR,
                             "Duplicate or overlapping sub-chunk reference in remap");
        }
    }
    return NMO_OK;
}

typedef struct embedded_subchunk_view {
    uint32_t child_chunk_version;
    uint32_t data_size;
    uint32_t file_flag;
    uint32_t id_count;
    uint32_t chunk_ref_count;
    size_t data_start;
    size_t ids_start;
    size_t refs_start;
} embedded_subchunk_view_t;

static nmo_status_t parse_embedded_subchunk(const uint32_t *parent_data,
                                            size_t parent_dwords,
                                            size_t header_pos,
                                            uint32_t parent_chunk_version,
                                            embedded_subchunk_view_t *out_view,
                                            bool *out_is_compact) {
    *out_is_compact = false;
    size_t header_dwords = parent_chunk_version > NMO_CHUNK_VERSION1 ? 8u : 7u;
    if (!dword_range_fits(header_pos, 1u, parent_dwords)) {
        NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR,
                         "Sub-chunk header out of bounds");
    }

    uint32_t payload_dwords = parent_data[header_pos];
    size_t total_dwords = 0;
    if (!nmo_safe_add_size(1u, (size_t) payload_dwords, &total_dwords) ||
        !dword_range_fits(header_pos, total_dwords, parent_dwords)) {
        NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR,
                         "Sub-chunk payload out of bounds");
    }
    size_t layout_end = header_pos + total_dwords;

    /* CKStateChunk::IterateAndDo skips the old compact embedded layout.
     * Its payload has no reference tables, even when it contains legacy markers. */
    if (payload_dwords == 0u ||
        (payload_dwords >= 4 && parent_data[header_pos + 2] == payload_dwords - 4)) {
        *out_is_compact = true;
        NMO_RETURN_OK();
    }
    if (total_dwords < header_dwords) {
        NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR,
                         "Sub-chunk header out of bounds");
    }

    uint32_t version_info = parent_data[header_pos + 2];
    uint32_t child_chunk_version = (version_info >> 16) & 0xFFFFu;
    uint32_t data_size = parent_data[header_pos + 3];
    uint32_t file_flag = parent_data[header_pos + 4];
    uint32_t id_count = parent_data[header_pos + 5];
    uint32_t chunk_ref_count = parent_data[header_pos + 6];
    uint32_t manager_count =
        parent_chunk_version > NMO_CHUNK_VERSION1 ? parent_data[header_pos + 7] : 0u;

    size_t data_start = header_pos + header_dwords;
    if (!dword_range_fits(data_start, (size_t) data_size, layout_end)) {
        NMO_RETURN_ERROR(NMO_ERR_CORRUPT, NMO_SEVERITY_ERROR, "Sub-chunk layout mismatch");
    }
    size_t ids_start = data_start + (size_t) data_size;
    if (!dword_range_fits(ids_start, (size_t) id_count, layout_end)) {
        NMO_RETURN_ERROR(NMO_ERR_CORRUPT, NMO_SEVERITY_ERROR, "Sub-chunk layout mismatch");
    }
    size_t refs_start = ids_start + (size_t) id_count;
    if (!dword_range_fits(refs_start, (size_t) chunk_ref_count, layout_end)) {
        NMO_RETURN_ERROR(NMO_ERR_CORRUPT, NMO_SEVERITY_ERROR, "Sub-chunk layout mismatch");
    }
    size_t managers_start = refs_start + (size_t) chunk_ref_count;
    if (!dword_range_fits(managers_start, (size_t) manager_count, layout_end)) {
        NMO_RETURN_ERROR(NMO_ERR_CORRUPT, NMO_SEVERITY_ERROR, "Sub-chunk layout mismatch");
    }

    *out_view = (embedded_subchunk_view_t){
        .child_chunk_version = child_chunk_version,
        .data_size = data_size,
        .file_flag = file_flag,
        .id_count = id_count,
        .chunk_ref_count = chunk_ref_count,
        .data_start = data_start,
        .ids_start = ids_start,
        .refs_start = refs_start,
    };
    NMO_RETURN_OK();
}

static nmo_status_t validate_embedded_ref_ranges(const uint32_t *base_data,
                                                 size_t data_start,
                                                 size_t data_size,
                                                 const uint32_t *refs,
                                                 size_t ref_count) {
    if (ref_count == 0u) {
        return NMO_OK;
    }

    size_t data_end = data_start + data_size;
    remap_offset_range_t stack_ranges[32];
    remap_offset_range_t *ranges = stack_ranges;
    if (ref_count > sizeof(stack_ranges) / sizeof(stack_ranges[0])) {
        size_t ranges_bytes = 0u;
        if (!nmo_safe_mul_size(ref_count, sizeof(*ranges), &ranges_bytes)) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "Sub-chunk reference table overflow");
        }
        ranges = (remap_offset_range_t *)malloc(ranges_bytes);
        if (!ranges) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "Failed to allocate remap range table");
        }
    }
    size_t range_count = 0u;

    for (size_t i = 0; i < ref_count; ++i) {
        uint32_t entry = refs[i];
        if (entry == LIST_SEQUENCE_MARKER) {
            if (i + 1u >= ref_count) {
                if (ranges != stack_ranges) free(ranges);
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                                 "Malformed sub-chunk sequence marker");
            }
            uint32_t seq_pos = refs[++i];
            if (seq_pos >= data_size) {
                if (ranges != stack_ranges) free(ranges);
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                                 "Sub-chunk sequence offset out of bounds");
            }
            size_t seq_abs = data_start + (size_t)seq_pos;
            if (!dword_range_fits(seq_abs, 1u, data_end)) {
                if (ranges != stack_ranges) free(ranges);
                NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR,
                                 "Sub-chunk sequence header out of bounds");
            }
            uint32_t seq_count = base_data[seq_abs];
            size_t cursor = seq_abs + 1u;
            for (uint32_t s = 0; s < seq_count; ++s) {
                if (cursor >= data_end) {
                    if (ranges != stack_ranges) free(ranges);
                    NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR,
                                     "Sub-chunk sequence truncated");
                }
                uint32_t seq_payload_dwords = base_data[cursor];
                size_t seq_total_dwords = 0;
                if (!nmo_safe_add_size(1u, (size_t)seq_payload_dwords, &seq_total_dwords) ||
                    !dword_range_fits(cursor, seq_total_dwords, data_end)) {
                    if (ranges != stack_ranges) free(ranges);
                    NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR,
                                     "Sub-chunk sequence payload out of bounds");
                }
                cursor += seq_total_dwords;
            }
            ranges[range_count++] = (remap_offset_range_t){
                .start = seq_abs,
                .end = cursor,
            };
            continue;
        }

        if (entry >= data_size) {
            if (ranges != stack_ranges) free(ranges);
            NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                             "Sub-chunk reference out of bounds");
        }
        size_t child_header_pos = data_start + (size_t)entry;
        size_t child_end = child_header_pos + 1u;
        if (dword_range_fits(child_header_pos, 1u, data_end)) {
            size_t total = 0;
            if (nmo_safe_add_size(1u, (size_t)base_data[child_header_pos], &total) &&
                dword_range_fits(child_header_pos, total, data_end)) {
                child_end = child_header_pos + total;
            }
        }
        ranges[range_count++] = (remap_offset_range_t){
            .start = child_header_pos,
            .end = child_end,
        };
    }

    nmo_status_t disjoint = remap_check_disjoint_ranges(ranges, range_count);
    if (ranges != stack_ranges) free(ranges);
    return disjoint;
}

static nmo_status_t select_remap_ctx(const chunk_remap_ctx_t *remap,
                                     bool is_legacy_version,
                                     bool is_file_mode,
                                     bool has_refs,
                                     chunk_remap_ctx_t *out_ctx,
                                     bool *out_should_remap) {
    *out_should_remap = false;
    if (!remap->mixed_mode) {
        *out_ctx = *remap;
        *out_should_remap = true;
        return NMO_OK;
    }
    if (!has_refs) {
        return NMO_OK;
    }
    if (!is_legacy_version && is_file_mode) {
        if (remap->file_index_table == NULL) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "Missing file index remap table for file-mode chunk");
        }
        *out_ctx = (chunk_remap_ctx_t){
            .table = remap->file_index_table,
            .drop = true,
            .unmapped = NMO_OBJECT_ID_INVALID,
            .allow_zero = true,
        };
    } else {
        if (remap->object_id_table == NULL) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "Missing object ID remap table for non-file chunk");
        }
        *out_ctx = (chunk_remap_ctx_t){
            .table = remap->object_id_table,
            .drop = true,
            .unmapped = NMO_OBJECT_ID_NONE,
            .allow_zero = false,
        };
    }
    *out_should_remap = true;
    return NMO_OK;
}

static nmo_status_t remap_embedded_subchunk_recursive(uint32_t *parent_data,
                                                       size_t parent_dwords,
                                                       size_t header_pos,
                                                       uint32_t parent_chunk_version,
                                                       int file_mode,
                                                       const chunk_remap_ctx_t *remap,
                                                       int *remapped_count,
                                                       uint32_t depth) {
    if (!parent_data || !remap || !remapped_count) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments");
    }
    if (depth >= NMO_CHUNK_MAX_SUBCHUNK_DEPTH) {
        NMO_RETURN_ERROR(NMO_ERR_CORRUPT, NMO_SEVERITY_ERROR,
                         "Sub-chunk nesting exceeds maximum depth");
    }

    embedded_subchunk_view_t view = {0};
    bool is_compact = false;
    nmo_status_t parse_status = parse_embedded_subchunk(
        parent_data, parent_dwords, header_pos, parent_chunk_version, &view, &is_compact);
    NMO_RETURN_IF_ERROR(parse_status);
    if (is_compact) {
        NMO_RETURN_OK();
    }

    const bool child_file_mode = (view.file_flag == 1u);
    if (remap->mixed_mode || view.file_flag != 0 || !file_mode) {
        const bool is_legacy = view.child_chunk_version < NMO_CHUNK_VERSION1;
        const bool has_refs = is_legacy ? (view.data_size > 0u) : (view.id_count > 0u);
        chunk_remap_ctx_t active_ctx = {0};
        bool should_remap = false;
        nmo_status_t ctx_status = select_remap_ctx(
            remap, is_legacy, child_file_mode, has_refs, &active_ctx, &should_remap);
        NMO_RETURN_IF_ERROR(ctx_status);
        if (should_remap) {
            if (is_legacy) {
                *remapped_count += remap_legacy_markers(
                    &parent_data[view.data_start], view.data_size, &active_ctx);
            } else if (view.id_count > 0) {
                nmo_status_t result = remap_chunk_data_recursive(&parent_data[view.data_start],
                                                                 view.data_size,
                                                                 &parent_data[view.ids_start],
                                                                 view.id_count,
                                                                 &active_ctx,
                                                                 remapped_count);
                NMO_RETURN_IF_ERROR(result);
            }
        }
    }

    if (view.chunk_ref_count > 0) {
        nmo_status_t disjoint = validate_embedded_ref_ranges(
            parent_data, view.data_start, view.data_size,
            &parent_data[view.refs_start], view.chunk_ref_count);
        NMO_RETURN_IF_ERROR(disjoint);

        for (size_t i = 0; i < (size_t)view.chunk_ref_count; ++i) {
            uint32_t entry = parent_data[view.refs_start + i];

            if (entry == LIST_SEQUENCE_MARKER) {
                uint32_t seq_pos = parent_data[view.refs_start + (++i)];
                size_t seq_abs = view.data_start + (size_t)seq_pos;
                uint32_t seq_count = parent_data[seq_abs];
                size_t cursor = seq_abs + 1;

                for (uint32_t s = 0; s < seq_count; ++s) {
                    uint32_t seq_payload_dwords = parent_data[cursor];
                    size_t seq_total_dwords = 1u + (size_t)seq_payload_dwords;

                    nmo_status_t result = remap_embedded_subchunk_recursive(parent_data,
                                                                            parent_dwords,
                                                                            cursor,
                                                                            view.child_chunk_version,
                                                                            file_mode,
                                                                            remap,
                                                                            remapped_count,
                                                                            depth + 1u);
                    NMO_RETURN_IF_ERROR(result);
                    cursor += seq_total_dwords;
                }

                continue;
            }

            size_t child_header_pos = view.data_start + (size_t)entry;
            nmo_status_t result = remap_embedded_subchunk_recursive(parent_data,
                                                                    parent_dwords,
                                                                    child_header_pos,
                                                                    view.child_chunk_version,
                                                                    file_mode,
                                                                    remap,
                                                                    remapped_count,
                                                                    depth + 1u);
            NMO_RETURN_IF_ERROR(result);
        }
    }

    NMO_RETURN_OK();
}

static nmo_status_t remap_object_ids_recursive(nmo_chunk_t *chunk,
                                               const chunk_remap_ctx_t *remap,
                                               int *remapped_count) {
    if (!chunk || !remap || !remapped_count) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments");
    }

    int local_count = 0;
    nmo_status_t result = NMO_OK;

    const bool top_legacy = chunk->chunk_version < NMO_CHUNK_VERSION1;
    const bool top_file_mode =
        !remap->top_original_no_file && (chunk->chunk_options & NMO_CHUNK_OPTION_FILE) != 0u;
    const bool top_has_refs = top_legacy ? (chunk->data.count > 0u) : (chunk->ids.count > 0u);
    chunk_remap_ctx_t top_ctx = {0};
    bool should_remap_top = false;
    result = select_remap_ctx(
        remap, top_legacy, top_file_mode, top_has_refs, &top_ctx, &should_remap_top);
    NMO_RETURN_IF_ERROR(result);

    if (should_remap_top) {
        if (top_legacy) {
            local_count += remap_legacy_markers(chunk->data.data, chunk->data.count, &top_ctx);
        } else if (chunk->ids.count > 0) {
            if (chunk->data.count == 0) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                                 "Chunk has object ID references without data");
            }
            uint32_t *chunk_data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
            uint32_t *chunk_ids = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->ids);
            result = remap_chunk_data_recursive(chunk_data, chunk->data.count,
                                                chunk_ids, chunk->ids.count,
                                                &top_ctx, &local_count);
            NMO_RETURN_IF_ERROR(result);
        }
    }

    // Recursively process embedded sub-chunks in the serialized data stream
    if (chunk->chunk_refs.count > 0) {
        if (chunk->data.count == 0) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                             "Chunk has sub-chunk references without data");
        }
        uint32_t *chunk_data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
        uint32_t *chunk_refs = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->chunk_refs);
        size_t data_size = chunk->data.count;
        result = validate_embedded_ref_ranges(
            chunk_data, 0u, data_size, chunk_refs, chunk->chunk_refs.count);
        NMO_RETURN_IF_ERROR(result);

        for (size_t i = 0; i < chunk->chunk_refs.count; ++i) {
            uint32_t entry = chunk_refs[i];

            if (entry == LIST_SEQUENCE_MARKER) {
                uint32_t seq_pos = chunk_refs[++i];
                size_t seq_abs = (size_t)seq_pos;
                uint32_t seq_count = chunk_data[seq_abs];
                size_t cursor = seq_abs + 1;

                for (uint32_t s = 0; s < seq_count; ++s) {
                    uint32_t payload_dwords = chunk_data[cursor];
                    size_t total_dwords = 1u + (size_t)payload_dwords;

                    result = remap_embedded_subchunk_recursive(chunk_data,
                                                               chunk->data.count,
                                                               cursor,
                                                               chunk->chunk_version,
                                                               (chunk->chunk_options & NMO_CHUNK_OPTION_FILE) != 0,
                                                               remap,
                                                               &local_count,
                                                               1u);
                    NMO_RETURN_IF_ERROR(result);
                    cursor += total_dwords;
                }

                continue;
            }

            result = remap_embedded_subchunk_recursive(chunk_data,
                                                       chunk->data.count,
                                                       (size_t)entry,
                                                       chunk->chunk_version,
                                                       (chunk->chunk_options & NMO_CHUNK_OPTION_FILE) != 0,
                                                       remap,
                                                       &local_count,
                                                       1u);
            NMO_RETURN_IF_ERROR(result);
        }
    }

    *remapped_count += local_count;
    NMO_RETURN_OK();
}

// =============================================================================
// ID Remapping
// =============================================================================

static nmo_status_t chunk_remap_object_ids(nmo_chunk_t *chunk,
                                           const chunk_remap_ctx_t *remap,
                                           nmo_arena_t *scratch);

nmo_status_t nmo_chunk_remap_object_ids_ex(nmo_chunk_t *chunk,
                                            const nmo_id_remap_t *remap,
                                            nmo_arena_t *scratch) {
    if (!chunk || !remap) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments");
    }
    const chunk_remap_ctx_t ctx = {.table = remap, .drop = false, .unmapped = 0};
    return chunk_remap_object_ids(chunk, &ctx, scratch);
}

nmo_status_t nmo_chunk_remap_object_ids_or(nmo_chunk_t *chunk,
                                           const nmo_id_remap_t *remap,
                                           nmo_object_id_t unmapped,
                                           nmo_arena_t *scratch) {
    if (!chunk || !remap) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments");
    }
    const chunk_remap_ctx_t ctx = {
        .table = remap,
        .drop = true,
        .unmapped = unmapped,
        .allow_zero = false,
    };
    return chunk_remap_object_ids(chunk, &ctx, scratch);
}

nmo_status_t nmo_chunk_remap_file_indices(nmo_chunk_t *chunk,
                                          const nmo_id_remap_t *remap,
                                          nmo_object_id_t unmapped,
                                          nmo_arena_t *scratch) {
    if (!chunk || !remap) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments");
    }
    const chunk_remap_ctx_t ctx = {
        .table = remap,
        .drop = true,
        .unmapped = unmapped,
        .allow_zero = true,
    };
    return chunk_remap_object_ids(chunk, &ctx, scratch);
}

static nmo_status_t chunk_remap_object_ids(nmo_chunk_t *chunk,
                                           const chunk_remap_ctx_t *remap,
                                           nmo_arena_t *scratch) {
    if (!chunk || !remap) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments");
    }

    /* Use scratch arena for backup buffers when provided, otherwise fall
       back to chunk->arena (preserves original behaviour for callers that
       do not supply a scratch arena). */
    nmo_arena_t *backup_arena = scratch ? scratch : chunk->arena;
    if (backup_arena == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "No arena available for remap backup");
    }

    void *data_backup = NULL;
    void *ids_backup = NULL;
    void *refs_backup = NULL;
    void *mgrs_backup = NULL;
    size_t data_bytes = 0;
    size_t ids_bytes = 0;
    size_t refs_bytes = 0;
    size_t mgrs_bytes = 0;

    nmo_status_t result = validate_remap_array(&chunk->data, "data", &data_bytes);
    NMO_RETURN_IF_ERROR(result);
    result = validate_remap_array(&chunk->ids, "ids", &ids_bytes);
    NMO_RETURN_IF_ERROR(result);
    result = validate_remap_array(&chunk->chunk_refs, "references", &refs_bytes);
    NMO_RETURN_IF_ERROR(result);
    result = validate_remap_array(&chunk->managers, "managers", &mgrs_bytes);
    NMO_RETURN_IF_ERROR(result);

    if (data_bytes > 0) {
        data_backup = nmo_arena_alloc(backup_arena, data_bytes, 8);
        if (data_backup == NULL) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to allocate chunk data backup");
        }
        memcpy(data_backup, chunk->data.data, data_bytes);
    }

    if (ids_bytes > 0) {
        ids_backup = nmo_arena_alloc(backup_arena, ids_bytes, 8);
        if (ids_backup == NULL) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to allocate chunk ids backup");
        }
        memcpy(ids_backup, chunk->ids.data, ids_bytes);
    }

    if (refs_bytes > 0) {
        refs_backup = nmo_arena_alloc(backup_arena, refs_bytes, 8);
        if (refs_backup == NULL) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to allocate chunk refs backup");
        }
        memcpy(refs_backup, chunk->chunk_refs.data, refs_bytes);
    }

    if (mgrs_bytes > 0) {
        mgrs_backup = nmo_arena_alloc(backup_arena, mgrs_bytes, 8);
        if (mgrs_backup == NULL) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to allocate chunk managers backup");
        }
        memcpy(mgrs_backup, chunk->managers.data, mgrs_bytes);
    }

    int remapped_count = 0;
    result = remap_object_ids_recursive(chunk, remap, &remapped_count);
    if (result != NMO_OK) {
        if (data_backup != NULL && chunk->data.data != NULL) {
            memcpy(chunk->data.data, data_backup, data_bytes);
        }
        if (ids_backup != NULL && chunk->ids.data != NULL) {
            memcpy(chunk->ids.data, ids_backup, ids_bytes);
        }
        if (refs_backup != NULL && chunk->chunk_refs.data != NULL) {
            memcpy(chunk->chunk_refs.data, refs_backup, refs_bytes);
        }
        if (mgrs_backup != NULL && chunk->managers.data != NULL) {
            memcpy(chunk->managers.data, mgrs_backup, mgrs_bytes);
        }
    }

    return result;
}

nmo_status_t nmo_chunk_remap_object_ids(nmo_chunk_t *chunk,
                                        const nmo_id_remap_t *remap) {
    return nmo_chunk_remap_object_ids_ex(chunk, remap, NULL);
}

void nmo_chunk_clear_file_context_recursive(nmo_chunk_t *chunk) {
    if (chunk == NULL) {
        return;
    }
    nmo_chunk_set_file_context(chunk, NULL);
    if (chunk->chunks.count > 0u &&
        (chunk->chunks.data == NULL || chunk->chunks.count > chunk->chunks.capacity)) {
        return;
    }
    nmo_chunk_t **subs = (nmo_chunk_t **)chunk->chunks.data;
    for (size_t i = 0; i < chunk->chunks.count; ++i) {
        nmo_chunk_clear_file_context_recursive(subs[i]);
    }
}

static void classify_chunk_remap(bool is_legacy_version,
                                 bool is_file_mode,
                                 size_t data_count,
                                 size_t id_count,
                                 nmo_chunk_remap_info_t *out_info) {
    if (is_legacy_version) {
        if (data_count > 0u) {
            out_info->needs_object_id_remap = true;
        }
        return;
    }
    if (is_file_mode) {
        if (id_count > 0u) {
            out_info->needs_file_index_remap = true;
        } else if (data_count > 0u) {
            out_info->has_opaque_file_data = true;
        }
        return;
    }
    if (id_count > 0u) {
        out_info->needs_object_id_remap = true;
    }
}

static nmo_status_t analyze_embedded_subchunk_recursive(const uint32_t *parent_data,
                                                          size_t parent_dwords,
                                                          size_t header_pos,
                                                          uint32_t parent_chunk_version,
                                                          nmo_chunk_remap_info_t *out_info,
                                                          uint32_t depth) {
    if (depth >= NMO_CHUNK_MAX_SUBCHUNK_DEPTH) {
        NMO_RETURN_ERROR(NMO_ERR_CORRUPT, NMO_SEVERITY_ERROR,
                         "Sub-chunk nesting exceeds maximum depth");
    }

    embedded_subchunk_view_t view = {0};
    bool is_compact = false;
    nmo_status_t parse_status = parse_embedded_subchunk(
        parent_data, parent_dwords, header_pos, parent_chunk_version, &view, &is_compact);
    NMO_RETURN_IF_ERROR(parse_status);
    if (is_compact) {
        NMO_RETURN_OK();
    }

    classify_chunk_remap(
        view.child_chunk_version < NMO_CHUNK_VERSION1,
        view.file_flag == 1u,
        (size_t)view.data_size,
        (size_t)view.id_count,
        out_info);

    if (view.chunk_ref_count > 0u) {
        nmo_status_t disjoint = validate_embedded_ref_ranges(
            parent_data, view.data_start, view.data_size,
            &parent_data[view.refs_start], view.chunk_ref_count);
        NMO_RETURN_IF_ERROR(disjoint);

        for (size_t i = 0; i < (size_t)view.chunk_ref_count; ++i) {
            uint32_t entry = parent_data[view.refs_start + i];
            if (entry == LIST_SEQUENCE_MARKER) {
                uint32_t seq_pos = parent_data[view.refs_start + (++i)];
                size_t seq_abs = view.data_start + (size_t)seq_pos;
                uint32_t seq_count = parent_data[seq_abs];
                size_t cursor = seq_abs + 1u;

                for (uint32_t s = 0; s < seq_count; ++s) {
                    uint32_t seq_payload_dwords = parent_data[cursor];
                    size_t seq_total_dwords = 1u + (size_t)seq_payload_dwords;
                    nmo_status_t st = analyze_embedded_subchunk_recursive(
                        parent_data, parent_dwords, cursor, view.child_chunk_version,
                        out_info, depth + 1u);
                    NMO_RETURN_IF_ERROR(st);
                    cursor += seq_total_dwords;
                }
                continue;
            }

            size_t child_header_pos = view.data_start + (size_t)entry;
            nmo_status_t st = analyze_embedded_subchunk_recursive(
                parent_data, parent_dwords, child_header_pos, view.child_chunk_version,
                out_info, depth + 1u);
            NMO_RETURN_IF_ERROR(st);
        }
    }

    NMO_RETURN_OK();
}

static nmo_status_t analyze_chunk_recursive(const nmo_chunk_t *chunk,
                                            uint32_t flags,
                                            nmo_chunk_remap_info_t *out_info,
                                            uint32_t depth) {
    if (depth >= NMO_CHUNK_MAX_SUBCHUNK_DEPTH) {
        NMO_RETURN_ERROR(NMO_ERR_CORRUPT, NMO_SEVERITY_ERROR,
                         "Sub-chunk nesting exceeds maximum depth");
    }

    size_t dummy = 0u;
    NMO_RETURN_IF_ERROR(validate_remap_array(&chunk->data, "data", &dummy));
    NMO_RETURN_IF_ERROR(validate_remap_array(&chunk->ids, "ids", &dummy));
    NMO_RETURN_IF_ERROR(validate_remap_array(&chunk->chunk_refs, "references", &dummy));
    NMO_RETURN_IF_ERROR(validate_remap_array(&chunk->managers, "managers", &dummy));

    const bool top_file_mode =
        (flags & NMO_CHUNK_REMAP_ORIGINAL_NO_FILE) == 0u &&
        (chunk->chunk_options & NMO_CHUNK_OPTION_FILE) != 0u;
    classify_chunk_remap(
        chunk->chunk_version < NMO_CHUNK_VERSION1,
        top_file_mode,
        chunk->data.count,
        chunk->ids.count,
        out_info);

    if (chunk->chunk_refs.count > 0u) {
        if (chunk->data.count == 0u) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                             "Chunk has sub-chunk references without data");
        }
        const uint32_t *chunk_data = (const uint32_t *)chunk->data.data;
        const uint32_t *chunk_refs = (const uint32_t *)chunk->chunk_refs.data;
        nmo_status_t st = validate_embedded_ref_ranges(
            chunk_data, 0u, chunk->data.count, chunk_refs, chunk->chunk_refs.count);
        NMO_RETURN_IF_ERROR(st);

        for (size_t i = 0; i < chunk->chunk_refs.count; ++i) {
            uint32_t entry = chunk_refs[i];
            if (entry == LIST_SEQUENCE_MARKER) {
                uint32_t seq_pos = chunk_refs[++i];
                size_t seq_abs = (size_t)seq_pos;
                uint32_t seq_count = chunk_data[seq_abs];
                size_t cursor = seq_abs + 1u;

                for (uint32_t s = 0; s < seq_count; ++s) {
                    uint32_t payload_dwords = chunk_data[cursor];
                    size_t total_dwords = 1u + (size_t)payload_dwords;
                    st = analyze_embedded_subchunk_recursive(
                        chunk_data, chunk->data.count, cursor, chunk->chunk_version,
                        out_info, depth + 1u);
                    NMO_RETURN_IF_ERROR(st);
                    cursor += total_dwords;
                }
                continue;
            }

            st = analyze_embedded_subchunk_recursive(
                chunk_data, chunk->data.count, (size_t)entry, chunk->chunk_version,
                out_info, depth + 1u);
            NMO_RETURN_IF_ERROR(st);
        }
    }

    if (chunk->chunks.count > 0u &&
        (chunk->chunks.data == NULL || chunk->chunks.count > chunk->chunks.capacity)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Malformed chunk sub-chunk pointer array");
    }
    nmo_chunk_t *const *subs = (nmo_chunk_t *const *)chunk->chunks.data;
    for (size_t i = 0; i < chunk->chunks.count; ++i) {
        if (subs[i] != NULL) {
            nmo_status_t st = analyze_chunk_recursive(
                subs[i], NMO_CHUNK_REMAP_DEFAULT, out_info, depth + 1u);
            NMO_RETURN_IF_ERROR(st);
        }
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_analyze_remap(const nmo_chunk_t *chunk,
                                     uint32_t flags,
                                     nmo_chunk_remap_info_t *out_info) {
    if (out_info != NULL) {
        memset(out_info, 0, sizeof(*out_info));
    }
    if (chunk == NULL || out_info == NULL ||
        (flags & ~(uint32_t)NMO_CHUNK_REMAP_ORIGINAL_NO_FILE) != 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments");
    }
    return analyze_chunk_recursive(chunk, flags, out_info, 0u);
}

static nmo_status_t remap_mixed_ids_recursive(nmo_chunk_t *chunk,
                                              const nmo_id_remap_t *file_index_remap,
                                              const nmo_id_remap_t *object_id_remap,
                                              uint32_t flags,
                                              nmo_arena_t *scratch,
                                              uint32_t depth) {
    if (depth >= NMO_CHUNK_MAX_SUBCHUNK_DEPTH) {
        NMO_RETURN_ERROR(NMO_ERR_CORRUPT, NMO_SEVERITY_ERROR,
                         "Sub-chunk nesting exceeds maximum depth");
    }

    const chunk_remap_ctx_t ctx = {
        .mixed_mode = true,
        .top_original_no_file = (flags & NMO_CHUNK_REMAP_ORIGINAL_NO_FILE) != 0u,
        .file_index_table = file_index_remap,
        .object_id_table = object_id_remap,
    };
    nmo_status_t st = chunk_remap_object_ids(chunk, &ctx, scratch);
    NMO_RETURN_IF_ERROR(st);

    if (chunk->chunks.count > 0u &&
        (chunk->chunks.data == NULL || chunk->chunks.count > chunk->chunks.capacity)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Malformed chunk sub-chunk pointer array");
    }
    nmo_chunk_t **subs = (nmo_chunk_t **)chunk->chunks.data;
    for (size_t i = 0; i < chunk->chunks.count; ++i) {
        if (subs[i] != NULL) {
            st = remap_mixed_ids_recursive(
                subs[i], file_index_remap, object_id_remap,
                NMO_CHUNK_REMAP_DEFAULT, scratch, depth + 1u);
            NMO_RETURN_IF_ERROR(st);
        }
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_remap_mixed_ids(nmo_chunk_t *chunk,
                                       const nmo_id_remap_t *file_index_remap,
                                       const nmo_id_remap_t *object_id_remap,
                                       uint32_t flags,
                                       nmo_arena_t *scratch) {
    if (chunk == NULL || (flags & ~(uint32_t)NMO_CHUNK_REMAP_ORIGINAL_NO_FILE) != 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments");
    }
    return remap_mixed_ids_recursive(
        chunk, file_index_remap, object_id_remap, flags, scratch, 0u);
}
