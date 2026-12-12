/** @file nmo_engine_font.h Runtime fonts and text drawing. */

#ifndef NMO_ENGINE_FONT_H
#define NMO_ENGINE_FONT_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_FONT_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_FONT_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Install the font manager before the engine starts. */
NMO_API nmo_status_t nmo_engine_font_manager_register(nmo_engine_t *engine);
/** Count the manager's fonts, numbered from 1. */
NMO_API int32_t nmo_engine_font_count(const nmo_engine_t *engine);
/** Return the font's name, or NULL if the font number is absent. */
NMO_API const char *nmo_engine_font_name(const nmo_engine_t *engine, int32_t font);

typedef struct nmo_engine_texture_font {
    nmo_object_id_t texture;
    nmo_rect_t zone;
    float grid[2];
    bool fixed;
    int32_t first_character;
    float space_percentage;
} nmo_engine_texture_font_t;

/** Options for a system font rasterized into a CKTexture atlas. */
typedef struct nmo_engine_system_font {
    const char *face;
    int32_t weight, resolution, size;
    bool italic, underline, full_charset, control_chars, dynamic;
} nmo_engine_system_font_t;

/** Return a drawable font and its texture, or -1 and no texture on failure. */
NMO_API int32_t nmo_engine_font_create_system(nmo_engine_t *engine, const char *name,
    const nmo_engine_system_font_t *options, nmo_object_id_t *texture);

/** Create or replace a font by name. A null texture description reserves a system font. */
NMO_API int32_t nmo_engine_font_create(nmo_engine_t *engine, const char *name,
    const nmo_engine_texture_font_t *description);
/** Delete a font and shift down the numbers of subsequent fonts. */
NMO_API void nmo_engine_font_delete(nmo_engine_t *engine, int32_t font);
NMO_API bool nmo_engine_font_is_drawable(nmo_engine_t *engine, int32_t font);
/** Replace glyph coordinates from the first six columns of an array. */
NMO_API void nmo_engine_font_set_glyph_coordinates(nmo_engine_t *engine, int32_t font,
    nmo_object_id_t array);
/** Replace at most max_rows glyphs, leaving missing cells and subsequent glyphs untouched. */
NMO_API void nmo_engine_font_set_glyph_coordinate_rows(nmo_engine_t *engine, int32_t font,
    nmo_object_id_t array, int32_t max_rows);
/** Copy the 256 glyphs' [ustart, vstart, uwidth, uprewidth, upostwidth, vwidth] rows. */
NMO_API bool nmo_engine_font_glyph_coordinates(nmo_engine_t *engine, int32_t font,
    float out_glyphs[256][6]);

typedef struct nmo_engine_font_properties {
    float leading[2];
    float scale[2];
    float italic;
    uint32_t start_color, end_color, shadow_color;
    float shadow_offset[2];
    float shadow_scale[2];
    nmo_object_id_t material;
    uint32_t properties;
} nmo_engine_font_properties_t;

/** Read a font's editable properties. Return false if `font` has not been created. */
NMO_API bool nmo_engine_font_get_properties(const nmo_engine_t *engine, int32_t font,
    nmo_engine_font_properties_t *out);
/** Update a font's editable properties. Return false if `font` has not been created. */
NMO_API bool nmo_engine_font_set_properties(nmo_engine_t *engine, int32_t font,
    const nmo_engine_font_properties_t *props);

/**
 * Block parameter callbacks for queued 2D text rendering.
 * The table pointer must remain valid for the engine and checkpoint lifetime
 * (typically a static const table).
 */
typedef struct nmo_engine_text_callbacks {
    int32_t (*read_font)(nmo_engine_block_t *block);
    const char *(*read_string)(nmo_engine_block_t *block);
    int32_t (*read_alignment)(nmo_engine_block_t *block);
    void (*read_layout)(nmo_engine_block_t *block, float margins[4], float offset[2],
                        float indent[2], int32_t *flags);
    nmo_object_id_t (*read_material)(nmo_engine_block_t *block);
    bool (*modern_alignment)(nmo_engine_block_t *block);
    void (*write_metrics)(nmo_engine_block_t *block, const nmo_rect_t *extents, int32_t lines);
} nmo_engine_text_callbacks_t;

/**
 * Queue this frame's text. A snapshot captures the font, string, alignment
 * and zone now. Other parameters are read during rendering. Live entries
 * run once per rendered entity.
 */
NMO_API void nmo_engine_block_queue_text(nmo_engine_block_t *block, nmo_object_id_t entity,
    const nmo_engine_text_callbacks_t *callbacks, bool snapshot);

typedef struct nmo_engine_sprite_text_style {
    float width, height;
    const char *font;
    int32_t weight, flags;
} nmo_engine_sprite_text_style_t;
/** Read the block's rendered text state. The returned text is borrowed. */
NMO_API bool nmo_engine_block_sprite_text(nmo_engine_block_t *block, nmo_object_id_t *object,
    const char **text);
NMO_API bool nmo_engine_block_prepare_sprite_text(nmo_engine_block_t *block,
    const nmo_engine_sprite_text_style_t *style);
NMO_API nmo_object_id_t nmo_engine_block_create_sprite_text(nmo_engine_block_t *block, const char *name);
NMO_API void nmo_engine_block_show_sprite_text(nmo_engine_block_t *block, bool shown);
NMO_API void nmo_engine_block_position_sprite_text(nmo_engine_block_t *block, float x, float y);
NMO_API bool nmo_engine_block_set_sprite_text(nmo_engine_block_t *block, const char *text,
    uint32_t color, int32_t align, int32_t size);

#ifdef __cplusplus
}
#endif
#endif
