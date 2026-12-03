/** @file bitmap_effects.c Filtering, compositing and sampling runtime bitmaps. */

#include "../../engine_internal.h"
#include "../../objects/texture/texture.h"
#include "../../render/context/context.h"
#include "core/nmo_color.h"
#include "engine/sdk/nmo_engine_bitmap.h"

#include "object/builtin/nmo_bitmap_slots.h"
#include "object/nmo_object_enum_defs.h"

#include <stdlib.h>
#include <string.h>

/* The bytes of a surface's pixel `i` (red, green, blue, alpha) */
static uint8_t *texel(eng_surface_t *surface, size_t i)
{
    return &surface->rgba[4u * i];
}

static int32_t clamp_byte(int32_t v)
{
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

/* A texture's image, its slot `slot` (-1 the current one); NULL for none. */
static eng_surface_t *texture_surface(nmo_engine_t *engine, nmo_object_id_t id, int32_t slot,
                                      bool writable)
{
    eng_texture_t *texture = id != 0 ? eng_texture(engine, id) : NULL;
    eng_surface_t *surface = texture != NULL
        ? (writable ? eng_texture_surface_mut(engine, texture, slot)
                    : eng_texture_surface(engine, texture, slot))
        : NULL;
    return surface != NULL && surface->rgba != NULL && surface->width > 0 && surface->height > 0 ? surface : NULL;
}

void nmo_engine_bitmap_filter(nmo_engine_t *engine, nmo_object_id_t target,
    const int32_t matrix[9], int32_t scale)
{
    if (scale == 0) {
        for (int i = 0; i < 9; i++) {
            scale += matrix[i];
        }
        scale = scale == 0 ? 1 : scale;
    }
    eng_surface_t *surface = texture_surface(engine, target, -1, true);
    if (surface == NULL) {
        return;
    }
    int16_t weight[9];
    for (int i = 0; i < 9; i++) {
        weight[i] = (int16_t)((matrix[i] << 8) / scale);
    }
    int32_t w = surface->width, h = surface->height;
    uint8_t *source = (uint8_t *)eng_storage_alloc(engine->host_allocator, (size_t)w * (size_t)h * 4u);
    if (source == NULL) {
        return;
    }
    memcpy(source, surface->rgba, (size_t)w * (size_t)h * 4u);
    for (int32_t y = 0; y < h; y++) {
        for (int32_t x = 0; x < w; x++) {
            int32_t sum[4] = {0, 0, 0, 0};
            for (int dy = -1; dy <= 1; dy++) {
                int32_t sy = y + dy < 0 ? 0 : y + dy >= h ? h - 1 : y + dy;
                for (int dx = -1; dx <= 1; dx++) {
                    int32_t sx = x + dx < 0 ? 0 : x + dx >= w ? w - 1 : x + dx;
                    const uint8_t *p = &source[4u * ((size_t)sy * (size_t)w + (size_t)sx)];
                    int16_t k = weight[3 * (dy + 1) + (dx + 1)];
                    for (int c = 0; c < 4; c++) {
                        sum[c] += (int32_t)p[c] * k;
                    }
                }
            }
            uint8_t *out = texel(surface, (size_t)y * (size_t)w + (size_t)x);
            for (int c = 0; c < 4; c++) {
                out[c] = (uint8_t)clamp_byte(sum[c] >> 8);
            }
        }
    }
    eng_storage_free(engine->host_allocator, source);
    eng_texture_changed(engine, target);
}

void nmo_engine_bitmap_blend(nmo_engine_t *engine, nmo_object_id_t target,
    nmo_object_id_t first, nmo_object_id_t second, float factor)
{
    eng_surface_t *out = texture_surface(engine, target, -1, true);
    eng_surface_t *one = first != 0 && second != 0 ? texture_surface(engine, first, -1, false) : NULL;
    eng_surface_t *two = one != NULL ? texture_surface(engine, second, -1, false) : NULL;
    if (out == NULL || two == NULL) {
        return;
    }
    size_t count = (size_t)out->width * (size_t)out->height;
    if (count != (size_t)one->width * (size_t)one->height || count != (size_t)two->width * (size_t)two->height) {
        return;
    }
    uint16_t keep = (uint16_t)(int64_t)((1.0 - factor) * 256.0), take = (uint16_t)(int64_t)(factor * 256.0);
    for (size_t i = 0; i < count; i++) {
        const uint8_t *p = texel(one, i), *q = texel(two, i);
        uint8_t *o = texel(out, i);
        for (int c = 0; c < 4; c++) {
            uint32_t sum = (uint32_t)(uint16_t)(p[c] * keep) + (uint32_t)(uint16_t)(q[c] * take);
            o[c] = (uint8_t)((sum > 0xFFFFu ? 0xFFFFu : sum) >> 8);
        }
    }
    eng_texture_changed(engine, target);
}

void nmo_engine_bitmap_combine_color(nmo_engine_t *engine, nmo_object_id_t target,
    nmo_object_id_t color, const float filter[4])
{
    if (engine == NULL || filter == NULL) return;
    eng_surface_t *out = texture_surface(engine, target, -1, true);
    eng_texture_t *color_texture = color != 0 ? eng_texture(engine, color) : NULL;
    eng_surface_t *in = color_texture != NULL ? eng_texture_surface(engine, color_texture, -1) : NULL;
    if (out != NULL && in != NULL && in->rgba != NULL && in->width == out->width && in->height == out->height) {
        size_t count = (size_t)out->width * (size_t)out->height;
        if (filter[0] == 1.0f && filter[1] == 1.0f && filter[2] == 1.0f && filter[3] == 1.0f) {
            memcpy(out->rgba, in->rgba, count * 4u);
        } else {
            for (size_t i = 0; i < count; i++) {
                uint8_t *o = texel(out, i);
                const uint8_t *p = texel(in, i);
                for (int c = 0; c < 4; c++) { /* r, g, b, a: each with its own filter */
                    o[c] = (uint8_t)(int64_t)((double)o[c] * (double)(1.0f - filter[c]) + (double)p[c] * (double)filter[c]);
                }
            }
        }
    }
    eng_texture_changed(engine, target);
}

void nmo_engine_bitmap_apply_alpha(nmo_engine_t *engine, nmo_object_id_t target,
    nmo_object_id_t alpha)
{
    if (engine == NULL) return;
    eng_surface_t *out = texture_surface(engine, target, -1, true);
    eng_surface_t *mask = alpha != 0 ? texture_surface(engine, alpha, -1, false) : NULL;
    if (out != NULL && mask != NULL && mask->width == out->width && mask->height == out->height) {
        size_t count = (size_t)out->width * (size_t)out->height;
        for (size_t i = 0; i < count; i++) {
            texel(out, i)[3] = texel(mask, i)[2]; /* the DLL's first byte: blue */
        }
    }
    eng_texture_changed(engine, target);
}

/* One water pixel: twice the neighbours' average less the older frame, damped, kept in 0-255 */
static uint8_t water_step(int32_t average, int32_t older, int32_t damping)
{
    int32_t v = 2 * average - older;
    v = v < 0 ? 0 : v;
    if (damping >= 0 && damping < 16) {
        v -= v >> damping;
    }
    return (uint8_t)(v > 255 ? 255 : v);
}

/*
 * Water Texture: the target's two slots hold the last two frames of a water
 * surface: the older one becomes twice the current one's neighbour average
 * less itself, less its 2^-Damping part, and is the current slot from then
 * on. As the DLL's SSE2 path computes it: the first and last rows average
 * their four neighbours (the Border Color off the image) to a quarter,
 * the other rows average the rounded means of the vertical and of the
 * horizontal pairs.
 */
void nmo_engine_bitmap_ripple(nmo_engine_t *engine, nmo_object_id_t target,
    int32_t damping, const float border_color[4])
{
    eng_texture_t *texture = eng_texture(engine, target);
    if (texture == NULL) return;
    int32_t current = eng_texture_current_slot(engine, target), other = (current - 1) & 1;
    eng_surface_t *now = eng_texture_surface(engine, texture, current);
    eng_surface_t *older = eng_texture_surface(engine, texture, other);
    if (now == NULL || older == NULL || now->rgba == NULL || older->rgba == NULL || now->width != older->width ||
        now->height != older->height || now->width < 2 || now->height < 2) {
        return;
    }
    older->dirty = true;
    const nmo_color_t border_rgba = {border_color[0], border_color[1], border_color[2], border_color[3]};
    uint32_t argb = nmo_color_to_argb32_fixed(&border_rgba);
    const int32_t border[4] = {(int32_t)((argb >> 16) & 0xFFu), (int32_t)((argb >> 8) & 0xFFu),
                               (int32_t)(argb & 0xFFu), (int32_t)(argb >> 24)};
    int32_t w = now->width, h = now->height;
    for (int32_t y = 0; y < h; y++) {
        for (int32_t x = 0; x < w; x++) {
            uint8_t *o = texel(older, (size_t)y * (size_t)w + (size_t)x);
            for (int c = 0; c < 4; c++) {
                int32_t left = x > 0 ? texel(now, (size_t)y * (size_t)w + (size_t)(x - 1))[c] : border[c];
                int32_t right = x + 1 < w ? texel(now, (size_t)y * (size_t)w + (size_t)(x + 1))[c] : border[c];
                int32_t up = y > 0 ? texel(now, (size_t)(y - 1) * (size_t)w + (size_t)x)[c] : border[c];
                int32_t down = y + 1 < h ? texel(now, (size_t)(y + 1) * (size_t)w + (size_t)x)[c] : border[c];
                int32_t average = (y == 0 || y == h - 1)
                                      ? (left + right + up + down) >> 2
                                      : (((up + down + 1) >> 1) + ((left + right + 1) >> 1)) >> 1;
                o[c] = water_step(average, o[c], damping);
            }
        }
    }
    eng_texture_set_slot(engine, texture, other);
    eng_texture_changed(engine, target);
}

bool nmo_engine_bitmap_sample(nmo_engine_t *engine, nmo_object_id_t target, int32_t slot,
    const float uv[2], bool homogeneous, int32_t mode, float color[4])
{
    memset(color, 0, 4u * sizeof(*color));
    eng_texture_t *texture = engine != NULL ? eng_texture(engine, target) : NULL;
    if (texture == NULL) return true;
    int32_t width = 0, height = 0;
    eng_bitmap_size(engine, texture, &width, &height);
    double u = uv[0], v = uv[1];
    if (!homogeneous) {
        u = (double)(float)(u / (double)width);
        v = (double)(float)(v / (double)height);
    }
    const bool outside = u < 0.0 || v < 0.0 || !(u < 1.0) || !(v < 1.0);
    double *coords[2] = {&u, &v};
    for (int k = 0; k < 2; k++) {
        double *c = coords[k];
        if (mode == VXTEXTURE_ADDRESSWRAP || mode == VXTEXTURE_ADDRESSMIRROR) {
            int64_t whole = (int64_t)*c;
            *c -= (double)whole;
            if (*c < 0.0) {
                *c += 1.0;
            }
            if (mode == VXTEXTURE_ADDRESSMIRROR && (whole & 1)) {
                *c = 1.0 - *c;
            }
        } else if (mode == VXTEXTURE_ADDRESSCLAMP || mode == VXTEXTURE_ADDRESSBORDER) {
            *c = *c < 0.0 ? 0.0 : *c > 1.0 ? 1.0 : *c;
        }
        *c = (double)(float)*c;
    }
    int32_t x = (int32_t)(int64_t)((double)(width - 1) * u), y = (int32_t)(int64_t)((double)(height - 1) * v);
    eng_surface_t *surface = eng_texture_surface(engine, texture, slot);
    if (surface != NULL && surface->rgba != NULL && x >= 0 && y >= 0 && x < surface->width && y < surface->height) {
        const uint8_t *p = texel(surface, (size_t)y * (size_t)surface->width + (size_t)x);
        for (int c = 0; c < 4; c++) {
            color[c] = (float)((double)p[c] * 0.0039215689);
        }
    }
    return outside;
}

const char *nmo_engine_bitmap_file_name(nmo_engine_t *engine, nmo_object_id_t target)
{
    eng_texture_t *texture = eng_texture(engine, target);
    if (texture == NULL) return "";
    nmo_bitmap_slots_t bitmap;
    const char *path = NULL;
    if (eng_bitmap_view(engine, target, &bitmap)) {
        path = bitmap.has_movie_filename ? bitmap.movie_filename : NULL;
        if (path == NULL && bitmap.has_slot_filenames && bitmap.slot_count > 0) {
            path = bitmap.slot_filenames[0];
        }
    }
    if (texture->files.count > 0 && NMO_ARRAY_DATA(char *, &texture->files)[0] != NULL && !texture->movie) {
        path = NMO_ARRAY_DATA(char *, &texture->files)[0];
    }
    const char *name = path != NULL ? path : "";
    for (const char *c = name; *c != '\0'; c++) {
        if (*c == '\\' || *c == '/' || *c == ':') {
            name = c + 1;
        }
    }
    return name;
}

bool nmo_engine_bitmap_dimensions(nmo_engine_t *engine, nmo_object_id_t target, int32_t *width, int32_t *height)
{
    eng_texture_t *texture = eng_texture(engine, target);
    int32_t w = 0, h = 0;
    bool available = texture != NULL && eng_bitmap_size(engine, texture, &w, &h);
    if (width != NULL) *width = w;
    if (height != NULL) *height = h;
    return available;
}

bool nmo_engine_bitmap_open_movie(nmo_engine_t *engine, nmo_object_id_t target, const char *path)
{
    eng_texture_t *texture = eng_texture(engine, target);
    if (texture == NULL || path == NULL) return false;
    int32_t frames = eng_movie_frame_count(engine, path);
    if (frames < 0) return false;

    texture->movie = true;
    texture->slot_count = frames;
    eng_texture_set_slot(engine, texture, 0);
    eng_movie_close(texture->movie_reader);
    texture->movie_reader = eng_movie_open(engine, path);
    eng_texture_changed(engine, texture->id);
    return true;
}

bool nmo_engine_queue_bitmap_buffer_copy(nmo_engine_t *engine, nmo_object_id_t target,
    const float source[4], const float destination[4])
{
    if (eng_texture(engine, target) == NULL ||
        destination[2] - destination[0] != source[2] - source[0] ||
        destination[3] - destination[1] != source[3] - source[1]) return false;
    eng_render_copy_buffer(engine, target, 0, source, destination);
    return true;
}
