/** @file time.c TT Toolbox time blocks. */

#include "blocks.h"
#include "engine/sdk/nmo_engine_time.h"

/*
 * TT_Timer: the TT Time Manager's time, which every running timer advances
 * by the frame time (On/Reset and Off restart it, Pause and Play stop and
 * resume it), in Elapsed Time.
 */
int tt_toolbox_timer(nmo_engine_block_t *b)
{
    nmo_engine_timer_t *clock = nmo_engine_timer_active(nmo_engine_block_engine(b));
    if (clock == NULL) return NMO_ENGINE_BR_OWNERERROR;
    if (bb_input_active(b, 0)) {
        nmo_engine_timer_reset(clock);
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    if (bb_input_active(b, 1)) {
        nmo_engine_timer_set_running(clock, false);
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    if (bb_input_active(b, 2)) {
        nmo_engine_timer_set_running(clock, true);
        bb_deactivate_input(b, 2);
        bb_activate_output(b, 2);
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    if (bb_input_active(b, 3)) {
        nmo_engine_timer_reset(clock);
        bb_deactivate_input(b, 3);
        bb_activate_output(b, 3);
        return NMO_ENGINE_BR_OK;
    }
    float delta = nmo_engine_block_delta_time(b);
    float elapsed = nmo_engine_timer_step(clock, delta);
    nmo_engine_block_set_output_value(b, 0, &elapsed, sizeof(elapsed));
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/*
 * TT_Chrono: the Elapsed Time counted each frame from On (from 0), held at
 * Stop; as in the DLL, one flag for every chronometer: On after a Stop
 * resumes instead of restarting.
 */
int tt_toolbox_chrono(nmo_engine_block_t *b)
{
    float elapsed = 0.0f;
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        if (nmo_engine_chronometer_resume(nmo_engine_block_engine(b))) {
            return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
        }
        bb_set_output_float(b, 0, elapsed);
    }
    if (bb_input_active(b, 2)) {
        bb_deactivate_input(b, 2);
        bb_activate_output(b, 2);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        nmo_engine_chronometer_pause(nmo_engine_block_engine(b));
        return NMO_ENGINE_BR_OK;
    }
    elapsed = bb_output_float(b, 0) + nmo_engine_block_raw_delta_time(b);
    bb_set_output_float(b, 0, elapsed);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* TT ConvertTimeToString: "MM:SS:CC" of a time under an hour, else "00:00:00" */
int tt_toolbox_convert_time_to_string(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    float time = bb_input_float(b, 0, 0.0f);
    char text[9];
    nmo_engine_format_elapsed_time(time, text);
    nmo_engine_block_set_output_value(b, 0, text, sizeof(text));
    return NMO_ENGINE_BR_OK;
}

/* TT_GetTime: the TT Time Manager's time */
int tt_toolbox_get_time(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    const nmo_engine_timer_t *clock = nmo_engine_timer_active(nmo_engine_block_engine(b));
    bb_set_output_float(b, 0, nmo_engine_timer_elapsed(clock));
    return NMO_ENGINE_BR_OK;
}
