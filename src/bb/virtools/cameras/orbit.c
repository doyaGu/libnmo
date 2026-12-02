/**
 * @file orbit.c
 * @brief Orbit camera controls and the Vertigo dolly zoom.
 */

#include "../../block_util.h"
#include "cameras.h"

#include "core/nmo_math.h"
#include "engine/sdk/nmo_engine_camera.h"

#include <math.h>

static nmo_object_id_t live_entity(nmo_engine_block_t *block, nmo_object_id_t id)
{
    nmo_engine_entity_handle_t handle;
    return nmo_engine_entity_handle(nmo_engine_block_engine(block), id, &handle) ? id : 0;
}

static nmo_object_id_t input_entity(nmo_engine_block_t *block, int pos)
{
    return live_entity(block, nmo_engine_block_get_input_object(block, pos));
}

static nmo_vector_t entity_position(nmo_engine_block_t *block, nmo_object_id_t entity,
                                    nmo_object_id_t reference)
{
    float position[3] = {0};
    nmo_engine_block_entity_position(block, entity, reference, position);
    return (nmo_vector_t){position[0], position[1], position[2]};
}

static void set_position(nmo_engine_block_t *block, nmo_object_id_t entity, nmo_object_id_t reference,
                         nmo_vector_t position, bool keep_children)
{
    const float xyz[3] = {position.x, position.y, position.z};
    nmo_engine_block_set_entity_position(block, entity, reference, xyz, keep_children);
}

static void translate_camera(nmo_engine_block_t *block, nmo_object_id_t camera, nmo_vector_t move)
{
    const float xyz[3] = {move.x, move.y, move.z};
    nmo_engine_block_translate_entity(block, camera, camera, xyz, false);
}

/* A zero key setting selects the default. */
static uint32_t key_setting(nmo_engine_block_t *b, int pos, uint32_t fallback)
{
    int32_t key = bb_local_int(b, pos, 0);
    return key != 0 ? (uint32_t)key : fallback;
}

static bool key_down(nmo_engine_block_t *b, uint32_t key)
{
    return nmo_engine_is_key_down(nmo_engine_block_engine(b), key);
}

/* Orbit takes the square root after summing the squared components in float. */
static float vector_length(const nmo_vector_t *v)
{
    return sqrtf(v->x * v->x + v->y * v->y + v->z * v->z);
}

/*
 * Move around the target at a rate proportional to its distance. Correct
 * the radius before applying zoom. For a target camera, move its target to
 * the center of the orbit and let the renderer orient the camera.
 */
static int bb_camera_orbit(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t camera = nmo_engine_block_target(b);
    if (live_entity(b, camera) == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    uint32_t zoom_in = key_setting(b, 0, 0xC9), zoom_out = key_setting(b, 1, 0xD1);
    uint32_t up = key_setting(b, 2, 0xC8), down = key_setting(b, 3, 0xD0);
    uint32_t left = key_setting(b, 4, 0xCB), right = key_setting(b, 5, 0xCD);
    uint32_t fast = key_setting(b, 6, 0x36);
    nmo_object_id_t focus = input_entity(b, 0);
    nmo_vector_t center = entity_position(b, focus, 0);
    nmo_object_id_t target = nmo_engine_camera_target(engine, camera);
    if (target != 0) {
        set_position(b, target, 0, center, false);
    }
    nmo_vector_t at = entity_position(b, camera, 0);
    nmo_vector_t offset = {at.x - center.x, at.y - center.y, at.z - center.z};
    float d = vector_length(&offset);
    float step = (key_down(b, fast) ? 0.003f : 0.001f) * nmo_engine_block_delta_time(b) * d;
    nmo_vector_t move = {0.0f, 0.0f, 0.0f};
    if (key_down(b, up)) {
        move.y = step;
    }
    if (key_down(b, down)) {
        move.y -= step;
    }
    if (key_down(b, left)) {
        move.x = -step;
    }
    if (key_down(b, right)) {
        move.x += step;
    }
    translate_camera(b, camera, move);
    at = entity_position(b, camera, 0);
    offset = (nmo_vector_t){at.x - center.x, at.y - center.y, at.z - center.z};
    float now = vector_length(&offset);
    move = (nmo_vector_t){0.0f, 0.0f, now - d};
    if (key_down(b, zoom_in)) {
        move.z += step;
    }
    if (key_down(b, zoom_out)) {
        move.z -= step;
    }
    translate_camera(b, camera, move);
    float distance = now - move.z;
    nmo_engine_block_set_output_value(b, 0, &distance, sizeof(distance));
    if (target == 0) {
        nmo_engine_block_look_at(b, camera, 0, &center, false);
    }
    return NMO_ENGINE_BR_OK;
}

/* ============================================================================
 * Keyboard, Mouse, Joystick and Generic Camera Orbit (GeneralCameraOrbit)
 * ============================================================================ */

#define ORBIT_INF 12345789.0f
#define ORBIT_TWO_PI 6.2831855f

typedef void (*orbit_input_fn)(nmo_engine_block_t *b, float rotation[3], float delta,
                               bool returns, int32_t *stopping);

/* Return toward zero without overshooting. */
static float orbit_return(float angle, float speed)
{
    if (angle < 0.0f) {
        float gap = -angle;
        angle += speed < gap ? speed : gap;
    }
    if (angle > 0.0f) {
        angle -= speed >= angle ? angle : speed;
    }
    return angle;
}

static void orbit_returns(nmo_engine_block_t *b, float rotation[3], float delta)
{
    float speed = bb_input_float(b, 3, 1.75f) * delta * 0.001f;
    rotation[0] = orbit_return(rotation[0], speed);
    rotation[1] = orbit_return(rotation[1], speed);
}

static float orbit_clamp(float value, float low, float high)
{
    value = value > high ? high : value;
    return value <= low ? low : value;
}

/* Apply each direction in order, including opposing inputs in the same frame. */
static void orbit_step(nmo_engine_block_t *b, float rotation[3], float delta, bool limited, bool to_max_x, bool to_min_x,
                       bool to_max_y, bool to_min_y, float limit)
{
    float speed = bb_input_float(b, 2, 0.87f) * delta * 0.001f;
    if (limited) {
        float min_h = bb_input_float(b, 4, -limit), max_h = bb_input_float(b, 5, limit);
        float min_v = bb_input_float(b, 6, -limit), max_v = bb_input_float(b, 7, limit);
        if (to_max_x) {
            float gap = max_h - rotation[0];
            rotation[0] += speed < gap ? speed : gap;
        }
        if (to_min_x) {
            float gap = rotation[0] - min_h;
            rotation[0] -= speed < gap ? speed : gap;
        }
        if (to_max_y) {
            float gap = max_v - rotation[1];
            rotation[1] += speed < gap ? speed : gap;
        }
        if (to_min_y) {
            float gap = rotation[1] - min_v;
            rotation[1] -= speed < gap ? speed : gap;
        }
    } else {
        rotation[0] += to_max_x ? speed : 0.0f;
        rotation[0] -= to_min_x ? speed : 0.0f;
        rotation[1] += to_max_y ? speed : 0.0f;
        rotation[1] -= to_min_y ? speed : 0.0f;
    }
}

static void orbit_zoom(nmo_engine_block_t *b, float rotation[3], float delta, bool limited, bool in, bool out)
{
    float speed = bb_input_float(b, 8, 40.0f) * delta * 0.001f;
    if (limited) {
        float min_zoom = bb_input_float(b, 9, -40.0f), max_zoom = bb_input_float(b, 10, 10.0f);
        if (in) {
            float gap = max_zoom + rotation[2];
            rotation[2] -= speed < gap ? speed : gap;
        }
        if (out) {
            float gap = -min_zoom - rotation[2];
            rotation[2] += speed < gap ? speed : gap;
        }
    } else {
        rotation[2] -= in ? speed : 0.0f;
        rotation[2] += out ? speed : 0.0f;
    }
}

static void orbit_keyboard(nmo_engine_block_t *b, float rotation[3], float delta, bool returns, int32_t *stopping)
{
    bool limited = bb_local_int(b, 3, 1) != 0;
    uint32_t left = key_setting(b, 5, 0xCB), right = key_setting(b, 6, 0xCD);
    uint32_t up = key_setting(b, 7, 0xC8), down = key_setting(b, 8, 0xD0);
    uint32_t zoom_in = key_setting(b, 9, 0xC9), zoom_out = key_setting(b, 10, 0xD1);
    if ((key_down(b, left) || key_down(b, right) || key_down(b, up) || key_down(b, down)) && *stopping == 0) {
        orbit_step(b, rotation, delta, limited, key_down(b, right), key_down(b, left), key_down(b, down),
                   key_down(b, up), 1.5700001f);
    } else if (returns && (rotation[0] != 0.0f || rotation[1] != 0.0f)) {
        orbit_returns(b, rotation, delta);
    }
    /* Zoom In remains active while returning. */
    if (key_down(b, zoom_in) || (key_down(b, zoom_out) && *stopping == 0)) {
        orbit_zoom(b, rotation, delta, limited, key_down(b, zoom_in), key_down(b, zoom_out));
    }
}

/* Resume cancels the return before applying this frame's mouse input. */
static void orbit_mouse(nmo_engine_block_t *b, float rotation[3], float delta, bool returns, int32_t *stopping)
{
    bool limited = bb_local_int(b, 3, 1) != 0;
    float dx = 0.0f, dy = 0.0f, wheel = 0.0f;
    nmo_engine_mouse_relative(nmo_engine_block_engine(b), &dx, &dy, &wheel);
    if (returns && nmo_engine_block_input_count(b) > 2 && bb_input_active(b, 2)) {
        bb_deactivate_input(b, 2);
        bb_activate_output(b, 2);
        *stopping = 0;
        nmo_engine_block_set_local_value(b, 2, stopping, sizeof(*stopping));
    }
    if (*stopping == 0) {
        float speed = bb_input_float(b, 2, 0.87f) * delta * 0.001f;
        rotation[0] -= dx * speed;
        rotation[1] -= dy * speed;
        if (limited) {
            rotation[0] = orbit_clamp(rotation[0], bb_input_float(b, 4, -1.5700001f), bb_input_float(b, 5, 1.5700001f));
            rotation[1] = orbit_clamp(rotation[1], bb_input_float(b, 6, -1.5700001f), bb_input_float(b, 7, 1.5700001f));
        }
    } else if (returns && (rotation[0] != 0.0f || rotation[1] != 0.0f)) {
        orbit_returns(b, rotation, delta);
    }
    if (wheel != 0.0f && *stopping == 0) {
        float speed = bb_input_float(b, 8, 40.0f) * delta * 0.000099999997f;
        rotation[2] -= speed * wheel;
        if (limited) {
            rotation[2] = orbit_clamp(rotation[2], -bb_input_float(b, 10, 10.0f), -bb_input_float(b, 9, -40.0f));
        }
    }
}

static void orbit_joystick(nmo_engine_block_t *b, float rotation[3], float delta, bool returns, int32_t *stopping)
{
    bool limited = bb_local_int(b, 3, 1) != 0;
    int32_t joystick = bb_local_int(b, 5, 0);
    nmo_engine_joystick_state_t state = {0};
    nmo_engine_joystick_state(nmo_engine_block_engine(b), joystick, &state);
    float inverse = bb_local_int(b, 8, 0) != 0 ? -1.0f : 1.0f;
    float threshold = bb_local_float(b, 9, 0.1f);
    if ((threshold >= fabsf(state.position[0]) && threshold >= fabsf(state.position[1])) || *stopping != 0) {
        if (returns && (rotation[0] != 0.0f || rotation[1] != 0.0f)) {
            orbit_returns(b, rotation, delta);
        }
    } else {
        float speed = bb_input_float(b, 2, 0.87f) * delta * 0.001f;
        rotation[0] += speed * state.position[0];
        rotation[1] += speed * state.position[1] * inverse;
        if (limited) {
            rotation[0] = orbit_clamp(rotation[0], bb_input_float(b, 4, -1.5700001f), bb_input_float(b, 5, 1.5700001f));
            rotation[1] = orbit_clamp(rotation[1], bb_input_float(b, 6, -1.5700001f), bb_input_float(b, 7, 1.5700001f));
        }
    }
    int32_t in_button = bb_local_int(b, 6, 1), out_button = bb_local_int(b, 7, 2);
    bool in = in_button >= 0 && in_button < 32 && (state.buttons & (1u << in_button));
    bool out = out_button >= 0 && out_button < 32 && (state.buttons & (1u << out_button));
    if (in || (out && *stopping == 0)) {
        orbit_zoom(b, rotation, delta, limited, in, out);
    }
}

static void orbit_generic(nmo_engine_block_t *b, float rotation[3], float delta, bool returns, int32_t *stopping)
{
    bool limited = bb_local_int(b, 3, 1) != 0;
    int32_t returning = bb_local_int(b, 5, 0);
    bool left = bb_input_active(b, 2), right = bb_input_active(b, 3), up = bb_input_active(b, 4), down = bb_input_active(b, 5);
    if ((left || right || up || down) && *stopping == 0) {
        if (returning) {
            returning = 0;
            bb_set_local_int(b, 5, returning);
        }
        orbit_step(b, rotation, delta, limited, left, right, up, down, 1.5707964f);
        for (int i = 2; i <= 5; i++) {
            bb_deactivate_input(b, i);
        }
    } else if (returns && (rotation[0] != 0.0f || rotation[1] != 0.0f)) {
        if (!returning) {
            bb_set_local_int(b, 5, 1);
            return;
        }
        orbit_returns(b, rotation, delta);
    } else if (*stopping) {
        rotation[0] = ORBIT_INF;
    }
    bool in = bb_input_active(b, 6), out = bb_input_active(b, 7);
    if ((in || out) && *stopping == 0) {
        orbit_zoom(b, rotation, delta, limited, in, out);
        bb_deactivate_input(b, 6);
        bb_deactivate_input(b, 7);
    }
}

static void get_local_vector(nmo_engine_block_t *b, int pos, float out[3])
{
    nmo_engine_block_get_local_value(b, pos, out, 3u * sizeof(float));
}

static void set_local_vector(nmo_engine_block_t *b, int pos, const float v[3])
{
    nmo_engine_block_set_local_value(b, pos, v, 3u * sizeof(float));
}

/*
 * On captures the angles and radius in the target's reference space.
 * Off waits for the return to finish when Returns is enabled. The later SDK
 * variant also avoids the poles and computes its up axis along the orbit.
 */
static int general_camera_orbit(nmo_engine_block_t *b, orbit_input_fn input, bool sdk)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    float delta = nmo_engine_block_delta_time(b);
    bool returns = bb_local_int(b, 4, 1) != 0;
    int32_t stopping = 0;
    float initial[3] = {0.0f, 0.0f, 0.0f}, rotation[3] = {0.0f, 0.0f, 0.0f};
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        get_local_vector(b, 0, initial);
        get_local_vector(b, 1, rotation);
        if (sdk) {
            stopping = 1;
            bb_set_local_int(b, 2, stopping);
            if (!returns || (rotation[0] == 0.0f && rotation[1] == 0.0f)) {
                bb_activate_output(b, 1);
                return NMO_ENGINE_BR_OK;
            }
        } else if (!returns || initial[0] == ORBIT_INF) {
            bb_activate_output(b, 1);
            const float none[3] = {ORBIT_INF, ORBIT_INF, ORBIT_INF};
            set_local_vector(b, 0, none);
            return NMO_ENGINE_BR_OK;
        } else {
            bb_set_local_int(b, 2, 1);
        }
    }
    nmo_object_id_t camera = nmo_engine_block_target(b);
    if (live_entity(b, camera) == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_vector_t center = (nmo_vector_t){0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, 0, &center, sizeof(center));
    nmo_object_id_t referential = input_entity(b, 1);
    initial[0] = initial[1] = initial[2] = 0.0f;
    rotation[0] = rotation[1] = rotation[2] = 0.0f;
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        nmo_vector_t at = entity_position(b, camera, referential);
        nmo_vector_t p = {at.x - center.x, at.y - center.y, at.z - center.z};
        initial[2] = vector_length(&p);
        float length = vector_length(&p);
        if (length > 0.0f) {
            p = (nmo_vector_t){p.x / length, p.y / length, p.z / length};
        }
        initial[1] = acosf(orbit_clamp(p.y, -1.0f, 1.0f));
        p.y = 0.0f;
        length = vector_length(&p);
        if (length > 0.0f) {
            p = (nmo_vector_t){p.x / length, p.y / length, p.z / length};
        }
        initial[0] = acosf(orbit_clamp(p.x, -1.0f, 1.0f));
        if (p.z < 0.0f) {
            initial[0] = -initial[0];
        }
        nmo_vector_t axes[3] = {0};
        nmo_engine_block_entity_orientation(b, camera, axes);
        if (axes[1].y < 0.0f) {
            initial[0] = (float)fmod((double)(initial[0] + 3.1415927f), (double)ORBIT_TWO_PI);
            initial[1] = -initial[1];
        }
        set_local_vector(b, 0, initial);
        set_local_vector(b, 1, rotation);
        bb_set_local_int(b, 2, 0);
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    get_local_vector(b, 0, initial);
    get_local_vector(b, 1, rotation);
    stopping = bb_local_int(b, 2, 0);
    input(b, rotation, delta, returns, &stopping);
    if (sdk) {
        if (initial[0] == ORBIT_INF || rotation[0] == ORBIT_INF) {
            return NMO_ENGINE_BR_OK;
        }
        if (rotation[1] == 1.5707964f || rotation[1] == -1.5707964f) {
            float min_h = bb_input_float(b, 4, -1.5707964f), max_h = bb_input_float(b, 5, 1.5707964f);
            if (max_h - min_h > 2.0f * 0.0001f) {
                float sign = rotation[1] > 0.0f ? 1.0f : -1.0f;
                rotation[1] += max_h >= sign * 1.5707964f + 0.0001f ? 0.0001f : -0.0001f;
            }
        }
    }
    rotation[0] = (float)fmod((double)rotation[0], (double)ORBIT_TWO_PI);
    rotation[1] = (float)fmod((double)rotation[1], (double)ORBIT_TWO_PI);
    set_local_vector(b, 1, rotation);
    float x = initial[0] + rotation[0], y = initial[1] + rotation[1], r = initial[2] + rotation[2];
    float cy = cosf(y), sxy = sinf(x) * sinf(y), cxy = cosf(x) * sinf(y);
    nmo_vector_t position = {cxy * r + center.x, cy * r + center.y, sxy * r + center.z};
    set_position(b, camera, referential, position, false);
    nmo_object_id_t target = nmo_engine_camera_target(engine, camera);
    if (target != 0) {
        set_position(b, target, referential, center, true);
    } else if (!sdk) {
        nmo_engine_block_look_at(b, camera, referential, &center, false);
    } else {
        nmo_vector_t dir = {center.x - position.x, center.y - position.y, center.z - position.z};
        float angle = initial[0] + rotation[0];
        /* Use the horizontal angle to turn the axis used to derive the orbit's up vector. */
        nmo_vector_t turned;
        nmo_matrix_t m;
        nmo_vector_t axis = {0.0f, 1.0f, 0.0f}, z = {0.0f, 0.0f, -1.0f};
        nmo_matrix_from_rotation(&m, &axis, angle);
        nmo_vector_transform_direction(&turned, &m, &z);
        nmo_vector_t up = nmo_vector_cross(&turned, &dir);
        nmo_engine_block_set_entity_direction_up(b, camera, referential, &dir, &up, false);
    }
    if (stopping && rotation[0] == 0.0f && rotation[1] == 0.0f) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static int bb_keyboard_camera_orbit(nmo_engine_block_t *b) { return general_camera_orbit(b, orbit_keyboard, false); }

static int bb_mouse_camera_orbit(nmo_engine_block_t *b) { return general_camera_orbit(b, orbit_mouse, false); }

static int bb_joystick_camera_orbit(nmo_engine_block_t *b) { return general_camera_orbit(b, orbit_joystick, false); }

static int bb_generic_camera_orbit(nmo_engine_block_t *b) { return general_camera_orbit(b, orbit_generic, true); }

static int camera_orbit_callback(nmo_engine_block_t *b, uint32_t message, bool mouse)
{
    if (message == NMO_ENGINE_MSG_LOAD || message == NMO_ENGINE_MSG_CREATE) {
        const float none[3] = {ORBIT_INF, ORBIT_INF, ORBIT_INF};
        const float zero[3] = {0};
        set_local_vector(b, 0, none);
        if (!mouse) set_local_vector(b, 1, zero);
    } else if (message == NMO_ENGINE_MSG_SETTINGSEDITED) {
        bool returns = bb_local_int(b, 4, 1) != 0;
        nmo_engine_block_enable_input_parameter(b, 3, returns);
        if (mouse && returns && nmo_engine_block_input_count(b) == 2) {
            if (!nmo_engine_block_append_io_pair(b, "Resume", "Exit Resume")) {
                return NMO_ENGINE_BR_GENERICERROR;
            }
        } else if (mouse && !returns && nmo_engine_block_output_count(b) == 3) {
            nmo_engine_block_remove_io_pair(b, 2, 2);
        }
        bool limited = bb_local_int(b, 3, 1) != 0;
        const int limit_pins[] = {4, 5, 6, 7, 9, 10};
        for (size_t i = 0; i < sizeof(limit_pins) / sizeof(limit_pins[0]); i++) {
            nmo_engine_block_enable_input_parameter(b, limit_pins[i], limited);
        }
    }
    return NMO_ENGINE_BR_OK;
}

static int cb_camera_orbit(nmo_engine_block_t *b, uint32_t message)
{
    return camera_orbit_callback(b, message, false);
}

static int cb_mouse_camera_orbit(nmo_engine_block_t *b, uint32_t message)
{
    return camera_orbit_callback(b, message, true);
}

/*
 * In measures the focal point's depth and apparent size. Each Loop In
 * advances the dolly by the curve's increment and adjusts the FOV to keep
 * the focal point's apparent size.
 */
static int bb_vertigo(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t camera = nmo_engine_block_target(b);
    if (live_entity(b, camera) == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t steps = bb_local_int(b, 0, 0);
    if (bb_input_active(b, 0)) {
        steps = bb_input_int(b, 1, 100);
        nmo_object_id_t focus = input_entity(b, 0);
        if (focus == 0) {
            return NMO_ENGINE_BR_PARAMETERERROR;
        }
        nmo_vector_t at = entity_position(b, focus, camera);
        float amount = bb_input_float(b, 3, 0.5f);
        float depth = at.z;
        if (bb_input_int(b, 2, 1) == 0) {
            depth = -depth;
            amount = amount / (1.0f - amount);
        }
        float going[3] = {amount * 0.0f, amount * 0.0f, depth * amount};
        float fov = 0.5f;
        nmo_engine_camera_fov(engine, camera, &fov);
        float size = (float)(tan((double)fov * 0.5) * sqrt((double)(depth * depth)));
        float step = (float)(1.0 / (double)steps);
        float last = 0.0f;
        bb_set_local_int(b, 0, steps);
        nmo_engine_block_set_local_value(b, 1, &size, sizeof(size));
        nmo_engine_block_set_local_value(b, 2, &last, sizeof(last));
        nmo_engine_block_set_local_value(b, 3, &step, sizeof(step));
        nmo_engine_block_set_local_value(b, 4, going, sizeof(going));
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 1);
    size_t curve_size = 0;
    const void *curve = nmo_engine_block_input_data(b, 4, &curve_size);
    float size = bb_local_float(b, 1, 0.0f), last = bb_local_float(b, 2, 0.0f), step = bb_local_float(b, 3, 0.0f);
    float going[3] = {0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_local_value(b, 4, going, sizeof(going));
    float rise = nmo_engine_curve_y(curve, curve_size, step + last) - nmo_engine_curve_y(curve, curve_size, last);
    nmo_vector_t move = {going[0] * rise, going[1] * rise, going[2] * rise};
    translate_camera(b, camera, move);
    nmo_object_id_t focus = input_entity(b, 0);
    if (focus == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_vector_t at = entity_position(b, focus, camera);
    float half = (float)atan2((double)(size / fabsf(at.z)), 1.0);
    nmo_engine_camera_set_fov(engine, camera, half + half);
    steps--;
    bb_set_local_int(b, 0, steps);
    last = step + last;
    nmo_engine_block_set_local_value(b, 2, &last, sizeof(last));
    bb_activate_output(b, steps != 0 ? 1 : 0);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, camera, 0);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t orbit_blocks[] = {
    {NMO_GUID_INIT(0x777d999e, 0xdef777d8), "Camera Orbit", bb_camera_orbit, NULL, NULL},
    {NMO_GUID_INIT(0x07610f4d, 0x69747b9d), "Keyboard Camera Orbit", bb_keyboard_camera_orbit, cb_camera_orbit,
     NULL},
    {NMO_GUID_INIT(0x2356342f, 0x9542674f), "Mouse Camera Orbit", bb_mouse_camera_orbit, cb_mouse_camera_orbit, NULL},
    {NMO_GUID_INIT(0x400f0e6f, 0x72822162), "Joystick Camera Orbit", bb_joystick_camera_orbit, cb_camera_orbit,
     NULL},
    {NMO_GUID_INIT(0x104d0913, 0x766563dd), "Generic Camera Orbit", bb_generic_camera_orbit,
     cb_camera_orbit, NULL},
    {NMO_GUID_INIT(0xb00d010a, 0xc00d010a), "Vertigo", bb_vertigo, NULL, NULL},
};

nmo_status_t bb_virtools_register_camera_orbit(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, orbit_blocks, sizeof(orbit_blocks) / sizeof(orbit_blocks[0]));
}
