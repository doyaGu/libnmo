/** @file visuals.c Registration and parameter layouts for Visuals.dll. */

#include "visuals.h"
#include "bb/nmo_bb_virtools.h"

#include "../slot_playback.h"

static nmo_engine_screen_filter_params_t read_screen_filter(nmo_engine_block_t *b)
{
    nmo_engine_screen_filter_params_t params = {
        .tint = {1.0f, 1.0f, 1.0f, 0.5f},
        .additional_color = {0.0f, 0.0f, 0.0f, 0.0f},
    };
    nmo_engine_block_get_input_value(b, 0, params.tint, sizeof(params.tint));
    params.texture = nmo_engine_block_get_input_object(b, 2);
    nmo_engine_block_get_input_value(b, 1, params.additional_color, sizeof(params.additional_color));
    params.source_blend = bb_input_int(b, 3, VXBLEND_SRCALPHA);
    params.dest_blend = bb_input_int(b, 4, VXBLEND_INVSRCALPHA);
    params.nearest = bb_input_int(b, 5, VXTEXTUREFILTER_LINEAR) == VXTEXTUREFILTER_NEAREST;
    return params;
}

static nmo_engine_progress_bar_params_t read_progress_bar(nmo_engine_block_t *b)
{
    return (nmo_engine_progress_bar_params_t){
        .empty = (nmo_object_id_t)bb_local_int(b, 0, 0),
        .full = (nmo_object_id_t)bb_local_int(b, 1, 0),
        .x = bb_input_int(b, 0, 0),
        .y = bb_input_int(b, 1, 0),
        .fraction = bb_input_float(b, 2, 0.0f),
    };
}

static nmo_engine_sprite_score_params_t read_sprite_score(nmo_engine_block_t *b)
{
    nmo_engine_sprite_score_params_t params = {
        .score = bb_input_int(b, 2, 0),
        .x = bb_input_int(b, 0, 0),
        .y = bb_input_int(b, 1, 0),
    };
    for (int i = 0; i < 10; i++) {
        params.digits[i] = (nmo_object_id_t)bb_local_int(b, i, 0);
    }
    return params;
}

static nmo_object_id_t read_background_blur(nmo_engine_block_t *b)
{
    return nmo_engine_block_get_input_object(b, 0);
}

static nmo_engine_curve_params_t read_curve(nmo_engine_block_t *b)
{
    nmo_engine_curve_params_t params = {
        .material = nmo_engine_block_get_input_object(b, 0),
        .size = {1.0f, 1.0f},
        .texture_scale = {1.0f, 1.0f},
    };
    nmo_engine_block_get_input_value(b, 1, params.size, sizeof(params.size));
    nmo_engine_block_get_input_value(b, 2, params.texture_scale, sizeof(params.texture_scale));
    params.offset = bb_input_float(b, 3, 0.0f);
    params.up = visuals_input_vector(b, 4, 0.0f, 1.0f, 0.0f);
    params.lighting = bb_input_int(b, 5, 0) != 0;
    params.tessellation = bb_input_int(b, 6, 3);
    params.mode = bb_local_int(b, 0, 1);
    return params;
}

static bool info_show_box(nmo_engine_block_t *b)
{
    return bb_input_int(b, 0, 1) != 0;
}

static nmo_engine_object_info_box_params_t info_read_box(nmo_engine_block_t *b)
{
    return (nmo_engine_object_info_box_params_t){
        .local = bb_input_int(b, 2, 0) != 0,
        .hierarchical = bb_input_int(b, 3, 0) != 0,
    };
}

static void info_read_box_color(nmo_engine_block_t *b, float color[4])
{
    nmo_engine_block_get_input_value(b, 1, color, 4u * sizeof(float));
}

static bool info_show_normals(nmo_engine_block_t *b, bool faces)
{
    return bb_input_int(b, faces ? 7 : 4, 0) != 0;
}

static nmo_engine_object_info_normals_params_t info_read_normals(nmo_engine_block_t *b, bool faces)
{
    nmo_engine_object_info_normals_params_t params = {.color = {0.0f, 0.0f, 0.0f, 0.0f}};
    nmo_engine_block_get_input_value(b, faces ? 8 : 5, params.color, sizeof(params.color));
    params.size = bb_input_float(b, faces ? 9 : 6, 1.0f);
    params.material = (nmo_object_id_t)bb_local_int(b, faces ? 1 : 0, 0);
    return params;
}

static bool info_show_sphere(nmo_engine_block_t *b)
{
    return bb_input_int(b, 10, 0) != 0;
}

static void info_read_sphere_color(nmo_engine_block_t *b, float color[4])
{
    nmo_engine_block_get_input_value(b, 11, color, 4u * sizeof(float));
}

static float read_marks_depth_bias(nmo_engine_block_t *b)
{
    return bb_input_float(b, 10, 0.2f);
}

static nmo_engine_vertex_sprites_config_t vs_read_config(nmo_engine_block_t *b)
{
    return (nmo_engine_vertex_sprites_config_t){
        .material = (nmo_object_id_t)bb_local_int(b, 1, 0),
        .vertex_color = bb_local_int(b, 3, 0) != 0,
        .vertex_weight = bb_local_int(b, 4, 0) != 0,
    };
}

static float vs_read_size(nmo_engine_block_t *b)
{
    return bb_input_float(b, 1, 1.0f);
}

static bool vs_read_fog(nmo_engine_block_t *b)
{
    return bb_input_int(b, 2, 1) != 0;
}

static nmo_engine_reflection_params_t read_reflection(nmo_engine_block_t *b)
{
    return (nmo_engine_reflection_params_t){
        .group = bb_input_int(b, 0, 1),
        .normal = visuals_input_vector(b, 1, 0.0f, 1.0f, 0.0f),
        .masked = bb_local_int(b, 0, 1) != 0,
    };
}

static nmo_engine_planar_shadow_params_t read_planar_shadow(nmo_engine_block_t *b)
{
    nmo_engine_planar_shadow_params_t params = {
        .masked = bb_local_int(b, 0, 1) != 0,
        .group = bb_input_int(b, 0, 1),
        .light = nmo_engine_block_get_input_object(b, 1),
        .color = {0.0f, 0.0f, 0.0f, 1.0f},
    };
    nmo_engine_block_get_input_value(b, 2, params.color, sizeof(params.color));
    params.normal = visuals_input_vector(b, 3, 0.0f, 1.0f, 0.0f);
    return params;
}

static const nmo_engine_render_effect_callbacks_t callbacks = {
    .screen_filter = read_screen_filter,
    .progress_bar = read_progress_bar,
    .sprite_score = read_sprite_score,
    .background_blur = read_background_blur,
    .curve = read_curve,
    .object_info = {
        .show_box = info_show_box,
        .read_box = info_read_box,
        .read_box_color = info_read_box_color,
        .show_normals = info_show_normals,
        .read_normals = info_read_normals,
        .show_sphere = info_show_sphere,
        .read_sphere_color = info_read_sphere_color,
    },
    .marks_depth_bias = read_marks_depth_bias,
    .vertex_sprites = {
        .read_config = vs_read_config,
        .read_size = vs_read_size,
        .read_fog = vs_read_fog,
    },
    .reflection = read_reflection,
    .planar_shadow = read_planar_shadow,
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

/* These three leaves only enqueue an overlay and emit the corresponding
 * control pulse. None evaluates a parameter operation or writes a value.
 * Keep the off input's priority, including simultaneous on and off. */
static int overlay_flow(nmo_engine_block_t *block, int running)
{
    if (bb_input_active(block, 1)) {
        bb_deactivate_input(block, 1);
        bb_activate_output(block, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(block, 0)) {
        bb_deactivate_input(block, 0);
        bb_activate_output(block, 0);
    }
    return running;
}

static int overlay_continuous(nmo_engine_block_t *block)
{
    return overlay_flow(block, NMO_ENGINE_BR_ACTIVATENEXTFRAME);
}

static int overlay_once(nmo_engine_block_t *block)
{
    return overlay_flow(block, NMO_ENGINE_BR_OK);
}

nmo_status_t nmo_bb_virtools_enable_headless_search(nmo_engine_t *engine)
{
    for (size_t i = 0; i < sizeof(visuals_blocks) / sizeof(visuals_blocks[0]); ++i) {
        const nmo_engine_block_desc_t *desc = &visuals_blocks[i];
        nmo_engine_block_fn fn = desc->function;
        if (fn != visuals_planar_filter && fn != visuals_display_progression_bar &&
            fn != visuals_display_score) continue;
        nmo_status_t status = nmo_engine_register_search_leaf(engine, desc->guid, fn,
            fn == visuals_display_score ? overlay_once : overlay_continuous);
        if (status != NMO_OK) return status;
    }
    return NMO_OK;
}

nmo_status_t bb_virtools_register_visuals(nmo_engine_t *engine)
{
    nmo_status_t status = nmo_engine_render_effects_register(engine, &callbacks);
    if (status != NMO_OK) {
        return status;
    }
    static const bb_intrinsic_t known[] = {
        {visuals_statistics, NMO_ENGINE_INTRINSIC_STATISTICS, BB_LEAF_CAPS},
    };
    return bb_register_intrinsics(engine, visuals_blocks, sizeof(visuals_blocks) / sizeof(visuals_blocks[0]),
                                  known, sizeof(known) / sizeof(known[0]));
}
