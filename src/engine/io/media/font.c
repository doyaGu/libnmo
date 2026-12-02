/**
 * @file font.c
 * @brief Runtime fonts, styled text and post-sprite drawing queues.
 */

#include "../../engine_internal.h"
#include "media.h"
#include "../../objects/texture/texture.h"
#include "../../objects/material/material.h"
#include "../../objects/entity2d/entity2d.h"
#include "../../render/context/context.h"
#include "core/nmo_color.h"
#include "engine/sdk/nmo_engine_font.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "object/builtin/nmo_texture_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_type_guids.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* CKTextureFont property flags and text options. */
#define FONT_GRADIENT 1
#define FONT_SHADOW 2
#define FONT_DISABLEFILTER 8
#define TEXT_SCREEN 1
#define TEXT_BACKGROUND 2
#define TEXT_CLIP 4
#define TEXT_WORDWRAP 32
#define TEXT_JUSTIFIED 64
#define TEXT_SCREENCLIP 2048
#define VALIGN_TOP 4
#define VALIGN_BOTTOM 8
#define HALIGN_LEFT 1
#define HALIGN_RIGHT 2

/* CharacterTextureCoordinates in texture UVs. */
typedef struct eng_glyph {
    float ustart, vstart;
    float uwidth, uprewidth, upostwidth;
    float vwidth;
} eng_glyph_t;

/* A CKTextureFont: its characters in its texture, and how Set Font Properties draws them */
typedef struct eng_font {
    char *name;
    nmo_object_id_t texture; /* the texture it reads, 0 for a system font's own */
    bool created;            /* SpacingProperties CREATED: it draws */
    float char_number[2];
    int32_t first_character;
    nmo_rect_t zone;         /* the part of the texture the characters are in, in pixels */
    float space_percentage;
    eng_glyph_t glyphs[256];
    float leading[2], scale[2], italic;
    uint32_t start_color, end_color, shadow_color;
    float shadow_offset[2], shadow_scale[2];
    nmo_object_id_t material;
    uint32_t properties;     /* FONT_GRADIENT, FONT_SHADOW, FONT_LIGHTING, FONT_DISABLEFILTER */
} eng_font_t;

/*
 * Text a 2D Text block draws this frame: on its 2D entity after the entity
 * (a temporary post render callback), or with Multiple, as it was when the
 * block ran (the font manager's text list, drawn after the sprites).
 */
typedef struct eng_text {
    int32_t node;
    nmo_object_id_t entity;
    bool multiple;
    int32_t font, align, flags;
    char *string;
    nmo_rect_t zone;
    const nmo_engine_text_callbacks_t *callbacks;
} eng_text_t;

/* A CKSpriteText a Text Display block made: what it shows and where */
typedef struct eng_sprite_text {
    int32_t node;
    nmo_object_id_t object; /* the CKSpriteText "TextDisplay Sprite" in local 0 (its text set on it) */
    bool shown;
    float x, y, width, height;
    char *text; /* NULL until it is drawn the first time */
    char *font; /* the face name tdFontInfo holds */
    int32_t size, weight, style, align;
    uint32_t color; /* as the text shows: CK passes ARGB where GDI takes ABGR */
} eng_sprite_text_t;

typedef struct overlay_callback {
    int32_t node;
    nmo_engine_overlay_draw_fn draw;
} overlay_callback_t;

typedef struct font_manager {
    nmo_array_t /* eng_font_t */ fonts;
    nmo_array_t /* eng_text_t */ texts;
    nmo_array_t /* eng_sprite_text_t */ sprite_texts;
    nmo_array_t /* nmo_engine_screen_rectangle_t */ rects;
    nmo_array_t /* overlay_callback_t */ cursors;
    nmo_array_t /* overlay_callback_t */ bitmap_texts;
} font_manager_t;

static void font_manager_destroy(nmo_engine_t *engine, void *state);
static void font_manager_pre_process(nmo_engine_t *engine, void *state);
static void font_manager_render(nmo_engine_t *engine, void *state, eng_render_stage_t stage,
                                const eng_render_args_t *args);
static bool font_manager_coordinates(nmo_engine_t *engine, void *state, int32_t font,
                                     float out[256][6]);

static const eng_font_manager_interface_t font_manager_interface = {
    .base = {ENG_FONT_MANAGER_GUID},
    .coordinates = font_manager_coordinates,
};

/* CKFontManager */
static const eng_manager_desc_t font_manager = {
    .name = "Font Manager",
    .guid = ENG_FONT_MANAGER_GUID,
    .state_size = sizeof(font_manager_t),
    .slot = ENG_MANAGER_SLOT_FONT,
    .destroy = font_manager_destroy,
    .pre_process = font_manager_pre_process,
    .render = font_manager_render,
    .service = &font_manager_interface.base,
};

static font_manager_t *fonts_of(const nmo_engine_t *engine)
{
    return (font_manager_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_FONT);
}

int32_t nmo_engine_font_count(const nmo_engine_t *engine)
{
    const font_manager_t *fm = fonts_of(engine);
    return fm != NULL ? (int32_t)fm->fonts.count : 0;
}

const char *nmo_engine_font_name(const nmo_engine_t *engine, int32_t font)
{
    const font_manager_t *fm = fonts_of(engine);
    if (fm == NULL || font <= 0 || (size_t)font > fm->fonts.count) {
        return NULL;
    }
    return NMO_ARRAY_DATA(eng_font_t, &fm->fonts)[font - 1].name;
}

/* CKFontManager::GetFont: a font that was created */
static eng_font_t *font_get(nmo_engine_t *engine, int32_t index)
{
    font_manager_t *fm = fonts_of(engine);
    if (fm == NULL || index <= 0 || (size_t)index > fm->fonts.count) {
        return NULL;
    }
    eng_font_t *font = &NMO_ARRAY_DATA(eng_font_t, &fm->fonts)[index - 1];
    return font->created ? font : NULL;
}

/* GetFont(font)->m_FontCoordinates, for the packs that cannot reach the font manager */
static bool font_manager_coordinates(nmo_engine_t *engine, void *state, int32_t font,
                                     float out[256][6])
{
    (void)state;
    const eng_font_t *made = font_get(engine, font);
    if (made == NULL) {
        return false;
    }
    for (int i = 0; i < 256; i++) {
        const eng_glyph_t *glyph = &made->glyphs[i];
        out[i][0] = glyph->ustart;
        out[i][1] = glyph->vstart;
        out[i][2] = glyph->uwidth;
        out[i][3] = glyph->uprewidth;
        out[i][4] = glyph->upostwidth;
        out[i][5] = glyph->vwidth;
    }
    return true;
}

/* Whether a font texture's pixel is part of a character: alpha, or not the transparent color */
static bool font_pixel_set(const nmo_engine_image_t *image, int x, int y, bool alpha,
                           uint32_t transparent)
{
    if (x < 0 || y < 0 || x >= image->width || y >= image->height) {
        return false;
    }
    const uint8_t *p = &image->rgba[((size_t)y * (size_t)image->width + (size_t)x) * 4];
    if (alpha) {
        return p[3] != 0;
    }
    uint32_t rgb = ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
    return rgb != (transparent & 0xFFFFFFu);
}

/*
 * CKTextureFont::CreateFromTexture: each character's cell, narrowed to its
 * set pixels for a proportional font (an empty one is a space, the space
 * percentage of a cell wide).
 */
static void font_create_from_texture(nmo_engine_t *engine, eng_font_t *font, bool fixed)
{
    nmo_engine_image_t image;
    if (!nmo_engine_texture_image(engine, font->texture, &image) || font->char_number[0] <= 0.0f ||
        font->char_number[1] <= 0.0f || font->first_character > 255) {
        return;
    }
    if (font->first_character < 0) {
        font->first_character = 0;
    }
    float tw = (float)image.width, th = (float)image.height;
    if ((int)(font->zone.right - font->zone.left) == 0 || (int)(font->zone.bottom - font->zone.top) == 0) {
        font->zone.left = font->zone.top = 0.0f;
        font->zone.right = tw;
        font->zone.bottom = th;
    }
    int chars_x = (int)ceilf(font->char_number[0]);
    int chars_y = (int)ceilf(font->char_number[1]);
    float ustep = (font->zone.right - font->zone.left) / (tw * (float)chars_x);
    float vstep = (font->zone.bottom - font->zone.top) / (th * (float)chars_y);
    float ustart = font->zone.left / tw, vstart = font->zone.top / th;
    for (int k = 0; k < 256; k++) {
        eng_glyph_t glyph = {ustart, vstart, ustep, 0.0f, 0.0f, vstep};
        font->glyphs[k] = glyph;
    }
    /* The font texture's own transparency: its transparent color, else its alpha */
    nmo_world_row_t object_row;
    nmo_world_resolve(engine->world, font->texture, &object_row);
    const nmo_texture_state_t *state =
        nmo_world_row_get(&object_row, NMO_CID_TEXTURE);
    bool alpha = state == NULL || !state->is_transparent;
    uint32_t transparent = state != NULL && state->has_transparent_color ? state->transparent_color : 0;
    float upixel = 1.0f / tw;
    int xwidth = (int)(tw * ustep), ywidth = (int)(th * vstep);
    int c = font->first_character;
    float v = vstart;
    int ypixel = (int)font->zone.top;
    for (int i = 0; i < chars_y && c < 256; i++) {
        float u = ustart;
        int xpixel = (int)font->zone.left;
        for (int j = 0; j < chars_x && c < 256; j++, c++, u += ustep, xpixel += xwidth) {
            eng_glyph_t *glyph = &font->glyphs[c];
            glyph->ustart = u;
            glyph->vstart = v;
            if (fixed) {
                continue;
            }
            int k = 0;
            for (; k < xwidth; k++) {
                int y = 0;
                while (y < ywidth && !font_pixel_set(&image, xpixel + k, ypixel + y, alpha, transparent)) {
                    y++;
                }
                if (y < ywidth) {
                    break;
                }
            }
            if (k == xwidth) {
                glyph->uwidth *= font->space_percentage;
                continue;
            }
            glyph->ustart += (float)k * upixel;
            glyph->uwidth -= (float)k * upixel;
            for (k = 0; k < xwidth; k++) {
                int y = 0;
                while (y < ywidth &&
                       !font_pixel_set(&image, xpixel + xwidth - 1 - k, ypixel + y, alpha, transparent)) {
                    y++;
                }
                if (y < ywidth) {
                    break;
                }
            }
            glyph->uwidth -= (float)k * upixel;
            if (glyph->uwidth < 0.0f) {
                glyph->uwidth = 0.0f;
            }
        }
        v += vstep;
        ypixel += ywidth;
    }
    if (font->first_character != 0) {
        font->glyphs[0].vwidth = vstep;
    }
    font->created = true;
}

/*
 * CKFontManager::CreateTextureFont: a font of that name is replaced where it
 * is. A system font (no texture) is kept by name but does not draw.
 */
static int32_t font_create(nmo_engine_t *engine, const char *name, nmo_object_id_t texture,
                           const nmo_rect_t *zone, const float char_number[2], bool fixed,
                           int32_t first_character, float space)
{
    font_manager_t *fm = fonts_of(engine);
    if (fm == NULL || name == NULL) return -1;
    size_t length = strlen(name);
    char *copy = eng_storage_calloc(engine->world_allocator, 1, length + 1);
    if (copy == NULL) {
        return -1;
    }
    memcpy(copy, name, length + 1);
    eng_font_t *font = NULL;
    for (size_t i = 0; i < fm->fonts.count && font == NULL; i++) {
        if (strcmp(NMO_ARRAY_DATA(eng_font_t, &fm->fonts)[i].name, name) == 0) {
            font = &NMO_ARRAY_DATA(eng_font_t, &fm->fonts)[i];
            eng_storage_free(engine->world_allocator, font->name);
            memset(font, 0, sizeof(*font));
        }
    }
    if (font == NULL && !NMO_ARRAY_PUSH(&fm->fonts, engine->world_allocator, font)) {
        eng_storage_free(engine->world_allocator, copy);
        return -1;
    }
    int32_t index = (int32_t)(font - NMO_ARRAY_DATA(eng_font_t, &fm->fonts)) + 1;
    font->name = copy;
    font->texture = texture;
    font->scale[0] = font->scale[1] = 1.0f;
    font->shadow_offset[0] = font->shadow_offset[1] = 4.0f;
    font->shadow_scale[0] = font->shadow_scale[1] = 1.0f;
    font->start_color = 0xFFFFFFFFu;
    font->end_color = 0xFF000000u;
    font->shadow_color = 0x80000000u;
    if (texture != 0 && zone != NULL) {
        font->zone = *zone;
        font->char_number[0] = char_number[0];
        font->char_number[1] = char_number[1];
        font->first_character = first_character;
        font->space_percentage = space < 0.0f ? 0.0f : space;
        font_create_from_texture(engine, font, fixed);
    }
    return index;
}

/* CKFontManager::DeleteFont: the fonts after it move down one. */
void nmo_engine_font_delete(nmo_engine_t *engine, int32_t index)
{
    font_manager_t *fm = fonts_of(engine);
    if (index <= 0 || (size_t)index > fm->fonts.count) {
        return;
    }
    eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_font_t, &fm->fonts)[index - 1].name);
    memmove(&NMO_ARRAY_DATA(eng_font_t, &fm->fonts)[index - 1], &NMO_ARRAY_DATA(eng_font_t, &fm->fonts)[index],
            (fm->fonts.count - (size_t)index) * sizeof(eng_font_t));
    fm->fonts.count--;
}

int32_t nmo_engine_font_create(nmo_engine_t *engine, const char *name,
    const nmo_engine_texture_font_t *desc)
{
    return desc == NULL
        ? font_create(engine, name, 0, NULL, NULL, false, 0, 0.0f)
        : font_create(engine, name, desc->texture, &desc->zone, desc->grid, desc->fixed,
                      desc->first_character, desc->space_percentage);
}

bool nmo_engine_font_is_drawable(nmo_engine_t *engine, int32_t font)
{
    return font_get(engine, font) != NULL;
}

void nmo_engine_font_set_glyph_coordinates(nmo_engine_t *engine, int32_t font,
    nmo_object_id_t coordinates)
{
    nmo_engine_font_set_glyph_coordinate_rows(engine, font, coordinates, 256);
}

void nmo_engine_font_set_glyph_coordinate_rows(nmo_engine_t *engine, int32_t font,
    nmo_object_id_t coordinates, int32_t max_rows)
{
    eng_font_t *created = font_get(engine, font);
    if (created == NULL) return;
    int32_t rows = coordinates != 0 ? nmo_engine_array_row_count(engine, coordinates) : 0;
    if (coordinates == 0 || nmo_engine_array_column_count(engine, coordinates) < 6 || rows <= 0) {
        return;
    }
    for (int32_t r = 0; r < rows && r < max_rows && r < 256; r++) {
        float *fields[6] = {&created->glyphs[r].ustart, &created->glyphs[r].vstart,
                            &created->glyphs[r].uwidth, &created->glyphs[r].uprewidth,
                            &created->glyphs[r].upostwidth, &created->glyphs[r].vwidth};
        for (int32_t c = 0; c < 6; c++) {
            nmo_engine_cell_t cell;
            /* GetElementValue copies the cell's four bytes */
            if (nmo_engine_array_get_cell(engine, coordinates, r, c, &cell) == NMO_OK &&
                cell.type != 3 && cell.type != 5) {
                memcpy(fields[c], &cell.value, sizeof(float));
            }
        }
    }
}

bool nmo_engine_font_get_properties(const nmo_engine_t *engine, int32_t index,
    nmo_engine_font_properties_t *out)
{
    const eng_font_t *font = font_get((nmo_engine_t *)engine, index);
    if (font == NULL) return false;
    if (out != NULL) {
        *out = (nmo_engine_font_properties_t){
            .leading = {font->leading[0], font->leading[1]},
            .scale = {font->scale[0], font->scale[1]},
            .italic = font->italic,
            .start_color = font->start_color,
            .end_color = font->end_color,
            .shadow_color = font->shadow_color,
            .shadow_offset = {font->shadow_offset[0], font->shadow_offset[1]},
            .shadow_scale = {font->shadow_scale[0], font->shadow_scale[1]},
            .material = font->material,
            .properties = font->properties,
        };
    }
    return true;
}

bool nmo_engine_font_set_properties(nmo_engine_t *engine, int32_t index,
    const nmo_engine_font_properties_t *props)
{
    eng_font_t *font = props != NULL ? font_get(engine, index) : NULL;
    if (font == NULL) return false;
    memcpy(font->leading, props->leading, sizeof(font->leading));
    memcpy(font->scale, props->scale, sizeof(font->scale));
    font->italic = props->italic;
    font->start_color = props->start_color;
    font->end_color = props->end_color;
    font->shadow_color = props->shadow_color;
    memcpy(font->shadow_offset, props->shadow_offset, sizeof(font->shadow_offset));
    memcpy(font->shadow_scale, props->shadow_scale, sizeof(font->shadow_scale));
    font->material = props->material;
    font->properties = props->properties;
    return true;
}

/* ============================================================================
 * Text
 * ============================================================================ */

/* A line of text (LineData): a negative length starts a paragraph */
typedef struct text_line {
    const char *string;
    int len;
    int spaces;
    float width;
} text_line_t;

/* What a font draws a string with (CKTextureFont's per-draw members) */
typedef struct text_draw {
    nmo_engine_t *engine;
    eng_font_t *font;
    float screen[2];   /* m_ScreenExtents */
    float space_size;  /* m_SpaceSize */
    float hleading;    /* m_HLeading */
    float line_width;  /* m_LineWidth */
    nmo_rect_t clip;   /* m_ClippingRect */
    int32_t options;
} text_draw_t;

/* CKTextureFont::BuildStringGeometry (2D): a quad a character */
static void text_draw_string(text_draw_t *t, const char *string, int len, float x, float y,
                             const nmo_rect_t *zone, float scale_x, float scale_y,
                             uint32_t top, uint32_t bottom, bool gradient)
{
    const eng_font_t *font = t->font;
    nmo_rect_t clip = *zone;
    if (t->options & TEXT_SCREENCLIP) {
        clip.left = fmaxf(clip.left, t->clip.left);
        clip.top = fmaxf(clip.top, t->clip.top);
        clip.right = fminf(clip.right, t->clip.right);
        clip.bottom = fminf(clip.bottom, t->clip.bottom);
        if (clip.left >= clip.right || clip.top >= clip.bottom) {
            return;
        }
    }
    bool do_clip = (t->options & TEXT_CLIP) != 0;
    float width = scale_x * t->screen[0];
    float height = scale_y * t->screen[1];
    float inv_width = do_clip ? 1.0f / width : 0.0f;
    nmo_engine_image_t image;
    if (!nmo_engine_texture_image(t->engine, font->texture, &image)) {
        return;
    }
    float texel_w = 0.25f / (float)image.width, texel_h = 0.25f / (float)image.height;
    x = floorf(x + 0.5f);
    y = floorf(y + 0.5f);
    float hlead = (t->options & TEXT_JUSTIFIED) ? t->hleading : floorf(t->hleading + 0.5f);
    float line_height = font->glyphs[0].vwidth * height;
    float start_y = y, end_y = y + line_height, cut_up = 0.0f, cut_down = 1.0f;
    if (do_clip) {
        if (y > clip.bottom || end_y < clip.top || x > clip.right || x + t->line_width < clip.left) {
            return;
        }
        if (start_y < clip.top) {
            cut_up = (clip.top - start_y) / line_height;
            start_y = clip.top;
        }
        if (end_y > clip.bottom) {
            cut_down = 1.0f - (end_y - clip.bottom) / line_height;
            end_y = clip.bottom;
        }
    }
    if (gradient && (cut_up != 0.0f || cut_down != 1.0f)) {
        uint32_t s = top, e = bottom, out_top = 0, out_bottom = 0;
        for (int shift = 0; shift < 32; shift += 8) {
            float sc = (float)((s >> shift) & 0xFF), ec = (float)((e >> shift) & 0xFF);
            float d = ec - sc;
            out_top |= (uint32_t)(sc + d * cut_up + 0.5f) << shift;
            out_bottom |= (uint32_t)(ec - d * (1.0f - cut_down) + 0.5f) << shift;
        }
        top = out_top;
        bottom = out_bottom;
    }
    while (len-- > 0) {
        unsigned char ch = (unsigned char)*string++;
        if (ch == ' ') {
            x += t->space_size;
            continue;
        }
        if (ch == '\b') {
            continue; /* the caret */
        }
        const eng_glyph_t *glyph = &font->glyphs[ch];
        if (glyph->vwidth == 0.0f) {
            continue;
        }
        float start_x = x + glyph->uprewidth * width;
        float end_x = start_x + width * glyph->uwidth;
        float start_u = glyph->ustart, end_u = glyph->ustart + glyph->uwidth;
        if (do_clip) {
            if (start_x > clip.right) {
                break;
            }
            if (end_x < clip.left) {
                x = end_x + hlead + glyph->upostwidth * width;
                continue;
            }
            if (x < clip.left) {
                start_u += (clip.left - start_x) * inv_width;
                start_x = clip.left;
            }
            if (end_x > clip.right) {
                end_u -= (end_x - clip.right) * inv_width;
                end_x = clip.right;
            }
        }
        x = end_x + glyph->upostwidth * width + hlead;
        nmo_engine_draw_t *draw = eng_render_push(t->engine);
        if (draw == NULL) {
            return;
        }
        draw->kind = NMO_ENGINE_DRAW_QUAD;
        draw->rect[0] = floorf(start_x + 0.5f) - 0.25f;
        draw->rect[1] = start_y;
        draw->rect[2] = floorf(end_x + 0.5f) - 0.25f;
        draw->rect[3] = end_y;
        draw->skew = floorf(start_x + font->italic + 0.5f) - floorf(start_x + 0.5f);
        draw->uv[0] = start_u + texel_w;
        draw->uv[1] = glyph->vstart + cut_up * glyph->vwidth + texel_h;
        draw->uv[2] = end_u;
        draw->uv[3] = glyph->vstart + cut_down * glyph->vwidth;
        draw->texture = font->texture;
        draw->color = top;
        draw->color2 = gradient ? bottom : top;
        draw->nearest = (font->properties & FONT_DISABLEFILTER) != 0;
    }
}

/* DrawStringShadowed: the shadow (one color, its own scale) first, when it shows */
static void text_draw_line(text_draw_t *t, const char *string, int len, float x, float y,
                           const nmo_rect_t *zone)
{
    const eng_font_t *font = t->font;
    bool gradient = (font->properties & FONT_GRADIENT) != 0;
    if ((font->properties & FONT_SHADOW) && (font->shadow_color >> 24) != 0) {
        text_draw_string(t, string, len, x + font->shadow_offset[0], y + font->shadow_offset[1],
                         zone, font->shadow_scale[0], font->shadow_scale[1], font->shadow_color,
                         font->shadow_color, false);
    }
    text_draw_string(t, string, len, x, y, zone, font->scale[0], font->scale[1],
                     font->start_color, font->end_color, gradient);
}

/*
 * CKTextureFont::DrawCKText: the string cut into lines (at line feeds, and
 * where words no longer fit with WordWrap or Justified), aligned in the zone
 * less its margins, each line drawn.
 */
static void text_draw(nmo_engine_t *engine, eng_font_t *font, const char *string, int32_t align,
                      nmo_rect_t zone, int32_t options, const float margins[4],
                      const float offset[2], const float indent[2], nmo_object_id_t material,
                      bool version2, const nmo_rect_t *clip, float frame_width, float frame_height,
                      nmo_rect_t *out_extents, int32_t *out_lines)
{
    text_draw_t t = {engine, font, {0.0f, 0.0f}, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f, 0.0f}, options};
    if (clip != NULL) {
        t.clip = *clip;
    }
    const eng_glyph_t *glyphs = font->glyphs;
    zone.left += margins[0];
    zone.top += margins[1];
    zone.right -= margins[2];
    zone.bottom -= margins[3];
    nmo_engine_image_t image;
    if (options & TEXT_SCREEN) {
        t.screen[0] = frame_width;
        t.screen[1] = frame_height;
    } else if (nmo_engine_texture_image(engine, font->texture, &image)) {
        t.screen[0] = (float)image.width;
        t.screen[1] = (float)image.height;
    }
    bool wrap = (options & (TEXT_JUSTIFIED | TEXT_WORDWRAP)) != 0;
    float zone_width = zone.right - zone.left;
    if (wrap && zone_width < (font->zone.right - font->zone.left) /
                                 (font->scale[0] * t.screen[0] * font->char_number[0])) {
        return;
    }
    float width = font->scale[0] * t.screen[0];
    float height = font->scale[1] * t.screen[1];
    float space_advance = glyphs[' '].uprewidth + glyphs[' '].uwidth + glyphs[' '].upostwidth;
    float hlead = version2 ? 0.1f * width * space_advance * font->leading[0] : font->leading[0];
    float space_size = width * space_advance + hlead;
    float indent_x = indent[0] * glyphs[0].uwidth * width;
    float indent_y = indent[1] * glyphs[0].vwidth * height;
    float vertical = glyphs[0].vwidth * height + font->leading[1];

    nmo_array_t /* text_line_t */ lines = {0};
    const char *last_word = "\n";
    int last_len = 0;
    float last_width = 0.0f, text_width = 0.0f, text_height = 0.0f;
    bool last_was_space = true, paragraph = true;
    while (*string) {
        text_line_t line = {string, 0, 0, paragraph ? indent_x : 0.0f};
        while (*string && *string != '\n') {
            if (*string == ' ') {
                last_was_space = true;
                last_len = line.len;
                last_word = string + 1;
                last_width = line.width;
                line.spaces++;
                line.width += space_size;
            } else {
                if (last_was_space) {
                    last_was_space = false;
                    last_len = line.len - 1;
                    last_word = string;
                    last_width = line.width - space_size;
                }
                const eng_glyph_t *g = &glyphs[(unsigned char)*string];
                line.width += (g->uprewidth + g->uwidth + g->upostwidth) * width + hlead;
            }
            if (wrap && line.width > zone_width) {
                if (last_len > 0) {
                    line.len = last_len;
                    line.width = last_width;
                    line.spaces--;
                    string = last_word;
                } else if (*string != ' ') {
                    const eng_glyph_t *g = &glyphs[(unsigned char)*string];
                    line.width -= (g->uprewidth + g->uwidth + g->upostwidth) * width + hlead;
                    if (last_word == string) {
                        string++;
                    }
                    last_word = string;
                }
                last_was_space = true;
                break;
            }
            line.len++;
            string++;
        }
        if (paragraph) {
            line.len = -line.len;
            paragraph = false;
        }
        if (*string == '\n') {
            paragraph = true;
            if (*last_word == '\n') {
                string++;
            }
        }
        if (line.width > text_width) {
            text_width = line.width;
        }
        if (line.len < 0 && lines.count != 0) {
            text_height += indent_y;
        }
        text_height += vertical;
        text_line_t *slot = NULL;
        if (!NMO_ARRAY_PUSH(&lines, engine->host_allocator, slot)) {
            break;
        }
        *slot = line;
        if (*string && string != last_word && *last_word != '\n') {
            string++;
        }
    }
    float x, y;
    if (align & VALIGN_TOP) {
        y = zone.top;
    } else if (align & VALIGN_BOTTOM) {
        y = zone.bottom - text_height;
    } else {
        y = (zone.bottom + zone.top) * 0.5f - text_height * 0.5f;
    }
    if (align & HALIGN_LEFT) {
        x = zone.left;
    } else if (align & HALIGN_RIGHT) {
        x = zone.right - text_width;
    } else {
        x = (zone.right + zone.left) * 0.5f - text_width * 0.5f;
    }
    nmo_rect_t extents = {x, y, x + text_width, y + text_height};
    if (out_extents != NULL) {
        *out_extents = extents;
    }
    if (out_lines != NULL) {
        *out_lines = (int32_t)lines.count;
    }
    if (align & (VALIGN_TOP | VALIGN_BOTTOM)) {
        y += offset[1];
    }
    if ((options & TEXT_BACKGROUND) && material != 0) {
        nmo_engine_draw_t *draw = eng_render_push(engine);
        const nmo_material_state_t *m = eng_material(engine, material);
        if (draw != NULL && m != NULL) {
            draw->kind = NMO_ENGINE_DRAW_QUAD;
            draw->rect[0] = (options & TEXT_JUSTIFIED) ? zone.left : extents.left;
            draw->rect[1] = extents.top;
            draw->rect[2] = (options & TEXT_JUSTIFIED) ? zone.right : extents.right;
            draw->rect[3] = extents.bottom;
            draw->uv[2] = draw->uv[3] = 1.0f;
            draw->material = material;
            draw->texture = eng_material_texture(engine, material);
            draw->color = draw->color2 = nmo_color_to_argb32(&m->diffuse);
        }
    }
    const text_line_t *line_items = NMO_ARRAY_DATA(text_line_t, &lines);
    for (size_t i = 0; i < lines.count; i++) {
        const text_line_t *line = &line_items[i];
        int len = line->len < 0 ? -line->len : line->len;
        t.space_size = space_size;
        t.hleading = hlead;
        t.line_width = line->width;
        if (options & TEXT_JUSTIFIED) {
            if (line->spaces != 0) {
                t.space_size = space_size - (line->width - zone_width) / (float)line->spaces;
            } else if (len > 1) {
                t.hleading = hlead + (zone_width - line->width) / (float)(len - 1);
            }
            x = zone.left;
        } else if (align & HALIGN_LEFT) {
            x = zone.left + offset[0];
        } else if (align & HALIGN_RIGHT) {
            x = offset[0] + zone.right - line->width;
        } else {
            x = (zone.right + zone.left) * 0.5f - line->width * 0.5f;
        }
        if (line->len < 0) {
            if (align & HALIGN_LEFT) {
                x += indent_x;
            }
            if (i != 0) {
                y += indent_y;
            }
        }
        text_draw_line(&t, line->string, len, x, y, &zone);
        y += vertical;
    }
    nmo_array_dispose(&lines);
}

/*
 * Text2DRenderCallback: 2D Text's text on its 2D entity, with the block's
 * parameters as they are when the entity draws, clipped like the entity.
 */
static void text_draw_block(nmo_engine_t *engine, const eng_text_t *text, float width,
                            float height)
{
    if (text->callbacks == NULL) {
        return;
    }
    nmo_engine_block_t handle = {engine, text->node};
    if (eng_2d(engine, text->entity) == NULL) {
        return;
    }
    int32_t font_index = text->multiple ? text->font : text->callbacks->read_font(&handle);
    eng_font_t *font = font_get(engine, font_index);
    const char *string = text->multiple ? text->string : text->callbacks->read_string(&handle);
    if (font == NULL || string == NULL) {
        return;
    }
    int32_t align = text->multiple ? text->align : text->callbacks->read_alignment(&handle);
    float margins[4] = {2.0f, 2.0f, 2.0f, 2.0f};
    float offset[2] = {0.0f, 0.0f}, indent[2] = {0.0f, 0.0f};
    int32_t flags = 0;
    text->callbacks->read_layout(&handle, margins, offset, indent, &flags);
    /* the block's inputs may have moved the entity: read it now */
    const nmo_2dentity_state_t *entity = eng_2d(engine, text->entity);
    if (entity == NULL) {
        return;
    }
    nmo_object_id_t parent = eng_2d_parent(engine, text->entity);
    nmo_rect_t zone = text->multiple ? text->zone : entity->rect;
    nmo_rect_t clip = {0.0f, 0.0f, width, height};
    bool clipped = false;
    if (entity->flags & CK_2DENTITY_CLIPTOCAMERAVIEW) {
        flags |= TEXT_SCREENCLIP;
        clipped = true;
    }
    if ((entity->flags & CK_2DENTITY_CLIPTOPARENT) && parent != 0) {
        {
            nmo_rect_t rect = eng_2d_extents(engine, parent);
            if (clipped) {
                rect.left = fmaxf(rect.left, clip.left);
                rect.top = fmaxf(rect.top, clip.top);
                rect.right = fminf(rect.right, clip.right);
                rect.bottom = fminf(rect.bottom, clip.bottom);
            }
            clip = rect;
            flags |= TEXT_SCREENCLIP;
        }
    }
    nmo_rect_t extents;
    int32_t lines = 0;
    nmo_object_id_t material = text->callbacks->read_material(&handle);
    bool modern_alignment = text->callbacks->modern_alignment(&handle);
    text_draw(engine, font, string, align, zone, flags, margins, offset, indent,
              material, modern_alignment, &clip, width, height, &extents, &lines);
    if (!text->multiple && text->callbacks->write_metrics != NULL) {
        text->callbacks->write_metrics(&handle, &extents, lines);
    }
}

static void draw_texts(nmo_engine_t *engine, nmo_object_id_t entity, float width, float height)
{
    font_manager_t *fm = fonts_of(engine);
    for (size_t i = 0; i < fm->texts.count; i++) {
        eng_text_t text = NMO_ARRAY_DATA(eng_text_t, &fm->texts)[i];
        if (entity != 0 ? !text.multiple && text.entity == entity : text.multiple) {
            text_draw_block(engine, &text, width, height);
        }
    }
}

/* 2D Text's text this frame: a callback on its entity, or with Multiple, as it is now */
void nmo_engine_block_queue_text(nmo_engine_block_t *b, nmo_object_id_t target,
    const nmo_engine_text_callbacks_t *callbacks, bool multiple)
{
    if (b == NULL || callbacks == NULL ||
        callbacks->read_font == NULL || callbacks->read_string == NULL ||
        callbacks->read_alignment == NULL || callbacks->read_layout == NULL ||
        callbacks->read_material == NULL || callbacks->modern_alignment == NULL) {
        return;
    }
    nmo_engine_t *engine = b->engine;
    font_manager_t *fm = fonts_of(engine);
    if (fm == NULL) return;
    if (eng_2d(engine, target) == NULL) {
        return;
    }
    if (multiple && !nmo_engine_object_is_visible(engine, target)) {
        return;
    }
    const char *string = multiple ? callbacks->read_string(b) : NULL;
    if (multiple && string == NULL) {
        return;
    }
    eng_text_t *text = NULL;
    for (size_t i = 0; !multiple && i < fm->texts.count; i++) {
        if (NMO_ARRAY_DATA(eng_text_t, &fm->texts)[i].node == b->node && !NMO_ARRAY_DATA(eng_text_t, &fm->texts)[i].multiple) {
            return; /* AddPostRenderCallBack once */
        }
    }
    if (!NMO_ARRAY_PUSH(&fm->texts, engine->world_allocator, text)) {
        return;
    }
    text->node = b->node;
    text->entity = target;
    text->multiple = multiple;
    text->callbacks = callbacks;
    if (multiple) {
        size_t length = strlen(string);
        text->string = eng_storage_calloc(engine->world_allocator, 1, length + 1);
        if (text->string != NULL) {
            memcpy(text->string, string, length + 1);
        }
        text->font = callbacks->read_font(b);
        text->align = callbacks->read_alignment(b);
        const nmo_2dentity_state_t *entity = eng_2d(engine, target);
        text->zone = entity != NULL ? entity->rect : (nmo_rect_t){0};
    }
}

static eng_sprite_text_t *sprite_for_block(nmo_engine_block_t *block)
{
    font_manager_t *fm = block != NULL ? fonts_of(block->engine) : NULL;
    if (fm == NULL) return NULL;
    for (size_t i = 0; i < fm->sprite_texts.count; ++i) {
        if (NMO_ARRAY_DATA(eng_sprite_text_t, &fm->sprite_texts)[i].node == block->node) return &NMO_ARRAY_DATA(eng_sprite_text_t, &fm->sprite_texts)[i];
    }
    return NULL;
}

bool nmo_engine_block_sprite_text(nmo_engine_block_t *block, nmo_object_id_t *object,
    const char **text)
{
    const eng_sprite_text_t *sprite = sprite_for_block(block);
    if (sprite == NULL) return false;
    if (object != NULL) *object = sprite->object;
    if (text != NULL) *text = sprite->text;
    return true;
}

bool nmo_engine_block_prepare_sprite_text(nmo_engine_block_t *block,
    const nmo_engine_sprite_text_style_t *style)
{
    font_manager_t *fm = block != NULL ? fonts_of(block->engine) : NULL;
    if (fm == NULL || style == NULL || style->font == NULL) return false;
    if (sprite_for_block(block) != NULL) return true;
    eng_sprite_text_t *sprite = NULL;
    if (!NMO_ARRAY_PUSH(&fm->sprite_texts, block->engine->world_allocator, sprite)) return false;
    *sprite = (eng_sprite_text_t){
        .node = block->node, .width = style->width, .height = style->height,
        .weight = style->weight, .style = style->flags,
        .font = eng_storage_strdup(block->engine->world_allocator, style->font),
    };
    return true;
}

nmo_object_id_t nmo_engine_block_create_sprite_text(nmo_engine_block_t *block, const char *name)
{
    eng_sprite_text_t *sprite = sprite_for_block(block);
    if (sprite == NULL || name == NULL) return 0;
    if (sprite->object != 0) return sprite->object;
    nmo_object_id_t id = eng_create_object(block->engine, NMO_CID_SPRITETEXT, name);
    sprite = sprite_for_block(block);
    if (sprite == NULL || id == 0) return 0;
    sprite->object = id;
    return id;
}

void nmo_engine_block_show_sprite_text(nmo_engine_block_t *block, bool shown)
{
    eng_sprite_text_t *sprite = sprite_for_block(block);
    if (sprite != NULL) sprite->shown = shown;
}

void nmo_engine_block_position_sprite_text(nmo_engine_block_t *block, float x, float y)
{
    eng_sprite_text_t *sprite = sprite_for_block(block);
    if (sprite != NULL) {
        sprite->x = x;
        sprite->y = y;
    }
}

bool nmo_engine_block_set_sprite_text(nmo_engine_block_t *block, const char *text,
    uint32_t color, int32_t align, int32_t size)
{
    eng_sprite_text_t *sprite = sprite_for_block(block);
    if (sprite == NULL || text == NULL) return false;
    sprite->color = color;
    sprite->align = align;
    sprite->size = size;
    nmo_engine_t *engine = block->engine;
    char *copy = eng_storage_strdup(engine->world_allocator, text);
    if (copy == NULL) return false;
    eng_storage_free(engine->world_allocator, sprite->text);
    sprite->text = copy;
    eng_sprite_text_set(engine, sprite->object, copy);
    return true;
}

static void draw_sprite_texts(nmo_engine_t *engine)
{
    font_manager_t *fm = fonts_of(engine);
    for (size_t i = 0; i < fm->sprite_texts.count; i++) {
        const eng_sprite_text_t *sprite = &NMO_ARRAY_DATA(eng_sprite_text_t, &fm->sprite_texts)[i];
        nmo_engine_draw_t *draw = NULL;
        if (!sprite->shown || sprite->text == NULL || sprite->text[0] == '\0' ||
            !((draw = eng_render_add_draw(engine)) != NULL)) {
            continue;
        }
        memset(draw, 0, sizeof(*draw));
        draw->kind = NMO_ENGINE_DRAW_SPRITE_TEXT;
        draw->rect[0] = sprite->x;
        draw->rect[1] = sprite->y;
        draw->rect[2] = sprite->x + sprite->width;
        draw->rect[3] = sprite->y + sprite->height;
        draw->color = draw->color2 = sprite->color;
        draw->text = sprite->text;
        draw->font_name = sprite->font;
        draw->font_size = sprite->size;
        draw->font_weight = sprite->weight;
        draw->italic = (sprite->style & 0x1) != 0; /* FONT_ITALIC */
        draw->text_align = (uint32_t)sprite->align;
    }
}

/* The frame of a rect a border `size` wide inside it, as four quads that do not overlap */
static void push_border(nmo_engine_t *engine, const nmo_rect_t *r, float size, uint32_t color,
                        nmo_object_id_t material)
{
    const nmo_rect_t bands[4] = {
        {r->left, r->top, r->right, r->top + size},
        {r->right - size, r->top + size, r->right, r->bottom - size},
        {r->left, r->bottom - size, r->right, r->bottom},
        {r->left, r->top + size, r->left + size, r->bottom - size},
    };
    const nmo_rect_t no_uv = {0.0f, 0.0f, 0.0f, 0.0f};
    for (int i = 0; i < 4; i++) {
        nmo_engine_render_screen_quad(engine, &bands[i], &no_uv, 0, material, color, false);
    }
}

/* CKFontManager::DrawTextCallback2D: the rectangles queued this frame, then none */
static void draw_rectangles(nmo_engine_t *engine, font_manager_t *fm, bool keep)
{
    for (size_t i = 0; i < fm->rects.count; i++) {
        const nmo_engine_screen_rectangle_t *r = &NMO_ARRAY_DATA(nmo_engine_screen_rectangle_t, &fm->rects)[i];
        if (r->border_size == 0.0f) {
            nmo_engine_render_screen_quad(engine, &r->screen, &r->uvs, 0, r->material, r->in_color, false);
        } else if (r->border_size < 0.0f) {
            push_border(engine, &r->screen, -r->border_size, r->border_color, r->material);
        } else {
            const nmo_rect_t inside = {r->screen.left + r->border_size, r->screen.top + r->border_size,
                                       r->screen.right - r->border_size, r->screen.bottom - r->border_size};
            nmo_engine_render_screen_quad(engine, &inside, &r->uvs, 0, r->material, r->in_color, false);
            push_border(engine, &r->screen, r->border_size, r->border_color, r->material);
        }
    }
    if (!keep) {
        fm->rects.count = 0;
    }
}

bool nmo_engine_queue_screen_rectangle(nmo_engine_t *engine,
    const nmo_engine_screen_rectangle_t *rectangle)
{
    font_manager_t *fm = fonts_of(engine);
    if (fm == NULL || rectangle == NULL) return false;
    nmo_engine_screen_rectangle_t *entry = NULL;
    if (!NMO_ARRAY_PUSH(&fm->rects, engine->world_allocator, entry)) return false;
    *entry = *rectangle;
    return true;
}

bool nmo_engine_block_set_overlay(nmo_engine_block_t *block, nmo_engine_overlay_lane_t lane,
    nmo_engine_overlay_draw_fn draw)
{
    font_manager_t *fm = block != NULL ? fonts_of(block->engine) : NULL;
    if (fm == NULL || (lane != NMO_ENGINE_OVERLAY_TEXT && lane != NMO_ENGINE_OVERLAY_CURSOR)) {
        return false;
    }
    nmo_array_t *callbacks =
        lane == NMO_ENGINE_OVERLAY_TEXT ? &fm->bitmap_texts : &fm->cursors;
    overlay_callback_t *items = NMO_ARRAY_DATA(overlay_callback_t, callbacks);
    for (size_t i = 0; i < callbacks->count; ++i) {
        if (items[i].node != block->node) continue;
        if (draw != NULL) {
            items[i].draw = draw;
        } else {
            --callbacks->count;
            memmove(&items[i], &items[i + 1], (callbacks->count - i) * sizeof(*items));
        }
        return true;
    }
    if (draw == NULL) return true;
    overlay_callback_t *entry = NULL;
    if (!NMO_ARRAY_PUSH(callbacks, block->engine->world_allocator, entry)) return false;
    *entry = (overlay_callback_t){block->node, draw};
    return true;
}

static void draw_overlays(nmo_engine_t *engine, const nmo_array_t *callbacks,
                          float width, float height)
{
    const overlay_callback_t *items = NMO_ARRAY_DATA(overlay_callback_t, callbacks);
    for (size_t i = 0; i < callbacks->count; ++i) {
        const overlay_callback_t item = items[i];
        nmo_engine_block_t block = {engine, item.node};
        item.draw(&block, width, height);
    }
}

/* The texts drawn last frame are dropped (the temporary callbacks) */
static void font_manager_pre_process(nmo_engine_t *engine, void *state)
{
    font_manager_t *fm = (font_manager_t *)state;
    for (size_t i = 0; i < fm->texts.count; i++) {
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_text_t, &fm->texts)[i].string);
    }
    fm->texts.count = 0;
}

static void font_manager_destroy(nmo_engine_t *engine, void *state)
{
    font_manager_t *fm = (font_manager_t *)state;
    font_manager_pre_process(engine, fm);
    nmo_array_dispose(&fm->texts);
    for (size_t i = 0; i < fm->fonts.count; i++) {
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_font_t, &fm->fonts)[i].name);
    }
    nmo_array_dispose(&fm->fonts);
    for (size_t i = 0; i < fm->sprite_texts.count; i++) {
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_sprite_text_t, &fm->sprite_texts)[i].text);
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_sprite_text_t, &fm->sprite_texts)[i].font);
    }
    nmo_array_dispose(&fm->sprite_texts);
    nmo_array_dispose(&fm->rects);
    nmo_array_dispose(&fm->cursors);
    nmo_array_dispose(&fm->bitmap_texts);
}

/* The font manager's texts after each 2D entity and after the sprites; Text Display's sprite texts */
static void font_manager_render(nmo_engine_t *engine, void *state, eng_render_stage_t stage,
                                const eng_render_args_t *args)
{
    font_manager_t *fm = (font_manager_t *)state;
    if (stage == ENG_RENDER_ENTITY_2D) {
        draw_texts(engine, args->entity, args->width, args->height);
    } else if (stage == ENG_RENDER_OVERLAY) {
        draw_sprite_texts(engine);
        draw_texts(engine, 0, args->width, args->height);
    } else if (stage == ENG_RENDER_POST) {
        /* OnPostSpriteRender, then the render context's post sprite callbacks */
        draw_rectangles(engine, fm, args->pass);
        draw_overlays(engine, &fm->bitmap_texts, args->width, args->height);
        draw_overlays(engine, &fm->cursors, args->width, args->height);
        if (!args->pass) {
            fm->cursors.count = 0;
        }
    }
}

nmo_status_t nmo_engine_font_manager_register(nmo_engine_t *engine)
{
    return eng_add_manager(engine, &font_manager, NULL);
}

bool nmo_engine_font_glyph_coordinates(nmo_engine_t *engine, int32_t font, float out_glyphs[256][6])
{
    return engine != NULL && out_glyphs != NULL && eng_font_coordinates(engine, font, out_glyphs);
}
