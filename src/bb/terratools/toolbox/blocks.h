/** @file blocks.h TT Toolbox adapter helpers and block entry points. */

#ifndef NMO_BB_TT_TOOLBOX_BLOCKS_H
#define NMO_BB_TT_TOOLBOX_BLOCKS_H

#include "../../block_util.h"
#include "core/nmo_math.h"
#include "engine/sdk/nmo_engine_toolbox.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_type_guids.h"

static inline nmo_vector_t toolbox_input_vector(nmo_engine_block_t *block, int pos, float x, float y, float z)
{
    nmo_vector_t value = {x, y, z};
    nmo_engine_block_get_input_value(block, pos, &value, sizeof(value));
    return value;
}

static inline nmo_object_id_t toolbox_entity(nmo_engine_block_t *block, nmo_object_id_t id)
{
    nmo_engine_entity_handle_t handle;
    return nmo_engine_entity_handle(nmo_engine_block_engine(block), id, &handle) ? id : 0;
}

static inline nmo_object_id_t toolbox_target_entity(nmo_engine_block_t *block)
{
    return toolbox_entity(block, nmo_engine_block_target(block));
}

static inline nmo_object_id_t toolbox_input_entity(nmo_engine_block_t *block, int pos)
{
    return toolbox_entity(block, nmo_engine_block_get_input_object(block, pos));
}

int tt_toolbox_joystick_waiter(nmo_engine_block_t *block);
int tt_toolbox_look_at(nmo_engine_block_t *block);
int tt_toolbox_flush_textures(nmo_engine_block_t *block);
int tt_toolbox_restore_initial_condition(nmo_engine_block_t *block);
int tt_toolbox_save_initial_condition(nmo_engine_block_t *block);
int tt_toolbox_key_waiter(nmo_engine_block_t *block);
int tt_toolbox_key_waiter_callback(nmo_engine_block_t *block, uint32_t message);
int tt_toolbox_input_string(nmo_engine_block_t *block);
int tt_toolbox_input_string_callback(nmo_engine_block_t *block, uint32_t message);
int tt_toolbox_create_font_ex(nmo_engine_block_t *block);
int tt_toolbox_test_for_joystick(nmo_engine_block_t *block);
int tt_toolbox_joystick_vector_mapper(nmo_engine_block_t *block);
int tt_toolbox_linear_volume(nmo_engine_block_t *block);
int tt_toolbox_reflection_mapping(nmo_engine_block_t *block);
int tt_toolbox_preload_textures(nmo_engine_block_t *block);
int tt_toolbox_debug(nmo_engine_block_t *block);
int tt_toolbox_debug_on(nmo_engine_block_t *block);
int tt_toolbox_get_environment_variable(nmo_engine_block_t *block);
int tt_toolbox_get_current_directory(nmo_engine_block_t *block);
int tt_toolbox_replace_path(nmo_engine_block_t *block);
int tt_toolbox_set_mip_mapping(nmo_engine_block_t *block);
int tt_toolbox_texture_info(nmo_engine_block_t *block);
int tt_toolbox_set_2d_sprite(nmo_engine_block_t *block);
int tt_toolbox_operation_system(nmo_engine_block_t *block);
int tt_toolbox_get_memory_status(nmo_engine_block_t *block);
int tt_toolbox_timer(nmo_engine_block_t *block);
int tt_toolbox_split_string(nmo_engine_block_t *block);
int tt_toolbox_push_button2(nmo_engine_block_t *block);
int tt_toolbox_counter(nmo_engine_block_t *block);
int tt_toolbox_convert_pixel_homogen(nmo_engine_block_t *block);
int tt_toolbox_scaleable_proximity(nmo_engine_block_t *block);
int tt_toolbox_convert_box(nmo_engine_block_t *block);
int tt_toolbox_find_substring(nmo_engine_block_t *block);
int tt_toolbox_get_full_angle(nmo_engine_block_t *block);
int tt_toolbox_get_group_bounding_box(nmo_engine_block_t *block);
int tt_toolbox_get_z_order(nmo_engine_block_t *block);
int tt_toolbox_show_vector(nmo_engine_block_t *block);
int tt_toolbox_chrono(nmo_engine_block_t *block);
int tt_toolbox_search_row(nmo_engine_block_t *block);
int tt_toolbox_children_iterator(nmo_engine_block_t *block);
int tt_toolbox_convert_time_to_string(nmo_engine_block_t *block);
int tt_toolbox_parameter_mapper(nmo_engine_block_t *block);
int tt_toolbox_is_object_active(nmo_engine_block_t *block);
int tt_toolbox_is_script_active(nmo_engine_block_t *block);
int tt_toolbox_is_object_visible(nmo_engine_block_t *block);
int tt_toolbox_activate_object(nmo_engine_block_t *block);
int tt_toolbox_restore_dynamic_ic(nmo_engine_block_t *block);
int tt_toolbox_replace_input_parameter(nmo_engine_block_t *block);
int tt_toolbox_write_back(nmo_engine_block_t *block);
int tt_toolbox_key_switch(nmo_engine_block_t *block);
int tt_toolbox_get_time(nmo_engine_block_t *block);
int tt_toolbox_debug_off(nmo_engine_block_t *block);
int tt_toolbox_get_curve_point(nmo_engine_block_t *block);
int tt_toolbox_get_nearest_curve_position(nmo_engine_block_t *block);
int tt_toolbox_bounding_sphere_intersection(nmo_engine_block_t *block);
int tt_toolbox_check_curve_collision(nmo_engine_block_t *block);
int tt_toolbox_homing_missile(nmo_engine_block_t *block);
int tt_toolbox_follow_camera(nmo_engine_block_t *block);
int tt_toolbox_follow_camera_callback(nmo_engine_block_t *block, uint32_t message);
int tt_toolbox_generate_plane(nmo_engine_block_t *block);
int tt_toolbox_high_map_meshform(nmo_engine_block_t *block);
int tt_toolbox_magnet_mesh_form(nmo_engine_block_t *block);
int tt_toolbox_magnet_mesh_form_callback(nmo_engine_block_t *block, uint32_t message);
int tt_toolbox_sinus_meshdeform(nmo_engine_block_t *block);
int tt_toolbox_sinus_meshdeform_callback(nmo_engine_block_t *block, uint32_t message);
int tt_toolbox_pms_meshdeform(nmo_engine_block_t *block);
int tt_toolbox_pms_meshdeform_callback(nmo_engine_block_t *block, uint32_t message);
int tt_toolbox_ripple_wave(nmo_engine_block_t *block);
int tt_toolbox_ripple_wave_callback(nmo_engine_block_t *block, uint32_t message);
int tt_toolbox_set_mapping(nmo_engine_block_t *block);
int tt_toolbox_refraction_mapping(nmo_engine_block_t *block);
int tt_toolbox_bump_map(nmo_engine_block_t *block);
int tt_toolbox_cel_shading(nmo_engine_block_t *block);
int tt_toolbox_aniso_mapping(nmo_engine_block_t *block);
int tt_toolbox_aniso_mapping_callback(nmo_engine_block_t *block, uint32_t message);
int tt_toolbox_list_all_current_used_textures(nmo_engine_block_t *block);
int tt_toolbox_save_alpha(nmo_engine_block_t *block);
int tt_toolbox_set_material_values(nmo_engine_block_t *block);
int tt_toolbox_set_fsaa(nmo_engine_block_t *block);
int tt_toolbox_view_frustum_clipping(nmo_engine_block_t *block);
int tt_toolbox_view_frustum_clipping_callback(nmo_engine_block_t *block, uint32_t message);
int tt_toolbox_bitmap_font(nmo_engine_block_t *block);
int tt_toolbox_sky_around(nmo_engine_block_t *block);
int tt_toolbox_sky_around_callback(nmo_engine_block_t *block, uint32_t message);
int tt_toolbox_shadow_plane(nmo_engine_block_t *block);
int tt_toolbox_shadow_mapping(nmo_engine_block_t *block);
int tt_toolbox_shadow_mapping_callback(nmo_engine_block_t *block, uint32_t message);
int tt_toolbox_lens_flare(nmo_engine_block_t *block);
int tt_toolbox_lens_flare_callback(nmo_engine_block_t *block, uint32_t message);
int tt_toolbox_scene_stencil_shadow(nmo_engine_block_t *block);
int tt_toolbox_push_button(nmo_engine_block_t *block);
int tt_toolbox_motor_sound(nmo_engine_block_t *block);
int tt_toolbox_motor_sound_callback(nmo_engine_block_t *block, uint32_t message);
int tt_toolbox_load_motor_settings(nmo_engine_block_t *block);
int tt_toolbox_set_2d_sprite_old(nmo_engine_block_t *block);
int tt_toolbox_set_3d_sprite(nmo_engine_block_t *block);
int tt_toolbox_get_uv_2d_sprite(nmo_engine_block_t *block);
int tt_toolbox_font_coordinates_to_data_array(nmo_engine_block_t *block);
int tt_toolbox_switch_on_layer(nmo_engine_block_t *block);
int tt_toolbox_copy_file(nmo_engine_block_t *block);
int tt_toolbox_set_current_directory(nmo_engine_block_t *block);
int tt_toolbox_create_directory(nmo_engine_block_t *block);
int tt_toolbox_exist_file(nmo_engine_block_t *block);
int tt_toolbox_delete_file(nmo_engine_block_t *block);
int tt_toolbox_remove_directory(nmo_engine_block_t *block);
int tt_toolbox_list_dir(nmo_engine_block_t *block);
int tt_toolbox_get_file_name_from_path(nmo_engine_block_t *block);
int tt_toolbox_set_dynamic_position(nmo_engine_block_t *block);

#endif /* NMO_BB_TT_TOOLBOX_BLOCKS_H */
