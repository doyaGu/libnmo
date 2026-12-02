/** @file sprites.c TT Toolbox sprites blocks. */

#include "blocks.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "engine/nmo_engine_render.h"

#define SPRITE_INPUT_UV 1
#define SPRITE_INPUT_SIZE 2
#define SPRITE_INPUT_POSITION 4

/*
 * TT Set_2DSprite and TT Set_2DSprite_old: the target 2D entity in
 * homogeneous coordinates, at Position and Size (each its own while not an
 * input of the "Add Input" setting), with the UV-Rect as its source rect
 * when that is an input. The old one takes the rect as two 2D vectors,
 * left-right and top-bottom.
 */
static int set_2d_sprite(nmo_engine_block_t *b, bool uv_pairs)
{
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (!nmo_engine_entity2d_exists(engine, target)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t inputs = bb_local_int(b, 0, 0);
    int pos = 0;
    nmo_engine_sprite_rect_desc_t desc = {0};
    if (inputs & SPRITE_INPUT_POSITION) {
        desc.has_position = true;
        nmo_engine_block_get_input_value(b, pos++, desc.position, sizeof(desc.position));
    }
    if (inputs & SPRITE_INPUT_SIZE) {
        desc.has_size = true;
        nmo_engine_block_get_input_value(b, pos++, desc.size, sizeof(desc.size));
    }
    if ((inputs & SPRITE_INPUT_UV) && uv_pairs) {
        float left_right[2] = {0.0f, 0.0f}, top_bottom[2] = {0.0f, 0.0f};
        nmo_engine_block_get_input_value(b, pos, left_right, sizeof(left_right));
        nmo_engine_block_get_input_value(b, pos + 1, top_bottom, sizeof(top_bottom));
        desc.has_uv = true;
        desc.uv = (nmo_rect_t){left_right[0], top_bottom[0], left_right[1], top_bottom[1]};
    } else if (inputs & SPRITE_INPUT_UV) {
        nmo_rect_t source = {0};
        nmo_engine_entity2d_source_rect(engine, target, &source);
        nmo_engine_block_get_input_value(b, pos, &source, sizeof(source));
        desc.has_uv = true;
        desc.uv = source;
    }
    if (!nmo_engine_apply_sprite_rect(engine, target, &desc)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    return NMO_ENGINE_BR_OK;
}

int tt_toolbox_set_2d_sprite(nmo_engine_block_t *b)
{
    return set_2d_sprite(b, false);
}

int tt_toolbox_set_2d_sprite_old(nmo_engine_block_t *b)
{
    return set_2d_sprite(b, true);
}

/* TT GetUV2DSprite: the target 2D entity's source rect. */
int tt_toolbox_get_uv_2d_sprite(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_rect_t rect;
    if (!nmo_engine_entity2d_source_rect(nmo_engine_block_engine(b), nmo_engine_block_target(b), &rect)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_block_set_output_value(b, 0, &rect, sizeof(rect));
    return NMO_ENGINE_BR_OK;
}

/*
 * TT Set_3DSprite: the target sprite's Position (world), Size, Offset and
 * UV mapping (UV Left Top to UV Right Bottom), each when the "Add Input"
 * setting has it as an input (8, 4, 2 and 1).
 */
int tt_toolbox_set_3d_sprite(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t inputs = bb_local_int(b, 0, 0);
    int pos = 0;
    if (inputs >= 8) {
        inputs -= 8;
        nmo_vector_t position = toolbox_input_vector(b, pos++, 0.0f, 0.0f, 0.0f);
        const float xyz[3] = {position.x, position.y, position.z};
        nmo_engine_block_set_entity_position(b, target, 0, xyz, false);
    }
    if (inputs >= 4) {
        inputs -= 4;
        nmo_vector2_t size = {1.0f, 1.0f};
        nmo_engine_block_get_input_value(b, pos++, &size, sizeof(size));
        nmo_engine_sprite3d_set_size(engine, target, size);
    }
    if (inputs >= 2) {
        inputs -= 2;
        nmo_vector2_t offset = {0.0f, 0.0f};
        nmo_engine_block_get_input_value(b, pos++, &offset, sizeof(offset));
        nmo_engine_sprite3d_set_offset(engine, target, offset);
    }
    if (inputs >= 1) {
        nmo_vector2_t left_top = {0.0f, 0.0f}, right_bottom = {0.0f, 0.0f};
        nmo_engine_block_get_input_value(b, pos, &left_top, sizeof(left_top));
        nmo_engine_block_get_input_value(b, pos + 1, &right_bottom, sizeof(right_bottom));
        const nmo_rect_t rect = {left_top.x, left_top.y, right_bottom.x, right_bottom.y};
        nmo_engine_sprite3d_set_uv_rect(engine, target, rect);
    }
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT ConvertPixel-Homogen: a 2D vector in pixels of the render context made
 * homogeneous (divided by its size), or, with local 0 false, a homogeneous
 * one made pixels (truncated); X, Y and the vector out.
 */
int tt_toolbox_convert_pixel_homogen(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    float v[2] = {0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, 0, v, sizeof(v));
    const nmo_rect_t screen = nmo_engine_screen_rect(nmo_engine_block_engine(b));
    float width = screen.right, height = screen.bottom;
    if ((bb_local_int(b, 0, 1) & 0xff) != 0) {
        v[0] /= width;
        v[1] /= height;
    } else {
        v[0] = (float)(int32_t)(width * v[0]);
        v[1] = (float)(int32_t)(height * v[1]);
    }
    nmo_engine_block_set_output_value(b, 0, &v[0], sizeof(v[0]));
    nmo_engine_block_set_output_value(b, 1, &v[1], sizeof(v[1]));
    nmo_engine_block_set_output_value(b, 2, v, sizeof(v));
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}
