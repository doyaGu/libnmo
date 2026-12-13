/**
 * @file interface.c
 * @brief Font, text, input and view building blocks from Interface.dll.
 */

#include "../block_util.h"
#include "interface.h"

#include "core/nmo_allocator.h"
#include "core/nmo_allocator_util.h"
#include "core/nmo_color.h"
#include "engine/sdk/nmo_engine_font.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_type_guids.h"

#include <math.h>
#include <string.h>

#define TEXT_BACKGROUND 2
#define TEXT_MULTIPLE 256
#define TEXT_SHOWCARET 512

static const char *input_string(nmo_engine_block_t *block, int pos)
{
    size_t size = 0;
    const char *text = nmo_engine_block_input_data(block, pos, &size);
    return text != NULL && size > 0 && memchr(text, '\0', size) != NULL ? text : NULL;
}

/* Create System Font: Success with the font, from a system font made into a texture. */
static int bb_create_system_font(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    const char *name = input_string(b, 0);
    if (name == NULL || bb_input_int(b, 1, -1) == -1) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    size_t length = 0;
    const char *face = nmo_engine_block_local_data(b, 4, &length, NULL);
    if (!face || length < 2 || !memchr(face, 0, length) || (unsigned char)*face < 32)
        face = "Arial";
    nmo_engine_system_font_t options = {
        .face = face, .weight = bb_input_int(b, 2, 400),
        .italic = bb_input_int(b, 3, 0) != 0, .underline = bb_input_int(b, 4, 0) != 0,
        .resolution = bb_local_int(b, 0, 4), .full_charset = bb_local_int(b, 1, 0) != 0,
        .control_chars = bb_local_int(b, 2, 0) != 0, .dynamic = bb_local_int(b, 3, 1) != 0,
        .size = bb_local_int(b, 5, 0)
    };
    nmo_object_id_t texture = 0;
    int32_t font = nmo_engine_font_create_system(nmo_engine_block_engine(b), name,
                                                  &options, &texture);
    if (font < 0) return NMO_ENGINE_BR_PARAMETERERROR;
    /* Older graphs (including Ballance's debug font) only expose the font. */
    if (nmo_engine_block_set_output_value(b, 0, &font, sizeof(font)) != NMO_OK ||
        (nmo_engine_block_output_parameter_count(b) > 1 &&
         nmo_engine_block_set_output_value(b, 1, &texture, sizeof(texture)) != NMO_OK))
        return NMO_ENGINE_BR_GENERICERROR;
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Create Font: the font of a texture's character grid, proportional unless told otherwise. */
static int bb_create_font(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    const char *name = input_string(b, 0);
    if (name == NULL) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t texture = nmo_engine_block_get_input_object(b, 1);
    nmo_engine_image_t image;
    if (texture == 0 || !nmo_engine_texture_image(engine, texture, &image)) {
        image.width = image.height = 0;
    }
    if (texture == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    float char_number[2] = {16.0f, 8.0f};
    nmo_engine_block_get_input_value(b, 2, char_number, sizeof(char_number));
    bool proportional = bb_input_int(b, 3, 1) != 0;
    nmo_rect_t zone = {0.0f, 0.0f, (float)image.width, (float)image.height};
    nmo_engine_block_get_input_value(b, 4, &zone, sizeof(zone));
    int32_t first = bb_input_int(b, 5, 0);
    float space = bb_local_float(b, 0, 0.3f);
    const nmo_engine_texture_font_t desc = {
        .texture = texture, .zone = zone, .grid = {char_number[0], char_number[1]},
        .fixed = !proportional, .first_character = first, .space_percentage = space,
    };
    int32_t font = nmo_engine_font_create(engine, name, &desc);
    nmo_engine_block_set_output_value(b, 0, &font, sizeof(font));
    return NMO_ENGINE_BR_OK;
}

static int bb_delete_font(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    int32_t font = bb_input_int(b, 0, -1);
    if (font != -1) {
        nmo_engine_font_delete(nmo_engine_block_engine(b), font);
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static uint32_t font_color_from_floats(const float c[4])
{
    const nmo_color_t color = {c[0], c[1], c[2], c[3]};
    return nmo_color_to_argb32(&color);
}

static int bb_set_font_properties(nmo_engine_block_t *block)
{
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    nmo_engine_t *rt = nmo_engine_block_engine(block);
    int32_t font_index = bb_input_int(block, 0, 0);
    nmo_engine_font_properties_t props;
    if (!nmo_engine_font_get_properties(rt, font_index, &props)) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_get_input_value(block, 1, props.leading, sizeof(props.leading));
    nmo_engine_block_get_input_value(block, 2, props.scale, sizeof(props.scale));
    nmo_engine_block_get_input_value(block, 3, &props.italic, sizeof(props.italic));
    float color[4];
    if (nmo_engine_block_get_input_value(block, 4, color, sizeof(color)) == NMO_OK) {
        props.start_color = font_color_from_floats(color);
    }
    if (nmo_engine_block_get_input_value(block, 5, color, sizeof(color)) == NMO_OK) {
        props.end_color = font_color_from_floats(color);
    }
    if (nmo_engine_block_get_input_value(block, 6, color, sizeof(color)) == NMO_OK) {
        props.shadow_color = font_color_from_floats(color);
    }
    float angle = 1.0f;
    if (nmo_engine_block_get_input_value(block, 7, &angle, sizeof(angle)) == NMO_OK) {
        /* Some files use the Shadow Distance slot for a non-scalar Shadow Size. */
        float distance = 4.0f;
        if (nmo_guid_equals(nmo_engine_block_input_parameter_type(block, 8), CKPGUID_FLOAT)) {
            nmo_engine_block_get_input_value(block, 8, &distance, sizeof(distance));
        }
        props.shadow_offset[0] = -distance * cosf(angle);
        props.shadow_offset[1] = distance * sinf(angle);
    }
    nmo_engine_block_get_input_value(block, 9, props.shadow_scale, sizeof(props.shadow_scale));
    props.material = nmo_engine_block_get_input_object(block, 10);
    props.properties = (uint32_t)bb_local_int(block, 0, 0);
    nmo_engine_font_set_properties(rt, font_index, &props);
    return NMO_ENGINE_BR_OK;
}

static int32_t text_read_font(nmo_engine_block_t *block)
{
    return bb_input_int(block, 0, 0);
}

static const char *text_read_string(nmo_engine_block_t *block)
{
    return input_string(block, 1);
}

static int32_t text_read_alignment(nmo_engine_block_t *block)
{
    return bb_input_int(block, 2, 0);
}

static void text_read_layout(nmo_engine_block_t *block, float margins[4], float offset[2],
                             float indent[2], int32_t *flags)
{
    nmo_engine_block_get_input_value(block, 3, margins, sizeof(float) * 4u);
    nmo_engine_block_get_input_value(block, 4, offset, sizeof(float) * 2u);
    nmo_engine_block_get_input_value(block, 5, indent, sizeof(float) * 2u);
    *flags = bb_local_int(block, 0, 0);
}

static nmo_object_id_t text_read_material(nmo_engine_block_t *block)
{
    return nmo_engine_block_get_input_object(block, 6);
}

static bool text_modern_alignment(nmo_engine_block_t *block)
{
    return nmo_engine_block_version(block) >= 0x00020000u;
}

static void text_write_metrics(nmo_engine_block_t *block, const nmo_rect_t *extents, int32_t lines)
{
    nmo_engine_block_set_output_value(block, 0, extents, sizeof(*extents));
    nmo_engine_block_set_output_value(block, 1, &lines, sizeof(lines));
}

static const nmo_engine_text_callbacks_t text_2d_callbacks = {
    .read_font = text_read_font,
    .read_string = text_read_string,
    .read_alignment = text_read_alignment,
    .read_layout = text_read_layout,
    .read_material = text_read_material,
    .modern_alignment = text_modern_alignment,
    .write_metrics = text_write_metrics,
};

static void queue_text(nmo_engine_block_t *block, bool multiple)
{
    nmo_engine_block_queue_text(block, nmo_engine_block_target(block), &text_2d_callbacks, multiple);
}

static int cb_text(nmo_engine_block_t *b, uint32_t message)
{
    int32_t options = bb_local_int(b, 0, 0);
    nmo_engine_block_enable_input_parameter(b, 6, (options & TEXT_BACKGROUND) != 0);
    nmo_engine_block_enable_input_parameter(b, 7, (options & TEXT_SHOWCARET) != 0);
    nmo_engine_block_enable_input_parameter(b, 8, (options & TEXT_SHOWCARET) != 0);
    if (message != NMO_ENGINE_MSG_SETTINGSEDITED) return NMO_ENGINE_BR_OK;

    int output_count = nmo_engine_block_output_count(b);
    bool multiple = (options & TEXT_MULTIPLE) != 0;
    if (multiple ? output_count != 2 : output_count != 1) return NMO_ENGINE_BR_OK;

    static const char *const one_in[] = {"In"}, *const one_out[] = {"Out"};
    static const char *const two_in[] = {"On", "Off"};
    static const char *const two_out[] = {"Exit On", "Exit Off"};
    static const nmo_engine_block_output_parameter_t metrics[] = {
        {CKPGUID_RECT_INIT, "Text Extents"}, {CKPGUID_INT_INIT, "Line Count"},
    };
    bool replaced = multiple
        ? nmo_engine_block_replace_ports(b, one_in, 1, 2, one_out, 1, 2, NULL, 0, 2)
        : nmo_engine_block_replace_ports(b, two_in, 2, 1, two_out, 2, 1, metrics, 2, 0);
    if (!replaced) return NMO_ENGINE_BR_GENERICERROR;
    return NMO_ENGINE_BR_OK;
}

/* Off takes priority. On draws every frame, or just once in Multiple mode. */
static int bb_text_2d(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, nmo_engine_block_target(b), 0);
        if (bb_local_int(b, 0, 0) & TEXT_MULTIPLE) {
            queue_text(b, true);
            return NMO_ENGINE_BR_OK;
        }
    }
    queue_text(b, false);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* 3D Text: as 2D Text, with On tested before Off. */
static int bb_text_3d(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, nmo_engine_block_target(b), 0);
        if (bb_local_int(b, 0, 0) & TEXT_MULTIPLE) {
            return NMO_ENGINE_BR_OK;
        }
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* The sprite's initial size and face are saved in Text Display's locals. */
static bool prepare_text_sprite(nmo_engine_block_t *block, nmo_object_id_t *object)
{
    if (nmo_engine_block_sprite_text(block, object, NULL)) return true;
    if (object != NULL) *object = 0;
    float size[2] = {320.0f, 32.0f};
    nmo_engine_block_get_local_value(block, 4, size, sizeof(size));
    nmo_engine_sprite_text_style_t style = {
        .width = (float)(int)size[0], .height = (float)(int)size[1],
        .font = "Arial", .weight = 400,
    };
    size_t bytes = 0;
    const char *info = nmo_engine_block_local_data(block, 1, &bytes, NULL);
    if (nmo_engine_block_version(block) >= 0x00020000u && info != NULL &&
        bytes >= 64u && memchr(info, '\0', 56) != NULL) {
        style.font = info;
        memcpy(&style.weight, info + 56, sizeof(style.weight));
        memcpy(&style.flags, info + 60, sizeof(style.flags));
    }
    return nmo_engine_block_prepare_sprite_text(block, &style);
}

/* Append non-empty formatted parameters with a space after each one. */
static char *text_display_string(nmo_engine_block_t *block)
{
    nmo_allocator_t *allocator = nmo_engine_host_allocator(nmo_engine_block_engine(block));
    size_t cap = 1u;
    char *text = (char *)nmo_alloc(allocator, cap, 0u);
    if (text == NULL) return NULL;
    text[0] = '\0';
    size_t length = 0;
    int count = nmo_engine_block_input_parameter_count(block);
    for (int i = 4; i < count; i++) {
        char *part = nmo_engine_block_format_input(block, i, allocator);
        if (part != NULL && part[0] != '\0') {
            size_t extra = strlen(part);
            size_t needed = length + extra + 2u;
            char *joined = (char *)nmo_realloc_copy(allocator, text, cap, needed, 0u);
            if (joined == NULL) {
                nmo_free(allocator, part);
                nmo_free(allocator, text);
                return NULL;
            }
            text = joined;
            cap = needed;
            memcpy(text + length, part, extra);
            length += extra;
            text[length++] = ' ';
            text[length] = '\0';
        }
        nmo_free(allocator, part);
    }
    return text;
}

static int bb_text_display(nmo_engine_block_t *block)
{
    if (!prepare_text_sprite(block, NULL)) return NMO_ENGINE_BR_GENERICERROR;
    nmo_allocator_t *allocator = nmo_engine_host_allocator(nmo_engine_block_engine(block));
    bool redraw = false;
    if (bb_input_active(block, 1)) {
        bb_deactivate_input(block, 1);
        bb_activate_output(block, 1);
        nmo_engine_block_show_sprite_text(block, false);
        nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, 0, 0);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(block, 0)) {
        bb_deactivate_input(block, 0);
        bb_activate_output(block, 0);
        nmo_engine_block_show_sprite_text(block, true);
        redraw = true;
        nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, 0, 1);
    }
    char *text = text_display_string(block);
    float offset[2] = {0.0f, 0.0f};
    nmo_engine_block_get_input_value(block, 0, offset, sizeof(offset));
    nmo_engine_block_position_sprite_text(block, offset[0], offset[1]);
    const char *previous = NULL;
    nmo_engine_block_sprite_text(block, NULL, &previous);
    if (text != NULL && (redraw || previous == NULL || strcmp(text, previous) != 0)) {
        nmo_color_t color = {.a = 1.0f};
        nmo_engine_block_get_input_value(block, 1, &color, sizeof(color));
        /* Use the given RGB, opaque as the sprite text renderer draws it. */
        uint32_t argb = nmo_color_to_argb32_opaque_truncated(&color);
        int32_t align = bb_input_int(block, 2, 2);
        int32_t size = bb_input_int(block, 3, 12);
        if (!nmo_engine_block_set_sprite_text(block, text, argb, align, size)) {
            nmo_free(allocator, text);
            return NMO_ENGINE_BR_GENERICERROR;
        }
    }
    nmo_free(allocator, text);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static int cb_text_display(nmo_engine_block_t *block, uint32_t message)
{
    nmo_object_id_t object;
    if (!prepare_text_sprite(block, &object)) return NMO_ENGINE_BR_OK;
    if (message == NMO_ENGINE_MSG_LOAD && object == 0) {
        object = nmo_engine_block_create_sprite_text(block, "TextDisplay Sprite");
        if (object == 0) return NMO_ENGINE_BR_OK;
        nmo_engine_block_set_local_value(block, 0, &object, sizeof(object));
    }
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t id = nmo_engine_block_id(block);
    if (message == NMO_ENGINE_MSG_RESET || message == NMO_ENGINE_MSG_PAUSE ||
        message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        nmo_engine_block_show_sprite_text(block, false);
    } else if ((message == NMO_ENGINE_MSG_ACTIVATESCRIPT || message == NMO_ENGINE_MSG_RESUME) &&
               nmo_engine_behavior_is_active(engine, id) &&
               nmo_engine_parent_script_is_active(engine, id)) {
        nmo_engine_block_show_sprite_text(block, true);
    }
    return NMO_ENGINE_BR_OK;
}

/* The button state (local 0) */
#define BUTTON_RELEASED 0
#define BUTTON_PRESSED 1
#define BUTTON_ROLLOVER 2
#define BUTTON_PUSHED 3
#define BUTTON_DISABLED 4

/* The "Events" setting (local 1): the outputs the button has, in this order */
enum {
    BOM_PRESSED = 1,
    BOM_RELEASED = 2,
    BOM_ACTIVE = 4,
    BOM_ENTERREGION = 8,
    BOM_EXITREGION = 16,
    BOM_INREGION = 32,
};

static int bb_push_button(nmo_engine_block_t *b)
{
    int32_t state = BUTTON_RELEASED;
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_set_local_int(b, 0, state);
    }
    if (nmo_engine_block_input_count(b) > 1 && bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (nmo_engine_block_input_count(b) > 2 && bb_input_active(b, 2)) {
        bb_deactivate_input(b, 2);
        state = BUTTON_DISABLED;
        bb_set_local_int(b, 0, state);
    }
    int32_t old = bb_local_int(b, 0, 0);
    if (old & BUTTON_DISABLED) {
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }

    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (nmo_engine_block_target(b) == nmo_engine_entity_under_mouse(engine)) {
        state |= BUTTON_ROLLOVER;
    }
    if (nmo_engine_is_mouse_button_down(engine, 0)) {
        state |= BUTTON_PRESSED;
    }
    if (state != old) {
        bb_set_local_int(b, 0, state);
    }

    if (nmo_engine_block_version(b) > 0x00020000u) {
        int32_t events = bb_local_int(b, 1, 63);
        bool pressed = (state & BUTTON_PRESSED) != 0, over = (state & BUTTON_ROLLOVER) != 0;
        bool was_over = (old & BUTTON_ROLLOVER) != 0;
        const bool fired[6] = {
            !(old & BUTTON_PRESSED) && pressed && over, /* Pressed */
            old == BUTTON_PUSHED && !pressed && over,   /* Released */
            pressed && over,                            /* Active */
            !was_over && over,                          /* Enter Button */
            was_over && !over,                          /* Exit Button */
            over,                                       /* In Button */
        };
        int pos = 0;
        for (int bit = 0; bit < 6; bit++) {
            if ((events & (1 << bit)) == 0) {
                continue;
            }
            if (fired[bit] && pos < nmo_engine_block_output_count(b)) {
                bb_activate_output(b, pos);
            }
            pos++;
        }
    } else if (state != old) {
        /* The old button: Released (0) on leaving, Roll Over (2) on entering, Pressed (1) on a click */
        if ((old & BUTTON_ROLLOVER) && !(state & BUTTON_ROLLOVER)) {
            bb_activate_output(b, BUTTON_RELEASED);
        }
        if (!(old & BUTTON_ROLLOVER) && (state & BUTTON_ROLLOVER)) {
            bb_activate_output(b, BUTTON_ROLLOVER);
        }
        if (old == BUTTON_PUSHED && state == BUTTON_ROLLOVER) {
            bb_activate_output(b, BUTTON_PRESSED);
        }
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/*
 * 2D Picking: what the render context picks at the mouse (Use Mouse
 * Coordinates?) or at Pos (in screen coordinates unless window relative):
 * True with the 3D entity, the point and normal in world space, the UVs,
 * distance and face, and the sprite; else False and no object. There is no
 * window, so screen and window coordinates are the same.
 */
static int bb_picking_2d(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    int32_t x = 0, y = 0;
    if (bb_local_int(b, 1, 0) != 0) {
        float mouse[2] = {0.0f, 0.0f};
        nmo_engine_mouse_position(engine, &mouse[0], &mouse[1]);
        x = (int32_t)(int64_t)mouse[0];
        y = (int32_t)(int64_t)mouse[1];
    } else if (bb_local_int(b, 0, 0) != 0) {
        float pos[2] = {0.0f, 0.0f};
        nmo_engine_block_get_input_value(b, 0, pos, sizeof(pos));
        x = (int32_t)(int64_t)pos[0];
        y = (int32_t)(int64_t)pos[1];
    } else {
        x = bb_input_int(b, 0, 0); /* before version 2: X and Y */
        y = bb_input_int(b, 1, 0);
    }
    nmo_engine_pick_t pick;
    bool hit = nmo_engine_pick(engine, x, y, &pick);
    if (!hit || (pick.object == 0 && pick.sprite == 0)) {
        const uint32_t none = 0;
        nmo_engine_block_set_output_value(b, 0, &none, sizeof(none));
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    uint32_t object = (uint32_t)pick.object;
    nmo_engine_block_set_output_value(b, 0, &object, sizeof(object));
    nmo_engine_entity_handle_t entity;
    if (nmo_engine_entity_handle(engine, pick.object, &entity)) {
        float world[3];
        nmo_engine_block_entity_point_to_world(b, pick.object, pick.point, world);
        nmo_engine_block_set_output_value(b, 1, world, sizeof(world));
        float values[16] = {0};
        nmo_engine_entity_world_matrix(engine, pick.object, values);
        nmo_matrix_t matrix;
        memcpy(matrix.m, values, sizeof(values));
        nmo_vector_t normal = {pick.normal[0], pick.normal[1], pick.normal[2]}, world_normal;
        nmo_vector_transform_direction(&world_normal, &matrix, &normal);
        nmo_engine_block_set_output_value(b, 2, &world_normal, sizeof(world_normal));
        nmo_engine_block_set_output_value(b, 3, pick.uv, sizeof(pick.uv));
        nmo_engine_block_set_output_value(b, 4, &pick.distance, sizeof(pick.distance));
        nmo_engine_block_set_output_value(b, 5, &pick.face, sizeof(pick.face));
    }
    uint32_t sprite = (uint32_t)pick.sprite;
    nmo_engine_block_set_output_value(b, 6, &sprite, sizeof(sprite));
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* ============================================================================
 * Screen, primitives, controls and text helpers
 * ============================================================================ */

/*
 * Draw Rectangle: the rectangle, its interior (in Color, Material, with the
 * texture coordinates) and its border (Border Size wide, in Border Color),
 * drawn once after the sprites by the font manager.
 */
static int bb_draw_rectangle(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bool interior = bb_input_int(b, 0, 1) != 0;
    nmo_color_t color = {0};
    nmo_engine_block_get_input_value(b, 1, &color, sizeof(color));
    nmo_object_id_t material = nmo_engine_block_get_input_object(b, 2);
    nmo_rect_t screen = {0.0f, 0.0f, 0.0f, 0.0f}, uvs = {0.0f, 0.0f, 1.0f, 1.0f};
    nmo_engine_block_get_input_value(b, 3, &screen, sizeof(screen));
    nmo_engine_block_get_input_value(b, 4, &uvs, sizeof(uvs));
    bool border = bb_input_int(b, 5, 0) != 0;
    if (!interior && !border) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_color_t border_color = {0};
    nmo_engine_block_get_input_value(b, 6, &border_color, sizeof(border_color));
    float size = bb_input_float(b, 7, 0.0f);
    const nmo_engine_screen_rectangle_t rect = {
        .in_color = nmo_color_to_argb32_truncated(&color), .material = material,
        .border_color = nmo_color_to_argb32_truncated(&border_color),
        .border_size = border ? (interior ? size : -size) : 0.0f,
        .screen = screen, .uvs = uvs,
    };
    nmo_engine_queue_screen_rectangle(engine, &rect);
    return NMO_ENGINE_BR_OK;
}

/* The cursor quad of a Mouse Cursor at the mouse: its shadow first, when it has one */
static void draw_cursor(nmo_engine_block_t *b, float width, float height)
{
    (void)width;
    (void)height;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t texture = nmo_engine_block_get_input_object(b, 0);
    float size[2] = {0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, 1, size, sizeof(size));
    nmo_color_t color = {0};
    nmo_engine_block_get_input_value(b, 2, &color, sizeof(color));
    float x = 0.0f, y = 0.0f;
    nmo_engine_mouse_position(engine, &x, &y);
    const nmo_rect_t uv = {0.0f, 0.0f, 1.0f, 1.0f};
    if (bb_input_int(b, 3, 0) != 0) {
        float distance = bb_input_float(b, 4, 4.0f), angle = bb_input_float(b, 5, 1.0f);
        float intensity = bb_input_float(b, 6, 0.8f);
        float dx = (float)-(cos(angle) * distance), dy = (float)(sin(angle) * distance);
        const nmo_rect_t shadow = {dx + x, y + dy, dx + (size[0] + x), dy + (size[1] + y)};
        const nmo_color_t black = {.a = intensity};
        nmo_engine_render_screen_quad(engine, &shadow, &uv, texture, 0,
                                     nmo_color_to_argb32_fixed(&black), true);
    }
    const nmo_rect_t rect = {x, y, size[0] + x, size[1] + y};
    nmo_engine_render_screen_quad(engine, &rect, &uv, texture, 0,
                                 nmo_color_to_argb32_truncated(&color), true);
}

/*
 * Mouse Cursor: while on, the system cursor is hidden and the Cursor Texture
 * drawn at the mouse after the sprites, Cursor Size big in Cursor Color,
 * with a shadow Shadow Distance away toward Shadow Angle. Off shows the
 * system cursor again, as pausing or deactivating its script does.
 */
static int bb_mouse_cursor(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        nmo_engine_set_cursor_hidden(engine, false);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        nmo_engine_set_cursor_hidden(engine, true);
    }
    nmo_engine_block_set_overlay(b, NMO_ENGINE_OVERLAY_CURSOR, draw_cursor);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static bool block_running(nmo_engine_block_t *b)
{
    return nmo_engine_behavior_is_active(nmo_engine_block_engine(b), nmo_engine_block_id(b));
}

static int cb_mouse_cursor(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_PAUSE || message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        nmo_engine_set_cursor_hidden(nmo_engine_block_engine(b), false);
    } else if ((message == NMO_ENGINE_MSG_RESUME || message == NMO_ENGINE_MSG_ACTIVATESCRIPT) && block_running(b)) {
        nmo_engine_set_cursor_hidden(nmo_engine_block_engine(b), true);
    }
    return NMO_ENGINE_BR_OK;
}

/* Mouse Cursor System: the system cursor's look (CKInputManager::SetSystemCursor). */
static int bb_mouse_cursor_system(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_set_system_cursor(nmo_engine_block_engine(b), bb_input_int(b, 0, 1));
    return NMO_ENGINE_BR_OK;
}

/* Get Proportional Screen Pos: a pixel position over the render context's size. */
static int bb_get_proportional_screen_pos(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_rect_t screen = nmo_engine_screen_rect(nmo_engine_block_engine(b));
    float x = (float)bb_input_int(b, 0, 0), y = (float)bb_input_int(b, 1, 0);
    float px = (float)((double)x / (double)screen.right), py = (float)((double)y / (double)screen.bottom);
    nmo_engine_block_set_output_value(b, 0, &px, sizeof(px));
    nmo_engine_block_set_output_value(b, 1, &py, sizeof(py));
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Get Screen Proportional Pos: the pixel of a proportional position, in the render context
   (Window Relative) or on the screen, where the window is at the origin here. */
static int bb_get_screen_proportional_pos(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_rect_t screen = nmo_engine_screen_rect(nmo_engine_block_engine(b));
    float px = bb_input_float(b, 0, 0.0f), py = bb_input_float(b, 1, 0.0f);
    int32_t x = (int32_t)(int64_t)((double)screen.right * px);
    int32_t y = (int32_t)(int64_t)((double)screen.bottom * py);
    nmo_engine_block_set_output_value(b, 0, &x, sizeof(x));
    nmo_engine_block_set_output_value(b, 1, &y, sizeof(y));
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Set Pickable: a 3D entity's VX_MOVEABLE_PICKABLE, or a 2D entity's CK_2DENTITY_NOTPICKABLE. */
static int bb_set_pickable(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    bool pickable = bb_input_int(b, 0, 0) != 0;
    nmo_engine_entity_set_pickable(engine, target, pickable);
    return NMO_ENGINE_BR_OK;
}

/* Set Caret Position: the text without its carets (\b), with one at Caret Position when it is
   within it. */
static int bb_set_caret_position(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    const char *text = input_string(b, 0);
    if (text == NULL) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_allocator_t *alloc = nmo_engine_host_allocator(nmo_engine_block_engine(b));
    int32_t caret = bb_input_int(b, 1, -1);
    size_t length = strlen(text);
    char *out = (char *)nmo_alloc(alloc, length + 2u, 0u);
    if (out == NULL) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    size_t n = 0;
    for (size_t i = 0; i < length; i++) {
        if (text[i] != '\b') {
            out[n++] = text[i];
        }
    }
    out[n] = '\0';
    if (caret >= 0 && (size_t)caret <= n) {
        memmove(&out[caret + 1], &out[caret], n - (size_t)caret + 1u);
        out[caret] = '\b';
        n++;
    }
    nmo_engine_block_set_output_value(b, 0, out, n + 1u);
    nmo_free(alloc, out);
    return NMO_ENGINE_BR_OK;
}

/*
 * Drag and Drop: a click on the target 2D entity starts a drag (Dragged):
 * from then on it follows the mouse, held where it was grabbed and kept in
 * the Limit Rectangle when that is not empty, until the button is released
 * (Dropped).
 */
static int bb_drag_and_drop(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_set_local_int(b, 0, 1);
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_rect_t limit = {0.0f, 0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, 0, &limit, sizeof(limit));
    bool over = nmo_engine_entity_under_mouse(engine) == target;
    int32_t released = bb_local_int(b, 0, 0);
    float mouse[2] = {0.0f, 0.0f};
    nmo_engine_mouse_position(engine, &mouse[0], &mouse[1]);
    bool is_2d = nmo_engine_entity2d_rect(engine, target, NULL);
    if (released == 0 && is_2d) {
        float at[2] = {0.0f, 0.0f};
        nmo_engine_block_get_local_value(b, 1, at, sizeof(at));
        at[0] += mouse[0];
        at[1] += mouse[1];
        if (limit.left != limit.right && limit.bottom != limit.top) {
            at[0] = at[0] < limit.left ? limit.left : at[0] < limit.right ? at[0] : limit.right - 1.0f;
            at[1] = at[1] < limit.top ? limit.top : at[1] < limit.bottom ? at[1] : limit.bottom - 1.0f;
        }
        nmo_engine_entity2d_set_position(engine, target, at[0], at[1]);
    }
    int32_t previous = released, now;
    if (nmo_engine_mouse_clicked(engine, 0) && over) {
        float grab[2] = {0.0f, 0.0f};
        if (is_2d) {
            nmo_rect_t rect = {0};
            nmo_engine_entity2d_rect(engine, target, &rect);
            grab[0] = rect.left - mouse[0];
            grab[1] = rect.top - mouse[1];
        }
        nmo_engine_block_set_local_value(b, 1, grab, sizeof(grab));
        now = 0;
        released = 0;
    } else if (nmo_engine_is_mouse_button_down(engine, 0)) {
        now = released;
    } else {
        now = 1;
        released = 1;
    }
    if (now != previous) {
        bb_activate_output(b, now);
        bb_set_local_int(b, 0, released);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* ---- BitmapText Display ----
 *
 * Its font (local 2, 516 ints) is a sprite whose first row marks the
 * characters 32 to 126: pixel (0, 0) is the separator colour, each
 * character the run of pixels between two separators. The block draws its
 * text a character at a time by rendering the sprite with the character's
 * source rect, after the sprites.
 */
#define BITMAP_FONT_INTS 516
#define BITMAP_FONT_SIZE (BITMAP_FONT_INTS * 4)

static uint32_t sprite_pixel(const nmo_engine_image_t *surface, int32_t x, int32_t y)
{
    if (surface == NULL || surface->rgba == NULL || x < 0 || y < 0 || x >= surface->width || y >= surface->height) {
        return 0;
    }
    const uint8_t *p = &surface->rgba[4 * ((size_t)y * (size_t)surface->width + (size_t)x)];
    return ((uint32_t)p[3] << 24) | ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
}

/* The font's table, empty: no character, no sprite */
static void bitmap_font_clear(int32_t *font)
{
    memset(font, 0, BITMAP_FONT_SIZE);
    for (int c = 0; c < 256; c++) {
        font[1 + 2 * c] = -1;
    }
}

/* Its characters read from the sprite's first row; false (no sprite) when the first two pixels match */
static bool bitmap_font_build(nmo_engine_t *engine, int32_t *font, nmo_object_id_t sprite)
{
    font[0] = (int32_t)sprite;
    nmo_engine_image_t image;
    if (!nmo_engine_sprite_image(engine, sprite, &image)) return false;
    const nmo_engine_image_t *surface = &image;
    font[513] = surface->height;
    int32_t width = surface->width;
    uint32_t separator = sprite_pixel(surface, 0, 0), other = sprite_pixel(surface, 1, 0);
    font[514] = (int32_t)separator;
    font[515] = (int32_t)other;
    if (separator == other) {
        font[0] = 0; /* "Wrong bitmap font" */
        return false;
    }
    int32_t x = 1, start = 1;
    for (int c = 32; c < 127; c++) {
        int32_t run = -1;
        while (x < width + 1024) { /* the DLL reads on to the next separator */
            int32_t at = x++;
            ++run;
            if (sprite_pixel(surface, at, 0) == separator || at >= width) {
                break;
            }
        }
        font[1 + 2 * c] = start;
        font[2 + 2 * c] = run;
        start += run + 1;
        if (start >= width) {
            break;
        }
    }
    return true;
}

/* The separator columns painted: their own colour (pausing) or the first character's (running) */
static void bitmap_font_paint(nmo_engine_t *engine, const int32_t *font, bool running)
{
    int32_t columns[95];
    for (int c = 32; c < 127; ++c) columns[c - 32] = font[1 + 2 * c] - 1;
    nmo_engine_sprite_paint_columns(engine, (nmo_object_id_t)font[0], columns,
        sizeof(columns) / sizeof(columns[0]), font[513], (uint32_t)font[running ? 515 : 514]);
}

static const int32_t *bitmap_font_of(nmo_engine_block_t *block)
{
    size_t size = 0;
    const void *data = nmo_engine_block_local_data(block, 2, &size, NULL);
    return size >= BITMAP_FONT_SIZE ? data : NULL;
}

/* The width of a line: each character's and the spacing, scaled, in whole pixels */
static int32_t bitmap_line_width(const int32_t *font, const char *line, int32_t spacing, const float scale[2])
{
    int32_t width = 0;
    for (const unsigned char *p = (const unsigned char *)line; *p != '\0'; p++) {
        width += (int32_t)(int64_t)((double)spacing * scale[0]) + (int32_t)(int64_t)((double)font[2 + 2 * *p] * scale[0]);
    }
    return width;
}

/* A line drawn from (x, y): the sprite rendered with each character's source rect */
static void bitmap_draw_line(nmo_engine_t *engine, const int32_t *font, const char *line, int32_t x, int32_t y,
                             int32_t spacing, const float scale[2], float width, float height)
{
    nmo_object_id_t sprite = (nmo_object_id_t)font[0];
    if (!nmo_engine_entity2d_rect(engine, sprite, NULL)) return;
    nmo_engine_object_set_visible(engine, sprite, true);
    for (const unsigned char *p = (const unsigned char *)line; *p != '\0'; p++) {
        int32_t start = font[1 + 2 * *p], w = font[2 + 2 * *p], drawn = 0;
        if (start != -1) {
            const nmo_rect_t source = (nmo_rect_t){(float)start, 0.0f, (float)start + (float)w, (float)font[513]};
            const nmo_rect_t rect = {(float)x, (float)y, (float)(int32_t)(x + (int64_t)((double)w * scale[0])),
                                     (float)(y + (int64_t)((float)font[513] * scale[1]))};
            nmo_engine_render_sprite_region(engine, sprite, source, rect, width, height);
            drawn = w;
        }
        x += (int32_t)(int64_t)((float)spacing * scale[0]) + (int32_t)(int64_t)((double)drawn * scale[0]);
    }
    nmo_engine_sprite_reset_region(engine, sprite);
}

/* BitmapTextRender: the text, line by line, aligned left, right or centred on Position */
static void draw_bitmap_text(nmo_engine_block_t *b, float width, float height)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    size_t text_size = 0;
    const char *local = nmo_engine_block_local_data(b, 1, &text_size, NULL);
    const int32_t *font = bitmap_font_of(b);
    if (font == NULL || font[0] == 0 || nmo_engine_object_class(engine, (nmo_object_id_t)font[0]) == 0 ||
        local == NULL || text_size == 0) {
        return;
    }
    float position[2] = {0.0f, 0.0f}, scale[2] = {1.0f, 1.0f};
    nmo_engine_block_get_input_value(b, 0, position, sizeof(position));
    int32_t spacing = bb_input_int(b, 1, 1);
    nmo_engine_block_get_input_value(b, 2, scale, sizeof(scale));
    int32_t alignment = bb_input_int(b, 3, 1);
    int32_t line_spacing = nmo_engine_block_output_count(b) > 2 ? bb_input_int(b, 4, 20) : 20;
    if (alignment < 1 || alignment > 3) {
        return;
    }
    local = nmo_engine_block_local_data(b, 1, &text_size, NULL);
    font = bitmap_font_of(b);
    if (local == NULL || font == NULL) return;
    int32_t font_table[BITMAP_FONT_INTS];
    memcpy(font_table, font, sizeof(font_table));
    nmo_allocator_t *alloc = nmo_engine_host_allocator(engine);
    char *text = (char *)nmo_alloc(alloc, text_size + 1u, 0u);
    if (text == NULL) return;
    memcpy(text, local, text_size);
    text[text_size] = '\0';
    for (char *line = text; line != NULL;) {
        char *next = strchr(line, '\n');
        if (next != NULL) {
            *next++ = '\0';
        }
        int32_t x = (int32_t)(int64_t)position[0];
        if (alignment == 2) {
            x -= bitmap_line_width(font_table, line, spacing, scale);
        } else if (alignment == 3) {
            x -= bitmap_line_width(font, line, spacing, scale) >> 1;
        }
        bitmap_draw_line(engine, font_table, line, x, (int32_t)(int64_t)position[1], spacing, scale, width, height);
        position[1] = (float)((double)line_spacing + position[1]);
        line = next != NULL && *next != '\0' ? next : NULL;
    }
    nmo_free(alloc, text);
}

/* The text inputs from `first` as GetStringValue gives them, a space apart; '|' a new line
   when `lines` */
static char *bitmap_text_inputs(nmo_engine_block_t *b, int first, bool lines)
{
    nmo_allocator_t *alloc = nmo_engine_host_allocator(nmo_engine_block_engine(b));
    char *all = NULL;
    size_t length = 0;
    size_t cap = 0;
    int count = nmo_engine_block_input_parameter_count(b);
    for (int i = first; i < count; i++) {
        size_t size = nmo_engine_block_input_text(b, i, NULL, 0);
        if (size == 0) {
            continue;
        }
        size_t extra = (i != first ? 1u : 0u) + size;
        size_t needed = length + extra + 1u;
        char *grown = (char *)nmo_realloc_copy(alloc, all, cap, needed, 0u);
        if (grown == NULL) {
            break;
        }
        all = grown;
        cap = needed;
        if (i != first) {
            all[length++] = ' ';
        }
        nmo_engine_block_input_text(b, i, all + length, size);
        for (char *p = all + length; lines && *p != '\0'; p++) {
            if (*p == '|') {
                *p = '\n';
            }
        }
        length = strlen(all);
    }
    return all;
}

/*
 * BitmapText Display: On (or Reset) shows the text of the Text inputs (a
 * space apart) with the sprite font, from then on after the sprites, until
 * Off; with a Carriage Return input, each Carriage Return adds the inputs'
 * text as a new line (Line Added), '|' starting a line inside it.
 */
static int bb_bitmap_text_display(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        nmo_engine_block_set_overlay(b, NMO_ENGINE_OVERLAY_TEXT, NULL);
        bb_deactivate_input(b, 1);
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    bool turned_on = false;
    if (bb_input_active(b, 0)) {
        turned_on = true;
        nmo_engine_block_set_overlay(b, NMO_ENGINE_OVERLAY_TEXT, draw_bitmap_text);
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        nmo_engine_block_set_local_value(b, 1, "", 1u);
    }
    bool returns = nmo_engine_block_input_count(b) > 2;
    char *text = NULL;
    if (!returns) {
        text = bitmap_text_inputs(b, 4, false);
    } else if (bb_input_active(b, 2) || turned_on) {
        text = bitmap_text_inputs(b, 5, true);
    }
    nmo_allocator_t *alloc = nmo_engine_host_allocator(nmo_engine_block_engine(b));
    const char *shown = text != NULL ? text : "";
    if (returns && bb_input_active(b, 2)) {
        bb_deactivate_input(b, 2);
        bb_activate_output(b, 2);
        size_t previous_size = 0;
        const char *previous = nmo_engine_block_local_data(b, 1, &previous_size, NULL);
        char *joined = NULL;
        if (previous != NULL && previous_size > 0) {
            const char *nul = memchr(previous, '\0', previous_size);
            size_t old = nul != NULL ? (size_t)(nul - (const char *)previous)
                                     : previous_size;
            joined = (char *)nmo_alloc(alloc, old + strlen(shown) + 2u, 0u);
            if (joined != NULL) {
                memcpy(joined, previous, old);
                joined[old] = '\n';
                memcpy(joined + old + 1, shown, strlen(shown) + 1u);
            }
        }
        const char *line = joined != NULL ? joined : shown;
        nmo_engine_block_set_local_value(b, 1, line, strlen(line) + 1u);
        nmo_free(alloc, joined);
    } else if (turned_on) {
        nmo_engine_block_set_local_value(b, 1, shown, strlen(shown) + 1u);
    }
    nmo_free(alloc, text);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* Loading reads the font's table from the file (or the sprite when there is none); pausing,
   resetting or deactivating restores the separators and stops the drawing, resuming and
   activating paints them over and draws again. */
static int cb_bitmap_text_display(nmo_engine_block_t *b, uint32_t message)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_allocator_t *alloc = nmo_engine_host_allocator(engine);
    if (message == NMO_ENGINE_MSG_LOAD) {
        nmo_object_id_t sprite = 0;
        nmo_engine_block_get_local_value(b, 0, &sprite, sizeof(sprite));
        size_t local_size = 0;
        const void *local = nmo_engine_block_local_data(b, 2, &local_size, NULL);
        int32_t *font = (int32_t *)nmo_alloc_zeroed_array(alloc, BITMAP_FONT_INTS, sizeof(int32_t), 0u);
        if (font == NULL) {
            return NMO_ENGINE_BR_OK;
        }
        if (local != NULL && local_size >= BITMAP_FONT_SIZE) {
            memcpy(font, local, BITMAP_FONT_SIZE);
        } else if (local != NULL && local_size > 0) {
            memcpy(font, local, local_size); /* an older table, without its colours */
            font[514] = (int32_t)0xFFFF00FFu;
            font[515] = (int32_t)0xFF000000u;
        } else {
            bitmap_font_clear(font);
            if (sprite != 0) {
                bitmap_font_build(engine, font, sprite);
            }
        }
        if (sprite != 0) {
            nmo_engine_object_set_visible(engine, sprite, false);
        }
        font[0] = (int32_t)sprite;
        nmo_engine_block_set_local_value(b, 2, font, BITMAP_FONT_SIZE);
        nmo_free(alloc, font);
        return NMO_ENGINE_BR_OK;
    }
    const int32_t *font = bitmap_font_of(b);
    if (message == NMO_ENGINE_MSG_PAUSE || message == NMO_ENGINE_MSG_RESET ||
        message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        if (font != NULL) {
            bitmap_font_paint(engine, font, false);
        }
        if (block_running(b)) {
            nmo_engine_block_set_overlay(b, NMO_ENGINE_OVERLAY_TEXT, NULL);
        }
    } else if (message == NMO_ENGINE_MSG_RESUME || message == NMO_ENGINE_MSG_ACTIVATESCRIPT) {
        if (font != NULL) {
            bitmap_font_paint(engine, font, true);
        }
        if (block_running(b)) {
            nmo_engine_block_set_overlay(b, NMO_ENGINE_OVERLAY_TEXT, draw_bitmap_text);
        }
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * Additional View: while on, the scene is drawn again each frame from the
 * target camera into View Region, with Render Options (clearing only that
 * region): after the 2D (Overwrite 2D) or after the 3D, under the 2D.
 */
static int bb_additional_view(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_object_id_t camera = nmo_engine_block_target(b);
    nmo_rect_t rect = {0};
    nmo_engine_block_get_input_value(b, 0, &rect, sizeof(rect));
    uint32_t options = (uint32_t)bb_input_int(b, 1, 0);
    if ((options & CK_RENDER_DEFAULTSETTINGS) == 0) {
        options |= nmo_engine_render_options(nmo_engine_block_engine(b));
    }
    bool over_2d = bb_input_int(b, 2, 1) != 0;
    nmo_engine_block_request_view(b, camera, rect, options, over_2d);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* Resize View's view: View Region, the camera's ratio no longer kept; or the whole render
   context with the ratio again */
static void resize_view_apply(nmo_engine_block_t *b, bool on)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (on) {
        nmo_rect_t region = {0.0f, 0.0f, 100.0f, 60.0f};
        nmo_engine_block_get_input_value(b, 0, &region, sizeof(region));
        nmo_engine_render_resize_view(engine, &region);
    } else {
        nmo_engine_render_resize_view(engine, NULL);
    }
}

/* Resize View: the scene drawn in View Region of the render context while on. */
static int bb_resize_view(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        resize_view_apply(b, false);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        resize_view_apply(b, true);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* Pausing, resetting or deactivating a running Resize View gives the whole view back;
   resuming or activating it takes the region again. */
static int cb_resize_view(nmo_engine_block_t *b, uint32_t message)
{
    if (!block_running(b)) {
        return NMO_ENGINE_BR_OK;
    }
    if (message == NMO_ENGINE_MSG_PAUSE || message == NMO_ENGINE_MSG_RESET ||
        message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        resize_view_apply(b, false);
    } else if (message == NMO_ENGINE_MSG_RESUME || message == NMO_ENGINE_MSG_ACTIVATESCRIPT) {
        resize_view_apply(b, true);
    }
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t interface_blocks[] = {
    {NMO_GUID_INIT(0x936334fc, 0xf243684f), "Create System Font", bb_create_system_font, NULL, NULL},
    {NMO_GUID_INIT(0x7d644088, 0x40dd0349), "Create Font", bb_create_font, NULL, NULL},
    {NMO_GUID_INIT(0x0153342c, 0xe543674f), "Delete Font", bb_delete_font, NULL, NULL},
    {NMO_GUID_INIT(0xdacfbd61, 0x7a6e65e7), "Set Font Properties", bb_set_font_properties, NULL, NULL},
    {NMO_GUID_INIT(0x055b29fe, 0x662d5ca0), "2D Text", bb_text_2d, cb_text, NULL},
    {NMO_GUID_INIT(0xf22d010a, 0xf2cd010a), "Text Display", bb_text_display, cb_text_display, NULL},
    {NMO_GUID_INIT(0x1f5b2fe7, 0x6d355175), "3D Text", bb_text_3d, cb_text, NULL},
    {NMO_GUID_INIT(0x761b7e64, 0x2b4c6911), "PushButton", bb_push_button, NULL, NULL},
    {NMO_GUID_INIT(0x1616120f, 0x5b2f48ce), "2D Picking", bb_picking_2d, NULL, NULL},
    {NMO_GUID_INIT(0x4095766f, 0x291161c1), "Draw Rectangle", bb_draw_rectangle, NULL, NULL},
    {NMO_GUID_INIT(0x140c3eac, 0x6e502a81), "Mouse Cursor", bb_mouse_cursor, cb_mouse_cursor, NULL},
    {NMO_GUID_INIT(0x2483576d, 0x57c66324), "Mouse Cursor System", bb_mouse_cursor_system, NULL, NULL},
    {NMO_GUID_INIT(0x671e53a2, 0x5ba16d62), "Get Proportional Screen Pos", bb_get_proportional_screen_pos, NULL,
     NULL},
    {NMO_GUID_INIT(0x7bdf0404, 0x0f765834), "Get Screen Proportional Pos", bb_get_screen_proportional_pos, NULL,
     NULL},
    {NMO_GUID_INIT(0xf1499052, 0xebe9bbf1), "Set Pickable", bb_set_pickable, NULL, NULL},
    {NMO_GUID_INIT(0x0f760d6e, 0x7ce7589a), "Set Caret Position", bb_set_caret_position, NULL, NULL},
    {NMO_GUID_INIT(0x39c45869, 0x3dcf3fc1), "Drag and Drop", bb_drag_and_drop, NULL, NULL},
    {NMO_GUID_INIT(0x049d487b, 0x57565345), "BitmapText Display", bb_bitmap_text_display, cb_bitmap_text_display,
     NULL},
    {NMO_GUID_INIT(0x00cd159b, 0x164d010b), "Additional View", bb_additional_view, NULL, NULL},
    {NMO_GUID_INIT(0x040e1fe8, 0x79ed7c9b), "Resize View", bb_resize_view, cb_resize_view, NULL},
};

nmo_status_t bb_virtools_register_interface(nmo_engine_t *engine)
{
    nmo_status_t status = nmo_engine_font_manager_register(engine);
    status = status == NMO_OK ? bb_register_blocks(engine, interface_blocks, sizeof(interface_blocks) / sizeof(interface_blocks[0])) : status;
    return status == NMO_OK ? bb_virtools_register_interface_layouts(engine) : status;
}
