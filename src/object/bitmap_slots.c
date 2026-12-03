/**
 * @file bitmap_slots.c
 * @brief Object-layer helpers for texture raw slots, bitmap views, and user mipmaps.
 */

#include "object/builtin/nmo_bitmap_slots.h"
#include "object/builtin/nmo_texture_schemas.h"

#include "core/nmo_arena.h"
#include "core/nmo_utils.h"
#include "format/nmo_image.h"

#include <string.h>

nmo_status_t nmo_texture_raw_slot_from_rgba32(
    nmo_arena_t *arena,
    const uint8_t *rgba,
    int32_t width,
    int32_t height,
    nmo_texture_raw_slot_t *out)
{
    if (arena == NULL || rgba == NULL || width <= 0 || height <= 0 || out == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    size_t pixel_count = 0u;
    if (!nmo_safe_mul_size((size_t)width, (size_t)height, &pixel_count) ||
        pixel_count > (size_t)UINT32_MAX / 4u) {
        return NMO_ERR_LIMIT_EXCEEDED;
    }

    uint8_t *red = NULL, *green = NULL, *blue = NULL, *alpha = NULL;
    nmo_status_t st = nmo_image_split_rgba_planes(
        rgba, width, height, arena, &red, &green, &blue, &alpha);
    if (st != NMO_OK) {
        return st;
    }

    *out = (nmo_texture_raw_slot_t){
        .bits_per_pixel = 32,
        .width = width,
        .height = height,
        .alpha_mask = 0xFF000000u,
        .red_mask = 0x00FF0000u,
        .green_mask = 0x0000FF00u,
        .blue_mask = 0x000000FFu,
        .compression = 0u,
        .blue_size = (uint32_t)pixel_count,
        .blue_data = blue,
        .green_size = (uint32_t)pixel_count,
        .green_data = green,
        .red_size = (uint32_t)pixel_count,
        .red_data = red,
        .alpha_size = (uint32_t)pixel_count,
        .alpha_data = alpha,
    };
    return NMO_OK;
}

nmo_status_t nmo_texture_raw_slot_copy(
    nmo_arena_t *arena,
    const nmo_texture_raw_slot_t *src,
    nmo_texture_raw_slot_t *dst)
{
    if (arena == NULL || src == NULL || dst == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    *dst = *src;
    dst->blue_data = NULL;
    dst->green_data = NULL;
    dst->red_data = NULL;
    dst->alpha_data = NULL;

    const struct {
        const uint8_t *src;
        uint8_t **dst;
        uint32_t size;
    } planes[4] = {
        {src->blue_data, &dst->blue_data, src->blue_size},
        {src->green_data, &dst->green_data, src->green_size},
        {src->red_data, &dst->red_data, src->red_size},
        {src->alpha_data, &dst->alpha_data, src->alpha_size},
    };
    for (size_t i = 0u; i < 4u; ++i) {
        if (planes[i].src != NULL && planes[i].size > 0u) {
            uint8_t *copy = (uint8_t *)nmo_arena_alloc(arena, planes[i].size, 1u);
            if (copy == NULL) {
                return NMO_ERR_NOMEM;
            }
            memcpy(copy, planes[i].src, planes[i].size);
            *planes[i].dst = copy;
        }
    }
    return NMO_OK;
}

void nmo_texture_apply_bitmap_slots(
    nmo_texture_state_t *dst,
    const nmo_bitmap_slots_t *slots)
{
    if (dst == NULL || slots == NULL) {
        return;
    }
    dst->has_movie_filename = slots->has_movie_filename;
    dst->movie_filename = slots->movie_filename;
    dst->has_slot_filenames = slots->has_slot_filenames;
    dst->slot_count = slots->slot_count;
    dst->slot_filenames = slots->slot_filenames;
    dst->reader_width = slots->reader_width;
    dst->reader_height = slots->reader_height;
    dst->reader_bpp = slots->reader_bpp;
    dst->bitmap_kind = slots->kind;
    dst->reader_slots = slots->reader_slots;
    dst->raw_slots = slots->raw_slots;
    dst->bitmap2_slots = slots->bitmap2_slots;
}

void nmo_texture_set_user_mipmaps(
    nmo_texture_state_t *dst,
    nmo_texture_raw_slot_t *mipmaps,
    uint32_t count)
{
    if (dst == NULL) {
        return;
    }
    if (count > 0u && mipmaps != NULL) {
        dst->has_user_mipmaps = 1u;
        dst->user_mipmap_count = count;
        dst->user_mipmaps = mipmaps;
        dst->has_legacy_video_format = 0u;
        dst->legacy_use_mipmap = 0;
        dst->legacy_video_format_data = NULL;
        dst->legacy_video_format_size = 0u;
        dst->has_legacy_save_format = 0u;
        dst->has_oldtexonly = 1u;
    } else {
        dst->has_user_mipmaps = 0u;
        dst->user_mipmap_count = 0u;
        dst->user_mipmaps = NULL;
    }
}
