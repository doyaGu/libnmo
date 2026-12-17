/** @file blocks.c Physics_RT ports, settings callbacks and registration. */

#include "../block_util.h"
#include "bb/nmo_bb_physics.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "engine/sdk/nmo_engine_physics_blocks.h"
#include "engine/nmo_engine_render.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_guids.h"

#include <stdio.h>

/*
 * Physicalize: the target physical (Physicalize), or not any more
 * (Unphysicalize, when Physicalize is not active). A ball without a
 * collision surface name or with ball shapes, else the convex and concave
 * meshes as a polygon shape kept by that name; nothing for meshes that
 * make none ("Error: incorrect mesh"). Out1 or Out2 either way.
 */
#define PHYSICALIZE_SURFACE_PIN 10
#define PHYSICALIZE_SHAPE_PIN 11

static nmo_guid_t physicalize_shape_pin(uint32_t pos, char *name, size_t size, const void *data)
{
    const uint32_t *counts = data;
    if (pos < counts[0]) {
        snprintf(name, size, "convex %u", (unsigned)(pos + 1u));
        return CKPGUID_MESH;
    }
    pos -= counts[0];
    if (pos / 2u < counts[1]) {
        bool radius = (pos % 2u) != 0;
        snprintf(name, size, "ball %s %u", radius ? "radius" : "position", (unsigned)(pos / 2u + 1u));
        return radius ? CKPGUID_FLOAT : CKPGUID_VECTOR;
    }
    snprintf(name, size, "concave %u", (unsigned)(pos - 2u * counts[1] + 1u));
    return CKPGUID_MESH;
}

static int cb_physicalize(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_ATTACH) {
        nmo_engine_t *engine = nmo_engine_block_engine(b);
        nmo_object_id_t owner = nmo_engine_block_owner(b);
        if (owner == 0) return NMO_ENGINE_BR_OWNERERROR;
        if (nmo_engine_object_class(engine, owner) != NMO_CID_3DOBJECT) return NMO_ENGINE_BR_OK;
        if (nmo_engine_block_input_source(b, PHYSICALIZE_SHAPE_PIN) == 0) return NMO_ENGINE_BR_OK;
        nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, owner);
        const char *name = mesh != 0 ? nmo_engine_object_name(engine, mesh) : NULL;
        if (name == NULL) return NMO_ENGINE_BR_OK;
        nmo_engine_block_set_input_source_value(b, PHYSICALIZE_SHAPE_PIN, &mesh, sizeof(mesh));
        nmo_engine_block_set_input_source_value(b, PHYSICALIZE_SURFACE_PIN, name, strlen(name) + 1u);
    } else if (message == NMO_ENGINE_MSG_SETTINGSEDITED) {
        uint32_t counts[3];
        for (int i = 0; i < 3; i++) {
            int32_t value = bb_local_int(b, i, i == 0 ? 1 : 0);
            counts[i] = value > 0 ? (uint32_t)value : 0u;
        }
        uint64_t count = counts[0] + 2ull * counts[1] + counts[2];
        if (count > INT32_MAX - PHYSICALIZE_SHAPE_PIN ||
            !nmo_engine_block_replace_input_tail(b, PHYSICALIZE_SHAPE_PIN, (uint32_t)count,
                physicalize_shape_pin, counts)) {
            return NMO_ENGINE_BR_GENERICERROR;
        }
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_physicalize(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (!nmo_engine_physics_can_physicalize(engine, target)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (!bb_input_active(b, 0)) {
        nmo_engine_physics_profile_body_change(engine, target, false);
        bb_deactivate_input(b, 1);
        nmo_engine_physics_remove_body(engine, target);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    bool existing = nmo_engine_physics_profile_body_change(engine, target, true);
    bb_deactivate_input(b, 0);
    if (existing) {
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_physics_object_t desc = {.entity = target};
    desc.fixed = bb_input_int(b, 0, 0) != 0;
    desc.friction = bb_input_float(b, 1, 0.4f);
    desc.elasticity = bb_input_float(b, 2, 0.5f);
    desc.mass = bb_input_float(b, 3, 1.0f);
    desc.collision_group = bb_input_c_string(b, 4);
    desc.start_frozen = bb_input_int(b, 5, 0) != 0;
    desc.enable_collision = bb_input_int(b, 6, 1) != 0;
    desc.automatic_mass_center = bb_input_int(b, 7, 1) != 0;
    desc.linear_damping = bb_input_float(b, 8, 0.1f);
    desc.rotation_damping = bb_input_float(b, 9, 0.1f);
    desc.collision_surface = bb_input_c_string(b, PHYSICALIZE_SURFACE_PIN);
    int32_t convex = bb_local_int(b, 0, 1), balls = bb_local_int(b, 1, 0),
            concave = bb_local_int(b, 2, 0);
    convex = convex > 0 ? convex : 0;
    balls = balls > 0 ? balls : 0;
    concave = concave > 0 ? concave : 0;
    if (PHYSICALIZE_SHAPE_PIN + (int64_t)convex + 2 * (int64_t)balls + concave > INT32_MAX) {
        return NMO_ENGINE_BR_GENERICERROR;
    }

    nmo_object_id_t stack_meshes[16];
    nmo_engine_physics_ball_t stack_balls[8];
    const size_t mesh_count = (size_t)convex + (size_t)concave;
    nmo_allocator_t *host = nmo_engine_host_allocator(engine);
    nmo_object_id_t *meshes = mesh_count == 0 ? NULL
        : mesh_count <= sizeof(stack_meshes) / sizeof(stack_meshes[0])
            ? stack_meshes
            : (nmo_object_id_t *)nmo_alloc(host, mesh_count * sizeof(*meshes),
                                           _Alignof(nmo_object_id_t));
    nmo_engine_physics_ball_t *spheres = balls == 0 ? NULL
        : (size_t)balls <= sizeof(stack_balls) / sizeof(stack_balls[0])
            ? stack_balls
            : (nmo_engine_physics_ball_t *)nmo_alloc(host, (size_t)balls * sizeof(*spheres),
                                                   _Alignof(nmo_engine_physics_ball_t));
    if ((mesh_count > 0 && meshes == NULL) || (balls > 0 && spheres == NULL)) {
        if (meshes != NULL && meshes != stack_meshes) nmo_free(host, meshes);
        if (spheres != NULL && spheres != stack_balls) nmo_free(host, spheres);
        return NMO_ENGINE_BR_GENERICERROR;
    }

    int pin = PHYSICALIZE_SHAPE_PIN;
    for (int32_t i = 0; i < convex; i++) {
        meshes[i] = nmo_engine_block_get_input_object(b, pin++);
    }
    for (int32_t i = 0; i < balls; i++) {
        bb_input_vector(b, pin++, 0.0f, 0.0f, 0.0f, spheres[i].center);
        spheres[i].radius = bb_input_float(b, pin++, 1.0f);
    }
    for (int32_t i = 0; i < concave; i++) {
        meshes[convex + i] = nmo_engine_block_get_input_object(b, pin++);
    }
    nmo_vector_t shift = {0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_local_value(b, 3, &shift, sizeof(shift));
    if (!desc.automatic_mass_center) {
        desc.shift_mass_center[0] = shift.x;
        desc.shift_mass_center[1] = shift.y;
        desc.shift_mass_center[2] = shift.z;
    }
    const nmo_engine_physics_shapes_t shapes = {
        .convex = convex > 0 ? meshes : NULL,
        .convex_count = convex,
        .balls = spheres,
        .ball_count = balls,
        .concave = concave > 0 ? meshes + convex : NULL,
        .concave_count = concave,
    };
    int result = nmo_engine_physics_create_body(engine, desc, &shapes);
    if (meshes != NULL && meshes != stack_meshes) nmo_free(host, meshes);
    if (spheres != NULL && spheres != stack_balls) nmo_free(host, spheres);
    bb_activate_output(b, 0);
    return result;
}

/*
 * The constraint blocks (Set Physics Hinge, Slider, Spring, Ball Joint,
 * and SetPhysicsForce, whose force is kept the same way):
 * Create makes the constraint now or once both objects are physical (Out1).
 * Hinge replaces an existing constraint on Create. Shutdown removes it (Out2).
 */
static int physics_constraint_block(nmo_engine_block_t *b, nmo_engine_physics_constraint_kind_t kind)
{
    if (!nmo_engine_physics_prepare_binding(b)) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    if (bb_input_active(b, 0)) {
        if (kind == NMO_ENGINE_PHYSICS_HINGE) nmo_engine_physics_stop_constraint(b);
        if (!nmo_engine_physics_binding_active(b)) {
            if (nmo_engine_block_target(b) == 0) {
                nmo_engine_physics_cancel_request(b);
                return NMO_ENGINE_BR_OWNERERROR;
            }
            nmo_engine_physics_request_constraint(b, kind);
        }
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 1)) nmo_engine_physics_cancel_request(b);
    nmo_engine_physics_stop_constraint(b);
    bb_deactivate_input(b, 1);
    bb_activate_output(b, 1);
    return NMO_ENGINE_BR_OK;
}

static int bb_physics_hinge(nmo_engine_block_t *b)
{
    return physics_constraint_block(b, NMO_ENGINE_PHYSICS_HINGE);
}

static int bb_physics_slider(nmo_engine_block_t *b)
{
    return physics_constraint_block(b, NMO_ENGINE_PHYSICS_SLIDER);
}

static int bb_physics_spring(nmo_engine_block_t *b)
{
    return physics_constraint_block(b, NMO_ENGINE_PHYSICS_SPRING);
}

static int bb_physics_ball_joint(nmo_engine_block_t *b)
{
    return physics_constraint_block(b, NMO_ENGINE_PHYSICS_BALL_JOINT);
}

static int bb_physics_force(nmo_engine_block_t *b)
{
    return physics_constraint_block(b, NMO_ENGINE_PHYSICS_FORCE);
}

static int cb_physics_constraint(nmo_engine_block_t *b, uint32_t message)
{
    if (nmo_engine_physics_retire_binding(b, message)) {
        nmo_engine_physics_stop_constraint(b);
    }
    return NMO_ENGINE_BR_OK;
}

static int cb_physics_coll_detection(nmo_engine_block_t *b, uint32_t message)
{
    if (nmo_engine_physics_retire_binding(b, message)) {
        nmo_engine_physics_stop_listener(b);
    }
    return NMO_ENGINE_BR_OK;
}

static void contact_output_name(uint32_t pos, char *name, size_t size)
{
    snprintf(name, size, "contact %s %u", pos % 2 == 0 ? "on" : "off", (unsigned)(pos / 2u + 1u));
}

static int cb_physics_continuous_contact(nmo_engine_block_t *b, uint32_t message)
{
    const bool edited = message == NMO_ENGINE_MSG_SETTINGSEDITED;
    if (edited) {
        int32_t groups = bb_local_int(b, 0, 0);
        uint32_t count = groups > 0 ? (uint32_t)groups * 2u : 0u;
        if (groups > INT32_MAX / 2 || !nmo_engine_block_replace_outputs(b, count, contact_output_name)) {
            return NMO_ENGINE_BR_GENERICERROR;
        }
        nmo_engine_physics_cancel_request(b);
    } else if (!nmo_engine_physics_retire_binding(b, message)) {
        return NMO_ENGINE_BR_OK;
    }

    /* A successful edit retired the old links. Old contacts cannot pulse the new ports. */
    nmo_engine_physics_stop_contact(nmo_engine_block_engine(b), nmo_engine_block_id(b), !edited);
    return NMO_ENGINE_BR_OK;
}

static int cb_physics_ball_joint(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_SETTINGSEDITED) return cb_physics_constraint(b, message);

    bool two_anchors = bb_local_int(b, 1, 0) != 0;
    int inputs = nmo_engine_block_input_parameter_count(b);
    for (int pos = inputs - 1; pos >= 3; pos--) {
        nmo_engine_block_remove_parameter(b, NMO_ENGINE_PARAMETER_INPUT, (uint32_t)pos);
    }
    if (!two_anchors) return NMO_ENGINE_BR_OK;
    if (!nmo_engine_block_insert_parameter(b, NMO_ENGINE_PARAMETER_INPUT, 3, CKPGUID_VECTOR, "Position 2", false)) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    if (!nmo_engine_block_insert_parameter(b, NMO_ENGINE_PARAMETER_INPUT, 4, CKPGUID_3DENTITY, "Referential 2", false)) {
        nmo_engine_block_remove_parameter(b, NMO_ENGINE_PARAMETER_INPUT, 3);
        return NMO_ENGINE_BR_GENERICERROR;
    }
    return NMO_ENGINE_BR_OK;
}

/* Physics WakeUp: the target woken, now or once it is physical. */
static int bb_physics_wake_up(nmo_engine_block_t *b)
{
    if (nmo_engine_block_target(b) == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_physics_request(b, NMO_ENGINE_PHYSICS_REQUEST_WAKE_UP);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* PhysicsBuoyancy installs once while its instance is marked installed. */
static int bb_physics_buoyancy(nmo_engine_block_t *b)
{
    if (nmo_engine_block_target(b) == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_physics_request(b, NMO_ENGINE_PHYSICS_REQUEST_BUOYANCY);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static bool bb_is_buoyancy_installed(const nmo_engine_block_t *b, bool state_installed)
{
    nmo_guid_t type;
    nmo_engine_block_local_data(b, 0, NULL, &type);
    if (nmo_guid_equals(type, CKPGUID_BOOL)) {
        return bb_local_int(b, 0, state_installed ? 1 : 0) != 0;
    }
    return state_installed;
}

static void bb_set_buoyancy_installed(nmo_engine_block_t *b, bool installed)
{
    nmo_guid_t type;
    nmo_engine_block_local_data(b, 0, NULL, &type);
    /* Authored CK files can carry the installed flag as a Boolean local. */
    if (nmo_guid_equals(type, CKPGUID_BOOL)) {
        bb_set_local_int(b, 0, installed ? 1 : 0);
    }
}

static int cb_physics_buoyancy(nmo_engine_block_t *b, uint32_t message)
{
    if (nmo_engine_physics_retire_binding(b, message)) {
        bb_set_buoyancy_installed(b, false);
        nmo_engine_physics_stop_buoyancy(nmo_engine_block_engine(b), nmo_engine_block_id(b));
    }
    return NMO_ENGINE_BR_OK;
}

/* Physics Reset: the physics made again, every object no longer physical. */
static int bb_physics_reset(nmo_engine_block_t *b)
{
    nmo_engine_physics_reset(nmo_engine_block_engine(b));
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* DeleteCollisionSurfaces: the kept collision surfaces deleted, now or once nothing is physical. */
static int bb_delete_collision_surfaces(nmo_engine_block_t *b)
{
    nmo_engine_physics_request(b, NMO_ENGINE_PHYSICS_REQUEST_DELETE_SURFACES);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Get Profiler Values: the explicit physics lookups, Physicalize and
 * Unphysicalize calls, and the last/maximum lookup time in milliseconds. */
static int bb_get_profiler_values(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        nmo_engine_physics_reset_profiler(nmo_engine_block_engine(b));
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_physics_profiler_stats_t stats = {0};
    nmo_engine_physics_read_profiler(nmo_engine_block_engine(b), &stats);
    bb_set_output_int(b, 0, stats.has_physics_calls);
    bb_set_output_int(b, 1, stats.physicalize_calls);
    bb_set_output_int(b, 2, stats.dephysicalize_calls);
    bb_set_output_float(b, 3, stats.has_physics_time);
    bb_set_output_float(b, 4, stats.dephysicalize_time);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * Set Physics Globals: Set Values sets the gravity and the time factor;
 * Clean Physics World performs the same reset as Physics Reset. Out either way.
 */
static int bb_set_physics_globals(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_vector_t gravity = {0.0f, -9.81f, 0.0f};
    nmo_engine_block_get_input_value(b, 0, &gravity, sizeof(gravity));
    float factor = bb_input_float(b, 1, 1.0f);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        nmo_engine_physics_set_globals(engine, &gravity, factor);
    }
    if (nmo_engine_block_input_count(b) > 1 && bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        nmo_engine_physics_reset(nmo_engine_block_engine(b));
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static void bb_read_push_inputs(nmo_engine_block_t *b, nmo_engine_physics_push_t *inputs)
{
    *inputs = (nmo_engine_physics_push_t){0};
    nmo_engine_block_get_input_value(b, 0, &inputs->position, sizeof(inputs->position));
    inputs->referential = nmo_engine_block_get_input_object(b, 1);
    nmo_engine_block_get_input_value(b, 2, &inputs->direction, sizeof(inputs->direction));
    inputs->direction_ref = nmo_engine_block_get_input_object(b, 3);
    inputs->magnitude = bb_input_float(b, 4, 10.0f);
}

/*
 * Physics Impulse reads its pins before looking up the target body and
 * wakes it before sampling either referential's transform.
 */
static int bb_physics_impulse(nmo_engine_block_t *b)
{
    const nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) return NMO_ENGINE_BR_OWNERERROR;
    const bool two_points = bb_local_int(b, 0, 0) != 0;
    const bool constant = bb_local_int(b, 1, 0) != 0;
    nmo_engine_physics_push_t inputs;
    bb_read_push_inputs(b, &inputs);
    if (!nmo_engine_physics_apply_impulse(nmo_engine_block_engine(b), target, &inputs,
                                          two_points, constant)) {
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int cb_physics_impulse(nmo_engine_block_t *b, uint32_t message)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (nmo_engine_object_class(engine, nmo_engine_block_owner(b)) == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (message != NMO_ENGINE_MSG_SETTINGSEDITED) return NMO_ENGINE_BR_OK;

    if (!nmo_engine_block_has_parameter(b, NMO_ENGINE_PARAMETER_INPUT, 2)) return NMO_ENGINE_BR_GENERICERROR;
    const char *name = nmo_engine_block_parameter_name(b, NMO_ENGINE_PARAMETER_INPUT, 2);
    const bool named_direction = name != NULL && strcmp(name, "Direction") == 0;
    const bool two_points = bb_local_int(b, 0, 0) != 0;
    if (two_points != named_direction) return NMO_ENGINE_BR_OK;

    static const char *const names[2][4] = {
        {"Position", "Referential", "Direction", "Direction Ref"},
        {"Position 1", "Referential 1", "Position 2", "Referential 2"},
    };
    return nmo_engine_block_rename_input_sources(b, 4, names[two_points])
        ? NMO_ENGINE_BR_OK : NMO_ENGINE_BR_GENERICERROR;
}

/*
 * PhysicsCollDetection: Create listens to the target's collisions (once
 * it is physical) and stays active, Collision for each one heard; Stop
 * ends it.
 */
static int bb_physics_coll_detection(nmo_engine_block_t *b)
{
    if (!nmo_engine_physics_prepare_binding(b)) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    if (bb_input_active(b, 0)) {
        if (!nmo_engine_physics_binding_active(b)) {
            nmo_object_id_t target = nmo_engine_block_target(b);
            if (target == 0) {
                return NMO_ENGINE_BR_OWNERERROR;
            }
            nmo_engine_physics_profile_lookup(nmo_engine_block_engine(b), target);
            nmo_engine_physics_request(b, NMO_ENGINE_PHYSICS_REQUEST_COLL_DETECTION);
        }
        bb_deactivate_input(b, 0);
    } else if (bb_input_active(b, 1)) {
        nmo_engine_physics_cancel_request(b);
        bb_deactivate_input(b, 1);
        nmo_engine_physics_stop_listener(b);
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/*
 * PhysicsContinuousContact: Create counts the target's contacts by the
 * other objects' "Continuous Contact ID" (contact on N / contact off N)
 * and stays active; Stop ends it.
 */
static int bb_physics_continuous_contact(nmo_engine_block_t *b)
{
    if (!nmo_engine_physics_prepare_binding(b)) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    if (bb_input_active(b, 0)) {
        if (!nmo_engine_physics_binding_active(b)) {
            if (nmo_engine_block_target(b) == 0) {
                return NMO_ENGINE_BR_OWNERERROR;
            }
            nmo_engine_physics_request(b, NMO_ENGINE_PHYSICS_REQUEST_CONTINUOUS_CONTACT);
        }
        bb_deactivate_input(b, 0);
    } else if (bb_input_active(b, 1)) {
        nmo_engine_physics_cancel_request(b);
        nmo_engine_physics_stop_contact(nmo_engine_block_engine(b), nmo_engine_block_id(b), true);
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static nmo_object_id_t bb_read_second_object(nmo_engine_block_t *b)
{
    return nmo_engine_block_get_input_object(b, 0);
}

static void bb_read_constraint_inputs(nmo_engine_block_t *b,
                                      nmo_engine_physics_constraint_kind_t kind,
                                      nmo_engine_physics_constraint_inputs_t *out)
{
    memset(out, 0, sizeof(*out));
    if (kind == NMO_ENGINE_PHYSICS_FORCE) {
        bb_read_push_inputs(b, &out->force);
        return;
    }
    if (kind == NMO_ENGINE_PHYSICS_HINGE || kind == NMO_ENGINE_PHYSICS_SLIDER) {
        const bool hinge = kind == NMO_ENGINE_PHYSICS_HINGE;
        const bool slider = kind == NMO_ENGINE_PHYSICS_SLIDER;
        nmo_engine_t *engine = nmo_engine_block_engine(b);
        out->axis_start = nmo_engine_block_get_input_object(b, 1);
        if (slider) out->axis_end = nmo_engine_block_get_input_object(b, 2);
        out->valid_axes = nmo_engine_physics_can_physicalize(engine, out->axis_start) &&
                          (!slider || nmo_engine_physics_can_physicalize(engine, out->axis_end));
        if (!out->valid_axes) return;
        int limit_pin = hinge ? 2 : 3;
        out->limited = bb_input_int(b, limit_pin, 0) != 0;
        out->lower = bb_input_float(b, limit_pin + 1, hinge ? -45.0f : -1.0f);
        out->upper = bb_input_float(b, limit_pin + 2, hinge ? 45.0f : 1.0f);
    }
}

static void bb_read_spring_inputs(nmo_engine_block_t *b, nmo_engine_physics_spring_inputs_t *out)
{
    float v1[3], v2[3];
    bb_input_vector(b, 1, 0.0f, 0.0f, 0.0f, v1);
    out->p1 = (nmo_vector_t){v1[0], v1[1], v1[2]};
    out->ref1 = nmo_engine_block_get_input_object(b, 2);
    bb_input_vector(b, 3, 0.0f, 0.0f, 0.0f, v2);
    out->p2 = (nmo_vector_t){v2[0], v2[1], v2[2]};
    out->ref2 = nmo_engine_block_get_input_object(b, 4);
    out->length = bb_input_float(b, 5, 1.0f);
    out->constant = bb_input_float(b, 6, 1.0f);
    out->damping = bb_input_float(b, 7, 0.1f);
    out->global_damping = bb_input_float(b, 8, 0.1f);
}

static void bb_read_ball_joint_inputs(nmo_engine_block_t *b,
                                      nmo_engine_physics_ball_joint_inputs_t *out)
{
    memset(out, 0, sizeof(*out));
    float v1[3];
    bb_input_vector(b, 1, 0.0f, 0.0f, 0.0f, v1);
    out->p1 = (nmo_vector_t){v1[0], v1[1], v1[2]};
    out->ref1 = nmo_engine_block_get_input_object(b, 2);
    if (bb_local_int(b, 1, 0) != 0 && nmo_engine_block_input_parameter_count(b) >= 5) {
        float v2[3];
        bb_input_vector(b, 3, 0.0f, 0.0f, 0.0f, v2);
        out->p2 = (nmo_vector_t){v2[0], v2[1], v2[2]};
        out->ref2 = nmo_engine_block_get_input_object(b, 4);
        out->two_anchors = true;
    }
}

static void bb_read_collision_settings(nmo_engine_block_t *b,
                                       nmo_engine_physics_collision_settings_t *out)
{
    out->min_speed = bb_input_float(b, 0, 0.3f);
    out->max_speed = bb_input_float(b, 1, 0.3f);
    out->sleep = bb_input_float(b, 2, 0.5f);
    out->collision_id = bb_input_int(b, 3, 1);
}

static bool bb_collision_use_id(const nmo_engine_block_t *b)
{
    return bb_local_int(b, 1, 0) != 0;
}

static bool bb_collision_output_active(const nmo_engine_block_t *b)
{
    return nmo_engine_block_is_output_active(b, 0);
}

static void bb_write_collision_output(nmo_engine_block_t *b,
                                      const nmo_engine_physics_collision_report_t *report)
{
    uint32_t other = report->other;
    nmo_engine_block_set_output_value(b, 0, &other, sizeof(other));
    nmo_engine_block_set_output_value(b, 1, &report->speed, sizeof(report->speed));
    nmo_engine_block_set_output_value(b, 2, report->normal, sizeof(report->normal));
    nmo_engine_block_set_output_value(b, 3, report->position, sizeof(report->position));
    bb_activate_output(b, 0);
}

static void bb_read_contact_settings(nmo_engine_block_t *b,
                                     nmo_engine_physics_contact_settings_t *out)
{
    out->delay_start = bb_input_float(b, 0, 0.1f);
    out->delay_end = bb_input_float(b, 1, 0.1f);
    int32_t count = bb_local_int(b, 0, 0);
    int32_t available = nmo_engine_block_output_count(b) / 2;
    if (count < 0) count = 0;
    if (count > available) count = available;
    out->group_count = count;
}

static void bb_activate_output_port(nmo_engine_block_t *b, int pos)
{
    bb_activate_output(b, pos);
}

static bool bb_read_buoyancy_inputs(nmo_engine_block_t *b,
                                    nmo_engine_physics_buoyancy_inputs_t *out)
{
    memset(out, 0, sizeof(*out));
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    for (int i = 0; i < 5; i++) {
        out->points[i] = nmo_engine_block_get_input_object(b, i);
        if (!nmo_engine_physics_can_physicalize(engine, out->points[i])) {
            return false;
        }
    }
    out->strength = bb_input_float(b, 5, 1.0f);
    out->density = bb_input_float(b, 6, 998.0f);
    out->damp_factor = bb_input_float(b, 7, 1.0f);
    out->friction_factor = bb_input_float(b, 8, 0.05f);
    out->viscosity = bb_input_float(b, 9, 0.01f);
    out->torque_factor = bb_input_float(b, 10, 0.0f);
    out->suction_factor = bb_input_float(b, 11, 0.1f);
    return true;
}

static const nmo_engine_block_desc_t physics_blocks[] = {
    {NMO_GUID_INIT(0x7522370e, 0x37ec15ec), "Physicalize", bb_physicalize, cb_physicalize, NULL},
    {NMO_GUID_INIT(0x0c7e39bb, 0x16db20d5), "Physics Impulse", bb_physics_impulse,
     cb_physics_impulse, NULL},
    {NMO_GUID_INIT(0x38b851b5, 0x72ca74ac), "Physics WakeUp", bb_physics_wake_up, NULL, NULL},
    {NMO_GUID_INIT(0x72af347c, 0x03da71e1), "Set Physics Globals", bb_set_physics_globals, NULL, NULL},
    {NMO_GUID_INIT(0x41cd3653, 0x0de60c1d), "Set Physics Hinge", bb_physics_hinge,
     cb_physics_constraint, NULL},
    {NMO_GUID_INIT(0x2973360e, 0x23d31aa7), "Set Physics Slider", bb_physics_slider,
     cb_physics_constraint, NULL},
    {NMO_GUID_INIT(0x24a06a3a, 0x07100fce), "Set Physics Spring", bb_physics_spring,
     cb_physics_constraint, NULL},
    {NMO_GUID_INIT(0x5e624f0a, 0x35160450), "Set Physics Ball Joint", bb_physics_ball_joint,
     cb_physics_ball_joint, NULL},
    {NMO_GUID_INIT(0x56e20c57, 0x0b926068), "SetPhysicsForce", bb_physics_force, cb_physics_constraint,
     NULL},
    {NMO_GUID_INIT(0x7435488d, 0x201d1188), "PhysicsCollDetection", bb_physics_coll_detection,
     cb_physics_coll_detection, NULL},
    {NMO_GUID_INIT(0x199e4cf1, 0x545a78fe), "PhysicsContinuousContact", bb_physics_continuous_contact,
     cb_physics_continuous_contact, NULL},
    {NMO_GUID_INIT(0x53bf75aa, 0x770c7021), "DeleteCollisionSurfaces", bb_delete_collision_surfaces,
     NULL, NULL},
    {NMO_GUID_INIT(0x1c8e61d1, 0x32723c6f), "Get Profiler Values", bb_get_profiler_values, NULL, NULL},
    {NMO_GUID_INIT(0x2c015f2b, 0x5b147512), "PhysicsBuoyancy", bb_physics_buoyancy, cb_physics_buoyancy, NULL},
    {NMO_GUID_INIT(0x5714345e, 0x792262ae), "Physics Reset", bb_physics_reset, NULL, NULL},
};

nmo_status_t nmo_bb_physics_register(nmo_engine_t *engine)
{
    static const nmo_engine_physics_block_callbacks_t callbacks = {
        .constraint = cb_physics_constraint,
        .ball_joint = cb_physics_ball_joint,
        .collision = cb_physics_coll_detection,
        .contact = cb_physics_continuous_contact,
        .buoyancy = cb_physics_buoyancy,
        .read_second_object = bb_read_second_object,
        .read_constraint_inputs = bb_read_constraint_inputs,
        .read_spring_inputs = bb_read_spring_inputs,
        .read_ball_joint_inputs = bb_read_ball_joint_inputs,
        .read_collision_settings = bb_read_collision_settings,
        .collision_use_id = bb_collision_use_id,
        .collision_output_active = bb_collision_output_active,
        .write_collision_output = bb_write_collision_output,
        .read_contact_settings = bb_read_contact_settings,
        .activate_output = bb_activate_output_port,
        .read_buoyancy_inputs = bb_read_buoyancy_inputs,
        .is_buoyancy_installed = bb_is_buoyancy_installed,
        .set_buoyancy_installed = bb_set_buoyancy_installed,
    };
    nmo_status_t status = nmo_engine_physics_add_manager(engine, &callbacks);
    if (status != NMO_OK) return status;
    static const bb_intrinsic_t listeners[] = {
        {bb_physics_coll_detection, NMO_ENGINE_INTRINSIC_INLINE_LISTENER, 0},
        {bb_physics_continuous_contact, NMO_ENGINE_INTRINSIC_INLINE_LISTENER, 0},
    };
    return bb_register_intrinsics(engine, physics_blocks, sizeof(physics_blocks) / sizeof(physics_blocks[0]),
                                  listeners, sizeof(listeners) / sizeof(listeners[0]));
}
