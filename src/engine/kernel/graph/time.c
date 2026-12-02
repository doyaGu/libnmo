/** @file time.c Runtime time-manager settings helper. */
#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_time.h"

#include <math.h>

void nmo_engine_apply_time_settings(nmo_engine_t *engine,
                                    const nmo_engine_time_settings_update_t *update)
{
    if (engine == NULL || update == NULL) return;
    nmo_engine_time_settings_t *t = &engine->time_settings;
    int32_t frame_limit = update->has_frame_limit ? update->frame_limit : (int32_t)t->frame_rate_limit;
    int32_t behavior_limit = update->has_behavior_limit ? update->behavior_limit : (int32_t)t->behavior_rate_limit;
    float scale = update->has_time_scale ? update->time_scale : t->time_scale;
    float min_delta = update->has_min_delta ? update->min_delta : t->min_delta;
    float max_delta = update->has_max_delta ? update->max_delta : t->max_delta;
    uint32_t frame_option = t->limit_options & 0xF0u;
    if (update->has_frame) {
        frame_option = update->frame == 1 ? 0x20u : update->frame == 2 ? 0x10u : 0x40u;
        if (update->frame != 1 && update->frame != 2 && frame_limit != 0) {
            t->frame_rate_limit = fabsf((float)frame_limit);
        }
    }
    t->time_scale = fabsf(scale);
    uint32_t behavior_option = t->limit_options & 0x0Fu;
    if (update->has_behavior) {
        behavior_option = update->behavior == 1 ? 0x1u : 0x4u;
        if (update->behavior != 1 && behavior_limit != 0) {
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
