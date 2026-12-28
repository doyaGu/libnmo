/** @file extra.c Pickup orbit, flight, and script activation. */

#include "gravity.h"

#include "engine/sdk/nmo_engine_object.h"
#include "engine/sdk/nmo_engine_overlay.h"

#include <math.h>
#include <string.h>

/* The pickup uses fixed offsets in the child names to identify its parts. */
#define EXTRA_MAX_BALLS 8

typedef struct extra_ball {
    nmo_object_id_t ball;
    nmo_vector_t position; /* where it was last */
    bool flying;           /* not hit yet */
    float force;
} extra_ball_t;

/* The SmallBallList local: the DLL keeps a linked list behind a pointer */
typedef struct extra_state {
    int32_t count; /* 0 for no list */
    extra_ball_t balls[EXTRA_MAX_BALLS];
} extra_state_t;

enum { EXTRA_IDLE = 0, EXTRA_AWAY = 1, EXTRA_HOMING = 2, EXTRA_READY = 3, EXTRA_NONE = -1 };

static void extra_show(nmo_engine_block_t *b, nmo_object_id_t id, bool show)
{
    if (id != 0) {
        nmo_engine_object_set_visible(nmo_engine_block_engine(b), id, show);
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, id, show ? 1 : 0);
    }
}

static void extra_script_active(nmo_engine_t *engine, nmo_object_id_t id, bool active)
{
    nmo_object_id_t script = nmo_engine_object_script(engine, id, 0);
    if (script != 0) {
        nmo_engine_activate_script(engine, script, active, active);
    }
}

static nmo_object_id_t extra_child(nmo_engine_t *engine, nmo_object_id_t id, size_t at,
                                   const char *name)
{
    const size_t name_length = strlen(name);
    for (nmo_object_id_t child = nmo_engine_entity_first_child(engine, id); child != 0;
         child = nmo_engine_entity_next_sibling(engine, child)) {
        const char *label = nmo_engine_object_name(engine, child);
        if (label != NULL && strlen(label) >= at && strncmp(label + at, name, name_length) == 0) {
            return child;
        }
    }
    return 0;
}

static float extra_distance2(const nmo_vector_t *a, const nmo_vector_t *b)
{
    return (b->z - a->z) * (b->z - a->z) + (b->y - a->y) * (b->y - a->y) +
           (b->x - a->x) * (b->x - a->x);
}

static nmo_object_id_t extra_local_object(nmo_engine_block_t *b, int pos)
{
    uint32_t id = 0;
    nmo_engine_block_get_local_value(b, pos, &id, sizeof(id));
    return id;
}

static void extra_set_local_float(nmo_engine_block_t *b, int pos, float value)
{
    nmo_engine_block_set_local_value(b, pos, &value, sizeof(value));
}

static bool extra_flying(nmo_engine_block_t *b)
{
    return (bb_input_int(b, 12, 0) & 0xFF) != 0;
}

static void extra_free_list(nmo_engine_block_t *b, extra_state_t *state)
{
    for (int32_t i = 0; i < state->count; i++) {
        extra_script_active(nmo_engine_block_engine(b), nmo_engine_entity_first_child(nmo_engine_block_engine(b), state->balls[i].ball), false);
        extra_show(b, state->balls[i].ball, false);
    }
    state->count = 0;
}

static void extra_uninitialize(nmo_engine_block_t *b, extra_state_t *state)
{
    extra_free_list(b, state);
    bb_set_local_int(b, 5, 0);
    bb_set_local_int(b, 4, EXTRA_NONE);
}

static int extra_initialize(nmo_engine_block_t *b, extra_state_t *state)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t status = bb_local_int(b, 4, EXTRA_NONE);
    if (status == EXTRA_NONE) {
        state->count = 0;
    } else if (status == EXTRA_AWAY) {
        extra_uninitialize(b, state);
    } else if (state->count > 0) {
        return NMO_ENGINE_BR_OK;
    }
    int32_t count = bb_input_int(b, 1, 6);
    if (count <= 0) {
        count = 1;
    }
    bb_set_local_int(b, 7, count);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (!gravity_has_entity(b, target)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bool flying = extra_flying(b);
    nmo_object_id_t floor = extra_child(engine, target, 14, "Floor");
    nmo_object_id_t center = extra_child(engine, target, 14, "Ball0");
    if ((!flying && floor == 0) || center == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR; /* "There is no Floorglowobject in hirachy!" */
    }
    nmo_engine_block_set_local_value(b, 2, &floor, sizeof(floor));
    nmo_engine_block_set_local_value(b, 3, &center, sizeof(center));
    if (floor != 0) {
        nmo_engine_activate_object(engine, floor, false);
        extra_show(b, floor, false);
    }
    extra_script_active(engine, nmo_engine_entity_first_child(engine, center), false);
    extra_show(b, center, false);
    float force = bb_input_float(b, 7, 0.06f);
    float width = bb_input_float(b, 9, 0.06f);
    width = (float)(width / (double)count);
    force = force - width;
    extra_state_t list;
    memset(&list, 0, sizeof(list));
    for (int32_t i = 0; i < count; i++) {
        static const char *const names[EXTRA_MAX_BALLS] = {"1", "2", "3", "4", "5", "6", "7", "8"};
        nmo_object_id_t ball =
            i < EXTRA_MAX_BALLS ? extra_child(engine, target, 18, names[i]) : 0;
        if (ball == 0) {
            return NMO_ENGINE_BR_PARAMETERERROR; /* "Missing one or more Billboards." */
        }
        nmo_object_id_t frame = nmo_engine_entity_first_child(engine, ball);
        extra_script_active(engine, frame, false);
        extra_show(b, ball, false);
        extra_ball_t *small = &list.balls[list.count++];
        small->ball = ball;
        small->position = gravity_position(b, ball, 0);
        small->flying = true;
        force = width + force;
        small->force = force;
        if (frame == 0 || nmo_engine_object_script(engine, frame, 0) == 0) {
            return NMO_ENGINE_BR_PARAMETERERROR; /* "There is no Frame..." / no script */
        }
        nmo_engine_activate_script(engine, nmo_engine_object_script(engine, frame, 0), false, false);
    }
    *state = list;
    extra_set_local_float(b, 6, bb_input_float(b, 10, 1000.0f));
    bb_set_local_int(b, 5, 1);
    bb_set_local_int(b, 4, EXTRA_IDLE);
    return NMO_ENGINE_BR_OK;
}

static int extra_activate(nmo_engine_block_t *b, extra_state_t *state)
{
    if (state->count == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    bool flying = extra_flying(b);
    nmo_object_id_t shadow = extra_local_object(b, 2), center = extra_local_object(b, 3);
    extra_show(b, center, true);
    if (shadow != 0 && !flying) {
        extra_show(b, shadow, true);
    }
    for (int32_t i = 0; i < state->count; i++) {
        nmo_object_id_t frame = nmo_engine_entity_first_child(nmo_engine_block_engine(b), state->balls[i].ball);
        extra_script_active(nmo_engine_block_engine(b), frame, true);
        extra_show(b, state->balls[i].ball, true);
        extra_script_active(nmo_engine_block_engine(b), frame, true);
    }
    return NMO_ENGINE_BR_OK;
}

static int extra_idle(nmo_engine_block_t *b, extra_state_t *state)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (!gravity_has_entity(b, target)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t ball = nmo_engine_block_get_input_object(b, 0);
    if (!gravity_has_entity(b, ball)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_vector_t ball_pos = gravity_position(b, ball, 0);
    float activation = bb_input_float(b, 2, 2.0f);
    activation = activation * activation;
    nmo_vector_t target_pos = gravity_position(b, target, 0);
    if (extra_distance2(&target_pos, &ball_pos) > activation) {
        float speed = bb_input_float(b, 4, 5.0f) * bb_local_float(b, 8, 0.0f);
        if (state->count == 0) {
            return NMO_ENGINE_BR_PARAMETERERROR;
        }
        /* Each ball's axis; from the seventh on, the sixth's */
        static const nmo_vector_t axes[6] = {
            {0.0f, 1.0f, 0.0f},      {0.0f, 0.0f, 1.0f},          {1.0f, 0.0f, 0.0f},
            {0.5f, 0.5f, 0.70700002f}, {0.70700002f, -0.70700002f, 0.0f}, {-0.5f, -0.5f, 0.70700002f},
        };
        for (int32_t i = 0; i < state->count; i++) {
            const nmo_vector_t *axis = &axes[i < 6 ? i : 5];
            nmo_vector_t local = gravity_position(b, state->balls[i].ball, target);
            nmo_matrix_t rotation;
            nmo_matrix_from_rotation(&rotation, axis, speed);
            nmo_vector_t p;
            nmo_vector_transform_direction(&p, &rotation, &local);
            double length = sqrt((double)(p.z * p.z + p.y * p.y + p.x * p.x));
            if (length != 2.0) {
                /* back on the sphere of radius 2 */
                double inverse = 1.0 / length;
                float x = (float)(inverse * p.x), y = (float)(p.y * inverse);
                float z = (float)(inverse * p.z + inverse * p.z);
                p.x = x + x;
                p.y = y + y;
                p.z = z;
            }
            gravity_set_position(b, state->balls[i].ball, &p, target);
        }
        return NMO_ENGINE_BR_OK;
    }
    bb_set_local_int(b, 4, EXTRA_AWAY);
    bool flying = extra_flying(b);
    nmo_object_id_t shadow = extra_local_object(b, 2), center = extra_local_object(b, 3);
    if (!flying && shadow != 0) {
        extra_show(b, shadow, false);
    }
    if (center != 0) {
        nmo_object_id_t frame = nmo_engine_entity_first_child(engine, center);
        extra_script_active(engine, frame, false);
        extra_show(b, center, false);
        if (frame != 0) {
            extra_show(b, frame, true);
            extra_script_active(engine, frame, true);
        }
    }
    if (state->count == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    for (int32_t i = 0; i < state->count; i++) {
        state->balls[i].position = gravity_position(b, state->balls[i].ball, 0);
    }
    int32_t activated = 1;
    nmo_engine_block_set_output_value(b, 0, &activated, sizeof(activated));
    bb_activate_output(b, 0);
    ball_pos.y = (float)(ball_pos.y - 2.0999999);
    nmo_engine_block_set_local_value(b, 10, &ball_pos, sizeof(ball_pos));
    return NMO_ENGINE_BR_OK;
}

static int extra_away(nmo_engine_block_t *b, extra_state_t *state)
{
    nmo_vector_t away = {0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_local_value(b, 10, &away, sizeof(away));
    away.y = (float)(away.y - 3.0);
    float left = (float)(bb_local_float(b, 6, 0.0f) - nmo_engine_block_delta_time(b));
    if (!(left > 0.0f)) {
        bb_set_local_int(b, 4, EXTRA_HOMING);
        return NMO_ENGINE_BR_OK;
    }
    extra_set_local_float(b, 6, left);
    float force = bb_input_float(b, 5, 50.0f);
    float damping = bb_input_float(b, 6, 0.5f);
    force = bb_local_float(b, 8, 0.0f) * force;
    if (state->count == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    for (int32_t i = 0; i < state->count; i++) {
        extra_ball_t *small = &state->balls[i];
        nmo_vector_t old = small->position;
        nmo_vector_t pos = gravity_position(b, small->ball, 0);
        small->position = pos;
        nmo_vector_t next = {(pos.x - old.x) * damping + (pos.x - away.x) * force + pos.x,
                             (pos.y - old.y) * damping + (pos.y - away.y) * force + pos.y,
                             (pos.z - old.z) * damping + (pos.z - away.z) * force + pos.z};
        gravity_set_position(b, small->ball, &next, 0);
    }
    return NMO_ENGINE_BR_OK;
}

static int extra_homing(nmo_engine_block_t *b, extra_state_t *state)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t remaining = bb_local_int(b, 7, 0);
    if (remaining <= 0) {
        bb_set_local_int(b, 4, EXTRA_READY);
        bb_activate_output(b, 2);
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t ball = nmo_engine_block_get_input_object(b, 0);
    if (!gravity_has_entity(b, ball) || state->count == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_vector_t ball_pos = gravity_position(b, ball, 0);
    float damping = bb_input_float(b, 8, 0.9f);
    float time = bb_local_float(b, 8, 0.0f);
    int32_t hits = 0;
    for (int32_t i = 0; i < state->count; i++) {
        extra_ball_t *small = &state->balls[i];
        if (!small->flying) {
            continue;
        }
        nmo_vector_t pos = gravity_position(b, small->ball, 0);
        float collision = bb_input_float(b, 3, 2.0f);
        /* The squared distance against the distance itself, as the DLL compares them: a NaN hits */
        if (!(extra_distance2(&pos, &ball_pos) > collision)) {
            hits++;
            small->flying = false;
            bb_set_local_int(b, 7, --remaining);
            nmo_object_id_t frame = nmo_engine_entity_first_child(engine, small->ball);
            if (frame != 0) {
                extra_script_active(engine, frame, false);
            }
            extra_show(b, small->ball, false);
            nmo_object_id_t group = nmo_engine_block_get_input_object(b, 11);
            nmo_object_id_t hit = group != 0 ? nmo_engine_group_object(engine, group, i) : 0;
            if (hit != 0) {
                nmo_vector_t at = gravity_position(b, small->ball, 0);
                gravity_set_position(b, hit, &at, 0);
                extra_script_active(engine, hit, true);
            }
        } else {
            nmo_vector_t old = small->position;
            small->position = pos;
            nmo_vector_t next = {
                (ball_pos.x - pos.x) * small->force * time + (pos.x - old.x) * damping + pos.x,
                (ball_pos.y - pos.y) * small->force * time + (pos.y - old.y) * damping + pos.y,
                (ball_pos.z - pos.z) * small->force * time + (pos.z - old.z) * damping + pos.z};
            gravity_set_position(b, small->ball, &next, 0);
        }
    }
    if (hits > 0) {
        nmo_engine_block_set_output_value(b, 0, &hits, sizeof(hits));
        bb_activate_output(b, 1);
    }
    return NMO_ENGINE_BR_OK;
}

static void extra_destroy(nmo_engine_block_t *b, extra_state_t *state)
{
    if (state->count == 0) {
        return;
    }
    bool flying = extra_flying(b);
    nmo_object_id_t shadow = extra_local_object(b, 2), center = extra_local_object(b, 3);
    if (center != 0) {
        extra_script_active(nmo_engine_block_engine(b), nmo_engine_entity_first_child(nmo_engine_block_engine(b), center), false);
        extra_show(b, center, false);
    }
    if (shadow != 0 && !flying) {
        extra_show(b, shadow, false);
    }
    for (int32_t i = 0; i < state->count; i++) {
        extra_script_active(nmo_engine_block_engine(b), nmo_engine_entity_first_child(nmo_engine_block_engine(b), state->balls[i].ball), false);
        extra_show(b, state->balls[i].ball, false);
    }
}

int tt_gravity_extra(nmo_engine_block_t *b)
{
    extra_state_t *state = (extra_state_t *)nmo_engine_block_value_state(b, sizeof(extra_state_t));
    if (state == NULL) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    bool active = false;
    if (nmo_engine_block_is_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_set_local_int(b, 0, 0);
        extra_destroy(b, state);
        return NMO_ENGINE_BR_OK;
    }
    bool initialized = (bb_local_int(b, 5, 0) & 0xFF) != 0;
    bool exactness = (bb_local_int(b, 11, 1) & 0xFF) != 0;
    if (nmo_engine_block_is_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        if (!initialized) {
            /* Initialize on demand when On arrives first. */
            if (extra_initialize(b, state) != NMO_ENGINE_BR_OK) {
                return NMO_ENGINE_BR_PARAMETERERROR;
            }
            initialized = true;
        }
        active = true;
        bb_set_local_int(b, 0, 1);
        extra_set_local_float(b, 8, (float)(nmo_engine_block_delta_time(b) * 0.001));
        if (exactness) {
            bb_set_local_int(b, 9, bb_input_int(b, 13, 2));
        }
        if (extra_activate(b, state) != NMO_ENGINE_BR_OK) {
            return NMO_ENGINE_BR_PARAMETERERROR;
        }
    } else if (nmo_engine_block_is_input_active(b, 2)) {
        bb_deactivate_input(b, 2);
        if (!initialized) {
            return extra_initialize(b, state) == NMO_ENGINE_BR_OK
                       ? NMO_ENGINE_BR_OK
                       : NMO_ENGINE_BR_PARAMETERERROR;
        }
    } else {
        active = (bb_local_int(b, 0, 0) & 0xFF) != 0;
    }
    if (!active || !initialized) {
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    if (exactness) {
        /* Every Exactness Frame frames, the frame's time is the one the speeds use */
        uint32_t counter = (uint32_t)bb_local_int(b, 9, 0) - 1u;
        if ((counter & 0x7FFFFFFFu) == 0) { /* read as a float: 0.0 or -0.0 */
            extra_set_local_float(b, 8, (float)(nmo_engine_block_delta_time(b) * 0.001));
            counter = (uint32_t)bb_input_int(b, 13, 2);
        }
        bb_set_local_int(b, 9, (int32_t)counter);
    }
    int status = NMO_ENGINE_BR_OK;
    switch (bb_local_int(b, 4, EXTRA_NONE)) {
    case EXTRA_IDLE: status = extra_idle(b, state); break;
    case EXTRA_AWAY: status = extra_away(b, state); break;
    case EXTRA_HOMING: status = extra_homing(b, state); break;
    default: break;
    }
    /* ExecuteExtra maps any failure to a parameter error ("Could'nt execute") */
    return status == NMO_ENGINE_BR_OK ? NMO_ENGINE_BR_ACTIVATENEXTFRAME
                                      : NMO_ENGINE_BR_PARAMETERERROR;
}

int tt_gravity_extra_callback(nmo_engine_block_t *b, uint32_t message)
{
    extra_state_t *state = (extra_state_t *)nmo_engine_block_value_state(b, sizeof(extra_state_t));
    if (state == NULL) {
        return NMO_ENGINE_BR_OK;
    }
    if (message == NMO_ENGINE_MSG_RESET || message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        if ((bb_local_int(b, 5, 0) & 0xFF) != 0) {
            extra_uninitialize(b, state);
        }
    } else if (message == NMO_ENGINE_MSG_LOAD) {
        state->count = 0;
        bb_set_local_int(b, 5, 0);
        bb_set_local_int(b, 0, 0);
    }
    return NMO_ENGINE_BR_OK;
}
