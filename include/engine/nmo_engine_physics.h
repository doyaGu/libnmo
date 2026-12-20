/**
 * @file nmo_engine_physics.h
 * @brief Physics world queries and host simulation providers.
 */

#ifndef NMO_ENGINE_PHYSICS_H
#define NMO_ENGINE_PHYSICS_H

#include "engine/nmo_engine.h"

#define NMO_ENGINE_PHYSICS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_PHYSICS_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/*
 * The physics blocks (physics_RT: Physicalize, Set Physics Hinge, Slider,
 * Spring, Ball Joint and Globals, SetPhysicsForce, Physics Impulse, Physics
 * WakeUp, PhysicsCollDetection, PhysicsContinuousContact, PhysicsBuoyancy,
 * Physics Reset) keep what CKIpionManager keeps: the physical objects with
 * their parameters, the constraints between them, the gravity and the time
 * factor. The host's provider simulates and moves the entities
 * (nmo_engine_set_entity_world_matrix()) each frame; without one, nothing
 * moves. Positions and directions are in world space.
 */

typedef enum nmo_engine_physics_shape {
    NMO_ENGINE_PHYSICS_BALL = 0,    /* a centered sphere */
    NMO_ENGINE_PHYSICS_POLYGON = 1, /* the convex and concave meshes, by surface name */
    NMO_ENGINE_PHYSICS_COMPOUND_BALLS = 2 /* private polygon built from offset or multiple balls */
} nmo_engine_physics_shape_t;

typedef struct nmo_engine_physics_ball {
    float center[3]; /* unscaled, in entity space */
    float radius;
} nmo_engine_physics_ball_t;

typedef struct nmo_engine_physics_object {
    nmo_object_id_t entity;
    nmo_engine_physics_shape_t shape;
    float ball_radius;
    const nmo_object_id_t *convex;  /* the meshes, in Physicalize's order (0 for none) */
    int32_t convex_count;
    const nmo_object_id_t *concave;
    int32_t concave_count;
    const char *collision_surface;  /* the name a polygon shape is shared by */
    const char *collision_group;
    float scale[3];                 /* the entity's local scale, which polygon shapes take */
    bool fixed;
    bool start_frozen;
    bool enable_collision;          /* false for a ball without a surface name, as in CK */
    bool automatic_mass_center;
    float shift_mass_center[3];     /* with automatic_mass_center false */
    float friction;
    float elasticity;
    float mass;
    float linear_damping;
    float rotation_damping;
} nmo_engine_physics_object_t;

typedef enum nmo_engine_physics_constraint_kind {
    NMO_ENGINE_PHYSICS_HINGE = 0,
    NMO_ENGINE_PHYSICS_SLIDER = 1,
    NMO_ENGINE_PHYSICS_SPRING = 2,
    NMO_ENGINE_PHYSICS_BALL_JOINT = 3,
    NMO_ENGINE_PHYSICS_FORCE = 4,   /* SetPhysicsForce: a constant force on object1 alone */
    NMO_ENGINE_PHYSICS_BALL_JOINT_TWO_ANCHORS = 5
} nmo_engine_physics_constraint_kind_t;

typedef struct nmo_engine_physics_constraint {
    nmo_engine_physics_constraint_kind_t kind;
    nmo_object_id_t object1;        /* the block's target */
    nmo_object_id_t object2;
    float anchor[3];                /* hinge, slider, ball joint: world anchor; spring: on object1;
                                       force: where it pushes, in object1's own space */
    float anchor2[3];               /* spring/two-anchor ball joint: world anchor on object2;
                                       non-core force: original world point at creation */
    float axis[3];                  /* hinge: the rotation axis; slider: second - first point;
                                       force: the force */
    bool limited;
    bool anchor_is_core_space;      /* force only: anchor is already in the center-of-mass frame */
    float lower, upper;             /* hinge: radians; slider: along the axis */
    float length, constant, damping, global_damping; /* spring */
} nmo_engine_physics_constraint_t;

/*
 * PhysicsBuoyancy: the object becomes a phantom (no collisions, it only
 * notes the objects in it) whose intruding objects float in a liquid: the
 * plane through the three surface points (IVP_U_Float_Hesse::calc_hesse,
 * normalized), with the current flowing at `current`.
 */
typedef struct nmo_engine_physics_buoyancy {
    nmo_object_id_t object;
    float surface[3][3];      /* three points of the liquid's surface, world space */
    float current[3];         /* the current's velocity (m/s), world space */
    float density;            /* medium density, kg/m^3 */
    float damp_factor;        /* pressure damping */
    float friction_factor;
    float viscosity;
    float torque_factor;      /* "Airplane like factor" */
    float suction_factor;     /* the viscosity's input factor */
} nmo_engine_physics_buoyancy_t;

typedef struct nmo_engine_physics_provider {
    void *user_data;
    /* Each may be NULL. A handle is the provider's; the engine passes it back. */
    nmo_status_t (*create_object)(void *user_data, const nmo_engine_physics_object_t *object,
                                  void **out_handle);
    void (*destroy_object)(void *user_data, void *handle);
    nmo_status_t (*create_constraint)(void *user_data,
                                      const nmo_engine_physics_constraint_t *constraint,
                                      void *object1, void *object2, void **out_handle);
    void (*destroy_constraint)(void *user_data, void *handle);
    /* A world-space impulse and point. For a self-reference with an explicit
     * center or a centered sphere, the fallback prefers the pose written
     * by the preceding simulate call and otherwise uses the entity's pose.
     * Other automatic centers use the entity transform. */
    void (*push)(void *user_data, void *object, const float position[3], const float impulse[3]);
    void (*wake_up)(void *user_data, void *object);
    void (*set_gravity)(void *user_data, const float gravity[3]);
    /* Set Physics Globals' Clean Physics World and Physics Reset: the environment made
     * again (Physics Reset then destroys every object and constraint handle) */
    void (*reset)(void *user_data);
    /* A step of `seconds` (the frame time smoothed, times the time factor) */
    void (*simulate)(void *user_data, nmo_engine_t *engine, float seconds);
    /* Report the object's collisions and contacts (nmo_engine_physics_collision and
     * nmo_engine_physics_contact) from now on, or no more */
    void (*listen)(void *user_data, void *object, bool listen);
    /* The simulation's time in seconds (IVP_Environment::current_time) */
    double (*time)(void *user_data);
    /* DeleteCollisionSurfaces: drop the shapes kept by collision surface name (nothing is
     * physical then) */
    void (*delete_surfaces)(void *user_data);
    /* PhysicsBuoyancy: the object becomes a phantom and receives a liquid.
     * Return NMO_OK on installation. On a recoverable failure that leaves the
     * body intact (or after rolling back a new phantom conversion), return the
     * failure code (such as NMO_ERR_NOMEM, NMO_ERR_INVALID_ARGUMENT, or
     * NMO_ERR_INVALID_STATE) so the engine keeps the body physical and
     * uninstalled. If a new phantom conversion could not be rolled back and the
     * provider retired the underlying body instead, return NMO_ERR_CORRUPT so
     * the engine retires its physical record and dependent bindings. */
    nmo_status_t (*add_buoyancy)(void *user_data, void *object,
                                 const nmo_engine_physics_buoyancy_t *buoyancy);
} nmo_engine_physics_provider_t;

typedef struct nmo_engine_physics_core_pose {
    double center_of_mass[3]; /* Core origin in world space. */
    double axes[3][3];       /* World direction of each core-space unit axis. */
} nmo_engine_physics_core_pose_t;

typedef struct nmo_engine_physics_impulse {
    double world_direction[3]; /* Before the cutoff, normalization and scaling. */
    float point[3];            /* Authored core point or transformed world point. */
    float magnitude;           /* Includes frame-time scaling for Constant Force. */
    bool point_in_core;
} nmo_engine_physics_impulse_t;

/** Optional provider capabilities. Initialize struct_size to sizeof this
 * structure. The original provider table has a fixed binary layout. */
typedef struct nmo_engine_physics_provider_extensions {
    size_t struct_size;
    /* Self-referential Impulse supplies the authored point in core space, the
     * impulse projected onto the entity's unit axes, and the world impulse.
     * Providers with a separate simulated pose can project the world impulse
     * using their own rigid-body orientation. */
    void (*push_core)(void *user_data, void *object, const float position_core[3],
                      const float impulse_core[3], const float impulse_world[3]);
    /* For world-only push, resolve a core-space point using the body's
     * simulated pose and center of mass. Called after wake_up. This is a
     * read-only query on a borrowed handle. False leaves the fallback in use. */
    bool (*core_point_to_world)(void *user_data, void *object, const float position_core[3],
                                float position_world[3]);
    /* With push_world_f64, try the wider query and the core pose before
     * accepting a float world point. Both use the same borrowed handle. */
    bool (*core_point_to_world_f64)(void *user_data, void *object, const float position_core[3],
                                    double position_world[3]);
    void (*push_world_f64)(void *user_data, void *object, const double position_world[3],
                           const float impulse[3]);
    /* Sample the current simulated core on the borrowed body handle,
     * including while asleep or queued for revival. The sample is valid
     * for this impulse only. Return false if unavailable. With a float
     * push, this read follows the float point query. This is read-only. */
    bool (*read_core_pose)(void *user_data, void *object, nmo_engine_physics_core_pose_t *out);
    /* Apply the complete impulse in the simulation's own arithmetic, after
     * wake_up. This takes precedence over the point-query and push hooks. */
    void (*apply_impulse)(void *user_data, void *object, const nmo_engine_physics_impulse_t *impulse);
    /* Optional separate pose publication. With this hook, simulate advances
     * the world and reports events. After contacts are processed, this hook
     * writes the simulated poses to the scene. */
    void (*publish_poses)(void *user_data, nmo_engine_t *engine);
} nmo_engine_physics_provider_extensions_t;

/** Optional paired hooks for providers that can close a world without reopening it.
 * close_world stops the world, leaving its handle wrappers valid for the destroy
 * callbacks. open_world starts an empty world with default gravity. */
typedef struct nmo_engine_physics_world_lifecycle {
    void (*close_world)(void *user_data);
    void (*open_world)(void *user_data);
} nmo_engine_physics_world_lifecycle_t;

/* A collision of a listened object (IVP_Event_Collision before its impact) */
typedef struct nmo_engine_physics_collision {
    nmo_object_id_t object;  /* the listened object */
    nmo_object_id_t other;
    bool object_first;       /* whether it is the contact's first object */
    float speed[3];          /* the contact's speed: the second object's surface relative to the first */
    float normal[3];         /* the surface normal, from the first object toward the second */
    float point[3];          /* where they touch */
} nmo_engine_physics_collision_t;

/** A provider reports a listened object's collision (PhysicsCollDetection hears it). */
NMO_API void nmo_engine_physics_collision(nmo_engine_t *engine,
                                          const nmo_engine_physics_collision_t *collision);
/**
 * A provider reports a listened object's contact with `other` starting or
 * ending (friction created or deleted; PhysicsContinuousContact hears it).
 */
NMO_API void nmo_engine_physics_contact(nmo_engine_t *engine, nmo_object_id_t object,
                                        nmo_object_id_t other, bool started);

/** Give the engine a physics provider (copied); NULL for none. Keep its code and
 * user_data valid until replacement, removal or engine destruction completes. */
NMO_API void nmo_engine_set_physics_provider(nmo_engine_t *engine,
                                             const nmo_engine_physics_provider_t *provider);
/** Supply paired world hooks alongside the copied provider. They use its user_data.
 * PostReset only closes the world. Play opens it again. The Reset blocks close
 * and reopen it within the same execution. With legacy providers, PostReset
 * releases the handles and Play calls provider.reset to rebuild the world.
 * A reset requested inside simulation or a pending physics callback defers
 * teardown until the callback returns. */
NMO_API void nmo_engine_set_physics_provider_with_lifecycle(
    nmo_engine_t *engine, const nmo_engine_physics_provider_t *provider,
    const nmo_engine_physics_world_lifecycle_t *lifecycle);
/** Replace the provider on the engine's creation thread between engine callbacks.
 * The old world is retired through
 * its own hooks and the new provider starts with an empty world. On
 * NMO_ERR_INVALID_STATE the current provider remains installed. The void setters
 * use the same operation and leave the provider installed if it cannot run. */
NMO_API nmo_status_t nmo_engine_replace_physics_provider(
    nmo_engine_t *engine, const nmo_engine_physics_provider_t *provider,
    const nmo_engine_physics_world_lifecycle_t *lifecycle);
/** Replace the provider with a copied, size-tagged extension table.
 * NULL extensions are equivalent to nmo_engine_replace_physics_provider. */
NMO_API nmo_status_t nmo_engine_replace_physics_provider_ex(
    nmo_engine_t *engine, const nmo_engine_physics_provider_t *provider,
    const nmo_engine_physics_world_lifecycle_t *lifecycle,
    const nmo_engine_physics_provider_extensions_t *extensions);
/** Seed the smoothed frame delta in milliseconds for the installed provider between steps. */
NMO_API bool nmo_engine_set_physics_delta(nmo_engine_t *engine, const void *user_data, float delta_ms);
/** Remove the provider with this user_data. NMO_ERR_NOT_FOUND means it is no longer installed. */
NMO_API nmo_status_t nmo_engine_release_physics_provider(nmo_engine_t *engine, const void *user_data);
/** Whether `entity` is physical; `out` (optional) its parameters, valid until the next step. */
NMO_API bool nmo_engine_physics_object(const nmo_engine_t *engine, nmo_object_id_t entity,
                                       nmo_engine_physics_object_t *out);
/** The specified ball shapes, valid during create_object and until the next engine step. */
NMO_API int32_t nmo_engine_physics_balls(const nmo_engine_t *engine, nmo_object_id_t entity,
                                        const nmo_engine_physics_ball_t **out);
/** The physical objects, in the order they became physical. */
NMO_API int32_t nmo_engine_physics_object_count(const nmo_engine_t *engine);
NMO_API bool nmo_engine_physics_object_at(const nmo_engine_t *engine, int32_t index,
                                          nmo_engine_physics_object_t *out);
/** The constraints the physics blocks made, in order. */
NMO_API int32_t nmo_engine_physics_constraint_count(const nmo_engine_t *engine);
NMO_API bool nmo_engine_physics_constraint(const nmo_engine_t *engine, int32_t index,
                                           nmo_engine_physics_constraint_t *out);
/** The gravity Set Physics Globals set: (0, -9.81, 0) until then. */
NMO_API void nmo_engine_physics_gravity(const nmo_engine_t *engine, float out[3]);

/* Native adapter interface. The physics manager owns the provider registration
 * and its checkpoint hooks in one replacement transaction. Installed providers use
 * the public nmo_engine_replace_physics_provider_ex() entry point. */
#ifdef NMO_HAS_CHECKPOINTS
struct nmo_engine_checkpoint_provider;

NMO_API nmo_status_t nmo_engine_replace_physics_checkpoint_provider(
    nmo_engine_t *engine, const nmo_engine_physics_provider_t *provider,
    const nmo_engine_physics_world_lifecycle_t *lifecycle,
    const nmo_engine_physics_provider_extensions_t *extensions,
    const struct nmo_engine_checkpoint_provider *checkpoints);
#endif

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_PHYSICS_H */
