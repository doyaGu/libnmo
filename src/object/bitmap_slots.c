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

    const nmo_texture_raw_slot_t src_copy = *src;
    *dst = src_copy;
    dst->blue_data = NULL;
    dst->green_data = NULL;
    dst->red_data = NULL;
    dst->alpha_data = NULL;

    const struct {
        const uint8_t *src;
        uint8_t **dst;
        uint32_t *dst_size;
        uint32_t size;
    } planes[4] = {
        {src_copy.blue_data, &dst->blue_data, &dst->blue_size, src_copy.blue_size},
        {src_copy.green_data, &dst->green_data, &dst->green_size, src_copy.green_size},
        {src_copy.red_data, &dst->red_data, &dst->red_size, src_copy.red_size},
        {src_copy.alpha_data, &dst->alpha_data, &dst->alpha_size, src_copy.alpha_size},
    };
    for (size_t i = 0u; i < 4u; ++i) {
        if (planes[i].src != NULL && planes[i].size > 0u) {
            uint8_t *copy = (uint8_t *)nmo_arena_alloc(arena, planes[i].size, 1u);
            if (copy == NULL) {
                return NMO_ERR_NOMEM;
            }
            memcpy(copy, planes[i].src, planes[i].size);
            *planes[i].dst = copy;
        } else {
            *planes[i].dst_size = 0u;
        }
    }
    return NMO_OK;
}

nmo_bitmap_slots_t nmo_texture_get_bitmap_slots(
    const nmo_texture_state_t *state)
{
    if (state == NULL) {
        return (nmo_bitmap_slots_t){0};
    }
    return (nmo_bitmap_slots_t){
        .kind = state->bitmap_kind,
        .slot_count = state->slot_count,
        .reader_width = state->reader_width,
        .reader_height = state->reader_height,
        .reader_bpp = state->reader_bpp,
        .reader_slots = state->reader_slots,
        .raw_slots = state->raw_slots,
        .bitmap2_slots = state->bitmap2_slots,
        .has_slot_filenames = state->has_slot_filenames,
        .slot_filenames = state->slot_filenames,
        .has_movie_filename = state->has_movie_filename,
        .movie_filename = state->movie_filename,
    };
}

void nmo_texture_promote_for_modern_save(nmo_texture_state_t *state)
{
    if (state == NULL) {
        return;
    }
    const bool was_legacy =
        state->has_legacy_video_format ||
        state->has_legacy_save_format ||
        (!state->has_oldtexonly &&
         (state->has_transparent_color || state->is_transparent ||
          state->has_current_slot));
    if (state->has_legacy_video_format) {
        state->has_legacy_video_format = 0u;
        state->legacy_use_mipmap = 0;
        state->legacy_video_format_data = NULL;
        state->legacy_video_format_size = 0u;
    }
    if (state->has_legacy_save_format) {
        state->has_legacy_save_format = 0u;
        if (state->save_format_size > 0u && state->save_format_data != NULL) {
            state->has_save_format = 1u;
        } else {
            state->save_format_data = NULL;
            state->save_format_size = 0u;
        }
    }
    if (was_legacy) {
        state->has_oldtexonly = 1u;
        nmo_texture_state_settings_changed(state);
    }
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

    if (slots->kind == CKTEXTURE_BITMAP_RAW ||
        (slots->kind == CKTEXTURE_BITMAP_NONE && !slots->has_slot_filenames)) {
        if (dst->save_options == NMO_CKTEXTURE_EXTERNAL ||
            dst->save_options == NMO_CKTEXTURE_IMAGEFORMAT) {
            dst->save_options = NMO_CKTEXTURE_RAWDATA;
        }
        dst->has_save_format = 0u;
        dst->has_legacy_save_format = 0u;
        dst->save_format_data = NULL;
        dst->save_format_size = 0u;
    }
    nmo_texture_promote_for_modern_save(dst);
    nmo_texture_state_settings_changed(dst);
}

nmo_status_t nmo_texture_set_user_mipmaps(
    nmo_texture_state_t *dst,
    nmo_texture_raw_slot_t *mipmaps,
    uint32_t count)
{
    if (dst == NULL || (count > 0u && mipmaps == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (count > 0u) {
        dst->has_user_mipmaps = 1u;
        dst->user_mipmap_count = count;
        dst->user_mipmaps = mipmaps;
        nmo_texture_promote_for_modern_save(dst);
        dst->has_oldtexonly = 1u;
        nmo_texture_state_settings_changed(dst);
    } else {
        dst->has_user_mipmaps = 0u;
        dst->user_mipmap_count = 0u;
        dst->user_mipmaps = NULL;
    }
    return NMO_OK;
}
