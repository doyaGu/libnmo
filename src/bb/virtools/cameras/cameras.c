/**
 * @file cameras.c
 * @brief Camera Color Filter and Cameras.dll registration.
 */

#include "../../block_util.h"
#include "cameras.h"

#include "core/nmo_color.h"
#include "engine/sdk/nmo_engine_overlay.h"

static nmo_engine_view_tint_t read_camera_filter(nmo_engine_block_t *block)
{
    nmo_color_t color = {1.0f, 0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_input_value(block, 0, &color, sizeof(color));
    float density = bb_input_float(block, 1, 20.0f);
    bool additive = bb_input_int(block, 2, 0) == 0;
    if (additive) {
        color.r *= density;
        color.g *= density;
        color.b *= density;
        color.a = 1.0f;
    } else {
        color.a = density;
    }
    return (nmo_engine_view_tint_t){.argb = nmo_color_to_argb32_truncated(&color), .additive = additive};
}

static int bb_camera_color_filter(nmo_engine_block_t *block)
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
    nmo_engine_block_queue_view_tint(block, read_camera_filter);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static const nmo_engine_block_desc_t camera_filter_blocks[] = {
    {NMO_GUID_INIT(0x00cd010b, 0x00dd010b), "Camera Color Filter", bb_camera_color_filter, NULL, NULL},
};

nmo_status_t bb_virtools_register_cameras(nmo_engine_t *engine)
{
    nmo_status_t status = nmo_engine_view_tints_register(engine);
    if (status == NMO_OK) status = bb_virtools_register_camera_settings(engine);
    if (status == NMO_OK) status = bb_virtools_register_camera_orbit(engine);
    if (status == NMO_OK) {
        status = bb_register_blocks(engine, camera_filter_blocks,
            sizeof(camera_filter_blocks) / sizeof(camera_filter_blocks[0]));
    }
    return status;
}
