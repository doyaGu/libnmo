/**
 * @file chunk_bitmap.c
 * @brief Chunk raw, encoded, and legacy bitmap serialization.
 */

#include "format/nmo_chunk_api.h"
#include "format/nmo_image_codec.h"
#include "core/nmo_utils.h"

static inline nmo_chunk_parser_state_t *nmo_chunk_bitmap_get_state(nmo_chunk_t *chunk) {
    return chunk ? (nmo_chunk_parser_state_t *)chunk->parser_state : NULL;
}

static inline nmo_status_t nmo_chunk_bitmap_make_error(nmo_error_code_t code,
                                                       const char *message) {
    nmo_last_error_setf(code, NMO_SEVERITY_ERROR, __FILE__, __LINE__, "%s", message);
    return code;
}

static inline nmo_status_t nmo_chunk_bitmap_cleanup_arena(nmo_arena_t *scratch,
                                                          nmo_status_t result) {
    if (scratch) {
        nmo_arena_destroy(scratch);
    }
    if (result == NMO_OK) {
        nmo_last_error_clear();
    }
    return result;
}

#define NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch) \
    do { \
        if ((result) != NMO_OK) { \
            return nmo_chunk_bitmap_cleanup_arena((scratch), (result)); \
        } \
    } while (0)
#include <ctype.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

static void nmo_chunk_bitmap_build_signature(char out_sig[5], const char *extension) {
    out_sig[0] = 'C';
    out_sig[1] = 'K';
    for (size_t i = 0; i < 3; ++i) {
        char ch = (extension && extension[i]) ? extension[i] : ' ';
        out_sig[2 + i] = (char)toupper((unsigned char)ch);
    }
}

static const char *nmo_chunk_bitmap_default_extension(const nmo_image_codec_t *codec) {
    if (!codec) {
        return NULL;
    }
    for (size_t i = 0; i < 4; ++i) {
        if (codec->extensions[i]) {
            return codec->extensions[i];
        }
    }
    return codec->name;
}

static const char *nmo_chunk_bitmap_normalize_extension(const char *extension,
                                                        char out_buffer[4]) {
    if (!extension) {
        out_buffer[0] = '\0';
        return NULL;
    }

    const char *cursor = extension;
    if (cursor[0] == '.') {
        ++cursor;
    }

    size_t len = 0;
    while (cursor[len] && len < 3) {
        out_buffer[len] = (char)tolower((unsigned char)cursor[len]);
        ++len;
    }

    out_buffer[len] = '\0';
    return len > 0 ? out_buffer : NULL;
}

static const nmo_image_codec_t *nmo_chunk_bitmap_resolve_codec(const nmo_bitmap_properties_t *props,
                                                               char extension_buffer[4],
                                                               const char **out_extension) {
    const char *ext_source = (props && props->extension && props->extension[0]) ? props->extension : NULL;
    const char *normalized = nmo_chunk_bitmap_normalize_extension(ext_source, extension_buffer);
    const nmo_image_codec_t *codec = NULL;

    if (normalized) {
        codec = nmo_image_codec_find_by_extension(normalized);
        if (codec && out_extension) {
            *out_extension = normalized;
        }
    }

    if (!codec) {
        nmo_bitmap_format_t requested = props ? props->format : NMO_BITMAP_FORMAT_PNG;
        if (requested <= NMO_BITMAP_FORMAT_RAW || requested >= NMO_BITMAP_FORMAT_COUNT) {
            requested = NMO_BITMAP_FORMAT_PNG;
        }
        codec = nmo_image_codec_get(requested);
        if (codec) {
            const char *default_ext = nmo_chunk_bitmap_default_extension(codec);
            normalized = nmo_chunk_bitmap_normalize_extension(default_ext, extension_buffer);
            if (!normalized) {
                normalized = default_ext;
            }
            if (out_extension) {
                *out_extension = normalized;
            }
        }
    }

    if (!codec && out_extension) {
        *out_extension = NULL;
    }

    return codec;
}

static nmo_status_t nmo_chunk_bitmap_write_legacy_payload(nmo_chunk_t *chunk,
                                                          const char signature[5],
                                                          const uint8_t *encoded_data,
                                                          size_t encoded_size) {
    if (!chunk || !signature) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid legacy payload arguments");
    }
    if (encoded_size > 0 && encoded_data == NULL) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Legacy bitmap payload is missing");
    }

    size_t total_size = 0;
    if (!nmo_safe_add_size(encoded_size, 5u, &total_size)) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Legacy bitmap payload size overflow");
    }

    size_t dwords = nmo_bytes_to_dwords(total_size);
    size_t dword_bytes = 0;
    if (!nmo_safe_mul_size(dwords, sizeof(uint32_t), &dword_bytes)) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Legacy bitmap payload size overflow");
    }
    nmo_status_t result = nmo_chunk_check_size(chunk, dword_bytes);
    NMO_RETURN_IF_ERROR(result);

    nmo_chunk_parser_state_t *state = nmo_chunk_bitmap_get_state(chunk);
    if (!state) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_STATE, "Chunk parser state missing");
    }

    size_t end_pos = 0;
    if (!nmo_safe_add_size(state->current_pos, dwords, &end_pos)) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_OFFSET, "Legacy bitmap position overflow");
    }
    if (end_pos > chunk->data.count) {
        result = nmo_chunk_array_resize(&chunk->data, chunk->arena, sizeof(uint32_t), end_pos);
        NMO_RETURN_IF_ERROR(result);
    }

    uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    uint8_t *dest = (uint8_t *)&data[state->current_pos];
    memcpy(dest, signature, 5);
    if (encoded_size > 0) {
        memcpy(dest + 5, encoded_data, encoded_size);
    }

    size_t padding = dword_bytes - total_size;
    if (padding > 0u) {
        memset(dest + total_size, 0, padding);
    }

    state->current_pos = end_pos;

    NMO_RETURN_OK();
}

static nmo_status_t nmo_chunk_bitmap_check_desc(const nmo_image_desc_t *desc) {
    if (!desc || desc->width <= 0 || desc->height <= 0 || !desc->image_data) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid image descriptor");
    }
    if (desc->height > 0 && desc->width > INT32_MAX / desc->height) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Bitmap dimensions overflow");
    }
    NMO_RETURN_OK();
}

static inline uint32_t nmo_chunk_bitmap_read_pixel(const uint8_t *ptr, int bytes_per_pixel) {
    switch (bytes_per_pixel) {
        case 1:
            return (uint32_t)ptr[0];
        case 2:
            return (uint32_t)ptr[0] | ((uint32_t)ptr[1] << 8);
        case 3:
            return (uint32_t)ptr[0] |
                   ((uint32_t)ptr[1] << 8) |
                   ((uint32_t)ptr[2] << 16);
        case 4: {
            uint32_t value;
            memcpy(&value, ptr, sizeof(uint32_t));
            return value;
        }
        default:
            return 0;
    }
}

static nmo_status_t nmo_chunk_bitmap_convert_interleaved(const nmo_image_desc_t *desc,
                                                         int channels,
                                                         nmo_arena_t *arena,
                                                         uint8_t **out_pixels) {
    if (!arena || !out_pixels || (channels != 3 && channels != 4)) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid conversion arguments");
    }

    NMO_RETURN_IF_ERROR(nmo_chunk_bitmap_check_desc(desc));

    int32_t row_stride = desc->bytes_per_line;
    if (row_stride <= 0) {
        row_stride = nmo_image_calc_bytes_per_line(desc->width, desc->bits_per_pixel);
    }
    if (row_stride <= 0) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid row stride");
    }

    int bytes_per_pixel = desc->bits_per_pixel / 8;
    if ((desc->bits_per_pixel % 8) != 0) {
        bytes_per_pixel += 1;
    }
    if (bytes_per_pixel <= 0 || bytes_per_pixel > 4) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_NOT_SUPPORTED, "Unsupported source pixel format");
    }

    const size_t pixel_count = (size_t)desc->width * (size_t)desc->height;
    if (pixel_count > (SIZE_MAX / (size_t)channels)) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Bitmap dimensions overflow");
    }
    const size_t total_size = pixel_count * (size_t)channels;
    uint8_t *buffer = nmo_arena_alloc(arena, total_size, 16);
    if (!buffer) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_NOMEM, "Failed to allocate interleaved buffer");
    }

    nmo_mask_shifts_t shifts;
    nmo_image_calculate_mask_shifts(desc->red_mask,
                                    desc->green_mask,
                                    desc->blue_mask,
                                    desc->alpha_mask,
                                    &shifts);

    const bool has_alpha_mask = desc->alpha_mask != 0;

    for (int y = 0; y < desc->height; ++y) {
        const uint8_t *row = desc->image_data + (size_t)y * (size_t)row_stride;
        for (int x = 0; x < desc->width; ++x) {
            const uint8_t *pixel_ptr = row + (size_t)x * (size_t)bytes_per_pixel;
            const uint32_t raw = nmo_chunk_bitmap_read_pixel(pixel_ptr, bytes_per_pixel);

            const size_t idx = ((size_t)y * (size_t)desc->width + (size_t)x) * (size_t)channels;
            buffer[idx + 0] = nmo_image_extract_channel(raw, desc->red_mask, &shifts, 0);
            buffer[idx + 1] = nmo_image_extract_channel(raw, desc->green_mask, &shifts, 1);
            buffer[idx + 2] = nmo_image_extract_channel(raw, desc->blue_mask, &shifts, 2);
            if (channels == 4) {
                buffer[idx + 3] = has_alpha_mask
                                      ? nmo_image_extract_channel(raw, desc->alpha_mask, &shifts, 3)
                                      : 0xFFu;
            }
        }
    }

    *out_pixels = buffer;
    NMO_RETURN_OK();
}

static nmo_status_t nmo_chunk_bitmap_copy_rgba_to_rgb(const uint8_t *rgba,
                                                      size_t pixel_count,
                                                      nmo_arena_t *arena,
                                                      uint8_t **out_rgb) {
    if (!rgba || !arena || !out_rgb) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid RGBA copy arguments");
    }

    if (pixel_count > (SIZE_MAX / 3u)) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Bitmap dimensions overflow");
    }
    size_t total = pixel_count * 3u;
    uint8_t *rgb = nmo_arena_alloc(arena, total, 16);
    if (!rgb) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_NOMEM, "Failed to allocate RGB buffer");
    }

    for (size_t i = 0; i < pixel_count; ++i) {
        rgb[i * 3u + 0u] = rgba[i * 4u + 0u];
        rgb[i * 3u + 1u] = rgba[i * 4u + 1u];
        rgb[i * 3u + 2u] = rgba[i * 4u + 2u];
    }

    *out_rgb = rgb;
    NMO_RETURN_OK();
}

static nmo_status_t nmo_chunk_bitmap_extract_alpha_plane(const uint8_t *rgba,
                                                         size_t pixel_count,
                                                         nmo_arena_t *arena,
                                                         uint8_t **out_plane) {
    if (!rgba || !arena || !out_plane) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid alpha extraction arguments");
    }

    uint8_t *plane = nmo_arena_alloc(arena, pixel_count, 1);
    if (!plane) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_NOMEM, "Failed to allocate alpha plane");
    }

    for (size_t i = 0; i < pixel_count; ++i) {
        plane[i] = rgba[i * 4u + 3u];
    }

    *out_plane = plane;
    NMO_RETURN_OK();
}

static nmo_status_t write_empty_bitmap_marker(nmo_chunk_t *chunk) {
    return nmo_chunk_write_int(chunk, 0);
}

nmo_status_t nmo_chunk_write_raw_bitmap(nmo_chunk_t *chunk,
                                        const nmo_image_desc_t *desc) {
    if (!chunk || !desc) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid chunk or descriptor");
    }

    if (desc->width <= 0 || desc->height <= 0 || desc->bits_per_pixel <= 0 ||
        !desc->image_data) {
        return write_empty_bitmap_marker(chunk);
    }

    if (chunk->arena == NULL) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_STATE, "Chunk missing arena for allocations");
    }

    const int32_t bpp = desc->bits_per_pixel;
    if ((bpp % 8) != 0 || bpp > 32) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_NOT_SUPPORTED, "Only up to 32bpp raw bitmaps are supported");
    }

    const int32_t bytes_per_pixel = bpp / 8;
    if (bytes_per_pixel <= 0 || bytes_per_pixel > 4) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_NOT_SUPPORTED, "Unsupported bytes-per-pixel value");
    }

    if (desc->height > 0 && desc->width > INT32_MAX / desc->height) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Bitmap dimensions overflow");
    }

    const size_t plane_size = (size_t)desc->width * (size_t)desc->height;
    if (plane_size == 0 || plane_size > UINT32_MAX) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid bitmap plane size");
    }

    int32_t row_stride = desc->bytes_per_line;
    if (row_stride <= 0) {
        row_stride = nmo_image_calc_bytes_per_line(desc->width, desc->bits_per_pixel);
    }
    if (row_stride <= 0) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid bitmap row stride");
    }

    const size_t min_row_bytes = (size_t)desc->width * (size_t)bytes_per_pixel;
    if ((size_t)row_stride < min_row_bytes) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Row stride smaller than image width");
    }

    nmo_arena_t *scratch = nmo_arena_create(NULL, 0);
    if (!scratch) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_NOMEM, "Failed to allocate bitmap scratch arena");
    }

    nmo_status_t result = nmo_chunk_write_int(chunk, desc->bits_per_pixel);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);
    result = nmo_chunk_write_int(chunk, desc->width);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);
    result = nmo_chunk_write_int(chunk, desc->height);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);
    result = nmo_chunk_write_dword(chunk, desc->alpha_mask);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);
    result = nmo_chunk_write_dword(chunk, desc->red_mask);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);
    result = nmo_chunk_write_dword(chunk, desc->green_mask);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);
    result = nmo_chunk_write_dword(chunk, desc->blue_mask);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);
    result = nmo_chunk_write_dword(chunk, 0u);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);

    uint8_t *r_plane = nmo_arena_alloc(scratch, plane_size, 1);
    uint8_t *g_plane = nmo_arena_alloc(scratch, plane_size, 1);
    uint8_t *b_plane = nmo_arena_alloc(scratch, plane_size, 1);
    const bool has_alpha = desc->alpha_mask != 0u;
    uint8_t *a_plane = has_alpha ? nmo_arena_alloc(scratch, plane_size, 1) : NULL;

    if (!r_plane || !g_plane || !b_plane || (has_alpha && !a_plane)) {
        return nmo_chunk_bitmap_cleanup_arena(
            scratch,
            nmo_chunk_bitmap_make_error(NMO_ERR_NOMEM, "Failed to allocate bitmap planes"));
    }

    nmo_mask_shifts_t shifts;
    nmo_image_calculate_mask_shifts(desc->red_mask,
                                    desc->green_mask,
                                    desc->blue_mask,
                                    desc->alpha_mask,
                                    &shifts);

    for (int y = 0; y < desc->height; ++y) {
        const size_t plane_offset = (size_t)y * (size_t)desc->width;
        const uint8_t *row = desc->image_data +
                             (size_t)(desc->height - 1 - y) * (size_t)row_stride;

        for (int x = 0; x < desc->width; ++x) {
            const uint8_t *pixel_ptr = row + (size_t)x * (size_t)bytes_per_pixel;
            uint32_t pixel = 0;

            switch (bytes_per_pixel) {
                case 1:
                    pixel = pixel_ptr[0];
                    break;
                case 2:
                    pixel = (uint32_t)pixel_ptr[0] |
                            ((uint32_t)pixel_ptr[1] << 8);
                    break;
                case 3:
                    pixel = (uint32_t)pixel_ptr[0] |
                            ((uint32_t)pixel_ptr[1] << 8) |
                            ((uint32_t)pixel_ptr[2] << 16);
                    break;
                case 4:
                    memcpy(&pixel, pixel_ptr, sizeof(uint32_t));
                    break;
                default:
                    return nmo_chunk_bitmap_cleanup_arena(
                        scratch,
                        nmo_chunk_bitmap_make_error(NMO_ERR_NOT_SUPPORTED, "Unsupported pixel format"));
            }

            r_plane[plane_offset + (size_t)x] =
                nmo_image_extract_channel(pixel, desc->red_mask, &shifts, 0);
            g_plane[plane_offset + (size_t)x] =
                nmo_image_extract_channel(pixel, desc->green_mask, &shifts, 1);
            b_plane[plane_offset + (size_t)x] =
                nmo_image_extract_channel(pixel, desc->blue_mask, &shifts, 2);
            if (has_alpha) {
                a_plane[plane_offset + (size_t)x] =
                    nmo_image_extract_channel(pixel, desc->alpha_mask, &shifts, 3);
            }
        }
    }

    /* The planes follow the byte order of a 32-bit pixel: blue, green, red,
       then alpha (CKStateChunk::WriteRawBitmap writes byte 0, 1, 2 first). */
    result = nmo_chunk_write_buffer(chunk, b_plane, plane_size);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);
    result = nmo_chunk_write_buffer(chunk, g_plane, plane_size);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);
    result = nmo_chunk_write_buffer(chunk, r_plane, plane_size);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);

    if (has_alpha) {
        result = nmo_chunk_write_buffer(chunk, a_plane, plane_size);
    } else {
        result = nmo_chunk_write_buffer(chunk, NULL, 0u);
    }

    return nmo_chunk_bitmap_cleanup_arena(scratch, result);
}

/* Reader identity stored with an encoded bitmap. The engine finds the reader
 * by GUID and falls back to the extension, so a codec without a known GUID is
 * written with a null one. */
static nmo_guid_t nmo_chunk_bitmap_reader_guid(const nmo_image_codec_t *codec) {
    if (codec != NULL && codec->format == NMO_BITMAP_FORMAT_PNG) {
        return (nmo_guid_t){0x02D45C7Bu, 0x4AAC16ECu};
    }
    if (codec != NULL && codec->format == NMO_BITMAP_FORMAT_JPG) {
        return (nmo_guid_t){0x4AE51AC4u, 0x04587D76u};
    }
    return (nmo_guid_t){0u, 0u};
}

static uint32_t nmo_chunk_bitmap_lower_extension_tag(const char *ext) {
    uint32_t tag = 0;
    for (size_t i = 0; i < 3 && ext != NULL && ext[i]; ++i) {
        tag |= (uint32_t)(uint8_t)tolower((unsigned char)ext[i]) << (8u * i);
    }
    return tag;
}

nmo_status_t nmo_chunk_write_encoded_bitmap(nmo_chunk_t *chunk,
                                            const nmo_image_desc_t *desc,
                                            const nmo_bitmap_properties_t *props) {
    if (!chunk || !desc || !desc->image_data) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid chunk or descriptor");
    }

    if (chunk->arena == NULL) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_STATE, "Chunk missing arena for allocations");
    }

    nmo_bitmap_format_t format = props ? props->format : NMO_BITMAP_FORMAT_PNG;
    if (format == NMO_BITMAP_FORMAT_RAW) {
        return nmo_chunk_write_raw_bitmap(chunk, desc);
    }

    const nmo_image_codec_t *codec = nmo_image_codec_get(format);
    if (!codec) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_NOT_SUPPORTED, "Bitmap codec not available");
    }

    nmo_arena_t *scratch = nmo_arena_create(NULL, 0);
    if (!scratch) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_NOMEM, "Failed to allocate bitmap scratch arena");
    }

    uint8_t *rgba_pixels = NULL;
    nmo_status_t result = nmo_chunk_bitmap_convert_interleaved(desc, 4, scratch, &rgba_pixels);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);

    uint8_t *encoded = NULL;
    size_t encoded_size = 0;
    const size_t pixel_count = (size_t)desc->width * (size_t)desc->height;

    /* CKStateChunk::WriteReaderBitmap: kind 1 when the encoded image carries
     * the alpha (or there is none), kind 2 when it is stored beside it. */
    const bool alpha_beside = !codec->supports_alpha && desc->alpha_mask != 0u;
    if (codec->supports_alpha) {
        result = codec->encode(rgba_pixels, desc->width, desc->height, 4, props,
                               scratch, &encoded, &encoded_size);
    } else {
        uint8_t *rgb_pixels = NULL;
        result = nmo_chunk_bitmap_copy_rgba_to_rgb(rgba_pixels, pixel_count, scratch, &rgb_pixels);
        NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);

        nmo_bitmap_properties_t rgb_props = props ? *props : (nmo_bitmap_properties_t){0};
        rgb_props.save_alpha = false;
        result = codec->encode(rgb_pixels, desc->width, desc->height, 3, &rgb_props,
                               scratch, &encoded, &encoded_size);
    }
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);

    result = nmo_chunk_write_int(chunk, alpha_beside ? 2 : 1);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);
    result = nmo_chunk_write_dword(
        chunk, nmo_chunk_bitmap_lower_extension_tag(nmo_chunk_bitmap_default_extension(codec)));
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);
    result = nmo_chunk_write_guid(chunk, nmo_chunk_bitmap_reader_guid(codec));
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);
    result = nmo_chunk_write_buffer(chunk, encoded, encoded_size);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);

    if (alpha_beside) {
        /* The number of distinct alpha values, then that value if it is the
         * only one, else the alpha plane. */
        bool seen[256] = {false};
        uint8_t only_value = 0;
        int distinct = 0;
        for (size_t i = 0; i < pixel_count; ++i) {
            uint8_t a = rgba_pixels[i * 4u + 3u];
            if (!seen[a]) {
                seen[a] = true;
                only_value = a;
                distinct++;
            }
        }
        result = nmo_chunk_write_int(chunk, distinct);
        NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);
        if (distinct == 1) {
            result = nmo_chunk_write_int(chunk, only_value);
        } else {
            uint8_t *alpha_plane = NULL;
            result = nmo_chunk_bitmap_extract_alpha_plane(rgba_pixels, pixel_count, scratch, &alpha_plane);
            NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);
            result = nmo_chunk_write_buffer(chunk, alpha_plane, pixel_count);
        }
        NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);
    }

    return nmo_chunk_bitmap_cleanup_arena(scratch, NMO_OK);
}

nmo_status_t nmo_chunk_write_bitmap_legacy(nmo_chunk_t *chunk,
                                           const nmo_image_desc_t *desc,
                                           const nmo_bitmap_properties_t *props) {
    if (!chunk || !desc || !desc->image_data) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Invalid chunk or descriptor");
    }

    if (chunk->arena == NULL) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_STATE, "Chunk missing arena for allocations");
    }

    NMO_RETURN_IF_ERROR(nmo_chunk_bitmap_check_desc(desc));

    char extension_buffer[4] = {0};
    const char *normalized_ext = NULL;
    const nmo_image_codec_t *codec = nmo_chunk_bitmap_resolve_codec(props, extension_buffer, &normalized_ext);
    if (!codec || !normalized_ext) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_NOT_SUPPORTED, "Legacy bitmap codec unavailable");
    }

    nmo_arena_t *scratch = nmo_arena_create(NULL, 0);
    if (!scratch) {
        return nmo_chunk_bitmap_make_error(NMO_ERR_NOMEM, "Failed to allocate bitmap scratch arena");
    }

    uint8_t *rgba_pixels = NULL;
    nmo_status_t result = nmo_chunk_bitmap_convert_interleaved(desc, 4, scratch, &rgba_pixels);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);

    const size_t pixel_count = (size_t)desc->width * (size_t)desc->height;
    uint8_t *encode_pixels = rgba_pixels;
    int encode_channels = 4;

    if (!codec->supports_alpha) {
        result = nmo_chunk_bitmap_copy_rgba_to_rgb(rgba_pixels, pixel_count, scratch, &encode_pixels);
        NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);
        encode_channels = 3;
    }

    nmo_bitmap_properties_t effective_props = {0};
    if (props) {
        effective_props = *props;
    }
    effective_props.format = codec->format;
    effective_props.extension = normalized_ext;
    effective_props.save_alpha = codec->supports_alpha;

    uint8_t *encoded_data = NULL;
    size_t encoded_size = 0;
    result = codec->encode(encode_pixels,
                           desc->width,
                           desc->height,
                           encode_channels,
                           &effective_props,
                           scratch,
                           &encoded_data,
                           &encoded_size);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);

    if (encoded_size > (size_t)INT32_MAX - 5u) {
        return nmo_chunk_bitmap_cleanup_arena(
            scratch,
            nmo_chunk_bitmap_make_error(NMO_ERR_INVALID_ARGUMENT, "Legacy bitmap payload too large"));
    }

    size_t total_size = encoded_size + 5u;
    result = nmo_chunk_write_int(chunk, (int32_t)total_size);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);
    result = nmo_chunk_write_int(chunk, (int32_t)total_size);
    NMO_CHUNK_BITMAP_RETURN_IF_ERROR(result, scratch);

    char signature[5];
    nmo_chunk_bitmap_build_signature(signature, normalized_ext);

    result = nmo_chunk_bitmap_write_legacy_payload(chunk, signature, encoded_data, encoded_size);
    return nmo_chunk_bitmap_cleanup_arena(scratch, result);
}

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
