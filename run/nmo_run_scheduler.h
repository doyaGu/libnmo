#ifndef NMO_RUN_SCHEDULER_H
#define NMO_RUN_SCHEDULER_H

#include "nmo_run_pool.h"

#ifdef NMO_HAS_CHECKPOINT_PROBE
typedef struct run_pool_lane run_pool_lane_t;
typedef bool (*run_pool_launch_fn)(void *context, run_pool_lane_t *lane);

/* launch owns world creation and destruction on the same thread as lane_serve.
 * The control thread owns the logical tree, public handles and the JSON stream. */
bool run_pool_scheduler_serve(uint32_t count, uint32_t cache_limit, run_pool_launch_fn launch,
                              uint64_t (*shared_geometry_bytes)(void *context),
                              uint64_t (*shared_module_bytes)(void *context), void *context);
bool run_pool_lane_serve(run_pool_lane_t *lane, run_pool_worker_t *worker);
uint64_t run_pool_estimate_command_frames(char *const *commands, size_t count);
#endif
#endif
