/**
 * @file 3dtransfo.c
 * @brief Ports of the 3D Transformations building blocks, on the engine's 3D
 *        entities.
 *
 * Each function does what the block's function in 3DTransfo.dll does (the
 * reference is the Ballanced source of the blocks, or the DLL where they
 * differ). TT LookAt (TT_Toolbox_RT.dll) is here with Look At. "Hierarchy"
 * means the children move along: CK passes its opposite as KeepChildren. Play
 * Animation 3D Entity and Play Global Animation keep their progression, the
 * step the animation shows.
 */

#include "../block_util.h"
#include "3dtransfo.h"

#include "engine/nmo_engine_animation.h"
#include "engine/nmo_engine_render.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_type_guids.h"

#include <math.h>
#include <string.h>

static nmo_object_id_t live_entity(nmo_engine_block_t *block, nmo_object_id_t id)
{
    nmo_engine_entity_handle_t entity;
    return nmo_engine_entity_handle(nmo_engine_block_engine(block), id, &entity) ? id : 0;
}

static nmo_object_id_t target_entity(nmo_engine_block_t *block)
{
    return live_entity(block, nmo_engine_block_target(block));
}

static nmo_object_id_t input_entity(nmo_engine_block_t *block, int pos)
{
    return live_entity(block, nmo_engine_block_get_input_object(block, pos));
}

static nmo_vector_t input_vector(nmo_engine_block_t *block, int pos, float x, float y, float z)
{
    nmo_vector_t value = {x, y, z};
    nmo_engine_block_get_input_value(block, pos, &value, sizeof(value));
    return value;
}

static nmo_vector_t entity_position(nmo_engine_block_t *block, nmo_object_id_t entity,
                                   nmo_object_id_t reference)
{
    float xyz[3] = {0};
    nmo_engine_block_entity_position(block, entity, reference, xyz);
    return (nmo_vector_t){xyz[0], xyz[1], xyz[2]};
}

static nmo_vector_t point_to_world(nmo_engine_block_t *block, nmo_object_id_t entity,
                                  nmo_vector_t point)
{
    const float local[3] = {point.x, point.y, point.z};
    float world[3];
    nmo_engine_block_entity_point_to_world(block, entity, local, world);
    return (nmo_vector_t){world[0], world[1], world[2]};
}

static void set_position(nmo_engine_block_t *block, nmo_object_id_t entity,
                         nmo_vector_t point, nmo_object_id_t reference, bool keep_children)
{
    const float xyz[3] = {point.x, point.y, point.z};
    nmo_engine_block_set_entity_position(block, entity, reference, xyz, keep_children);
}

static nmo_matrix_t world_matrix(nmo_engine_block_t *block, nmo_object_id_t entity)
{
    float values[16] = {0};
    nmo_engine_entity_world_matrix(nmo_engine_block_engine(block), entity, values);
    nmo_matrix_t matrix;
    memcpy(matrix.m, values, sizeof(values));
    return matrix;
}

static bool curve_position(nmo_engine_block_t *block, nmo_object_id_t curve, float step,
                           nmo_vector_t *out)
{
    float point[3];
    if (!nmo_engine_curve_position(nmo_engine_block_engine(block), curve, step, point)) {
        return false;
    }
    *out = (nmo_vector_t){point[0], point[1], point[2]};
    return true;
}

/* ============================================================================
 * Animations
 * ============================================================================ */

/*
 * Play Animation 3D Entity (PlayAnimEntity): the animation's progression
 * from 0 to 1 over Duration, One Loop Played each time it passes 1; without
 * Loop it stays at 1 and stops. The animation takes that step through the
 * progression curve (A_CurveInterpolation).
 */
/* A_CurveInterpolation: the step out, then the animation at the curve's Y of it */
static void play_animation_step(nmo_engine_block_t *b, nmo_object_id_t animation, float step,
                                nmo_object_id_t curve_id)
{
    nmo_engine_block_set_local_value(b, 0, &step, sizeof(step));
    nmo_engine_block_set_output_value(b, 0, &step, sizeof(step));
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    float y = nmo_engine_parameter_curve_y(engine, curve_id, step);
    nmo_engine_animation_set_step(engine, animation, y);
}

static int bb_set_animation_step_entity(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t animation = nmo_engine_block_get_input_object(b, 0);
    if (nmo_engine_object_class(nmo_engine_block_engine(b), animation) == 0) {
        return NMO_ENGINE_BR_OK;
    }
    float step = bb_input_float(b, 1, 0);
    nmo_engine_object_animation_set_step(nmo_engine_block_engine(b), animation, step);
    return NMO_ENGINE_BR_OK;
}

static int bb_play_animation(nmo_engine_block_t *b)
{
    nmo_object_id_t animation = nmo_engine_block_get_input_object(b, 0);
    if (animation == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    float duration = 5000.0f;
    if (nmo_guid_equals(nmo_engine_block_input_parameter_type(b, 1), CKPGUID_INT)) {
        duration = (float)bb_input_int(b, 1, 5000); /* back compatibility */
    } else {
        duration = bb_input_float(b, 1, 5000.0f);
    }
    if (duration < 0.001f) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t curve_id = nmo_engine_block_read_input_source(b, 2);
    bool loop = bb_input_int(b, 3, 1) != 0;
    float step = 0.0f;
    nmo_engine_block_get_local_value(b, 0, &step, sizeof(step));
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    step += nmo_engine_block_delta_time(b) / duration;
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        step = 0.0f;
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, nmo_engine_block_owner(b), 0);
    }
    int result = NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    if (step > 1.0f) {
        bb_activate_output(b, 0);
        if (loop) {
            step -= (float)(int)step;
        } else {
            step = 1.0f;
            result = NMO_ENGINE_BR_OK;
        }
    }
    play_animation_step(b, animation, step, curve_id);
    return result;
}

static int bb_set_global_animation_step(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t animation = nmo_engine_block_get_input_object(b, 0);
    float step = bb_input_float(b, 1, 0);
    if (nmo_engine_object_class(nmo_engine_block_engine(b), animation) != 0) {
        nmo_engine_animation_reset_characters(nmo_engine_block_engine(b), animation, false);
        nmo_engine_animation_set_step(nmo_engine_block_engine(b), animation, step);
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * Play Global Animation (PlayGlobalAnim): Play Animation 3D Entity for an
 * animation that moves several entities. On also puts the characters of
 * the body parts a keyed animation moves back at the origin. Without an
 * animation the progression is not kept, as in the original.
 */
static int bb_play_global_animation(nmo_engine_block_t *b)
{
    nmo_object_id_t animation = nmo_engine_block_get_input_object(b, 0);
    float duration = 5000.0f;
    if (nmo_guid_equals(nmo_engine_block_input_parameter_type(b, 1), CKPGUID_INT)) {
        duration = (float)bb_input_int(b, 1, 5000); /* back compatibility */
    } else {
        duration = bb_input_float(b, 1, 5000.0f);
    }
    if (duration < 0.001f) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t curve_id = nmo_engine_block_read_input_source(b, 2);
    bool loop = bb_input_int(b, 3, 1) != 0;
    float step = 0.0f;
    nmo_engine_block_get_local_value(b, 0, &step, sizeof(step));
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    step += nmo_engine_block_delta_time(b) / duration;
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        step = 0.0f;
        nmo_engine_animation_reset_characters(nmo_engine_block_engine(b), animation, true);
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, animation, 0);
    }
    int result = NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    if (step > 1.0f) {
        bb_activate_output(b, 0);
        if (loop) {
            step -= (float)(int)step;
        } else {
            step = 1.0f;
            result = NMO_ENGINE_BR_OK;
        }
    }
    if (animation != 0) {
        play_animation_step(b, animation, step, curve_id);
    }
    return result;
}

static void apply_scale(nmo_engine_block_t *b, nmo_object_id_t target,
                        nmo_vector_t scale, bool keep, bool absolute)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (nmo_engine_object_is_derived_from(engine, target, NMO_CID_SPRITE3D)) {
        nmo_vector2_t size = {scale.x, scale.y};
        if (!absolute) {
            nmo_vector2_t previous;
            if (!nmo_engine_sprite3d_get(engine, target, &previous, NULL)) return;
            size.x *= previous.x;
            size.y *= previous.y;
        }
        nmo_engine_sprite3d_set_size(engine, target, size);
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    } else if (absolute) {
        const float xyz[3] = {scale.x, scale.y, scale.z};
        nmo_engine_block_set_entity_scale(b, target, xyz, keep, true);
    } else {
        nmo_engine_block_scale_entity(b, target, &scale, keep);
    }
}

static int bb_set_scale(nmo_engine_block_t *b)
{
    nmo_object_id_t target = target_entity(b);
    if (target == 0) return NMO_ENGINE_BR_OWNERERROR;
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_vector_t scale = input_vector(b, 0, 1, 1, 1);
    apply_scale(b, target, scale, bb_keep_children(b, 1), true);
    return NMO_ENGINE_BR_OK;
}

/* Scale (AddScale): multiply local axes or sprite dimensions, or set them with Absolute. */
static int bb_scale(nmo_engine_block_t *b)
{
    nmo_object_id_t target = target_entity(b);
    if (target == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_vector_t scale = input_vector(b, 0, 1, 1, 1);
    bool keep = bb_keep_children(b, 1);
    bool absolute = bb_input_int(b, 2, 0) != 0;
    apply_scale(b, target, scale, keep, absolute);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Set Parent: the target keeps its place in the world under its new parent. */
static int bb_set_parent(nmo_engine_block_t *b)
{
    nmo_object_id_t entity = target_entity(b);
    if (entity == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_block_set_entity_parent(b, entity, input_entity(b, 0));
    return NMO_ENGINE_BR_OK;
}

/* Add Child keeps the child's world pose; rejected attachments still finish. */
static int bb_add_child(nmo_engine_block_t *b)
{
    nmo_object_id_t parent = target_entity(b);
    if (parent == 0) return NMO_ENGINE_BR_OWNERERROR;
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t child = input_entity(b,0);
    if (child != 0) nmo_engine_block_set_entity_parent(b, child, parent);
    return NMO_ENGINE_BR_OK;
}

/* Rotate: about an axis of the referential's space (the world's without one). */
static int bb_rotate(nmo_engine_block_t *b)
{
    nmo_object_id_t entity = target_entity(b);
    if (entity == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_vector_t axis = input_vector(b, 0, 0.0f, 1.0f, 0.0f);
    float angle = bb_input_float(b, 1, 0.01f);
    nmo_object_id_t reference = input_entity(b, 2);
    bool keep = bb_keep_children(b, 3);
    nmo_engine_block_rotate_entity(b, entity, reference, &axis, angle, keep);
    return NMO_ENGINE_BR_OK;
}

/* Rotate Around updates orientation before sampling the position in Ref. */
static int bb_rotate_around(nmo_engine_block_t *b)
{
    nmo_object_id_t entity = target_entity(b);
    if (entity == 0) return NMO_ENGINE_BR_OWNERERROR;
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_vector_t axis = input_vector(b,0,0,1,0);
    float angle = bb_input_float(b,1,0);
    nmo_object_id_t reference = input_entity(b,2);
    bool keep = bb_keep_children(b,4);
    if (!bb_input_int(b,3,1)) nmo_engine_block_rotate_entity(b, entity, reference, &axis, angle, keep);
    nmo_vector_t point = entity_position(b, entity, reference), rotated;
    nmo_matrix_t rotation; nmo_matrix_from_rotation(&rotation,&axis,angle);
    nmo_vector_transform_direction(&rotated, &rotation, &point);
    set_position(b, entity, rotated, reference, keep);
    return NMO_ENGINE_BR_OK;
}

static nmo_vector_t normalized(nmo_vector_t vector)
{
    nmo_vector_normalize_unchecked(&vector);
    return vector;
}

static void orientation_frame(nmo_vector_t dir, nmo_vector_t up, nmo_vector_t axes[3])
{
    axes[2] = normalized(dir);
    float dot = up.x*axes[2].x+up.y*axes[2].y+up.z*axes[2].z;
    axes[1] = normalized((nmo_vector_t){up.x-dot*axes[2].x,up.y-dot*axes[2].y,up.z-dot*axes[2].z});
    axes[0] = nmo_vector_cross(&axes[1],&axes[2]);
}

/* Map the chosen local frame onto the desired frame before applying Ref. */
static int bb_set_orientation(nmo_engine_block_t *b)
{
    nmo_object_id_t entity = target_entity(b);
    if (entity == 0) return NMO_ENGINE_BR_OWNERERROR;
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_vector_t dir = input_vector(b,0,0,0,1), up = input_vector(b,1,0,1,0);
    bool keep = bb_keep_children(b,2);
    nmo_object_id_t reference = input_entity(b,3);
    nmo_vector_t local_dir = input_vector(b,4,0,0,1), local_up = input_vector(b,5,0,1,0);
    nmo_vector_t desired[3], local[3], axes[3];
    orientation_frame(dir,up,desired); orientation_frame(local_dir,local_up,local);
    const float components[3][3] = {{local[0].x,local[1].x,local[2].x},
        {local[0].y,local[1].y,local[2].y},{local[0].z,local[1].z,local[2].z}};
    for (int i = 0; i < 3; i++) {
        axes[i].x = components[i][0]*desired[0].x+components[i][1]*desired[1].x+components[i][2]*desired[2].x;
        axes[i].y = components[i][0]*desired[0].y+components[i][1]*desired[1].y+components[i][2]*desired[2].y;
        axes[i].z = components[i][0]*desired[0].z+components[i][1]*desired[1].z+components[i][2]*desired[2].z;
    }
    nmo_engine_block_set_entity_orientation(b, entity, reference, axes, keep);
    return NMO_ENGINE_BR_OK;
}

/* Set Quaternion Orientation always restores local scale after the new pose. */
static int bb_set_quaternion_orientation(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t entity = target_entity(b);
    if (entity == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_quaternion_t quaternion = {0,0,0,1};
    nmo_engine_block_get_input_value(b,0,&quaternion,sizeof(quaternion));
    bool keep = bb_keep_children(b,1);
    nmo_object_id_t reference = input_entity(b,2);
    nmo_engine_block_set_entity_quaternion_unchecked(b, entity, reference, &quaternion, keep, true);
    return NMO_ENGINE_BR_OK;
}

/*
 * Set Euler Orientation: the axes of the angles' rotation. An old block
 * (Merge Angles Params off, with four inputs or more) has the three angles
 * as three inputs.
 */
static int bb_get_euler_orientation(nmo_engine_block_t *b)
{
    nmo_object_id_t entity = target_entity(b);
    if (entity == 0) return NMO_ENGINE_BR_OWNERERROR;
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    float x, y, z;
    nmo_matrix_t world = world_matrix(b, entity);
    nmo_matrix_to_euler(&world, &x, &y, &z);
    bb_set_output_float(b, 0, x);
    bb_set_output_float(b, 1, y);
    bb_set_output_float(b, 2, z);
    return NMO_ENGINE_BR_OK;
}

static int bb_set_euler_orientation(nmo_engine_block_t *b)
{
    nmo_object_id_t entity = target_entity(b);
    if (entity == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    bool merged = bb_local_int(b, 0, 0) != 0 || nmo_engine_block_input_parameter_count(b) == 3;
    int offset = 0;
    nmo_vector_t angles = {0.0f, 0.0f, 0.0f};
    if (merged) {
        angles = input_vector(b, 0, 0.0f, 0.0f, 0.0f);
    } else {
        offset = 2;
        angles.x = bb_input_float(b, 0, 0.0f);
        angles.y = bb_input_float(b, 1, 0.0f);
        angles.z = bb_input_float(b, 2, 0.0f);
    }
    bool keep = bb_keep_children(b, 1 + offset);
    nmo_matrix_t m;
    nmo_matrix_from_euler(&m, angles.x, angles.y, angles.z);
    const nmo_vector_t axes[] = {
        {m.m[0][0], m.m[0][1], m.m[0][2]},
        {m.m[1][0], m.m[1][1], m.m[1][2]},
        {m.m[2][0], m.m[2][1], m.m[2][2]},
    };
    nmo_engine_block_set_entity_orientation(b, entity, input_entity(b, 2 + offset), axes, keep);
    return NMO_ENGINE_BR_OK;
}

/* ============================================================================
 * Look At
 * ============================================================================ */

static nmo_vector_t vector_toward(const nmo_vector_t *from, const nmo_vector_t *to, float speed)
{
    nmo_vector_t v = {from->x + speed * (to->x - from->x), from->y + speed * (to->y - from->y),
                      from->z + speed * (to->z - from->z)};
    return v;
}

static int bb_look_at_pos(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t entity = target_entity(b);
    if (entity == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_vector_t from = entity_position(b, entity, 0);
    nmo_vector_t to = input_vector(b, 0, 0, 0, 0);
    float speed = bb_input_float(b, 1, 1);
    bool keep = bb_keep_children(b, 2);
    nmo_vector_t dir = {to.x-from.x, to.y-from.y, to.z-from.z};
    if (dir.x != 0 || dir.y != 0 || dir.z != 0) {
        dir = normalized(dir);
        nmo_matrix_t world = world_matrix(b, entity);
        nmo_vector_t old = normalized((nmo_vector_t){world.m[2][0], world.m[2][1], world.m[2][2]});
        dir = vector_toward(&old, &dir, speed);
        nmo_vector_t up = {0, 1, 0};
        nmo_vector_t right = nmo_vector_cross(&up, &dir);
        up = nmo_vector_cross(&dir, &right);
        dir = normalized(dir);
        right = normalized(right);
        up = normalized(up);
        float scale[3];
        nmo_engine_block_entity_scale(b, entity, true, scale);
        const nmo_vector_t axes[] = {right, up, dir};
        nmo_engine_block_set_entity_orientation(b, entity, 0, axes, keep);
        nmo_engine_block_set_entity_scale(b, entity, scale, false, true);
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * BB_Orientate (3DTrans.cpp): the axis `dir_mode` names (1 X, 3 Y, 5 Z; the
 * even modes the opposite) turned `speed` of the way toward `dir`, about the
 * up vector, then rolled about it; the local scale kept.
 */
nmo_vector_t bb_virtools_orientate(nmo_engine_block_t *b, nmo_object_id_t entity,
                                   nmo_vector_t dir, int32_t dir_mode, float roll,
                                   nmo_vector_t up, float speed, bool keep)
{
    float scale[3];
    if (nmo_engine_block_entity_scale(b, entity, true, scale) != NMO_OK) return up;
    if ((dir_mode & 1) == 0) {
        dir.x = -dir.x, dir.y = -dir.y, dir.z = -dir.z;
    }
    up.x *= 0.5f;
    up.z *= 0.5f;
    nmo_vector_t current[3] = {0};
    nmo_engine_block_entity_orientation(b, entity, current);
    nmo_vector_t right;
    switch (dir_mode) {
    case 5: /* Z */
    case 6: /* -Z */
        if (up.x > 1.5f) {
            up = current[1];
        }
        dir = vector_toward(&current[2], &dir, speed);
        right = nmo_vector_cross(&up, &dir);
        up = nmo_vector_cross(&dir, &right);
        nmo_vector_normalize(&dir);
        nmo_vector_normalize(&right);
        nmo_vector_normalize(&up);
        nmo_engine_block_set_entity_orientation(b, entity, 0,
            (nmo_vector_t[]){right, up, dir}, keep);
        if (roll != 0.0f) {
            const nmo_vector_t axis = {0.0f, 0.0f, 1.0f};
            nmo_engine_block_rotate_entity(b, entity, entity, &axis, roll, keep);
        }
        break;
    case 1: /* X */
    case 2: /* -X */
        if (up.x > 1.5f) {
            up = current[1];
        }
        dir = vector_toward(&current[0], &dir, speed);
        right = nmo_vector_cross(&dir, &up);
        up = nmo_vector_cross(&right, &dir);
        nmo_vector_normalize(&dir);
        nmo_vector_normalize(&right);
        nmo_vector_normalize(&up);
        nmo_engine_block_set_entity_orientation(b, entity, 0,
            (nmo_vector_t[]){dir, up, right}, keep);
        if (roll != 0.0f) {
            const nmo_vector_t axis = {1.0f, 0.0f, 0.0f};
            nmo_engine_block_rotate_entity(b, entity, entity, &axis, roll, keep);
        }
        break;
    case 3: /* Y */
    case 4: /* -Y */
        if (up.x > 1.5f) {
            up = current[2];
        }
        dir = vector_toward(&current[1], &dir, speed);
        right = nmo_vector_cross(&dir, &up);
        up = nmo_vector_cross(&dir, &right);
        nmo_vector_normalize(&dir);
        nmo_vector_normalize(&right);
        nmo_vector_normalize(&up);
        nmo_engine_block_set_entity_orientation(b, entity, 0,
            (nmo_vector_t[]){up, dir, right}, keep);
        if (roll != 0.0f) {
            const nmo_vector_t axis = {0.0f, 1.0f, 0.0f};
            nmo_engine_block_rotate_entity(b, entity, entity, &axis, roll, keep);
        }
        break;
    default:
        break;
    }
    nmo_engine_block_set_entity_scale(b, entity, scale, false, true);
    return up;
}

/* The Following Speed of a Look At: per 1/0.07 ms when Time Based, at most all the way. */
static float look_speed(nmo_engine_block_t *b, float speed)
{
    if (bb_local_int(b, 0, 0) != 0) {
        speed *= nmo_engine_block_delta_time(b) * 0.07f;
    }
    return speed > 1.0f ? 1.0f : speed;
}

/*
 * Look At: the target's direction axis turned toward a point (of the
 * referential's space), or toward an entity (the old block, with three inputs).
 */
static int bb_look_at(nmo_engine_block_t *b)
{
    nmo_object_id_t entity = target_entity(b);
    if (entity == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_vector_t from = entity_position(b, entity, 0), to;
    float speed = 1.0f;
    if (nmo_engine_block_input_parameter_count(b) == 4) {
        nmo_vector_t point = input_vector(b, 0, 0.0f, 0.0f, 0.0f);
        nmo_object_id_t ref = input_entity(b, 1);
        speed = bb_input_float(b, 2, 1.0f);
        if (ref != 0) {
            to = point_to_world(b, ref, point);
        } else {
            to = point;
        }
    } else {
        nmo_object_id_t toward = input_entity(b, 0);
        speed = bb_input_float(b, 1, 1.0f);
        if (toward != 0) {
            to = entity_position(b, toward, 0);
        } else {
            to.x = to.y = to.z = 0.0f;
        }
    }
    speed = look_speed(b, speed);
    nmo_vector_t dir = {to.x - from.x, to.y - from.y, to.z - from.z};
    if (dir.x != 0.0f || dir.y != 0.0f || dir.z != 0.0f) {
        nmo_vector_normalize(&dir);
        const nmo_vector_t up = {0.0f, 1.0f, 0.0f};
        bb_virtools_orientate(b, entity, dir, bb_local_int(b, 1, 5), bb_local_float(b, 2, 0.0f), up,
                  speed, false);
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT LookAt: Look At with the direction's components cleared as asked
 * (the three inputs all read "look X-Axis", as in the original).
 */
static int bb_tt_look_at(nmo_engine_block_t *b)
{
    nmo_object_id_t entity = target_entity(b);
    if (entity == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_vector_t point = input_vector(b, 0, 0.0f, 0.0f, 0.0f), to;
    nmo_object_id_t ref = input_entity(b, 1);
    float speed = bb_input_float(b, 2, 1.0f);
    bool clear = bb_input_int(b, 4, 1) != 0;
    nmo_vector_t from = entity_position(b, entity, 0);
    if (ref != 0) {
        to = point_to_world(b, ref, point);
    } else {
        to = point;
    }
    speed = look_speed(b, speed);
    nmo_vector_t dir = {to.x - from.x, to.y - from.y, to.z - from.z};
    if (dir.x != 0.0f || dir.y != 0.0f || dir.z != 0.0f) {
        if (clear) {
            dir.x = dir.y = dir.z = 0.0f;
        }
        if (nmo_vector_magnitude(&dir) != 0.0f) {
            nmo_vector_normalize(&dir);
        }
        const nmo_vector_t up = {0.0f, 1.0f, 0.0f};
        bb_virtools_orientate(b, entity, dir, bb_local_int(b, 1, 5), bb_local_float(b, 2, 0.0f), up,
                  speed, false);
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int position_on_curve_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_RESET) {
        const nmo_vector_t up = {99,0,0};
        if (nmo_engine_block_set_local_value(b,0,&up,sizeof(up)) != NMO_OK) return NMO_ENGINE_BR_GENERICERROR;
    }
    return NMO_ENGINE_BR_OK;
}

/* Position On Curve follows a sampled tangent, then banks about its chosen local axis. */
static int bb_position_on_curve(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t entity = target_entity(b);
    if (entity == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t curve = nmo_engine_block_get_input_object(b,0);
    float step = bb_input_float(b,1,.5f);
    bool follow = bb_input_int(b,2,0) != 0, bank = bb_input_int(b,3,0) != 0;
    bool keep = bb_keep_children(b,6);
    float roll = bb_local_float(b,1,0);
    nmo_vector_t position;
    if (!curve_position(b, curve,step,&position)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    set_position(b, entity, position, 0, keep);
    if (!follow && !bank) return NMO_ENGINE_BR_OK;
    int32_t axis = 5;
    if (nmo_guid_equals(nmo_engine_block_input_parameter_type(b,5),CKPGUID_VECTOR)) {
        nmo_vector_t vector = input_vector(b,5,0,0,0);
        /* Historical vectors select the first nonzero component, ignoring its sign. */
        axis = vector.x != 0 ? 1 : vector.y != 0 ? 3 : vector.z != 0 ? 5 : 0;
    } else axis = bb_input_int(b,5,5);
    if (axis < 1 || axis > 6) return NMO_ENGINE_BR_PARAMETERERROR;
    nmo_vector_t next, previous;
    if (!curve_position(b, curve,step+.01f,&next) ||
        !curve_position(b, curve,step-.01f,&previous)) return NMO_ENGINE_BR_PARAMETERERROR;
    nmo_vector_t up = {0,1,0}; nmo_engine_block_get_local_value(b,0,&up,sizeof(up));
    if (follow) {
        nmo_vector_t direction = {next.x-previous.x,next.y-previous.y,next.z-previous.z};
        nmo_vector_normalize(&direction);
        up = bb_virtools_orientate(b,entity,direction,axis,roll,up,1,keep);
        if (nmo_engine_block_set_local_value(b,0,&up,sizeof(up)) != NMO_OK) return NMO_ENGINE_BR_GENERICERROR;
    }
    if (bank) {
        float amount = bb_input_float(b,4,1);
        nmo_vector_t to = {next.x-position.x,0,next.z-position.z}, back = {previous.x-position.x,0,previous.z-position.z};
        if (nmo_vector_magnitude(&to) > 0 && nmo_vector_magnitude(&back) > 0) {
            nmo_vector_normalize(&to); nmo_vector_normalize(&back);
            nmo_vector_t cross = nmo_vector_cross(&to,&back);
            float angle = asinf(nmo_vector_magnitude(&cross));
            if (!(cross.x*up.x+cross.y*up.y+cross.z*up.z > 0)) angle = -angle;
            static const nmo_vector_t axes[] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
            if (angle != 0) nmo_engine_block_rotate_entity(b, entity, entity, &axes[axis - 1], amount * angle, keep);
        }
    }
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t curve_and_animation_blocks[] = {
    {NMO_GUID_INIT(0x676776d0, 0x20d457bd), "Position On Curve", bb_position_on_curve, position_on_curve_callback, NULL},
    {NMO_GUID_INIT(0x64221225, 0x769a143f), "Play Animation 3D Entity", bb_play_animation, NULL, NULL},
    {NMO_GUID_INIT(0x14782b1d, 0x52692e21), "Set Animation Step Entity", bb_set_animation_step_entity, NULL, NULL},
    {NMO_GUID_INIT(0x7ba27c0a, 0x7bd21db6), "Set Global Animation Step", bb_set_global_animation_step, NULL, NULL},
    {NMO_GUID_INIT(0x1c9236e1, 0x42f40996), "Play Global Animation", bb_play_global_animation, NULL,
     NULL},
};

static const nmo_engine_block_desc_t transform_blocks[] = {
    {NMO_GUID_INIT(0x41236987, 0xa54a87a6), "Scale", bb_scale, NULL, NULL},
    {NMO_GUID_INIT(0x7a7a7a7a, 0x7a7a7a7a), "Set Scale", bb_set_scale, NULL, NULL},
    {NMO_GUID_INIT(0x9d9d9d98, 0x7e7a7f75), "Set Parent", bb_set_parent, NULL, NULL},
    {NMO_GUID_INIT(0x45986587, 0x12654556), "Add Child", bb_add_child, NULL, NULL},
    {NMO_GUID_INIT(0xffffffee, 0xeeffffff), "Rotate", bb_rotate, NULL, NULL},
    {NMO_GUID_INIT(0xfdfd999e, 0xdefeded8), "Rotate Around", bb_rotate_around, NULL, NULL},
    {NMO_GUID_INIT(0x625874aa, 0xaa694132), "Set Orientation", bb_set_orientation, NULL, NULL},
    {NMO_GUID_INIT(0x5ae25172, 0x5c781faa), "Set Quaternion Orientation", bb_set_quaternion_orientation, NULL, NULL},
    {NMO_GUID_INIT(0x0c4977a8, 0x6c645d14), "Get Euler Orientation", bb_get_euler_orientation, NULL, NULL},
    {NMO_GUID_INIT(0x0c4966d8, 0x6c0c6d14), "Set Euler Orientation", bb_set_euler_orientation, NULL,
     NULL},
    {NMO_GUID_INIT(0x26843971, 0x86249317), "Look At", bb_look_at, NULL, NULL},
    {NMO_GUID_INIT(0xee6e5e6e, 0xe6e6e6e6), "Look At Pos", bb_look_at_pos, NULL, NULL},
    {NMO_GUID_INIT(0x3d4861f8, 0x2861703d), "TT LookAt", bb_tt_look_at, NULL, NULL},
};

nmo_status_t bb_virtools_register_3dtransfo(nmo_engine_t *engine)
{
    nmo_status_t status = bb_register_blocks(engine, curve_and_animation_blocks,
        sizeof(curve_and_animation_blocks) / sizeof(curve_and_animation_blocks[0]));
    if (status == NMO_OK) status = bb_virtools_register_position(engine);
    if (status == NMO_OK) status = bb_virtools_register_matrix(engine);
    if (status == NMO_OK) {
        status = bb_register_blocks(engine, transform_blocks,
            sizeof(transform_blocks) / sizeof(transform_blocks[0]));
    }
    if (status == NMO_OK) status = bb_virtools_register_mimic(engine);
    if (status == NMO_OK) status = bb_virtools_register_move_to(engine);
    if (status == NMO_OK) status = bb_virtools_register_curve_follow(engine);
    if (status == NMO_OK) status = bb_virtools_register_curve_properties(engine);
    if (status == NMO_OK) status = bb_virtools_register_billboard(engine);
    return status == NMO_OK ? bb_virtools_register_portals(engine) : status;
}
