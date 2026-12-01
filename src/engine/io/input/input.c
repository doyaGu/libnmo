/**
 * @file input.c
 * @brief The keyboard, mouse and joystick state the input blocks read.
 */

#include "../../engine_internal.h"

#include <string.h>

static void clear_input_buffers(eng_input_t *input)
{
    input->buffer_count = 0;
    input->repeat_count = 0;
    memset(input->keys, 0, sizeof(input->keys));
    memset(input->next_keys, 0, sizeof(input->next_keys));
    memset(input->buttons, 0, sizeof(input->buttons));
    memset(input->last_buttons, 0, sizeof(input->last_buttons));
    memset(input->next_buttons, 0, sizeof(input->next_buttons));
    memset(input->relative, 0, sizeof(input->relative));
    input->next_wheel = 0;
    memcpy(input->mouse, input->next_mouse, sizeof(input->mouse));
}

static void input_reset(nmo_engine_t *engine, void *state)
{
    (void)state;
    engine->input.cursor_hidden = false;
    if (engine->input.has_played) clear_input_buffers(&engine->input);
}

static void input_play(nmo_engine_t *engine, void *state)
{
    (void)state;
    if (engine->input.has_played) clear_input_buffers(&engine->input);
    engine->input.has_played = true;
}

static void input_shutdown(nmo_engine_t *engine, void *state)
{
    (void)state;
    clear_input_buffers(&engine->input);
    memset(engine->input.joysticks, 0, sizeof(engine->input.joysticks));
    memset(engine->input.next_joysticks, 0, sizeof(engine->input.next_joysticks));
    engine->input.under_mouse = engine->input.next_under_mouse = 0;
    engine->input.attached = false;
}

static void input_initialize(nmo_engine_t *engine, void *state)
{
    input_shutdown(engine, state);
    engine->input.attached = true;
}

nmo_status_t eng_register_input_lifecycle(nmo_engine_t *engine)
{
    static const eng_manager_desc_t manager = {
        .name = "Input Manager", .guid = NMO_GUID_INIT(0xf787c904, 0),
        .init = input_initialize, .end = input_shutdown,
        .reset = input_reset, .play = input_play,
    };
    return eng_add_manager(engine, &manager, NULL);
}

void nmo_engine_set_key(nmo_engine_t *engine, uint32_t key, bool down)
{
    if (engine != NULL && key < ENG_KEY_COUNT) {
        engine->input.next_keys[key] = down ? 1u : 0u;
    }
}

void nmo_engine_repeat_key(nmo_engine_t *engine, uint32_t key)
{
    if (engine == NULL || key >= ENG_KEY_COUNT) return;
    eng_input_t *input = &engine->input;
    if (input->attached && input->keyboard_repetition && input->next_keys[key] &&
        input->repeat_count < ENG_KEY_COUNT) {
        input->repeats[input->repeat_count++] = (uint8_t)key;
    }
}

void nmo_engine_set_keyboard_repetition(nmo_engine_t *engine, bool enabled)
{
    if (engine != NULL) engine->input.keyboard_repetition = enabled;
}

void nmo_engine_set_mouse_position(nmo_engine_t *engine, float x, float y)
{
    if (engine != NULL) {
        engine->input.next_mouse[0] = x;
        engine->input.next_mouse[1] = y;
    }
}

void nmo_engine_set_mouse_button(nmo_engine_t *engine, int32_t button, bool down)
{
    if (engine != NULL && button >= 0 && button < 3) {
        engine->input.next_buttons[button] = down;
    }
}

void nmo_engine_add_mouse_wheel(nmo_engine_t *engine, float delta)
{
    if (engine != NULL) {
        engine->input.next_wheel += delta;
    }
}

void nmo_engine_set_joystick(nmo_engine_t *engine, int32_t slot,
                              const nmo_engine_joystick_state_t *state)
{
    if (engine != NULL && slot >= 0 && slot < NMO_ENGINE_JOYSTICK_COUNT)
        engine->input.next_joysticks[slot] = state != NULL && state->attached ? *state :
            (nmo_engine_joystick_state_t){.point_of_view = -1};
}

bool nmo_engine_joystick_state(const nmo_engine_t *engine, int32_t slot,
                                nmo_engine_joystick_state_t *out)
{
    const nmo_engine_joystick_state_t *state = engine != NULL && slot >= 0 && slot < NMO_ENGINE_JOYSTICK_COUNT
        ? &engine->input.joysticks[slot] : NULL;
    bool attached = state != NULL && state->attached;
    if (out != NULL) *out = attached ? *state : (nmo_engine_joystick_state_t){.point_of_view = -1};
    return attached;
}

/* InputManager::PreProcess: the host's state becomes the frame's. */
static void input_begin_frame(nmo_engine_t *engine, void *manager_state)
{
    (void)manager_state;
    eng_input_t *in = &engine->input;
    if (!in->attached) return;
    in->buffer_count = 0;
    for (uint32_t key = 0; key < ENG_KEY_COUNT; key++) {
        if (in->keys[key] != in->next_keys[key]) {
            in->buffer[in->buffer_count].key = key;
            in->buffer[in->buffer_count].pressed = in->next_keys[key] != 0;
            in->buffer_count++;
        }
    }
    memcpy(in->keys, in->next_keys, sizeof(in->keys));
    for (uint32_t i = 0; i < in->repeat_count && in->buffer_count < ENG_KEY_COUNT; i++) {
        in->buffer[in->buffer_count++] = (eng_key_event_t){.key = in->repeats[i], .pressed = true};
    }
    in->repeat_count = 0;
    in->relative[0] = in->next_mouse[0] - in->mouse[0];
    in->relative[1] = in->next_mouse[1] - in->mouse[1];
    in->relative[2] = in->next_wheel;
    in->next_wheel = 0.0f;
    memcpy(in->mouse, in->next_mouse, sizeof(in->mouse));
    memcpy(in->last_buttons, in->buttons, sizeof(in->last_buttons));
    memcpy(in->buttons, in->next_buttons, sizeof(in->buttons));
    memcpy(in->joysticks, in->next_joysticks, sizeof(in->joysticks));
    in->under_mouse = in->next_under_mouse;
}

bool eng_mouse_clicked(const nmo_engine_t *engine, int32_t button)
{
    return button >= 0 && button < 3 && engine->input.buttons[button] && !engine->input.last_buttons[button];
}

int32_t nmo_engine_system_cursor(const nmo_engine_t *engine)
{
    return engine != NULL ? engine->input.system_cursor : 0;
}

void nmo_engine_set_system_cursor(nmo_engine_t *engine, int32_t cursor)
{
    if (engine != NULL) engine->input.system_cursor = cursor;
}

void nmo_engine_set_cursor_hidden(nmo_engine_t *engine, bool hidden)
{
    if (engine != NULL) engine->input.cursor_hidden = hidden;
}

bool nmo_engine_mouse_clicked(const nmo_engine_t *engine, int32_t button)
{
    return engine != NULL && eng_mouse_clicked(engine, button);
}

bool nmo_engine_pick(nmo_engine_t *engine, int32_t x, int32_t y, nmo_engine_pick_t *out)
{
    if (engine == NULL || out == NULL) return false;
    memset(out, 0, sizeof(*out));
    return eng_host_pick(engine, x, y, out);
}

void nmo_engine_set_entity_under_mouse(nmo_engine_t *engine, nmo_object_id_t entity)
{
    if (engine != NULL) {
        engine->input.next_under_mouse = entity;
    }
}

void nmo_engine_set_picker(nmo_engine_t *engine, nmo_engine_pick_fn pick, void *user_data)
{
    eng_host_set_picker(engine, pick, user_data);
}

nmo_object_id_t nmo_engine_entity_under_mouse(const nmo_engine_t *engine)
{
    return engine != NULL ? engine->input.under_mouse : 0;
}

bool nmo_engine_cursor_is_visible(const nmo_engine_t *engine)
{
    return engine != NULL && !engine->input.cursor_hidden;
}

bool nmo_engine_is_key_down(const nmo_engine_t *engine, uint32_t key)
{
    return engine != NULL && key < ENG_KEY_COUNT && engine->input.keys[key] != 0;
}

int32_t nmo_engine_key_buffer_count(const nmo_engine_t *engine)
{
    return engine != NULL ? (int32_t)engine->input.buffer_count : 0;
}

bool nmo_engine_key_buffer_get(const nmo_engine_t *engine, int32_t index, uint32_t *out_key,
                               bool *out_pressed)
{
    if (engine == NULL || index < 0 || (uint32_t)index >= engine->input.buffer_count) {
        return false;
    }
    if (out_key != NULL) {
        *out_key = engine->input.buffer[index].key;
    }
    if (out_pressed != NULL) {
        *out_pressed = engine->input.buffer[index].pressed;
    }
    return true;
}

void nmo_engine_mouse_position(const nmo_engine_t *engine, float *out_x, float *out_y)
{
    if (out_x != NULL) {
        *out_x = engine != NULL ? engine->input.mouse[0] : 0.0f;
    }
    if (out_y != NULL) {
        *out_y = engine != NULL ? engine->input.mouse[1] : 0.0f;
    }
}

void nmo_engine_mouse_relative(const nmo_engine_t *engine, float *out_x, float *out_y,
                               float *out_wheel)
{
    const float *relative = engine != NULL ? engine->input.relative : NULL;
    if (out_x != NULL) {
        *out_x = relative != NULL ? relative[0] : 0.0f;
    }
    if (out_y != NULL) {
        *out_y = relative != NULL ? relative[1] : 0.0f;
    }
    if (out_wheel != NULL) {
        *out_wheel = relative != NULL ? relative[2] : 0.0f;
    }
}

bool nmo_engine_is_mouse_button_down(const nmo_engine_t *engine, int32_t button)
{
    return engine != NULL && button >= 0 && button < 3 && engine->input.buttons[button];
}

static const eng_engine_hooks_t input_engine_hooks = {
    .order = ENG_STAGE_INPUT,
    .begin_frame = input_begin_frame,
};

const eng_manager_desc_t eng_input_desc = {
    .name = "input",
    .slot = ENG_MANAGER_SLOT_INPUT,
    .engine_hooks = &input_engine_hooks,
};
