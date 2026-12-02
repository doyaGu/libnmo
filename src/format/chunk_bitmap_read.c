/**
 * @file chunk_bitmap_read.c
 * @brief Chunk raw, encoded, and legacy bitmap deserialization.
 */

#include "chunk_bitmap_internal.h"
#include <ctype.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

static nmo_status_t nmo_chunk_bitmap_map_bytes(nmo_chunk_t *chunk,
                                               size_t size,
                                               const uint8_t **out_ptr) {
    if (!chunk || !out_ptr) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid chunk or output pointer");
    }
    *out_ptr = NULL;

    if (size == 0) {
        NMO_RETURN_OK();
    }

    size_t dwords = nmo_bytes_to_dwords(size);
    NMO_CHUNK_CHECK_BOUNDS_OR(chunk, dwords, {
        return nmo_chunk_bitmap_make_error(NMO_ERR_TRUNCATED_CHUNK, "Insufficient chunk data");
    });

    nmo_chunk_parser_state_t *state = nmo_chunk_bitmap_get_state(chunk);
    const uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    const uint8_t *src = (const uint8_t *)&data[state->current_pos];
    *out_ptr = src;
    state->current_pos += dwords;
    NMO_RETURN_OK();
}

static nmo_status_t nmo_chunk_bitmap_read_buffer_in_arena(nmo_chunk_t *chunk,
                                                          nmo_arena_t *arena,
                                                          void **out_data,
                                                          size_t *out_size,
                                                          const char *label) {
    if (!chunk || !arena || !out_data || !out_size) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid buffer read arguments");
    }

    nmo_chunk_parser_state_t *state = nmo_chunk_bitmap_get_state(chunk);
    if (!state) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_STATE, "Chunk parser state not initialized");
    }

    *out_data = NULL;
    *out_size = 0;
    size_t start_pos = state->current_pos;

    if (!nmo_chunk_has_read_capacity(chunk, 1u)) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_TRUNCATED_CHUNK, label ? label : "Insufficient chunk data");
    }

    uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    uint32_t size = data[state->current_pos++];

    if (size == 0) {
        NMO_RETURN_OK();
    }

    size_t dwords = nmo_bytes_to_dwords(size);
    if (!nmo_chunk_has_read_capacity(chunk, dwords)) {
        state->current_pos = start_pos;
        return nmo_chunk_bitmap_make_error(NMO_ERR_TRUNCATED_CHUNK, label ? label : "Insufficient chunk data");
    }

    void *buffer = nmo_arena_alloc(arena, size, 1);
    if (!buffer) {
        state->current_pos = start_pos;
        return nmo_chunk_bitmap_make_error(NMO_ERR_NOMEM, "Failed to allocate bitmap buffer");
    }

    memcpy(buffer, &data[state->current_pos], size);
    state->current_pos += dwords;

    *out_data = buffer;
    *out_size = size;
    NMO_RETURN_OK();
}

static nmo_status_t nmo_chunk_bitmap_cleanup_arena_with_rollback(nmo_arena_t *scratch,
                                                                 nmo_chunk_parser_state_t *state,
                                                                 size_t start_pos,
                                                                 nmo_status_t result) {
    if (result != NMO_OK && state != NULL) {
        state->current_pos = start_pos;
    }
    return nmo_chunk_bitmap_cleanup_arena(scratch, result);
}

#define NMO_CHUNK_BITMAP_RETURN_IF_ERROR_WITH_ROLLBACK(result, state, start_pos) \
    do { \
        if ((result) != NMO_OK) { \
            if ((state) != NULL) { \
                (state)->current_pos = (start_pos); \
            } \
            return (result); \
        } \
    } while (0)

#define NMO_CHUNK_BITMAP_RETURN_ERROR_WITH_ROLLBACK(state, start_pos, code, message) \
    do { \
        if ((state) != NULL) { \
            (state)->current_pos = (start_pos); \
        } \
        return nmo_chunk_bitmap_make_error((code), (message)); \
    } while (0)

#define NMO_CHUNK_BITMAP_RETURN_IF_ERROR_SCRATCH_WITH_ROLLBACK(result, scratch, state, start_pos) \
    do { \
        if ((result) != NMO_OK) { \
            return nmo_chunk_bitmap_cleanup_arena_with_rollback((scratch), (state), (start_pos), (result)); \
        } \
    } while (0)

#define NMO_CHUNK_BITMAP_RETURN_ERROR_SCRATCH_WITH_ROLLBACK(scratch, state, start_pos, code, message) \
    do { \
        return nmo_chunk_bitmap_cleanup_arena_with_rollback((scratch), (state), (start_pos), \
                                                             nmo_chunk_bitmap_make_error((code), (message))); \
    } while (0)

static void nmo_chunk_bitmap_extension_from_signature(const uint8_t signature[5],
                                                      char out_ext[4]) {
    if (!signature) {
        out_ext[0] = '\0';
        return;
    }

    for (size_t i = 0; i < 3; ++i) {
        char ch = (char)tolower(signature[2 + i]);
        if (ch < 'a' || ch > 'z') {
            out_ext[i] = '\0';
            while (i < 3) {
                out_ext[i++] = '\0';
            }
            return;
        }
        out_ext[i] = ch;
    }
    out_ext[3] = '\0';
}

static inline uint32_t nmo_chunk_bitmap_pack_argb(uint8_t r,
                             uint8_t g,
                             uint8_t b,
                             uint8_t a) {
    return ((uint32_t)a << 24) |
        ((uint32_t)r << 16) |
        ((uint32_t)g << 8) |
        (uint32_t)b;
}

static void nmo_chunk_bitmap_tag_to_string(uint32_t tag, char out_ext[4]) {
    out_ext[0] = (char)(tag & 0xFFu);
    out_ext[1] = (char)((tag >> 8) & 0xFFu);
    out_ext[2] = (char)((tag >> 16) & 0xFFu);
    out_ext[3] = '\0';
}

nmo_status_t nmo_chunk_read_raw_bitmap(nmo_chunk_t *chunk,
                                       nmo_image_desc_t *out_desc,
                                       uint8_t **out_pixels) {
    if (!chunk || !out_desc || !out_pixels) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid chunk or output arguments");
    }

    *out_pixels = NULL;
    memset(out_desc, 0, sizeof(*out_desc));

    nmo_chunk_parser_state_t *state = nmo_chunk_bitmap_get_state(chunk);
    if (!state) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_STATE, "Chunk parser state not initialized");
    }
    size_t start_pos = state->current_pos;

    int32_t original_bpp = 0;
    nmo_status_t result = nmo_chunk_read_int(chunk, &original_bpp);
    if (result != NMO_OK) {
        state->current_pos = start_pos;
        return result;
    }

    if (original_bpp == 0) {
        NMO_RETURN_OK();
    }

    int32_t width = 0;
    int32_t height = 0;
    uint32_t alpha_mask = 0;
    uint32_t red_mask = 0;
    uint32_t green_mask = 0;
    uint32_t blue_mask = 0;
    uint32_t compression = 0;

    result = nmo_chunk_read_int(chunk, &width);
    if (result != NMO_OK) {
        state->current_pos = start_pos;
        return result;
    }
    result = nmo_chunk_read_int(chunk, &height);
    if (result != NMO_OK) {
        state->current_pos = start_pos;
        return result;
    }
    result = nmo_chunk_read_dword(chunk, &alpha_mask);
    if (result != NMO_OK) {
        state->current_pos = start_pos;
        return result;
    }
    result = nmo_chunk_read_dword(chunk, &red_mask);
    if (result != NMO_OK) {
        state->current_pos = start_pos;
        return result;
    }
    result = nmo_chunk_read_dword(chunk, &green_mask);
    if (result != NMO_OK) {
        state->current_pos = start_pos;
        return result;
    }
    result = nmo_chunk_read_dword(chunk, &blue_mask);
    if (result != NMO_OK) {
        state->current_pos = start_pos;
        return result;
    }
    result = nmo_chunk_read_dword(chunk, &compression);
    if (result != NMO_OK) {
        state->current_pos = start_pos;
        return result;
    }

    /* ReadRawBitmap keeps the low four bits: 0 stores the planes as they are,
       1 stores them in the plane codec, anything else stores no colour planes. */
    const uint32_t plane_storage = compression & 0xFu;
    if (plane_storage > 1u) {
        state->current_pos = start_pos;
        return nmo_chunk_bitmap_make_error(NMO_ERR_NOT_SUPPORTED, "Raw bitmap without colour planes");
    }

    if (width <= 0 || height <= 0) {
        state->current_pos = start_pos;
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid bitmap dimensions");
    }

    if (height > 0 && width > INT32_MAX / height) {
        state->current_pos = start_pos;
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Bitmap dimensions overflow");
    }

    const size_t plane_size = (size_t)width * (size_t)height;
    if (plane_size == 0 || plane_size > UINT32_MAX) {
        state->current_pos = start_pos;
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid plane size while reading");
    }

    nmo_arena_t *scratch = nmo_arena_create(NULL, 0);
    if (!scratch) {
        state->current_pos = start_pos;
        return nmo_chunk_bitmap_make_error(NMO_ERR_NOMEM, "Failed to allocate bitmap scratch arena");
    }

    uint8_t *r_plane = NULL;
    uint8_t *g_plane = NULL;
    uint8_t *b_plane = NULL;
    uint8_t *a_plane = NULL;
    size_t r_size = 0;
    size_t g_size = 0;
    size_t b_size = 0;
    size_t a_size = 0;

    result = nmo_chunk_bitmap_read_buffer_in_arena(chunk, scratch, (void **)&b_plane, &b_size,
                                                   "Failed to read blue plane");
    if (result != NMO_OK) {
        return nmo_chunk_bitmap_cleanup_arena_with_rollback(scratch, state, start_pos, result);
    }
    result = nmo_chunk_bitmap_read_buffer_in_arena(chunk, scratch, (void **)&g_plane, &g_size,
                                                   "Failed to read green plane");
    if (result != NMO_OK) {
        return nmo_chunk_bitmap_cleanup_arena_with_rollback(scratch, state, start_pos, result);
    }
    result = nmo_chunk_bitmap_read_buffer_in_arena(chunk, scratch, (void **)&r_plane, &r_size,
                                                   "Failed to read red plane");
    if (result != NMO_OK) {
        return nmo_chunk_bitmap_cleanup_arena_with_rollback(scratch, state, start_pos, result);
    }
    result = nmo_chunk_bitmap_read_buffer_in_arena(chunk, scratch, (void **)&a_plane, &a_size,
                                                   "Failed to read alpha plane");
    if (result != NMO_OK) {
        return nmo_chunk_bitmap_cleanup_arena_with_rollback(scratch, state, start_pos, result);
    }

    if (plane_storage == 1u) {
        uint8_t **planes[3] = {&b_plane, &g_plane, &r_plane};
        size_t *sizes[3] = {&b_size, &g_size, &r_size};
        for (int i = 0; i < 3; ++i) {
            int plane_width = 0;
            int plane_height = 0;
            uint8_t *decoded = NULL;
            result = nmo_image_decode_dct_plane(*planes[i], *sizes[i], scratch,
                                                &plane_width, &plane_height, &decoded);
            if (result != NMO_OK) {
                return nmo_chunk_bitmap_cleanup_arena_with_rollback(scratch, state, start_pos, result);
            }
            if (plane_width != width || plane_height != height) {
                return nmo_chunk_bitmap_cleanup_arena_with_rollback(
                    scratch, state, start_pos,
                    nmo_chunk_bitmap_make_error(NMO_ERR_CORRUPT, "Bitmap plane size mismatch"));
            }
            *planes[i] = decoded;
            *sizes[i] = plane_size;
        }
    }

    if (r_size < plane_size || g_size < plane_size || b_size < plane_size ||
        (a_size != 0u && a_size < plane_size)) {
        return nmo_chunk_bitmap_cleanup_arena_with_rollback(
            scratch,
            state,
            start_pos,
            nmo_chunk_bitmap_make_error(NMO_ERR_CORRUPT, "Bitmap plane size mismatch"));
    }

    const bool has_alpha_plane = (a_size >= plane_size && a_plane != NULL);

    const int32_t bytes_per_line = nmo_image_calc_bytes_per_line(width, 32);
    if (bytes_per_line <= 0) {
        return nmo_chunk_bitmap_cleanup_arena_with_rollback(
            scratch,
            state,
            start_pos,
            nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid output row stride"));
    }

    const size_t total_size = (size_t)bytes_per_line * (size_t)height;
    uint8_t *pixels = nmo_arena_alloc(chunk->arena, total_size, 16);
    if (!pixels) {
        return nmo_chunk_bitmap_cleanup_arena_with_rollback(
            scratch,
            state,
            start_pos,
            nmo_chunk_bitmap_make_error(NMO_ERR_NOMEM, "Failed to allocate ARGB bitmap buffer"));
    }

    for (int row_index = 0; row_index < height; ++row_index) {
        const size_t plane_offset = (size_t)row_index * (size_t)width;
        const size_t dest_row = (size_t)(height - 1 - row_index);
        uint32_t *dst = (uint32_t *)(pixels + dest_row * (size_t)bytes_per_line);

        for (int x = 0; x < width; ++x) {
            uint8_t a = has_alpha_plane ? a_plane[plane_offset + (size_t)x] : 0xFFu;
            uint8_t r = r_plane[plane_offset + (size_t)x];
            uint8_t g = g_plane[plane_offset + (size_t)x];
            uint8_t b = b_plane[plane_offset + (size_t)x];
            dst[x] = ((uint32_t)a << 24) | ((uint32_t)r << 16) |
                     ((uint32_t)g << 8) | (uint32_t)b;
        }
    }

    nmo_image_desc_init_argb32(out_desc, width, height);
    out_desc->bits_per_pixel = 32;
    out_desc->bytes_per_line = bytes_per_line;
    out_desc->alpha_mask = 0xFF000000u;
    out_desc->red_mask = 0x00FF0000u;
    out_desc->green_mask = 0x0000FF00u;
    out_desc->blue_mask = 0x000000FFu;
    out_desc->image_data = pixels;
    *out_pixels = pixels;

    (void)original_bpp;

    return nmo_chunk_bitmap_cleanup_arena(scratch, NMO_OK);
}

nmo_status_t nmo_chunk_read_encoded_bitmap(nmo_chunk_t *chunk,
                                           nmo_image_desc_t *out_desc,
                                           uint8_t **out_pixels) {
    if (!chunk || !out_desc || !out_pixels) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid chunk or output arguments");
    }

    *out_pixels = NULL;
    memset(out_desc, 0, sizeof(*out_desc));

    nmo_chunk_parser_state_t *state = nmo_chunk_bitmap_get_state(chunk);
    if (!state) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_STATE, "Chunk parser state not initialized");
    }
    size_t start_pos = state->current_pos;

    /* CKStateChunk::ReadReaderBitmap: kind (0 none, 1 alpha in the image,
     * 2 alpha beside it), extension, reader GUID, encoded image, and for kind 2
     * the alpha. */
    int32_t kind = 0;
    nmo_status_t result = nmo_chunk_read_int(chunk, &kind);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR_WITH_ROLLBACK(result, state, start_pos);

    if (kind == 0) {
        NMO_RETURN_OK();
    }
    if (kind != 1 && kind != 2) {
        NMO_CHUNK_BITMAP_RETURN_ERROR_WITH_ROLLBACK(
            state, start_pos, NMO_ERR_CORRUPT, "Unknown encoded bitmap kind");
    }

    uint32_t extension_tag = 0;
    result = nmo_chunk_read_dword(chunk, &extension_tag);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR_WITH_ROLLBACK(result, state, start_pos);

    char ext_bytes[4];
    nmo_chunk_bitmap_tag_to_string(extension_tag, ext_bytes);

    nmo_guid_t reader_guid;
    result = nmo_chunk_read_guid(chunk, &reader_guid);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR_WITH_ROLLBACK(result, state, start_pos);

    nmo_arena_t *scratch = nmo_arena_create(NULL, 0);
    if (!scratch) {
        NMO_CHUNK_BITMAP_RETURN_ERROR_WITH_ROLLBACK(
            state,
            start_pos,
            NMO_ERR_NOMEM,
            "Failed to allocate bitmap scratch arena");
    }

    void *encoded_data = NULL;
    size_t encoded_size = 0;
    result = nmo_chunk_bitmap_read_buffer_in_arena(chunk, scratch, &encoded_data, &encoded_size,
                                                   "Failed to read encoded bitmap payload");
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR_SCRATCH_WITH_ROLLBACK(result, scratch, state, start_pos);
    if (!encoded_data || encoded_size == 0) {
        NMO_CHUNK_BITMAP_RETURN_ERROR_SCRATCH_WITH_ROLLBACK(
            scratch,
            state,
            start_pos,
            NMO_ERR_CORRUPT,
            "Encoded bitmap payload missing");
    }

    const nmo_image_codec_t *codec = nmo_image_codec_find_by_extension(ext_bytes);
    if (!codec) {
        NMO_CHUNK_BITMAP_RETURN_ERROR_SCRATCH_WITH_ROLLBACK(
            scratch,
            state,
            start_pos,
            NMO_ERR_NOT_SUPPORTED,
            "Unknown bitmap extension");
    }

    int width = 0;
    int height = 0;
    int decoded_channels = 0;
    uint8_t *decoded_pixels = NULL;
    result = codec->decode(encoded_data,
                           encoded_size,
                           kind == 1 ? 4 : 3,
                           scratch,
                           &width,
                           &height,
                           &decoded_pixels,
                           &decoded_channels);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR_SCRATCH_WITH_ROLLBACK(result, scratch, state, start_pos);
    if (width <= 0 || height <= 0 || !decoded_pixels || decoded_channels < 3) {
        NMO_CHUNK_BITMAP_RETURN_ERROR_SCRATCH_WITH_ROLLBACK(
            scratch, state, start_pos, NMO_ERR_CORRUPT, "Invalid decoded bitmap dimensions");
    }

    if ((size_t)width > SIZE_MAX / (size_t)height) {
        NMO_CHUNK_BITMAP_RETURN_ERROR_SCRATCH_WITH_ROLLBACK(
            scratch, state, start_pos, NMO_ERR_CORRUPT, "Bitmap dimensions overflow");
    }
    const size_t pixel_count = (size_t)width * (size_t)height;
    if (pixel_count > SIZE_MAX / 4u) {
        NMO_CHUNK_BITMAP_RETURN_ERROR_SCRATCH_WITH_ROLLBACK(
            scratch, state, start_pos, NMO_ERR_CORRUPT, "Bitmap buffer size overflow");
    }
    const size_t total_bytes = pixel_count * 4u;
    uint8_t *final_pixels = nmo_arena_alloc(chunk->arena, total_bytes, 16);
    if (!final_pixels) {
        NMO_CHUNK_BITMAP_RETURN_ERROR_SCRATCH_WITH_ROLLBACK(
            scratch,
            state,
            start_pos,
            NMO_ERR_NOMEM,
            "Failed to allocate decoded bitmap buffer");
    }

    uint32_t *dst = (uint32_t *)final_pixels;

    if (kind == 2) {
        int32_t distinct = 0;
        result = nmo_chunk_read_int(chunk, &distinct);
        NMO_CHUNK_BITMAP_RETURN_IF_ERROR_SCRATCH_WITH_ROLLBACK(result, scratch, state, start_pos);

        uint8_t constant_alpha = 0xFFu;
        uint8_t *alpha_plane = NULL;
        if (distinct == 1) {
            int32_t value = 0;
            result = nmo_chunk_read_int(chunk, &value);
            NMO_CHUNK_BITMAP_RETURN_IF_ERROR_SCRATCH_WITH_ROLLBACK(result, scratch, state, start_pos);
            constant_alpha = (uint8_t)value;
        } else {
            void *alpha_data = NULL;
            size_t alpha_size = 0;
            result = nmo_chunk_bitmap_read_buffer_in_arena(chunk, scratch, &alpha_data, &alpha_size,
                                                           "Failed to read alpha plane");
            NMO_CHUNK_BITMAP_RETURN_IF_ERROR_SCRATCH_WITH_ROLLBACK(result, scratch, state, start_pos);
            if (!alpha_data || alpha_size < pixel_count) {
                NMO_CHUNK_BITMAP_RETURN_ERROR_SCRATCH_WITH_ROLLBACK(
                    scratch,
                    state,
                    start_pos,
                    NMO_ERR_CORRUPT,
                    "Invalid alpha plane data");
            }
            alpha_plane = (uint8_t *)alpha_data;
        }

        for (size_t i = 0; i < pixel_count; ++i) {
            const uint8_t *px = decoded_pixels + i * (size_t)decoded_channels;
            dst[i] = nmo_chunk_bitmap_pack_argb(
                px[0], px[1], px[2], alpha_plane ? alpha_plane[i] : constant_alpha);
        }
    } else {
        for (size_t i = 0; i < pixel_count; ++i) {
            const uint8_t *px = decoded_pixels + i * (size_t)decoded_channels;
            dst[i] = nmo_chunk_bitmap_pack_argb(
                px[0], px[1], px[2], decoded_channels == 4 ? px[3] : 0xFFu);
        }
    }

    nmo_image_desc_init_argb32(out_desc, width, height);
    out_desc->image_data = final_pixels;
    *out_pixels = final_pixels;
    return nmo_chunk_bitmap_cleanup_arena(scratch, NMO_OK);
}

nmo_status_t nmo_chunk_read_bitmap_legacy(nmo_chunk_t *chunk,
                                          nmo_image_desc_t *out_desc,
                                          uint8_t **out_pixels,
                                          nmo_bitmap_properties_t *out_props) {
    if (!chunk || !out_desc || !out_pixels) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid chunk or output arguments");
    }

    *out_pixels = NULL;
    memset(out_desc, 0, sizeof(*out_desc));
    if (out_props) memset(out_props, 0, sizeof(*out_props));

    nmo_chunk_parser_state_t *state = nmo_chunk_bitmap_get_state(chunk);
    if (!state) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_STATE, "Chunk parser state not initialized");
    }
    size_t start_pos = state->current_pos;

    int32_t sequence_value = 0;
    int32_t buffer_size = 0;
    nmo_status_t result = nmo_chunk_read_int(chunk, &sequence_value);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR_WITH_ROLLBACK(result, state, start_pos);
    result = nmo_chunk_read_int(chunk, &buffer_size);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR_WITH_ROLLBACK(result, state, start_pos);

    /* CKStateChunk::ReadBitmap consumes a leading sequence dword, but the
     * actual payload length comes from the following ReadBuffer size. */
    (void)sequence_value;

    if (buffer_size <= 0) {
        NMO_RETURN_OK();
    }

    if (buffer_size < 5) {
        const uint8_t *short_payload = NULL;
        result = nmo_chunk_bitmap_map_bytes(chunk, (size_t)buffer_size, &short_payload);
        NMO_CHUNK_BITMAP_RETURN_IF_ERROR_WITH_ROLLBACK(result, state, start_pos);
        NMO_RETURN_OK();
    }

    const uint8_t *payload = NULL;
    result = nmo_chunk_bitmap_map_bytes(chunk, (size_t)buffer_size, &payload);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR_WITH_ROLLBACK(result, state, start_pos);

    if (!payload) {
        NMO_CHUNK_BITMAP_RETURN_ERROR_WITH_ROLLBACK(
            state,
            start_pos,
            NMO_ERR_CORRUPT,
            "Legacy bitmap payload missing");
    }

    char signature[5];
    memcpy(signature, payload, 5);

    char extension[4] = "tga";
    const uint8_t *encoded_data = payload;
    size_t encoded_size = (size_t)buffer_size;

    if (signature[0] == 'C' && signature[1] == 'K') {
        nmo_chunk_bitmap_extension_from_signature((const uint8_t *)signature, extension);
        if (extension[0] == '\0') {
            NMO_CHUNK_BITMAP_RETURN_ERROR_WITH_ROLLBACK(
                state,
                start_pos,
                NMO_ERR_CORRUPT,
                "Legacy bitmap extension missing");
        }
        if (strcmp(extension, "dib") == 0) {
            memcpy(extension, "bmp", 4);
        }
        encoded_data = payload + 5;
        encoded_size = (size_t)buffer_size - 5u;
    }

    const nmo_image_codec_t *codec = nmo_image_codec_find_by_extension(extension);
    if (!codec) {
        NMO_RETURN_OK();
    }

    /* Report codec properties to caller for round-trip fidelity */
    if (out_props) {
        out_props->format = codec->format;
        out_props->extension = NULL; /* caller must copy extension if needed */
        out_props->save_alpha = true;
    }

    if (encoded_size == 0) {
        NMO_RETURN_OK();
    }

    int decoded_width = 0;
    int decoded_height = 0;
    int decoded_channels = 0;
    uint8_t *decoded_pixels = NULL;
    nmo_arena_t *scratch = nmo_arena_create(NULL, 0);
    if (!scratch) {
        NMO_CHUNK_BITMAP_RETURN_ERROR_WITH_ROLLBACK(
            state,
            start_pos,
            NMO_ERR_NOMEM,
            "Failed to allocate bitmap scratch arena");
    }

    result = codec->decode(encoded_data,
                           encoded_size,
                           4,
                           scratch,
                           &decoded_width,
                           &decoded_height,
                           &decoded_pixels,
                           &decoded_channels);
    if (result != NMO_OK) {
        return nmo_chunk_bitmap_cleanup_arena(scratch, NMO_OK);
    }

    if (decoded_width <= 0 || decoded_height <= 0 || !decoded_pixels) {
        return nmo_chunk_bitmap_cleanup_arena(scratch, NMO_OK);
    }

    if ((size_t)decoded_width > SIZE_MAX / (size_t)decoded_height) {
        NMO_CHUNK_BITMAP_RETURN_ERROR_SCRATCH_WITH_ROLLBACK(
            scratch, state, start_pos, NMO_ERR_CORRUPT, "Legacy bitmap dimensions overflow");
    }
    size_t pixel_count = (size_t)decoded_width * (size_t)decoded_height;
    if (pixel_count > SIZE_MAX / 4u) {
        NMO_CHUNK_BITMAP_RETURN_ERROR_SCRATCH_WITH_ROLLBACK(
            scratch, state, start_pos, NMO_ERR_CORRUPT, "Legacy bitmap buffer overflow");
    }
    uint8_t *final_pixels = nmo_arena_alloc(chunk->arena, pixel_count * 4u, 16);
    if (!final_pixels) {
        NMO_CHUNK_BITMAP_RETURN_ERROR_SCRATCH_WITH_ROLLBACK(
            scratch,
            state,
            start_pos,
            NMO_ERR_NOMEM,
            "Failed to allocate decoded bitmap buffer");
    }

    uint32_t *dst = (uint32_t *)final_pixels;
    if (decoded_channels >= 4) {
        for (size_t i = 0; i < pixel_count; ++i) {
            uint8_t r = decoded_pixels[i * 4u + 0u];
            uint8_t g = decoded_pixels[i * 4u + 1u];
            uint8_t b = decoded_pixels[i * 4u + 2u];
            uint8_t a = decoded_pixels[i * 4u + 3u];
            dst[i] = nmo_chunk_bitmap_pack_argb(r, g, b, a);
        }
    } else if (decoded_channels == 3) {
        for (size_t i = 0; i < pixel_count; ++i) {
            uint8_t r = decoded_pixels[i * 3u + 0u];
            uint8_t g = decoded_pixels[i * 3u + 1u];
            uint8_t b = decoded_pixels[i * 3u + 2u];
            dst[i] = nmo_chunk_bitmap_pack_argb(r, g, b, 0xFFu);
        }
    } else if (decoded_channels == 1) {
        for (size_t i = 0; i < pixel_count; ++i) {
            uint8_t gray = decoded_pixels[i];
            dst[i] = nmo_chunk_bitmap_pack_argb(gray, gray, gray, 0xFFu);
        }
    } else {
        NMO_CHUNK_BITMAP_RETURN_ERROR_SCRATCH_WITH_ROLLBACK(
            scratch,
            state,
            start_pos,
            NMO_ERR_NOT_SUPPORTED,
            "Unsupported decoded channel count");
    }

    nmo_image_desc_init_argb32(out_desc, decoded_width, decoded_height);
    out_desc->image_data = final_pixels;
    *out_pixels = final_pixels;
    return nmo_chunk_bitmap_cleanup_arena(scratch, NMO_OK);
}
