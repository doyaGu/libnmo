#ifndef NMO_IVP_CHECKPOINT_H
#define NMO_IVP_CHECKPOINT_H

#include "engine/nmo_physics_ivp.h"

#ifdef NMO_HAS_CHECKPOINTS
#include "../bb/physics_checkpoint_sdk.h"

/* The frame owner quiesces the world before capture, validation and commit.
 * BB handles must be restored by the engine part of the same transaction. */
typedef struct nmo_ivp_image nmo_ivp_image_t;
nmo_ivp_image_t *nmo_ivp_capture(const nmo_physics_ivp_t *physics);
bool nmo_ivp_restore(nmo_physics_ivp_t *physics, const nmo_ivp_image_t *image);
void nmo_ivp_image_destroy(nmo_ivp_image_t *image);

void nmo_ivp_region_adapter_destroy(nmo_physics_ivp_t *physics);
extern const eng_checkpoint_provider_t nmo_ivp_checkpoint_ops;
#endif
#endif
