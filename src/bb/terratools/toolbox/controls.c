/** @file controls.c TT Toolbox controls blocks. */

#include "blocks.h"
#include "engine/sdk/nmo_engine_grid.h"
#include "engine/sdk/nmo_engine_overlay.h"

/* TT PushButton2: the button state (local 0) and whether the left button was down (local 1) */
/*
 * TT PushButton2: Roll Over when the mouse comes over the target 2D entity
 * with the cursor shown, Released when it leaves, Mouse Down when the left
 * button goes down over it.
 */
int tt_toolbox_push_button2(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bool turned_on = false;
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_set_local_int(b, 0, 0);
        bb_set_local_int(b, 1, 0);
        turned_on = true;
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    int32_t old_state = bb_local_int(b, 0, 0);
    bool old_down = bb_local_int(b, 1, 0) != 0;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t state = target == nmo_engine_entity_under_mouse(engine) &&
                            nmo_engine_cursor_is_visible(engine)
                        ? 1
                        : 0;
    bool down = nmo_engine_is_mouse_button_down(engine, 0);
    bool changed = false;
    if (turned_on && down) {
        old_down = true;
        bb_set_local_int(b, 1, 1);
    }
    if (down != old_down) {
        bb_set_local_int(b, 1, down ? 1 : 0);
        changed = true;
    }
    if (state != old_state) {
        bb_set_local_int(b, 0, state);
        bb_activate_output(b, state != 0 ? 1 : 0); /* Roll Over, Released */
    }
    if (changed && state == 1 && down) {
        bb_activate_output(b, 2); /* Mouse Down */
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* TT Joystick Waiter follows TT_Toolbox_RT.dll (0x10023bc0): On rebases
 * sliders, relative sliders use sensitivity Z, and disconnected slots keep
 * running against the input snapshot. Output parameters hold the history. */
int tt_toolbox_joystick_waiter(nmo_engine_block_t *b)
{
    if (bb_input_active(b,1)) { bb_deactivate_input(b,1); return NMO_ENGINE_BR_OK; }
    nmo_object_id_t owner = nmo_engine_block_owner(b);
    if (!nmo_engine_object_is_derived_from(nmo_engine_block_engine(b), owner, NMO_CID_BEOBJECT)) return NMO_ENGINE_BR_OWNERERROR;
    nmo_engine_joystick_state_t state;
    (void)nmo_engine_joystick_state(nmo_engine_block_engine(b),bb_input_int(b,0,0),&state);
    nmo_vector_t sensitivity = {.5f,.5f,.5f}; nmo_engine_block_get_local_value(b,0,&sensitivity,sizeof(sensitivity));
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
        for (int i = 0; i < 6; i++) if (state.buttons & (1u << i)) bb_activate_output(b,4+i);
        if (state.position[1] < -sensitivity.y) bb_activate_output(b,0);
        if (state.position[1] > sensitivity.y) bb_activate_output(b,1);
        if (state.position[0] < -sensitivity.x) bb_activate_output(b,2);
        if (state.position[0] > sensitivity.x) bb_activate_output(b,3);
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    if (bb_input_active(b,0)) {
        previous[6] = state.sliders[0]; previous[7] = state.sliders[1]; bb_deactivate_input(b,0);
    }
    uint32_t axes = (uint32_t)bb_local_int(b,1,3), relative = (uint32_t)bb_local_int(b,3,448);
    int output = 1; bool one_active = false;
    for (uint32_t i = 0; i < 8; i++) {
        uint32_t bit = 1u << i;
        if ((axes & bit) == 0) continue;
        float sample = i < 3 ? state.position[i] : i < 6 ? state.rotation[i-3] : state.sliders[i-6]; bool active;
        if (relative & bit) {
            double delta = i < 3 ? (double)previous[i]-sample : (double)sample-previous[i];
            double threshold = i < 6 ? sensitivity.y : sensitivity.z;
            if (i == 6) { float difference = (float)delta; nmo_engine_block_set_output_value(b,4,&difference,sizeof(difference)); }
            /* Native x87 range tests treat unordered relative deltas as movement;
             * compare before rounding the optional float Sliders Diff output. */
            active = !(delta >= -threshold && delta <= threshold);
        } else active = sample < -sensitivity.x || sample > sensitivity.x;
        if (active) { bb_activate_output(b,output); one_active = true; }
        output++;
    }
    if (axes & 256u) {
        /* The native POV equality check also suppresses unordered changes. */
        bool changed = state.point_of_view < old_pov || state.point_of_view > old_pov;
        if ((relative & 256u) == 0 || changed) {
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

/* TT_TestForJoystick queries the current frame and finishes on Yes or No. */
int tt_toolbox_test_for_joystick(nmo_engine_block_t *b)
{
    bool attached = nmo_engine_joystick_state(nmo_engine_block_engine(b),bb_input_int(b,0,0),NULL);
    bb_activate_output(b,attached ? 0 : 1);
    bb_deactivate_input(b,0);
    return NMO_ENGINE_BR_OK;
}

/* Four ordered half-axis assignments; the negative channel may overwrite
 * the positive channel. Unselected components, including output Z, stay zero. */
int tt_toolbox_joystick_vector_mapper(nmo_engine_block_t *b)
{
    nmo_vector_t input = toolbox_input_vector(b,0,0,0,0), output = {0};
    const float components[] = {input.x,input.y,input.z};
    for (int channel = 0; channel < 4; channel++) {
        int32_t selector = bb_input_int(b,1+channel,0);
        if (selector < 0 || selector > 5) continue;
        float value = components[selector/2];
        if (selector%2 ? value < 0 : value >= 0) {
            if (selector%2) value = -value;
            if (channel%2) value = -value;
            if (channel < 2) output.x = value; else output.y = value;
        }
    }
    nmo_engine_block_set_output_value(b,0,&output,sizeof(output));
    bb_deactivate_input(b,0); bb_activate_output(b,0);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_KeySwitch, the DLL's: active until Off, testing no key (a parameter
 * error, an exception in the DLL, when its keys and outputs differ in number).
 */
int tt_toolbox_key_switch(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (nmo_engine_block_input_parameter_count(b) != nmo_engine_block_output_count(b)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/*
 * TT PushButton: the target 2D entity takes the Rollover Material and Roll
 * Over fires when the mouse comes over it, the Released Material and
 * Released when it leaves; over it, the left button going down gives the
 * Pressed Material and Mouse Down, going up the Rollover Material and Mouse
 * Up. On clears the state (local 0) but leaves the button down (local 1):
 * the DLL zeroes only the low byte of the bool it writes, whose other bytes
 * are a pointer's.
 */
int tt_toolbox_push_button(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_set_local_int(b, 0, 0);
        bb_set_local_int(b, 1, 1);
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t state = target == nmo_engine_entity_under_mouse(engine) ? 1 : 0;
    bool down = nmo_engine_is_mouse_button_down(engine, 0);
    int32_t old_state = bb_local_int(b, 0, 0);
    bool old_down = bb_local_int(b, 1, 0) != 0;
    bool changed = down != old_down;
    if (changed) {
        bb_set_local_int(b, 1, down ? 1 : 0);
    }
    bool entity = nmo_engine_entity2d_source_rect(engine, target, NULL);
    if (state != old_state) {
        bb_set_local_int(b, 0, state);
        int pin = state != 0 ? 2 : 0; /* Rollover, Released Material */
        if (entity) {
            nmo_engine_entity2d_set_material(engine, target, nmo_engine_block_get_input_object(b, pin));
        }
        bb_activate_output(b, state != 0 ? 1 : 0); /* Roll Over, Released */
    }
    if (changed && state == 1) {
        if (entity) {
            nmo_engine_entity2d_set_material(engine, target, nmo_engine_block_get_input_object(b, down ? 1 : 2));
        }
        bb_activate_output(b, down ? 2 : 3); /* Mouse Down, Mouse Up */
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/*
 * TT Switch on Layer: each frame, the square of the Layer under the target
 * (on the preferred grid, the target's position taken in Ref's space): In
 * while it holds Value and the target was inside, Enter when it comes in,
 * Exit (with the move since the last frame) when it leaves, Out while it is
 * elsewhere. In clears Was Inside the way TT PushButton's On does, only its
 * low byte, so the first frame reads as inside. Off stops it.
 */
int tt_toolbox_switch_on_layer(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t entity = toolbox_target_entity(b);
    if (entity == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    float xyz[3] = {0};
    nmo_engine_block_entity_position(b, entity, 0, xyz);
    nmo_vector_t position = {xyz[0], xyz[1], xyz[2]};
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        nmo_engine_block_set_local_value(b, 0, &position, sizeof(position));
        bb_set_local_int(b, 1, 1);
    }
    int32_t wanted = bb_input_int(b, 2, 255);
    nmo_object_id_t ref = toolbox_input_entity(b, 0);
    int32_t type = bb_input_int(b, 1, 1);
    nmo_engine_grid_cell_t cell;
    int32_t value = 0;
    if (nmo_engine_grid_locate(engine, &position, ref, &cell) &&
        nmo_engine_grid_get_value(engine, &cell, type, &value)) {
        bool was_inside = bb_local_int(b, 1, 0) != 0;
        if (value == wanted) {
            if (was_inside) {
                bb_activate_output(b, 0);
            } else {
                bb_set_local_int(b, 1, 1);
                bb_activate_output(b, 2);
            }
        } else if (was_inside) {
            bb_set_local_int(b, 1, 0);
            nmo_vector_t last = {0.0f, 0.0f, 0.0f};
            nmo_engine_block_get_local_value(b, 0, &last, sizeof(last));
            const nmo_vector_t exit_vector = {position.x - last.x, position.y - last.y, position.z - last.z};
            nmo_engine_block_set_output_value(b, 0, &exit_vector, sizeof(exit_vector));
            bb_activate_output(b, 3);
        } else {
            bb_activate_output(b, 1);
        }
    }
    nmo_engine_block_set_local_value(b, 0, &position, sizeof(position));
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}
