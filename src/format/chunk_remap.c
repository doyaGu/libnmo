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
} chunk_remap_ctx_t;

static int remap_single_id(nmo_object_id_t *id_ref, const chunk_remap_ctx_t *remap) {
    if (!id_ref) return 0;

    nmo_object_id_t old_id = *id_ref;
    nmo_object_id_t new_id;

    nmo_status_t result = nmo_id_remap_lookup_id(remap->table, old_id, &new_id);
    if (result == NMO_OK) {
        if (new_id != 0 && new_id != old_id) {
            *id_ref = new_id;
            return 1;
        }
    } else if (remap->drop && old_id != 0 && old_id != remap->unmapped) {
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

    size_t header_bytes =
        sizeof(uint32_t) + /* size */
        sizeof(uint32_t) + /* class_id */
        sizeof(uint32_t) + /* version_info */
        sizeof(uint32_t) + /* data_size */
        sizeof(uint32_t) + /* file_flag */
        sizeof(uint32_t) + /* id_count */
        sizeof(uint32_t);  /* chunk_count */
    if (parent_chunk_version > NMO_CHUNK_VERSION1) {
        header_bytes += sizeof(uint32_t); /* manager_count */
    }
    const size_t header_dwords = header_bytes / sizeof(uint32_t);
    /* Layout written by nmo_chunk_write_sub_chunk:
     * [size][class_id][version_info][data_size][file_flag][id_count][chunk_count][manager_count?]
     * followed by: data[data_size], ids[id_count], chunk_refs[chunk_count], managers[manager_count]
     */
    if (!dword_range_fits(header_pos, 1u, parent_dwords)) {
        NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR, "Sub-chunk header out of bounds");
    }

    uint32_t payload_dwords = parent_data[header_pos];
    size_t total_dwords = 0;
    if (!nmo_safe_add_size(1u, (size_t) payload_dwords, &total_dwords) ||
        !dword_range_fits(header_pos, total_dwords, parent_dwords)) {
        NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR, "Sub-chunk payload out of bounds");
    }
    size_t layout_end = header_pos + total_dwords;

    /* CKStateChunk::IterateAndDo skips the old compact embedded layout.
     * Its payload has no reference tables, even when it contains legacy markers. */
    if (payload_dwords >= 4 && parent_data[header_pos + 2] == payload_dwords - 4) {
        NMO_RETURN_OK();
    }
    if (!dword_range_fits(header_pos, header_dwords, parent_dwords)) {
        NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR, "Sub-chunk header out of bounds");
    }

    uint32_t version_info = parent_data[header_pos + 2];
    uint32_t child_chunk_version = (version_info >> 16) & 0xFFFFu;

    uint32_t data_size = parent_data[header_pos + 3];
    uint32_t id_count = parent_data[header_pos + 5];
    uint32_t chunk_ref_count = parent_data[header_pos + 6];
    uint32_t manager_count = 0;
    if (parent_chunk_version > NMO_CHUNK_VERSION1) {
        manager_count = parent_data[header_pos + 7];
    }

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

    /* In a file chunk, a sub-chunk written without a file (file_flag 0) does
       not hold file indices; CKStateChunk returns its object ids untouched. */
    const uint32_t file_flag = parent_data[header_pos + 4];
    if (file_flag != 0 || !file_mode) {
        if (child_chunk_version < NMO_CHUNK_VERSION1) {
            *remapped_count += remap_legacy_markers(&parent_data[data_start], data_size, remap);
        } else if (id_count > 0) {
            nmo_status_t result = remap_chunk_data_recursive(&parent_data[data_start],
                                                             data_size,
                                                             &parent_data[ids_start],
                                                             id_count,
                                                             remap,
                                                             remapped_count);
            NMO_RETURN_IF_ERROR(result);
        }
    }

    if (chunk_ref_count > 0) {
        size_t data_end = data_start + (size_t)data_size;
        remap_offset_range_t stack_ranges[32];
        remap_offset_range_t *ranges = stack_ranges;
        if (chunk_ref_count > sizeof(stack_ranges) / sizeof(stack_ranges[0])) {
            size_t ranges_bytes = 0u;
            if (!nmo_safe_mul_size((size_t)chunk_ref_count, sizeof(*ranges), &ranges_bytes)) {
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Sub-chunk reference table overflow");
            }
            ranges = (remap_offset_range_t *)malloc(ranges_bytes);
            if (!ranges) {
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to allocate remap range table");
            }
        }
        size_t range_count = 0u;

        for (size_t i = 0; i < (size_t)chunk_ref_count; ++i) {
            uint32_t entry = parent_data[refs_start + i];

            if (entry == LIST_SEQUENCE_MARKER) {
                if (i + 1 >= (size_t)chunk_ref_count) {
                    if (ranges != stack_ranges) free(ranges);
                    NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Malformed sub-chunk sequence marker");
                }

                uint32_t seq_pos = parent_data[refs_start + (++i)];
                if (seq_pos >= data_size) {
                    if (ranges != stack_ranges) free(ranges);
                    NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Sub-chunk sequence offset out of bounds");
                }

                size_t seq_abs = data_start + (size_t)seq_pos;
                if (!dword_range_fits(seq_abs, 1u, data_end)) {
                    if (ranges != stack_ranges) free(ranges);
                    NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR, "Sub-chunk sequence header out of bounds");
                }

                uint32_t seq_count = parent_data[seq_abs];
                size_t cursor = seq_abs + 1;

                for (uint32_t s = 0; s < seq_count; ++s) {
                    if (cursor >= data_end) {
                        if (ranges != stack_ranges) free(ranges);
                        NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR, "Sub-chunk sequence truncated");
                    }

                    uint32_t seq_payload_dwords = parent_data[cursor];
                    size_t seq_total_dwords = 0;
                    if (!nmo_safe_add_size(1u, (size_t) seq_payload_dwords, &seq_total_dwords) ||
                        !dword_range_fits(cursor, seq_total_dwords, data_end)) {
                        if (ranges != stack_ranges) free(ranges);
                        NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR, "Sub-chunk sequence payload out of bounds");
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
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Sub-chunk reference out of bounds");
            }

            size_t child_header_pos = data_start + (size_t)entry;
            size_t child_end = child_header_pos + 1u;
            if (dword_range_fits(child_header_pos, 1u, data_end)) {
                size_t total = 0;
                if (nmo_safe_add_size(1u, (size_t)parent_data[child_header_pos], &total) &&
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
        NMO_RETURN_IF_ERROR(disjoint);

        for (size_t i = 0; i < (size_t)chunk_ref_count; ++i) {
            uint32_t entry = parent_data[refs_start + i];

            if (entry == LIST_SEQUENCE_MARKER) {
                uint32_t seq_pos = parent_data[refs_start + (++i)];
                size_t seq_abs = data_start + (size_t)seq_pos;
                uint32_t seq_count = parent_data[seq_abs];
                size_t cursor = seq_abs + 1;

                for (uint32_t s = 0; s < seq_count; ++s) {
                    uint32_t seq_payload_dwords = parent_data[cursor];
                    size_t seq_total_dwords = 1u + (size_t)seq_payload_dwords;

                    nmo_status_t result = remap_embedded_subchunk_recursive(parent_data,
                                                                            parent_dwords,
                                                                            cursor,
                                                                            child_chunk_version,
                                                                            file_mode,
                                                                            remap,
                                                                            remapped_count,
                                                                            depth + 1u);
                    NMO_RETURN_IF_ERROR(result);
                    cursor += seq_total_dwords;
                }

                continue;
            }

            size_t child_header_pos = data_start + (size_t)entry;
            nmo_status_t result = remap_embedded_subchunk_recursive(parent_data,
                                                                    parent_dwords,
                                                                    child_header_pos,
                                                                    child_chunk_version,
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

    if (chunk->chunk_version < NMO_CHUNK_VERSION1) {
        local_count += remap_legacy_markers(chunk->data.data, chunk->data.count, remap);
    } else {
        // Remap IDs in this chunk's data buffer
        if (chunk->ids.count > 0) {
            if (chunk->data.count == 0) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                                 "Chunk has object ID references without data");
            }
            uint32_t *chunk_data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
            uint32_t *chunk_ids = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->ids);
            result = remap_chunk_data_recursive(chunk_data, chunk->data.count,
                                                chunk_ids, chunk->ids.count,
                                                remap, &local_count);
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
        remap_offset_range_t stack_ranges[32];
        remap_offset_range_t *ranges = stack_ranges;
        if (chunk->chunk_refs.count > sizeof(stack_ranges) / sizeof(stack_ranges[0])) {
            size_t ranges_bytes = 0u;
            if (!nmo_safe_mul_size(chunk->chunk_refs.count, sizeof(*ranges), &ranges_bytes)) {
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Sub-chunk reference table overflow");
            }
            ranges = (remap_offset_range_t *)malloc(ranges_bytes);
            if (!ranges) {
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to allocate remap range table");
            }
        }
        size_t range_count = 0u;

        for (size_t i = 0; i < chunk->chunk_refs.count; ++i) {
            uint32_t entry = chunk_refs[i];

            if (entry == LIST_SEQUENCE_MARKER) {
                if (i + 1 >= chunk->chunk_refs.count) {
                    if (ranges != stack_ranges) free(ranges);
                    NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Malformed sub-chunk sequence marker");
                }

                uint32_t seq_pos = chunk_refs[++i];
                if (seq_pos >= data_size) {
                    if (ranges != stack_ranges) free(ranges);
                    NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Sub-chunk sequence offset out of bounds");
                }

                size_t seq_abs = (size_t)seq_pos;
                if (!dword_range_fits(seq_abs, 1u, data_size)) {
                    if (ranges != stack_ranges) free(ranges);
                    NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR, "Sub-chunk sequence header out of bounds");
                }

                uint32_t seq_count = chunk_data[seq_abs];
                size_t cursor = seq_abs + 1;

                for (uint32_t s = 0; s < seq_count; ++s) {
                    if (cursor >= data_size) {
                        if (ranges != stack_ranges) free(ranges);
                        NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR, "Sub-chunk sequence truncated");
                    }

                    uint32_t payload_dwords = chunk_data[cursor];
                    size_t total_dwords = 0;
                    if (!nmo_safe_add_size(1u, (size_t) payload_dwords, &total_dwords) ||
                        !dword_range_fits(cursor, total_dwords, data_size)) {
                        if (ranges != stack_ranges) free(ranges);
                        NMO_RETURN_ERROR(NMO_ERR_TRUNCATED_CHUNK, NMO_SEVERITY_ERROR, "Sub-chunk sequence payload out of bounds");
                    }
                    cursor += total_dwords;
                }

                ranges[range_count++] = (remap_offset_range_t){
                    .start = seq_abs,
                    .end = cursor,
                };
                continue;
            }

            if (entry >= data_size) {
                if (ranges != stack_ranges) free(ranges);
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Sub-chunk reference out of bounds");
            }

            size_t child_end = (size_t)entry + 1u;
            if (dword_range_fits((size_t)entry, 1u, data_size)) {
                size_t total = 0;
                if (nmo_safe_add_size(1u, (size_t)chunk_data[entry], &total) &&
                    dword_range_fits((size_t)entry, total, data_size)) {
                    child_end = (size_t)entry + total;
                }
            }
            ranges[range_count++] = (remap_offset_range_t){
                .start = (size_t)entry,
                .end = child_end,
            };
        }

        result = remap_check_disjoint_ranges(ranges, range_count);
        if (ranges != stack_ranges) free(ranges);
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
    const chunk_remap_ctx_t ctx = {.table = remap, .drop = true, .unmapped = unmapped};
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
