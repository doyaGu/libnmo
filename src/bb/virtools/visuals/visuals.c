/** @file visuals.c Registration and parameter layouts for Visuals.dll. */

#include "visuals.h"

#include "../slot_playback.h"

static const nmo_engine_render_effect_ports_t ports = {
    .screen_filter = {
        .tint = 0,
        .texture = 2,
        .additional_color = 1,
        .source_blend = 3,
        .dest_blend = 4,
        .filter = 5,
    },
    .progress_bar = {
        .empty = 0,
        .full = 1,
        .x = 0,
        .y = 1,
        .fraction = 2,
    },
    .sprite_score = {
        .x = 0,
        .y = 1,
        .score = 2,
        .first_digit = 0,
    },
    .background_blur = {
        .material = 0,
    },
    .curve = {
        .material = 0,
        .size = 1,
        .texture_scale = 2,
        .offset = 3,
        .up = 4,
        .lighting = 5,
        .tessellation = 6,
        .mode = 0,
    },
    .object_info = {
        .local_box = 2,
        .hierarchical_box = 3,
        .box_color = 1,
        .box = 0,
        .vertex_normals = 4,
        .face_normals = 7,
        .sphere = 10,
        .vertex_color = 5,
        .face_color = 8,
        .vertex_size = 6,
        .face_size = 9,
        .vertex_material = 0,
        .face_material = 1,
        .sphere_color = 11,
    },
    .trail = {
        .trail_entity = 0,
        .first_vertex = 1,
        .second_vertex = 2,
        .active = 4,
        .color = 2,
        .texture = 4,
    },
    .marks = {
        .depth_bias = 10,
    },
    .vertex_sprites = {
        .material = 1,
        .vertex_color = 3,
        .vertex_weight = 4,
        .size = 1,
        .fog = 2,
    },
    .reflection = {
        .group = 0,
        .normal = 1,
        .masked = 0,
    },
    .planar_shadow = {
        .masked = 0,
        .group = 0,
        .light = 1,
        .color = 2,
        .normal = 3,
    },
    .projected_shadow = {
        .light = 0,
        .min_distance = 1,
        .max_distance = 2,
        .soft = 3,
        .resolution = 1,
    },
};

static const nmo_engine_block_desc_t visuals_blocks[] = {
    {NMO_GUID_INIT(0x00cd320b, 0x32ed010b), "Planar Filter", visuals_planar_filter, visuals_planar_filter_callback,
     NULL},
    {NMO_GUID_INIT(0x5fb70201, 0x65595af3), "Statistics", visuals_statistics, visuals_statistics_callback, NULL},
    {NMO_GUID_INIT(0x16f6368f, 0x506b60fc), "Show Mouse Cursor", visuals_show_mouse_cursor, NULL, NULL},
    {NMO_GUID_INIT(0xa85a213a, 0xef78d52a), "Show", visuals_show, NULL, NULL},
    {NMO_GUID_INIT(0x31d97d82, 0x78d54d98), "Hide", visuals_hide, NULL, NULL},
    {NMO_GUID_INIT(0x3f7e5bff, 0x02326a71), "Set 2D Material", visuals_set_2d_material, NULL, NULL},
    {NMO_GUID_INIT(0x13579753, 0x13579753), "Hide 2D Entity", visuals_hide_2d, NULL, NULL},
    {NMO_GUID_INIT(0xababa123, 0x123ababa), "Show 2D Entity", visuals_show_2d, NULL, NULL},
    {NMO_GUID_INIT(0x70f8028c, 0x723215e7), "Change Sprite Slot", visuals_change_sprite_slot, NULL, NULL},
    {NMO_GUID_INIT(0x4c1d16ac, 0x1877604a), "Sprite Movie Player", virtools_movie_player, NULL, NULL},
    {NMO_GUID_INIT(0x14c70f07, 0x4f2a100a), "Set 2D Parent", visuals_set_2d_parent, NULL, NULL},
    {NMO_GUID_INIT(0x32d30604, 0x23b163fc), "Set 2D Position", visuals_set_2d_position, NULL, NULL},
    {NMO_GUID_INIT(0x7bda540c, 0x39782384), "Set Color Key 2D", visuals_set_color_key_2d, NULL, NULL},
    {NMO_GUID_INIT(0x3bcf7052, 0x59f40417), "Set Rectangles", visuals_set_rectangles, NULL, NULL},
    {NMO_GUID_INIT(0x7fc54c91, 0x3f486670), "Edit 2D Entity", visuals_edit_2d_entity, NULL, NULL},
    {NMO_GUID_INIT(0x1ef926bd, 0x01ad167f), "Sprite Multi Angle", visuals_sprite_multi_angle,
     visuals_sprite_multi_angle_callback, NULL},
    {NMO_GUID_INIT(0x27447f6b, 0x22aa0c59), "Hide Hierarchy", visuals_hide_hierarchy, NULL, NULL},
    {NMO_GUID_INIT(0xa58a313a, 0xe7f8d32a), "FPS", visuals_fps, NULL, NULL},
    {NMO_GUID_INIT(0xf00d010a, 0xfa0d010a), "Blink", visuals_blink, NULL, NULL},
    {NMO_GUID_INIT(0x1d2d378d, 0x4a4f36b6), "Set Z Buffer", visuals_set_z_buffer, NULL, NULL},
    {NMO_GUID_INIT(0x6f8b6782, 0x21554283), "Set Render Order", visuals_set_render_order, NULL, NULL},
    {NMO_GUID_INIT(0x0c5d0457, 0xc64c7000), "Set 3DSprite Mode", visuals_set_3dsprite_mode, NULL, NULL},
    {NMO_GUID_INIT(0x16cc600c, 0x702836d1), "Make Transparent", visuals_make_transparent, NULL, NULL},
    {NMO_GUID_INIT(0x4d586c55, 0x5250236a), "Set Render Options", visuals_set_render_options, NULL, NULL},
    {NMO_GUID_INIT(0x01f60adc, 0x39b02cb8), "Use Z information", NULL, visuals_use_z_information_callback, NULL},
    {NMO_GUID_INIT(0x04cf37cd, 0x7a246b85), "Display Progression Bar", visuals_display_progression_bar,
     visuals_display_progression_bar_callback, NULL},
    {NMO_GUID_INIT(0x0fc45543, 0x55b012c3), "Display Score", visuals_display_score, visuals_display_score_callback, NULL},
    {NMO_GUID_INIT(0x215c7794, 0x7ac40f5d), "Render Curve", visuals_render_curve, NULL, NULL},
    {NMO_GUID_INIT(0x17cb4c57, 0x00f525fb), "Show Object Information", visuals_show_object_information,
     NULL, NULL},
    {NMO_GUID_INIT(0x79b95ed0, 0x3e4a01f5), "Simple Shadow", visuals_simple_shadow, visuals_simple_shadow_callback, NULL},
    {NMO_GUID_INIT(0xd00d010a, 0xe00d010a), "Solid Trail", visuals_solid_trail, visuals_solid_trail_callback, NULL},
    {NMO_GUID_INIT(0x09a06075, 0x760a4720), "Mark System", visuals_mark_system, visuals_mark_system_callback, NULL},
    {NMO_GUID_INIT(0xcc030377, 0x897aaaaa), "Vertex Render", visuals_vertex_render, visuals_vertex_render_callback, NULL},
    {NMO_GUID_INIT(0x06d0b04b, 0x1d4ea106), "Motion Blur", visuals_motion_blur, visuals_motion_blur_callback, NULL},
    {NMO_GUID_INIT(0x44fe1b3c, 0x29ba3445), "Planar Reflection", visuals_planar_reflection, NULL, NULL},
    {NMO_GUID_INIT(0x731072fa, 0x56cf087f), "Planar Shadow", visuals_planar_shadow, NULL, NULL},
    {NMO_GUID_INIT(0x67fc7084, 0x141154f7), "Texture Render", visuals_texture_render, visuals_texture_render_callback, NULL},
    {NMO_GUID_INIT(0x0718360b, 0x71e5002f), "ShadowCaster", visuals_shadow_caster, visuals_shadow_caster_callback, NULL},
    {NMO_GUID_INIT(0x37f1163d, 0x35ad3e6b), "Global Blur", visuals_global_blur, visuals_global_blur_callback, NULL},
};

nmo_status_t bb_virtools_register_visuals(nmo_engine_t *engine)
{
    nmo_status_t status = nmo_engine_render_effects_register(engine, &ports);
    if (status != NMO_OK) {
        return status;
    }
    return bb_register_blocks(engine, visuals_blocks, sizeof(visuals_blocks) / sizeof(visuals_blocks[0]));
}
