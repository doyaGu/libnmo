/** @file lightmap.c Lightmap and Static Lightmap building blocks. */

#include "../../block_util.h"
#include "addons.h"
#include "engine/sdk/nmo_engine_lightmap.h"

#include <math.h>

/* Read the bake settings before evaluating the groups. */
static void bake_lightmap(nmo_engine_block_t *block, int time_setting)
{
    float units = bb_input_float(block, 3, 4.0f);
    int32_t supersample = bb_input_int(block, 4, 1);
    int32_t blur = bb_input_int(block, 5, 0);
    float threshold = cosf(bb_input_float(block, 6, 0.5f));
    nmo_engine_block_bake_lightmap(block, units, threshold, supersample, blur);
    if (bb_local_int(block, time_setting, 1) != 0) {
        /* The time manager reports the same frame time before and after baking. */
        nmo_engine_console_write(nmo_engine_block_engine(block), "Time : 0.000000", false);
    }
}

static int bb_lightmap(nmo_engine_block_t *block)
{
    bool prepared = nmo_engine_block_prepare_lightmap(block);
    if (bb_input_active(block, 2)) {
        bb_deactivate_input(block, 2);
        bb_activate_output(block, 2);
        if (prepared) bake_lightmap(block, 4);
    }
    if (bb_input_active(block, 1)) {
        bb_deactivate_input(block, 1);
        bb_activate_output(block, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(block, 0)) {
        bb_deactivate_input(block, 0);
        bb_activate_output(block, 0);
    }
    if (prepared) nmo_engine_block_draw_lightmap(block, bb_local_int(block, 3, 0) != 0, 7);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static int cb_lightmap(nmo_engine_block_t *block, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD) nmo_engine_block_load_lightmap(block, 1);
    return NMO_ENGINE_BR_OK;
}

static int bb_static_lightmap(nmo_engine_block_t *block)
{
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    if (nmo_engine_block_prepare_lightmap(block)) {
        bake_lightmap(block, 1);
        nmo_engine_block_materialize_lightmap(block);
    }
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t lightmap_blocks[] = {
    {NMO_GUID_INIT(0x4a797d21, 0x214d37f9), "Lightmap", bb_lightmap, cb_lightmap, NULL},
    {NMO_GUID_INIT(0x4a797d21, 0x214d37fa), "Static Lightmap", bb_static_lightmap, NULL, NULL},
};

nmo_status_t bb_addons_register_lightmap(nmo_engine_t *engine)
{
    nmo_status_t status = nmo_engine_register_lightmap_manager(engine);
    if (status != NMO_OK) return status;
    return bb_register_blocks(engine, lightmap_blocks, sizeof(lightmap_blocks) / sizeof(lightmap_blocks[0]));
}
