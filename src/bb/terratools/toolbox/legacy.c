/** @file legacy.c Toolbox blocks formerly registered by the Virtools pack. */

#include "../../toolbox_registration.h"
#include "blocks.h"
#include "engine/sdk/nmo_engine_font.h"

static const nmo_engine_block_desc_t toolbox_legacy_blocks[] = {
    {NMO_GUID_INIT(0x3d4861f8, 0x2861703d), "TT LookAt", tt_toolbox_look_at, NULL, NULL},
    {NMO_GUID_INIT(0x734f73b4, 0x01fc79ac), "TT_FlushTextures", tt_toolbox_flush_textures, NULL, NULL},
    {NMO_GUID_INIT(0x7e0f2f58, 0x232d3109), "TT Restore IC", tt_toolbox_restore_initial_condition, NULL, NULL},
    {NMO_GUID_INIT(0x30362f34, 0x1935316f), "TT Save IC", tt_toolbox_save_initial_condition, NULL, NULL},
    {NMO_GUID_INIT(0x52fd6294, 0x612f51a5), "TT InputString", tt_toolbox_input_string,
     tt_toolbox_input_string_callback, NULL},
    {NMO_GUID_INIT(0x2ffb3ef0, 0x21807ae3), "TT_Key Waiter", tt_toolbox_key_waiter,
     tt_toolbox_key_waiter_callback, NULL},
    {NMO_GUID_INIT(0x260e4eb0, 0x0e256b90), "TT_CreateFontEx", tt_toolbox_create_font_ex, NULL, NULL},
};

nmo_status_t bb_tt_register_legacy_toolbox(nmo_engine_t *engine)
{
    nmo_status_t status = nmo_engine_font_manager_register(engine);
    if (status != NMO_OK) return status;
    return bb_register_blocks(engine, toolbox_legacy_blocks,
        sizeof(toolbox_legacy_blocks) / sizeof(toolbox_legacy_blocks[0]));
}
