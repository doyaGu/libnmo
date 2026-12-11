/**
 * @file nmo_image.h
 * @brief Image descriptor types and helpers for Virtools bitmap serialization.
 */

#ifndef NMO_IMAGE_H
#define NMO_IMAGE_H

#include "nmo_types.h"

#define NMO_IMAGE_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_IMAGE_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/* Forward declarations */
typedef struct nmo_arena nmo_arena_t;

/**
 * @brief Supported pixel formats.
 */
typedef enum nmo_pixel_format {
    NMO_PIXEL_FORMAT_UNKNOWN         = 0,

    /* Standard RGB / ARGB formats (19 kinds) */
    NMO_PIXEL_FORMAT_32_ARGB8888     = 1,
    NMO_PIXEL_FORMAT_32_RGB888       = 2,
    NMO_PIXEL_FORMAT_24_RGB888       = 3,
    NMO_PIXEL_FORMAT_16_RGB565       = 4,
    NMO_PIXEL_FORMAT_16_RGB555       = 5,
    NMO_PIXEL_FORMAT_16_ARGB1555     = 6,
    NMO_PIXEL_FORMAT_16_ARGB4444     = 7,
    NMO_PIXEL_FORMAT_8_RGB332        = 8,
    NMO_PIXEL_FORMAT_8_ARGB2222      = 9,

    /* BGR variants */
    NMO_PIXEL_FORMAT_32_ABGR8888     = 10,
    NMO_PIXEL_FORMAT_32_RGBA8888     = 11,
    NMO_PIXEL_FORMAT_32_BGRA8888     = 12,
    NMO_PIXEL_FORMAT_32_BGR888       = 13,
    NMO_PIXEL_FORMAT_24_BGR888       = 14,
    NMO_PIXEL_FORMAT_16_BGR565       = 15,
    NMO_PIXEL_FORMAT_16_BGR555       = 16,
    NMO_PIXEL_FORMAT_16_ABGR1555     = 17,
    NMO_PIXEL_FORMAT_16_ABGR4444     = 18,

    /* DXT compressed formats */
    NMO_PIXEL_FORMAT_DXT1            = 19,
    NMO_PIXEL_FORMAT_DXT2            = 20,
    NMO_PIXEL_FORMAT_DXT3            = 21,
    NMO_PIXEL_FORMAT_DXT4            = 22,
    NMO_PIXEL_FORMAT_DXT5            = 23,

    /* Bump map formats */
    NMO_PIXEL_FORMAT_16_V8U8         = 24,
    NMO_PIXEL_FORMAT_32_V16U16       = 25,
    NMO_PIXEL_FORMAT_16_L6V5U5       = 26,
    NMO_PIXEL_FORMAT_32_X8L8V8U8     = 27,

    NMO_PIXEL_FORMAT_COUNT           = 28
} nmo_pixel_format_t;

/**
 * @brief Virtools-compatible image descriptor (VxImageDescEx analogue).
 */
typedef struct nmo_image_desc {
    nmo_pixel_format_t format;
    int32_t width;
    int32_t height;
    int32_t bits_per_pixel;
    union {
        int32_t bytes_per_line;   /**< Pitch for uncompressed formats */
        int32_t total_image_size; /**< Total compressed payload size */
    };

    /* Bit masks for channel extraction */
    uint32_t red_mask;
    uint32_t green_mask;
    uint32_t blue_mask;
    uint32_t alpha_mask;

    /* Optional palette data */
    uint16_t bytes_per_color_entry;
    uint16_t color_map_entries;
    uint8_t *color_map_data;

    /* Pixel payload pointer */
    uint8_t *image_data;
} nmo_image_desc_t;

/**
 * @brief Encoded bitmap container formats.
 */
typedef enum nmo_bitmap_format {
    NMO_BITMAP_FORMAT_RAW = 0,
    NMO_BITMAP_FORMAT_BMP,
    NMO_BITMAP_FORMAT_JPG,
    NMO_BITMAP_FORMAT_PNG,
    NMO_BITMAP_FORMAT_TGA,
    NMO_BITMAP_FORMAT_HDR,
    NMO_BITMAP_FORMAT_PSD,
    NMO_BITMAP_FORMAT_GIF,
    NMO_BITMAP_FORMAT_PIC,
    NMO_BITMAP_FORMAT_PNM,
    NMO_BITMAP_FORMAT_COUNT,
} nmo_bitmap_format_t;

/**
 * @brief Encoding preferences for bitmap export.
 */
typedef struct nmo_bitmap_properties {
    nmo_bitmap_format_t format;
    int quality;
    int compression_level;
    bool save_alpha;
    const char *extension;
} nmo_bitmap_properties_t;

/**
 * @brief Shift information for mask-based channel extraction.
 */
typedef struct nmo_mask_shifts {
    uint32_t red_shift_lsb;
    uint32_t red_shift_msb;
    uint32_t green_shift_lsb;
    uint32_t green_shift_msb;
    uint32_t blue_shift_lsb;
    uint32_t blue_shift_msb;
    uint32_t alpha_shift_lsb;
    uint32_t alpha_shift_msb;
} nmo_mask_shifts_t;

/**
 * @brief Check whether a pixel format is DXT compressed.
 */
static inline bool nmo_pixel_format_is_dxt(nmo_pixel_format_t f) {
    return f >= NMO_PIXEL_FORMAT_DXT1 && f <= NMO_PIXEL_FORMAT_DXT5;
}

/**
 * @brief Check whether a pixel format is a bump map format.
 */
static inline bool nmo_pixel_format_is_bump(nmo_pixel_format_t f) {
    return f >= NMO_PIXEL_FORMAT_16_V8U8 && f <= NMO_PIXEL_FORMAT_32_X8L8V8U8;
}

NMO_API void nmo_image_calculate_mask_shifts(
    uint32_t red_mask,
    uint32_t green_mask,
    uint32_t blue_mask,
    uint32_t alpha_mask,
    nmo_mask_shifts_t *out_shifts);

NMO_API uint8_t nmo_image_extract_channel(
    uint32_t pixel,
    uint32_t mask,
    const nmo_mask_shifts_t *shifts,
    int channel_index);

NMO_API void nmo_image_desc_init_argb32(
    nmo_image_desc_t *desc,
    int width,
    int height);

NMO_API int32_t nmo_image_calc_bytes_per_line(
    int32_t width,
    int32_t bits_per_pixel);

NMO_API size_t nmo_image_calc_size(
    const nmo_image_desc_t *desc);

/**
 * @brief Reconstruct interleaved RGBA pixels from separated channel buffers.
 *
 * Each channel is a 1-byte-per-pixel buffer. The engine ignores the bits per
 * pixel stored with a raw slot except for zero (no image), so any non-zero
 * value (8, 16, 24, 32 ...) decodes the same way. The channel buffers are
 * bottom-up, as a CKTexture raw slot stores them; the output is top-down.
 * Present channels must contain at least width * height bytes. Extra bytes
 * are ignored; a partial channel is invalid rather than treated as absent.
 *
 * @param red       Red channel buffer (NULL = fill zeros)
 * @param green     Green channel buffer (NULL = fill zeros)
 * @param blue      Blue channel buffer (NULL = fill zeros)
 * @param alpha     Alpha channel buffer (NULL = fill 0xFF)
 * @param red_size  Size of red buffer in bytes
 * @param green_size Size of green buffer in bytes
 * @param blue_size Size of blue buffer in bytes
 * @param alpha_size Size of alpha buffer in bytes
 * @param width     Image width
 * @param height    Image height
 * @param bpp       Bits per pixel stored with the slot (non-zero)
 * @param arena     Arena for output allocation
 * @param out_pixels Output: interleaved RGBA pixel buffer
 * @param out_channels Output: channel count (always 4)
 * @return NMO_OK on success, NMO_ERR_INVALID_FORMAT for bpp 0
 */
NMO_API nmo_status_t nmo_image_reconstruct_pixels(
    const uint8_t *red, const uint8_t *green,
    const uint8_t *blue, const uint8_t *alpha,
    uint32_t red_size, uint32_t green_size,
    uint32_t blue_size, uint32_t alpha_size,
    int width, int height, int bpp,
    nmo_arena_t *arena,
    uint8_t **out_pixels, int *out_channels);

/**
 * @brief Split a top-down RGBA32 image into Virtools bottom-up channel planes.
 *
 * Inverse of nmo_image_reconstruct_pixels(): flips rows bottom-up and emits
 * four separate width * height byte planes allocated from `arena`.
 *
 * @param rgba      Top-down interleaved RGBA32 pixels (width * height * 4 bytes)
 * @param width     Positive image width
 * @param height    Positive image height
 * @param arena     Arena for plane allocations
 * @param out_red   Receives bottom-up red plane
 * @param out_green Receives bottom-up green plane
 * @param out_blue  Receives bottom-up blue plane
 * @param out_alpha Receives bottom-up alpha plane
 * @return NMO_OK on success, or an error code
 */
NMO_API nmo_status_t nmo_image_split_rgba_planes(
    const uint8_t *rgba,
    int32_t width,
    int32_t height,
    nmo_arena_t *arena,
    uint8_t **out_red,
    uint8_t **out_green,
    uint8_t **out_blue,
    uint8_t **out_alpha);

/**
 * @brief Decode one 8-bit plane of a raw bitmap stored with compression 1.
 *
 * CKStateChunk::ReadRawBitmap keeps the low four bits of the compression
 * field: 1 stores each colour plane in CCompressionTools' own DCT codec
 * (quality byte, width, height, then the quantised 8x8 blocks), which is not
 * JPEG.
 *
 * @param data      Encoded plane (the buffer read from the chunk)
 * @param size      Its size in bytes
 * @param arena     Arena for the plane
 * @param out_width Receives the plane width
 * @param out_height Receives the plane height
 * @param out_plane Receives width * height bytes, top row first
 * @return NMO_OK, NMO_ERR_TRUNCATED_CHUNK if the stream ends early,
 *         NMO_ERR_INVALID_FORMAT for an impossible size
 */
NMO_API nmo_status_t nmo_image_decode_dct_plane(
    const uint8_t *data,
    size_t size,
    nmo_arena_t *arena,
    int *out_width,
    int *out_height,
    uint8_t **out_plane);

/**
 * @brief Decode interleaved (non-planar) pixel data to RGBA32.
 *
 * Handles 8/16/24/32 bpp formats using mask-based channel extraction
 * with full-range normalization. Rejects DXT, bump, and palette-indexed
 * formats.
 *
 * @param desc      Source image descriptor (must have valid image_data)
 * @param arena     Arena for output allocation
 * @param out_rgba  Output: RGBA32 pixel buffer (4 bytes per pixel)
 * @param out_width Output: image width
 * @param out_height Output: image height
 * @return NMO_OK on success, NMO_ERR_NOT_SUPPORTED for unsupported formats
 */
NMO_API nmo_status_t nmo_image_decode_interleaved_to_rgba32(
    const nmo_image_desc_t *desc,
    nmo_arena_t *arena,
    uint8_t **out_rgba,
    int *out_width,
    int *out_height);

/**
 * @brief Decode DXT-compressed pixel data to RGBA32.
 *
 * @param data       Compressed DXT data
 * @param data_size  Size of compressed data in bytes
 * @param width      Image width
 * @param height     Image height
 * @param format     DXT pixel format (DXT1-DXT5)
 * @param arena      Arena for output allocation
 * @param out_rgba   Output: RGBA32 pixel buffer (4 bytes per pixel)
 * @return NMO_OK on success
 */
NMO_API nmo_status_t nmo_image_decode_dxt(
    const uint8_t *data, size_t data_size,
    int width, int height,
    nmo_pixel_format_t format,
    nmo_arena_t *arena,
    uint8_t **out_rgba);

#ifdef __cplusplus
}
#endif

#endif /* NMO_IMAGE_H */
