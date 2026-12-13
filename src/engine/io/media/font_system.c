/* System fonts use the same texture storage, export and checkpoint paths as
 * authored bitmap fonts. A headless host can have no installed fonts. */
#include "../../engine_internal.h"
#include "../../objects/texture/texture.h"
#include "platform/nmo_platform.h"
#include "engine/sdk/nmo_engine_font.h"
#include "engine/sdk/nmo_engine_object.h"
#include "object/nmo_class_ids.h"

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STBTT_malloc(size, user) nmo_alloc((nmo_allocator_t *)(user), (size), 0)
#define STBTT_free(ptr, user) nmo_free((nmo_allocator_t *)(user), (ptr))
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb/stb_truetype.h"
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmissing-braces"
#endif
#include "stb/stb_easy_font.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

static void fallback_glyph(unsigned char *pixels, int side, int code)
{
    char text[] = {(char)(code >= 32 && code < 127 ? code : '?'), 0};
    float quads[64 * 16];
    int n = stb_easy_font_print(0, 0, text, NULL, quads, sizeof(quads));
    for (int i = 0; i < n; ++i) {
        const float *v = &quads[i * 16];
        int left = (int)(v[0] * side / 12), top = (int)(v[1] * side / 12);
        int right = (int)(v[8] * side / 12), bottom = (int)(v[9] * side / 12);
        for (int y = top; y < side && (y == top || y < bottom); ++y)
            for (int x = left; x < side && (x == left || x < right); ++x)
                pixels[y * side + x] = 255;
    }
}

static void draw_atlas(nmo_allocator_t *allocator, eng_surface_t *surface, const nmo_engine_system_font_t *opt)
{
    const char *face = opt->face && *opt->face ? opt->face : "Arial";
    unsigned char *data = nmo_system_font_file(face, opt->weight >= 600, opt->italic);
    if (!data) data = nmo_system_font_file("DejaVuSans", false, false);
    stbtt_fontinfo info = {.userdata = allocator};
    int side = surface->width / 16;
    int height = opt->size > 0 && opt->size < side ? opt->size : side - 1;
    float scale = 0;
    int ascent = 0;
    if (data && stbtt_InitFont(&info, data, 0)) {
        scale = stbtt_ScaleForPixelHeight(&info, (float)height);
        stbtt_GetFontVMetrics(&info, &ascent, NULL, NULL);
    }
    memset(surface->rgba, 0, (size_t)surface->width * (size_t)surface->height * 4);
    for (int c = opt->control_chars ? 0 : 32; c < (opt->full_charset ? 256 : 128); ++c) {
        unsigned char mask[64 * 64] = {0};
        if (scale > 0) {
            int x0, y0, x1, y1;
            stbtt_GetCodepointBitmapBox(&info, c, scale, scale, &x0, &y0, &x1, &y1);
            int y = (int)(ascent * scale) + y0;
            if (y < 0) y = 0;
            if (y < side && x1 > x0 && y1 > y0)
                stbtt_MakeCodepointBitmap(&info, mask + y * side, side, side - y, side,
                                           scale, scale, c);
        } else {
            fallback_glyph(mask, side, c);
        }
        if (opt->underline) memset(mask + (side - 2) * side, 255, (size_t)side / 2);
        for (int y = 0; y < side; ++y) {
            uint8_t *row = surface->rgba + 4 * (((c / 16) * side + y) * surface->width
                                               + (c % 16) * side);
            for (int x = 0; x < side; ++x) {
                row[4*x] = row[4*x+1] = row[4*x+2] = 255;
                row[4*x+3] = mask[y * side + x];
            }
        }
    }
    nmo_system_font_release(data);
}

int32_t nmo_engine_font_create_system(nmo_engine_t *engine, const char *name,
    const nmo_engine_system_font_t *options, nmo_object_id_t *texture)
{
    if (!texture) return -1;
    *texture = 0;
    if (!engine || !name || !options) return -1;
    int r = options->resolution;
    if (r != 1 && r != 2 && r != 4 && r != 8) r = 4;
    int w = 128 * r, h = options->full_charset ? w : w / 2;
    nmo_object_id_t id = nmo_engine_object_create(engine, NMO_CID_TEXTURE, name, options->dynamic);
    if (!id) return -1;
    eng_texture_t *tex = eng_texture(engine, id);
    if (tex && eng_texture_create(engine, tex, w, h, 0)) {
        eng_surface_t *image = eng_texture_surface_mut(engine, tex, 0);
        if (image) {
            draw_atlas(engine->host_allocator, image, options);
            const nmo_engine_texture_font_t desc = {
                .texture = id, .zone = {0, 0, (float)w, (float)h},
                .grid = {16.0f, options->full_charset ? 16.0f : 8.0f}, .space_percentage = 0.3f
            };
            int32_t font = nmo_engine_font_create(engine, name, &desc);
            if (nmo_engine_font_is_drawable(engine, font)) {
                *texture = id;
                return font;
            }
        }
    }
    nmo_engine_destroy_object(engine, id);
    return -1;
}
