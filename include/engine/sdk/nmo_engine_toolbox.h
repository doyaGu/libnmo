/** @file nmo_engine_toolbox.h Install the runtime services used by the TT Toolbox. */

#ifndef NMO_ENGINE_TOOLBOX_H
#define NMO_ENGINE_TOOLBOX_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_TOOLBOX_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_TOOLBOX_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

NMO_API nmo_status_t nmo_engine_toolbox_register(nmo_engine_t *engine);
NMO_API bool nmo_engine_debug_mode(const nmo_engine_t *engine);
NMO_API void nmo_engine_set_debug_mode(nmo_engine_t *engine, bool enabled);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_TOOLBOX_H */
