#ifndef NMO_PHYSICS_IVP_INTERNAL_H
#define NMO_PHYSICS_IVP_INTERNAL_H

#include "engine/nmo_physics_ivp.h"
#include "engine/nmo_engine_physics.h"

#ifdef NMO_HAS_CHECKPOINTS
#include <ivp/base/ivp_memory_region.h>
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

/* A physical object: the IVP object, its ball surface manager and collision listener */
typedef struct ivp_body {
    struct nmo_physics_ivp *owner;
    ivp_object_t *object; /* NULL once its environment is gone */
    nmo_object_id_t entity;
    float world_scale[3];
    struct ivp_body *previous_awake, *next_awake;
    ivp_surman_ball_t ball;
    struct nmo_ivp_shape *shape;
    char *name; /* IVP borrows this from the body, independently of scene renames. */
    ivp_collision_listener_t listener;
    bool listening;
} ivp_body_t;

/* Immutable mesh or compound-ball geometry, pinned by live bodies, cache entries and images. */
typedef struct nmo_ivp_shape {
    size_t references;
#ifdef NMO_HAS_CHECKPOINTS
    size_t surface_bytes;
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
    ivp_constraint_state_t constraint;
    ivp_spring_state_t spring;
    /* force: where (core space) and what (world space) it pushes */
    ivp_body_t *body;
    ivp_vec3r_t position_cs;
    ivp_vec3r_t force_ws;
    ivp_controller_handle_t controller;
    bool alive;
} ivp_joint_t;

struct nmo_physics_ivp {
    nmo_engine_t *engine;
    nmo_allocator_t *allocator;
    nmo_allocator_t host;
    ivp_allocator_t ivp_allocator; /* host-backed builders and legacy environment */
#ifdef NMO_HAS_CHECKPOINTS
    /* Net geometry-builder allocations, including the raw aligned-allocation header.
     * Checkpoint worlds use the system heap for geometry and the IVP region for dynamics. */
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
    /* CKIpionManager::m_LiquidSurfaces: the liquids' surfaces, which their buoyancy reads */
    ivp_liquid_t **liquids;
    size_t liquid_count, liquid_capacity;
};

#ifdef _MSC_VER
#pragma warning(pop)
#endif

enum { IVP_STORAGE_ALIGNMENT = 16 };

void nmo_ivp_release_shape(nmo_ivp_shape_t *shape);

#ifdef NMO_HAS_CHECKPOINTS
nmo_physics_ivp_t *nmo_ivp_region_adapter_create(void);
#endif
#endif
