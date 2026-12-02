/**
 * @file chunk_bitmap.c
 * @brief Chunk raw, encoded, and legacy bitmap serialization.
 */

#include "chunk_bitmap_internal.h"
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
