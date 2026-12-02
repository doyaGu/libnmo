/** @file toolbox_manager.h TT Toolbox and TT Time Manager state and runtime helpers. */

#ifndef NMO_BB_TT_TOOLBOX_MANAGER_H
#define NMO_BB_TT_TOOLBOX_MANAGER_H

#include "engine/nmo_engine.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"

#define TT_TIME_MANAGER_GUID_INIT NMO_GUID_INIT(0x60632e28, 0x7d3b3c7d)
#define TT_TIME_MANAGER_GUID NMO_GUID(0x60632e28, 0x7d3b3c7d)

typedef struct tt_clock {
    float elapsed;
    bool running;
} tt_clock_t;

typedef struct tt_time_service {
    nmo_engine_manager_service_t base;
    tt_clock_t *(*clock)(void *state);
} tt_time_service_t;

typedef struct tt_motor_band {
    float pitch_max, pitch_min, speed_max, speed_min, fade_in, fade_out;
} tt_motor_band_t;

nmo_status_t tt_toolbox_register_manager(nmo_engine_t *runtime);

bool tt_toolbox_debug_mode(const nmo_engine_t *runtime);
void tt_toolbox_set_debug_mode(nmo_engine_t *runtime, bool enabled);

tt_clock_t *tt_clock_active(nmo_engine_t *runtime);
void tt_clock_reset(tt_clock_t *clock);
void tt_clock_set_running(tt_clock_t *clock, bool running);
float tt_clock_step(tt_clock_t *clock, float delta);
float tt_clock_elapsed(const tt_clock_t *clock);

bool tt_toolbox_chronometer_resume(nmo_engine_t *runtime);
void tt_toolbox_chronometer_pause(nmo_engine_t *runtime);
void tt_format_elapsed_time(float milliseconds, char text[9]);

void tt_toolbox_texture_residency(nmo_engine_t *runtime, int32_t *total, int32_t *resident);
int32_t tt_toolbox_preload_textures_rt(nmo_engine_t *runtime);

bool tt_toolbox_load_motor_config(nmo_engine_t *runtime, const char *name);
void tt_toolbox_set_motor_global_volume(nmo_engine_t *runtime, float gain);
bool tt_toolbox_read_motor_config(const nmo_engine_t *runtime, float *out_volume,
                                  float *out_global_volume, tt_motor_band_t out_bands[3]);

#endif /* NMO_BB_TT_TOOLBOX_MANAGER_H */
