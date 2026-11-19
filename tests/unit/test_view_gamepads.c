#include "engine_fixture.h"
#include "../../src/view/view_gamepads.h"
#include "../../src/view/view_audio.h"

#include <stdlib.h>

static SDL_JoystickID attach_pad(const char *name)
{
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = 4;
    desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1u;
    desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_SOUTH) | (1u << SDL_GAMEPAD_BUTTON_EAST) |
                       (1u << SDL_GAMEPAD_BUTTON_DPAD_UP) | (1u << SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    desc.name = name;
    return SDL_AttachVirtualJoystick(&desc);
}

TEST(view_gamepads, unplug_compacts_slots_and_reconnect_publishes_fresh_state)
{
    ASSERT_TRUE(SDL_InitSubSystem(SDL_INIT_GAMEPAD));
    int existing = 0;
    SDL_free(SDL_GetGamepads(&existing));
    if (existing != 0) {
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        TEST_SKIP("virtual slot fixture requires an empty controller list");
    }
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    view_gamepads_t pads = {0};
    SDL_JoystickID a = attach_pad("First"), b = attach_pad("Second");
    ASSERT_TRUE(a != 0 && b != 0);
    SDL_PumpEvents();
    view_gamepads_refresh(&pads);
    ASSERT_EQ(2, pads.count);
    SDL_Joystick *second = SDL_GetGamepadJoystick(pads.open[1]);
    ASSERT_TRUE(SDL_SetJoystickVirtualAxis(second, SDL_GAMEPAD_AXIS_LEFTX, 32767));
    ASSERT_TRUE(SDL_SetJoystickVirtualButton(second, 1, true));
    SDL_PumpEvents();
    view_gamepads_poll(&pads, f.engine);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    nmo_engine_joystick_state_t state;
    ASSERT_TRUE(nmo_engine_joystick_state(f.engine, 1, &state));
    ASSERT_EQ(2u, state.buttons);
    ASSERT_FLOAT_EQ(1.0f, state.position[0], 1e-5f);

    ASSERT_EQ(NMO_OK, nmo_engine_pause(f.engine));
    ASSERT_TRUE(SDL_DetachVirtualJoystick(a));
    SDL_PumpEvents();
    view_gamepads_poll(&pads, f.engine);
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_TRUE(nmo_engine_joystick_state(f.engine, 0, &state));
    ASSERT_EQ(2u, state.buttons);
    ASSERT_FALSE(nmo_engine_joystick_state(f.engine, 1, NULL));

    SDL_JoystickID reconnected = attach_pad("First");
    ASSERT_TRUE(reconnected != 0 && reconnected != a);
    SDL_PumpEvents();
    view_gamepads_refresh(&pads);
    view_gamepads_poll(&pads, f.engine);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_TRUE(nmo_engine_joystick_state(f.engine, 1, &state));
    ASSERT_EQ(0u, state.buttons);
    ASSERT_FLOAT_EQ(0.0f, state.position[0], 1e-5f);
    ASSERT_FLOAT_EQ(-1.0f, state.point_of_view, 1e-5f);

    view_gamepads_close(&pads, f.engine);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_FALSE(nmo_engine_joystick_state(f.engine, 0, NULL));
    ASSERT_TRUE(SDL_DetachVirtualJoystick(b));
    ASSERT_TRUE(SDL_DetachVirtualJoystick(reconnected));
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    fixture_end(&f);
}

TEST(view_audio, removed_playback_reopens_with_the_requested_gain)
{
    if (getenv("NMO_AUDIT_SYSTEM_AUDIO") == NULL) {
        ASSERT_TRUE(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    }
    view_audio_t *audio = view_audio_open();
    ASSERT_NOT_NULL(audio);
    SDL_AudioDeviceID first = view_audio_device_id(audio);
    ASSERT_TRUE(first != 0);
    view_audio_set_gain(audio, 0.25f);
    SDL_AudioDeviceEvent event = {.type = SDL_EVENT_AUDIO_DEVICE_REMOVED, .which = first, .recording = true};
    view_audio_device_event(audio, &event);
    ASSERT_EQ(first, view_audio_device_id(audio));
    event.recording = false;
    view_audio_device_event(audio, &event);
    SDL_AudioDeviceID recovered = view_audio_device_id(audio);
    ASSERT_TRUE(recovered != 0 && recovered != first);
    ASSERT_FLOAT_EQ(0.25f, SDL_GetAudioDeviceGain(recovered), 1e-5f);
    event.type = SDL_EVENT_AUDIO_DEVICE_ADDED;
    view_audio_device_event(audio, &event);
    ASSERT_EQ(recovered, view_audio_device_id(audio));
    view_audio_close(audio);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(view_gamepads, unplug_compacts_slots_and_reconnect_publishes_fresh_state);
REGISTER_TEST(view_audio, removed_playback_reopens_with_the_requested_gain);
TEST_MAIN_END()
