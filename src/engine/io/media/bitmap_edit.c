/** @file bitmap_edit.c Painting, sizing and mipmap edits for runtime bitmaps. */

#include "../../engine_internal.h"
#include "../../objects/texture/texture.h"

#include "engine/sdk/nmo_engine_bitmap.h"

#include <limits.h>
#include <math.h>
#include <string.h>

int32_t nmo_engine_bitmap_slot_count(nmo_engine_t *engine, nmo_object_id_t id)
{
    const eng_texture_t *bitmap = engine != NULL ? eng_texture(engine, id) : NULL;
    return bitmap != NULL ? bitmap->slot_count : 0;
}

bool nmo_engine_bitmap_set_slot(nmo_engine_t *engine, nmo_object_id_t id, int32_t slot)
{
    eng_texture_t *bitmap = engine != NULL ? eng_texture(engine, id) : NULL;
    return bitmap != NULL && eng_texture_set_slot(engine, bitmap, slot);
}

void nmo_engine_bitmap_use_mipmaps(nmo_engine_t *engine, nmo_object_id_t id, bool enabled)
{
    if (engine != NULL) eng_texture_use_mipmap(engine, id, enabled ? 1 : 0);
}

void nmo_engine_bitmap_set_key_color(nmo_engine_t *engine, nmo_object_id_t id, uint32_t argb)
{
    if (engine != NULL && eng_texture(engine, id) != NULL) eng_texture_set_transparent_color(engine, id, argb);
}

void nmo_engine_bitmap_set_keying(nmo_engine_t *engine, nmo_object_id_t id, bool enabled)
{
    if (engine == NULL || eng_texture(engine, id) == NULL) return;
    eng_texture_set_transparent(engine, id, enabled);
    eng_texture_changed(engine, id);
}

static uint32_t rgba_to_argb(const uint8_t *p)
{
    return (uint32_t)p[3] << 24 | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
}

static void argb_to_rgba(uint32_t argb, uint8_t *p)
{
    p[0] = (uint8_t)(argb >> 16), p[1] = (uint8_t)(argb >> 8), p[2] = (uint8_t)argb,
    p[3] = (uint8_t)(argb >> 24);
}

/* Blend one ARGB pixel by copy, average, clamped add or overflowing add. */
static uint32_t write_pixel(int32_t mode, uint32_t dst, uint32_t src)
{
    uint32_t b[4], a[4];
    for (int i = 0; i < 4; i++) {
        b[i] = (dst >> (8 * i)) & 0xFFu;
        a[i] = (src >> (8 * i)) & 0xFFu;
    }
    switch (mode) {
    case 1:
        return ((a[0] + b[0]) >> 1) | (((a[1] + b[1]) >> 1) << 8) | (((a[2] + b[2]) >> 1) << 16) |
               (((a[3] + b[3]) >> 1) << 24);
    case 2: {
        uint32_t out = 0;
        for (int i = 0; i < 4; i++) {
            uint32_t sum = a[i] + b[i];
            out |= (sum > 0xFFu ? 0xFFu : sum) << (8 * i);
        }
        return out;
    }
    case 3: /* the sums overflow into the next byte */
        return (a[0] + b[0]) | (((a[1] + b[1]) | (((a[2] + b[2]) | ((a[3] + b[3]) << 8)) << 8)) << 8);
    default:
        return src;
    }
}

static void write_at(eng_surface_t *surface, int32_t x, int32_t y, int32_t mode, uint32_t argb)
{
    uint8_t *p = &surface->rgba[((size_t)y * (size_t)surface->width + (size_t)x) * 4u];
    argb_to_rgba(write_pixel(mode, rgba_to_argb(p), argb), p);
}

/* A coordinate brought into [0, 1) by whole turns */
static float wrap_unit(float value)
{
    float fraction = fmodf(value, 1.0f);
    if (fraction < 0.0f) fraction += 1.0f;
    return fraction < 1.0f ? fraction : 0.0f;
}

bool nmo_engine_bitmap_paint(nmo_engine_t *engine, nmo_object_id_t texture_id, const nmo_vector2_t *uv,
                             const nmo_color_t *color, int32_t size, nmo_object_id_t pen_id, int32_t mode)
{
    eng_texture_t *texture = engine != NULL ? eng_texture(engine, texture_id) : NULL;
    if (texture == NULL || uv == NULL || color == NULL || !isfinite(uv->x) || !isfinite(uv->y)) return false;
    eng_surface_t *surface = eng_texture_surface_mut(engine, texture, -1);
    if (surface == NULL) return false;
    int32_t w = surface->width, h = surface->height;
    int32_t x = (int32_t)((float)w * wrap_unit(uv->x)), y = (int32_t)((float)h * wrap_unit(uv->y));
    uint32_t argb = nmo_color_to_argb32_truncated(color);
    if (pen_id != 0) {
        eng_texture_t *pen = eng_texture(engine, pen_id);
        const eng_surface_t *pen_surface = pen != NULL ? eng_texture_surface(engine, pen, -1) : NULL;
        /* the pen's state may have moved the target's */
        texture = eng_texture(engine, texture_id);
        surface = texture != NULL ? eng_texture_surface_mut(engine, texture, -1) : NULL;
        if (pen_surface != NULL && surface != NULL) {
            int32_t pw = pen_surface->width, ph = pen_surface->height;
            int32_t x0 = x - pw / 2, y0 = y - ph / 2, x1 = pw / 2 + x - 1, y1 = ph / 2 + y - 1;
            int32_t skip_x = 0, skip_y = 0;
            if (x0 < 0) {
                skip_x = pw / 2 - x;
                x0 = 0;
            }
            if (y0 < 0) {
                skip_y = -y0;
                y0 = 0;
            }
            x1 = x1 >= w ? w - 1 : x1;
            y1 = y1 >= h ? h - 1 : y1;
            for (int32_t row = y0; row <= y1; row++) {
                const uint8_t *line =
                    &pen_surface->rgba[((size_t)(row - y0 + skip_y) * (size_t)pw + (size_t)skip_x) * 4u];
                for (int32_t col = 0; col < x1 - x0 + 1; col++) {
                    write_at(surface, x0 + col, row, mode, rgba_to_argb(&line[(size_t)col * 4u]));
                }
            }
        }
    } else if (size == 1) {
        if (x < w && y < h) {
            write_at(surface, x, y, mode, argb);
        }
    } else {
        int64_t x0 = (int64_t)x - size, y0 = (int64_t)y - size;
        int64_t x1 = (int64_t)x + size, y1 = (int64_t)y + size;
        for (int64_t row = y0 < 0 ? 0 : y0; row <= y1 && row < h; ++row) {
            for (int64_t col = x0 < 0 ? 0 : x0; col <= x1 && col < w; ++col) {
                write_at(surface, (int32_t)col, (int32_t)row, mode, argb);
            }
        }
    }
    eng_texture_changed(engine, texture_id);
    return true;
}

static int32_t power_of_two_above(int32_t n)
{
    if (n <= 0 || n > INT32_MAX / 2 + 1) return 0;
    int32_t power = 1;
    while (power < n)
        power *= 2;
    return power;
}

void nmo_engine_bitmap_resize_power_of_two(nmo_engine_t *engine, nmo_object_id_t id, int32_t width,
                                           int32_t height, bool clear)
{
    eng_texture_t *texture = engine != NULL ? eng_texture(engine, id) : NULL;
    if (texture == NULL) return;
    width = power_of_two_above(width);
    height = power_of_two_above(height);
    if (clear)
        eng_texture_create(engine, texture, width, height, 0);
    else
        eng_texture_resize(engine, texture, width, height);
}

void nmo_engine_bitmap_prepare_user_mipmaps(nmo_engine_t *engine, nmo_object_id_t id, int32_t *width,
                                            int32_t *height)
{
    eng_texture_t *texture = engine != NULL ? eng_texture(engine, id) : NULL;
    const eng_surface_t *full = NULL;
    if (texture != NULL) {
        eng_texture_use_user_levels(engine, texture);
        full = eng_texture_surface(engine, texture, -1);
    }
    if (width != NULL) *width = full != NULL ? full->width : 0;
    if (height != NULL) *height = full != NULL ? full->height : 0;
}

bool nmo_engine_bitmap_copy_mipmap(nmo_engine_t *engine, nmo_object_id_t id, size_t level_index,
                                   nmo_object_id_t source_id, int32_t width, int32_t height)
{
    eng_texture_t *source = engine != NULL ? eng_texture(engine, source_id) : NULL;
    if (source == NULL) return false;
    const eng_surface_t *image = eng_texture_surface(engine, source, -1);
    if (image == NULL || image->width != width || image->height != height) return false;
    eng_texture_t *texture = eng_texture(engine, id);
    if (texture == NULL) return false;
    eng_surface_t *level = level_index < texture->levels.count ? &NMO_ARRAY_DATA(eng_surface_t, &texture->levels)[level_index] : NULL;
    if (level != NULL && level->rgba != NULL) {
        if (level->width != width || level->height != height) return false;
        memcpy(level->rgba, image->rgba, (size_t)level->width * (size_t)level->height * 4u);
    }
    return true;
}

void nmo_engine_bitmap_mipmaps_changed(nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_engine_bitmap_invalidate(engine, id);
}

void nmo_engine_bitmap_set_transparency(nmo_engine_t *engine, nmo_object_id_t id, bool transparent)
{
    if (engine != NULL && eng_texture(engine, id) != NULL) {
        eng_texture_set_transparent(engine, id, transparent);
    }
}

void nmo_engine_bitmap_invalidate(nmo_engine_t *engine, nmo_object_id_t id)
{
    if (engine != NULL) eng_texture_changed(engine, id);
}
