#include "nmo_run_scheduler.h"
#ifdef NMO_HAS_CHECKPOINT_PROBE
#include "../../src/platform/threads.h"
#include "nmo_run_pool_local.h"
#include "../../src/platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MAX_WORKERS = 8 };

typedef struct scheduler scheduler_t;
typedef struct logical logical_t;
typedef struct job job_t;

struct logical {
    run_logical_node_t view;
    logical_t *parent, *reclaim_next[MAX_WORKERS];
    size_t refs, pending_forget, command_bytes;
    uint32_t origin;
    bool published;
};

typedef struct handle {
    struct handle *next;
    logical_t *node;
    uint32_t id;
} logical_handle_t;

typedef enum job_state { HELD, QUEUED, RUNNING, DONE } job_state_t;
typedef enum action { SETUP, ROOT, ADVANCE, PROBE, RESTORE } action_t;

struct job {
    job_t *next, *queue_next;
    run_pool_lane_t *lane;
    logical_t *source, *child;
    char **commands;
    size_t count, command_bytes;
    const char *setup_command, *error;
    run_pool_observation_t *observation;
    yyjson_mut_doc *reply;
    uint64_t queued_at;
    uint32_t id, serial;
    action_t action;
    job_state_t state;
    bool observe, detached;
};

struct run_pool_lane {
    scheduler_t *pool;
    nmo_platform_thread_t thread;
    job_t *head, *tail;
    logical_t *reclaim;
    run_pool_local_stats_t stats;
    uint64_t executed, queue_wait_ns;
    size_t load;
    uint32_t index;
    bool started, ready, exited, retired, running, clean_exit;
};

struct scheduler {
    nmo_platform_mutex_t mutex;
    nmo_platform_cond_t changed;
    run_pool_launch_fn launch;
    uint64_t (*shared_geometry_bytes)(void *context);
    void *context;
    run_pool_lane_t lanes[MAX_WORKERS];
    uint32_t count, cache_limit, next_handle, next_serial, next_job, cursor;
    logical_handle_t *handles;
    job_t *jobs;
    logical_t *root;
    size_t logical_count, reclaim_count;
    uint64_t cancelled;
    bool stopping, broken;
};

static const char *string_field(yyjson_val *value) {
    const char *s = yyjson_get_str(value);
    return s && strlen(s) == yyjson_get_len(value) ? s : NULL;
}

static yyjson_mut_doc *result_doc(void) {
    yyjson_mut_doc *doc = yyjson_mut_doc_new(NULL);
    yyjson_mut_val *out = yyjson_mut_obj(doc);
    if (!out) {
        yyjson_mut_doc_free(doc);
        return NULL;
    }
    yyjson_mut_doc_set_root(doc, out);
    return doc;
}

static void take_doc(yyjson_mut_doc **dest, job_t *job) {
    yyjson_mut_doc_free(*dest);
    *dest = job->reply;
    job->reply = NULL;
}

/* Command pointers and NUL-terminated strings share one allocation. */
static const char *copy_commands(yyjson_val *array, job_t *job) {
    size_t n = yyjson_arr_size(array);
    if (!yyjson_is_arr(array) || !n)
        return "missing_commands";
    if (n > SIZE_MAX / sizeof(char *))
        return "allocation_failed";
    size_t bytes = n * sizeof(char *), i, count;
    yyjson_val *v;
    yyjson_arr_foreach(array, i, count, v) {
        const char *s = string_field(v);
        if (!s || (strncmp(s, "step ", 5) && strncmp(s, "steer ", 6) &&
                   !run_pool_is_lookahead(job->action == PROBE, n, s)))
            return "command_failed";
        size_t len = yyjson_get_len(v);
        if (len >= SIZE_MAX - bytes)
            return "allocation_failed";
        bytes += len + 1;
    }
    job->commands = malloc(bytes);
    if (!job->commands)
        return "allocation_failed";
    char *p = (char *)(job->commands + n);
    yyjson_arr_foreach(array, i, count, v) {
        size_t len = yyjson_get_len(v) + 1;
        memcpy(p, yyjson_get_str(v), len);
        job->commands[i] = p;
        p += len;
    }
    job->count = n;
    job->command_bytes = bytes;
    return NULL;
}

static bool retain(logical_t *node) {
    if (node && node->refs == SIZE_MAX)
        return false;
    if (node)
        ++node->refs;
    return true;
}

/* Each lane forgets its own local snapshot. The dead node supplies the queue
 * links so final release and shutdown never need to allocate memory. */
static void drop(scheduler_t *p, logical_t *node) {
    while (node && --node->refs == 0) {
        logical_t *parent = node->parent;
        if (node->published)
            --p->logical_count;
        free((void *)node->view.commands);
        free((void *)node->view.observation);
        if (!p->stopping) {
            for (uint32_t i = 0; i < p->count; ++i) {
                run_pool_lane_t *lane = &p->lanes[i];
                if (lane->exited || !lane->ready)
                    continue;
                node->reclaim_next[i] = lane->reclaim;
                lane->reclaim = node;
                ++node->pending_forget;
            }
        }
        if (node->pending_forget) {
            ++p->reclaim_count;
            nmo_platform_cond_broadcast(&p->changed);
        } else {
            free(node);
        }
        node = parent;
    }
}

static logical_t *new_node(scheduler_t *p, logical_t *parent, uint32_t origin) {
    if (p->next_serial == UINT32_MAX)
        return NULL;
    logical_t *node = calloc(1, sizeof(*node));
    if (!node || !retain(parent)) {
        free(node);
        return NULL;
    }
    node->refs = 1;
    node->origin = origin;
    node->parent = parent;
    node->view.parent = parent ? &parent->view : NULL;
    node->view.serial = ++p->next_serial;
    return node;
}

static logical_handle_t **find_handle(scheduler_t *p, uint64_t id) {
    logical_handle_t **slot = &p->handles;
    while (*slot && (*slot)->id != id)
        slot = &(*slot)->next;
    return slot;
}

static bool publish(scheduler_t *p, logical_t *node, yyjson_mut_doc *doc) {
    if (p->next_handle == UINT32_MAX)
        return false;
    logical_handle_t *h = malloc(sizeof(*h));
    if (!h)
        return false;
    yyjson_mut_val *out = yyjson_mut_doc_get_root(doc);
    if (!yyjson_mut_obj_add_uint(doc, out, "node", p->next_handle + 1) || !retain(node)) {
        free(h);
        return false;
    }
    if (!node->published) {
        yyjson_mut_val *size = yyjson_mut_obj_get(out, "bytes");
        uint64_t bytes = yyjson_mut_get_uint(size);
        bytes += nmo_platform_heap_bytes(h, sizeof(*h));
        bytes += nmo_platform_heap_bytes(node, sizeof(*node));
        if (node->view.commands)
            bytes += nmo_platform_heap_bytes(node->view.commands, node->command_bytes);
        bytes += run_pool_observation_bytes(node->view.observation);
        yyjson_mut_set_uint(size, bytes);
        node->published = true;
        ++p->logical_count;
    }
    *h = (logical_handle_t){p->handles, node, ++p->next_handle};
    p->handles = h;
    return true;
}

static void free_job(scheduler_t *p, job_t *job) {
    if (!job)
        return;
    drop(p, job->source);
    drop(p, job->child);
    free(job->commands);
    free(job->observation);
    yyjson_mut_doc_free(job->reply);
    free(job);
}

static void enqueue(job_t *job) {
    run_pool_lane_t *lane = job->lane;
    job->state = QUEUED;
    (void)nmo_platform_monotonic_ns(&job->queued_at);
    if (lane->tail)
        lane->tail->queue_next = job;
    else
        lane->head = job;
    lane->tail = job;
    nmo_platform_cond_broadcast(&lane->pool->changed);
}

static void unqueue(job_t *job) {
    run_pool_lane_t *lane = job->lane;
    job_t *prev = NULL;
    for (job_t *j = lane->head; j != job; j = j->queue_next)
        prev = j;
    if (prev)
        prev->queue_next = job->queue_next;
    else
        lane->head = job->queue_next;
    if (lane->tail == job)
        lane->tail = prev;
    job->queue_next = NULL;
}

static void execute(run_pool_local_t *local, job_t *job) {
    yyjson_mut_doc *doc = job->reply;
    yyjson_mut_val *out = yyjson_mut_doc_get_root(doc);
    if (run_pool_local_retired(local)) {
        job->error = "worker_retired";
    } else if (job->action == SETUP) {
        job->error = run_pool_local_setup(local, job->setup_command, job->observe, doc, out);
    } else if (job->action == ROOT) {
        job->error = run_pool_local_root(local, job->serial, job->observe, doc, out,
                                         &job->observation);
    } else {
        const char *op = job->action == ADVANCE ? "advance" :
                         job->action == PROBE ? "probe" : "restore";
        job->error = run_pool_local_execute(local, op, &job->source->view, job->serial,
                                            (const char *const *)job->commands, job->count,
                                            job->observe, doc, out, &job->observation);
    }
}

bool run_pool_lane_serve(run_pool_lane_t *lane, run_pool_worker_t *worker) {
    scheduler_t *p = lane->pool;
    run_pool_local_t *local = run_pool_local_create(worker, p->cache_limit);
    if (!local)
        return false;
    nmo_platform_mutex_lock(&p->mutex);
    lane->ready = true;
    nmo_platform_cond_broadcast(&p->changed);
    for (;;) {
        if (lane->reclaim) {
            logical_t *dead = lane->reclaim;
            lane->reclaim = dead->reclaim_next[lane->index];
            nmo_platform_mutex_unlock(&p->mutex);
            bool ok = run_pool_local_forget(local, dead->view.serial);
            nmo_platform_mutex_lock(&p->mutex);
            if (!ok)
                lane->retired = true;
            run_pool_local_stats(local, &lane->stats);
            if (--dead->pending_forget == 0) {
                --p->reclaim_count;
                free(dead);
            }
            nmo_platform_cond_broadcast(&p->changed);
            continue;
        }
        job_t *job = lane->head;
        if (!job) {
            if (p->stopping)
                break;
            nmo_platform_cond_wait(&p->changed, &p->mutex);
            continue;
        }
        unqueue(job);
        job->state = RUNNING;
        lane->running = true;
        uint64_t now;
        if (job->queued_at && nmo_platform_monotonic_ns(&now) && now >= job->queued_at)
            lane->queue_wait_ns += now - job->queued_at;
        bool retired = lane->retired;
        nmo_platform_mutex_unlock(&p->mutex);
        if (retired)
            job->error = "worker_retired";
        else
            execute(local, job);
        nmo_platform_mutex_lock(&p->mutex);
        lane->retired |= run_pool_local_retired(local);
        run_pool_local_stats(local, &lane->stats);
        ++lane->executed;
        --lane->load;
        lane->running = false;
        job->state = DONE;
        if (job->detached)
            free_job(p, job);
        nmo_platform_cond_broadcast(&p->changed);
    }
    nmo_platform_mutex_unlock(&p->mutex);
    return run_pool_local_destroy(local);
}

static void launch_lane(void *context) {
    run_pool_lane_t *lane = context;
    scheduler_t *p = lane->pool;
    bool ok = p->launch(p->context, lane);
    nmo_platform_mutex_lock(&p->mutex);
    lane->clean_exit = ok;
    lane->exited = true;
    nmo_platform_cond_broadcast(&p->changed);
    nmo_platform_mutex_unlock(&p->mutex);
}

static void wait_done(scheduler_t *p, job_t *job) {
    while (job->state != DONE)
        nmo_platform_cond_wait(&p->changed, &p->mutex);
}

static job_t *new_job(action_t action, run_pool_lane_t *lane, bool observe) {
    job_t *job = calloc(1, sizeof(*job));
    if (!job)
        return NULL;
    job->reply = result_doc();
    if (!job->reply) {
        free(job);
        return NULL;
    }
    job->action = action;
    job->lane = lane;
    job->observe = observe;
    job->state = HELD;
    return job;
}

static const char *broadcast(scheduler_t *p, bool root, const char *command, bool observe,
                             yyjson_mut_doc **out) {
    if (p->root)
        return root ? "invalid_root" : "invalid_setup";
    job_t *jobs[MAX_WORKERS] = {0};
    logical_t *node = root ? new_node(p, NULL, 0) : NULL;
    const char *error = NULL;
    if (root && !node)
        return "allocation_failed";
    for (uint32_t i = 0; i < p->count; ++i) {
        job_t *j = jobs[i] = new_job(root ? ROOT : SETUP, &p->lanes[i], observe && !i);
        if (!j) {
            error = "allocation_failed";
            break;
        }
        j->setup_command = command;
        j->serial = node ? node->view.serial : 0;
    }
    if (!error) {
        for (uint32_t i = 0; i < p->count; ++i) {
            ++jobs[i]->lane->load;
            enqueue(jobs[i]);
        }
        for (uint32_t i = 0; i < p->count; ++i) {
            wait_done(p, jobs[i]);
            if (!error)
                error = jobs[i]->error;
            if (!error && root &&
                !run_pool_observation_equal(jobs[0]->observation, jobs[i]->observation))
                error = "root_mismatch";
        }
        if (!error) {
            take_doc(out, jobs[0]);
            if (root) {
                node->view.observation = jobs[0]->observation;
                jobs[0]->observation = NULL;
                if (publish(p, node, *out)) {
                    p->root = node;
                    node = NULL;
                } else {
                    error = "allocation_failed";
                }
            }
        }
        if (error && root)
            p->broken = true;
        if (error && !root) {
            for (uint32_t i = 0; i < p->count; ++i) {
                if (!jobs[i]->error || strcmp(jobs[i]->error, error) || p->lanes[i].retired)
                    p->broken = true;
            }
        }
    }
    for (uint32_t i = 0; i < p->count; ++i)
        free_job(p, jobs[i]);
    drop(p, node);
    return error;
}

static run_pool_lane_t *choose_lane(scheduler_t *p, yyjson_val *requested, logical_t *source) {
    if (requested) {
        if (!yyjson_is_uint(requested) || yyjson_get_uint(requested) >= p->count)
            return NULL;
        return &p->lanes[yyjson_get_uint(requested)];
    }
    run_pool_lane_t *best = NULL;
    for (uint32_t n = 0; n < p->count; ++n) {
        run_pool_lane_t *lane = &p->lanes[(p->cursor + n) % p->count];
        if (!lane->retired && (!best || lane->load < best->load ||
                              (lane->load == best->load && source->origin == lane->index)))
            best = lane;
    }
    if (best)
        p->cursor = (best->index + 1) % p->count;
    return best;
}

static const char *finish(scheduler_t *p, job_t *job, yyjson_mut_doc **out) {
    const char *error = job->error;
    if (error)
        return error;
    take_doc(out, job);
    yyjson_mut_val *result = yyjson_mut_doc_get_root(*out);
    if (!yyjson_mut_obj_add_uint(*out, result, "worker", job->lane->index))
        return "allocation_failed";
    if (job->action == ADVANCE) {
        logical_t *node = job->child;
        if (!job->observation)
            return "snapshot_failed";
        node->view.observation = job->observation;
        job->observation = NULL;
        node->view.commands = (const char *const *)job->commands;
        node->view.count = job->count;
        node->command_bytes = job->command_bytes;
        job->commands = NULL;
        if (!publish(p, node, *out))
            return "allocation_failed";
    }
    return NULL;
}

static const char *schedule(scheduler_t *p, yyjson_val *req, logical_t *source, action_t action,
                            bool async, bool observe, yyjson_mut_doc **out) {
    yyjson_val *worker = yyjson_obj_get(req, "worker");
    yyjson_val *held = yyjson_obj_get(req, "held");
    run_pool_lane_t *lane = choose_lane(p, worker, source);
    if (worker && !lane)
        return "invalid_worker";
    if (!lane || lane->retired)
        return "worker_retired";
    if (held && (!async || !yyjson_is_bool(held)))
        return "invalid_request";
    if (async && p->next_job == UINT32_MAX)
        return "job_limit";
    job_t *job = new_job(action, lane, observe);
    if (!job)
        return "allocation_failed";
    const char *error = NULL;
    if (!retain(source)) {
        error = "allocation_failed";
    } else {
        job->source = source;
        if (action != RESTORE)
            error = copy_commands(yyjson_obj_get(req, "commands"), job);
        if (!error && action == ADVANCE) {
            job->child = new_node(p, source, lane->index);
            if (!job->child)
                error = "allocation_failed";
            else
                job->serial = job->child->view.serial;
        }
    }
    if (!error && async) {
        yyjson_mut_val *result = yyjson_mut_doc_get_root(*out);
        if (!yyjson_mut_obj_add_uint(*out, result, "job", p->next_job + 1) ||
            !yyjson_mut_obj_add_uint(*out, result, "worker", lane->index))
            error = "allocation_failed";
    }
    if (error) {
        free_job(p, job);
        return error;
    }
    ++lane->load;
    if (async) {
        job->id = ++p->next_job;
        job->next = p->jobs;
        p->jobs = job;
    }
    if (!yyjson_get_bool(held))
        enqueue(job);
    if (!async) {
        wait_done(p, job);
        error = finish(p, job, out);
        free_job(p, job);
    }
    return error;
}

static void discard_job(scheduler_t *p, job_t *job) {
    if (job->state == RUNNING) {
        job->detached = true;
        return;
    }
    if (job->state == QUEUED)
        unqueue(job);
    if (job->state != DONE)
        --job->lane->load;
    free_job(p, job);
}

static const char *manage_job(scheduler_t *p, const char *op, yyjson_val *id,
                              yyjson_mut_doc **out) {
    if (!yyjson_is_uint(id))
        return "missing_job";
    job_t **slot = &p->jobs;
    while (*slot && (*slot)->id != yyjson_get_uint(id))
        slot = &(*slot)->next;
    job_t *job = *slot;
    if (!job)
        return "stale_job";
    if (!strcmp(op, "start")) {
        if (job->state != HELD)
            return "job_not_held";
        enqueue(job);
        return NULL;
    }
    if (!strcmp(op, "cancel")) {
        *slot = job->next;
        ++p->cancelled;
        discard_job(p, job);
        return NULL;
    }
    if (job->state == HELD)
        return "job_held";
    wait_done(p, job);
    *slot = job->next;
    const char *error = finish(p, job, out);
    free_job(p, job);
    return error;
}

static bool cache_stats(yyjson_mut_doc *doc, yyjson_mut_val *out,
                        const run_pool_local_stats_t *s) {
    return yyjson_mut_obj_add_uint(doc, out, "local_hits", s->local_hits) &&
           yyjson_mut_obj_add_uint(doc, out, "ancestor_hits", s->ancestor_hits) &&
           yyjson_mut_obj_add_uint(doc, out, "replayed_edges", s->replayed_edges) &&
           yyjson_mut_obj_add_uint(doc, out, "replayed_frames", s->replayed_frames) &&
           yyjson_mut_obj_add_uint(doc, out, "evictions", s->evictions) &&
           yyjson_mut_obj_add_uint(doc, out, "root_bytes", s->root_bytes) &&
           yyjson_mut_obj_add_uint(doc, out, "cache_bytes", s->cache_bytes) &&
           yyjson_mut_obj_add_uint(doc, out, "cached_nodes", s->cached_nodes);
}

static bool stats(scheduler_t *p, yyjson_mut_doc *doc) {
    yyjson_mut_val *out = yyjson_mut_doc_get_root(doc);
    yyjson_mut_val *workers = yyjson_mut_obj_add_arr(doc, out, "workers");
    size_t handles = 0, jobs = 0, held = 0, queued = 0, running = 0, completed = 0;
    uint64_t queue_wait_ns = 0;
    run_pool_local_stats_t totals = {0};
    if (!workers)
        return false;
    for (logical_handle_t *h = p->handles; h; h = h->next)
        ++handles;
    for (job_t *j = p->jobs; j; j = j->next) {
        ++jobs;
        held += j->state == HELD;
        queued += j->state == QUEUED;
        completed += j->state == DONE;
    }
    for (uint32_t i = 0; i < p->count; ++i) {
        run_pool_lane_t *lane = &p->lanes[i];
        const run_pool_local_stats_t *s = &lane->stats;
        running += lane->running;
        queue_wait_ns += lane->queue_wait_ns;
        totals.local_hits += s->local_hits;
        totals.ancestor_hits += s->ancestor_hits;
        totals.replayed_edges += s->replayed_edges;
        totals.replayed_frames += s->replayed_frames;
        totals.evictions += s->evictions;
        totals.root_bytes += s->root_bytes;
        totals.cache_bytes += s->cache_bytes;
        totals.cached_nodes += s->cached_nodes;
        yyjson_mut_val *item = yyjson_mut_arr_add_obj(doc, workers);
        if (!item || !yyjson_mut_obj_add_uint(doc, item, "worker", i) ||
            !yyjson_mut_obj_add_bool(doc, item, "retired", lane->retired) ||
            !yyjson_mut_obj_add_uint(doc, item, "jobs_executed", lane->executed) ||
            !yyjson_mut_obj_add_uint(doc, item, "queue_wait_ns", lane->queue_wait_ns) ||
            !cache_stats(doc, item, s))
            return false;
    }
    uint64_t geometry = p->shared_geometry_bytes ? p->shared_geometry_bytes(p->context) : 0;
    return yyjson_mut_obj_add_uint(doc, out, "shared_geometry_bytes", geometry) &&
           yyjson_mut_obj_add_uint(doc, out, "handles", handles) &&
           yyjson_mut_obj_add_uint(doc, out, "logical_nodes", p->logical_count) &&
           yyjson_mut_obj_add_uint(doc, out, "pending_reclaims", p->reclaim_count) &&
           yyjson_mut_obj_add_uint(doc, out, "jobs", jobs) &&
           yyjson_mut_obj_add_uint(doc, out, "held", held) &&
           yyjson_mut_obj_add_uint(doc, out, "queued", queued) &&
           yyjson_mut_obj_add_uint(doc, out, "running", running) &&
           yyjson_mut_obj_add_uint(doc, out, "completed", completed) &&
           yyjson_mut_obj_add_uint(doc, out, "cancelled", p->cancelled) &&
           yyjson_mut_obj_add_uint(doc, out, "queue_wait_ns", queue_wait_ns) &&
           cache_stats(doc, out, &totals);
}

static const char *dispatch(scheduler_t *p, yyjson_val *req, yyjson_mut_doc **reply, bool *close) {
    const char *op = string_field(yyjson_obj_get(req, "op"));
    yyjson_val *observe = yyjson_obj_get(req, "observe"), *node = yyjson_obj_get(req, "node");
    bool want_state = !observe || yyjson_get_bool(observe);
    if (!op || (observe && !yyjson_is_bool(observe)))
        return "invalid_request";
    bool setup = !strcmp(op, "setup"), root = !strcmp(op, "root");
    bool advance = !strcmp(op, "advance"), probe = !strcmp(op, "probe");
    bool submit = !strcmp(op, "submit"), restore = !strcmp(op, "restore");
    bool clone = !strcmp(op, "clone") || !strcmp(op, "fork");
    bool release = !strcmp(op, "release"), status = !strcmp(op, "stats");
    bool manage = !strcmp(op, "wait") || !strcmp(op, "cancel") || !strcmp(op, "start");
    bool stop = !strcmp(op, "close");
    if (!setup && !root && !advance && !probe && !submit && !restore && !clone && !release &&
        !status && !manage && !stop)
        return "unknown_operation";
    if ((node && (setup || root || status || manage || stop)) ||
        (yyjson_obj_get(req, "worker") && !advance && !probe && !restore && !submit) ||
        (yyjson_obj_get(req, "commands") && !advance && !probe && !submit) ||
        (yyjson_obj_get(req, "command") && !setup) || (yyjson_obj_get(req, "job") && !manage) ||
        ((yyjson_obj_get(req, "held") || yyjson_obj_get(req, "action")) && !submit))
        return "invalid_request";
    if (stop) {
        *close = true;
        return NULL;
    }
    if (status)
        return stats(p, *reply) ? NULL : "allocation_failed";
    if (p->broken)
        return "pool_unavailable";
    if (manage)
        return manage_job(p, op, yyjson_obj_get(req, "job"), reply);
    if (setup || root) {
        yyjson_val *value = yyjson_obj_get(req, "command");
        const char *command = string_field(value);
        if (value && !command)
            return "invalid_command";
        return broadcast(p, root, command, want_state, reply);
    }
    if (!yyjson_is_uint(node))
        return "missing_node";
    logical_handle_t **slot = find_handle(p, yyjson_get_uint(node));
    logical_handle_t *h = *slot;
    if (!h)
        return "stale_node";
    if (clone)
        return publish(p, h->node, *reply) ? NULL : "clone_failed";
    if (release) {
        *slot = h->next;
        drop(p, h->node);
        free(h);
        return NULL;
    }
    if (submit) {
        const char *action = string_field(yyjson_obj_get(req, "action"));
        if (!action || (strcmp(action, "advance") && strcmp(action, "probe")))
            return "invalid_action";
        advance = !strcmp(action, "advance");
    }
    return schedule(p, req, h->node, advance ? ADVANCE : restore ? RESTORE : PROBE,
                    submit, want_state, reply);
}

/* Close cancels never-started held work. Already runnable jobs drain in FIFO
 * order before their worlds, local snapshots and temporary files are destroyed. */
static bool stop_lanes(scheduler_t *p) {
    nmo_platform_mutex_lock(&p->mutex);
    p->stopping = true;
    while (p->jobs) {
        job_t *job = p->jobs;
        p->jobs = job->next;
        if (job->state == QUEUED || job->state == RUNNING)
            job->detached = true;
        else
            discard_job(p, job);
    }
    while (p->handles) {
        logical_handle_t *h = p->handles;
        p->handles = h->next;
        drop(p, h->node);
        free(h);
    }
    drop(p, p->root);
    p->root = NULL;
    nmo_platform_cond_broadcast(&p->changed);
    nmo_platform_mutex_unlock(&p->mutex);
    bool ok = true;
    for (uint32_t i = 0; i < p->count; ++i) {
        if (p->lanes[i].started) {
            nmo_platform_thread_join(&p->lanes[i].thread);
            ok &= p->lanes[i].clean_exit;
        }
    }
    return ok && p->logical_count == 0 && p->reclaim_count == 0;
}

static bool send_reply(yyjson_mut_doc *doc, yyjson_val *id, const char *error) {
    yyjson_mut_val *out = yyjson_mut_doc_get_root(doc);
    if (error)
        yyjson_mut_obj_clear(out);
    if (!(yyjson_is_uint(id) ? yyjson_mut_obj_add_uint(doc, out, "id", yyjson_get_uint(id)) :
                              yyjson_mut_obj_add_null(doc, out, "id")) ||
        !yyjson_mut_obj_add_bool(doc, out, "ok", !error) ||
        (error && !yyjson_mut_obj_add_str(doc, out, "error", error)))
        return false;
    char *json = yyjson_mut_write(doc, 0, NULL);
    bool ok = json && puts(json) >= 0 && fflush(stdout) == 0;
    free(json);
    return ok;
}

bool run_pool_scheduler_serve(uint32_t count, uint32_t cache_limit, run_pool_launch_fn launch,
                              uint64_t (*shared_geometry_bytes)(void *context), void *context) {
    if (!count || count > MAX_WORKERS || !cache_limit || !launch)
        return false;
    scheduler_t pool = {.count = count, .cache_limit = cache_limit, .launch = launch,
                        .shared_geometry_bytes = shared_geometry_bytes, .context = context};
    if (!nmo_platform_mutex_init(&pool.mutex))
        return false;
    if (!nmo_platform_cond_init(&pool.changed)) {
        nmo_platform_mutex_destroy(&pool.mutex);
        return false;
    }
    bool ok = true, closed = false;
    for (uint32_t i = 0; i < count; ++i) {
        run_pool_lane_t *lane = &pool.lanes[i];
        lane->pool = &pool;
        lane->index = i;
        lane->started = nmo_platform_thread_start(&lane->thread, launch_lane, lane);
        if (!lane->started) {
            ok = false;
            break;
        }
    }
    nmo_platform_mutex_lock(&pool.mutex);
    for (uint32_t i = 0; ok && i < count; ++i) {
        while (!pool.lanes[i].ready && !pool.lanes[i].exited)
            nmo_platform_cond_wait(&pool.changed, &pool.mutex);
        ok = pool.lanes[i].ready;
    }
    nmo_platform_mutex_unlock(&pool.mutex);
    while (ok && !closed) {
        size_t size;
        char *line = run_control_line(&size);
        if (!line) {
            ok = feof(stdin) && !ferror(stdin);
            break;
        }
        yyjson_doc *request = yyjson_read(line, size, 0);
        free(line);
        yyjson_val *req = yyjson_doc_get_root(request), *id = yyjson_obj_get(req, "id");
        yyjson_mut_doc *reply = result_doc();
        const char *error = "invalid_id";
        if (reply && yyjson_is_uint(id)) {
            nmo_platform_mutex_lock(&pool.mutex);
            error = dispatch(&pool, req, &reply, &closed);
            nmo_platform_mutex_unlock(&pool.mutex);
        }
        if (closed && !stop_lanes(&pool)) {
            error = "close_failed";
            ok = false;
        }
        if (!reply || !send_reply(reply, id, error))
            ok = false;
        yyjson_mut_doc_free(reply);
        yyjson_doc_free(request);
    }
    if (!closed && !stop_lanes(&pool))
        ok = false;
    nmo_platform_cond_destroy(&pool.changed);
    nmo_platform_mutex_destroy(&pool.mutex);
    return ok;
}
#endif
