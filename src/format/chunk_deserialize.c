/**
 * @file chunk_deserialize.c
 * @brief CKStateChunk parsing, deserialization, and sub-chunk reconstruction.
 */

#include "chunk_internal.h"
#include "chunk_serialization_internal.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/**
 * @brief Read helper for deserialization
 */
typedef struct nmo_read_ctx {
    const uint8_t *buffer;
    size_t pos;
    size_t size;
} nmo_read_ctx_t;


static nmo_status_t read_bytes(nmo_read_ctx_t *ctx, void *data, size_t len) {
    if (ctx->pos > ctx->size || len > ctx->size - ctx->pos) {
        NMO_RETURN_ERROR(NMO_ERR_BUFFER_OVERRUN, NMO_SEVERITY_ERROR, "Read buffer overrun");
    }
    memcpy(data, ctx->buffer + ctx->pos, len);
    ctx->pos += len;
    NMO_RETURN_OK();
}

/**
 * @brief Read uint32_t value
 */
static nmo_status_t read_u32(nmo_read_ctx_t *ctx, uint32_t *value) {
    return read_bytes(ctx, value, sizeof(uint32_t));
}

typedef struct chunk_offset_range {
    size_t start;
    size_t end;
} chunk_offset_range_t;

static int cmp_chunk_offset_range(const void *a, const void *b) {
    const chunk_offset_range_t *ra = (const chunk_offset_range_t *)a;
    const chunk_offset_range_t *rb = (const chunk_offset_range_t *)b;
    if (ra->start < rb->start) return -1;
    if (ra->start > rb->start) return 1;
    if (ra->end < rb->end) return -1;
    if (ra->end > rb->end) return 1;
    return 0;
}

static nmo_status_t chunk_check_disjoint_ranges(chunk_offset_range_t *ranges,
                                                size_t count) {
    if (count < 2u) {
        return NMO_OK;
    }
    qsort(ranges, count, sizeof(*ranges), cmp_chunk_offset_range);
    for (size_t i = 1u; i < count; ++i) {
        if (ranges[i].start < ranges[i - 1u].end) {
            NMO_RETURN_ERROR(NMO_ERR_CORRUPT, NMO_SEVERITY_ERROR,
                             "Duplicate or overlapping sub-chunk reference range");
        }
    }
    return NMO_OK;
}

static nmo_status_t chunk_build_subchunks_from_refs(nmo_chunk_t *chunk,
                                                    uint32_t depth) {
    if (chunk == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments to subchunk builder");
    }

    if (chunk->chunk_refs.count == 0) {
        NMO_RETURN_OK();
    }

    if (depth >= NMO_CHUNK_MAX_SUBCHUNK_DEPTH) {
        NMO_RETURN_ERROR(NMO_ERR_CORRUPT, NMO_SEVERITY_ERROR,
                         "Sub-chunk nesting exceeds maximum depth");
    }

    NMO_RETURN_IF_ERROR(nmo_chunk_start_read(chunk));

    const uint32_t *refs = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->chunk_refs);
    size_t ref_count = chunk->chunk_refs.count;
    size_t base_sub_count = chunk->chunks.count;

    chunk_offset_range_t stack_ranges[32];
    chunk_offset_range_t *ranges = stack_ranges;
    if (ref_count > sizeof(stack_ranges) / sizeof(stack_ranges[0])) {
        if (ref_count > SIZE_MAX / sizeof(*ranges)) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "Sub-chunk reference list too large");
        }
        ranges = (chunk_offset_range_t *)malloc(ref_count * sizeof(*ranges));
        if (ranges == NULL) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "Failed to allocate sub-chunk range table");
        }
    }
    size_t range_count = 0u;

    for (size_t i = 0; i < ref_count; i++) {
        uint32_t ref = refs[i];

        if (ref == 0xFFFFFFFFu) {
            if (i + 1 >= ref_count) {
                if (ranges != stack_ranges) free(ranges);
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Malformed sub-chunk sequence markers");
            }

            uint32_t seq_pos = refs[++i];
            if (seq_pos >= chunk->data.count) {
                continue;
            }

            nmo_status_t seek_result = nmo_chunk_goto(chunk, seq_pos);
            if (seek_result != NMO_OK) {
                continue;
            }

            size_t seq_count = 0;
            nmo_status_t seq_result =
                nmo_chunk_start_read_sub_chunk_sequence(chunk, &seq_count);
            if (seq_result != NMO_OK) {
                if (ranges != stack_ranges) free(ranges);
                NMO_RETURN_ERROR(seq_result, NMO_SEVERITY_ERROR,
                                 "Failed to start sub-chunk sequence");
            }

            for (size_t s = 0; s < seq_count; s++) {
                nmo_chunk_t *sub = NULL;
                nmo_status_t read_result = nmo_chunk_read_sub_chunk(chunk, &sub);
                if (read_result != NMO_OK) {
                    if (ranges != stack_ranges) free(ranges);
                    NMO_RETURN_ERROR(read_result, NMO_SEVERITY_ERROR,
                                     "Failed to read sub-chunk");
                }

                if (sub != NULL) {
                    nmo_status_t append_result = nmo_chunk_array_append(&chunk->chunks, chunk->arena, sizeof(nmo_chunk_t *), &sub);
                    if (append_result != NMO_OK) {
                        if (ranges != stack_ranges) free(ranges);
                        return append_result;
                    }
                }
            }

            size_t seq_end = nmo_chunk_get_position(chunk);
            if (seq_end <= seq_pos) {
                seq_end = (size_t)seq_pos + 1u;
            }
            ranges[range_count++] = (chunk_offset_range_t){
                .start = (size_t)seq_pos,
                .end = seq_end,
            };
            continue;
        }

        if (ref >= chunk->data.count) {
            continue;
        }

        nmo_status_t seek_result = nmo_chunk_goto(chunk, ref);
        if (seek_result != NMO_OK) {
            continue;
        }

        nmo_chunk_t *sub = NULL;
        nmo_status_t read_result = nmo_chunk_read_sub_chunk(chunk, &sub);
        if (read_result != NMO_OK) {
            if (ranges != stack_ranges) free(ranges);
            NMO_RETURN_ERROR(read_result, NMO_SEVERITY_ERROR,
                             "Failed to read sub-chunk");
        }

        size_t sub_end = nmo_chunk_get_position(chunk);
        if (sub_end <= ref) {
            sub_end = (size_t)ref + 1u;
        }
        ranges[range_count++] = (chunk_offset_range_t){
            .start = (size_t)ref,
            .end = sub_end,
        };

        if (sub != NULL) {
            nmo_status_t append_result = nmo_chunk_array_append(&chunk->chunks, chunk->arena, sizeof(nmo_chunk_t *), &sub);
            if (append_result != NMO_OK) {
                if (ranges != stack_ranges) free(ranges);
                return append_result;
            }
        }
    }

    nmo_status_t range_status = chunk_check_disjoint_ranges(ranges, range_count);
    if (ranges != stack_ranges) {
        free(ranges);
    }
    NMO_RETURN_IF_ERROR(range_status);

    nmo_chunk_t **children = NMO_ARENA_ARRAY_DATA(nmo_chunk_t *, &chunk->chunks);
    for (size_t i = base_sub_count; i < chunk->chunks.count; ++i) {
        nmo_chunk_t *sub = children[i];
        if (sub != NULL && sub->chunk_refs.count > 0) {
            nmo_status_t nested = chunk_build_subchunks_from_refs(sub, depth + 1u);
            NMO_RETURN_IF_ERROR(nested);
        }
    }

    return nmo_chunk_start_read(chunk);
}

nmo_status_t nmo_chunk_rebuild_sub_chunks(nmo_chunk_t *chunk) {
    if (chunk == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments to subchunk builder");
    }
    chunk->chunks.count = 0;
    return chunk_build_subchunks_from_refs(chunk, 0u);
}

static nmo_status_t chunk_deserialize_u32_array(nmo_read_ctx_t *ctx,
                                                nmo_arena_t *arena,
                                                nmo_chunk_array_t *arr,
                                                uint32_t count) {
    size_t byte_size = 0;
    if (!nmo_safe_mul_size((size_t) count, sizeof(uint32_t), &byte_size)) {
        return NMO_ERR_BUFFER_OVERRUN;
    }
    if (ctx->pos > ctx->size || byte_size > ctx->size - ctx->pos) {
        return NMO_ERR_BUFFER_OVERRUN;
    }
    nmo_status_t result = nmo_chunk_array_resize(arr, arena, sizeof(uint32_t), count);
    NMO_RETURN_IF_ERROR(result);
    if (count > 0) {
        uint32_t *dst = NMO_ARENA_ARRAY_DATA(uint32_t, arr);
        result = read_bytes(ctx, dst, byte_size);
        NMO_RETURN_IF_ERROR(result);
    }
    NMO_RETURN_OK();
}

/**
 * @brief Deserialize chunk recursively
 */
static nmo_status_t chunk_deserialize_internal(nmo_read_ctx_t *ctx, nmo_arena_t *arena, nmo_chunk_t **out_chunk) {
    nmo_status_t result;

    /* Create chunk */
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    if (!chunk) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to allocate chunk");
    }

    /* Read version info */
    uint32_t version_info = 0;
    result = read_u32(ctx, &version_info);
    NMO_RETURN_IF_ERROR(result);

    uint16_t packed_data_version = (uint16_t) (version_info & 0xFFFFu);
    uint16_t packed_chunk_version = (uint16_t) ((version_info >> 16) & 0xFFFFu);
    uint16_t chunk_version = (uint16_t) (packed_chunk_version & 0x00FFu);

    if (chunk_version < NMO_CHUNK_VERSION2 || chunk_version == NMO_CHUNK_VERSION2) {
        uint32_t class_id = 0;
        uint32_t chunk_size_dwords = 0;
        uint32_t reserved = 0;
        uint32_t id_count = 0;
        uint32_t ref_count = 0;
        uint32_t manager_count = 0;

        chunk->data_version = packed_data_version;
        chunk->chunk_version = packed_chunk_version;

        result = read_u32(ctx, &class_id);
        NMO_RETURN_IF_ERROR(result);
        result = read_u32(ctx, &chunk_size_dwords);
        NMO_RETURN_IF_ERROR(result);
        result = read_u32(ctx, &reserved);
        NMO_RETURN_IF_ERROR(result);
        result = read_u32(ctx, &id_count);
        NMO_RETURN_IF_ERROR(result);
        result = read_u32(ctx, &ref_count);
        NMO_RETURN_IF_ERROR(result);
        if (chunk_version == NMO_CHUNK_VERSION2) {
            result = read_u32(ctx, &manager_count);
            NMO_RETURN_IF_ERROR(result);
        }

        chunk->class_id = class_id;
        chunk->chunk_class_id = (uint8_t) (class_id & 0xFFu);
        chunk->chunk_options = 0u;
        if (id_count > 0) {
            chunk->chunk_options |= NMO_CHUNK_OPTION_IDS;
        }
        if (ref_count > 0) {
            chunk->chunk_options |= NMO_CHUNK_OPTION_CHN;
        }
        if (manager_count > 0) {
            chunk->chunk_options |= NMO_CHUNK_OPTION_MAN;
        }

        result = chunk_deserialize_u32_array(ctx, chunk->arena, &chunk->data, chunk_size_dwords);
        NMO_RETURN_IF_ERROR(result);
        if (id_count > 0) {
            result = chunk_deserialize_u32_array(ctx, chunk->arena, &chunk->ids, id_count);
            NMO_RETURN_IF_ERROR(result);
        }
        if (ref_count > 0) {
            result = chunk_deserialize_u32_array(ctx, chunk->arena, &chunk->chunk_refs, ref_count);
            NMO_RETURN_IF_ERROR(result);
        }
        if (manager_count > 0) {
            result = chunk_deserialize_u32_array(ctx, chunk->arena, &chunk->managers, manager_count);
            NMO_RETURN_IF_ERROR(result);
        }
    } else if (chunk_version <= NMO_CHUNK_VERSION4) {
        /* Unpack version info (compact VERSION3/VERSION4 layout) */
        chunk->data_version = version_info & 0xFFu;
        chunk->chunk_class_id = (version_info >> 8) & 0xFFu;
        chunk->chunk_version = (version_info >> 16) & 0xFFu;
        chunk->chunk_options = (version_info >> 24) & 0xFFu;

        if (chunk->class_id == 0 && chunk->chunk_class_id != 0) {
            chunk->class_id = (uint32_t) chunk->chunk_class_id;
        }

        /* Read chunk size in DWORDs */
        uint32_t chunk_size_dwords = 0;
        result = read_u32(ctx, &chunk_size_dwords);
        NMO_RETURN_IF_ERROR(result);

        /* Read data buffer */
        result = chunk_deserialize_u32_array(ctx, chunk->arena, &chunk->data, chunk_size_dwords);
        NMO_RETURN_IF_ERROR(result);

        /* Read IDs list if present */
        if (chunk->chunk_options & NMO_CHUNK_OPTION_IDS) {
            uint32_t id_count = 0;
            result = read_u32(ctx, &id_count);
            NMO_RETURN_IF_ERROR(result);
            result = chunk_deserialize_u32_array(ctx, chunk->arena, &chunk->ids, id_count);
            NMO_RETURN_IF_ERROR(result);
        }

        /* Read sub-chunks if present */
        if (chunk->chunk_options & NMO_CHUNK_OPTION_CHN) {
            uint32_t ref_count = 0;
            result = read_u32(ctx, &ref_count);
            NMO_RETURN_IF_ERROR(result);
            result = chunk_deserialize_u32_array(ctx, chunk->arena, &chunk->chunk_refs, ref_count);
            NMO_RETURN_IF_ERROR(result);
        }

        /* Read managers list if present */
        if (chunk->chunk_options & NMO_CHUNK_OPTION_MAN) {
            uint32_t manager_count = 0;
            result = read_u32(ctx, &manager_count);
            NMO_RETURN_IF_ERROR(result);
            result = chunk_deserialize_u32_array(ctx, chunk->arena, &chunk->managers, manager_count);
            NMO_RETURN_IF_ERROR(result);
        }
    } else {
        NMO_RETURN_ERROR(NMO_ERR_UNSUPPORTED_VERSION, NMO_SEVERITY_ERROR, "Unsupported chunk version");
    }

    if (chunk->chunk_refs.count > 0) {
        result = nmo_chunk_validate_offset_list(chunk, &chunk->chunk_refs, "chunk_refs");
        NMO_RETURN_IF_ERROR(result);
        result = chunk_build_subchunks_from_refs(chunk, 0u);
        NMO_RETURN_IF_ERROR(result);
    }

    *out_chunk = chunk;
    NMO_RETURN_OK();
}

/**
 * Deserialize chunk from binary format
 */
nmo_status_t nmo_chunk_deserialize(const void *data,
                                   size_t size,
                                   nmo_arena_t *arena,
                                   nmo_chunk_t **out_chunk) {
    if (out_chunk != NULL) {
        *out_chunk = NULL;
    }

    /* Validate arguments */
    if (!data || !arena || !out_chunk) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments to chunk_deserialize");
    }

    if (size < 8) {
        /* Minimum size: version info + chunk size */
        NMO_RETURN_ERROR(NMO_ERR_BUFFER_OVERRUN, NMO_SEVERITY_ERROR, "Buffer too small for chunk");
    }

    /* Setup read context */
    nmo_read_ctx_t ctx = {
        .buffer = (const uint8_t *) data,
        .pos = 0,
        .size = size
    };

    /* Deserialize chunk */
    return chunk_deserialize_internal(&ctx, arena, out_chunk);
}

/**
 * @brief Parse chunk from buffer
 *
 * Implements CKStateChunk::ConvertFromBuffer functionality.
 * Reference: CKStateChunk.cpp:1355-1524
 *
 * Format depends on chunk version:
 * - VERSION1/VERSION2: [Version][ClassID][Size][Reserved][IDCount][ChunkCount][...Data...]
 * - VERSION4: [PackedVersion][Size][...Data...] where PackedVersion contains class ID and options
 */
static nmo_status_t chunk_parse_into(nmo_chunk_t *chunk,
                                     const void *data,
                                     size_t size) {
    if (chunk == NULL || data == NULL || size == 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments to nmo_chunk_parse");
    }

    if ((size % sizeof(uint32_t)) != 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Chunk buffer size must be DWORD aligned");
    }

    if (((uintptr_t)data % sizeof(uint32_t)) != 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Chunk buffer must be 4-byte aligned");
    }

    const uint32_t *buf = (const uint32_t *) data;
    size_t pos = 0; /* Position in DWORDs */
    size_t size_dwords = size / sizeof(uint32_t);

    if (size_dwords < 1) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Buffer too small for chunk header");
    }

    /* Read first DWORD which contains version info */
    uint32_t val = buf[pos++];
    uint16_t packed_data_version = (uint16_t) (val & 0x0000FFFF);
    uint16_t packed_chunk_version = (uint16_t) ((val & 0xFFFF0000) >> 16);
    uint16_t chunk_version = (uint16_t) (packed_chunk_version & 0x00FF);

    /* Legacy envelopes use both 16-bit version fields.  Only the compact
       VERSION3/VERSION4 envelope spends their high bytes on class/options. */
    chunk->data_version = packed_data_version;
    chunk->chunk_version = packed_chunk_version;

    /* Parse based on chunk version */
    if (chunk_version < NMO_CHUNK_VERSION2) {
        /* CHUNK_VERSION1 format */
        if (!nmo_chunk_dword_range_fits(pos, 5u, size_dwords)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Buffer too small for VERSION1 header");
        }

        /* Read 32-bit class_id */
        chunk->class_id = buf[pos++];
        chunk->chunk_class_id = (uint8_t)(chunk->class_id & 0xFF);
        uint32_t chunk_size = buf[pos++];
        pos++; /* Reserved field */
        uint32_t id_count = buf[pos++];
        uint32_t chunk_count = buf[pos++];

        /* Allocate and read data buffer */
        if (chunk_size > 0) {
            if (!nmo_chunk_dword_range_fits(pos, (size_t) chunk_size, size_dwords)) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Buffer too small for chunk data");
            }

            nmo_status_t result = nmo_chunk_array_resize(&chunk->data, chunk->arena, sizeof(uint32_t), chunk_size);
            NMO_RETURN_IF_ERROR(result);

            memcpy(chunk->data.data, &buf[pos], chunk_size * sizeof(uint32_t));
            pos += chunk_size;
        }

        /* Allocate and read IDs */
        if (id_count > 0) {
            if (!nmo_chunk_dword_range_fits(pos, (size_t) id_count, size_dwords)) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Buffer too small for ID array");
            }

            nmo_status_t result = nmo_chunk_array_resize(&chunk->ids, chunk->arena, sizeof(uint32_t), id_count);
            NMO_RETURN_IF_ERROR(result);

            memcpy(chunk->ids.data, &buf[pos], id_count * sizeof(uint32_t));
            pos += id_count;
            chunk->chunk_options |= NMO_CHUNK_OPTION_IDS;
        }

        /* Read sub-chunk positions */
        if (chunk_count > 0) {
            if (!nmo_chunk_dword_range_fits(pos, (size_t) chunk_count, size_dwords)) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Buffer too small for chunk array");
            }

            nmo_status_t result = nmo_chunk_array_resize(&chunk->chunk_refs, chunk->arena, sizeof(uint32_t), chunk_count);
            NMO_RETURN_IF_ERROR(result);

            memcpy(chunk->chunk_refs.data, &buf[pos], chunk_count * sizeof(uint32_t));
            pos += chunk_count;
            chunk->chunk_options |= NMO_CHUNK_OPTION_CHN;
        }
    } else if (chunk_version == NMO_CHUNK_VERSION2) {
        /* CHUNK_VERSION2 format (adds manager data) */
        if (!nmo_chunk_dword_range_fits(pos, 5u, size_dwords)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Buffer too small for VERSION2 header");
        }

        chunk->class_id = buf[pos++];
        chunk->chunk_class_id = (uint8_t)(chunk->class_id & 0xFFu);
        uint32_t chunk_size = buf[pos++];
        pos++; /* Reserved field */
        uint32_t id_count = buf[pos++];
        uint32_t chunk_count = buf[pos++];
        uint32_t manager_count = buf[pos++];

        /* Allocate and read data buffer */
        if (chunk_size > 0) {
            if (!nmo_chunk_dword_range_fits(pos, (size_t) chunk_size, size_dwords)) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Buffer too small for chunk data");
            }

            nmo_status_t result = nmo_chunk_array_resize(&chunk->data, chunk->arena, sizeof(uint32_t), chunk_size);
            NMO_RETURN_IF_ERROR(result);

            memcpy(chunk->data.data, &buf[pos], chunk_size * sizeof(uint32_t));
            pos += chunk_size;
        }

        /* Read IDs, chunks, and managers same as VERSION1 */
        if (id_count > 0) {
            if (!nmo_chunk_dword_range_fits(pos, (size_t) id_count, size_dwords)) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Buffer too small for ID array");
            }

            nmo_status_t result = nmo_chunk_array_resize(&chunk->ids, chunk->arena, sizeof(uint32_t), id_count);
            NMO_RETURN_IF_ERROR(result);

            memcpy(chunk->ids.data, &buf[pos], id_count * sizeof(uint32_t));
            pos += id_count;
            chunk->chunk_options |= NMO_CHUNK_OPTION_IDS;
        }

        if (chunk_count > 0) {
            if (!nmo_chunk_dword_range_fits(pos, (size_t) chunk_count, size_dwords)) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Buffer too small for chunk array");
            }

            nmo_status_t result = nmo_chunk_array_resize(&chunk->chunk_refs, chunk->arena, sizeof(uint32_t), chunk_count);
            NMO_RETURN_IF_ERROR(result);

            memcpy(chunk->chunk_refs.data, &buf[pos], chunk_count * sizeof(uint32_t));
            pos += chunk_count;
            chunk->chunk_options |= NMO_CHUNK_OPTION_CHN;
        }

        if (manager_count > 0) {
            if (!nmo_chunk_dword_range_fits(pos, (size_t) manager_count, size_dwords)) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Buffer too small for manager array");
            }

            nmo_status_t result = nmo_chunk_array_resize(&chunk->managers, chunk->arena, sizeof(uint32_t), manager_count);
            NMO_RETURN_IF_ERROR(result);

            memcpy(chunk->managers.data, &buf[pos], manager_count * sizeof(uint32_t));
            pos += manager_count;
            chunk->chunk_options |= NMO_CHUNK_OPTION_MAN;
        }
    } else if (chunk_version <= NMO_CHUNK_VERSION4) {
        /* CHUNK_VERSION3/VERSION4 format (modern, compact header with options) */
        /* Extract chunk options and class ID from packed version field */
        uint8_t chunk_options = (uint8_t) ((packed_chunk_version & 0xFF00) >> 8);
        chunk->chunk_class_id = (uint8_t) ((packed_data_version & 0xFF00) >> 8);
        chunk->chunk_options = chunk_options |
            (chunk->chunk_options & NMO_CHUNK_OPTION_FILE);

        /* Use 8-bit class ID as the best available class_id in VERSION3/4 */
        chunk->class_id = (uint32_t) chunk->chunk_class_id;

        /* Re-extract actual versions (low bytes only) */
        chunk->data_version = (uint8_t) (packed_data_version & 0x00FF);
        chunk->chunk_version = (uint8_t) (packed_chunk_version & 0x00FF);

        /* Read chunk size */
        if (pos >= size_dwords) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Buffer too small for chunk size");
        }
        uint32_t chunk_size = buf[pos++];

        /* Allocate and read data buffer */
        if (chunk_size > 0) {
            if (!nmo_chunk_dword_range_fits(pos, (size_t) chunk_size, size_dwords)) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Buffer too small for chunk data");
            }

            nmo_status_t result = nmo_chunk_array_resize(&chunk->data, chunk->arena, sizeof(uint32_t), chunk_size);
            NMO_RETURN_IF_ERROR(result);

            memcpy(chunk->data.data, &buf[pos], chunk_size * sizeof(uint32_t));
            pos += chunk_size;
        }

        /* Read optional sections based on chunk_options flags */
        if (chunk_options & NMO_CHUNK_OPTION_IDS) {
            if (pos >= size_dwords) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Buffer too small for ID count");
            }
            uint32_t id_count = buf[pos++];

            if (id_count > 0) {
                if (!nmo_chunk_dword_range_fits(pos, (size_t) id_count, size_dwords)) {
                    NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Buffer too small for ID array");
                }

                nmo_status_t result = nmo_chunk_array_resize(&chunk->ids, chunk->arena, sizeof(uint32_t), id_count);
                NMO_RETURN_IF_ERROR(result);

                memcpy(chunk->ids.data, &buf[pos], id_count * sizeof(uint32_t));
                pos += id_count;
            }
        }

        if (chunk_options & NMO_CHUNK_OPTION_CHN) {
            if (pos >= size_dwords) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Buffer too small for chunk count");
            }
            uint32_t chunk_count = buf[pos++];

            if (chunk_count > 0) {
                if (!nmo_chunk_dword_range_fits(pos, (size_t) chunk_count, size_dwords)) {
                    NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Buffer too small for chunk array");
                }
                nmo_status_t result = nmo_chunk_array_resize(&chunk->chunk_refs, chunk->arena, sizeof(uint32_t), chunk_count);
                NMO_RETURN_IF_ERROR(result);

                memcpy(chunk->chunk_refs.data, &buf[pos], chunk_count * sizeof(uint32_t));
                pos += chunk_count;
            }
        }

        if (chunk_options & NMO_CHUNK_OPTION_MAN) {
            if (pos >= size_dwords) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Buffer too small for manager count");
            }
            uint32_t manager_count = buf[pos++];

            if (manager_count > 0) {
                if (!nmo_chunk_dword_range_fits(pos, (size_t) manager_count, size_dwords)) {
                    NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Buffer too small for manager array");
                }

                nmo_status_t result = nmo_chunk_array_resize(&chunk->managers, chunk->arena, sizeof(uint32_t), manager_count);
                NMO_RETURN_IF_ERROR(result);

                memcpy(chunk->managers.data, &buf[pos], manager_count * sizeof(uint32_t));
                pos += manager_count;
            }
        }
    } else {
        NMO_RETURN_ERROR(NMO_ERR_UNSUPPORTED_VERSION, NMO_SEVERITY_ERROR, "Unsupported chunk version");
    }

    if (chunk->chunk_refs.count > 0) {
        nmo_status_t validate_refs = nmo_chunk_validate_offset_list(chunk, &chunk->chunk_refs,
                                                                "chunk_refs");
        NMO_RETURN_IF_ERROR(validate_refs);

        nmo_status_t sub_result = chunk_build_subchunks_from_refs(chunk, 0u);
        NMO_RETURN_IF_ERROR(sub_result);
    }

    if (chunk->ids.count > 0) {
        nmo_status_t validate_ids = nmo_chunk_validate_offset_list(chunk, &chunk->ids, "ids");
        NMO_RETURN_IF_ERROR(validate_ids);
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_chunk_parse(nmo_chunk_t *chunk, const void *data, size_t size) {
    if (chunk == NULL || chunk->arena == NULL || data == NULL || size == 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments to nmo_chunk_parse");
    }
    if ((size % sizeof(uint32_t)) != 0 ||
        ((uintptr_t)data % sizeof(uint32_t)) != 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Chunk buffer must be DWORD aligned");
    }

    /* Parsed into a copy, so a failure leaves the chunk as it was. The copy
     * lives on the stack: nothing keeps its address. */
    nmo_chunk_t staged;
    nmo_chunk_init_storage(&staged, chunk->arena);
    staged.file_context = chunk->file_context;
    staged.chunk_options = chunk->chunk_options & NMO_CHUNK_OPTION_FILE;

    nmo_status_t result = chunk_parse_into(&staged, data, size);
    if (result != NMO_OK) {
        return result;
    }

    *chunk = staged;
    return NMO_OK;
}

