/** @file blocks.c Physics_RT ports, settings callbacks and registration. */

#include "../block_util.h"
#include "bb/nmo_bb_physics.h"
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
        nmo_engine_physics_profile_body_change(b, target, false);
        bb_deactivate_input(b, 1);
        nmo_engine_physics_remove_body(engine, target);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    bool existing = nmo_engine_physics_profile_body_change(b, target, true);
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
    const nmo_engine_physics_shape_inputs_t shapes = {
        .first_input = PHYSICALIZE_SHAPE_PIN, .center_local = 3,
        .convex = convex, .balls = balls, .concave = concave,
    };
    int result = nmo_engine_physics_create_body(b, desc, &shapes);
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
    nmo_engine_physics_stop_contact(b, !edited);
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

static int cb_physics_buoyancy(nmo_engine_block_t *b, uint32_t message)
{
    if (nmo_engine_physics_retire_binding(b, message)) {
        nmo_engine_physics_stop_buoyancy(b);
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
    nmo_engine_physics_publish_profiler(b);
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
    nmo_engine_physics_push_t inputs = {0};
    nmo_engine_block_get_input_value(b, 0, &inputs.position, sizeof(inputs.position));
    inputs.referential = nmo_engine_block_get_input_object(b, 1);
    nmo_engine_block_get_input_value(b, 2, &inputs.direction, sizeof(inputs.direction));
    inputs.direction_ref = nmo_engine_block_get_input_object(b, 3);
    inputs.magnitude = bb_input_float(b, 4, 10.0f);
    if (!nmo_engine_physics_apply_impulse(b, target, &inputs, two_points, constant)) return NMO_ENGINE_BR_OK;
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
            nmo_engine_physics_profile_lookup(b, target);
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
        nmo_engine_physics_stop_contact(b, true);
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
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
    };
    nmo_status_t status = nmo_engine_physics_add_manager(engine, &callbacks);
    if (status != NMO_OK) return status;
    return bb_register_blocks(engine, physics_blocks, sizeof(physics_blocks) / sizeof(physics_blocks[0]));
}
