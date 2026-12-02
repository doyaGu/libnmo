/** @file nmo_engine_physics_blocks.h Physics world operations used by behavior callbacks. */

#ifndef NMO_ENGINE_PHYSICS_BLOCKS_H
#define NMO_ENGINE_PHYSICS_BLOCKS_H

#include "engine/sdk/nmo_engine_block.h"
#include "engine/nmo_engine_physics.h"

#define NMO_ENGINE_PHYSICS_BLOCKS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_PHYSICS_BLOCKS_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_engine_physics_block_callbacks {
    nmo_engine_block_callback_fn constraint;
    nmo_engine_block_callback_fn ball_joint;
    nmo_engine_block_callback_fn collision;
    nmo_engine_block_callback_fn contact;
    nmo_engine_block_callback_fn buoyancy;
} nmo_engine_physics_block_callbacks_t;

/** Install the physics manager. Callback identities are copied on first installation.
 * Keep the callback code loaded over the engine's lifetime and any checkpoints. */
NMO_API nmo_status_t nmo_engine_physics_add_manager(nmo_engine_t *engine,
    const nmo_engine_physics_block_callbacks_t *callbacks);

/** The body and binding operations below require the installed physics manager. */
NMO_API bool nmo_engine_physics_can_physicalize(nmo_engine_t *engine, nmo_object_id_t entity);
/** Record the body change and return whether a body is already installed. */
NMO_API bool nmo_engine_physics_profile_body_change(nmo_engine_block_t *block, nmo_object_id_t entity, bool creating);
NMO_API void nmo_engine_physics_remove_body(nmo_engine_t *engine, nmo_object_id_t entity);

typedef struct nmo_engine_physics_shape_inputs {
    int first_input;
    int center_local;
    int32_t convex, balls, concave;
} nmo_engine_physics_shape_inputs_t;

/** Read convex meshes, sphere pairs and concave meshes in port order, then install the body.
 * Returns the CK behavior result. The descriptor supplies the body properties and names. */
NMO_API int nmo_engine_physics_create_body(nmo_engine_block_t *block, nmo_engine_physics_object_t desc,
    const nmo_engine_physics_shape_inputs_t *shapes);

typedef struct nmo_engine_physics_push {
    nmo_vector_t position, direction;
    nmo_object_id_t referential, direction_ref;
    float magnitude;
} nmo_engine_physics_push_t;

/** Wake the body and resolve the referentials before applying the impulse. True completes the pulse. */
NMO_API bool nmo_engine_physics_apply_impulse(nmo_engine_block_t *block, nmo_object_id_t target,
    const nmo_engine_physics_push_t *input, bool two_points, bool constant);

typedef enum nmo_engine_physics_request {
    NMO_ENGINE_PHYSICS_REQUEST_WAKE_UP = -1,
    NMO_ENGINE_PHYSICS_REQUEST_COLL_DETECTION = -2,
    NMO_ENGINE_PHYSICS_REQUEST_CONTINUOUS_CONTACT = -3,
    NMO_ENGINE_PHYSICS_REQUEST_DELETE_SURFACES = -4,
    NMO_ENGINE_PHYSICS_REQUEST_BUOYANCY = -5,
} nmo_engine_physics_request_t;

/** Try a request now and retry before simulation if its bodies are still missing. */
NMO_API void nmo_engine_physics_request(nmo_engine_block_t *block, nmo_engine_physics_request_t request);
NMO_API void nmo_engine_physics_request_constraint(nmo_engine_block_t *block, nmo_engine_physics_constraint_kind_t kind);
NMO_API void nmo_engine_physics_cancel_request(nmo_engine_block_t *block);
NMO_API bool nmo_engine_physics_prepare_binding(nmo_engine_block_t *block);
NMO_API bool nmo_engine_physics_binding_active(nmo_engine_block_t *block);
/** Cancel outstanding work for a lifetime callback if cleanup can proceed now. */
NMO_API bool nmo_engine_physics_retire_binding(nmo_engine_block_t *block, uint32_t message);
NMO_API void nmo_engine_physics_stop_constraint(nmo_engine_block_t *block);
NMO_API void nmo_engine_physics_stop_listener(nmo_engine_block_t *block);
NMO_API void nmo_engine_physics_stop_contact(nmo_engine_block_t *block, bool pulse_off);
NMO_API void nmo_engine_physics_stop_buoyancy(nmo_engine_block_t *block);

NMO_API void nmo_engine_physics_reset(nmo_engine_t *engine);
NMO_API void nmo_engine_physics_set_globals(nmo_engine_t *engine, const nmo_vector_t *gravity, float factor);

NMO_API void nmo_engine_physics_profile_lookup(nmo_engine_block_t *block, nmo_object_id_t entity);
NMO_API void nmo_engine_physics_reset_profiler(nmo_engine_t *engine);
/** Publish lookup, body creation and body removal counts, then maximum and last lookup times. */
NMO_API void nmo_engine_physics_publish_profiler(nmo_engine_block_t *block);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_PHYSICS_BLOCKS_H */
