/** @file render_resources.c TT Toolbox texture eviction and texture-font creation. */

#include "blocks.h"
#include "engine/sdk/nmo_engine_bitmap.h"
#include "engine/sdk/nmo_engine_font.h"
#include "engine/nmo_engine_render.h"

int tt_toolbox_flush_textures(nmo_engine_block_t *block)
{
    bb_deactivate_input(block, 0);
    nmo_engine_flush_textures(nmo_engine_block_engine(block));
    bb_activate_output(block, 0);
    nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, nmo_engine_block_target(block), 0);
    return NMO_ENGINE_BR_OK;
}

int tt_toolbox_create_font_ex(nmo_engine_block_t *block)
{
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);

    const char *name = bb_input_c_string(block, 0);
    if (name == NULL) return NMO_ENGINE_BR_OK;
    nmo_object_id_t texture = nmo_engine_block_get_input_object(block, 1);
    if (texture == 0) return NMO_ENGINE_BR_PARAMETERERROR;
    nmo_object_id_t coordinates = nmo_engine_block_get_input_object(block, 6);

    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_engine_texture_font_t settings = {.texture = texture, .grid = {16.0f, 8.0f}, .space_percentage = 0.3f};
    nmo_engine_block_get_input_value(block, 2, settings.grid, sizeof(settings.grid));
    settings.fixed = bb_input_int(block, 3, 1) == 0;
    int32_t width = 0, height = 0;
    nmo_engine_texture_dimensions(engine, texture, &width, &height);
    settings.zone = (nmo_rect_t){0.0f, 0.0f, (float)width, (float)height};
    nmo_engine_block_get_input_value(block, 4, &settings.zone, sizeof(settings.zone));
    settings.first_character = bb_input_int(block, 5, 0);

    int32_t font = nmo_engine_font_create(engine, name, &settings);
    nmo_engine_block_set_output_value(block, 0, &font, sizeof(font));
    if (!nmo_engine_font_is_drawable(engine, font)) return NMO_ENGINE_BR_PARAMETERERROR;
    /* The original loop visits glyphs 0–254. An absent cell keeps its initialized value. */
    nmo_engine_font_set_glyph_coordinate_rows(engine, font, coordinates, 255);
    return NMO_ENGINE_BR_OK;
}
