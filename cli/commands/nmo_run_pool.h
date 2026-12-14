#ifndef NMO_RUN_POOL_H
#define NMO_RUN_POOL_H

#include "nmo_run_checkpoint.h"

#ifdef NMO_HAS_CHECKPOINT_PROBE
#include "yyjson.h"
#include "nmo_run_digest.h"
#include <string.h>

/* The serial worker owns its live world and every published handle. Callbacks
 * execute on that worker, including camera preparation at command boundaries. */
typedef struct run_pool_worker {
    run_node_store_t *store;
    run_node_world_t world;
    void *context;
    int (*command)(void *context, run_node_world_t *world, const char *line);
    bool (*lookahead)(void *context, run_node_world_t *world, const char *args,
                      yyjson_mut_doc *doc, yyjson_mut_val *out);
    bool (*snapshot)(void *context, const run_node_world_t *world, yyjson_mut_doc *doc,
                     yyjson_mut_val *out);
    /* Full proof, including unrequested physics. Never constructs a JSON reply. */
    bool (*digest)(void *context, const run_node_world_t *world, run_pool_observation_t *out);
} run_pool_worker_t;

/* A refiner lookahead is a complete speculative action with its own compact reply. */
static inline bool run_pool_is_lookahead(bool probe, size_t count, const char *line) {
    return probe && count == 1 && line && !strncmp(line, "lookahead ", 10);
}

bool run_pool_serve(run_pool_worker_t *worker);
#endif
#endif
