/** @file sounds.c Registration for Sounds.dll and the legacy CD Player. */

#include "../../block_util.h"
#include "sounds.h"

/* Consume the CD controls as when the native CD audio device fails to open. */
static int bb_cd_player(nmo_engine_block_t *block)
{
    for (int i = 0; i < 3; ++i) {
        if (bb_input_active(block, i)) bb_deactivate_input(block, i);
    }
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t cd_blocks[] = {
    {NMO_GUID_INIT(0x3dec4ae1, 0x72ae2cd6), "CD Player", bb_cd_player, NULL, NULL},
};

nmo_status_t bb_virtools_register_sounds(nmo_engine_t *engine)
{
    nmo_status_t status = bb_virtools_register_sound_playback(engine);
    if (status == NMO_OK) status = bb_virtools_register_sound_placement(engine);
    if (status == NMO_OK) status = bb_virtools_register_sound_manager(engine);
    if (status == NMO_OK) {
        status = bb_register_blocks(engine, cd_blocks, sizeof(cd_blocks) / sizeof(cd_blocks[0]));
    }
    if (status == NMO_OK) status = bb_virtools_configure_sound_callbacks(engine);
    return status;
}
