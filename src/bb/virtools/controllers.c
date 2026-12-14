/**
 * @file controllers.c
 * @brief Ports of the keyboard, joystick and mouse building blocks.
 *
 * Each function does what the block's function in Controllers.dll does,
 * reading the input state the host gives the engine (nmo_engine_set_key() and
 * the mouse functions) in place of the input manager. There is no window: an
 * action counts as inside the 3D window.
 */

#include "../block_util.h"
#include "../text_input.h"
#include "core/nmo_allocator_util.h"
#include "core/nmo_utils.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_param_guids.h"

#include <stdio.h>
#include <string.h>

static bool key_down(nmo_engine_block_t *b, uint32_t key)
{
    return nmo_engine_is_key_down(nmo_engine_block_engine(b), key);
}

/* ---- Controllers/Keyboard ---- */

static const uint8_t *mapper_data(nmo_engine_block_t *b, size_t *size)
{
    return nmo_engine_block_local_data(b, 0, size, NULL);
}

static bool mapper_valid(const uint8_t *data, size_t size, int32_t count)
{
    return count <= 0 || (data != NULL && (uint32_t)count <= size / 40);
}

static int cb_mapper_bindings(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_LOAD) return NMO_ENGINE_BR_OK;
    size_t size = 0;
    const uint8_t *data = mapper_data(b, &size); int32_t count = bb_local_int(b,1,0);
    if (!mapper_valid(data,size,count)) return NMO_ENGINE_BR_PARAMETERERROR;
    /* mappedKey/mappedJoy: little-endian command and cached ID, then a 32-byte name.
     * Rebuild only the active records; copied/runtime IDs remain valid until LOAD. */
    for (int32_t i = 0; i < count; i++) {
        const uint8_t *record = data+(size_t)i*40; char name[33]; memcpy(name,record+8,32); name[32] = 0;
        int32_t type = name[0] != 0
                           ? nmo_engine_register_message_type(nmo_engine_block_engine(b), name)
                           : -1;
        if (type < 0 && name[0] != 0) return NMO_ENGINE_BR_GENERICERROR;
        uint8_t encoded[4];
        nmo_write_u32_le(encoded,(uint32_t)type);
        if (nmo_engine_block_set_local_bytes(b,0,(size_t)i*40+4,encoded,sizeof(encoded)) != NMO_OK)
            return NMO_ENGINE_BR_PARAMETERERROR;
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_keyboard_mapper(nmo_engine_block_t *b)
{
    if (bb_input_active(b,1)) { bb_deactivate_input(b,1); return NMO_ENGINE_BR_OK; }
    bb_deactivate_input(b,0);
    nmo_object_id_t sender = nmo_engine_block_owner(b), target = nmo_engine_block_target(b);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!nmo_engine_object_is_derived_from(engine,sender,NMO_CID_BEOBJECT) ||
        !nmo_engine_object_is_derived_from(engine,target,NMO_CID_BEOBJECT)) return NMO_ENGINE_BR_OWNERERROR;
    size_t size = 0;
    const uint8_t *data = mapper_data(b, &size); int32_t count = bb_local_int(b,1,0);
    if (!mapper_valid(data,size,count)) return NMO_ENGINE_BR_PARAMETERERROR;
    for (int32_t i = 0; i < count; i++) {
        const uint8_t *record = data+(size_t)i*40;
        if (key_down(b,nmo_read_u32_le(record))) nmo_engine_block_send_message(b,(int32_t)nmo_read_u32_le(record+4),target,sender);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static int bb_joystick_mapper(nmo_engine_block_t *b)
{
    if (bb_input_active(b,1)) { bb_deactivate_input(b,1); return NMO_ENGINE_BR_OK; }
    bb_deactivate_input(b,0);
    nmo_object_id_t sender = nmo_engine_block_owner(b), target = nmo_engine_block_target(b);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!nmo_engine_object_is_derived_from(engine,sender,NMO_CID_BEOBJECT) ||
        !nmo_engine_object_is_derived_from(engine,target,NMO_CID_BEOBJECT)) return NMO_ENGINE_BR_OWNERERROR;
    size_t size = 0;
    const uint8_t *data = mapper_data(b, &size); int32_t count = bb_local_int(b,1,0);
    nmo_engine_joystick_state_t state;
    if (!nmo_engine_joystick_state(engine,bb_input_int(b,0,0),&state)) return NMO_ENGINE_BR_GENERICERROR;
    if (!mapper_valid(data,size,count)) return NMO_ENGINE_BR_PARAMETERERROR;
    float sensitivity[3] = {.5f,.5f,.5f};
    nmo_engine_block_get_local_value(b,2,sensitivity,sizeof(sensitivity));
    for (int32_t i = 0; i < count; i++) {
        const uint8_t *record = data+(size_t)i*40; uint32_t command = nmo_read_u32_le(record); bool active;
        switch (command) {
            case 1008: active = state.position[1] < -sensitivity[1]; break;
            case 1009: active = state.position[1] > sensitivity[1]; break;
            case 1010: active = state.position[0] < -sensitivity[0]; break;
            case 1011: active = state.position[0] > sensitivity[0]; break;
            /* Controllers.dll uses SHL EAX,CL, which masks the count to five bits. */
            default: active = (state.buttons & (1u << ((command-1012u)&31u))) != 0; break;
        }
        if (active) nmo_engine_block_send_message(b,(int32_t)nmo_read_u32_le(record+4),target,sender);
    }
    nmo_engine_block_set_output_value(b,0,state.position,sizeof(state.position));
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static int cb_controller_messages(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_LOAD) return NMO_ENGINE_BR_OK;
    const char *names[] = {"Joy_Left","Joy_Right","Joy_Up","Joy_Down","Joy_Button1","Joy_Button2","Joy_Button3","Joy_Button4","Joy_Button5","Joy_Button6"};
    int32_t messages[10];
    for (size_t i = 0; i < sizeof(names)/sizeof(names[0]); i++) {
        messages[i] = nmo_engine_register_message_type(nmo_engine_block_engine(b),names[i]);
        if (messages[i] < 0) return NMO_ENGINE_BR_GENERICERROR;
    }
    return nmo_engine_block_set_local_value(b,0,messages,sizeof(messages)) == NMO_OK ? NMO_ENGINE_BR_OK : NMO_ENGINE_BR_PARAMETERERROR;
}

static int bb_keyboard_controller(nmo_engine_block_t *b)
{
    if (bb_input_active(b,1)) { bb_deactivate_input(b,1); return NMO_ENGINE_BR_OK; }
    nmo_object_id_t target = nmo_engine_block_target(b);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!nmo_engine_object_is_derived_from(engine,target,NMO_CID_BEOBJECT)) return NMO_ENGINE_BR_OWNERERROR;
    size_t size = 0;
    const int32_t *buffer = nmo_engine_block_local_data(b,0,&size,NULL);
    int32_t messages[10];
    if (buffer == NULL || size < sizeof(messages)) return NMO_ENGINE_BR_PARAMETERERROR;
    memcpy(messages,buffer,sizeof(messages));
    static const struct { uint32_t key; int message; } mappings[] = {
        {0xd2,4},{0xc7,5},{0xc9,6},{0xd3,7},{0xcf,8},{0xd1,9},
        {0x48,2},{0x50,3},{0x4b,0},{0x4d,1},
    };
    /* Native order is buttons, then Up/Down/Left/Right. Held keys repeat on
     * every frame, and this block deliberately leaves the On input active. */
    for (size_t i = 0; i < sizeof(mappings)/sizeof(mappings[0]); i++)
        if (key_down(b,mappings[i].key)) nmo_engine_block_send_message(b,messages[mappings[i].message],target,target);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static int bb_joystick_controller(nmo_engine_block_t *b)
{
    if (bb_input_active(b,1)) { bb_deactivate_input(b,1); return NMO_ENGINE_BR_OK; }
    nmo_object_id_t target = nmo_engine_block_target(b), sender = nmo_engine_block_owner(b);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!nmo_engine_object_is_derived_from(engine,target,NMO_CID_BEOBJECT)) return NMO_ENGINE_BR_OWNERERROR;
    nmo_engine_joystick_state_t state;
    if (!nmo_engine_joystick_state(engine,bb_input_int(b,0,0),&state)) return NMO_ENGINE_BR_GENERICERROR;
    float sensitivity[3] = {.5f,.5f,.5f};
    nmo_engine_block_get_local_value(b,1,sensitivity,sizeof(sensitivity));
    size_t size = 0;
    const int32_t *buffer = nmo_engine_block_local_data(b,0,&size,NULL);
    int32_t messages[10];
    if (buffer == NULL || size < sizeof(messages)) return NMO_ENGINE_BR_PARAMETERERROR;
    memcpy(messages,buffer,sizeof(messages));
    for (int i = 0; i < 6; i++) if (state.buttons & (1u << i)) nmo_engine_block_send_message(b,messages[4+i],target,sender);
    if (state.position[1] < -sensitivity[1]) nmo_engine_block_send_message(b,messages[2],target,sender);
    if (state.position[1] > sensitivity[1]) nmo_engine_block_send_message(b,messages[3],target,sender);
    if (state.position[0] < -sensitivity[0]) nmo_engine_block_send_message(b,messages[0],target,sender);
    if (state.position[0] > sensitivity[0]) nmo_engine_block_send_message(b,messages[1],target,sender);
    nmo_engine_block_set_output_value(b,0,state.position,sizeof(state.position));
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* Joystick Waiter V2 numbers outputs by enabled axes, POV moved/centered,
 * then enabled buttons. Its output parameters are also the relative history. */
static int bb_joystick_waiter(nmo_engine_block_t *b)
{
    if (bb_input_active(b,1)) { bb_deactivate_input(b,1); return NMO_ENGINE_BR_OK; }
    nmo_object_id_t owner = nmo_engine_block_owner(b);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!nmo_engine_object_is_derived_from(engine,owner,NMO_CID_BEOBJECT)) return NMO_ENGINE_BR_OWNERERROR;
    nmo_engine_joystick_state_t state;
    if (!nmo_engine_joystick_state(engine,bb_input_int(b,0,0),&state)) return NMO_ENGINE_BR_GENERICERROR;
    float sensitivity[3] = {.5f,.5f,.5f};
    nmo_engine_block_get_local_value(b,0,sensitivity,sizeof(sensitivity));
    float previous[8] = {0}, old_pov = -1;
    nmo_engine_block_get_output_value(b,0,previous,3*sizeof(float));
    nmo_engine_block_get_output_value(b,1,previous+3,3*sizeof(float));
    nmo_engine_block_get_output_value(b,2,previous+6,2*sizeof(float));
    nmo_engine_block_get_output_value(b,3,&old_pov,sizeof(old_pov));
    nmo_engine_block_set_output_value(b,0,state.position,sizeof(state.position));
    nmo_engine_block_set_output_value(b,1,state.rotation,sizeof(state.rotation));
    nmo_engine_block_set_output_value(b,2,state.sliders,sizeof(state.sliders));
    nmo_engine_block_set_output_value(b,3,&state.point_of_view,sizeof(state.point_of_view));
    if (nmo_engine_block_version(b) < 0x00020000u) {
        /* Older files have ten fixed outputs and no Idle event. */
        for (int i = 0; i < 6; i++) if (state.buttons & (1u << i)) bb_activate_output(b,4+i);
        if (state.position[1] < -sensitivity[1]) bb_activate_output(b,0);
        if (state.position[1] > sensitivity[1]) bb_activate_output(b,1);
        if (state.position[0] < -sensitivity[0]) bb_activate_output(b,2);
        if (state.position[0] > sensitivity[0]) bb_activate_output(b,3);
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    uint32_t axes = (uint32_t)bb_local_int(b,1,3), relative = (uint32_t)bb_local_int(b,3,448);
    int output = 1; bool one_active = false;
    for (uint32_t i = 0; i < 8; i++) {
        uint32_t bit = 1u << i;
        if ((axes & bit) == 0) continue;
        float value = i < 3 ? state.position[i] : i < 6 ? state.rotation[i-3] : state.sliders[i-6];
        float threshold = sensitivity[0];
        if (relative & bit) { value = i < 3 ? previous[i]-value : value-previous[i]; threshold = sensitivity[1]; }
        if (value < -threshold || value > threshold) { bb_activate_output(b,output); one_active = true; }
        output++;
    }
    if (axes & 256u) {
        if ((relative & 256u) == 0 || state.point_of_view != old_pov) {
            bb_activate_output(b,output+(state.point_of_view >= 0 ? 0 : 1)); one_active = true;
        }
        output += 2;
    }
    uint32_t buttons = (uint32_t)bb_local_int(b,2,1);
    for (uint32_t i = 0; i < 32; i++) {
        uint32_t bit = 1u << i;
        if ((buttons & bit) == 0) continue;
        if (state.buttons & bit) { bb_activate_output(b,output); one_active = true; }
        output++;
    }
    if (!one_active) bb_activate_output(b,0);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* Key Event: Pressed when every key waited is down, Released when one goes up. */
static int bb_key_event(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_set_output_int(b, 0, 0);
    }
    bool state = bb_output_int(b, 0) != 0;
    int count = nmo_engine_block_input_parameter_count(b);
    int i = 0;
    for (; i < count; i++) {
        if (!key_down(b, (uint32_t)bb_input_int(b, i, 0))) {
            break;
        }
    }
    if (i != count && state) {
        state = false;
        bb_activate_output(b, 1);
    } else if (i == count && !state) {
        state = true;
        bb_activate_output(b, 0);
    }
    bb_set_output_int(b, 0, state ? 1 : 0);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* Key Waiter: out once the key is down. */
static int bb_key_waiter(nmo_engine_block_t *b)
{
    if (key_down(b, (uint32_t)bb_input_int(b, 0, 0))) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* ReadKey: "Wait For Any Key", out when the first key of the buffer went down. */
static int bb_read_key(nmo_engine_block_t *b)
{
    uint32_t key = 0;
    bool pressed = false;
    if (nmo_engine_key_buffer_get(nmo_engine_block_engine(b), 0, &key, &pressed) && pressed) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        nmo_engine_block_set_output_value(b, 0, &key, sizeof(key));
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static int cb_key_waiter(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD) {
        nmo_engine_block_set_function(b, bb_local_int(b, 0, 0) ? bb_read_key : bb_key_waiter);
    }
    return NMO_ENGINE_BR_OK;
}

/* Switch On Key: each output whose key is down, every frame until Off. */
static int bb_switch_on_key(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    int count = nmo_engine_block_input_parameter_count(b);
    if (count != nmo_engine_block_output_count(b)) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    for (int i = 0; i < count; i++) {
        if (key_down(b, (uint32_t)bb_input_int(b, i, 0))) {
            bb_activate_output(b, i);
        }
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static nmo_guid_t describe_key(uint32_t position, char *name, size_t size, const void *data)
{
    snprintf(name, size, "Key %u", *(const uint32_t *)data + position);
    return CKPGUID_KEY;
}

static int cb_switch_on_key(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_EDITED) return NMO_ENGINE_BR_OK;
    uint32_t pins = (uint32_t)nmo_engine_block_input_parameter_count(b);
    const uint32_t outputs = (uint32_t)nmo_engine_block_output_count(b);
    if (pins < outputs && !nmo_engine_block_replace_input_tail(
            b, pins, outputs - pins, describe_key, &pins)) return NMO_ENGINE_BR_GENERICERROR;
    while (pins > outputs) nmo_engine_block_remove_parameter(b, NMO_ENGINE_PARAMETER_INPUT, --pins);
    return NMO_ENGINE_BR_OK;
}

/* ---- Controllers/Mouse ---- */

/* The outputs Mouse Waiter has, by its "Outputs" setting, in this order. */
enum {
    MW_MOVE = 1,
    MW_LEFT_DOWN = 2,
    MW_LEFT_UP = 4,
    MW_RIGHT_DOWN = 8,
    MW_RIGHT_UP = 16,
    MW_MIDDLE_DOWN = 32,
    MW_MIDDLE_UP = 64,
    MW_ROLL = 128,
};

static int cb_mouse_waiter(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_RESET || message == NMO_ENGINE_MSG_RESUME) {
        for (int i = 2; i <= 4; ++i) {
            if (bb_set_output_int(b, i, 0) != NMO_OK) return NMO_ENGINE_BR_GENERICERROR;
        }
    } else if (message != NMO_ENGINE_MSG_SETTINGSEDITED) {
        return NMO_ENGINE_BR_OK;
    }
    static const char *const events[] = {
        "Move Received", "Left Button Down Received", "Left Button Up Received",
        "Right Button Down Received", "Right Button Up Received", "Middle Button Down Received",
        "Middle Button Up Received", "Roll Received"
    };
    bool stay = bb_local_int(b, 0, 1) != 0;
    const char *inputs[] = {stay ? "On" : "In", "Off"};
    const char *outputs[8];
    uint32_t mask = (uint32_t)bb_local_int(b, 1, 0xffff);
    uint32_t count = 0;
    for (unsigned bit = 0; bit < 8; ++bit)
        if (mask & (1u << bit)) outputs[count++] = events[bit];
    return nmo_engine_block_sync_io_names(b, inputs, stay ? 2u : 1u, outputs, count)
        ? NMO_ENGINE_BR_OK : NMO_ENGINE_BR_GENERICERROR;
}

static int bb_mouse_waiter(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bool stay_active = bb_local_int(b, 0, 1) != 0;
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
    }
    if (stay_active && bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }

    float old_position[2] = {0}, position[2];
    nmo_engine_block_get_output_value(b, 0, old_position, sizeof(old_position));
    nmo_engine_mouse_position(engine, &position[0], &position[1]);
    nmo_engine_block_set_output_value(b, 0, position, sizeof(position));
    int32_t outputs = bb_local_int(b, 1, 0xffff);

    float wheel = 0.0f;
    nmo_engine_mouse_relative(engine, NULL, NULL, &wheel);
    nmo_engine_block_set_output_value(b, 1, &wheel, sizeof(wheel));
    /* Left, middle, right: the output parameters 2, 3 and 4 hold the last state */
    static const int32_t buttons[3] = {0, 2, 1};
    bool was[3], now[3];
    for (int i = 0; i < 3; i++) {
        was[i] = bb_output_int(b, 2 + i) != 0;
        now[i] = nmo_engine_is_mouse_button_down(engine, buttons[i]);
        bb_set_output_int(b, 2 + i, now[i] ? 1 : 0);
    }

    const bool fired[8] = {
        position[0] != old_position[0] || position[1] != old_position[1],
        !was[0] && now[0], was[0] && !now[0], /* left */
        !was[2] && now[2], was[2] && !now[2], /* right */
        !was[1] && now[1], was[1] && !now[1], /* middle */
        wheel != 0.0f,
    };
    int pos = 0;
    bool one_active = false;
    for (int bit = 0; bit < 8; bit++) {
        if ((outputs & (1 << bit)) == 0) {
            continue;
        }
        if (fired[bit] && pos < nmo_engine_block_output_count(b)) {
            bb_activate_output(b, pos);
            one_active = true;
        }
        pos++;
    }
    if (stay_active || !one_active) {
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_get_mouse_position(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    float position[2];
    nmo_engine_mouse_position(nmo_engine_block_engine(b), &position[0], &position[1]);
    bb_set_output_int(b, 0, (int32_t)position[0]);
    bb_set_output_int(b, 1, (int32_t)position[1]);
    nmo_engine_block_set_output_value(b, 2, position, sizeof(position));
    return NMO_ENGINE_BR_OK;
}

/* Get Mouse Displacement (GetMouseRelativePosition) */
static int bb_get_mouse_displacement(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    float delta[2];
    nmo_engine_mouse_relative(nmo_engine_block_engine(b), &delta[0], &delta[1], NULL);
    bb_set_output_int(b, 0, (int32_t)delta[0]);
    bb_set_output_int(b, 1, (int32_t)delta[1]);
    nmo_engine_block_set_output_value(b, 2, delta, sizeof(delta));
    return NMO_ENGINE_BR_OK;
}

/* ---- Input String ---- */

/* Input String's locals: its settings, then the caret, the text (with '\b' at the caret), On */
#define IS_MAX_SIZE 0

#define IS_MULTILINE 2

#define IS_DISABLED 3

#define IS_USE_CARET 4

#define IS_CARET 5

#define IS_TEXT 6

#define IS_ON 7

/*
 * Input String (EditString): On starts the text from Reset String (Out On);
 * then each key of the buffer edits it at the caret, Updated String when it
 * changed, until Enter (the End Key when Multiline) gives the String and
 * Off, as does the Off input.
 */
static int bb_input_string(nmo_engine_block_t *b)
{
    nmo_allocator_t *alloc = nmo_engine_host_allocator(nmo_engine_block_engine(b));
    int size = bb_local_int(b, IS_MAX_SIZE, 32);
    size = size > 0 ? size : 1;
    int caret = bb_local_int(b, IS_CARET, 0);
    char *saved = (char *)nmo_alloc_zeroed_array(alloc, (size_t)size + 3u, 1u, 0u);
    if (saved == NULL) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    nmo_engine_block_get_local_value(b, IS_TEXT, saved, (size_t)size + 2u);
    char *str = saved;
    int length = (int)strlen(str);
    caret = caret < 0 ? 0 : caret > length ? length : caret;
    int result = NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    bool store = false;

    if (bb_input_active(b, 1)) {
        if (bb_local_int(b, IS_ON, 0) != 0) {
            bb_set_input_text(b, str, caret, false);
            int32_t off = 0;
            nmo_engine_block_set_local_value(b, IS_ON, &off, sizeof(off));
        }
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        nmo_free(alloc, saved);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        int32_t on = 1;
        nmo_engine_block_set_local_value(b, IS_ON, &on, sizeof(on));
        bb_deactivate_input(b, 0);
        size_t reset_size = 0;
        const char *reset = (const char *)nmo_engine_block_input_data(b, 0, &reset_size);
        int len = 0;
        for (size_t i = 0; reset != NULL && i < reset_size && reset[i] != '\0'; i++) {
            if (reset[i] != '\b' && len < size) { /* RemoveAllCaret, kept to Max Size */
                str[len++] = reset[i];
            }
        }
        if (len < size) {
            str[len] = '\b';
            caret = len;
            str[len + 1] = '\0';
        } else {
            str[size] = str[size - 1];
            str[size - 1] = '\b';
            caret = size - 1;
            str[size + 1] = '\0';
        }
        nmo_engine_block_set_local_value(b, IS_CARET, &caret, sizeof(caret));
        bb_set_input_text(b, str, caret, bb_local_int(b, IS_USE_CARET, 0) != 0);
        bb_activate_output(b, 0);
        store = true;
    } else {
        nmo_engine_text_edit_result_t edit = bb_edit_text(b, str, &caret, &length, size, 1, true);
        if (edit == NMO_ENGINE_TEXT_ENDED) {
            bb_set_input_text(b, str, caret, false);
            nmo_engine_block_set_local_value(b, IS_CARET, &caret, sizeof(caret));
            bb_activate_output(b, 1);
            result = NMO_ENGINE_BR_OK;
            store = true;
        } else if (edit == NMO_ENGINE_TEXT_CHANGED) {
            nmo_engine_block_set_local_value(b, IS_CARET, &caret, sizeof(caret));
            bb_set_input_text(b, str, caret, bb_local_int(b, IS_USE_CARET, 0) != 0);
            bb_activate_output(b, 2);
            store = true;
        }
    }
    if (store) {
        nmo_engine_block_set_local_value(b, IS_TEXT, str, (size_t)size + 2u);
    }
    nmo_free(alloc, saved);
    return result;
}

/* Created, loaded or reset: off, the text the caret alone */
static int cb_input_string(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD || message == NMO_ENGINE_MSG_RESET) {
        nmo_allocator_t *alloc = nmo_engine_host_allocator(nmo_engine_block_engine(b));
        int32_t zero = 0;
        nmo_engine_block_set_local_value(b, IS_ON, &zero, sizeof(zero));
        int size = bb_local_int(b, IS_MAX_SIZE, 32);
        size = size > 0 ? size : 1;
        char *text = (char *)nmo_alloc_zeroed_array(alloc, (size_t)size + 2u, 1u, 0u);
        if (text != NULL) {
            text[0] = '\b';
            nmo_engine_block_set_local_value(b, IS_TEXT, text, (size_t)size + 2u);
            nmo_free(alloc, text);
        }
        nmo_engine_block_set_local_value(b, IS_CARET, &zero, sizeof(zero));
    }
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t controller_blocks[] = {
    {NMO_GUID_INIT(0x053b2bde,0x2f8f1d74),"Keyboard Mapper",bb_keyboard_mapper,cb_mapper_bindings,NULL},
    {NMO_GUID_INIT(0x43f1d000,0x1a2b3c4d),"Keyboard Controller",bb_keyboard_controller,cb_controller_messages,NULL},
    {NMO_GUID_INIT(0x03ed1bea,0x25692ecc),"Joystick Mapper",bb_joystick_mapper,cb_mapper_bindings,NULL},
    {NMO_GUID_INIT(0x012d010b,0x013d010b),"Joystick Waiter",bb_joystick_waiter,NULL,NULL},
    {NMO_GUID_INIT(0x0085ebc1,0x21935422),"Joystick Controller",bb_joystick_controller,cb_controller_messages,NULL},
    {NMO_GUID_INIT(0x1af2274b, 0x6b8c1524), "Key Event", bb_key_event, NULL, NULL},
    {NMO_GUID_INIT(0x016d010b, 0x017d010b), "Key Waiter", bb_key_waiter, cb_key_waiter, NULL},
    {NMO_GUID_INIT(0x1f49612e, 0x6cd63de0), "Switch On Key", bb_switch_on_key, cb_switch_on_key, NULL},
    {NMO_GUID_INIT(0x014d010b, 0x015d010b), "Mouse Waiter", bb_mouse_waiter, cb_mouse_waiter, NULL},
    {NMO_GUID_INIT(0x5b1f1381, 0x5c640372), "Get Mouse Position", bb_get_mouse_position, NULL, NULL},
    {NMO_GUID_INIT(0x32d26c84, 0x3c741f89), "Get Mouse Displacement", bb_get_mouse_displacement, NULL,
     NULL},
    {NMO_GUID_INIT(0x693e7e4b, 0x100104c4), "Input String", bb_input_string, cb_input_string, NULL},
};

nmo_status_t bb_virtools_register_controllers(nmo_engine_t *engine)
{
    static const bb_intrinsic_t known[] = {
        {bb_key_event, NMO_ENGINE_INTRINSIC_KEY_EVENT, NMO_ENGINE_BLOCK_NO_GRAPH_STATE_READ},
    };
    return bb_register_intrinsics(engine, controller_blocks, sizeof(controller_blocks) / sizeof(controller_blocks[0]),
                                  known, sizeof(known) / sizeof(known[0]));
}
