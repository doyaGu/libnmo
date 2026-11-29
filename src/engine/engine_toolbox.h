/** @file engine_toolbox.h Runtime state shared by the native toolbox services (kernel/toolbox_state.c). */

#ifndef NMO_ENGINE_TOOLBOX_H
#define NMO_ENGINE_TOOLBOX_H

#include "engine_internal.h"

/* A band of TT_MotorSound's sounds, as a line of TT_LoadMotorSettings' file has it: the speeds
   it plays at and the pitch over them, and where its volume fades */
typedef struct motor_band {
    float pitch_max, pitch_min;
    float speed_max, speed_min;
    float fade_in, fade_out;
} motor_band_t;

typedef struct toolbox_state {
    bool debug_mode; /* CTTDebugManager::m_DebugMode, which TT_DebugON sets */
    bool chrono_on;  /* TT_Chrono's chronoOn, one for every chronometer */
    eng_map_t video_textures; /* the textures TT_PreloadTextures put in video memory */
    /* TT_Toolbox_RT's motor settings, which every TT_MotorSound shares: the file's Volume, the
       last GlobalVolume a motor sound read, and each sound's band */
    float motor_volume, motor_global_volume;
    motor_band_t motor_bands[3];
} toolbox_state_t;

toolbox_state_t *eng_toolbox_state(const nmo_engine_t *engine);
nmo_status_t eng_toolbox_register_render(nmo_engine_t *engine);

#endif /* NMO_ENGINE_TOOLBOX_H */
