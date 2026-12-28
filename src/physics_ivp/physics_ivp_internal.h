#ifndef NMO_PHYSICS_IVP_INTERNAL_H
#define NMO_PHYSICS_IVP_INTERNAL_H

#include "engine/nmo_physics_ivp.h"
#include "engine/nmo_engine_physics.h"

#ifdef NMO_HAS_CHECKPOINTS
#include <ivp/base/ivp_memory_region.h>
#ifdef NMO_IVP_HANDLE_WORLD
#include <ivp/dynamics/ivp_world.h>
#endif
#endif
#include <ivp/controllers/ivp_actuator_spring.h>
#include <ivp/controllers/ivp_constraint.h>
#include <ivp/controllers/ivp_controller.h>
#include <ivp/controllers/ivp_controller_buoyancy.h>
#include <ivp/controllers/ivp_liquid_surface.h>
#include <ivp/dynamics/ivp_environment.h>
#include <ivp/dynamics/ivp_object.h>
#include <ivp/events/ivp_listener_collision.h>
#include <ivp/events/ivp_listener_object.h>
#include <ivp/geometry/ivp_compact_surface.h>
#include <ivp/geometry/ivp_surman.h>

/* Stable CK binding. The handle world owns collision and revival state.
 * The legacy provider embeds this binding first in its larger record. */
typedef struct ivp_body {
    struct nmo_physics_ivp *owner;
    struct nmo_ivp_shape *shape;
    nmo_object_id_t entity;
    float world_scale[3];
#ifdef NMO_IVP_HANDLE_WORLD
    ivp_body_h_t handle;
#endif
} ivp_body_t;

typedef struct ivp_legacy_body {
    ivp_body_t binding;
    ivp_object_t *object;
    ivp_body_t *previous_awake, *next_awake;
    ivp_surman_ball_t ball;
    char *name; /* IVP borrows this independently of scene renames. */
    ivp_collision_listener_t listener;
    bool listening;
} ivp_legacy_body_t;

/* Immutable mesh or compound-ball geometry, pinned by live bodies, cache entries and images. */
typedef struct nmo_ivp_shape {
    size_t references;
#ifdef NMO_HAS_CHECKPOINTS
    size_t surface_bytes;
#ifdef NMO_IVP_HANDLE_WORLD
    ivp_shape_t *native;
#endif
#endif
    nmo_allocator_t allocator;
    char *name;
#ifdef NMO_HAS_CHECKPOINTS
    struct nmo_ivp_geometry_entry *shared;
#endif
    ivp_surman_polygon_t surman;
} nmo_ivp_shape_t;

/* A buoyancy's liquid surface, and its attacher until that goes */
typedef struct ivp_liquid {
    ivp_liquid_surface_simple_t surface;
    ivp_buoyancy_attacher_t *attacher;
} ivp_liquid_t;

#ifdef _MSC_VER
/* The IVP state and vectors require the padding in these records. */
#pragma warning(push)
#pragma warning(disable: 4324)
#endif

/* A constraint, spring or force: its IVP state and controller */
typedef struct ivp_joint {
    nmo_engine_physics_constraint_kind_t kind;
    bool alive;
#ifdef NMO_IVP_HANDLE_WORLD
    ivp_joint_h_t handle;
#endif
} ivp_joint_t;

typedef struct ivp_legacy_joint {
    ivp_joint_t binding;
    ivp_constraint_state_t constraint;
    ivp_spring_state_t spring;
    /* force: where (core space) and what (world space) it pushes */
    ivp_body_t *body;
    ivp_vec3r_t position_cs;
    ivp_vec3r_t force_ws;
    ivp_controller_handle_t controller;
} ivp_legacy_joint_t;

struct nmo_physics_ivp {
    nmo_engine_t *engine;
    nmo_allocator_t *allocator;
    nmo_allocator_t host;
    ivp_allocator_t ivp_allocator; /* host-backed builders and legacy environment */
#ifdef NMO_HAS_CHECKPOINTS
    /* Net geometry-builder allocations, including the raw aligned-allocation header.
     * Checkpoint worlds use the system heap for geometry and the IVP region for dynamics. */
#ifdef NMO_IVP_HANDLE_WORLD
    /* Stable host resources. Only the typed handles and their CK bindings
       roll back with the adapter. Dynamics roll back via ivp_world_restore. */
    ivp_world_t *world;
    ivp_world_snapshot_t *empty;
    bool world_open, world_failed, in_event;
    ivp_time_t event_time;
    uint32_t *by_slot; /* body creation-order index, UINT32_MAX if unbound */
    size_t slot_count, slot_capacity;
    ivp_body_h_t *awake;
    size_t awake_capacity;
#endif
    size_t builder_bytes;
    ivp_memory_region_t *region;
    struct nmo_ivp_workspace *workspace; /* external to the restored region */
    nmo_allocator_t region_allocator;
#endif
    size_t allocation_failures;
    ivp_environment_t *env;
    ivp_vec3r_t gravity;
    nmo_ivp_shape_t **shapes;
    size_t shape_count, shape_capacity;
    ivp_body_t **bodies;
    size_t body_count, body_capacity;
    ivp_listener_object_t object_listener;
    ivp_body_t *last_awake;
    ivp_joint_t **joints;
    size_t joint_count, joint_capacity;
    size_t joint_slots; /* handle worlds retain inactive proxies after the live prefix */
    /* CKIpionManager::m_LiquidSurfaces: the liquids' surfaces, which their buoyancy reads */
    ivp_liquid_t **liquids;
    size_t liquid_count, liquid_capacity;
#if defined(NMO_COW_ENABLED) && defined(NMO_IVP_HANDLE_WORLD)
    /* Stable destination for an appended CK binding. The creation-order
     * list may move independently when an earlier body retires. */
#define NMO_IVP_BODY_SLOTS 128u
/* Named shapes a transfer can describe. They outlive their bodies, so there are more. */
#define NMO_IVP_SHAPE_LIMIT 256u
    ivp_body_t body_slots[NMO_IVP_BODY_SLOTS];
#endif
};

#ifdef _MSC_VER
#pragma warning(pop)
#endif

static inline bool nmo_ivp_uses_handles(const nmo_physics_ivp_t *p)
{
#ifdef NMO_IVP_HANDLE_WORLD
    return p->world != NULL;
#else
    (void)p;
    return false;
#endif
}

static inline ivp_legacy_body_t *nmo_ivp_legacy_body(ivp_body_t *body)
{
    return (ivp_legacy_body_t *)body;
}

static inline ivp_object_t *nmo_ivp_legacy_object(const ivp_body_t *body)
{
    return ((const ivp_legacy_body_t *)body)->object;
}

enum { IVP_STORAGE_ALIGNMENT = 16 };

#ifdef NMO_IVP_HANDLE_WORLD
bool nmo_ivp_world_init(nmo_physics_ivp_t *p);
void nmo_ivp_world_dispose(nmo_physics_ivp_t *p);
void nmo_ivp_world_reset(nmo_physics_ivp_t *p);
void nmo_ivp_world_drain(nmo_physics_ivp_t *p);
static inline ivp_body_t *nmo_ivp_world_lookup(const nmo_physics_ivp_t *p, ivp_body_h_t h)
{
    if (!ivp_body_h_is_valid(h) || h.slot >= p->slot_count) return NULL;
    uint32_t index = p->by_slot[h.slot];
    if (index >= p->body_count) return NULL;
    ivp_body_t *body = p->bodies[index];
    return ivp_body_h_eq(body->handle, h) ? body : NULL;
}

void nmo_ivp_world_reindex(nmo_physics_ivp_t *p, size_t first);
bool nmo_ivp_world_add(ivp_body_t *body, const ivp_object_template_t *t);
bool nmo_ivp_world_join(nmo_physics_ivp_t *p, ivp_joint_t *joint,
                        const nmo_engine_physics_constraint_t *c, ivp_body_t *a, ivp_body_t *b);
void nmo_ivp_world_publish(nmo_physics_ivp_t *p);
void nmo_ivp_publish_pose(ivp_body_t *body, const ivp_transform_r_t *m);
#endif

void nmo_ivp_release_shape(nmo_ivp_shape_t *shape);

#ifdef NMO_HAS_CHECKPOINTS
nmo_physics_ivp_t *nmo_ivp_region_adapter_create(void);
#endif
#endif
