#ifndef NMO_SIM_SCHEDULER_H
#define NMO_SIM_SCHEDULER_H

#include "sim_pool.h"
#include "platform/nmo_threads.h"
#ifdef NMO_COW_ENABLED
#include "engine/nmo_engine_checkpoint_provider.h"
#endif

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

typedef struct run_pool_lane run_pool_lane_t;
typedef bool (*run_pool_launch_fn)(void *context, run_pool_lane_t *lane);

enum { MAX_WORKERS = 32 };
enum { HANDLE_BUCKETS = 512, JOB_BUCKETS = 256 };
/* Lane choice prices a cached-ancestor replay in frames. A replayed edge also
 * pays for a full observation and a capture, worth about this many frames. */
enum {
    EDGE_COST = 32,
    EPHEMERAL_EDGE_COST = 1,
    REPLAY_AMORTIZE_START = 960,
    REPLAY_AMORTIZE_DIV = 8
};

typedef struct scheduler scheduler_t;
typedef struct logical logical_t;
typedef struct job job_t;

struct logical {
    run_logical_node_t view;
    logical_t *parent, *reclaim_next[MAX_WORKERS];
    size_t refs, pending_forget, command_bytes;
    uint64_t frame;   /* the world's frame at this node, once known */
    uint32_t origin;
    uint32_t handle_refs; /* public logical_handle_t count referencing this node */
    uint32_t present; /* lanes reporting a cached image (scheduling hint + reclaim filter) */
    uint32_t forget_mask; /* lanes that already have this node queued in lane->reclaim */
    uint32_t planned; /* lanes with a queued or running job using this source */
    bool published, root;
};

typedef struct handle {
    struct handle *next;
    logical_t *node;
    uint32_t id;
    bool marked;
} logical_handle_t;

typedef enum job_state { HELD, QUEUED, RUNNING, DONE } job_state_t;
typedef enum action { SETUP, ROOT, REBASE, UNROOT, ADVANCE, PROBE, RESTORE } action_t;

struct job {
    job_t *next, *queue_next;
    run_pool_lane_t *lane;
    logical_t *source, *child;
    char **commands;
    size_t count, command_bytes;
    const char *setup_command, *error;
    run_pool_observation_t *observation;
    void *reply; /* owned by the host, released through release_reply */
    uint64_t queued_at, estimate, frame;
    uint64_t command_cost; /* excludes materializing a nonresident parent */
    uint32_t id, serial, prepared;
    run_pool_observation_t prepared_digest;
    action_t action;
    job_state_t state;
    bool observe, omit_bodies, detached, keep, in_wait;
};

struct run_pool_lane {
    scheduler_t *pool;
    nmo_platform_thread_t thread;
    nmo_platform_cond_t wake;
    job_t *head, *tail, *active;
    logical_t *reclaim;
    run_pool_local_stats_t stats;
    uint64_t executed, queue_wait_ns, busy_ns, backlog;
    size_t load;
    uint32_t index;
    bool wake_init, started, ready, exited, retired, running, clean_exit;
};

struct scheduler {
    nmo_platform_mutex_t mutex;
    nmo_platform_cond_t coord_wake;
    run_pool_launch_fn launch;
    void *(*make_reply)(void);
    void (*release_reply)(void *reply);
#ifdef NMO_COW_ENABLED
    void (*release_transfer)(struct run_node_transfer *transfer);
#endif
    uint64_t (*shared_geometry_bytes)(void *context);
    uint64_t (*shared_module_bytes)(void *context);
    void *context;
    run_pool_lane_t lanes[MAX_WORKERS];
    uint32_t count, cache_limit, next_handle, next_serial, next_job, cursor;
    logical_handle_t *handle_buckets[HANDLE_BUCKETS];
    size_t handle_count;
    job_t *job_buckets[JOB_BUCKETS];
    size_t job_count;
    logical_t *roots[RUN_POOL_ROOT_LIMIT]; /* oldest first, each an ancestor of the next */
    size_t root_count, encoding; /* encoding: index of the root new captures are relative to */
    size_t logical_count, reclaim_count;
    uint64_t cancelled;
    bool stopping, broken;
};

/* The coordinator holds the mutex for tree, handle and job operations.
 * New nodes hold one private reference. Publication adds one per handle.
 * A child and every accepted job keep their ancestors alive independently. */
bool sim_retain(logical_t *node);
void sim_drop(scheduler_t *p, logical_t *node);
logical_t *sim_new_node(scheduler_t *p, logical_t *parent, uint32_t origin);
logical_handle_t **sim_find_handle(scheduler_t *p, uint64_t id);
logical_handle_t *sim_publish(scheduler_t *p, logical_t *node);
void sim_release_handle(scheduler_t *p, logical_handle_t **slot);
const char *sim_release_handles(scheduler_t *p, const uint64_t *ids, size_t count);

void sim_retire_roots(scheduler_t *p);
const char *sim_rebase(scheduler_t *p, logical_t *node, bool *rebased);

job_t *sim_new_job(action_t action, run_pool_lane_t *lane, bool observe);
job_t **sim_find_job(scheduler_t *p, uint64_t id);
void sim_insert_job(scheduler_t *p, job_t *job);
void sim_unlink_job(scheduler_t *p, job_t **slot);
void sim_free_job(scheduler_t *p, job_t *job);
void sim_discard_job(scheduler_t *p, job_t *job);
void sim_enqueue(job_t *job);
void sim_wait_done(scheduler_t *p, job_t *job);

uint64_t run_pool_replay_cost(const logical_t *node, uint32_t lane);
run_pool_lane_t *sim_choose_lane(scheduler_t *p, const uint64_t *requested, logical_t *source,
                                 uint64_t *replay);
void sim_balance_resident(scheduler_t *p, job_t **jobs, size_t count);

/* The host creates and destroys its local world on the lane thread. Execution
 * and reclaim run without the scheduler mutex. Stats are sampled under it. */
typedef struct sim_lane_ops {
    bool (*forget)(run_pool_local_t *local, uint32_t serial);
    void (*execute)(run_pool_local_t *local, job_t *job, void *context);
    bool (*retired)(const run_pool_local_t *local);
    void (*stats)(const run_pool_local_t *local, run_pool_local_stats_t *out);
} sim_lane_ops_t;

void sim_note_presence(void *context, const run_logical_node_t *node, bool present);
void sim_run_lane(run_pool_lane_t *lane, run_pool_local_t *local, const sim_lane_ops_t *ops,
                  void *context);
bool sim_start_lanes(scheduler_t *pool);
bool sim_stop_lanes(scheduler_t *pool);
void sim_destroy_lanes(scheduler_t *pool);
#endif
