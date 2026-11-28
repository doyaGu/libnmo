/** @file overlays.c Visuals blocks for screen overlays. */

#include "visuals.h"

int visuals_planar_filter(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        nmo_engine_block_show_filter(b, false);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        nmo_engine_block_show_filter(b, true);
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, 0, 0);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int visuals_planar_filter_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_RESET || message == NMO_ENGINE_MSG_PAUSE ||
        message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        nmo_engine_block_show_filter(b, false);
    } else if ((message == NMO_ENGINE_MSG_ACTIVATESCRIPT || message == NMO_ENGINE_MSG_RESUME) &&
               nmo_engine_behavior_is_active(nmo_engine_block_engine(b), nmo_engine_block_id(b)) &&
               nmo_engine_parent_script_is_active(nmo_engine_block_engine(b), nmo_engine_block_id(b))) {
        nmo_engine_block_show_filter(b, true);
    }
    return NMO_ENGINE_BR_OK;
}

static int on_off_drawn(nmo_engine_block_t *b, void (*show)(nmo_engine_block_t *, bool), int active_local, int result)
{
    if (bb_input_active(b, 1)) {
        show(b, false);
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        int32_t active = 0;
        nmo_engine_block_get_local_value(b, active_local, &active, sizeof(active));
        if (active != 0) {
            show(b, true);
            nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, 0, 0);
        }
        bb_activate_output(b, 0);
        bb_deactivate_input(b, 0);
    }
    return result;
}

int visuals_display_progression_bar(nmo_engine_block_t *b)
{
    return on_off_drawn(b, nmo_engine_block_show_progress, 2, NMO_ENGINE_BR_ACTIVATENEXTFRAME);
}

int visuals_display_progression_bar_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_RESET || message == NMO_ENGINE_MSG_PAUSE ||
        message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        nmo_engine_block_show_progress(b, false);
    } else if ((message == NMO_ENGINE_MSG_RESUME || message == NMO_ENGINE_MSG_ACTIVATESCRIPT) &&
               nmo_engine_behavior_is_active(nmo_engine_block_engine(b), nmo_engine_block_id(b))) {
        nmo_engine_block_show_progress(b, true);
    }
    return NMO_ENGINE_BR_OK;
}

int visuals_display_score(nmo_engine_block_t *b)
{
    return on_off_drawn(b, nmo_engine_block_show_score, 10, NMO_ENGINE_BR_OK);
}

int visuals_display_score_callback(nmo_engine_block_t *b, uint32_t message)
{
    int32_t active = 0;
    nmo_engine_block_get_local_value(b, 10, &active, sizeof(active));
    if (message == NMO_ENGINE_MSG_DEACTIVATESCRIPT && active != 0) {
        nmo_engine_block_show_score(b, false);
    } else if (message == NMO_ENGINE_MSG_ACTIVATESCRIPT && active != 0) {
        nmo_engine_block_show_score(b, true);
    }
    return NMO_ENGINE_BR_OK;
}

int visuals_global_blur(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        nmo_engine_block_show_background_blur(b, false);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        nmo_engine_block_show_background_blur(b, true);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int visuals_global_blur_callback(nmo_engine_block_t *b, uint32_t message)
{
    bool active = nmo_engine_behavior_is_active(nmo_engine_block_engine(b), nmo_engine_block_id(b)); /* IsActive */
    if ((message == NMO_ENGINE_MSG_PAUSE || message == NMO_ENGINE_MSG_RESET ||
         message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) && active) {
        nmo_engine_block_show_background_blur(b, false);
    } else if ((message == NMO_ENGINE_MSG_RESUME || message == NMO_ENGINE_MSG_ACTIVATESCRIPT) && active) {
        nmo_engine_block_show_background_blur(b, true);
    }
    return NMO_ENGINE_BR_OK;
}
