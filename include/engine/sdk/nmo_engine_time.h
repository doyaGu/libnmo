/** @file nmo_engine_time.h Shared clocks and elapsed-time formatting. */

#ifndef NMO_ENGINE_TIME_H
#define NMO_ENGINE_TIME_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_TIME_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_TIME_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_engine_timer nmo_engine_timer_t;
NMO_API nmo_engine_timer_t *nmo_engine_timer_active(nmo_engine_t *engine);
NMO_API void nmo_engine_timer_reset(nmo_engine_timer_t *timer);
NMO_API void nmo_engine_timer_set_running(nmo_engine_timer_t *timer, bool running);
/** Return the elapsed time plus delta. Store the sum when the clock is running. */
NMO_API float nmo_engine_timer_step(nmo_engine_timer_t *timer, float delta);
NMO_API float nmo_engine_timer_elapsed(const nmo_engine_timer_t *timer);
/** Consume a pending resume from the shared chronometer. */
NMO_API bool nmo_engine_chronometer_resume(nmo_engine_t *engine);
NMO_API void nmo_engine_chronometer_pause(nmo_engine_t *engine);
NMO_API void nmo_engine_format_elapsed_time(float milliseconds, char text[9]);

/** Apply rate, scale and delta inputs in the time manager's update order. */
NMO_API void nmo_engine_block_apply_time_settings(nmo_engine_block_t *block);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_TIME_H */
