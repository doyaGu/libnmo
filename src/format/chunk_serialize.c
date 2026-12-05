/**
 * @file chunk_serialize.c
 * @brief CKStateChunk binary serialization and size calculation.
 */

#include "chunk_internal.h"
#include "chunk_serialization_internal.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/**
 * @brief Write helper for serialization
 */
typedef struct nmo_write_ctx {
    uint8_t *buffer;
    size_t pos;
    size_t size;
} nmo_write_ctx_t;


/**
 * @brief Write bytes to buffer
 */
static nmo_status_t write_bytes(nmo_write_ctx_t *ctx, const void *data, size_t len) {
    if (ctx->pos > ctx->size || len > ctx->size - ctx->pos) {
        NMO_RETURN_ERROR(NMO_ERR_BUFFER_OVERRUN, NMO_SEVERITY_ERROR, "Write buffer overrun");
    }
    memcpy(ctx->buffer + ctx->pos, data, len);
    ctx->pos += len;
    NMO_RETURN_OK();
}

/**
 * @brief Write uint32_t value
 */
static nmo_status_t write_u32(nmo_write_ctx_t *ctx, uint32_t value) {
    return write_bytes(ctx, &value, sizeof(uint32_t));
}

/**
 * @brief Read bytes from buffer
 */

/**
 * @brief Compute option flags for serialization
 *
 * CKStateChunk does not serialize ID lists in file mode. We keep internal
 * ID tracking for remap, but omit IDS from serialized options when FILE is set.
 */
uint32_t nmo_chunk_compute_option_flags(const nmo_chunk_t *chunk) {
    uint32_t option_flags = chunk ? chunk->chunk_options : 0;

    /* Only serialize IDS when not in file mode */
    if ((option_flags & NMO_CHUNK_OPTION_FILE) == 0) {
        if (chunk && chunk->ids.count > 0) {
            option_flags |= NMO_CHUNK_OPTION_IDS;
        }
    } else {
        option_flags &= ~NMO_CHUNK_OPTION_IDS;
    }

    if (chunk && chunk->chunk_refs.count > 0) {
        option_flags |= NMO_CHUNK_OPTION_CHN;
    }
    if (chunk && chunk->managers.count > 0) {
        option_flags |= NMO_CHUNK_OPTION_MAN;
    }

    return option_flags;
}

static nmo_status_t chunk_validate_serialized_array(
    const nmo_chunk_array_t *array)
{
    if (array == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (array->count > UINT32_MAX) return NMO_ERR_INVALID_ARGUMENT;
    if (!nmo_chunk_array_state_is_valid(array, sizeof(uint32_t))) {
        return NMO_ERR_INVALID_STATE;
    }
    return NMO_OK;
}

static nmo_status_t chunk_validate_serializable(const nmo_chunk_t *chunk,
                                                uint32_t option_flags) {
    nmo_status_t result = chunk_validate_serialized_array(&chunk->data);
    if (result != NMO_OK) return result;
    if ((option_flags & NMO_CHUNK_OPTION_IDS) != 0) {
        result = chunk_validate_serialized_array(&chunk->ids);
        if (result != NMO_OK) return result;
    }
    if ((option_flags & NMO_CHUNK_OPTION_CHN) != 0) {
        result = chunk_validate_serialized_array(&chunk->chunk_refs);
        if (result != NMO_OK) return result;
    }
    if ((option_flags & NMO_CHUNK_OPTION_MAN) != 0) {
        result = chunk_validate_serialized_array(&chunk->managers);
        if (result != NMO_OK) return result;
    }
    return NMO_OK;
}

static int chunk_add_dwords(size_t *total_dwords, size_t count) {
    return nmo_safe_add_size(*total_dwords, count, total_dwords);
}

/**
 * @brief Calculate serialized size of a chunk
 */
static nmo_status_t chunk_calc_size(const nmo_chunk_t *chunk,
                                    size_t *out_size) {
    const uint32_t option_flags = nmo_chunk_compute_option_flags(chunk);
    size_t total_dwords = 2; /* Version info + chunk size. */

    if (!chunk_add_dwords(&total_dwords, chunk->data.count)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if ((option_flags & NMO_CHUNK_OPTION_IDS) != 0 &&
        (!chunk_add_dwords(&total_dwords, 1) ||
         !chunk_add_dwords(&total_dwords, chunk->ids.count))) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if ((option_flags & NMO_CHUNK_OPTION_CHN) != 0 &&
        (!chunk_add_dwords(&total_dwords, 1) ||
         !chunk_add_dwords(&total_dwords, chunk->chunk_refs.count))) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if ((option_flags & NMO_CHUNK_OPTION_MAN) != 0 &&
        (!chunk_add_dwords(&total_dwords, 1) ||
         !chunk_add_dwords(&total_dwords, chunk->managers.count))) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (!nmo_safe_mul_size(total_dwords, sizeof(uint32_t), out_size)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return NMO_OK;
}

static int cmp_chunk_offset_range_start(const void *a, const void *b) {
    const size_t sa = *(const size_t *)a;
    const size_t sb = *(const size_t *)b;
    return (sa > sb) - (sa < sb);
}

nmo_status_t nmo_chunk_validate_offset_list(const nmo_chunk_t *chunk,
                                               const nmo_chunk_array_t *list,
                                               const char *label) {
    if (chunk == NULL || list == NULL || label == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments to offset list validation");
    }

    (void)label;

    if (list->count == 0) {
        NMO_RETURN_OK();
    }

    if (chunk->data.count == 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Offset list present but chunk has no data");
    }
    if (list->data == NULL || chunk->data.data == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Offset list or chunk data is missing");
    }

    const uint32_t *entries = NMO_ARENA_ARRAY_DATA(uint32_t, list);
    const uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    size_t entry_count = list->count;
    const bool check_unique = (strcmp(label, "chunk_refs") == 0);
    size_t stack_offsets[32];
    size_t *offsets = NULL;
    size_t offset_count = 0u;

    if (check_unique && entry_count > 1u) {
        if (entry_count <= sizeof(stack_offsets) / sizeof(stack_offsets[0])) {
            offsets = stack_offsets;
        } else {
            if (entry_count > SIZE_MAX / sizeof(*offsets)) {
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "Offset list too large to validate");
            }
            offsets = (size_t *)malloc(entry_count * sizeof(*offsets));
            if (offsets == NULL) {
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                 "Failed to allocate offset list validation table");
            }
        }
    }

    for (size_t i = 0; i < entry_count; i++) {
        uint32_t value = entries[i];

        if (value == 0xFFFFFFFFu) {
            if (i + 1 >= entry_count) {
                if (offsets != NULL && offsets != stack_offsets) free(offsets);
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Sequence marker missing offset in offset list");
            }

            uint32_t seq_pos = entries[++i];
            if (seq_pos >= chunk->data.count) {
                if (offsets != NULL && offsets != stack_offsets) free(offsets);
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Sequence offset out of bounds in offset list");
            }

            uint32_t seq_count = data[seq_pos];
            const size_t sequence_data_pos = (size_t)seq_pos + 1u;
            if (sequence_data_pos > chunk->data.count ||
                (size_t)seq_count > chunk->data.count - sequence_data_pos) {
                if (offsets != NULL && offsets != stack_offsets) free(offsets);
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Sequence count exceeds chunk data bounds");
            }

            if (offsets != NULL) {
                offsets[offset_count++] = (size_t)seq_pos;
            }
            continue;
        }

        if (value >= chunk->data.count) {
            if (offsets != NULL && offsets != stack_offsets) free(offsets);
            NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Offset entry out of bounds");
        }
        if (offsets != NULL) {
            offsets[offset_count++] = (size_t)value;
        }
    }

    if (offsets != NULL && offset_count > 1u) {
        qsort(offsets, offset_count, sizeof(*offsets), cmp_chunk_offset_range_start);
        for (size_t i = 1u; i < offset_count; ++i) {
            if (offsets[i] == offsets[i - 1u]) {
                if (offsets != stack_offsets) free(offsets);
                NMO_RETURN_ERROR(NMO_ERR_CORRUPT, NMO_SEVERITY_ERROR,
                                 "Duplicate sub-chunk reference offset");
            }
        }
    }
    if (offsets != NULL && offsets != stack_offsets) {
        free(offsets);
    }

    NMO_RETURN_OK();
}

/**
 * @brief Serialize chunk recursively
 */
static nmo_status_t chunk_serialize_internal(const nmo_chunk_t *chunk, nmo_write_ctx_t *ctx) {
    nmo_status_t result;
    uint32_t option_flags = nmo_chunk_compute_option_flags(chunk);

    /* Pack version info:
     * versionInfo = (dataVersion | (chunkClassID << 8)) |
     *               ((chunkVersion | (chunkOptions << 8)) << 16)
     */
    uint32_t version_info = 0;
    uint8_t class_id_byte = (chunk->chunk_class_id != 0) ?
                            chunk->chunk_class_id :
                            (uint8_t) (chunk->class_id & 0xFF);
    version_info |= (chunk->data_version & 0xFF);
    version_info |= ((uint32_t) (class_id_byte & 0xFFu) << 8);
    version_info |= ((chunk->chunk_version & 0xFF) << 16);
    version_info |= ((option_flags & 0xFF) << 24);

    /* Write version info */
    result = write_u32(ctx, version_info);
    NMO_RETURN_IF_ERROR(result);

    /* Write chunk size in DWORDs */
    result = write_u32(ctx, (uint32_t) chunk->data.count);
    NMO_RETURN_IF_ERROR(result);

    /* Write data buffer */
    if (chunk->data.count > 0) {
        const uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
        result = write_bytes(ctx, data, chunk->data.count * 4);
        NMO_RETURN_IF_ERROR(result);
    }

    /* Write IDs list if present */
    if (option_flags & NMO_CHUNK_OPTION_IDS) {
        result = write_u32(ctx, (uint32_t) chunk->ids.count);
        NMO_RETURN_IF_ERROR(result);
        if (chunk->ids.count > 0) {
            const uint32_t *ids = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->ids);
            result = write_bytes(ctx, ids, chunk->ids.count * 4);
            NMO_RETURN_IF_ERROR(result);
        }
    }

    /* Write sub-chunks if present */
    if (option_flags & NMO_CHUNK_OPTION_CHN) {
        result = write_u32(ctx, (uint32_t) chunk->chunk_refs.count);
        NMO_RETURN_IF_ERROR(result);
        if (chunk->chunk_refs.count > 0) {
            const uint32_t *refs = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->chunk_refs);
            result = write_bytes(ctx, refs, chunk->chunk_refs.count * 4);
            NMO_RETURN_IF_ERROR(result);
        }
    }

    /* Write managers list if present */
    if (option_flags & NMO_CHUNK_OPTION_MAN) {
        result = write_u32(ctx, (uint32_t) chunk->managers.count);
        NMO_RETURN_IF_ERROR(result);
        if (chunk->managers.count > 0) {
            const uint32_t *managers = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->managers);
            result = write_bytes(ctx, managers, chunk->managers.count * 4);
            NMO_RETURN_IF_ERROR(result);
        }
    }

    NMO_RETURN_OK();
}

/**
 * Serialize chunk to binary format
 */
nmo_status_t nmo_chunk_serialize(const nmo_chunk_t *chunk,
                                 void **out_data,
                                 size_t *out_size,
                                 nmo_arena_t *arena) {
    if (out_data != NULL) {
        *out_data = NULL;
    }
    if (out_size != NULL) {
        *out_size = 0;
    }

    /* Validate arguments */
    if (!chunk || !out_data || !out_size || !arena) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments to chunk_serialize");
    }

    const uint32_t option_flags = nmo_chunk_compute_option_flags(chunk);
    nmo_status_t result = chunk_validate_serializable(chunk, option_flags);
    NMO_RETURN_IF_ERROR(result);

    /* Calculate total size */
    size_t total_size = 0;
    result = chunk_calc_size(chunk, &total_size);
    NMO_RETURN_IF_ERROR(result);

    /* Allocate output buffer */
    uint8_t *buffer = nmo_arena_alloc(arena, total_size, 4);
    if (!buffer) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to allocate output buffer");
    }

    /* Setup write context */
    nmo_write_ctx_t ctx = {
        .buffer = buffer,
        .pos = 0,
        .size = total_size
    };

    /* Serialize chunk */
    result = chunk_serialize_internal(chunk, &ctx);
    NMO_RETURN_IF_ERROR(result);

    *out_data = buffer;
    *out_size = total_size;

    NMO_RETURN_OK();
}

/**
 * @brief Calculate serialized size for VERSION1 format
 */
static nmo_status_t chunk_calc_size_version1(const nmo_chunk_t *chunk,
                                             size_t *out_size) {
    size_t total_dwords = 0;
    uint32_t chunk_version = chunk->chunk_version;
    const size_t data_count = chunk->data.count;
    const uint32_t option_flags = nmo_chunk_compute_option_flags(chunk);
    const size_t id_count = (option_flags & NMO_CHUNK_OPTION_IDS) ? chunk->ids.count : 0;
    const size_t chunk_ref_count = chunk->chunk_refs.count;
    const size_t manager_count = chunk->managers.count;

    if (chunk_version < NMO_CHUNK_VERSION2) {
        /* VERSION1 header: version_info, class_id, chunk_size, reserved, id_count, chunk_count */
        total_dwords = 6;
        if (!chunk_add_dwords(&total_dwords, data_count) ||
            !chunk_add_dwords(&total_dwords, id_count) ||
            !chunk_add_dwords(&total_dwords, chunk_ref_count)) {
            return NMO_ERR_INVALID_ARGUMENT;
        }
        goto finish;
    }

    if (chunk_version == NMO_CHUNK_VERSION2) {
        /* VERSION2 header adds manager_count */
        total_dwords = 7;
        if (!chunk_add_dwords(&total_dwords, data_count) ||
            !chunk_add_dwords(&total_dwords, id_count) ||
            !chunk_add_dwords(&total_dwords, chunk_ref_count) ||
            !chunk_add_dwords(&total_dwords, manager_count)) {
            return NMO_ERR_INVALID_ARGUMENT;
        }
        goto finish;
    }

    /* VERSION3/VERSION4 compact header */
    const int has_ids = (option_flags & NMO_CHUNK_OPTION_IDS) != 0;
    const int has_chunks = (chunk->chunk_options & NMO_CHUNK_OPTION_CHN) || chunk_ref_count > 0;
    const int has_managers = (chunk->chunk_options & NMO_CHUNK_OPTION_MAN) || manager_count > 0;

    total_dwords = 2; /* version_info + chunk_size */
    if (!chunk_add_dwords(&total_dwords, data_count)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (has_ids) {
        if (!chunk_add_dwords(&total_dwords, 1) ||
            !chunk_add_dwords(&total_dwords, id_count)) {
            return NMO_ERR_INVALID_ARGUMENT;
        }
    }

    if (has_chunks) {
        if (!chunk_add_dwords(&total_dwords, 1) ||
            !chunk_add_dwords(&total_dwords, chunk_ref_count)) {
            return NMO_ERR_INVALID_ARGUMENT;
        }
    }

    if (has_managers) {
        if (!chunk_add_dwords(&total_dwords, 1) ||
            !chunk_add_dwords(&total_dwords, manager_count)) {
            return NMO_ERR_INVALID_ARGUMENT;
        }
    }

finish:
    if (!nmo_safe_mul_size(
            total_dwords, sizeof(uint32_t), out_size)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return NMO_OK;
}

nmo_status_t nmo_chunk_measure_version1(const nmo_chunk_t *chunk, size_t *out_size) {
    if (out_size != NULL) *out_size = 0u;
    if (chunk == NULL || out_size == NULL) return NMO_ERR_INVALID_ARGUMENT;
    NMO_RETURN_IF_ERROR(chunk_validate_serializable(chunk, nmo_chunk_compute_option_flags(chunk)));
    return chunk_calc_size_version1(chunk, out_size);
}

/**
 * @brief Serialize chunk in Virtools VERSION1 format
 *
 * This matches the format expected by nmo_chunk_parse() for VERSION1 chunks.
 *
 * Format:
 *   Offset | Size | Field
 *   -------|------|-------
 *   0      | 4    | version_info = (data_version | (chunk_class_id << 8)) |
 *                ((chunk_version | (chunk_options << 8)) << 16)
 *   4      | 4    | chunk_size (in DWORDs)
 *   8      | N*4  | data buffer
 *   ...    |      | [if IDS] id_count + id_count entries
 *   ...    |      | [if CHN] chunk_count + chunk_count entries
 *   ...    |      | [if MAN] manager_count + manager_count entries
 */
static nmo_status_t chunk_write_version1_bytes(const nmo_chunk_t *chunk,
                                               uint32_t option_flags,
                                               uint8_t *dst) {
    size_t pos = 0; /* Position in bytes */
    uint32_t chunk_version = chunk->chunk_version;
    const size_t data_count = chunk->data.count;
    const size_t id_count = (option_flags & NMO_CHUNK_OPTION_IDS) ? chunk->ids.count : 0;
    const size_t chunk_ref_count = chunk->chunk_refs.count;
    const size_t manager_count = chunk->managers.count;
    const uint32_t *data_u32 = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    const uint32_t *ids_u32 = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->ids);
    const uint32_t *refs_u32 = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->chunk_refs);
    const uint32_t *mgrs_u32 = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->managers);

    if (chunk_version < NMO_CHUNK_VERSION1) {
        chunk_version = NMO_CHUNK_VERSION1;
    } else if (chunk_version > NMO_CHUNK_VERSION4) {
        chunk_version = NMO_CHUNK_VERSION4;
    }

    if (chunk_version < NMO_CHUNK_VERSION2) {
        uint32_t version_info = (chunk->data_version & 0xFFFFu) |
                                ((chunk_version & 0xFFFFu) << 16);
        nmo_write_u32_le(dst + pos, version_info); pos += 4;
        nmo_write_u32_le(dst + pos, chunk->class_id); pos += 4;
        nmo_write_u32_le(dst + pos, (uint32_t) data_count); pos += 4;
        nmo_write_u32_le(dst + pos, 0u); pos += 4;
        nmo_write_u32_le(dst + pos, (uint32_t) id_count); pos += 4;
        nmo_write_u32_le(dst + pos, (uint32_t) chunk_ref_count); pos += 4;

        if (data_count > 0) {
            if (!data_u32) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Chunk has data_size but no data");
            }
            memcpy(dst + pos, data_u32, data_count * sizeof(uint32_t));
            pos += data_count * sizeof(uint32_t);
        }

        if (id_count > 0) {
            if (!ids_u32) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Chunk has ID count but no ID list");
            }
            memcpy(dst + pos, ids_u32, id_count * sizeof(uint32_t));
            pos += id_count * sizeof(uint32_t);
        }

        if (chunk_ref_count > 0) {
            if (!refs_u32) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Chunk has chunk references but no data");
            }
            memcpy(dst + pos, refs_u32, chunk_ref_count * sizeof(uint32_t));
            pos += chunk_ref_count * sizeof(uint32_t);
        }
    } else if (chunk_version == NMO_CHUNK_VERSION2) {
        uint32_t version_info = (chunk->data_version & 0xFFFFu) |
                                ((chunk_version & 0xFFFFu) << 16);
        nmo_write_u32_le(dst + pos, version_info); pos += 4;
        nmo_write_u32_le(dst + pos, (uint32_t) chunk->class_id); pos += 4;
        nmo_write_u32_le(dst + pos, (uint32_t) data_count); pos += 4;
        nmo_write_u32_le(dst + pos, 0u); pos += 4;
        nmo_write_u32_le(dst + pos, (uint32_t) id_count); pos += 4;
        nmo_write_u32_le(dst + pos, (uint32_t) chunk_ref_count); pos += 4;
        nmo_write_u32_le(dst + pos, (uint32_t) manager_count); pos += 4;

        if (data_count > 0) {
            if (!data_u32) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Chunk has data_size but no data");
            }
            memcpy(dst + pos, data_u32, data_count * sizeof(uint32_t));
            pos += data_count * sizeof(uint32_t);
        }

        if (id_count > 0) {
            if (!ids_u32) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Chunk has ID count but no ID list");
            }
            memcpy(dst + pos, ids_u32, id_count * sizeof(uint32_t));
            pos += id_count * sizeof(uint32_t);
        }

        if (chunk_ref_count > 0) {
            if (!refs_u32) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Chunk has chunk references but no data");
            }
            memcpy(dst + pos, refs_u32, chunk_ref_count * sizeof(uint32_t));
            pos += chunk_ref_count * sizeof(uint32_t);
        }

        if (manager_count > 0) {
            if (!mgrs_u32) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Chunk has manager count but no manager data");
            }
            memcpy(dst + pos, mgrs_u32, manager_count * sizeof(uint32_t));
            pos += manager_count * sizeof(uint32_t);
        }
    } else {
        uint8_t chunk_options = (uint8_t) (option_flags & 0xFFu);
        uint8_t data_version = (uint8_t) (chunk->data_version & 0xFFu);
        uint8_t class_id_byte = (chunk->chunk_class_id != 0) ?
                                chunk->chunk_class_id :
                                (uint8_t) (chunk->class_id & 0xFFu);

        uint16_t data_packed = (uint16_t) (data_version | (class_id_byte << 8));
        uint16_t chunk_packed = (uint16_t) ((chunk_version & 0xFFu) | (chunk_options << 8));
        uint32_t version_info = (uint32_t) data_packed | ((uint32_t) chunk_packed << 16);
        nmo_write_u32_le(dst + pos, version_info); pos += 4;
        nmo_write_u32_le(dst + pos, (uint32_t) data_count); pos += 4;

        if (data_count > 0) {
            if (!data_u32) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Chunk has data_size but no data");
            }
            memcpy(dst + pos, data_u32, data_count * sizeof(uint32_t));
            pos += data_count * sizeof(uint32_t);
        }

        if (option_flags & NMO_CHUNK_OPTION_IDS) {
            nmo_write_u32_le(dst + pos, (uint32_t) id_count); pos += 4;
            if (id_count > 0) {
                if (!ids_u32) {
                    NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Chunk has ID count but no ID list");
                }
                memcpy(dst + pos, ids_u32, id_count * sizeof(uint32_t));
                pos += id_count * sizeof(uint32_t);
            }
        }

        if (option_flags & NMO_CHUNK_OPTION_CHN) {
            nmo_write_u32_le(dst + pos, (uint32_t) chunk_ref_count); pos += 4;
            if (chunk_ref_count > 0) {
                if (!refs_u32) {
                    NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Chunk has chunk references but no data");
                }
                memcpy(dst + pos, refs_u32, chunk_ref_count * sizeof(uint32_t));
                pos += chunk_ref_count * sizeof(uint32_t);
            }
        }

        if (option_flags & NMO_CHUNK_OPTION_MAN) {
            nmo_write_u32_le(dst + pos, (uint32_t) manager_count); pos += 4;
            if (manager_count > 0) {
                if (!mgrs_u32) {
                    NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Chunk has manager count but no manager data");
                }
                memcpy(dst + pos, mgrs_u32, manager_count * sizeof(uint32_t));
                pos += manager_count * sizeof(uint32_t);
            }
        }
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_write_version1_into(const nmo_chunk_t *chunk,
                                           uint8_t *dst,
                                           size_t dst_size,
                                           size_t *out_written) {
    if (out_written != NULL) {
        *out_written = 0;
    }
    if (!chunk || (!dst && dst_size > 0)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments to chunk_write_version1_into");
    }

    const uint32_t option_flags = nmo_chunk_compute_option_flags(chunk);
    NMO_RETURN_IF_ERROR(chunk_validate_serializable(chunk, option_flags));

    size_t total_size = 0;
    NMO_RETURN_IF_ERROR(chunk_calc_size_version1(chunk, &total_size));
    if (total_size > dst_size) {
        NMO_RETURN_ERROR(NMO_ERR_BUFFER_OVERRUN, NMO_SEVERITY_ERROR,
                         "Output buffer too small for VERSION1 chunk");
    }

    NMO_RETURN_IF_ERROR(chunk_write_version1_bytes(chunk, option_flags, dst));
    if (out_written != NULL) {
        *out_written = total_size;
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_serialize_version1(const nmo_chunk_t *chunk,
                                          void **out_data,
                                          size_t *out_size,
                                          nmo_arena_t *arena) {
    if (out_data != NULL) {
        *out_data = NULL;
    }
    if (out_size != NULL) {
        *out_size = 0;
    }

    /* Validate arguments */
    if (!chunk || !out_data || !out_size || !arena) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments to chunk_serialize_version1");
    }

    const uint32_t serialized_options = nmo_chunk_compute_option_flags(chunk);
    nmo_status_t result = chunk_validate_serializable(
        chunk, serialized_options);
    NMO_RETURN_IF_ERROR(result);

    /* Calculate total size */
    size_t total_size = 0;
    result = chunk_calc_size_version1(chunk, &total_size);
    NMO_RETURN_IF_ERROR(result);

    /* Allocate output buffer */
    uint8_t *buffer = (uint8_t *) nmo_arena_alloc(arena, total_size, sizeof(uint32_t));
    if (!buffer) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to allocate output buffer");
    }

    result = chunk_write_version1_bytes(chunk, serialized_options, buffer);
    NMO_RETURN_IF_ERROR(result);

    *out_data = buffer;
    *out_size = total_size;

    NMO_RETURN_OK();
}

