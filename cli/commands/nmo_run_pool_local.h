#ifndef NMO_RUN_POOL_LOCAL_H
#define NMO_RUN_POOL_LOCAL_H

#include "nmo_run_pool.h"

#ifdef NMO_HAS_CHECKPOINT_PROBE
#include "../../src/sim_pool/sim_pool.h"
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L && !defined(__STDC_NO_ATOMICS__)
#include <stdatomic.h>
typedef atomic_bool run_pool_atomic_bool_t;
#define run_pool_atomic_load_bool(p) atomic_load_explicit((p), memory_order_relaxed)
#define run_pool_atomic_store_bool(p, v) atomic_store_explicit((p), (v), memory_order_relaxed)
#else
typedef volatile bool run_pool_atomic_bool_t;
#define run_pool_atomic_load_bool(p) (*(p))
#define run_pool_atomic_store_bool(p, v) (*(p) = (v))
#endif

/* Published proofs are immutable and owned by the scheduler. */
bool run_pool_observation_equal(const run_pool_observation_t *a, const run_pool_observation_t *b);
size_t run_pool_observation_bytes(const run_pool_observation_t *observation);

/* The scheduler retains this immutable node and its ancestors for the whole job.
 * A worker caches only its own checkpoint and the numeric identity of the node. */
typedef struct run_logical_node {
    const struct run_logical_node *parent;
    uint32_t serial;
    const char *const *commands;
    size_t count;
    const run_pool_observation_t *observation;
    /* Set monotonically by the scheduler once a non-root node has no public
     * handles and only one remaining reference (linear intermediate edge). */
    run_pool_atomic_bool_t ephemeral;
    /* Published without an image or packet because its commands ended in a death.
     * Continuing from it replays the recorded edge like any other missing image. */
    bool deferred;
#ifdef NMO_COW_ENABLED
    struct run_node_transfer *transfer;
    size_t transfer_bytes;
    nmo_engine_transfer_status_t transfer_status;
#endif
} run_logical_node_t;

typedef struct run_pool_local run_pool_local_t;
/* Complete a new child on its worker before the scheduler publishes it. */
bool run_pool_local_freeze(run_pool_local_t *local, run_logical_node_t *child, yyjson_mut_val *out);
#ifdef NMO_COW_ENABLED
void run_node_transfer_free(struct run_node_transfer *transfer);
#endif
/* Older roots stay restorable until the scheduler retires them. */
enum { RUN_POOL_ROOT_LIMIT = 8 };
/* Reports a verified child entering or leaving this worker's cache. Roots are not
 * reported. Calls run on the worker thread while it owns the world. */
typedef void (*run_pool_presence_fn)(void *context, const run_logical_node_t *node,
                                     bool present);
enum {
    RUN_REPLAY_DISABLED,
#ifdef NMO_COW_ENABLED
    RUN_REPLAY_ROOT = NMO_ENGINE_TRANSFER_PROVIDER + 1,
    RUN_REPLAY_IMPORT,
#endif
    RUN_REPLAY_DEFERRED,
    RUN_REPLAY_REASONS
};

typedef struct run_replay_stats {
    uint64_t requests, frames, ns;
} run_replay_stats_t;

typedef struct run_pool_local_stats {
    uint64_t elapsed_ns[SIM_PHASE_COUNT], freeze_ns, imports, ancestor_imports;
    run_replay_stats_t replay[RUN_REPLAY_REASONS];
    /* Hits distinguish an exact match (including the root) from a nonroot ancestor.
     * Edges count verified replays; frames include work discarded on mismatch. */
    uint64_t local_hits, ancestor_hits, replayed_edges, replayed_frames, evictions;
    uint64_t root_bytes, cache_bytes, cached_nodes;
} run_pool_local_stats_t;

/* All operations, including cleanup, execute on the worker that owns the world.
 * Capacity bounds cached children; the sector root remains available separately. */
run_pool_local_t *run_pool_local_create(run_pool_worker_t *worker, size_t capacity);
bool run_pool_local_destroy(run_pool_local_t *local);
bool run_pool_local_forget(run_pool_local_t *local, uint32_t serial);
bool run_pool_local_retired(const run_pool_local_t *local);
void run_pool_local_stats(const run_pool_local_t *local, run_pool_local_stats_t *out);
void run_pool_local_set_presence(run_pool_local_t *local, run_pool_presence_fn presence,
                                 void *context);

/* On success root and advance return a malloc-owned observation digest, also for
 * observe=false. Pass a valid observation output for every root or execute call.
 * The scheduler publishes fields only for a successful request. */
const char *run_pool_local_setup(run_pool_local_t *local, const char *command, bool observe,
                                 yyjson_mut_doc *doc, yyjson_mut_val *out);
const char *run_pool_local_root(run_pool_local_t *local, uint32_t serial, bool observe,
                                yyjson_mut_doc *doc, yyjson_mut_val *out,
                                run_pool_observation_t **observation);
/* Optional, synchronous neutral branch used only as a delta baseline. */
const char *run_pool_local_prepare(run_pool_local_t *local, uint32_t serial, const char *command,
                                   run_pool_observation_t *digest, yyjson_mut_doc *doc,
                                   yyjson_mut_val *out);
/* child is the unpublished node an advance creates (its parent is source), else NULL. */
const char *run_pool_local_execute(run_pool_local_t *local, const char *action,
                                   const run_logical_node_t *source,
                                   const run_logical_node_t *child,
                                   const char *const *commands, size_t count, bool observe,
                                   yyjson_mut_doc *doc, yyjson_mut_val *out,
                                   run_pool_observation_t **observation);
/* Extended execute allowing wire omission of "bodies" while preserving the full
 * canonical replay-proof observation for advance operations. */
const char *run_pool_local_execute_ex(run_pool_local_t *local, const char *action,
                                      const run_logical_node_t *source,
                                      const run_logical_node_t *child,
                                      const char *const *commands, size_t count, bool observe,
                                      bool omit_bodies, yyjson_mut_doc *doc, yyjson_mut_val *out,
                                      run_pool_observation_t **observation);
/* Materialize and verify a published node, then capture it as this worker's only
 * full root. Cached children are dropped with the old full root. keep_previous keeps
 * each earlier root restorable, re-encoded against the new one; otherwise the previous
 * root is released before the capture. A failure before the capture leaves the earlier
 * roots in use; a replay mismatch, failed rollback or lost root retires the worker.
 * A node that is already a root becomes the full root again, and the newer roots stay
 * restorable against it. Other nodes require the newest root to be the full one. */
const char *run_pool_local_rebase(run_pool_local_t *local, const run_logical_node_t *node,
                                  bool keep_previous, yyjson_mut_doc *doc,
                                  yyjson_mut_val *out);
/* Drop a root that no live node needs. The current full root cannot be dropped.
 * An unknown serial is not an error. */
bool run_pool_local_unroot(run_pool_local_t *local, uint32_t serial);
#endif
#endif
