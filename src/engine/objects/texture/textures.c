/**
 * @file textures.c
 * @brief Texture images: the slots the file saved, user mipmaps, the surfaces
 *        blocks draw into, and VxMath's 32-bit image resize.
 */

#include "texture_internal.h"
#include "object/builtin/nmo_mesh_schemas.h"

#include "core/nmo_arena.h"
#include "format/nmo_image.h"
#include "format/nmo_stb_adapter.h"
#include "object/builtin/nmo_bitmap_slots.h"
#include "object/builtin/nmo_texture_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"

#include <stdlib.h>
#include <string.h>

bool nmo_engine_texture_dimensions(nmo_engine_t *engine, nmo_object_id_t id,
                                    int32_t *out_width, int32_t *out_height)
{
    if (engine == NULL) return false;
    nmo_engine_image_t image;
    if (nmo_engine_texture_image(engine, id, &image)) {
        if (out_width != NULL) *out_width = image.width;
        if (out_height != NULL) *out_height = image.height;
        return true;
    }
    const nmo_texture_state_t *texture = nmo_world_get(engine->world, id, NMO_CID_TEXTURE);
    eng_texture_t *runtime = eng_texture(engine, id);
    if (texture == NULL) return false;
    int32_t width = texture->reader_width, height = texture->reader_height;
    const int32_t current = eng_texture_current_slot(engine, id);
    if (runtime != NULL && current >= 0 && (uint32_t)current < texture->slot_count && texture->raw_slots != NULL) {
        width = texture->raw_slots[current].width;
        height = texture->raw_slots[current].height;
    }
    if (out_width != NULL) *out_width = width;
    if (out_height != NULL) *out_height = height;
    return true;
}

/* ============================================================================
 * Texture images
 * ============================================================================ */

/* An owned RGBA copy of a decoded image. */
static uint8_t *eng_rgba_copy(nmo_engine_t *engine, const uint8_t *pixels, int width, int height, int channels)
{
    size_t count = (size_t)width * (size_t)height;
    uint8_t *rgba = pixels != NULL && count > 0 ? eng_storage_calloc(engine->world_allocator, count, 4u) : NULL;
    for (size_t i = 0; rgba != NULL && i < count; i++) {
        for (int c = 0; c < 4; c++) {
            rgba[i * 4 + (size_t)c] = c < channels ? pixels[i * (size_t)channels + (size_t)c] : 0xFF;
        }
        if (channels == 1 || channels == 2) {
            rgba[i * 4 + 1] = rgba[i * 4 + 2] = rgba[i * 4];
            rgba[i * 4 + 3] = channels == 2 ? pixels[i * 2 + 1] : 0xFF;
        }
    }
    return rgba;
}

/* Decode an embedded slot payload (reader / raw / bitmap2) strictly read-only. */
uint8_t *eng_decode_embedded_slot(const nmo_bitmap_slots_t *state, uint32_t index,
                                  nmo_arena_t *arena, int *w, int *h, int *ch)
{
    if (state == NULL || arena == NULL || index >= state->slot_count) {
        return NULL;
    }
    switch (state->kind) {
    case CKTEXTURE_BITMAP_READER:
        if (state->reader_slots != NULL && state->reader_slots[index].data != NULL) {
            const nmo_texture_reader_slot_t *rs = &state->reader_slots[index];
            uint8_t *pixels =
                nmo_stbi_load_from_memory(arena, rs->data, (int)rs->data_size, w, h, ch, 4);
            if (pixels != NULL) {
                *ch = 4;
                size_t count = (size_t)(*w) * (size_t)(*h);
                if (rs->alpha_plane != NULL && rs->alpha_plane_size > 0) {
                    size_t usable = rs->alpha_plane_size < count ? rs->alpha_plane_size : count;
                    for (size_t i = 0; i < usable; i++) {
                        pixels[i * 4 + 3] = rs->alpha_plane[i];
                    }
                } else if (rs->format_type == 2 && rs->alpha_count == 1) {
                    for (size_t i = 0; i < count; i++) {
                        pixels[i * 4 + 3] = (uint8_t)rs->alpha_value;
                    }
                }
            }
            return pixels;
        }
        break;
    case CKTEXTURE_BITMAP_RAW:
        if (state->raw_slots != NULL) {
            const nmo_texture_raw_slot_t *rs = &state->raw_slots[index];
            uint8_t *pixels = NULL;
            if ((rs->compression & 0xFu) == 0 && rs->width > 0 && rs->height > 0 &&
                nmo_image_reconstruct_pixels(rs->red_data, rs->green_data, rs->blue_data,
                                             rs->alpha_data, rs->red_size, rs->green_size,
                                             rs->blue_size, rs->alpha_size, rs->width,
                                             rs->height, rs->bits_per_pixel, arena, &pixels,
                                             ch) == NMO_OK) {
                *w = rs->width;
                *h = rs->height;
                return pixels;
            }
        }
        break;
    case CKTEXTURE_BITMAP_BITMAP2:
        if (state->bitmap2_slots != NULL && state->bitmap2_slots[index].buffer != NULL) {
            const uint8_t *data = NULL;
            size_t size = 0;
            nmo_texture_bitmap2_image(&state->bitmap2_slots[index], &data, &size, NULL);
            uint8_t *pixels = nmo_stbi_load_from_memory(arena, data, (int)size, w, h, ch, 4);
            if (pixels != NULL) {
                *ch = 4;
            }
            return pixels;
        }
        break;
    default:
        break;
    }
    return NULL;
}

/* The pixels of a texture's or sprite's slot, as its reader, raw planes or file give them */
static uint8_t *eng_decode_slot(nmo_engine_t *engine, const nmo_bitmap_slots_t *state,
                                const eng_texture_t *texture, int32_t slot, nmo_arena_t *arena,
                                int *w, int *h, int *ch)
{
    uint32_t index = (uint32_t)slot;
    const char *loaded = (size_t)slot < texture->files.count ? NMO_ARRAY_DATA(char *, &texture->files)[slot] : NULL;
    if (loaded == NULL) {
        uint8_t *embedded = eng_decode_embedded_slot(state, index, arena, w, h, ch);
        if (embedded != NULL) {
            return embedded;
        }
    }
    /* An external file: the slot's file name, read where the host finds it */
    const char *name = loaded != NULL ? loaded
                       : state->slot_filenames != NULL && index < state->slot_count
                           ? state->slot_filenames[index]
                           : NULL;
    size_t size = 0;
    unsigned char *file =
        name != NULL && name[0] != '\0' ? eng_read_path_file(engine, engine->host_allocator, name, 0, &size) : NULL;
    uint8_t *pixels =
        file != NULL ? nmo_stbi_load_from_memory(arena, file, (int)size, w, h, ch, 4) : NULL;
    eng_storage_free(engine->host_allocator, file);
    if (pixels != NULL) {
        *ch = 4;
    }
    return pixels;
}

/* CKBitmapData's transparent color (black unless set): those pixels are clear */
static void eng_key_image(const nmo_engine_t *engine, const eng_texture_t *texture, uint8_t *rgba, int w, int h)
{
    if (!eng_texture_transparent(engine, texture->id) || rgba == NULL) {
        return;
    }
    uint32_t key = eng_texture_transparent_color(engine, texture->id);
    uint8_t r = (uint8_t)(key >> 16), g = (uint8_t)(key >> 8), b = (uint8_t)key;
    size_t count = (size_t)w * (size_t)h;
    for (size_t i = 0; i < count; i++) {
        uint8_t *p = &rgba[i * 4];
        if (p[0] == r && p[1] == g && p[2] == b) {
            p[3] = 0;
        }
    }
}

static eng_image_t *eng_find_image(eng_textures_t *textures, nmo_object_id_t texture)
{
    for (size_t i = 0; i < textures->images.count; i++) {
        if (NMO_ARRAY_DATA(eng_image_t, &textures->images)[i].texture == texture) {
            return &NMO_ARRAY_DATA(eng_image_t, &textures->images)[i];
        }
    }
    return NULL;
}

void eng_texture_changed(nmo_engine_t *engine, nmo_object_id_t texture)
{
    eng_textures_t *textures = eng_textures_state(engine);
    if (textures == NULL) return;
    eng_image_t *image = eng_find_image(textures, texture);
    if (image != NULL) {
        image->slot = -1;
    }
    /* Its cube faces and user mipmap levels are read again, keyed as the image now is */
    for (size_t i = 0; i < textures->cube_faces.count; i++) {
        eng_image_t *face = &NMO_ARRAY_DATA(eng_image_t, &textures->cube_faces)[i];
        if (face->texture == texture) {
            eng_storage_free(engine->world_allocator, face->rgba);
            face->rgba = NULL;
            face->width = -1; /* read again where it is */
        }
    }
    for (size_t i = 0; i < textures->user_mipmaps.count; i++) {
        eng_image_t *level = &NMO_ARRAY_DATA(eng_image_t, &textures->user_mipmaps)[i];
        if (level->texture == texture) {
            eng_storage_free(engine->world_allocator, level->rgba);
            level->rgba = NULL;
            level->texture = 0;
        }
    }
}

/* `image` filled with slot `slot`'s RGBA, keyed: the movie's frame, the image a block
   wrote, else the file's */
static void eng_slot_image(nmo_engine_t *engine, const nmo_bitmap_slots_t *state,
                           eng_texture_t *slots, int32_t slot, eng_image_t *image)
{
    const uint8_t *frame = NULL;
    int32_t fw = 0, fh = 0;
    if (slots->movie && slots->movie_reader != NULL &&
        eng_movie_frame(slots->movie_reader, slot, &frame, &fw, &fh)) {
        image->rgba = eng_rgba_copy(engine, frame, fw, fh, 4);
        image->width = image->rgba != NULL ? fw : 0;
        image->height = image->rgba != NULL ? fh : 0;
        return;
    }
    const eng_surface_t *surface =
        (size_t)slot < slots->surfaces.count && NMO_ARRAY_DATA(eng_surface_t, &slots->surfaces)[slot].rgba != NULL
            ? &NMO_ARRAY_DATA(eng_surface_t, &slots->surfaces)[slot]
            : NULL;
    int w = 0, h = 0, ch = 0;
    if (surface != NULL) {
        w = surface->width;
        h = surface->height;
        image->rgba = eng_rgba_copy(engine, surface->rgba, w, h, 4);
    } else {
        nmo_arena_t *arena = nmo_arena_create(engine->host_allocator, 1u << 16);
        uint8_t *pixels = arena != NULL ? eng_decode_slot(engine, state, slots, slot, arena, &w, &h, &ch)
                                        : NULL;
        image->rgba = eng_rgba_copy(engine, pixels, w, h, ch);
        if (arena != NULL) {
            nmo_arena_destroy(arena);
        }
    }
    if (image->rgba != NULL) {
        image->width = w;
        image->height = h;
        eng_key_image(engine, slots, image->rgba, w, h);
    }
}

bool nmo_engine_texture_image(nmo_engine_t *engine, nmo_object_id_t texture,
                              nmo_engine_image_t *out)
{
    eng_textures_t *textures = eng_textures_state(engine);
    if (textures == NULL || out == NULL) {
        return false;
    }
    eng_texture_t *slots = eng_texture(engine, texture);
    nmo_bitmap_slots_t bitmap;
    if (slots == NULL || !eng_bitmap_view(engine, texture, &bitmap)) {
        return false;
    }
    const nmo_bitmap_slots_t *state = &bitmap;
    int32_t slot = eng_texture_current_slot(engine, texture);
    eng_image_t *image = eng_find_image(textures, texture);
    if (image == NULL) {
        if (!NMO_ARRAY_PUSH(&textures->images, engine->world_allocator, image)) {
            return false;
        }
        image->texture = texture;
        image->slot = -1;
    }
    if (image->slot != slot) {
        eng_storage_free(engine->world_allocator, image->rgba);
        image->rgba = NULL;
        image->width = image->height = 0;
        image->slot = slot;
        image->version = ++textures->image_version;
        eng_slot_image(engine, state, slots, slot, image);
    }
    out->width = image->width;
    out->height = image->height;
    out->rgba = image->rgba;
    out->version = image->version;
    out->mipmapped = eng_texture_mipmap_level(engine, texture) != 0;
    return image->rgba != NULL;
}

static const nmo_texture_state_t *eng_texture_state(const nmo_engine_t *engine,
                                                   nmo_object_id_t texture);
static uint8_t *eng_decode_user_level(nmo_engine_t *engine, const nmo_texture_state_t *state, int32_t level, int32_t *w,
                                      int32_t *h);

bool nmo_engine_texture_cube_map(const nmo_engine_t *engine, nmo_object_id_t texture)
{
    const nmo_texture_state_t *state = engine != NULL ? eng_texture_state(engine, texture) : NULL;
    return state != NULL && state->is_cubemap;
}

bool nmo_engine_texture_face_image(nmo_engine_t *engine, nmo_object_id_t texture, int32_t face,
                                   nmo_engine_image_t *out)
{
    eng_textures_t *textures = eng_textures_state(engine);
    if (textures == NULL || out == NULL || face < 0 || face >= 6 ||
        !nmo_engine_texture_cube_map(engine, texture)) {
        return false;
    }
    eng_texture_t *slots = eng_texture(engine, texture);
    nmo_bitmap_slots_t bitmap;
    if (slots == NULL || face >= slots->slot_count || !eng_bitmap_view(engine, texture, &bitmap)) {
        return false;
    }
    eng_image_t *image = NULL;
    for (size_t i = 0; i < textures->cube_faces.count && image == NULL; i++) {
        eng_image_t *cached = &NMO_ARRAY_DATA(eng_image_t, &textures->cube_faces)[i];
        if (cached->texture == texture && cached->slot == face) {
            image = cached;
        }
    }
    if (image == NULL) {
        if (!NMO_ARRAY_PUSH(&textures->cube_faces, engine->world_allocator, image)) {
            return false;
        }
        image->texture = texture;
        image->slot = face;
        image->width = -1;
    }
    if (image->width < 0) {
        image->width = image->height = 0;
        image->version = ++textures->image_version;
        eng_slot_image(engine, &bitmap, slots, face, image);
    }
    out->width = image->width;
    out->height = image->height;
    out->rgba = image->rgba;
    out->version = image->version;
    out->mipmapped = eng_texture_mipmap_level(engine, texture) != 0;
    return image->rgba != NULL;
}

/* The surface entry of `slot`, the list grown to it; NULL without memory */
static eng_surface_t *eng_surface_entry(nmo_engine_t *engine, eng_texture_t *texture, int32_t slot)
{
    while (texture->surfaces.count <= (size_t)slot) {
        eng_surface_t *item = NULL;
        if (!NMO_ARRAY_PUSH(&texture->surfaces, engine->world_allocator, item)) {
            return NULL;
        }
    }
    return &NMO_ARRAY_DATA(eng_surface_t, &texture->surfaces)[slot];
}

eng_surface_t *eng_texture_surface(nmo_engine_t *engine, eng_texture_t *texture, int32_t slot)
{
    slot = slot < 0 ? eng_texture_current_slot(engine, texture->id) : slot;
    if (slot < 0 || slot >= texture->slot_count || texture->movie) {
        return NULL;
    }
    eng_surface_t *surface = eng_surface_entry(engine, texture, slot);
    if (surface == NULL || surface->rgba != NULL) {
        return surface != NULL && surface->rgba != NULL ? surface : NULL;
    }
    nmo_bitmap_slots_t bitmap;
    nmo_arena_t *arena =
        eng_bitmap_view(engine, texture->id, &bitmap) ? nmo_arena_create(engine->host_allocator, 1u << 16) : NULL;
    int w = 0, h = 0, ch = 0;
    uint8_t *pixels = arena != NULL ? eng_decode_slot(engine, &bitmap, texture, slot, arena, &w, &h, &ch) : NULL;
    uint8_t *rgba = eng_rgba_copy(engine, pixels, w, h, ch);
    if (arena != NULL) {
        nmo_arena_destroy(arena);
    }
    surface = eng_surface_entry(engine, texture, slot); /* decoding may have grown the list */
    if (rgba == NULL || surface == NULL) {
        eng_storage_free(engine->world_allocator, rgba);
        return NULL;
    }
    *surface = (eng_surface_t){w, h, rgba, false};
    return surface;
}

eng_surface_t *eng_texture_surface_mut(nmo_engine_t *engine, eng_texture_t *texture, int32_t slot)
{
    eng_surface_t *surface = eng_texture_surface(engine, texture, slot);
    if (surface != NULL) {
        surface->dirty = true;
    }
    return surface;
}

/* The texture's size: its first image's (CKBitmapData keeps one for every slot) */
bool eng_bitmap_size(nmo_engine_t *engine, eng_texture_t *texture, int32_t *w, int32_t *h)
{
    for (int32_t slot = 0; slot < texture->slot_count; slot++) {
        const eng_surface_t *surface = eng_texture_surface(engine, texture, slot);
        if (surface != NULL) {
            *w = surface->width;
            *h = surface->height;
            return true;
        }
    }
    return false;
}

bool eng_texture_create(nmo_engine_t *engine, eng_texture_t *texture, int32_t width, int32_t height,
                        int32_t slot)
{
    int32_t w = 0, h = 0;
    if (slot < 0 || width <= 0 || height <= 0 ||
        (!(texture->slot_count <= 1 && slot == 0) && eng_bitmap_size(engine, texture, &w, &h) &&
         (w != width || h != height))) {
        return false;
    }
    size_t count = (size_t)width * (size_t)height;
    uint8_t *rgba = eng_storage_calloc(engine->world_allocator, count, 4u);
    eng_surface_t *surface = rgba != NULL ? eng_surface_entry(engine, texture, slot) : NULL;
    if (surface == NULL) {
        eng_storage_free(engine->world_allocator, rgba);
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        rgba[i * 4 + 3] = 0xFF; /* opaque black */
    }
    eng_storage_free(engine->world_allocator, surface->rgba);
    *surface = (eng_surface_t){width, height, rgba, true};
    if ((size_t)slot < texture->files.count) {
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(char *, &texture->files)[slot]); /* no file any more */
        NMO_ARRAY_DATA(char *, &texture->files)[slot] = NULL;
    }
    if (slot >= texture->slot_count) {
        texture->slot_count = slot + 1;
    }
    const int32_t current = eng_texture_current_slot(engine, texture->id);
    if (current < 0 || current >= texture->slot_count) {
        eng_texture_set_slot(engine, texture, slot);
    }
    /* Another size drops the user mipmap levels (RCKTexture::Create) */
    if (w != width || h != height) {
        for (size_t l = 0; l < texture->levels.count; l++) {
            eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_surface_t, &texture->levels)[l].rgba);
        }
        texture->levels.count = 0;
        texture->user_levels = false;
        texture->levels_cleared = true;
    }
    eng_texture_changed(engine, texture->id);
    return true;
}

static bool eng_power_of_two(int32_t n)
{
    return n > 0 && (n & (n - 1)) == 0;
}

bool eng_texture_use_user_levels(nmo_engine_t *engine, eng_texture_t *texture)
{
    if (texture->user_levels) {
        return true;
    }
    const nmo_texture_state_t *state = eng_texture_state(engine, texture->id);
    int32_t file_levels = state != NULL && state->has_user_mipmaps && state->user_mipmaps != NULL
                              ? (int32_t)state->user_mipmap_count
                              : 0;
    int32_t w = 0, h = 0;
    if (file_levels == 0 && (texture->slot_count != 1 || !eng_bitmap_size(engine, texture, &w, &h) ||
                             !eng_power_of_two(w) || !eng_power_of_two(h))) {
        return false;
    }
    int32_t count = file_levels;
    for (int32_t side = w > h ? w : h; file_levels == 0 && side > 1; side >>= 1) {
        count++;
    }
    for (int32_t l = 0; l < count; l++) {
        eng_surface_t *level = NULL;
        if (!NMO_ARRAY_PUSH(&texture->levels, engine->world_allocator, level)) {
            return false;
        }
        if (file_levels > 0) {
            level->rgba = eng_decode_user_level(engine, state, l + 1, &level->width, &level->height);
        } else {
            w = w > 1 ? w >> 1 : 1;
            h = h > 1 ? h >> 1 : 1;
            *level = (eng_surface_t){w, h, eng_storage_calloc(engine->world_allocator, (size_t)w * (size_t)h, 4u), false};
        }
    }
    texture->user_levels = true;
    texture->levels_cleared = false;
    eng_texture_changed(engine, texture->id);
    return true;
}

/* ============================================================================
 * VxResizeImage32 (VxMath's VxBlitEngine::ResizeImage for 32-bit images)
 * ============================================================================ */

/* Its two pixels mixed, `t` of the second (16.16 fraction), each byte on its own */
static uint32_t eng_lerp_pixel(uint32_t a, uint32_t b, uint32_t t)
{
    uint32_t s = 0x10000u - t;
    uint32_t g = (t * ((b >> 8) & 0xFFu) + s * ((a >> 8) & 0xFFu)) & 0xFFFF00FFu;
    return ((s * ((a >> 16) & 0xFFu) + t * ((b >> 16) & 0xFFu)) & 0xFFFF0000u) |
           ((s * ((a >> 16) & 0xFF00u) + t * ((b >> 16) & 0xFF00u)) & 0xFF000000u) |
           ((((t * (b & 0xFFu) + s * (a & 0xFFu)) >> 8) | g) >> 8);
}

/* Sums of the bytes of pixels (each byte times its 16.16 weight) back to a pixel, times `scale` */
static uint32_t eng_pack_sums(uint32_t scale, const uint32_t c[4])
{
    return ((((scale * (c[1] >> 16)) & 0xFFFF00FFu) | ((scale * (c[0] >> 16)) >> 8)) >> 8) |
           ((scale * (c[2] >> 16)) & 0xFFFF0000u) | ((scale * ((c[3] >> 8) & 0xFFFF00u)) & 0xFF000000u);
}

static void eng_add_pixel(uint32_t c[4], uint32_t pixel)
{
    c[0] += (pixel & 0xFFu) << 16;
    c[1] += (pixel & 0xFF00u) << 8;
    c[2] += pixel & 0xFF0000u;
    c[3] += (pixel >> 8) & 0xFF0000u;
}

static void eng_add_weighted(uint32_t c[4], uint32_t pixel, uint32_t weight)
{
    c[0] += weight * (pixel & 0xFFu);
    c[1] += weight * ((pixel >> 8) & 0xFFu);
    c[2] += weight * ((pixel >> 16) & 0xFFu);
    c[3] += weight * (pixel >> 24);
}

typedef struct eng_resize {
    int32_t w1, w2, h1;
    uint32_t wr1, wr2, hr2;
} eng_resize_t;

/* A line of w1 pixels to w2: each the average of the pixels it covers (ResizeHLine_EqualY_ShrinkX) */
static void eng_shrink_line(const eng_resize_t *r, const uint32_t *src, uint32_t *dst)
{
    uint32_t pos = 0;
    int32_t x = 0;
    for (int32_t out = 0; out < r->w2; out++) {
        uint32_t c[4] = {0, 0, 0, 0};
        eng_add_weighted(c, src[x], 0x10000u - (pos & 0xFFFFu));
        uint32_t next = pos + r->wr1;
        int32_t end = (int32_t)(next >> 16);
        for (int32_t i = x + 1; i < end; i++) {
            eng_add_pixel(c, src[i]);
        }
        int32_t at = end > x + 1 ? end : x + 1;
        if (end < r->w1 && next != 0) {
            eng_add_weighted(c, src[at], next & 0xFFFFu);
        }
        x = end;
        pos = next;
        dst[out] = eng_pack_sums(r->wr2, c);
    }
}

/* A line of w1 pixels to w2, mixing neighbours, then the last pixel (ResizeHLine_EqualY_GrowX) */
static void eng_grow_line(const eng_resize_t *r, const uint32_t *src, uint32_t *dst)
{
    int32_t out = 0;
    int32_t limit = (r->w1 << 16) - 0x10000;
    for (uint32_t pos = 0; (int32_t)pos < limit; pos += r->wr1) {
        uint32_t i = pos >> 16;
        dst[out++] = eng_lerp_pixel(src[i], src[i + 1], pos & 0xFFFFu);
    }
    for (; out < r->w2; out++) {
        dst[out] = src[r->w1 - 1];
    }
}

static void eng_resize_line(const eng_resize_t *r, const uint32_t *src, uint32_t *dst)
{
    if (r->w1 == r->w2) {
        memcpy(dst, src, (size_t)r->w2 * sizeof(uint32_t));
    } else if (r->w1 > r->w2) {
        eng_shrink_line(r, src, dst);
    } else {
        eng_grow_line(r, src, dst);
    }
}

void eng_resize_image32(nmo_allocator_t *allocator, const uint32_t *src, int32_t w1, int32_t h1,
                        uint32_t *dst, int32_t w2, int32_t h2)
{
    if (allocator == NULL || src == NULL || dst == NULL || w1 <= 0 || h1 <= 0 || w2 <= 0 || h2 <= 0) {
        return;
    }
    eng_resize_t r = {w1, w2, h1, (uint32_t)((w1 << 16) / w2), (uint32_t)((w2 << 16) / w1),
                      (uint32_t)((h2 << 16) / h1)};
    uint32_t hr1 = (uint32_t)((h1 << 16) / h2);
    uint32_t *line = (uint32_t *)eng_storage_alloc(
        allocator, ((size_t)w1 + 1u) * sizeof(uint32_t));
    if (line == NULL) {
        return;
    }
    if (h1 == h2) {
        for (int32_t y = 0; y < h1; y++) {
            eng_resize_line(&r, &src[(size_t)y * (size_t)w1], &dst[(size_t)y * (size_t)w2]);
        }
    } else if (h1 > h2) {
        /* Each row the average of the rows it covers (ResizeHLine_ShrinkY_*) */
        uint32_t start = 0;
        for (int32_t y = 0; y < h2; y++) {
            uint32_t end = start + hr1;
            const uint32_t *row = &src[(size_t)(start >> 16) * (size_t)w1];
            int32_t end_row = (int16_t)(end >> 16), full = end_row - (int16_t)(start >> 16) - 1;
            uint32_t *sums = w1 == w2 ? &dst[(size_t)y * (size_t)w2] : line;
            for (int32_t x = 0; x < w1; x++) {
                uint32_t c[4] = {0, 0, 0, 0};
                eng_add_weighted(c, row[x], 0x10000u - (start & 0xFFFFu));
                const uint32_t *below = &row[x];
                for (int32_t k = 0; k < full; k++) {
                    below += w1;
                    eng_add_pixel(c, *below);
                }
                if (end_row < h1) {
                    eng_add_weighted(c, below[w1], end & 0xFFFFu);
                }
                sums[x] = eng_pack_sums(r.hr2, c);
            }
            if (w1 != w2) {
                eng_resize_line(&r, line, &dst[(size_t)y * (size_t)w2]);
            }
            start = end;
        }
    } else {
        /* Each row mixes the two rows about it (ResizeHLine_GrowY_*), then the last row repeats */
        int32_t limit = (h1 << 16) - 0x10000, y = 0;
        for (uint32_t pos = 0; (int32_t)pos < limit; pos += hr1, y++) {
            const uint32_t *row = &src[(size_t)(pos >> 16) * (size_t)w1];
            uint32_t *mixed = w1 == w2 ? &dst[(size_t)y * (size_t)w2] : line;
            for (int32_t x = 0; x < w1; x++) {
                mixed[x] = eng_lerp_pixel(row[x], row[x + w1], pos & 0xFFFFu);
            }
            if (w1 != w2) {
                eng_resize_line(&r, line, &dst[(size_t)y * (size_t)w2]);
            }
        }
        for (; y < h2; y++) {
            eng_resize_line(&r, &src[(size_t)(h1 - 1) * (size_t)w1], &dst[(size_t)y * (size_t)w2]);
        }
    }
    eng_storage_free(allocator, line);
}

bool eng_texture_resize(nmo_engine_t *engine, eng_texture_t *texture, int32_t width, int32_t height)
{
    int32_t w = 0, h = 0;
    if (texture->movie || texture->slot_count == 0 || !eng_bitmap_size(engine, texture, &w, &h) ||
        width <= 0 || height <= 0) {
        return false;
    }
    if (w == width && h == height) {
        return true;
    }
    size_t count = (size_t)width * (size_t)height;
    for (int32_t slot = 0; slot < texture->slot_count; slot++) {
        eng_surface_t *surface = eng_texture_surface(engine, texture, slot);
        uint8_t *rgba = eng_storage_calloc(engine->world_allocator, count, 4u);
        if (rgba == NULL) {
            return false;
        }
        if (surface != NULL) {
            eng_resize_image32(engine->host_allocator, (const uint32_t *)surface->rgba, surface->width,
                               surface->height, (uint32_t *)rgba, width, height);
            eng_storage_free(engine->world_allocator, surface->rgba);
        } else {
            for (size_t i = 0; i < count; i++) {
                rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 0;
                rgba[i * 4 + 3] = 0xFF; /* a slot without an image: opaque black */
            }
            surface = eng_surface_entry(engine, texture, slot);
            if (surface == NULL) {
                eng_storage_free(engine->world_allocator, rgba);
                return false;
            }
        }
        *surface = (eng_surface_t){width, height, rgba, true};
    }
    eng_texture_changed(engine, texture->id);
    return true;
}

static const nmo_texture_state_t *eng_texture_state(const nmo_engine_t *engine,
                                                   nmo_object_id_t texture)
{
    nmo_world_row_t object_row;
    nmo_world_resolve((engine != NULL && texture != 0) ? engine->world : NULL, texture, &object_row);
    return object_row.class_id == NMO_CID_TEXTURE
               ? nmo_world_row_get(&object_row, NMO_CID_TEXTURE)
               : NULL;
}

/* The engine's state of a texture when it made one */
static const eng_texture_t *eng_texture_known(const nmo_engine_t *engine, nmo_object_id_t texture)
{
    const eng_textures_t *textures = eng_textures_state(engine);
    if (textures == NULL || textures->texture_cid == 0 || texture == 0) return NULL;
    const eng_texture_t *t = nmo_world_get(engine->world, texture, textures->texture_cid);
    return t != NULL && t->id == texture ? t : NULL;
}

/* User mipmap level `level` (from 1) the file saved, RGBA unkeyed (malloc'ed); NULL when unreadable */
static uint8_t *eng_decode_user_level(nmo_engine_t *engine, const nmo_texture_state_t *state, int32_t level, int32_t *w, int32_t *h)
{
    const nmo_texture_raw_slot_t *rs = &state->user_mipmaps[level - 1];
    nmo_arena_t *arena = nmo_arena_create(engine->host_allocator, 1u << 16);
    uint8_t *pixels = NULL;
    int channels = 0;
    if (arena == NULL || (rs->compression & 0xFu) != 0 || rs->width <= 0 || rs->height <= 0 ||
        nmo_image_reconstruct_pixels(rs->red_data, rs->green_data, rs->blue_data, rs->alpha_data,
                                     rs->red_size, rs->green_size, rs->blue_size, rs->alpha_size,
                                     rs->width, rs->height, rs->bits_per_pixel, arena, &pixels,
                                     &channels) != NMO_OK) {
        nmo_arena_destroy(arena);
        return NULL;
    }
    uint8_t *rgba = eng_rgba_copy(engine, pixels, rs->width, rs->height, channels);
    nmo_arena_destroy(arena);
    *w = rs->width;
    *h = rs->height;
    return rgba;
}

int32_t nmo_engine_texture_user_mipmap_count(const nmo_engine_t *engine, nmo_object_id_t texture)
{
    const eng_texture_t *known = eng_texture_known(engine, texture);
    if (known != NULL && known->user_levels) {
        return (int32_t)known->levels.count;
    }
    const nmo_texture_state_t *state = eng_texture_state(engine, texture);
    return state != NULL && state->has_user_mipmaps && state->user_mipmaps != NULL
               ? (int32_t)state->user_mipmap_count
               : 0;
}

bool nmo_engine_texture_user_mipmap(nmo_engine_t *engine, nmo_object_id_t texture, int32_t level,
                                    nmo_engine_image_t *out)
{
    eng_textures_t *textures = eng_textures_state(engine);
    if (textures == NULL || out == NULL || level < 1 ||
        level > nmo_engine_texture_user_mipmap_count(engine, texture)) {
        return false;
    }
    eng_image_t *image = NULL;
    for (size_t i = 0; i < textures->user_mipmaps.count && image == NULL; i++) {
        eng_image_t *cached = &NMO_ARRAY_DATA(eng_image_t, &textures->user_mipmaps)[i];
        if (cached->texture == texture && cached->slot == level) {
            image = cached;
        }
    }
    if (image == NULL) {
        const eng_texture_t *known = eng_texture_known(engine, texture);
        int32_t w = 0, h = 0;
        uint8_t *rgba = NULL;
        if (known != NULL && known->user_levels) {
            const eng_surface_t *source = &NMO_ARRAY_DATA(eng_surface_t, &known->levels)[level - 1];
            size_t size = (size_t)source->width * (size_t)source->height * 4u;
            rgba = source->rgba != NULL && size > 0 ? eng_storage_calloc(engine->world_allocator, 1, size) : NULL;
            if (rgba != NULL) {
                memcpy(rgba, source->rgba, size);
                w = source->width;
                h = source->height;
            }
        } else {
            rgba = eng_decode_user_level(engine, eng_texture_state(engine, texture), level, &w, &h);
        }
        if (rgba == NULL || !NMO_ARRAY_PUSH(&textures->user_mipmaps, engine->world_allocator, image)) {
            eng_storage_free(engine->world_allocator, rgba);
            return false;
        }
        image->texture = texture;
        image->slot = level;
        image->width = w;
        image->height = h;
        image->rgba = rgba;
        image->version = ++textures->image_version;
        /* RCKTexture::Restore keys the levels as it keys the image */
        const eng_texture_t *keys = eng_texture(engine, texture);
        if (keys != NULL) {
            eng_key_image(engine, keys, rgba, w, h);
        }
    }
    out->width = image->width;
    out->height = image->height;
    out->rgba = image->rgba;
    out->version = image->version;
    out->mipmapped = true;
    return true;
}
