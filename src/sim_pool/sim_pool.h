#ifndef NMO_SIM_POOL_H
#define NMO_SIM_POOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct run_pool_observation {
    uint64_t lo, hi;
} run_pool_observation_t;

/* Internal synchronous lane API. The caller pins the immutable source, inputs
 * and optional child identity through completion. All callbacks, including
 * stop and rollback, run on the owning thread. NULL denotes success. */
typedef enum sim_action { SIM_RESTORE, SIM_PROBE, SIM_ADVANCE } sim_action_t;
typedef enum sim_phase {
    SIM_MATERIALIZE, SIM_EXECUTE, SIM_OBSERVE, SIM_CAPTURE, SIM_ROLLBACK, SIM_PHASE_COUNT
} sim_phase_t;

typedef struct sim_worker {
    uint64_t elapsed_ns[SIM_PHASE_COUNT];
    bool retired;
} sim_worker_t;

typedef struct sim_ops {
    bool (*clock_ns)(uint64_t *ns);
    /* A borrowed snapshot can require a different rollback path. */
    const char *(*materialize)(void *ctx, const void *source, uint32_t *borrowed);
    /* Set mutated before returning even on a partially executed input. */
    const char *(*apply)(void *ctx, const void *input, bool *mutated);
    const char *(*observe)(void *ctx, void *output);
    const char *(*capture)(void *ctx, const void *child);
    const char *(*rollback)(void *ctx, const void *source, uint32_t borrowed);
    const char *(*report)(void *ctx, sim_phase_t phase, uint64_t ns);
} sim_ops_t;

typedef struct sim_request {
    sim_action_t action;
    const void *source, *child;
    const void *inputs;
    size_t count, stride;
    void *output;
    /* A stop after an input is a successful prefix, observed before rollback. */
    bool (*stop)(void *ctx, size_t completed);
} sim_request_t;

const char *sim_pool_execute(sim_worker_t *worker, const sim_ops_t *ops, void *ctx,
                             const sim_request_t *request);
/* Process independent probes in order. On failure only the completed prefix
 * has valid output. No partial advance can be published through this API. */
const char *sim_pool_probe_batch(sim_worker_t *worker, const sim_ops_t *ops, void *ctx,
                                 const sim_request_t *requests, size_t count, size_t *completed);
#endif
