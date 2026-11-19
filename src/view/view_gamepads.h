#ifndef NMO_VIEW_GAMEPADS_H
#define NMO_VIEW_GAMEPADS_H

#include "engine/nmo_engine.h"
#include <SDL3/SDL.h>

typedef struct view_gamepads {
    SDL_Gamepad *open[NMO_ENGINE_JOYSTICK_COUNT];
    int count;
} view_gamepads_t;

void view_gamepads_refresh(view_gamepads_t *pads);
void view_gamepads_poll(view_gamepads_t *pads, nmo_engine_t *engine);
void view_gamepads_close(view_gamepads_t *pads, nmo_engine_t *engine);

#endif
