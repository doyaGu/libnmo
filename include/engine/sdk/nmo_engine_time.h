/** @file nmo_engine_time.h Time-manager settings configuration helper. */

#ifndef NMO_ENGINE_TIME_H
#define NMO_ENGINE_TIME_H

#include "engine/nmo_engine.h"

#define NMO_ENGINE_TIME_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_TIME_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_engine_time_settings_update {
    bool has_frame, has_frame_limit, has_time_scale, has_behavior, has_behavior_limit;
    bool has_min_delta, has_max_delta;
    int32_t frame, frame_limit, behavior, behavior_limit;
    float time_scale, min_delta, max_delta;
} nmo_engine_time_settings_update_t;

/** Apply rate, scale and delta settings in the time manager's update order. */
NMO_API void nmo_engine_apply_time_settings(nmo_engine_t *engine,
                                            const nmo_engine_time_settings_update_t *update);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_TIME_H */
