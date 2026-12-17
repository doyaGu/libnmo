#ifndef NMO_IVP_CHECKPOINT_H
#define NMO_IVP_CHECKPOINT_H

#include "engine/nmo_physics_ivp.h"

#ifdef NMO_HAS_CHECKPOINTS
/* The frame owner quiesces the world before capture, validation and commit.
 * BB handles must be restored by the engine part of the same transaction. */
typedef struct nmo_ivp_image nmo_ivp_image_t;
nmo_ivp_image_t *nmo_ivp_capture(const nmo_physics_ivp_t *physics);
bool nmo_ivp_restore(nmo_physics_ivp_t *physics, const nmo_ivp_image_t *image);
void nmo_ivp_image_destroy(nmo_ivp_image_t *image);

#ifdef NMO_IVP_HANDLE_WORLD
#include <ivp/dynamics/ivp_world.h>
/* Only the retained dynamics can travel. The image and all CK proxy
 * bindings must remain on their owning thread. */
ivp_world_snapshot_t *nmo_ivp_image_share_dynamics(const nmo_ivp_image_t *image);
#endif

void nmo_ivp_region_adapter_destroy(nmo_physics_ivp_t *physics);
struct nmo_engine_checkpoint_provider;
extern const struct nmo_engine_checkpoint_provider nmo_ivp_checkpoint_ops;
#endif
#endif
