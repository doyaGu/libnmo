/** @file addons.c Registration order for BuildingBlocksAddons1. */

#include "../../block_util.h"
#include "addons.h"
#include "engine/sdk/nmo_engine_render_effects.h"

static const nmo_engine_block_desc_t addons_blocks[] = {
    {NMO_GUID_INIT(0x798e26a9, 0x34e4169e), "Movie Load", bb_addons_movie_load, NULL, NULL},
    {NMO_GUID_INIT(0x060a0f8c, 0x09203b5f), "Time Settings", bb_addons_time_settings, NULL, NULL},
    {NMO_GUID_INIT(0x52df323c, 0x39dc1211), "Filter Texture", bb_addons_filter_texture, NULL, NULL},
    {NMO_GUID_INIT(0x53ee4292, 0x7d932bb1), "Blend Textures", bb_addons_blend_textures, NULL, NULL},
    {NMO_GUID_INIT(0x84be2329, 0xaed66ce1), "Combine Texture", bb_addons_combine_texture, NULL, NULL},
    {NMO_GUID_INIT(0x3df93ddc, 0x9c89c141), "Water Texture", bb_addons_water_texture, NULL, NULL},
    {NMO_GUID_INIT(0x0ef6070d, 0x67166889), "Copy Buffer to Texture", bb_addons_copy_buffer_to_texture, NULL, NULL},
    {NMO_GUID_INIT(0x473167b6, 0x48f75a1d), "Pixel Value", bb_addons_pixel_value, bb_addons_pixel_value_callback, NULL},
    {NMO_GUID_INIT(0x250c4d8d, 0x288960d9), "Get Texture Info", bb_addons_get_texture_info, NULL, NULL},
    {NMO_GUID_INIT(0x4a888d94, 0x21ccccfa), "Read Config", bb_addons_read_config, NULL, NULL},
    {NMO_GUID_INIT(0x4a797d94, 0x21ab5cfa), "Write Config", bb_addons_write_config, NULL, NULL},
    {NMO_GUID_INIT(0x18655b3f, 0x68291dc3), "Output To Console", bb_addons_output_to_console, NULL, NULL},
    {NMO_GUID_INIT(0x1b241485, 0x1f572aac), "Hardware Level", bb_addons_hardware_level, NULL, NULL},
    {NMO_GUID_INIT(0xbcfde546, 0xfeefd18b), "Set Listener Properties", bb_addons_set_listener_properties, NULL, NULL},
    {NMO_GUID_INIT(0x3bd73009, 0x7aa01dac), "Set Material Effect", bb_addons_set_material_effect, bb_addons_set_material_effect_callback, NULL},
    {NMO_GUID_INIT(0x6a777fc4, 0x1dc17b23), "Gauge", bb_addons_gauge, NULL, NULL},
    {NMO_GUID_INIT(0x208f0030, 0x652f088e), "Replace Rendering", bb_addons_replace_rendering, NULL, NULL},
    {NMO_GUID_INIT(0x62ea3812, 0x1ed661a6), "Synchro Recorder", bb_addons_synchro_recorder, bb_addons_synchro_recorder_callback, NULL},
    {NMO_GUID_INIT(0x62da29d8, 0x1bbc6234), "Synchro Player", bb_addons_synchro_player, NULL, NULL},
    {NMO_GUID_INIT(0xb0f1ca98, 0xe9dabe5f), "Volumetric Fog", bb_addons_volumetric_fog, NULL, NULL},
    {NMO_GUID_INIT(0x76926718, 0x7ee807d5), "Lens Flare", bb_addons_lens_flare, NULL, NULL},
    {NMO_GUID_INIT(0x60a873c5, 0x51245a67), "ShadowStencil", bb_addons_shadow_stencil, NULL, NULL},
    {NMO_GUID_INIT(0x27b71ada, 0x22191538), "Create Decal", bb_addons_create_decal, NULL, NULL},
    {NMO_GUID_INIT(0x00532d07, 0x1db631cc), "Animation Recorder", bb_addons_animation_recorder, NULL, NULL},
};

nmo_status_t bb_virtools_register_addons(nmo_engine_t *engine)
{
    nmo_status_t status = nmo_engine_register_scene_draw_queue(engine);
    if (status != NMO_OK) return status;
    status = bb_register_blocks(engine, addons_blocks, sizeof(addons_blocks) / sizeof(addons_blocks[0]));
    return status == NMO_OK ? bb_addons_register_lightmap(engine) : status;
}
