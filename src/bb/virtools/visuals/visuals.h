/** @file visuals.h Shared helpers and entry points for Visuals.dll. */

#ifndef NMO_BB_VIRTOOLS_VISUALS_H
#define NMO_BB_VIRTOOLS_VISUALS_H

#include "../../block_util.h"
#include "core/nmo_color.h"
#include "engine/sdk/nmo_engine_bitmap.h"
#include "engine/sdk/nmo_engine_camera.h"
#include "engine/sdk/nmo_engine_object.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "engine/sdk/nmo_engine_render_effects.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_type_guids.h"

static inline bool visuals_is_entity(nmo_engine_block_t *block, nmo_object_id_t id)
{
    nmo_engine_entity_handle_t handle;
    return nmo_engine_entity_handle(nmo_engine_block_engine(block), id, &handle);
}

static inline nmo_vector_t visuals_input_vector(nmo_engine_block_t *block, int pin, float x, float y, float z)
{
    nmo_vector_t value = {x, y, z};
    nmo_engine_block_get_input_value(block, pin, &value, sizeof(value));
    return value;
}

static inline uint32_t visuals_fixed_color(const float rgba[4])
{
    const nmo_color_t color = {rgba[0], rgba[1], rgba[2], rgba[3]};
    return nmo_color_to_argb32_fixed(&color);
}

static inline uint32_t visuals_truncated_color(const float rgba[4])
{
    const nmo_color_t color = {rgba[0], rgba[1], rgba[2], rgba[3]};
    return nmo_color_to_argb32_truncated(&color);
}

nmo_status_t bb_virtools_register_visuals(nmo_engine_t *engine);

int visuals_display_progression_bar(nmo_engine_block_t *b);
int visuals_display_score(nmo_engine_block_t *b);
int visuals_global_blur(nmo_engine_block_t *b);
int visuals_planar_filter(nmo_engine_block_t *b);
int visuals_display_progression_bar_callback(nmo_engine_block_t *b, uint32_t message);
int visuals_display_score_callback(nmo_engine_block_t *b, uint32_t message);
int visuals_global_blur_callback(nmo_engine_block_t *b, uint32_t message);
int visuals_planar_filter_callback(nmo_engine_block_t *b, uint32_t message);
int visuals_render_curve(nmo_engine_block_t *b);
int visuals_show_object_information(nmo_engine_block_t *b);
int visuals_blink(nmo_engine_block_t *b);
int visuals_change_sprite_slot(nmo_engine_block_t *b);
int visuals_edit_2d_entity(nmo_engine_block_t *b);
int visuals_hide(nmo_engine_block_t *b);
int visuals_hide_2d(nmo_engine_block_t *b);
int visuals_hide_hierarchy(nmo_engine_block_t *b);
int visuals_make_transparent(nmo_engine_block_t *b);
int visuals_set_2d_material(nmo_engine_block_t *b);
int visuals_set_2d_parent(nmo_engine_block_t *b);
int visuals_set_2d_position(nmo_engine_block_t *b);
int visuals_set_3dsprite_mode(nmo_engine_block_t *b);
int visuals_set_color_key_2d(nmo_engine_block_t *b);
int visuals_set_rectangles(nmo_engine_block_t *b);
int visuals_set_render_options(nmo_engine_block_t *b);
int visuals_set_render_order(nmo_engine_block_t *b);
int visuals_set_z_buffer(nmo_engine_block_t *b);
int visuals_show(nmo_engine_block_t *b);
int visuals_show_2d(nmo_engine_block_t *b);
int visuals_sprite_multi_angle(nmo_engine_block_t *b);
int visuals_sprite_multi_angle_callback(nmo_engine_block_t *b, uint32_t message);
int visuals_use_z_information_callback(nmo_engine_block_t *b, uint32_t message);
int visuals_fps(nmo_engine_block_t *b);
int visuals_show_mouse_cursor(nmo_engine_block_t *b);
int visuals_statistics(nmo_engine_block_t *b);
int visuals_statistics_callback(nmo_engine_block_t *b, uint32_t message);
int visuals_mark_system(nmo_engine_block_t *b);
int visuals_motion_blur(nmo_engine_block_t *b);
int visuals_simple_shadow(nmo_engine_block_t *b);
int visuals_solid_trail(nmo_engine_block_t *b);
int visuals_vertex_render(nmo_engine_block_t *b);
int visuals_mark_system_callback(nmo_engine_block_t *b, uint32_t message);
int visuals_motion_blur_callback(nmo_engine_block_t *b, uint32_t message);
int visuals_simple_shadow_callback(nmo_engine_block_t *b, uint32_t message);
int visuals_solid_trail_callback(nmo_engine_block_t *b, uint32_t message);
int visuals_vertex_render_callback(nmo_engine_block_t *b, uint32_t message);
int visuals_planar_reflection(nmo_engine_block_t *b);
int visuals_planar_shadow(nmo_engine_block_t *b);
int visuals_shadow_caster(nmo_engine_block_t *b);
int visuals_texture_render(nmo_engine_block_t *b);
int visuals_shadow_caster_callback(nmo_engine_block_t *b, uint32_t message);
int visuals_texture_render_callback(nmo_engine_block_t *b, uint32_t message);

#endif /* NMO_BB_VIRTOOLS_VISUALS_H */
