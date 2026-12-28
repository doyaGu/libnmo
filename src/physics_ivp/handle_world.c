#include "geometry_cache.h"
#include <ivp/math/ivp_transform.h>
#include "core/nmo_allocator_util.h"
#include <ivp/base/ivp_allocator.h>
#include <string.h>

bool nmo_ivp_world_init(nmo_physics_ivp_t *p)
{
    ivp_world_config_t config;
    ivp_world_config_init(&config);
    config.gravity = p->gravity;
    config.collision_filter = IVP_WORLD_FILTER_NONE;
    config.grow_event_ring = true;
    p->world = ivp_world_create(&config, NULL);
    if (!p->world) return false;
    ivp_world_set_gravity(p->world, &p->gravity);
    p->empty = ivp_world_capture(p->world, NULL);
    return p->empty != NULL;
}

void nmo_ivp_world_dispose(nmo_physics_ivp_t *p)
{
    if (p->empty) ivp_world_snapshot_release(p->empty);
    if (p->world) ivp_world_destroy(p->world);
}

void nmo_ivp_world_reset(nmo_physics_ivp_t *p)
{
    p->world_failed = ivp_world_restore(p->world, p->empty) != IVP_OK;
    p->world_open = false;
    for (size_t i = 0; i < p->joint_count; ++i) p->joints[i]->alive = false;
    for (size_t i = 0; i < p->body_count; ++i) p->bodies[i]->handle = ivp_body_invalid();
    p->slot_count = 0;
}

/* The public body enumeration preserves creation order. A deletion shifts
 * its suffix, including inert bindings retained across a close/reopen. */
void nmo_ivp_world_reindex(nmo_physics_ivp_t *p, size_t first)
{
    for (size_t i = first; i < p->body_count; ++i) {
        ivp_body_h_t h = p->bodies[i]->handle;
        if (ivp_body_h_is_valid(h)) p->by_slot[h.slot] = (uint32_t)i;
    }
}

enum { INLINE_AWAKE = 128 };

bool nmo_ivp_world_add(ivp_body_t *body, const ivp_object_template_t *t)
{
    nmo_physics_ivp_t *p = body->owner;
    if (p->body_count >= UINT32_MAX) return false;
    if (p->body_count >= INLINE_AWAKE &&
        !nmo_reserve_items(p->allocator, (void **)&p->awake, 0, &p->awake_capacity,
                           p->body_count + 1, sizeof(*p->awake))) return false;
    ivp_body_desc_t d;
    ivp_body_desc_init(&d);
    d.client_id = body->entity;
    d.mass = t->mass;
    d.material = t->material;
    d.rot_inertia = t->rot_inertia;
    d.rot_inertia_is_factor = t->rot_inertia_is_factor;
    d.auto_check_rot_inertia = t->auto_check_rot_inertia;
    d.position = t->position;
    d.orientation = t->orientation;
    d.speed_damp_factor = t->speed_damp_factor;
    d.rot_speed_damp_factor = t->rot_speed_damp_factor;
    d.unmovable = t->physical_unmoveable;
    d.enable_collision = t->enable_collision_detection;
    d.use_mass_center_override = t->use_mass_center_override;
    d.mass_center_override = t->mass_center_override;
    d.start_in_simulation = false;
    d.listen_collisions = false;
    if (t->nocoll_group_ident) {
        size_t n = strlen(t->nocoll_group_ident);
        if (n >= sizeof(d.nocoll_group_ident)) n = sizeof(d.nocoll_group_ident) - 1;
        memcpy(d.nocoll_group_ident, t->nocoll_group_ident, n);
        d.nocoll_group_ident[n] = 0;
    }
    d.shape = body->shape ? nmo_ivp_retain_polygon(body->shape) : ivp_shape_create_ball(t->ball_radius, NULL);
    if (!d.shape) return false;
    body->handle = ivp_world_create_body(p->world, &d, NULL);
    ivp_shape_release(d.shape);
    if (!ivp_body_h_is_valid(body->handle)) return false;
    size_t slot = body->handle.slot;
    size_t required = slot + 1;
#ifdef NMO_COW_ENABLED
    if (required < NMO_IVP_BODY_SLOTS) required = NMO_IVP_BODY_SLOTS;
#endif
    if (!nmo_reserve_items(p->allocator, (void **)&p->by_slot, p->slot_count,
                           &p->slot_capacity, required, sizeof(*p->by_slot))) {
        ivp_world_destroy_body(p->world, body->handle);
        return false;
    }
    while (p->slot_count <= slot) p->by_slot[p->slot_count++] = UINT32_MAX;
    p->by_slot[slot] = (uint32_t)p->body_count;
    return true;
}

static ivp_vec3r_t vector(const float v[3])
{
    return ivp_vec3r(v[0], v[1], v[2]);
}

bool nmo_ivp_world_join(nmo_physics_ivp_t *p, ivp_joint_t *joint,
                        const nmo_engine_physics_constraint_t *c, ivp_body_t *a, ivp_body_t *b)
{
    ivp_joint_kind_t kind;
    switch (c->kind) {
    case NMO_ENGINE_PHYSICS_SPRING: kind = IVP_JOINT_SPRING; break;
    case NMO_ENGINE_PHYSICS_HINGE: kind = IVP_JOINT_HINGE; break;
    case NMO_ENGINE_PHYSICS_SLIDER: kind = IVP_JOINT_SLIDER; break;
    case NMO_ENGINE_PHYSICS_BALL_JOINT_TWO_ANCHORS: kind = IVP_JOINT_BALL_SOCKET_TENSE; break;
    case NMO_ENGINE_PHYSICS_FORCE: kind = IVP_JOINT_CORE_IMPULSE_FORCE; break;
    default: kind = IVP_JOINT_BALL_SOCKET; break;
    }
    ivp_joint_desc_t d;
    ivp_joint_desc_init(&d, kind);
    d.body_a = a->handle;
    d.body_b = kind == IVP_JOINT_CORE_IMPULSE_FORCE ? ivp_body_invalid() : b->handle;
    d.use_world_anchor = true;
    d.anchor_ws = vector(c->anchor);
    d.anchor_b_ws = vector(c->anchor2);
    d.axis_ws = vector(c->axis);
    d.axis_limited = c->limited;
    d.axis_lower = c->lower;
    d.axis_upper = c->upper;
    d.stiffness = c->constant;
    d.spring_damping = c->damping;
    d.rest_length = c->length;
    d.rel_pos_damp = (float)c->global_damping;
    /* CK subtracts the two float anchors before widening. Keep all
       projections in the adapter under its FP contraction settings. */
    if (kind == IVP_JOINT_SPRING || kind == IVP_JOINT_BALL_SOCKET_TENSE) {
        ivp_transform_r_t ref;
        if (ivp_world_body_get_transform_at(p->world, a->handle, &ref) != IVP_OK) return false;
        d.use_world_anchor = false;
        ivp_transform_inv_point(&d.anchor_a_os, &ref, &d.anchor_ws);
        if (kind == IVP_JOINT_SPRING) {
            if (ivp_world_body_get_transform_at(p->world, b->handle, &ref) != IVP_OK) return false;
            ivp_transform_inv_point(&d.anchor_b_os, &ref, &d.anchor_b_ws);
        } else {
            ivp_vec3r_t delta = ivp_vec3r(c->anchor2[0] - c->anchor[0],
                                         c->anchor2[1] - c->anchor[1],
                                         c->anchor2[2] - c->anchor[2]);
            ivp_transform_inv_dir(&d.anchor_b_os, &ref, &delta);
        }
    } else if (kind == IVP_JOINT_CORE_IMPULSE_FORCE) {
        d.use_world_anchor = false;
        d.force_pos_cs = d.anchor_ws;
        if (!c->anchor_is_core_space) {
            ivp_transform_r_t core;
            if (ivp_world_body_get_core_transform_at(p->world, a->handle, &core) != IVP_OK) return false;
            ivp_transform_inv_point(&d.force_pos_cs, &core, &d.anchor_b_ws);
        }
        d.force_ws = d.axis_ws;
    }
    joint->handle = ivp_world_create_joint(p->world, &d, NULL);
    return ivp_joint_h_is_valid(joint->handle);
}

static void notify(nmo_physics_ivp_t *p, const ivp_world_event_t *event, bool first)
{
    nmo_object_id_t object = (nmo_object_id_t)(first ? event->client_id_a : event->client_id_b);
    nmo_object_id_t other = (nmo_object_id_t)(first ? event->client_id_b : event->client_id_a);
    if (event->kind == IVP_WORLD_EVENT_COLLISION) {
        nmo_engine_physics_collision_t c = {.object = object, .other = other, .object_first = first};
        for (int i = 0; i < 3; ++i) {
            c.speed[i] = (float)event->contact_speed_ws.k[i];
            c.normal[i] = (float)event->contact_normal_ws.k[i];
            c.point[i] = (float)event->contact_point_ws.k[i];
        }
        nmo_engine_physics_collision(p->engine, &c);
    } else if (event->kind == IVP_WORLD_EVENT_FRICTION_CREATED ||
               event->kind == IVP_WORLD_EVENT_FRICTION_DELETED) {
        nmo_engine_physics_contact(p->engine, object, other,
                                   event->kind == IVP_WORLD_EVENT_FRICTION_CREATED);
    }
}

void nmo_ivp_world_drain(nmo_physics_ivp_t *p)
{
    /* Contact delay is measured from the original callback, which can
       precede the end of a multi-PSI step. Preserve nested delivery. */
    bool active = p->in_event;
    ivp_time_t time = p->event_time;
    ivp_world_event_t event;
    while (ivp_world_poll_events(p->world, &event, 1)) {
        p->in_event = true;
        p->event_time = event.time;
        if (event.flags & IVP_WORLD_EVENT_FLAG_LISTEN_A) notify(p, &event, true);
        if (event.flags & IVP_WORLD_EVENT_FLAG_LISTEN_B) notify(p, &event, false);
    }
    p->in_event = active;
    p->event_time = time;
    if (ivp_world_dropped_event_count(p->world)) p->world_failed = true;
}

void nmo_ivp_world_publish(nmo_physics_ivp_t *p)
{
    /* Revival order is a per-call scratch result, not simulation state.
     * Keep the common case off the adapter's rollback pages. The query
     * overwrites the entire consumed prefix before any transform callback. */
    ivp_body_h_t local[INLINE_AWAKE];
    ivp_body_h_t *awake = p->body_count <= INLINE_AWAKE ? local : p->awake;
    size_t capacity = awake == local ? INLINE_AWAKE : p->awake_capacity;
    size_t n = ivp_world_list_awake_bodies_revival_order(p->world, awake, capacity);
    if (n > capacity) {
        p->world_failed = true;
        return;
    }
    for (size_t i = 0; i < n; ++i) {
        ivp_body_h_t h = awake[i];
        ivp_body_t *body = nmo_ivp_world_lookup(p, h);
        ivp_transform_r_t m;
        if (!body || ivp_world_body_get_transform_at(p->world, h, &m) != IVP_OK) {
            p->world_failed = true;
            return;
        }
        nmo_ivp_publish_pose(body, &m);
    }
}
