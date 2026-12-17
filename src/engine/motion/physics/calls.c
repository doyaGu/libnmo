/** @file calls.c Deferred physics requests, constraints, wakes and surface cleanup. */

#include "physics_internal.h"

/* ============================================================================
 * Calls (PhysicsCallManager)
 * ============================================================================ */

/* A call's kind: a constraint kind, or one of these */
static void cancel_waiting_calls_on(nmo_engine_t *engine, eng_physics_t *physics,
                                    eng_blob_h cursor, nmo_object_id_t entity)
{
    while (cursor.value) {
        eng_physics_call_t *call = eng_blob_resolve(engine, cursor);
        cursor = call->next;
        if (call->cancelled || call->kind == NMO_ENGINE_PHYSICS_REQUEST_WAKE_UP ||
            call->kind == NMO_ENGINE_PHYSICS_REQUEST_DELETE_SURFACES ||
            !nmo_world_has(engine->world, call->behavior)) continue;
        nmo_engine_block_t block = {engine, call->node};
        if (nmo_engine_block_target(&block) == entity ||
            (!call->cancelled && call->kind >= 0 && call->kind != NMO_ENGINE_PHYSICS_FORCE &&
             physics->callbacks.read_second_object != NULL &&
             physics->callbacks.read_second_object(&block) == entity)) {
            call->cancelled = true;
        }
    }
}

void eng_physics_cancel_calls_on(nmo_engine_t *engine, eng_physics_t *physics, nmo_object_id_t entity)
{
    /* In-flight calls may still be using the original provider handles. Waiting
     * calls instead follow the Behavior's current target and Object2. */
    for (eng_physics_active_t *a = physics->active_call; a; a = a->previous) {
        eng_physics_call_t *call = a->call;
        if (call->object1 == entity || call->object2 == entity) call->cancelled = true;
    }
    /* Resolving a pin may run a parameter operation that cancels calls itself. */
    physics->inspecting_calls++;
    cancel_waiting_calls_on(engine, physics, physics->calls.head, entity);
    cancel_waiting_calls_on(engine, physics, physics->call_batch.head, entity);
    physics->inspecting_calls--;
    eng_physics_discard_calls(engine, physics);
}


void eng_physics_release_constraint(eng_physics_constraint_t *record,
                               const nmo_engine_physics_provider_t *provider)
{
    if (!record->alive) return;
    void *handle = record->handle;
    record->alive = false;
    record->release_pending = false;
    record->handle = NULL;
    if (provider != NULL && provider->destroy_constraint != NULL) {
        provider->destroy_constraint(provider->user_data, handle);
    }
}

static void retire_constraint(nmo_engine_t *engine, eng_physics_constraint_t *record)
{
    eng_physics_t *physics = eng_physics_of(engine);
    if (eng_physics_busy(physics)) {
        record->release_pending = true;
        physics->releases_pending = true;
    } else {
        eng_physics_release_constraint(record, eng_physics_provider_of(engine));
    }
}

void eng_physics_clear_block_constraint(nmo_engine_t *engine, int32_t *slot)
{
    if (*slot == 0) return;
    eng_physics_constraint_t *record =
        &NMO_ARRAY_DATA(eng_physics_constraint_t, &eng_physics_of(engine)->constraints)[*slot - 1];
    *slot = 0;
    retire_constraint(engine, record);
}

/*
 * PhysicsHingeCall, PhysicsSliderCall, PhysicsSpringCall and
 * PhysicsBallJointCall::Call (and PhysicsForceCall's, on the target
 * alone): the constraint from the block's inputs now, when the target and
 * Object2 are physical. True when the call is done (made, or never to be:
 * no target or Object2).
 */
bool eng_physics_call_constraint(nmo_engine_t *engine, eng_physics_call_t *call,
                            nmo_engine_physics_constraint_kind_t kind)
{
    eng_physics_t *physics = eng_physics_of(engine);
    nmo_engine_block_t block = {engine, call->node};
    nmo_engine_block_t *b = &block;
    nmo_object_id_t target = nmo_engine_block_target(b);
    call->object1 = target;
    bool force = kind == NMO_ENGINE_PHYSICS_FORCE;
    nmo_object_id_t object2 = !force && physics->callbacks.read_second_object != NULL
        ? physics->callbacks.read_second_object(b) : 0;
    call->object2 = object2;
    if (call->cancelled || target == 0) {
        return true;
    }
    if (!force && object2 == 0) {
        /* Only the spring keeps trying when its second endpoint is unbound. */
        return kind != NMO_ENGINE_PHYSICS_SPRING;
    }
    nmo_engine_physics_constraint_t c = {.object1 = target, .object2 = object2, .kind = kind};
    bool hinge = kind == NMO_ENGINE_PHYSICS_HINGE;
    bool slider = kind == NMO_ENGINE_PHYSICS_SLIDER;
    int32_t axis_start = -1, axis_end = -1;
    nmo_engine_physics_constraint_inputs_t pre_inputs = {0};
    if ((hinge || slider || force) && physics->callbacks.read_constraint_inputs != NULL) {
        physics->callbacks.read_constraint_inputs(b, kind, &pre_inputs);
    }
    if (hinge || slider) {
        /* The original callbacks read the reference pins and limits before looking up bodies. */
        if (!pre_inputs.valid_axes) return true;
        axis_start = eng_physics_entity_of(engine, pre_inputs.axis_start);
        if (slider) axis_end = eng_physics_entity_of(engine, pre_inputs.axis_end);
        if (axis_start < 0 || (slider && axis_end < 0)) return true;
        c.limited = pre_inputs.limited;
        c.lower = pre_inputs.lower;
        c.upper = pre_inputs.upper;
        if (hinge) {
            c.lower = (float)(c.lower * 0.0174532925199433);
            c.upper = (float)(c.upper * 0.0174532925199433);
        }
    }
    /* Force evaluates its pins even while the body is still unavailable. */
    const nmo_engine_physics_push_t inputs = pre_inputs.force;
    if (call->cancelled) return true;
    int32_t first = eng_physics_profiled_object(engine, target);
    int32_t second = force || first < 0 ? -1 : eng_physics_profiled_object(engine, object2);
    if (first < 0 || (!force && second < 0)) {
        return false; /* until both are physical */
    }
    if (force) {
        /* PhysicsForceCall: Force Value along Direction (in Direction Ref's
         * space; X for none), at Position (the object's own with the target
         * as Pos Referential, else in Pos Referential's space) */
        int32_t direction_ref = eng_physics_entity_of(engine, inputs.direction_ref);
        eng_vector_t v = inputs.direction;
        if (direction_ref >= 0) {
            eng_entity_transform_vector(engine, direction_ref, &v, &inputs.direction, -1, false);
        }
        double d[3] = {v.x, v.y, v.z};
        double squared = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        double length = sqrt(squared);
        if (squared <= 0.0001) {
            d[0] = 1.0;
            d[1] = d[2] = 0.0;
            length = 1.0;
        }
        for (int k = 0; k < 3; k++) {
            d[k] /= length;
            c.axis[k] = (float)(d[k] * inputs.magnitude);
        }
        if (inputs.referential == target) {
            c.anchor_is_core_space = true;
            eng_physics_set3(c.anchor, inputs.position);
        } else {
            eng_vector_t world = eng_physics_to_world(engine, inputs.referential, inputs.position), local;
            eng_physics_set3(c.anchor2, world);
            /* Also supply the entity-local point for existing providers. */
            eng_entity_inverse_transform(engine, eng_physics_entity_of(engine, target), &local, &world, -1);
            eng_physics_set3(c.anchor, local);
        }
    } else if (hinge || slider) {
        eng_vector_t anchor = eng_entity_position(engine, axis_start, -1);
        eng_vector_t direction;
        if (hinge) {
            eng_entity_orientation(engine, axis_start, &direction, NULL, NULL, -1);
        } else {
            eng_vector_t end = eng_entity_position(engine, axis_end, -1);
            direction = (eng_vector_t){end.x - anchor.x, end.y - anchor.y, end.z - anchor.z};
        }
        double x = direction.x, y = direction.y, z = direction.z;
        if (x * x + y * y + z * z <= 0.0001f) return true;
        eng_physics_set3(c.anchor, anchor);
        eng_physics_set3(c.axis, direction);
    } else if (kind == NMO_ENGINE_PHYSICS_SPRING) {
        /* Read the whole spring definition before transforming either anchor. */
        nmo_engine_physics_spring_inputs_t spring = {
            .length = 1.0f, .constant = 1.0f, .damping = 0.1f, .global_damping = 0.1f,
        };
        if (physics->callbacks.read_spring_inputs != NULL) {
            physics->callbacks.read_spring_inputs(b, &spring);
        }
        c.length = spring.length;
        c.constant = spring.constant;
        c.damping = spring.damping;
        c.global_damping = spring.global_damping;
        eng_physics_set3(c.anchor, eng_physics_to_world(engine, spring.ref1, spring.p1));
        eng_physics_set3(c.anchor2, eng_physics_to_world(engine, spring.ref2, spring.p2));
    } else {
        /* Ball Joint: each position uses its own referential. */
        nmo_engine_physics_ball_joint_inputs_t joint = {0};
        if (physics->callbacks.read_ball_joint_inputs != NULL) {
            physics->callbacks.read_ball_joint_inputs(b, &joint);
        }
        eng_physics_set3(c.anchor, eng_physics_to_world(engine, joint.ref1, joint.p1));
        if (joint.two_anchors) {
            eng_physics_set3(c.anchor2, eng_physics_to_world(engine, joint.ref2, joint.p2));
            c.kind = NMO_ENGINE_PHYSICS_BALL_JOINT_TWO_ANCHORS;
        }
    }
    void *handle = NULL;
    nmo_status_t status = NMO_OK;
    const nmo_engine_physics_provider_t *provider = eng_physics_provider_of(engine);
    if (provider != NULL && provider->create_constraint != NULL) {
        status = provider->create_constraint(provider->user_data, &c, NMO_ARRAY_DATA(eng_physics_object_t, &physics->objects)[first].handle,
            second >= 0 ? NMO_ARRAY_DATA(eng_physics_object_t, &physics->objects)[second].handle : NULL, &handle);
    }
    /* The provider can detach or delete the block while creating its handle. */
    int32_t *slot = status == NMO_OK && !call->cancelled && nmo_world_has(engine->world, call->behavior)
                        ? eng_physics_binding(b) : NULL;
    size_t capacity = physics->constraints.capacity;
    eng_physics_constraint_t *record = NULL;
#ifdef NMO_COW_ENABLED
    /* A retired constraint still has an observable index. Reserve a small
     * first slab so short-lived constraints can append without relocating
     * the indexed prefix during a branch. Fall back to ordinary growth. */
    if (!capacity && slot && !*slot && engine->runtime_region) {
        (void)NMO_ARRAY_RESERVE(eng_physics_constraint_t, &physics->constraints,
                                512, physics->allocator);
    }
#endif
    if (slot != NULL && *slot == 0 && NMO_ARRAY_PUSH(&physics->constraints, physics->allocator, record)) {
        /* Inactive slots must have a canonical, pointer-free baseline. */
        if (physics->constraints.capacity > capacity)
            memset(record, 0, (physics->constraints.capacity - capacity) * sizeof(*record));
        *record = (eng_physics_constraint_t){.desc = c, .handle = handle, .node = call->node, .alive = true};
        *slot = (int32_t)physics->constraints.count;
    } else if (handle != NULL && provider != NULL && provider->destroy_constraint != NULL) {
        provider->destroy_constraint(provider->user_data, handle);
    }
    return true;
}

/* PhysicsWakeUpCall::Call: the target woken once it is physical */
bool eng_physics_call_wake_up(nmo_engine_t *engine, int32_t node)
{
    nmo_engine_block_t block = {engine, node};
    nmo_object_id_t target = nmo_engine_block_target(&block);
    if (target == 0) {
        return true;
    }
    int32_t index = eng_physics_profiled_object(engine, target);
    if (index < 0) {
        return false;
    }
    const nmo_engine_physics_provider_t *provider = eng_physics_provider_of(engine);
    if (provider != NULL && provider->wake_up != NULL) {
        provider->wake_up(provider->user_data, NMO_ARRAY_DATA(eng_physics_object_t, &eng_physics_of(engine)->objects)[index].handle);
    }
    return true;
}

void eng_physics_clear_collision_surfaces(nmo_engine_t *engine, eng_physics_t *physics, const nmo_engine_physics_provider_t *provider)
{
    for (size_t i = 0; i < physics->surfaces.count; i++) {
        eng_blob_drop(engine, NMO_ARRAY_DATA(eng_blob_h, &physics->surfaces)[i]);
    }
    physics->surfaces.count = 0;
#ifdef NMO_COW_ENABLED
    physics->cached_count = 0;
#endif
    if (provider != NULL && provider->delete_surfaces != NULL) {
        provider->delete_surfaces(provider->user_data);
    }
}

/* PhysicsDeleteCollisionSurfacesCall: the named shapes can go when no body uses them. */
bool eng_physics_call_delete_surfaces(nmo_engine_t *engine)
{
    eng_physics_t *physics = eng_physics_of(engine);
    if (physics->objects.count > 0) return false;
    eng_physics_clear_collision_surfaces(engine, physics, eng_physics_provider_of(engine));
    return true;
}
