#include "view_gamepads.h"

#include <math.h>

void view_gamepads_refresh(view_gamepads_t *pads)
{
    int kept = 0;
    for (int i = 0; i < pads->count; i++) {
        SDL_Gamepad *pad = pads->open[i];
        if (SDL_GamepadConnected(pad)) pads->open[kept++] = pad;
        else SDL_CloseGamepad(pad);
    }
    pads->count = kept;

    int count = 0;
    SDL_JoystickID *attached = SDL_GetGamepads(&count);
    for (int i = 0; attached != NULL && i < count && pads->count < NMO_ENGINE_JOYSTICK_COUNT; i++) {
        int slot = 0;
        while (slot < pads->count && SDL_GetGamepadID(pads->open[slot]) != attached[i]) slot++;
        if (slot == pads->count) {
            SDL_Gamepad *pad = SDL_OpenGamepad(attached[i]);
            if (pad != NULL) pads->open[pads->count++] = pad;
        }
    }
    SDL_free(attached);
}

static float clamp_axis(double value)
{
    return (float)fmax(-1.0, fmin(1.0, value));
}

static void stick(SDL_Gamepad *pad, SDL_GamepadAxis horizontal, SDL_GamepadAxis vertical, float out[2])
{
    double x = (SDL_GetGamepadAxis(pad, horizontal) + 32768.0) * 2.0 / 65535.0 - 1.0;
    double y = (SDL_GetGamepadAxis(pad, vertical) + 32768.0) * 2.0 / 65535.0 - 1.0;
    double radius = sqrt(x * x + y * y);
    double scale = radius >= 0.01 ? (radius - 0.01) / (radius * 0.99) : 0.0;
    out[0] = clamp_axis(x * scale);
    out[1] = clamp_axis(y * scale);
}

static float trigger(SDL_Gamepad *pad, SDL_GamepadAxis axis)
{
    double value = SDL_GetGamepadAxis(pad, axis) * 2.0 / 32767.0 - 1.0;
    return fabs(value) < 0.01 ? 0.0f : clamp_axis(value);
}

static float point_of_view(SDL_Gamepad *pad)
{
    bool up = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP);
    bool down = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    bool left = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
    bool right = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    const float step = 0.7853981633974483f;
    if (up) return right ? step : left ? 7.0f * step : 0.0f;
    if (down) return right ? 3.0f * step : left ? 5.0f * step : 4.0f * step;
    if (right) return 2.0f * step;
    if (left) return 6.0f * step;
    return -1.0f;
}

static nmo_engine_joystick_state_t sample(SDL_Gamepad *pad)
{
    static const SDL_GamepadButton buttons[] = {
        SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH,
        SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_BACK,
        SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK,
        SDL_GAMEPAD_BUTTON_GUIDE, SDL_GAMEPAD_BUTTON_MISC1, SDL_GAMEPAD_BUTTON_TOUCHPAD,
        SDL_GAMEPAD_BUTTON_MISC2, SDL_GAMEPAD_BUTTON_MISC3, SDL_GAMEPAD_BUTTON_MISC4,
    };
    nmo_engine_joystick_state_t state = {.attached = true, .point_of_view = point_of_view(pad)};
    stick(pad, SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY, state.position);
    stick(pad, SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY, state.rotation);
    state.position[2] = state.sliders[0] = trigger(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
    state.rotation[2] = state.sliders[1] = trigger(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
    for (size_t i = 0; i < sizeof(buttons) / sizeof(*buttons); i++) {
        if (SDL_GetGamepadButton(pad, buttons[i])) state.buttons |= (uint32_t)1 << i;
    }
    return state;
}

void view_gamepads_poll(view_gamepads_t *pads, nmo_engine_t *engine)
{
    for (int i = 0; i < pads->count; i++) {
        if (!SDL_GamepadConnected(pads->open[i])) {
            view_gamepads_refresh(pads);
            break;
        }
    }
    for (int i = 0; i < NMO_ENGINE_JOYSTICK_COUNT; i++) {
        if (i < pads->count) {
            nmo_engine_joystick_state_t state = sample(pads->open[i]);
            nmo_engine_set_joystick(engine, i, &state);
        } else {
            nmo_engine_set_joystick(engine, i, NULL);
        }
    }
}

void view_gamepads_close(view_gamepads_t *pads, nmo_engine_t *engine)
{
    for (int i = 0; i < pads->count; i++) SDL_CloseGamepad(pads->open[i]);
    pads->count = 0;
    view_gamepads_poll(pads, engine);
}
