/** @file entities.c Visuals blocks for visibility, sprites, and render settings. */

#include "visuals.h"

#include "engine/sdk/nmo_engine_scene.h"

static int show_or_hide(nmo_engine_block_t *b, int32_t show)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (bb_input_int(b, 0, 0) != 0) {
        nmo_engine_object_show_hierarchy(nmo_engine_block_engine(b), target, show != 0);
    } else {
        nmo_engine_object_set_visible(nmo_engine_block_engine(b), target, show != 0);
    }
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, show);
    return NMO_ENGINE_BR_OK;
}

int visuals_show(nmo_engine_block_t *b)
{
    return show_or_hide(b, 1); /* CKSHOW */
}

int visuals_hide(nmo_engine_block_t *b)
{
    return show_or_hide(b, 0); /* CKHIDE */
}

int visuals_set_2d_material(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (!nmo_engine_entity2d_flags(engine, target, NULL)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_entity2d_set_material(engine, target, nmo_engine_block_get_input_object(b, 0));
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    return NMO_ENGINE_BR_OK;
}

static int show_2d(nmo_engine_block_t *b, int32_t show)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_object_set_visible(nmo_engine_block_engine(b), target, show != 0);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, show);
    return NMO_ENGINE_BR_OK;
}

int visuals_hide_2d(nmo_engine_block_t *b)
{
    return show_2d(b, 0); /* CKHIDE */
}

int visuals_show_2d(nmo_engine_block_t *b)
{
    return show_2d(b, 1); /* CKSHOW */
}

int visuals_change_sprite_slot(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (!nmo_engine_bitmap_exists(nmo_engine_block_engine(b), target)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_bitmap_set_slot(nmo_engine_block_engine(b), target, bb_input_int(b, 0, 0));
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    return NMO_ENGINE_BR_OK;
}

int visuals_set_2d_parent(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_entity2d_set_parent(nmo_engine_block_engine(b), target, nmo_engine_block_get_input_object(b, 0));
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    return NMO_ENGINE_BR_OK;
}

int visuals_set_2d_position(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target != 0) {
        float position[2] = {0.0f, 0.0f};
        nmo_engine_block_get_input_value(b, 0, position, sizeof(position));
        nmo_engine_entity2d_place(nmo_engine_block_engine(b), target, position[0], position[1], false,
                                  nmo_engine_block_get_input_object(b, 1));
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    }
    return NMO_ENGINE_BR_OK;
}

int visuals_set_color_key_2d(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    float color[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, 0, color, sizeof(color));
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (nmo_engine_bitmap_exists(engine, target)) {
        nmo_engine_bitmap_set_key_color(engine, target, visuals_fixed_color(color));
        nmo_engine_bitmap_set_keying(engine, target, bb_input_int(b, 1, 1) != 0);
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    return NMO_ENGINE_BR_OK;
}

int visuals_set_rectangles(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target != 0) {
        nmo_rect_t rect = {0.0f, 0.0f, 0.0f, 0.0f};
        if (nmo_engine_block_get_input_value(b, 0, &rect, sizeof(rect)) == NMO_OK) {
            nmo_engine_entity2d_set_rect(nmo_engine_block_engine(b), target, rect);
        }
        if (nmo_engine_block_get_input_value(b, 1, &rect, sizeof(rect)) == NMO_OK) {
            nmo_engine_entity2d_set_source_rect(nmo_engine_block_engine(b), target, rect);
        }
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    }
    return NMO_ENGINE_BR_OK;
}

int visuals_edit_2d_entity(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    uint32_t entity_flags;
    if (!nmo_engine_entity2d_flags(engine, target, &entity_flags)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bool homogeneous = (entity_flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) != 0;
    int32_t flags = bb_local_int(b, 0, 7);
    int pos = 0;
    if (flags & 1) {
        if (nmo_guid_equals(nmo_engine_block_input_parameter_type(b, 0), CKPGUID_INT)) {
            /* an old integer position: none in homogeneous coordinates */
            if (!homogeneous) {
                float x = (float)bb_input_int(b, 0, 0);
                float y = (float)bb_input_int(b, 1, 0);
                nmo_engine_entity2d_place(engine, target, x, y, false, 0);
            }
        } else {
            float x = bb_input_float(b, 0, 0.0f);
            float y = bb_input_float(b, 1, 0.0f);
            nmo_engine_entity2d_place(engine, target, x, y, homogeneous, 0);
        }
        pos += 2;
    }
    if (flags & 2) {
        nmo_engine_entity2d_set_z_order(engine, target, bb_input_int(b, pos++, 0));
    }
    if (flags & 4) {
        nmo_engine_entity2d_set_background(engine, target, bb_input_int(b, pos++, 0) != 0);
    }
    if (flags & 8) {
        float width = bb_input_float(b, pos, 0.0f), height = bb_input_float(b, pos + 1, 0.0f);
        nmo_engine_entity2d_resize(engine, target, width, height, homogeneous);
        pos += 2;
    }
    if (flags & 16) {
        nmo_engine_entity2d_set_flag(engine, target, CK_2DENTITY_NOTPICKABLE, bb_input_int(b, pos++, 0) == 0);
    }
    if (flags & 32) {
        nmo_engine_entity2d_set_flag(engine, target, CK_2DENTITY_CLIPTOPARENT, bb_input_int(b, pos++, 0) != 0);
    }
    if (flags & 64) {
        nmo_engine_entity2d_set_flag(engine, target, CK_2DENTITY_STICKLEFT, bb_input_int(b, pos, 0) != 0);
        nmo_engine_entity2d_set_flag(engine, target, CK_2DENTITY_STICKRIGHT, bb_input_int(b, pos + 1, 0) != 0);
        nmo_engine_entity2d_set_flag(engine, target, CK_2DENTITY_STICKTOP, bb_input_int(b, pos + 2, 0) != 0);
        nmo_engine_entity2d_set_flag(engine, target, CK_2DENTITY_STICKBOTTOM, bb_input_int(b, pos + 3, 0) != 0);
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    return NMO_ENGINE_BR_OK;
}

static void multi_angle_key(nmo_engine_block_t *b, nmo_object_id_t id)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!nmo_engine_bitmap_exists(engine, id)) {
        return;
    }
    bool transparent = bb_input_int(b, 2, 1) != 0;
    nmo_engine_bitmap_set_transparency(engine, id, transparent);
    if (transparent) {
        float color[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        nmo_engine_block_get_input_value(b, 3, color, sizeof(color));
        nmo_engine_bitmap_set_key_color(engine, id, visuals_fixed_color(color));
    }
    nmo_engine_bitmap_invalidate(engine, id);
}

int visuals_sprite_multi_angle(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t sprite_id = 0, material_id = 0;
    nmo_engine_block_get_local_value(b, 0, &sprite_id, sizeof(sprite_id));
    nmo_engine_block_get_local_value(b, 1, &material_id, sizeof(material_id));
    if (!nmo_engine_sprite3d_exists(engine, sprite_id) || !visuals_is_entity(b, sprite_id)) {
        return NMO_ENGINE_BR_OK;
    }
    bool mirror = bb_input_int(b, 4, 0) != 0;
    int32_t count = nmo_engine_block_input_parameter_count(b) - 5;
    int32_t index = nmo_engine_sprite3d_select_angle(engine, sprite_id, count, mirror);
    nmo_object_id_t texture = nmo_engine_block_get_input_object(b, 5 + index);
    multi_angle_key(b, texture);
    nmo_engine_material_assign_texture(engine, material_id, texture);
    nmo_vector2_t size = {bb_input_float(b, 0, 1.0f), bb_input_float(b, 1, 1.0f)};
    nmo_engine_sprite3d_set_size(engine, sprite_id, size);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, sprite_id, index);
    return NMO_ENGINE_BR_OK;
}

int visuals_sprite_multi_angle_callback(nmo_engine_block_t *b, uint32_t message)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t sprite_id = 0;
    nmo_engine_block_get_local_value(b, 0, &sprite_id, sizeof(sprite_id));
    if (message == NMO_ENGINE_MSG_LOAD) {
        /* A Y-rotating 3D sprite with a white material of the first texture, where the
           owner is, the owner hidden */
        sprite_id = nmo_engine_object_create(engine, NMO_CID_SPRITE3D, "MultiSprite", false);
        nmo_object_id_t material_id = nmo_engine_object_create(engine, NMO_CID_MATERIAL, "MultiMaterial", false);
        nmo_engine_block_set_local_value(b, 0, &sprite_id, sizeof(sprite_id));
        nmo_engine_block_set_local_value(b, 1, &material_id, sizeof(material_id));
        nmo_object_id_t texture = nmo_engine_block_get_input_object(b, 5);
        const nmo_color_t white = {1.0f, 1.0f, 1.0f, 1.0f}, specular = {0.0f, 0.0f, 0.0f, 1.0f};
        nmo_engine_material_set_colors(engine, material_id, &white, &specular);
        nmo_engine_material_assign_texture(engine, material_id, texture);
        multi_angle_key(b, texture);
        nmo_vector2_t size = {bb_input_float(b, 0, 1.0f), bb_input_float(b, 1, 1.0f)};
        nmo_engine_sprite3d_set_size(engine, sprite_id, size);
        nmo_engine_sprite3d_set_mode(engine, sprite_id, VXSPRITE3D_YROTATE);
        nmo_engine_sprite3d_set_material(engine, sprite_id, material_id);
        if (nmo_engine_parent_script_is_active(engine, nmo_engine_block_id(b))) {
            nmo_engine_scene_add_created_object(engine, sprite_id);
        }
        nmo_object_id_t owner = nmo_engine_block_owner(b);
        const float origin[3] = {0.0f, 0.0f, 0.0f};
        nmo_engine_block_set_entity_position(b, sprite_id, owner, origin, false);
        if (owner != 0) {
            nmo_engine_object_set_visible(engine, owner, false);
        }
    } else if (message == NMO_ENGINE_MSG_ACTIVATESCRIPT && sprite_id != 0) {
        nmo_engine_object_set_visible(engine, sprite_id, true);
    } else if (message == NMO_ENGINE_MSG_DEACTIVATESCRIPT && sprite_id != 0) {
        nmo_engine_object_set_visible(engine, sprite_id, false);
    }
    return NMO_ENGINE_BR_OK;
}

int visuals_hide_hierarchy(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_object_hide_hierarchy(nmo_engine_block_engine(b), target); /* CKHIERARCHICALHIDE */
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 2);
    return NMO_ENGINE_BR_OK;
}

int visuals_blink(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t hidden = bb_input_int(b, 0, 0);
    hidden = hidden < 0 ? 0 : hidden;
    int32_t shown = bb_input_int(b, 1, 10);
    shown = shown < 0 ? 0 : shown;
    if (hidden + shown > 0) {
        int32_t frame = 20;
        nmo_engine_block_get_local_value(b, 0, &frame, sizeof(frame));
        nmo_engine_object_set_visible(nmo_engine_block_engine(b), target, frame >= hidden);
        frame = (frame + 1) % (hidden + shown);
        nmo_engine_block_set_local_value(b, 0, &frame, sizeof(frame));
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, frame);
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

int visuals_set_z_buffer(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    uint32_t f;
    if (nmo_engine_entity_render_flags(nmo_engine_block_engine(b), target, &f)) {
        f = bb_input_int(b, 0, 1) != 0 ? f & ~(uint32_t)VX_MOVEABLE_NOZBUFFERTEST : f | VX_MOVEABLE_NOZBUFFERTEST;
        f = bb_input_int(b, 1, 1) != 0 ? f & ~(uint32_t)VX_MOVEABLE_NOZBUFFERWRITE : f | VX_MOVEABLE_NOZBUFFERWRITE;
        nmo_engine_entity_set_render_flags(nmo_engine_block_engine(b), target, f);
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    return NMO_ENGINE_BR_OK;
}

int visuals_set_render_order(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bool first = bb_input_int(b, 0, 0) != 0, last = bb_input_int(b, 1, 0) != 0;
    uint32_t f;
    if (nmo_engine_entity_render_flags(nmo_engine_block_engine(b), target, &f)) {
        f = first ? f | VX_MOVEABLE_RENDERFIRST : f & ~(uint32_t)VX_MOVEABLE_RENDERFIRST;
        f = last ? f | VX_MOVEABLE_RENDERLAST : f & ~(uint32_t)VX_MOVEABLE_RENDERLAST;
        if (!first) {
            nmo_engine_entity_set_render_priority(nmo_engine_block_engine(b), target, bb_input_int(b, 2, 0));
        }
        nmo_engine_entity_set_render_flags(nmo_engine_block_engine(b), target, f);
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    return NMO_ENGINE_BR_OK;
}

int visuals_set_3dsprite_mode(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (nmo_engine_sprite3d_exists(nmo_engine_block_engine(b), target)) {
        nmo_engine_sprite3d_set_mode(nmo_engine_block_engine(b), target, (uint32_t)bb_input_int(b, 0, 0));
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    return NMO_ENGINE_BR_OK;
}

int visuals_make_transparent(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    int32_t source = bb_input_int(b, 0, VXBLEND_SRCALPHA), dest = bb_input_int(b, 1, VXBLEND_INVSRCALPHA);
    float alpha = bb_input_float(b, 2, 0.5f);
    bool hierarchy = bb_input_int(b, 3, 1) != 0;
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_object_set_transparency(nmo_engine_block_engine(b), target, source, dest, alpha, hierarchy);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    return NMO_ENGINE_BR_OK;
}

int visuals_set_render_options(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    (void)nmo_engine_render_options(engine);
    nmo_engine_render_set_options(engine, (uint32_t)bb_input_int(b, 0, 255));
    nmo_engine_render_set_shading(engine, bb_input_int(b, 1, 4));
    nmo_engine_render_enable_textures(engine, bb_input_int(b, 2, 1) != 0);
    nmo_engine_render_enable_wireframe(engine, bb_input_int(b, 3, 0) != 0);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, 0, (int32_t)nmo_engine_render_options(engine));
    return NMO_ENGINE_BR_OK;
}

int visuals_use_z_information_callback(nmo_engine_block_t *b, uint32_t message)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (message == NMO_ENGINE_MSG_LOAD || message == NMO_ENGINE_MSG_RESUME) {
        nmo_engine_render_set_depth_only(engine, "ZBuffer only");
    } else if (message != NMO_ENGINE_MSG_EDITED) {
        return NMO_ENGINE_BR_OK;
    }
    (void)nmo_engine_render_options(engine);
    nmo_engine_render_clear_background(engine, bb_input_int(b, 0, 0) != 0);
    return NMO_ENGINE_BR_OK;
}
