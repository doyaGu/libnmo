/** @file motion.c TT Toolbox motion blocks. */

#include "blocks.h"
#include "engine/sdk/nmo_engine_camera.h"

#include <math.h>

static nmo_vector_t entity_position(nmo_engine_block_t *block, nmo_object_id_t entity, nmo_object_id_t reference)
{
    float position[3] = {0};
    nmo_engine_block_entity_position(block, entity, reference, position);
    return (nmo_vector_t){position[0], position[1], position[2]};
}

static void set_entity_position(nmo_engine_block_t *block, nmo_object_id_t entity, nmo_vector_t position,
                                nmo_object_id_t reference)
{
    const float xyz[3] = {position.x, position.y, position.z};
    nmo_engine_block_set_entity_position(block, entity, reference, xyz, false);
}

typedef struct spring_settings {
    float axes[9];
    float max_distance;
} spring_settings_t;

static void read_spring(nmo_engine_block_t *b, void *result)
{
    spring_settings_t *s = result;
    if (!nmo_engine_block_try_read_inputs(b, 1, 9, sizeof(float), s->axes)) {
        for (int i = 0; i < 9; ++i) s->axes[i] = bb_input_float(b, i + 1, i < 3 ? 1.0f : 0.0f);
    }
    s->max_distance = bb_input_float(b, 11, 0.0f);
}

/* Only storage values belong in the decode. Object validity, positions
   and the time step must be read from the live scene on each call. */
typedef struct spring_tick {
    spring_settings_t settings;
    nmo_object_id_t object, frame;
    int32_t active;
} spring_tick_t;

static void decode_spring(nmo_engine_block_t *b, void *result)
{
    spring_tick_t *tick = result;
    tick->object = nmo_engine_block_get_input_object(b, 0);
    tick->frame = nmo_engine_block_get_input_object(b, 10);
    tick->active = bb_local_int(b, 0, 0);
    read_spring(b, &tick->settings);
}

/* The block stores the scaled force before combining spring response and
   momentum. The intermediate displacement stays in register precision. */
static float advance_dynamic_position(float position, float distance, float offset,
                                      float force, float delta, float damping)
{
    const double response = ((double)distance - offset) * force;
    const double momentum = (double)delta * damping;
    return (float)((response + momentum) + position);
}

/*
 * TT Set Dynamic Position: each frame the target follows the object like a
 * spring (Force, Damping and Offset per axis, in the coordinate system's
 * space given one), kept within MaxDistance2Target of it.
 */
int tt_toolbox_set_dynamic_position(nmo_engine_block_t *b)
{
    nmo_object_id_t target = toolbox_target_entity(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    const uint64_t inputs = (1u << 12) - 1u;
    spring_tick_t tick;
    nmo_object_id_t frame, object;
    bool status = false;
    if (nmo_engine_block_resume_parameters(b, inputs, 1, decode_spring, &tick, sizeof(tick))) {
        frame = toolbox_entity(b, tick.frame);
        object = tick.object;
        status = tick.active != 0;
    } else {
        frame = toolbox_input_entity(b, 10);
        if (nmo_engine_block_is_input_active(b, 1)) {
            bb_deactivate_input(b, 1);
            int32_t off = 0;
            nmo_engine_block_set_local_value(b, 0, &off, sizeof(off));
        } else {
            if (nmo_engine_block_is_input_active(b, 0)) {
                bb_deactivate_input(b, 0);
                bb_activate_output(b, 0);
                int32_t on = 1;
                nmo_engine_block_set_local_value(b, 0, &on, sizeof(on));
                nmo_vector_t start = entity_position(b, target, frame);
                nmo_engine_block_set_local_value(b, 1, &start, sizeof(start));
                return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
            }
            status = bb_local_int(b, 0, 0) != 0;
        }
        object = nmo_engine_block_get_input_object(b, 0);
    }
    float xyz[3];
    if (nmo_engine_block_entity_position(b, object, frame, xyz) != NMO_OK)
        return NMO_ENGINE_BR_OWNERERROR;
    nmo_vector_t object_position = {xyz[0], xyz[1], xyz[2]};
    nmo_vector_t old_target = {0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_local_value(b, 1, &old_target, sizeof(old_target));
    nmo_vector_t target_position = entity_position(b, target, frame);
    nmo_engine_block_set_local_value(b, 1, &target_position, sizeof(target_position));
    nmo_vector_t delta = {target_position.x - old_target.x, target_position.y - old_target.y,
                          target_position.z - old_target.z};
    nmo_vector_t offset_to = {object_position.x - target_position.x,
                              object_position.y - target_position.y,
                              object_position.z - target_position.z};
    const double factor = (double)nmo_engine_block_delta_time(b) * 0.001f;
    /* The previous position can alias a spring input. Revalidate the
       dependency set after writing it, even on a resumed tick. Computed
       sources always use the original order and are never read twice. */
    if (!nmo_engine_block_try_decode_parameters(b, inputs, 1, decode_spring, &tick, sizeof(tick))) {
        const uint64_t pins = (0x1ffu << 1) | (1u << 11);
        nmo_engine_block_decode_parameters(b, pins, 0, read_spring, &tick.settings, sizeof(tick.settings));
    }
    const float *axes = tick.settings.axes;
    const float force[3] = {(float)(axes[0] * factor), (float)(axes[1] * factor),
                            (float)(axes[2] * factor)};
    const float *damping = axes + 3;
    const float *offset = axes + 6;
    float max_distance = tick.settings.max_distance;
    target_position.x = advance_dynamic_position(target_position.x, offset_to.x, offset[0],
                                                 force[0], delta.x, damping[0]);
    target_position.y = advance_dynamic_position(target_position.y, offset_to.y, offset[1],
                                                 force[1], delta.y, damping[1]);
    target_position.z = advance_dynamic_position(target_position.z, offset_to.z, offset[2],
                                                 force[2], delta.z, damping[2]);
    object_position.x -= target_position.x;
    object_position.y -= target_position.y;
    object_position.z -= target_position.z;
    bool at_object = object_position.x == 0.0f && object_position.y == 0.0f &&
                     object_position.z == 0.0f;
    float distance = at_object ? 0.0f : nmo_vector_magnitude(&object_position);
    nmo_vector_t vector = {0.0f, 0.0f, 0.0f};
    if (distance > max_distance && max_distance > 0.0f) {
        vector = object_position;
        vector.x *= max_distance;
        vector.y *= max_distance;
        vector.z *= max_distance;
        target_position.x = delta.x - vector.x;
        target_position.y = delta.y - vector.y;
        target_position.z = delta.z - vector.z;
    }
    set_entity_position(b, target, target_position, frame);
    nmo_engine_block_set_output_value(b, 0, &vector, sizeof(vector));
    if (status) {
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    bb_activate_output(b, 1);
    return NMO_ENGINE_BR_OK;
}

/* SquareMagnitude-based normalisation, as the DLL inlines it (no zero test) */
static nmo_vector_t unit_of(const nmo_vector_t *v)
{
    double inv = 1.0 / sqrt((double)(v->x * v->x + v->y * v->y + v->z * v->z));
    return (nmo_vector_t){(float)(inv * v->x), (float)(v->y * inv), (float)(v->z * inv)};
}

/*
 * TT Homing Missile: the target flies at Missilespeed (per second) toward
 * Destination, its velocity turned toward it by Adaptationspeed each frame
 * (In starts it straight at it), facing where it flies; Target Reach once it
 * is within the destination's radius, else Loop Out.
 */
int tt_toolbox_homing_missile(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t missile = toolbox_target_entity(b), destination = toolbox_input_entity(b, 0);
    if (missile == 0 || destination == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_vector_t from = entity_position(b, missile, 0);
    nmo_vector_t to = entity_position(b, destination, 0);
    nmo_vector_t offset = {to.x - from.x, to.y - from.y, to.z - from.z};
    float speed = (float)(nmo_engine_block_delta_time(b) * 0.001 * bb_input_float(b, 1, 1.0f));
    nmo_vector_t velocity = {0, 0, 0};
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        nmo_vector_t u = unit_of(&offset);
        velocity = (nmo_vector_t){u.x * speed, u.y * speed, u.z * speed};
    } else {
        nmo_engine_block_get_output_value(b, 0, &velocity, sizeof(velocity));
        bb_deactivate_input(b, 1);
    }
    float adapt = bb_input_float(b, 2, 0.5f);
    nmo_vector_t toward = unit_of(&offset), heading = unit_of(&velocity);
    float keep = (float)(1.0 - adapt);
    velocity = (nmo_vector_t){heading.x * keep + toward.x * adapt, heading.y * keep + toward.y * adapt,
                              keep * heading.z + toward.z * adapt};
    nmo_vector_normalize(&velocity);
    velocity = (nmo_vector_t){velocity.x * speed, velocity.y * speed, velocity.z * speed};
    nmo_vector_t dir = unit_of(&velocity);
    nmo_vector_t world_up = {0, 1, 0};
    nmo_vector_t right = nmo_vector_cross(&world_up, &dir);
    nmo_vector_normalize(&right);
    nmo_vector_t up = nmo_vector_cross(&dir, &right);
    nmo_vector_normalize(&up);
    nmo_vector_t next = {velocity.x + from.x, velocity.y + from.y, velocity.z + from.z};
    const nmo_vector_t axes[3] = {right, up, dir};
    nmo_engine_block_set_entity_orientation(b, missile, 0, axes, false);
    set_entity_position(b, missile, next, 0);
    nmo_engine_block_set_output_value(b, 0, &velocity, sizeof(velocity));
    const nmo_vector_t remaining = {next.x - to.x, next.y - to.y, next.z - to.z};
    float distance = (float)sqrt((double)(remaining.z * remaining.z + remaining.y * remaining.y + remaining.x * remaining.x));
    bb_activate_output(b, nmo_engine_entity_radius(engine, destination) <= distance ? 1 : 0);
    return NMO_ENGINE_BR_OK;
}

enum { FOLLOW_TIME_BASED, FOLLOW_INIT_ACT_POS, FOLLOW_VIEW_OLD, FOLLOW_CAM_OLD, FOLLOW_OLD_DELTA, FOLLOW_INIT };

/*
 * TT FollowCamera: a target camera chasing Target Entity: its target eases
 * toward the entity's View Offset point and the camera toward its Camera
 * Offset point (by the attenuations a frame, scaled by the averaged frame
 * time when Time Based), pushed back by Back Attenuation when nearer the
 * entity than the offset. On starts from the camera and its target where
 * they are (Init, set on load and script activation and never cleared);
 * the InitActPos setting is unused. The DLL positions the camera's target
 * (no LookAt) and needs one; without a target here the view point is only
 * tracked.
 */
int tt_toolbox_follow_camera(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t camera = toolbox_target_entity(b);
    if (camera == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t camera_id = nmo_engine_block_target(b);
    nmo_object_id_t view = toolbox_entity(b, nmo_engine_camera_target(engine, camera_id));
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t entity = toolbox_input_entity(b, 0);
    nmo_vector_t view_offset = toolbox_input_vector(b, 1, 0.0f, 0.0f, 0.0f);
    float view_att = bb_input_float(b, 2, 1.0f);
    nmo_vector_t cam_offset = toolbox_input_vector(b, 3, 0.0f, 0.0f, 0.0f);
    float cam_att = bb_input_float(b, 4, 1.0f);
    float fov = bb_input_float(b, 5, 0.0f);
    float back_att = bb_input_float(b, 6, 0.25f);
    float world[16];
    if (nmo_engine_entity_world_matrix(engine, camera, world) && world[0] < 0.0f) {
        world[0] = fabsf(world[0]);
        world[5] = fabsf(world[5]);
        nmo_engine_block_set_entity_matrix(b, camera, world, false, false);
    }
    nmo_engine_camera_set_fov(engine, camera_id, fov);
    if (entity == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR; /* the DLL transforms through a missing entity */
    }
    nmo_vector_t view_goal, cam_goal;
    nmo_engine_entity_transform_point(engine, entity, &view_offset, false, &view_goal);
    nmo_engine_entity_transform_point(engine, entity, &cam_offset, false, &cam_goal);
    nmo_vector_t view_old = {0, 0, 0}, cam_old = {0, 0, 0};
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        if (bb_local_int(b, FOLLOW_INIT, 0) != 0) {
            cam_old = entity_position(b, camera, 0);
            view_old = view != 0 ? entity_position(b, view, 0) : view_goal;
        } else {
            view_old = view_goal;
            cam_old = cam_goal;
        }
        nmo_engine_block_set_local_value(b, FOLLOW_VIEW_OLD, &view_old, sizeof(view_old));
        nmo_engine_block_set_local_value(b, FOLLOW_CAM_OLD, &cam_old, sizeof(cam_old));
        float delta = nmo_engine_block_delta_time(b);
        nmo_engine_block_set_local_value(b, FOLLOW_OLD_DELTA, &delta, sizeof(delta));
    }
    nmo_engine_block_get_local_value(b, FOLLOW_VIEW_OLD, &view_old, sizeof(view_old));
    nmo_engine_block_get_local_value(b, FOLLOW_CAM_OLD, &cam_old, sizeof(cam_old));
    nmo_vector_t view_delta = {view_goal.x - view_old.x, view_goal.y - view_old.y, view_goal.z - view_old.z};
    nmo_vector_t cam_delta = {cam_goal.x - cam_old.x, cam_goal.y - cam_old.y, cam_goal.z - cam_old.z};
    if (bb_local_int(b, FOLLOW_TIME_BASED, 0) != 0) {
        float delta = nmo_engine_block_delta_time(b);
        float old = bb_local_float(b, FOLLOW_OLD_DELTA, 0.0f);
        float most = (float)(delta * 1.1);
        if (old > most) {
            delta = most;
        }
        float least = (float)(delta - delta * 0.1);
        if (old >= least) {
            least = delta;
        }
        float average = (float)((old * 4.0f + least) * 0.2);
        view_att = (float)(average * view_att * 0.07);
        view_att = view_att < 0.0f ? 0.0f : view_att > 1.0f ? 1.0f : view_att;
        cam_att = (float)(average * cam_att * 0.07);
        cam_att = cam_att < 0.0f ? 0.0f : cam_att > 1.0f ? 1.0f : cam_att;
        nmo_engine_block_set_local_value(b, FOLLOW_OLD_DELTA, &average, sizeof(average));
    }
    view_old = (nmo_vector_t){view_delta.x * view_att + view_old.x, view_delta.y * view_att + view_old.y,
                              view_delta.z * view_att + view_old.z};
    cam_old = (nmo_vector_t){cam_delta.x * cam_att + cam_old.x, cam_delta.y * cam_att + cam_old.y,
                             cam_delta.z * cam_att + cam_old.z};
    nmo_vector_t local;
    nmo_engine_entity_transform_point(engine, entity, &cam_old, true, &local);
    if (nmo_vector_magnitude(&cam_offset) > nmo_vector_magnitude(&local)) {
        cam_old = (nmo_vector_t){(cam_goal.x - cam_old.x) * back_att + cam_old.x,
                                 (cam_goal.y - cam_old.y) * back_att + cam_old.y,
                                 (cam_goal.z - cam_old.z) * back_att + cam_old.z};
    }
    if (view != 0) {
        set_entity_position(b, view, view_old, 0);
    }
    set_entity_position(b, camera, cam_old, 0);
    nmo_engine_block_set_local_value(b, FOLLOW_VIEW_OLD, &view_old, sizeof(view_old));
    nmo_engine_block_set_local_value(b, FOLLOW_CAM_OLD, &cam_old, sizeof(cam_old));
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* TT FollowCamera's callback: Init on load, a new scene and script activation (and attach in CK) */
int tt_toolbox_follow_camera_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD || message == NMO_ENGINE_MSG_NEWSCENE ||
        message == NMO_ENGINE_MSG_ACTIVATESCRIPT) {
        bb_set_local_int(b, FOLLOW_INIT, 1);
    }
    return NMO_ENGINE_BR_OK;
}
