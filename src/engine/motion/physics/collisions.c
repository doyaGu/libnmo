/** @file collisions.c Physics step, collisions, contacts, forces, and runtime APIs. */

#include "physics_internal.h"

/* ============================================================================
 * Collisions and contacts (PhysicsCollDetection, PhysicsContinuousContact)
 * ============================================================================ */

static double physics_now(const nmo_engine_t *engine)
{
    eng_physics_t *physics = eng_physics_of(engine);
    const nmo_engine_physics_provider_t *provider = eng_physics_provider_of(engine);
    if (provider == NULL || provider->time == NULL) return physics->time;
    physics->provider_callbacks++;
    double now = provider->time(provider->user_data);
    physics->provider_callbacks--;
    return now;
}

/* Whether anything listens to the entity's collisions or contacts */
static bool physics_listened(const nmo_engine_t *engine, nmo_object_id_t entity)
{
    for (size_t i = 0; i < eng_physics_of(engine)->listeners.count; i++) {
        const eng_physics_listener_t *l = &NMO_ARRAY_DATA(eng_physics_listener_t, &eng_physics_of(engine)->listeners)[i];
        if (l->alive && l->entity == entity) {
            return true;
        }
    }
    for (size_t i = 0; i < eng_physics_of(engine)->contacts.count; i++) {
        const eng_physics_contacts_t *c = &NMO_ARRAY_DATA(eng_physics_contacts_t, &eng_physics_of(engine)->contacts)[i];
        if (c->alive && c->entity == entity) {
            return true;
        }
    }
    return false;
}

/* add_listener_collision / remove_listener_collision, once per object */
static void physics_listen(nmo_engine_t *engine, nmo_object_id_t entity, bool listen)
{
    const nmo_engine_physics_provider_t *provider = eng_physics_provider_of(engine);
    int32_t index = eng_physics_object_index(engine, entity);
    if (index < 0) return;
    eng_physics_object_t *object = &NMO_ARRAY_DATA(eng_physics_object_t, &eng_physics_of(engine)->objects)[index];
    if (object->listening == listen) return;
    object->listening = listen;
    if (provider != NULL && provider->listen != NULL) {
        eng_physics_t *physics = eng_physics_of(engine);
        physics->provider_callbacks++;
        provider->listen(provider->user_data, object->handle, listen);
        physics->provider_callbacks--;
    }
}

static void clear_world_slot(nmo_engine_t *engine, int32_t node, size_t index)
{
    eng_node_t *behavior = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node];
    if (behavior->state_size < sizeof(int32_t)) return;
    int32_t *slot = behavior->state;
    if (*slot == (int32_t)index + 1) *slot = 0;
}

static void stop_listening_if_unused(nmo_engine_t *engine, nmo_object_id_t entity)
{
    if (physics_listened(engine, entity)) return;
    eng_physics_t *physics = eng_physics_of(engine);
    int32_t index = eng_physics_object_index(engine, entity);
    if (index < 0 || NMO_ARRAY_DATA(eng_physics_object_t, &physics->objects)[index].retiring) return;
    if (eng_physics_busy(physics)) physics->releases_pending = true;
    else physics_listen(engine, entity, false);
}

static void release_collision_listener(nmo_engine_t *engine, size_t index)
{
    eng_physics_listener_t *listener = &NMO_ARRAY_DATA(eng_physics_listener_t, &eng_physics_of(engine)->listeners)[index];
    clear_world_slot(engine, listener->node, index);
    if (!listener->alive) return;
    listener->alive = false;
    stop_listening_if_unused(engine, listener->entity);
}

/* PhysicsCollDetectionCall::Call: a listener once the target is physical */
static bool call_coll_detection(nmo_engine_t *engine, eng_physics_call_t *call)
{
    int32_t node = call->node;
    blk_t block = {engine, node};
    blk_t *b = &block;
    nmo_object_id_t target = nmo_engine_block_target(b);
    call->object1 = target;
    if (target == 0) {
        return true;
    }
    float min_speed = get_in_float(b, 0, 0.3f), max_speed = get_in_float(b, 1, 0.3f);
    float sleep = get_in_float(b, 2, 0.5f);
    int32_t collision_id = get_in_int(b, 3, 1);
    if (eng_physics_profiled_object(b, target) < 0) {
        return false;
    }
    bool listened = physics_listened(engine, target);
    eng_physics_t *physics = eng_physics_of(engine);
    eng_physics_listener_t *l = NULL;
    if (!NMO_ARRAY_PUSH(&physics->listeners, physics->allocator, l)) {
        return true;
    }
    *l = (eng_physics_listener_t){node, target, min_speed, max_speed, sleep, collision_id, 0.0, true};
    int32_t *slot = (int32_t *)nmo_engine_block_state(b, sizeof(int32_t));
    if (slot != NULL) {
        *slot = (int32_t)eng_physics_of(engine)->listeners.count;
    }
    if (!listened) {
        physics_listen(engine, target, true);
    }
    return true;
}

/* PhysicsContinuousContactCall::Call: the object's contact data, made once; done either way */
static bool call_continuous_contact(nmo_engine_t *engine, int32_t node)
{
    blk_t block = {engine, node};
    blk_t *b = &block;
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return true;
    }
    float delay_start = get_in_float(b, 0, 0.1f), delay_end = get_in_float(b, 1, 0.1f);
    if (eng_physics_profiled_object(b, target) < 0) {
        return true;
    }
    for (size_t i = 0; i < eng_physics_of(engine)->contacts.count; i++) {
        if (NMO_ARRAY_DATA(eng_physics_contacts_t, &eng_physics_of(engine)->contacts)[i].alive && NMO_ARRAY_DATA(eng_physics_contacts_t, &eng_physics_of(engine)->contacts)[i].entity == target) {
            return true; /* the object has its contact data already */
        }
    }
    int32_t count = get_local_int(b, 0, 0);
    int32_t available = nmo_engine_block_output_count(b) / 2;
    if (count < 0) count = 0;
    if (count > available) count = available;
    eng_physics_t *physics = eng_physics_of(engine);
    eng_contact_group_t *groups = count > 0
        ? nmo_alloc_zeroed_array(physics->allocator, (size_t)count, sizeof(*groups), 0) : NULL;
    bool listened = physics_listened(engine, target);
    eng_physics_contacts_t *c = NULL;
    if ((count > 0 && groups == NULL) || !NMO_ARRAY_PUSH(&physics->contacts, physics->allocator, c)) {
        nmo_free(physics->allocator, groups);
        return true;
    }
    *c = (eng_physics_contacts_t){node, target, delay_start, delay_end, groups, count, true};
    int32_t *slot = (int32_t *)nmo_engine_block_state(b, sizeof(int32_t));
    if (slot != NULL) {
        *slot = (int32_t)eng_physics_of(engine)->contacts.count;
    }
    if (!listened) {
        physics_listen(engine, target, true);
    }
    return true;
}

/* The integer value of `object`'s attribute named `name`; `fallback` without one */
static int32_t attribute_named(const nmo_engine_t *engine, nmo_object_id_t object, const char *name,
                               int32_t fallback)
{
    for (size_t t = 0; t < engine->attributes.types.count; t++) {
        const eng_attribute_type_t *type = &NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types)[t];
        if (type->present && type->name != NULL && strcmp(type->name, name) == 0) {
            int32_t value = fallback;
            const void *data = NULL;
            size_t size = 0;
            if (nmo_engine_object_attribute_value(engine, object, (int32_t)t, &data, &size, NULL) ==
                    NMO_OK &&
                data != NULL && size >= sizeof(value)) {
                memcpy(&value, data, sizeof(value));
            }
            return value;
        }
    }
    return fallback;
}

/*
 * PhysicsCollDetectionListener::event_post_collision: a collision of the
 * object as fast as Min Speed, Sleep afterwards after the last and while
 * Collision is not active, with the other object of the Collision ID when
 * "Use Collision ID": the other object, the speed between Min and Max as
 * [0, 1], the normal from the object, and the world-space contact point.
 */
static bool collision_objects_live(nmo_engine_t *engine, const nmo_engine_physics_collision_t *collision)
{
    return eng_physics_live_object(engine, collision->object) >= 0 &&
           eng_physics_live_object(engine, collision->other) >= 0;
}

static void report_collision(nmo_engine_t *engine, const nmo_engine_physics_collision_t *c)
{
    eng_physics_t *physics = eng_physics_of(engine);
    if (physics == NULL || physics->resetting || c == NULL || eng_physics_live_object(engine, c->object) < 0) {
        return;
    }
    for (size_t i = 0; i < physics->listeners.count; i++) {
        eng_physics_listener_t *l = &NMO_ARRAY_DATA(eng_physics_listener_t, &physics->listeners)[i];
        if (!l->alive || l->entity != c->object) {
            continue;
        }
        blk_t block = {engine, l->node};
        blk_t *b = &block;
        int32_t other_id = attribute_named(engine, c->other, "Coll Detection ID", -1);
        bool use_id = get_local_int(b, 1, 0) != 0;
        if (use_id && other_id != l->collision_id) {
            continue;
        }
        if (eng_physics_profiled_object(b, c->other) < 0) continue;
        double now = physics_now(engine);
        /* The clock is a provider callback and can retire an endpoint or listener. */
        if (engine->shutdown_requested || !collision_objects_live(engine, c) ||
            i >= physics->listeners.count) return;
        l = &NMO_ARRAY_DATA(eng_physics_listener_t, &physics->listeners)[i];
        if (!l->alive || l->entity != c->object) continue;
        if (now - l->last_time < l->sleep || nmo_engine_block_is_output_active(b, 0)) {
            continue;
        }
        double magnitude = sqrt((double)c->speed[0] * c->speed[0] + (double)c->speed[1] * c->speed[1] +
                                (double)c->speed[2] * c->speed[2]);
        if (!(magnitude > l->min_speed)) {
            continue;
        }
        float scaled;
        if (magnitude < 0.0001f) {
            scaled = 0.0001f;
        } else if (l->max_speed < 0.0001f) {
            scaled = 1.0f;
        } else {
            /* The threshold uses the double length, the output division a float. */
            scaled = (float)magnitude / l->max_speed;
            if (scaled > 1.0f) scaled = 1.0f;
        }
        uint32_t other = c->other;
        float normal[3], position[3] = {c->point[0], c->point[1], c->point[2]};
        for (int k = 0; k < 3; k++) {
            normal[k] = c->object_first ? c->normal[k] : -c->normal[k];
        }
        nmo_engine_block_set_output_value(b, 0, &other, sizeof(other));
        nmo_engine_block_set_output_value(b, 1, &scaled, sizeof(scaled));
        nmo_engine_block_set_output_value(b, 2, normal, sizeof(normal));
        nmo_engine_block_set_output_value(b, 3, position, sizeof(position));
        l->last_time = now;
        OUT_ON(b, 0);
    }
}

void nmo_engine_physics_collision(nmo_engine_t *engine, const nmo_engine_physics_collision_t *collision)
{
    if (engine == NULL || !eng_engine_on_owner_thread(engine) || engine->shutdown_requested) return;
    eng_enter_callback_scope(engine);
    report_collision(engine, collision);
    eng_leave_callback_scope(engine);
}

static void record_add(nmo_engine_t *engine, int32_t contacts, int32_t id, double time)
{
    eng_physics_t *physics = eng_physics_of(engine);
    for (size_t i = 0; i < physics->records.count; i++) {
        const eng_contact_record_t *record = &NMO_ARRAY_DATA(eng_contact_record_t, &physics->records)[i];
        if (record->contacts == contacts && record->id == id) return;
    }
    eng_contact_record_t *r = NULL;
    if (NMO_ARRAY_PUSH(&physics->records, physics->allocator, r)) {
        *r = (eng_contact_record_t){contacts, id, time};
    }
}

static void record_remove(nmo_engine_t *engine, size_t index)
{
    eng_contact_record_t *data = eng_physics_of(engine)->records.data;
    memmove(&data[index], &data[index + 1],
            (eng_physics_of(engine)->records.count - index - 1u) * sizeof(*data));
    eng_physics_of(engine)->records.count--;
}

/*
 * PhysicsContinuousContactListener (friction created / deleted): a contact
 * with an object of a "Continuous Contact ID" counts in its group; the first
 * one gives "contact on" once Time Delay Start has passed since it started,
 * the end of the last "contact off" once Time Delay End has.
 */
static void report_contact(nmo_engine_t *engine, nmo_object_id_t object, nmo_object_id_t other, bool started)
{
    eng_physics_t *physics = eng_physics_of(engine);
    if (physics == NULL || physics->resetting) {
        return;
    }
    int32_t id = attribute_named(engine, other, "Continuous Contact ID", 0) - 1;
    if (id < 0) return;
    for (size_t i = 0; i < physics->contacts.count; i++) {
        eng_physics_contacts_t *c = &NMO_ARRAY_DATA(eng_physics_contacts_t, &physics->contacts)[i];
        if (!c->alive || c->entity != object) {
            continue;
        }
        blk_t block = {engine, c->node};
        if (eng_physics_profiled_object(&block, object) < 0) return;
        if (id >= c->group_count) return;
        eng_contact_group_t *g = &c->groups[id];
        double now = physics_now(engine);
        /* Reading the provider clock may synchronously remove the listened
         * object and free this contact's groups. Reacquire every pointer that
         * came from the physics arrays before observing or updating it. */
        if (engine->shutdown_requested || i >= physics->contacts.count) return;
        c = &NMO_ARRAY_DATA(eng_physics_contacts_t, &physics->contacts)[i];
        if (!c->alive || c->entity != object || id >= c->group_count || c->groups == NULL) continue;
        g = &c->groups[id];
        if (!started) {
            if (--g->number < 0) {
                g->number = 0;
            }
            if (g->number == 0 && g->active) {
                record_add(engine, (int32_t)i, id, now); /* until the end's delay passes */
            }
            continue;
        }
        if (++g->number != 1) {
            continue;
        }
        bool resumed = false;
        for (size_t r = 0; r < eng_physics_of(engine)->records.count;) {
            eng_contact_record_t *record = &NMO_ARRAY_DATA(eng_contact_record_t, &eng_physics_of(engine)->records)[r];
            if (record->contacts != (int32_t)i || record->id != id) {
                r++;
            } else if (g->active) {
                record_remove(engine, r); /* the contact goes on: no "contact off" */
            } else if (c->delay_start < now - record->time) {
                record_remove(engine, r);
                g->active = true;
                OUT_ON(&block, 2 * id);
                resumed = true;
            } else {
                r++;
            }
        }
        if (!g->active && !resumed) {
            record_add(engine, (int32_t)i, id, now);
        }
    }
}

void nmo_engine_physics_contact(nmo_engine_t *engine, nmo_object_id_t object, nmo_object_id_t other,
                                bool started)
{
    if (engine == NULL || !eng_engine_on_owner_thread(engine) || engine->shutdown_requested) return;
    eng_enter_callback_scope(engine);
    report_contact(engine, object, other, started);
    eng_leave_callback_scope(engine);
}

/* PhysicsContactManager::Process, after each step: the delays that passed */
static void contacts_process(nmo_engine_t *engine)
{
    double now = physics_now(engine);
    if (engine->shutdown_requested) return;
    for (size_t r = eng_physics_of(engine)->records.count; r-- > 0;) {
        eng_contact_record_t record = NMO_ARRAY_DATA(eng_contact_record_t, &eng_physics_of(engine)->records)[r];
        eng_physics_contacts_t *c = &NMO_ARRAY_DATA(eng_physics_contacts_t, &eng_physics_of(engine)->contacts)[record.contacts];
        eng_contact_group_t *g = &c->groups[record.id];
        double elapsed = now - record.time;
        blk_t block = {engine, c->node};
        if (g->active) {
            if (g->number != 0) {
                record_remove(engine, r);
            } else if (elapsed > c->delay_end) {
                g->active = false;
                OUT_ON(&block, 2 * record.id + 1);
                record_remove(engine, r);
            }
        } else if (g->number <= 0) {
            if (c->delay_start < elapsed * 0.5) {
                record_remove(engine, r);
            }
        } else if (elapsed > c->delay_start) {
            g->active = true;
            OUT_ON(&block, 2 * record.id);
            record_remove(engine, r);
        }
    }
}

/* A contact data ended: its records dropped */
static void contacts_stop(nmo_engine_t *engine, int32_t index)
{
    NMO_ARRAY_DATA(eng_physics_contacts_t, &eng_physics_of(engine)->contacts)[index].alive = false;
    for (size_t r = 0; r < eng_physics_of(engine)->records.count;) {
        if (NMO_ARRAY_DATA(eng_contact_record_t, &eng_physics_of(engine)->records)[r].contacts == index) {
            record_remove(engine, r);
        } else {
            r++;
        }
    }
}

/* PhysicsContactData's destructor ends each group that was still active. */
static void end_contact_outputs(blk_t *b, eng_physics_contacts_t *contacts)
{
    for (int32_t g = 0; g < contacts->group_count; g++) {
        if (contacts->groups[g].active) {
            contacts->groups[g].active = false;
            OUT_ON(b, 2 * g + 1);
        }
    }
}

static void release_contacts(nmo_engine_t *engine, size_t index, bool pulse_off)
{
    eng_physics_t *physics = eng_physics_of(engine);
    eng_physics_contacts_t *contacts = &NMO_ARRAY_DATA(eng_physics_contacts_t, &physics->contacts)[index];
    clear_world_slot(engine, contacts->node, index);
    if (!contacts->alive) return;
    contacts_stop(engine, (int32_t)index);
    if (pulse_off) {
        blk_t block = {engine, contacts->node};
        end_contact_outputs(&block, contacts);
    }
    nmo_free(physics->allocator, contacts->groups);
    contacts->groups = NULL;
    stop_listening_if_unused(engine, contacts->entity);
}

static bool buoyancy_has_installed_local(const blk_t *b)
{
    nmo_guid_t type;
    nmo_engine_block_local_data(b, 0, NULL, &type);
    return nmo_guid_equals(type, CKPGUID_BOOL);
}

static bool buoyancy_installed(blk_t *b)
{
    const nmo_object_id_t *body = nmo_engine_block_state(b, 0);
    const bool installed = body != NULL && *body != 0;
    return buoyancy_has_installed_local(b) ? get_local_int(b, 0, installed) != 0 : installed;
}

static void set_buoyancy_installation(blk_t *b, nmo_object_id_t *body, nmo_object_id_t entity)
{
    if (body != NULL) *body = entity;
    /* Authored CK files can carry the installed flag as a Boolean local. */
    if (buoyancy_has_installed_local(b)) {
        const int32_t installed = entity != 0;
        nmo_engine_block_set_local_value(b, 0, &installed, sizeof(installed));
    }
}

static void clear_buoyancy_installations(nmo_engine_t *engine, nmo_object_id_t entity)
{
    const nmo_engine_block_callback_fn callback = eng_physics_of(engine)->callbacks.buoyancy;
    if (callback == NULL) return;
    for (size_t i = 0; i < engine->nodes.count; i++) {
        const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[i];
        if (node->block == NULL || node->block->desc.callback != callback ||
            eng_destroyed(engine, node->id)) continue;
        blk_t block = {engine, (int32_t)i};
        nmo_object_id_t *body = nmo_engine_block_state(&block, 0);
        if (entity == 0 || (body != NULL && *body == entity)) {
            set_buoyancy_installation(&block, body, 0);
        }
    }
}

void eng_physics_retire_physical_object(nmo_engine_t *engine, eng_physics_t *physics, nmo_object_id_t entity);

/*
 * PhysicsBuoyancyCall::Call: once the target is physical, it becomes a
 * phantom with the liquid of the plane through the three surface points in
 * it, the current flowing from the start point toward the end point at its
 * strength. A missing entity input ends the call with nothing done.
 */
static bool call_buoyancy(nmo_engine_t *engine, eng_physics_call_t *call)
{
    blk_t block = {engine, call->node};
    blk_t *b = &block;
    nmo_object_id_t target = nmo_engine_block_target(b);
    call->object1 = target;
    if (target == 0 || buoyancy_installed(b)) {
        return true;
    }
    int32_t points[5];
    for (int i = 0; i < 5; i++) {
        points[i] = eng_physics_entity_of(engine, nmo_engine_block_get_input_object(b, i));
        if (points[i] < 0) {
            return true;
        }
    }
    nmo_engine_physics_buoyancy_t buoyancy;
    memset(&buoyancy, 0, sizeof(buoyancy));
    buoyancy.object = target;
    float strength = get_in_float(b, 5, 1.0f);
    for (int i = 0; i < 3; i++) {
        eng_physics_set3(buoyancy.surface[i], eng_entity_position(engine, points[i], -1));
    }
    const float *p0 = buoyancy.surface[0], *p1 = buoyancy.surface[1], *p2 = buoyancy.surface[2];
    eng_vector_t a = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]};
    eng_vector_t c = {p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
    eng_vector_t normal = eng_vector_cross(&a, &c);
    if (normal.x * normal.x + normal.y * normal.y + normal.z * normal.z <= 0.0001f) return false;
    eng_vector_t start = eng_entity_position(engine, points[3], -1);
    eng_vector_t end = eng_entity_position(engine, points[4], -1);
    float d[3] = {end.x - start.x, end.y - start.y, end.z - start.z};
    float speed_squared = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    if (speed_squared > 0.0001f) {
        /* The threshold is a float calculation. IVP's fast_normize widens
         * the squares independently, then stores the unit vector before mult. */
        double x = d[0], y = d[1], z = d[2];
        double length = sqrt(x * x + y * y + z * z);
        for (int k = 0; k < 3; k++) {
            float unit = (float)(d[k] / length);
            buoyancy.current[k] = unit * strength;
        }
    }
    buoyancy.density = get_in_float(b, 6, 998.0f);
    buoyancy.damp_factor = get_in_float(b, 7, 1.0f);
    buoyancy.friction_factor = get_in_float(b, 8, 0.05f);
    buoyancy.viscosity = get_in_float(b, 9, 0.01f);
    buoyancy.torque_factor = get_in_float(b, 10, 0.0f);
    buoyancy.suction_factor = get_in_float(b, 11, 0.1f);
    int32_t index = eng_physics_profiled_object(b, target);
    if (index < 0) {
        return false;
    }
    nmo_object_id_t *body = nmo_engine_block_state(b, sizeof(*body));
    if (body == NULL) return true;
    eng_physics_t *physics = eng_physics_of(engine);
    void *handle = NMO_ARRAY_DATA(eng_physics_object_t, &physics->objects)[index].handle;
    const nmo_engine_physics_provider_t *provider = eng_physics_provider_of(engine);
    nmo_status_t status = provider != NULL && provider->add_buoyancy != NULL
        ? provider->add_buoyancy(provider->user_data, handle, &buoyancy)
        : NMO_OK;
    if (status == NMO_OK && !call->cancelled) {
        set_buoyancy_installation(b, body, target);
    } else if (status == NMO_ERR_CORRUPT && !engine->shutdown_requested) {
        int32_t current = eng_physics_live_object(engine, target);
        if (current >= 0 && NMO_ARRAY_DATA(eng_physics_object_t, &physics->objects)[current].handle == handle) {
            eng_physics_retire_physical_object(engine, physics, target);
        }
    }
    return true;
}

static void release_physical_object(eng_physics_t *physics, size_t index,
                                    const nmo_engine_physics_provider_t *provider)
{
    eng_physics_object_t *record = &NMO_ARRAY_DATA(eng_physics_object_t, &physics->objects)[index];
    eng_physics_object_t object = *record;
    physics->objects.count--;
    memmove(record, record + 1, (physics->objects.count - index) * sizeof(*record));
    if (provider != NULL && object.listening && provider->listen != NULL) {
        provider->listen(provider->user_data, object.handle, false);
    }
    if (provider != NULL && provider->destroy_object != NULL) {
        provider->destroy_object(provider->user_data, object.handle);
    }
    eng_physics_free_object(physics, &object);
}

static void finish_resource_releases(nmo_engine_t *engine, eng_physics_t *physics)
{
    if (!physics->releases_pending || eng_physics_busy(physics)) return;
    physics->releasing = true;
    while (physics->releases_pending) {
        physics->releases_pending = false;
        for (size_t i = 0; i < physics->constraints.count; i++) {
            if (NMO_ARRAY_DATA(eng_physics_constraint_t, &physics->constraints)[i].release_pending) {
                eng_physics_release_constraint(&NMO_ARRAY_DATA(eng_physics_constraint_t, &physics->constraints)[i], eng_physics_provider_of(engine));
            }
        }
        /* A release callback can retire another body and its constraints. */
        for (size_t i = 0; i < physics->objects.count && !physics->releases_pending;) {
            const eng_physics_object_t *object = &NMO_ARRAY_DATA(eng_physics_object_t, &physics->objects)[i];
            if (object->retiring) {
                release_physical_object(physics, i, eng_physics_provider_of(engine));
            } else {
                if (object->listening && !physics_listened(engine, object->desc.entity)) {
                    physics_listen(engine, object->desc.entity, false);
                }
                i++;
            }
        }
    }
    physics->releasing = false;
}

/* A Behavior can change its bindings without replacing the installed handle. */
static bool physics_binding_matches(nmo_engine_t *engine, int32_t node,
                                    nmo_object_id_t entity, bool joint)
{
    blk_t block = {engine, node};
    if (engine->shutdown_requested || !nmo_world_has(engine->world, nmo_engine_block_id(&block))) {
        return false;
    }
    return nmo_engine_block_target(&block) == entity ||
           (joint && !engine->shutdown_requested && nmo_engine_block_get_input_object(&block, 0) == entity);
}

static void retire_physical_bindings(nmo_engine_t *engine, eng_physics_t *physics, nmo_object_id_t entity)
{
    /* Demanding a binding can run a parameter operation. Keep provider
     * handles and queue entries valid while that operation calls back. */
    physics->inspecting_calls++;
    eng_physics_cancel_calls_on(engine, physics, entity);
    const size_t constraints = physics->constraints.count;
    const size_t listeners = physics->listeners.count;
    const size_t contacts = physics->contacts.count;
    for (size_t i = 0; i < constraints; i++) {
        const eng_physics_constraint_t record = NMO_ARRAY_DATA(eng_physics_constraint_t, &physics->constraints)[i];
        if (!record.alive || record.release_pending) continue;
        if (record.desc.object1 == entity || record.desc.object2 == entity ||
            physics_binding_matches(engine, record.node, entity, record.desc.kind != NMO_ENGINE_PHYSICS_FORCE)) {
            clear_world_slot(engine, record.node, i);
            NMO_ARRAY_DATA(eng_physics_constraint_t, &physics->constraints)[i].release_pending = true;
        }
    }
    for (size_t i = 0; i < listeners; i++) {
        const eng_physics_listener_t listener = NMO_ARRAY_DATA(eng_physics_listener_t, &physics->listeners)[i];
        if (listener.alive &&
            (listener.entity == entity || physics_binding_matches(engine, listener.node, entity, false))) {
            release_collision_listener(engine, i);
        }
    }
    for (size_t i = 0; i < contacts; i++) {
        const eng_physics_contacts_t contact = NMO_ARRAY_DATA(eng_physics_contacts_t, &physics->contacts)[i];
        if (!contact.alive) continue;
        const bool current_binding = physics_binding_matches(engine, contact.node, entity, false);
        if (contact.entity == entity || current_binding) {
            if (current_binding) {
                blk_t block = {engine, contact.node};
                (void)eng_physics_profiled_object(&block, entity);
            }
            release_contacts(engine, i, true);
        }
    }
    physics->inspecting_calls--;
    eng_physics_discard_calls(physics);
}

void eng_physics_retire_physical_object(nmo_engine_t *engine, eng_physics_t *physics, nmo_object_id_t entity)
{
    if (physics->resetting) return;
    int32_t index = eng_physics_object_index(engine, entity);
    if (index < 0 || NMO_ARRAY_DATA(eng_physics_object_t, &physics->objects)[index].retiring) return;
    NMO_ARRAY_DATA(eng_physics_object_t, &physics->objects)[index].retiring = true;
    physics->releases_pending = true;
    retire_physical_bindings(engine, physics, entity);
    clear_buoyancy_installations(engine, entity);
    finish_resource_releases(engine, physics);
}

/* OnCKPostReset closes the world. The Reset blocks additionally clear the
 * smoothed time and reopen the world before the next simulation. */
void eng_physics_reset_world(nmo_engine_t *engine, eng_physics_world_reset_t mode)
{
    eng_physics_t *physics = eng_physics_of(engine);
    if (physics->resetting) return;
    if (eng_physics_busy(physics)) {
        if (mode > physics->reset_requested) physics->reset_requested = mode;
        return;
    }
    physics->reset_requested = ENG_PHYSICS_WORLD_RESET_NONE;
    const bool reopen = mode == ENG_PHYSICS_WORLD_RESET_REOPEN;
    if (!reopen && !physics->world_open) return; /* startup or a repeated Context reset */
    physics->resetting = true;
    physics->releases_pending = false;
    physics->world_open = false;
    const nmo_engine_physics_provider_t *provider = eng_physics_provider_of(engine);
    const nmo_engine_physics_world_lifecycle_t lifecycle = physics->provider.lifecycle;
    eng_physics_clear_calls(physics, 0);
    clear_buoyancy_installations(engine, 0);
    for (size_t i = 0; i < physics->constraints.count; i++) {
        clear_world_slot(engine, NMO_ARRAY_DATA(eng_physics_constraint_t, &physics->constraints)[i].node, i);
    }
    for (size_t i = 0; i < physics->listeners.count; i++) {
        clear_world_slot(engine, NMO_ARRAY_DATA(eng_physics_listener_t, &physics->listeners)[i].node, i);
    }
    if (provider != NULL && provider->listen != NULL) {
        for (size_t i = 0; i < physics->objects.count; i++) {
            const eng_physics_object_t *object = &NMO_ARRAY_DATA(eng_physics_object_t, &physics->objects)[i];
            if (object->listening) {
                provider->listen(provider->user_data, object->handle, false);
            }
        }
    }
    for (size_t i = 0; i < physics->contacts.count; i++) {
        eng_physics_contacts_t *contacts = &NMO_ARRAY_DATA(eng_physics_contacts_t, &physics->contacts)[i];
        clear_world_slot(engine, contacts->node, i);
        blk_t block = {engine, contacts->node};
        if (contacts->alive && nmo_world_has(engine->world, nmo_engine_block_id(&block))) {
            nmo_object_id_t target = nmo_engine_block_target(&block);
            if (target != 0) (void)eng_physics_profiled_object(&block, target);
            end_contact_outputs(&block, contacts);
        }
        nmo_free(physics->allocator, contacts->groups);
    }
    physics->listeners.count = 0;
    physics->contacts.count = 0;
    physics->records.count = 0;
    if (provider != NULL) {
        if (lifecycle.close_world != NULL) {
            lifecycle.close_world(provider->user_data);
        } else if (provider->reset != NULL) {
            if (reopen) provider->reset(provider->user_data);
            else physics->legacy_reset_on_play = true;
        }
    }
    for (size_t i = 0; i < physics->constraints.count; i++) {
        eng_physics_release_constraint(&NMO_ARRAY_DATA(eng_physics_constraint_t, &physics->constraints)[i], provider);
    }
    physics->constraints.count = 0;
    for (size_t i = 0; i < physics->objects.count; i++) {
        eng_physics_object_t *object = &NMO_ARRAY_DATA(eng_physics_object_t, &physics->objects)[i];
        if (provider != NULL && provider->destroy_object != NULL) {
            provider->destroy_object(provider->user_data, object->handle);
        }
        eng_physics_free_object(physics, object);
    }
    physics->objects.count = 0;
    eng_physics_clear_collision_surfaces(physics, provider);
    eng_physics_init(engine);
    physics->time = 0.0;
    if (reopen && !engine->shutdown_requested) {
        physics->delta = 0.0f;
        physics->physics_delta = 0.0f;
        physics->world_open = true;
        if (lifecycle.open_world != NULL) lifecycle.open_world(provider->user_data);
    }
    if (!engine->shutdown_requested && mode != ENG_PHYSICS_WORLD_RESET_RETIRE &&
        provider != NULL && lifecycle.open_world == NULL &&
        provider->reset == NULL && provider->set_gravity != NULL) {
        provider->set_gravity(provider->user_data, physics->gravity);
    }
    physics->resetting = false;
    /* A host can request Play while its Context reset is still deferred. */
    if (mode == ENG_PHYSICS_WORLD_RESET_CLOSE && engine->playing && !engine->shutdown_requested) {
        eng_physics_manager_play(engine, physics);
    }
}

static bool call_run(nmo_engine_t *engine, eng_physics_call_t *call)
{
    switch (call->kind) {
    case NMO_ENGINE_PHYSICS_REQUEST_BUOYANCY: return call_buoyancy(engine, call);
    case NMO_ENGINE_PHYSICS_REQUEST_WAKE_UP: return eng_physics_call_wake_up(engine, call->node);
    case NMO_ENGINE_PHYSICS_REQUEST_COLL_DETECTION: return call_coll_detection(engine, call);
    case NMO_ENGINE_PHYSICS_REQUEST_CONTINUOUS_CONTACT: return call_continuous_contact(engine, call->node);
    case NMO_ENGINE_PHYSICS_REQUEST_DELETE_SURFACES: return eng_physics_call_delete_surfaces(engine);
    default:
        return eng_physics_call_constraint(engine, call, (nmo_engine_physics_constraint_kind_t)call->kind);
    }
}

/* A call stays out of both queues while its provider code runs. A callback
 * can cancel it or clear either queue, and only this invocation may free it. */
static bool run_pending_call(nmo_engine_t *engine, eng_physics_call_t *call)
{
    if (!nmo_world_has(engine->world, call->behavior)) return false;
    eng_physics_t *physics = eng_physics_of(engine);
    call->next = physics->active_call;
    physics->active_call = call;
    bool done = call_run(engine, call);
    physics->active_call = call->next;
    return !done && !call->cancelled && !engine->shutdown_requested &&
           nmo_world_has(engine->world, call->behavior);
}

/* All current Physics_RT requests use the pre-simulation type-2 queue. */
static void physics_call(blk_t *b, int kind)
{
    eng_physics_t *physics = eng_physics_of(b->engine);
    eng_physics_call_t call = {.kind = kind, .node = b->node, .behavior = nmo_engine_block_id(b)};
    eng_physics_clear_calls(physics, call.behavior);
    const bool retry = run_pending_call(b->engine, &call);
    finish_resource_releases(b->engine, physics);
    if (!retry) return;

    eng_physics_call_t *kept = nmo_alloc(physics->allocator, sizeof(*kept), 0);
    if (kept == NULL) return;
    *kept = call;
    kept->next = physics->calls.head;
    physics->calls.head = kept;
    if (physics->calls.tail == NULL) physics->calls.tail = kept;
}

static void retry_physics_calls(nmo_engine_t *engine, eng_physics_t *physics)
{
    physics->call_batch = physics->calls;
    physics->calls = (eng_physics_calls_t){0};
    while (physics->call_batch.head != NULL && !engine->shutdown_requested) {
        eng_physics_call_t *call = physics->call_batch.head;
        physics->call_batch.head = call->next;
        if (physics->call_batch.head == NULL) physics->call_batch.tail = NULL;
        const bool retry = run_pending_call(engine, call);
        if (!engine->shutdown_requested) {
            finish_resource_releases(engine, physics);
        }
        if (!retry) {
            nmo_free(physics->allocator, call);
            continue;
        }
        /* Keep retrying in the same order, behind any newly queued calls. */
        call->next = NULL;
        if (physics->calls.tail != NULL) physics->calls.tail->next = call;
        else physics->calls.head = call;
        physics->calls.tail = call;
    }
}

static bool process_pending_world_reset(nmo_engine_t *engine, eng_physics_t *physics)
{
    if (physics->reset_requested == ENG_PHYSICS_WORLD_RESET_NONE) return false;
    eng_physics_reset_world(engine, physics->reset_requested);
    return true;
}

static bool finish_physics_mutations(nmo_engine_t *engine, eng_physics_t *physics)
{
    if (engine->shutdown_requested || process_pending_world_reset(engine, physics)) return true;
    finish_resource_releases(engine, physics);
    return engine->shutdown_requested || process_pending_world_reset(engine, physics);
}

static bool known_core_center(const eng_physics_object_t *object)
{
    return !object->desc.automatic_mass_center || object->desc.shape == NMO_ENGINE_PHYSICS_BALL;
}

static void remember_fallback_pose(eng_physics_object_t *object, const eng_matrix_t *pose,
                                   uint64_t frame)
{
    object->fallback_pose = *pose;
    object->fallback_pose_frame = frame;
    object->has_fallback_pose = true;
}

/* FillTemplateInfo converts the transposed entity basis to a float
 * quaternion. The core's resulting rigid basis is used at creation. */
static void remember_initial_fallback_pose(eng_physics_object_t *object,
                                           const eng_matrix_t *entity_pose, uint64_t frame)
{
    eng_matrix_t transposed = *entity_pose;
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) transposed.m[r][c] = entity_pose->m[c][r];
    }
    nmo_quaternion_t q;
    eng_quaternion_from_unit_matrix(&transposed, &q);
    eng_matrix_t rotation;
    if (!eng_matrix_from_quaternion(&rotation, &q)) return;

    eng_matrix_t pose = *entity_pose;
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) pose.m[r][c] = rotation.m[c][r];
    }
    remember_fallback_pose(object, &pose, frame);
}

static void remember_simulated_pose(void *user, nmo_object_id_t entity, const eng_matrix_t *matrix)
{
    nmo_engine_t *engine = user;
    const int32_t index = eng_physics_live_object(engine, entity);
    if (index < 0) return;
    eng_physics_object_t *object = &NMO_ARRAY_DATA(eng_physics_object_t, &eng_physics_of(engine)->objects)[index];
    if (!known_core_center(object)) return;
    remember_fallback_pose(object, matrix, engine->frame + 1u);
}

/*
 * CKIpionManager::PostProcess: the frame time smoothed (a quarter of the
 * new one, three of the last), the kept calls tried again, then a step.
 */
void eng_physics_step(nmo_engine_t *engine)
{
    eng_physics_t *physics = eng_physics_of(engine);
    if (eng_physics_busy(physics)) return;
    if (finish_physics_mutations(engine, physics)) return;
    if (!physics->world_open) return;
    /* NeMo2 rounds both stores independently from the same VxScalar intermediate. */
    const double smoothed = (engine->delta + physics->delta * 3.0) * 0.25;
    physics->delta = (float)smoothed;
    physics->physics_delta = (float)(smoothed * physics->time_factor);
    retry_physics_calls(engine, physics);
    if (finish_physics_mutations(engine, physics)) return;
    const nmo_engine_physics_provider_t *provider = eng_physics_provider_of(engine);
    const eng_host_world_write_observer_t previous = engine->host_world_write_observer;
    eng_host_world_write_observer_t observer = previous;
    const bool separate_publication = provider != NULL && provider->simulate != NULL &&
                                      physics->provider.extensions.publish_poses != NULL;
    if (provider != NULL && provider->simulate != NULL) {
        if ((provider->push != NULL || physics->provider.extensions.push_world_f64 != NULL) &&
            physics->provider.extensions.push_core == NULL && physics->provider.extensions.apply_impulse == NULL) {
            observer = (eng_host_world_write_observer_t){
                .write = remember_simulated_pose, .user = engine,
            };
        }
        if (!separate_publication) engine->host_world_write_observer = observer;
        physics->simulating = true;
        provider->simulate(provider->user_data, engine, physics->physics_delta);
        physics->simulating = false;
        engine->host_world_write_observer = previous;
        if (finish_physics_mutations(engine, physics)) return;
    }
    physics->time += physics->physics_delta;
    contacts_process(engine);
    if (separate_publication && !finish_physics_mutations(engine, physics)) {
        engine->host_world_write_observer = observer;
        physics->simulating = true;
        physics->provider.extensions.publish_poses(provider->user_data, engine);
        physics->simulating = false;
        engine->host_world_write_observer = previous;
        (void)finish_physics_mutations(engine, physics);
    }
}

static const nmo_mesh_state_t *mesh_state(nmo_engine_t *engine, nmo_object_id_t id)
{
    return id != 0 ? nmo_world_get(engine->world, id, NMO_CID_MESH) : NULL;
}

#define PHYSICS_COLLISION_GROUP_CAPACITY 8 /* Including the string terminator in IVP. */

bool nmo_engine_physics_can_physicalize(nmo_engine_t *engine, nmo_object_id_t entity)
{
    return engine != NULL && eng_physics_entity_of(engine, entity) >= 0;
}

bool nmo_engine_physics_profile_body_change(nmo_engine_block_t *block, nmo_object_id_t entity, bool creating)
{
    eng_physics_t *physics = eng_physics_of(block->engine);
    if (creating) physics->physicalize_calls++;
    else physics->dephysicalize_calls++;
    return eng_physics_profiled_object(block, entity) >= 0;
}

void nmo_engine_physics_remove_body(nmo_engine_t *engine, nmo_object_id_t entity)
{
    eng_physics_retire_physical_object(engine, eng_physics_of(engine), entity);
}

int nmo_engine_physics_create_body(nmo_engine_block_t *b, nmo_engine_physics_object_t desc,
    const nmo_engine_physics_shape_inputs_t *shapes)
{
    if (shapes == NULL || shapes->first_input < 0 || shapes->convex < 0 ||
        shapes->balls < 0 || shapes->concave < 0 ||
        shapes->first_input + (int64_t)shapes->convex + 2 * (int64_t)shapes->balls + shapes->concave > INT32_MAX) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    nmo_engine_t *engine = b->engine;
    eng_physics_t *physics = eng_physics_of(engine);
    const nmo_engine_physics_provider_t *provider = eng_physics_provider_of(engine);
    /* The block checked liveness before reading its inputs. Keep using the
     * entity's transform slot if active evaluation removed it in the meantime. */
    const int32_t entity = eng_map_get(&engine->entity_map, desc.entity);
    if (entity < 0) return NMO_ENGINE_BR_OWNERERROR;
    const int32_t convex = shapes->convex, balls = shapes->balls, concave = shapes->concave;
    const char *group = desc.collision_group != NULL ? desc.collision_group : "";
    const char *surface = desc.collision_surface != NULL ? desc.collision_surface : "";
    nmo_object_id_t *meshes =
        nmo_alloc_zeroed_array(physics->allocator, (size_t)convex + (size_t)concave + 1u,
                               sizeof(*meshes), 0);
    nmo_engine_physics_ball_t *spheres = balls > 0
        ? nmo_alloc_zeroed_array(physics->allocator, (size_t)balls, sizeof(*spheres), 0) : NULL;
    if (meshes == NULL || (balls > 0 && spheres == NULL)) {
        nmo_free(physics->allocator, meshes);
        nmo_free(physics->allocator, spheres);
        return NMO_ENGINE_BR_GENERICERROR;
    }
    int pin = shapes->first_input;
    for (int32_t i = 0; i < convex; i++) {
        meshes[i] = nmo_engine_block_get_input_object(b, pin++);
    }
    for (int32_t i = 0; i < balls; i++) {
        eng_physics_set3(spheres[i].center, get_in_vector(b, pin++, 0.0f, 0.0f, 0.0f));
        spheres[i].radius = get_in_float(b, pin++, 1.0f);
    }
    desc.ball_radius = balls > 0 ? spheres[0].radius : 1.0f;
    for (int32_t i = 0; i < concave; i++) {
        meshes[convex + i] = nmo_engine_block_get_input_object(b, pin++);
    }
    eng_vector_t shift = {0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_local_value(b, shapes->center_local, &shift, sizeof(shift));
    if (!desc.automatic_mass_center) {
        eng_physics_set3(desc.shift_mass_center, shift);
    }
    eng_physics_set3(desc.scale, eng_entity_scale(engine, entity, true));

    /* CreatePhysicsObjectOnParameters */
    if (strlen(group) >= PHYSICS_COLLISION_GROUP_CAPACITY) {
        nmo_free(physics->allocator, meshes);
        nmo_free(physics->allocator, spheres);
        return -1; /* CKERR_INVALIDPARAMETER */
    }
    bool valid_shape = true;
    bool remember_surface = false;
    if (surface[0] == '\0' || balls > 0) {
        bool offset = balls == 1 && !(fabsf(spheres[0].center[0]) <= 0.0001f &&
                                      fabsf(spheres[0].center[1]) <= 0.0001f &&
                                      fabsf(spheres[0].center[2]) <= 0.0001f);
        desc.shape = balls > 1 || offset ? NMO_ENGINE_PHYSICS_COMPOUND_BALLS : NMO_ENGINE_PHYSICS_BALL;
        if (surface[0] == '\0') {
            desc.enable_collision = false;
        }
    } else {
        desc.shape = NMO_ENGINE_PHYSICS_POLYGON;
        if (!eng_physics_has_surface(engine, surface)) {
            int32_t valid_meshes = 0;
            for (int32_t i = 0; i < convex; i++) {
                const nmo_mesh_state_t *mesh = mesh_state(engine, meshes[i]);
                valid_meshes += mesh != NULL && mesh->vertex_count > 0 ? 1 : 0;
            }
            for (int32_t i = 0; i < concave; i++) {
                valid_meshes += meshes[convex + i] != 0 ? 1 : 0;
            }
            valid_shape = valid_meshes > 0;
            remember_surface = valid_shape;
        }
    }
    eng_physics_object_t *object = NULL;
    if (!valid_shape || !NMO_ARRAY_PUSH(&physics->objects, physics->allocator, object)) {
        nmo_free(physics->allocator, meshes);
        nmo_free(physics->allocator, spheres);
        return valid_shape ? NMO_ENGINE_BR_GENERICERROR : -1; /* CKERR_INVALIDPARAMETER */
    }
    memset(object, 0, sizeof(*object));
    object->meshes = meshes;
    object->balls = spheres;
    object->ball_count = balls;
    object->surface = nmo_strdup(physics->allocator, surface);
    object->group = nmo_strdup(physics->allocator, group);
    char *cache_name = NULL;
    if (remember_surface) {
        cache_name = nmo_strdup(physics->allocator, surface);
        if (!NMO_ARRAY_RESERVE(char *, &physics->surfaces, physics->surfaces.count + 1u,
                               physics->allocator)) {
            nmo_free(physics->allocator, cache_name);
            cache_name = NULL;
        }
    }
    if (object->surface == NULL || object->group == NULL || (remember_surface && cache_name == NULL)) {
        nmo_free(physics->allocator, cache_name);
        eng_physics_free_object(physics, object);
        eng_physics_of(engine)->objects.count--;
        return NMO_ENGINE_BR_GENERICERROR;
    }
    desc.convex = meshes;
    desc.convex_count = convex;
    desc.concave = meshes + convex;
    desc.concave_count = concave;
    desc.collision_surface = object->surface;
    desc.collision_group = object->group;
    object->desc = desc;
    if (provider != NULL && provider->create_object != NULL) {
        const nmo_engine_physics_provider_extensions_t *ext = &eng_physics_of(engine)->provider.extensions;
        if (desc.start_frozen && ext->push_world_f64 != NULL && ext->push_core == NULL &&
            ext->apply_impulse == NULL && known_core_center(object)) {
            /* Physicalize samples the entity before any subsequent scene edits.
             * WakeUp only queues a revival before this frame's simulation. */
            remember_initial_fallback_pose(object, &eng_entity_at(engine, entity)->world, engine->frame);
        }
        nmo_status_t status = provider->create_object(provider->user_data, &object->desc, &object->handle);
        if (status != NMO_OK) {
            if (object->handle != NULL && provider->destroy_object != NULL) {
                provider->destroy_object(provider->user_data, object->handle);
            }
            nmo_free(physics->allocator, cache_name);
            eng_physics_free_object(physics, object);
            eng_physics_of(engine)->objects.count--;
            return -1; /* CKERR_INVALIDPARAMETER */
        }
    }
    if (cache_name != NULL) NMO_ARRAY_DATA(char *, &physics->surfaces)[physics->surfaces.count++] = cache_name;
    return NMO_ENGINE_BR_OK;
}

/* Physicalize's explicit center is an unscaled object-space offset. The
 * automatic center of a centered sphere is its origin. */
static void known_core_point_world(const eng_matrix_t *pose, eng_vector_t point,
                                    const float center[3], double world[3])
{
    eng_vector_t axes[3];
    for (int i = 0; i < 3; i++) {
        axes[i] = (eng_vector_t){pose->m[i][0], pose->m[i][1], pose->m[i][2]};
        eng_vector_normalize(&axes[i]);
    }
    const double x = (double)point.x + center[0];
    const double y = (double)point.y + center[1];
    const double z = (double)point.z + center[2];
    world[0] = pose->m[3][0] + x * axes[0].x + y * axes[1].x + z * axes[2].x;
    world[1] = pose->m[3][1] + x * axes[0].y + y * axes[1].y + z * axes[2].y;
    world[2] = pose->m[3][2] + x * axes[0].z + y * axes[1].z + z * axes[2].z;
}

static bool core_pose_point_world(const nmo_engine_physics_provider_t *provider,
                                  const nmo_engine_physics_provider_extensions_t *ext, void *handle,
                                  const float point[3], double at[3])
{
    if (ext->read_core_pose == NULL) return false;
    nmo_engine_physics_core_pose_t pose = {
        .center_of_mass = {NAN, NAN, NAN},
        .axes = {{NAN, NAN, NAN}, {NAN, NAN, NAN}, {NAN, NAN, NAN}},
    };
    if (!ext->read_core_pose(provider->user_data, handle, &pose)) return false;
    double world[3];
    for (int i = 0; i < 3; i++) {
        world[i] = (point[0] * pose.axes[0][i] + point[1] * pose.axes[1][i] +
                    point[2] * pose.axes[2][i]) + pose.center_of_mass[i];
        if (!isfinite(world[i])) return false;
    }
    memcpy(at, world, sizeof(world));
    return true;
}

static bool impulse_world_active(const nmo_engine_t *engine)
{
    return !engine->shutdown_requested &&
           eng_physics_of(engine)->reset_requested == ENG_PHYSICS_WORLD_RESET_NONE;
}

static void push_world_impulse(nmo_engine_t *engine, const nmo_engine_physics_provider_t *provider,
                               void *handle, const eng_vector_t *core_point, double at[3],
                               const float impulse[3])
{
    eng_physics_t *physics = eng_physics_of(engine);
    const nmo_engine_physics_provider_extensions_t *ext = &physics->provider.extensions;
    const bool wide = ext->push_world_f64 != NULL;
    if (!wide && provider->push == NULL) return;

    if (core_point != NULL) {
        bool resolved = false;
        float point[3];
        eng_physics_set3(point, *core_point);
        if (wide && ext->core_point_to_world_f64 != NULL) {
            double reported[3] = {NAN, NAN, NAN};
            resolved = ext->core_point_to_world_f64(provider->user_data, handle, point, reported) &&
                       isfinite(reported[0]) && isfinite(reported[1]) && isfinite(reported[2]);
            if (resolved) memcpy(at, reported, sizeof(reported));
        }
        if (wide && !resolved && impulse_world_active(engine)) {
            resolved = core_pose_point_world(provider, ext, handle, point, at);
        }
        if (!resolved && impulse_world_active(engine) && ext->core_point_to_world != NULL) {
            float reported[3] = {NAN, NAN, NAN};
            resolved = ext->core_point_to_world(provider->user_data, handle, point, reported) &&
                       isfinite(reported[0]) && isfinite(reported[1]) && isfinite(reported[2]);
            if (resolved) {
                for (int i = 0; i < 3; i++) at[i] = reported[i];
            }
        }
        if (!wide && !resolved && impulse_world_active(engine)) {
            (void)core_pose_point_world(provider, ext, handle, point, at);
        }
        if (!impulse_world_active(engine)) return;
    }
    if (wide) {
        ext->push_world_f64(provider->user_data, handle, at, impulse);
    } else {
        const float rounded[3] = {(float)at[0], (float)at[1], (float)at[2]};
        provider->push(provider->user_data, handle, rounded, impulse);
    }
}

static void dispatch_impulse(nmo_engine_t *engine, const nmo_engine_physics_provider_t *provider,
                              const eng_physics_object_t *object, const nmo_engine_physics_push_t *inputs,
                              bool two_points, float magnitude)
{
    const nmo_object_id_t target = object->desc.entity;
    const bool self = inputs->referential == target;
    const nmo_engine_physics_provider_extensions_t *ext = &eng_physics_of(engine)->provider.extensions;
    const eng_vector_t pos = eng_physics_to_world(engine, inputs->referential, inputs->position);
    nmo_engine_physics_impulse_t request = {.magnitude = magnitude, .point_in_core = self};
    eng_physics_set3(request.point, self ? inputs->position : pos);
    double *dir = request.world_direction;
    if (two_points) {
        eng_vector_t to = eng_physics_to_world(engine, inputs->direction_ref, inputs->direction);
        dir[0] = (double)to.x - pos.x;
        dir[1] = (double)to.y - pos.y;
        dir[2] = (double)to.z - pos.z;
    } else {
        eng_vector_t v = inputs->direction;
        int32_t ref = eng_physics_entity_of(engine, inputs->direction_ref);
        if (ref >= 0) {
            eng_entity_transform_vector(engine, ref, &v, &inputs->direction, -1, false);
        }
        dir[0] = v.x;
        dir[1] = v.y;
        dir[2] = v.z;
    }
    if (ext->apply_impulse != NULL) {
        ext->apply_impulse(provider->user_data, object->handle, &request);
        return;
    }
    /* PhysicsImpulse tests quad_length against a float cutoff before normalizing. */
    const double squared = dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2];
    double length = 1.0;
    if (squared <= 0.0001f) {
        dir[0] = 1.0;
        dir[1] = dir[2] = 0.0;
    } else {
        length = sqrt(squared);
    }
    for (int k = 0; k < 3; k++) {
        dir[k] = dir[k] / length * magnitude;
    }
    /* Keep the entity-transformed point above for two-point direction. The
     * application point itself is core-relative when Referential is the target. */
    float push[3] = {(float)dir[0], (float)dir[1], (float)dir[2]};
    double at[3] = {pos.x, pos.y, pos.z};
    if (self && ext->push_core != NULL) {
        eng_vector_t axes[3];
        eng_entity_orientation(engine, eng_physics_entity_of(engine, target), &axes[2], &axes[1], &axes[0], -1);
        float core_push[3];
        for (int i = 0; i < 3; i++) {
            core_push[i] = (float)(dir[0] * axes[i].x + dir[1] * axes[i].y + dir[2] * axes[i].z);
        }
        ext->push_core(provider->user_data, object->handle, request.point, core_push, push);
        return;
    }
    if (self && known_core_center(object)) {
        int32_t entity = eng_physics_entity_of(engine, target);
        if (entity >= 0) {
            /* A creation pose or current publication outranks scene edits.
             * A missing publication after a step may hide movement. */
            const bool fresh = object->has_fallback_pose && object->fallback_pose_frame == engine->frame;
            const eng_matrix_t *pose = fresh ? &object->fallback_pose : &eng_entity_at(engine, entity)->world;
            known_core_point_world(pose, inputs->position, object->desc.shift_mass_center, at);
        }
    }
    push_world_impulse(engine, provider, object->handle, self ? &inputs->position : NULL, at, push);
}

bool nmo_engine_physics_apply_impulse(nmo_engine_block_t *b, nmo_object_id_t target,
    const nmo_engine_physics_push_t *inputs, bool two_points, bool constant)
{
    nmo_engine_t *engine = b->engine;
    eng_physics_t *physics = eng_physics_of(engine);
    const float magnitude = constant ? inputs->magnitude * physics->physics_delta : inputs->magnitude;
    int32_t index = eng_physics_profiled_object(b, target);
    if (index < 0 || NMO_ARRAY_DATA(eng_physics_object_t, &physics->objects)[index].desc.fixed) return false;

    const nmo_engine_physics_provider_t *provider = eng_physics_provider_of(engine);
    if (provider != NULL) {
        void *handle = NMO_ARRAY_DATA(eng_physics_object_t, &physics->objects)[index].handle;
        physics->provider_callbacks++;
        if (provider->wake_up != NULL) {
            provider->wake_up(provider->user_data, handle);
            index = eng_physics_live_object(engine, target);
        }
        if (impulse_world_active(engine) && index >= 0 && NMO_ARRAY_DATA(eng_physics_object_t, &physics->objects)[index].handle == handle) {
            dispatch_impulse(engine, provider, &NMO_ARRAY_DATA(eng_physics_object_t, &physics->objects)[index], inputs, two_points, magnitude);
        }
        physics->provider_callbacks--;
        if (engine->shutdown_requested) return false;
    }
    return true;
}

bool nmo_engine_physics_prepare_binding(nmo_engine_block_t *block)
{
    return eng_physics_block_constraint(block) != NULL;
}

bool nmo_engine_physics_binding_active(nmo_engine_block_t *block)
{
    const int32_t *slot = nmo_engine_block_state(block, 0);
    return slot != NULL && *slot != 0;
}

void nmo_engine_physics_cancel_request(nmo_engine_block_t *block)
{
    eng_physics_clear_calls(eng_physics_of(block->engine), nmo_engine_block_id(block));
}

void nmo_engine_physics_request(nmo_engine_block_t *block, nmo_engine_physics_request_t request)
{
    if (request != NMO_ENGINE_PHYSICS_REQUEST_BUOYANCY || !buoyancy_installed(block)) {
        physics_call(block, request);
    }
}

void nmo_engine_physics_request_constraint(nmo_engine_block_t *block, nmo_engine_physics_constraint_kind_t kind)
{
    physics_call(block, kind);
}

void nmo_engine_physics_stop_constraint(nmo_engine_block_t *block)
{
    int32_t *slot = nmo_engine_block_state(block, 0);
    if (slot != NULL) eng_physics_clear_block_constraint(block, slot);
}

void nmo_engine_physics_stop_listener(nmo_engine_block_t *block)
{
    const int32_t *slot = nmo_engine_block_state(block, 0);
    if (slot != NULL && *slot != 0) release_collision_listener(block->engine, (size_t)*slot - 1u);
}

void nmo_engine_physics_stop_contact(nmo_engine_block_t *block, bool pulse_off)
{
    const int32_t *slot = nmo_engine_block_state(block, 0);
    if (slot == NULL || *slot == 0) return;
    nmo_object_id_t target = nmo_engine_block_target(block);
    if (target != 0) (void)eng_physics_profiled_object(block, target);
    release_contacts(block->engine, (size_t)*slot - 1u, pulse_off);
}

void nmo_engine_physics_stop_buoyancy(nmo_engine_block_t *block)
{
    set_buoyancy_installation(block, nmo_engine_block_state(block, 0), 0);
}

void nmo_engine_physics_profile_lookup(nmo_engine_block_t *block, nmo_object_id_t entity)
{
    (void)eng_physics_profiled_object(block, entity);
}

bool nmo_engine_physics_retire_binding(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_RESET && message != NMO_ENGINE_MSG_DETACH &&
        message != NMO_ENGINE_MSG_DELETE) return false;
    eng_physics_t *physics = eng_physics_of(b->engine);
    if (physics->resetting) return false;
    /* A Context reset during simulation cleans up at the deferred PostReset. */
    if (message == NMO_ENGINE_MSG_RESET && b->engine->resetting && eng_physics_busy(physics)) return false;
    eng_physics_clear_calls(physics, nmo_engine_block_id(b));
    return true;
}

void nmo_engine_physics_reset(nmo_engine_t *engine)
{
    eng_physics_reset_world(engine, ENG_PHYSICS_WORLD_RESET_REOPEN);
}

void nmo_engine_physics_set_globals(nmo_engine_t *engine, const nmo_vector_t *gravity, float factor)
{
    eng_physics_t *physics = eng_physics_of(engine);
    const nmo_engine_physics_provider_t *provider = eng_physics_provider_of(engine);
    if (factor < 0.0f) factor = 0.0f;
    physics->time_factor = factor * 0.001f;
    eng_physics_set3(physics->gravity, *gravity);
    if (provider != NULL && provider->set_gravity != NULL) {
        provider->set_gravity(provider->user_data, physics->gravity);
    }
}

void nmo_engine_physics_reset_profiler(nmo_engine_t *engine)
{
    eng_physics_reset_profiler(eng_physics_of(engine));
}

void nmo_engine_physics_publish_profiler(nmo_engine_block_t *b)
{
    const eng_physics_t *physics = eng_physics_of(b->engine);
    nmo_engine_block_set_output_value(b, 0, &physics->has_physics_calls,
                                      sizeof(physics->has_physics_calls));
    nmo_engine_block_set_output_value(b, 1, &physics->physicalize_calls,
                                      sizeof(physics->physicalize_calls));
    nmo_engine_block_set_output_value(b, 2, &physics->dephysicalize_calls,
                                      sizeof(physics->dephysicalize_calls));
    nmo_engine_block_set_output_value(b, 3, &physics->has_physics_time,
                                      sizeof(physics->has_physics_time));
    nmo_engine_block_set_output_value(b, 4, &physics->dephysicalize_time,
                                      sizeof(physics->dephysicalize_time));
}

