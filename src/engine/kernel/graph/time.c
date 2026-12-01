/** @file time.c Native TT timer and elapsed-time formatting. */
#include "time_internal.h"
#include "toolbox.h"

#include <math.h>

static eng_tt_clock_t *stock_tt_clock(void *state)
{
    return state;
}

static const eng_tt_time_interface_t tt_time_interface = {
    .base = {ENG_TT_TIME_MANAGER_GUID},
    .clock = stock_tt_clock,
};

static const eng_manager_desc_t tt_time_manager = {
    .name = "TT Time Manager",
    .guid = ENG_TT_TIME_MANAGER_GUID,
    .state_size = sizeof(eng_tt_clock_t),
    .slot = ENG_MANAGER_SLOT_TT_TIME,
    .service = &tt_time_interface.base,
};

nmo_engine_timer_t *nmo_engine_timer_active(nmo_engine_t *engine)
{
    void *state;
    const eng_tt_time_interface_t *provider = (const eng_tt_time_interface_t *)
        eng_active_manager_interface(engine, (nmo_guid_t)ENG_TT_TIME_MANAGER_GUID, &state);
    return provider != NULL ? provider->clock(state) : NULL;
}


nmo_status_t eng_register_toolbox_timer(nmo_engine_t *engine)
{
    if (eng_manager_slot_state(engine, ENG_MANAGER_SLOT_TT_TIME) == NULL) {
        void *state = NULL;
        nmo_status_t status = eng_add_manager(engine, &tt_time_manager, &state);
        if (status != NMO_OK && status != NMO_ERR_ALREADY_EXISTS) return status;
        ((nmo_engine_timer_t *)state)->running = true;
    }
    return NMO_OK;
}

void nmo_engine_timer_reset(nmo_engine_timer_t *timer)
{
    if (timer != NULL) {
        timer->running = true;
        timer->elapsed = 0.0f;
    }
}

void nmo_engine_timer_set_running(nmo_engine_timer_t *timer, bool running)
{
    if (timer != NULL) timer->running = running;
}

float nmo_engine_timer_step(nmo_engine_timer_t *timer, float delta)
{
    if (timer == NULL) return 0.0f;
    float elapsed = timer->elapsed + delta;
    if (timer->running) timer->elapsed = elapsed;
    return elapsed;
}

float nmo_engine_timer_elapsed(const nmo_engine_timer_t *timer)
{
    return timer != NULL ? timer->elapsed : 0.0f;
}

bool nmo_engine_chronometer_resume(nmo_engine_t *engine)
{
    toolbox_state_t *state = eng_toolbox_state(engine);
    if (state == NULL || !state->chrono_on) return false;
    state->chrono_on = false;
    return true;
}

void nmo_engine_chronometer_pause(nmo_engine_t *engine)
{
    toolbox_state_t *state = eng_toolbox_state(engine);
    if (state != NULL) state->chrono_on = true;
}

void nmo_engine_format_elapsed_time(float time, char text[9])
{
    memcpy(text, "00:00:00", 9);
    if (time < 3600000.0f && time > 0.0f) {
        int64_t ms = (int64_t)time;
        int32_t seconds = (int32_t)(int64_t)((double)(ms - ms % 1000) * 0.001) % 60;
        int32_t minutes = (int32_t)(ms / 60000);
        if (minutes > 59) {
            minutes = 0;
        }
        int32_t centi = (int32_t)(int64_t)((double)(ms % 1000) * 0.1);
        text[0] = (char)('0' + minutes / 10);
        text[1] = (char)('0' + minutes % 10);
        text[3] = (char)('0' + seconds / 10);
        text[4] = (char)('0' + seconds % 10);
        text[6] = (char)('0' + centi / 10);
        text[7] = (char)('0' + centi % 10);
    }
}

/* An input of Time Settings that has a source: its value; else none (the setting stays) */
static bool time_input(nmo_engine_block_t *b, int pos, void *out, size_t size)
{
    return nmo_engine_block_input_source(b, pos) != 0 &&
           nmo_engine_block_get_input_value(b, pos, out, size) == NMO_OK;
}

/*
 * Time Settings (TimeSettings): the time manager's frame and behavior rates,
 * limits, time scale and frame time bounds; an input with no source keeps
 * its setting (the absolute value of each number).
 */
void nmo_engine_block_apply_time_settings(nmo_engine_block_t *b)
{
    nmo_engine_time_settings_t *t = &b->engine->time_settings;
    int32_t frame = 0, behavior = 0, frame_limit = (int32_t)t->frame_rate_limit;
    int32_t behavior_limit = (int32_t)t->behavior_rate_limit;
    float scale = t->time_scale, min_delta = t->min_delta, max_delta = t->max_delta;
    uint32_t frame_option = t->limit_options & 0xF0u;
    bool frame_given = time_input(b, 0, &frame, sizeof(frame));
    time_input(b, 1, &frame_limit, sizeof(frame_limit));
    time_input(b, 2, &scale, sizeof(scale));
    time_input(b, 4, &behavior_limit, sizeof(behavior_limit));
    time_input(b, 5, &min_delta, sizeof(min_delta));
    time_input(b, 6, &max_delta, sizeof(max_delta));
    if (frame_given) {
        frame_option = frame == 1 ? 0x20u : frame == 2 ? 0x10u : 0x40u; /* free, sync, limit */
        if (frame != 1 && frame != 2 && frame_limit != 0) {
            t->frame_rate_limit = fabsf((float)frame_limit);
        }
    }
    t->time_scale = fabsf(scale);
    uint32_t behavior_option = t->limit_options & 0x0Fu;
    if (time_input(b, 3, &behavior, sizeof(behavior))) {
        behavior_option = behavior == 1 ? 0x1u : 0x4u;
        if (behavior != 1 && behavior_limit != 0) {
            t->behavior_rate_limit = fabsf((float)behavior_limit);
        }
    }
    t->limit_options = frame_option | behavior_option;
    if (fabsf(min_delta) > 0.0f) {
        t->min_delta = fabsf(min_delta);
    }
    if (fabsf(max_delta) > 0.0f) {
        t->max_delta = fabsf(max_delta);
    }
}
