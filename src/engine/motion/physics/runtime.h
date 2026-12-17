/** @file runtime.h Private state of the Engine physics manager. */

#ifndef ENG_MOTION_PHYSICS_RUNTIME_H
#define ENG_MOTION_PHYSICS_RUNTIME_H

#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_physics_blocks.h"

/* A physical object (Physicalize): its parameters and the provider's handle */
typedef struct eng_physics_object {
    nmo_engine_physics_object_t desc; /* its arrays and strings are the fields below */
    nmo_object_id_t *meshes;          /* the convex, then the concave */
    nmo_engine_physics_ball_t *balls;
    int32_t ball_count;
    char *surface;
    char *group;
    void *handle;
    eng_matrix_t fallback_pose;
    uint64_t fallback_pose_frame;
    bool has_fallback_pose;
    bool listening;
    bool retiring;
} eng_physics_object_t;

typedef struct eng_physics_constraint {
    nmo_engine_physics_constraint_t desc;
    void *handle;
    int32_t node;
    bool alive; /* not removed by Shutdown */
    bool release_pending;
} eng_physics_constraint_t;

/* PhysicsCollDetectionListener: a collision listener of a PhysicsCollDetection */
typedef struct eng_physics_listener {
    int32_t node;
    nmo_object_id_t entity;
    float min_speed, max_speed, sleep;
    int32_t collision_id;
    double last_time; /* of the last collision it reported */
    bool alive;       /* listening: not stopped, its object not unphysicalized */
} eng_physics_listener_t;

/* PhysicsContactData: the contacts of a PhysicsContinuousContact's object, by group */
typedef struct eng_contact_group {
    int32_t number; /* contacts going on */
    bool active;    /* "contact on" given, "contact off" not yet */
} eng_contact_group_t;

typedef struct eng_physics_contacts {
    int32_t node;
    nmo_object_id_t entity;
    float delay_start, delay_end;
    eng_blob_h groups;
    int32_t group_count;
    bool alive;
} eng_physics_contacts_t;

/* PhysicsContactRecord: a group's contact starting or ending, until its delay passes */
typedef struct eng_contact_record {
    int32_t contacts; /* index into the contacts */
    int32_t id;
    double time;
} eng_contact_record_t;

/* A call kept until its objects are physical: a constraint kind, or -1 for a wake-up */
typedef struct eng_physics_call {
    int kind;
    int32_t node;
    nmo_object_id_t behavior;
    nmo_object_id_t object1, object2; /* endpoints observed by the latest attempt */
    bool cancelled;
    eng_blob_h next;
} eng_physics_call_t;

typedef struct eng_physics_calls {
    eng_blob_h head, tail;
} eng_physics_calls_t;

/* Exists only inside a callback, when checkpoint capture is prohibited.
 * Never splice stack frames into either persistent retry queue. */
typedef struct eng_physics_active {
    eng_physics_call_t *call;
    struct eng_physics_active *previous;
} eng_physics_active_t;

typedef enum eng_physics_world_reset {
    ENG_PHYSICS_WORLD_RESET_NONE,
    ENG_PHYSICS_WORLD_RESET_REOPEN,
    ENG_PHYSICS_WORLD_RESET_CLOSE,
    ENG_PHYSICS_WORLD_RESET_RETIRE
} eng_physics_world_reset_t;

typedef struct nmo_engine_physics_provider_registration {
    bool installed;
    nmo_engine_physics_provider_t callbacks;
    nmo_engine_physics_provider_extensions_t extensions;
    nmo_engine_physics_world_lifecycle_t lifecycle;
    const nmo_engine_checkpoint_provider_t *checkpoints;
} nmo_engine_physics_provider_registration_t;

/* CKIpionManager */
typedef struct eng_physics {
    nmo_allocator_t *allocator;
    nmo_array_t /* eng_physics_object_t */ objects;
    nmo_array_t /* eng_physics_constraint_t */ constraints;
    eng_physics_calls_t calls, call_batch;
    eng_physics_active_t *active_call; /* stack-owned during immediate calls */
    unsigned inspecting_calls;
    unsigned provider_callbacks;
    eng_physics_world_reset_t reset_requested;
    bool resetting;
    bool simulating;
    bool releases_pending;
    bool releasing;
    bool changing_provider;
    bool world_open;
    bool legacy_reset_on_play;
    nmo_array_t /* char * */ surfaces; /* the polygon shapes made, by name */
    nmo_array_t /* eng_physics_listener_t */ listeners;
    nmo_array_t /* eng_physics_contacts_t */ contacts;
    nmo_array_t /* eng_contact_record_t */ records; /* PhysicsContactManager::m_Data */
    double time;                           /* the steps' total, for a provider without a clock */
    nmo_engine_physics_provider_registration_t provider;
    float gravity[3];
    float time_factor;   /* m_PhysicsTimeFactor: the step per ms of frame */
    float delta;         /* m_DeltaTime: the frame time, smoothed */
    float physics_delta; /* m_PhysicsDeltaTime: the last step */
    int32_t has_physics_calls;
    int32_t physicalize_calls;
    int32_t dephysicalize_calls;
    float has_physics_time;
    float dephysicalize_time;
    nmo_engine_physics_block_callbacks_t callbacks;
} eng_physics_t;

#endif /* ENG_MOTION_PHYSICS_RUNTIME_H */
