/** @file statistics.c Visuals blocks for frame statistics and the cursor. */

#include "visuals.h"

int visuals_statistics_callback(nmo_engine_block_t *b, uint32_t message)
{
    (void)message;
    nmo_engine_block_enable_output_parameter(b, 0, bb_local_int(b, 0, 1) != 0);
    const int widths[] = {8, 5, 5};
    int output = 1;
    for (int group = 0; group < 3; group++) {
        int32_t flags = bb_local_int(b, group + 1, (1 << widths[group]) - 1);
        for (int bit = 0; bit < widths[group]; bit++) {
            nmo_engine_block_enable_output_parameter(b, output++, (flags & (1 << bit)) != 0);
        }
    }
    return NMO_ENGINE_BR_OK;
}

int visuals_statistics(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        nmo_engine_render_profile(engine, true);
    } else if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        nmo_engine_render_profile(engine, false);
        return NMO_ENGINE_BR_OK;
    }
    const nmo_engine_behavior_statistics_t stats = nmo_engine_behavior_statistics(engine);
    int32_t flags = 1;
    nmo_engine_block_get_local_value(b, 0, &flags, sizeof(flags));
    if (flags != 0) {
        float fps = 1000.0f / stats.frame_time;
        nmo_engine_block_set_output_value(b, 0, &fps, sizeof(fps));
    }
    /* General Time: interface, then processing, rendering, parametric operations,
       animation, IK, total behavior and behavior code time */
    flags = 0xFF;
    nmo_engine_block_get_local_value(b, 1, &flags, sizeof(flags));
    for (int i = 0; i < 8; i++) {
        if ((flags & (1 << i)) != 0) {
            float time = i == 0 ? stats.frame_time : 0.0f;
            nmo_engine_block_set_output_value(b, 1 + i, &time, sizeof(time));
        }
    }
    flags = 0x1F;
    nmo_engine_block_get_local_value(b, 2, &flags, sizeof(flags));
    const int32_t behavioral[5] = {stats.active_objects_executed, stats.behaviors_executed,
                                   stats.building_blocks_executed, stats.links_parsed,
                                   stats.links_delayed};
    for (int i = 0; i < 5; i++) {
        if ((flags & (1 << i)) != 0) {
            nmo_engine_block_set_output_value(b, 9 + i, &behavioral[i], sizeof(behavioral[i]));
        }
    }
    flags = 0x1F;
    nmo_engine_block_get_local_value(b, 3, &flags, sizeof(flags));
    for (int i = 0; i < 5; i++) {
        if ((flags & (1 << i)) != 0) {
            const int32_t none = 0;
            nmo_engine_block_set_output_value(b, 14 + i, &none, sizeof(none));
        }
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int visuals_fps(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    float fps = 1000.0f / nmo_engine_block_delta_time(b);
    nmo_engine_block_set_output_value(b, 0, &fps, sizeof(fps));
    return NMO_ENGINE_BR_OK;
}

int visuals_show_mouse_cursor(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_set_cursor_hidden(nmo_engine_block_engine(b), bb_input_int(b, 0, 0) == 0);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, 0, 0);
    return NMO_ENGINE_BR_OK;
}
