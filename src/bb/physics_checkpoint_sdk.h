#ifndef NMO_BB_PHYSICS_CHECKPOINT_SDK_H
#define NMO_BB_PHYSICS_CHECKPOINT_SDK_H

#include "bb/nmo_bb_physics.h"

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
#endif
