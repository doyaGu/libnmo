#ifndef NMO_RUN_SCHEDULER_INTERNAL_H
#define NMO_RUN_SCHEDULER_INTERNAL_H

#include "nmo_run_scheduler.h"
#include "nmo_run_pool_local.h"
#include "../../src/platform/threads.h"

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
    yyjson_mut_doc *reply;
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

uint64_t run_pool_replay_cost(const logical_t *node, uint32_t lane);
run_pool_lane_t *run_pool_choose_lane(scheduler_t *p, yyjson_val *requested, logical_t *source,
                                      uint64_t *replay);
void run_pool_balance_resident(scheduler_t *p, job_t **jobs, size_t count, yyjson_mut_val *replies);
#endif
