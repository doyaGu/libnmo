/** @file nmo_engine_time.h Time-manager settings configuration helper. */

#ifndef NMO_ENGINE_TIME_H
#define NMO_ENGINE_TIME_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_TIME_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_TIME_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Apply rate, scale and delta inputs in the time manager's update order. */
NMO_API void nmo_engine_block_apply_time_settings(nmo_engine_block_t *block);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_TIME_H */
