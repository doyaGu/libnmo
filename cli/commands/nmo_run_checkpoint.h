#ifndef NMO_RUN_CHECKPOINT_H
#define NMO_RUN_CHECKPOINT_H
#include "../nmo_run_host.h"

typedef struct run_route {
    float *points;  /* x, z, y (-INFINITY: any height), frames to hold (-1: rush;
                       -1.25: precision;
                       -1 - N: push for N frames) */
    char **waits;   /* each point's object to wait for, or NULL */
    float *wait_at; /* where it is waited for: x, z, reach */
    long count;
    uint32_t first, last;
} run_route_t;

typedef struct run_steer {
    run_route_t route;
    long next;
    bool waiting; /* this frame reached a hold or an unsatisfied wait */
    long held;  /* frames spent at the next point since reaching it */
    long still; /* frames the object has not moved with keys held */
    bool placed;
    float x, y, z;              /* the object last frame */
    float err_ahead, err_right; /* precision-mode delta-sigma accumulators */
    uint32_t last_keys;         /* arrow key bitmask applied on the last steered frame */
    const char *objects;        /* "NAME,NAME" */
    nmo_object_id_t *ids;       /* each name's object once found, or 0 */
    size_t id_count;            /* capacity of the object lookup cache */
    float pace; /* its speeds on the road and through bends, times this; 0: as they are */
    float min_y; /* optional opt-in Y floor for early stop when has_min_y is true */
    bool has_min_y;
    uint32_t stall_limit;  /* optional opt-in stall frame cap (0: disabled) */
    uint32_t stall_frames; /* consecutive frames within stall radius of anchor */
    bool stall_placed;
    long stall_next; /* route waypoint index when the stall anchor was set */
    float stall_x, stall_y, stall_z;
} run_steer_t;

typedef struct run_unknown {
    nmo_guid_t prototype;
    nmo_object_id_t first_behavior;
    uint64_t count;
} run_unknown_t;

/* The game reuses the same master frames in subsequent sectors. Capture
 * each hit's world position at delivery, never at snapshot display time. */
enum { RUN_MAX_PICKUPS = 64 };
typedef struct run_pickup {
    float x, y, z;
    bool life;
    uint8_t pieces;
} run_pickup_t;

typedef struct run_gameplay {
    run_pickup_t pickups[RUN_MAX_PICKUPS];
    uint8_t pickup_count;
    bool pickup_overflow;
    uint64_t life_hit_step; /* post-step frame before the deferred Life_Up credit */
    uint64_t deaths;
    uint64_t death_messages; /* raw deliveries counted in the original frame oracle */
    uint64_t death_frame;
    uint64_t checkpoints;      /* frames a "Checkpoint reached" was sent in */
    uint64_t checkpoint_frame; /* the last of them */
    bool finished;
} run_gameplay_t;

typedef struct run_control {
#ifdef NMO_HAS_PHYSICS_IVP
    uint32_t report_ivp;    /* 0: off, 1: legacy float ivp, 2: uint64 bit patterns + diag */
#endif
    int remaining;          /* frames left of the command running */
    bool steering;          /* a steer command runs: its points hold the arrow keys */
    uint32_t pass;          /* it ends heading for this many last points, not stopped at the last */
    uint32_t bodies;        /* the answers list the movable physical bodies: 1 places, 2 axes too */
    uint32_t keys;          /* the arrow keys a step command holds */
    nmo_object_id_t ball;   /* the --steer-object shown, or 0 */
    float at[3], before[3]; /* where it is, and where it was a frame ago */
    float prev_vy;          /* vertical move the frame before */
    bool has_prev_vy;
    bool airborne;     /* true once free-fall acceleration begins, until landing */
    int ground_frames; /* consecutive non-accelerating frames while airborne */
    float grounded[3]; /* last ball position before entering free fall */
    bool has_grounded;
} run_control_t;

typedef struct run_progress {
    run_unknown_t *unknown;
    size_t unknown_count;
    size_t unknown_capacity;
    uint64_t executions;
    nmo_object_id_t last_unknown;    /* the block an "unknown block" event named last */
    nmo_object_id_t op_behavior;     /* the Op block whose operation ran last */
    nmo_object_id_t effect_behavior; /* the block an effect event named last */
    nmo_object_id_t effect_target;
    int32_t op_status;
    run_gameplay_t gameplay;
} run_progress_t;

char *run_control_line(size_t *size);
void run_free_route(run_route_t *route);
#ifdef NMO_HAS_CHECKPOINT_PROBE
#include "nmo_run_index.h"

typedef struct run_node_store {
    run_index_t by_serial;
    struct run_node *root, *latest, *current;
    bool at_saved_boundary; /* current also identifies the parent after unsaved input */
#ifdef NMO_COW_ENABLED
    nmo_engine_checkpoint_t *undo; /* last published boundary, no encoded lines */
    bool publishing; /* scheduler will consume the child immediately via freeze */
#endif
    bool external_history; /* The pool scheduler owns logical parent edges and their inputs. */
    char *commands;
    size_t command_bytes;
} run_node_store_t;

typedef struct run_node_world {
    nmo_engine_t *engine;
    nmo_run_files_t *files;
    run_control_t *control;
    run_steer_t *steer;
    run_progress_t *progress;
    float *camera;
    bool has_camera;
} run_node_world_t;

typedef struct run_node_metrics {
    nmo_engine_checkpoint_stats_t image;
    size_t host, workspace, input;
    uint64_t capture_ns;
    uint32_t root, parent;
    bool has_parent;
} run_node_metrics_t;

#ifdef NMO_COW_ENABLED
#include "engine/nmo_engine_checkpoint_provider.h"
typedef struct run_node_transfer run_node_transfer_t;
run_node_transfer_t *run_node_freeze(run_node_store_t *store, run_node_world_t *world,
                                     uint32_t serial, size_t *bytes,
                                     nmo_engine_transfer_status_t *status);
bool run_node_import(run_node_store_t *store, run_node_world_t *world, uint32_t serial,
                     const run_node_transfer_t *transfer);
void run_node_transfer_free(run_node_transfer_t *transfer);
#endif

bool run_node_capture(run_node_store_t *store, run_node_world_t *world, uint32_t serial,
                      run_node_metrics_t *metrics);
/* Capture a new full encoding root for later captures. Requires external history.
 * release first disposes the current root's own node, which leaves the store without
 * a root if the capture fails. Otherwise the earlier root stays restorable and droppable.
 * Images encoded against a disposed root keep its bytes alive until they are dropped. */
bool run_node_rebase(run_node_store_t *store, run_node_world_t *world, uint32_t serial,
                     bool release, run_node_metrics_t *metrics);
/* Once a file view has switched, an error removing the old layer retires the worker. */
typedef enum run_restore_result {
    RUN_RESTORE_REJECTED,
    RUN_RESTORE_COMPLETE,
    RUN_RESTORE_CLEANUP_FAILED
} run_restore_result_t;

run_restore_result_t run_node_restore(run_node_store_t *store, run_node_world_t *world,
                                      uint32_t serial);
bool run_node_drop(run_node_store_t *store, uint32_t serial);

/* One sector per store. Commands return metrics before the regular control reply. */
bool run_node_record_input(run_node_store_t *store, const char *line);
bool run_node_command(run_node_store_t *store, run_node_world_t *world, const char *command);
bool run_node_store_close(run_node_store_t *store);
#endif
#endif
