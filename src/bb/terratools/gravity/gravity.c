/** @file gravity.c TT_Gravity_RT.dll registration. */

#include "engine/sdk/nmo_engine_mesh.h"
#include "gravity.h"
#include "engine/sdk/nmo_engine_scene_effects.h"

static const nmo_engine_block_desc_t gravity_blocks[] = {
    {NMO_GUID_INIT(0x30fa6a70, 0x3b3f728a), "TT_GetSoundProperties", tt_gravity_get_sound_properties, NULL,
     NULL},
    {NMO_GUID_INIT(0x36691920, 0x3b261630), "TT Sky", tt_gravity_sky, tt_gravity_sky_callback, NULL},
    {NMO_GUID_INIT(0x51bd5521, 0x672c67bf), "TT SpeedOMeter", tt_gravity_speedometer, NULL, NULL},
    {NMO_GUID_INIT(0x009c1208, 0x3a8d779e), "TT_TextureSine", tt_gravity_texture_sine, NMO_ENGINE_MESH_RESERVE_TARGET, NULL},
    {NMO_GUID_INIT(0x38571b61, 0x64cd2174), "TT ProximityVolumeControl", tt_gravity_proximity_volume_control,
     NULL, NULL},
    {NMO_GUID_INIT(0x7f0517c2, 0x52cc76bb), "TT Simple Shadow", tt_gravity_simple_shadow, tt_gravity_simple_shadow_callback,
     NULL},
    {NMO_GUID_INIT(0x36106bd9, 0x51813906), "TT Extra", tt_gravity_extra, tt_gravity_extra_callback, NULL},
    {NMO_GUID_INIT(0x452816af, 0x681a3a81), "TT RealShadowMapping", tt_gravity_real_shadow_mapping,
     tt_gravity_real_shadow_mapping_callback, NULL},
};

nmo_status_t bb_tt_register_gravity(nmo_engine_t *engine)
{
    nmo_status_t status = nmo_engine_scene_effects_register(engine);
    if (status != NMO_OK) {
        return status;
    }
    return bb_register_blocks(engine, gravity_blocks, sizeof(gravity_blocks) / sizeof(gravity_blocks[0]));
}
