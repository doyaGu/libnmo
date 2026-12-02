/** @file addons.h BuildingBlocksAddons1 execution and lifecycle entry points. */

#ifndef NMO_BB_VIRTOOLS_ADDONS_H
#define NMO_BB_VIRTOOLS_ADDONS_H

#include "engine/sdk/nmo_engine_block.h"

nmo_status_t bb_addons_register_lightmap(nmo_engine_t *engine);

int bb_addons_movie_load(nmo_engine_block_t *b);
int bb_addons_filter_texture(nmo_engine_block_t *b);
int bb_addons_blend_textures(nmo_engine_block_t *b);
int bb_addons_combine_texture(nmo_engine_block_t *b);
int bb_addons_water_texture(nmo_engine_block_t *b);
int bb_addons_copy_buffer_to_texture(nmo_engine_block_t *b);
int bb_addons_pixel_value_callback(nmo_engine_block_t *b, uint32_t message);
int bb_addons_pixel_value(nmo_engine_block_t *b);
int bb_addons_get_texture_info(nmo_engine_block_t *b);
int bb_addons_time_settings(nmo_engine_block_t *b);
int bb_addons_read_config(nmo_engine_block_t *b);
int bb_addons_write_config(nmo_engine_block_t *b);
int bb_addons_output_to_console(nmo_engine_block_t *b);
int bb_addons_hardware_level(nmo_engine_block_t *b);
int bb_addons_set_listener_properties(nmo_engine_block_t *b);
int bb_addons_set_material_effect_callback(nmo_engine_block_t *b, uint32_t message);
int bb_addons_set_material_effect(nmo_engine_block_t *b);
int bb_addons_gauge(nmo_engine_block_t *b);
int bb_addons_replace_rendering(nmo_engine_block_t *b);
int bb_addons_volumetric_fog(nmo_engine_block_t *b);
int bb_addons_lens_flare(nmo_engine_block_t *b);
int bb_addons_shadow_stencil(nmo_engine_block_t *b);
int bb_addons_create_decal(nmo_engine_block_t *b);
int bb_addons_synchro_recorder(nmo_engine_block_t *b);
int bb_addons_synchro_recorder_callback(nmo_engine_block_t *b, uint32_t message);
int bb_addons_synchro_player(nmo_engine_block_t *b);
int bb_addons_animation_recorder(nmo_engine_block_t *block);

#endif /* NMO_BB_VIRTOOLS_ADDONS_H */
