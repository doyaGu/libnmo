#include "nmo_run_scheduler.h"
#ifdef NMO_HAS_CHECKPOINT_PROBE
#include "nmo_run_scheduler_internal.h"
#include "../../src/platform/platform.h"
#include "engine/nmo_engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static void wake_lanes(scheduler_t *p, uint32_t mask) {
    for (uint32_t i = 0; mask && i < p->count; ++i) {
        if (mask & (1u << i))
            nmo_platform_cond_broadcast(&p->lanes[i].wake);
    }
}

static void queue_forget(scheduler_t *p, logical_t *node, uint32_t *wake_mask) {
    if (p->stopping)
        return;
    uint32_t mask = node->present & ~node->forget_mask;
    if (!mask)
        return;
    bool was_pending = node->pending_forget != 0;
    for (uint32_t i = 0; i < p->count; ++i) {
        if (!(mask & (1u << i)))
            continue;
        run_pool_lane_t *lane = &p->lanes[i];
        if (lane->exited || !lane->ready)
            continue;
        node->reclaim_next[i] = lane->reclaim;
        lane->reclaim = node;
        node->forget_mask |= 1u << i;
        ++node->pending_forget;
        if (wake_mask)
            *wake_mask |= 1u << i;
        else
            nmo_platform_cond_broadcast(&lane->wake);
    }
    if (!was_pending && node->pending_forget)
        ++p->reclaim_count;
}

/* Once a non-root node has no public handles and only one remaining reference
 * (its single child on a linear chain, e.g. an intermediate settle step), no
 * future job can target it or branch from it. Proactively evict its cached
 * checkpoints so dead linear links do not crowd live frontier states out of
 * the bounded per-worker LRU cache, and skip caching it on future replays. */
static void maybe_mark_ephemeral(scheduler_t *p, logical_t *node, uint32_t *wake_mask) {
    if (!node || node->root || node->handle_refs != 0 || node->refs != 1)
        return;
    if (run_pool_atomic_load_bool(&node->view.ephemeral))
        return;
    run_pool_atomic_store_bool(&node->view.ephemeral, true);
    queue_forget(p, node, wake_mask);
}

/* Each lane forgets its own local snapshot. The dead node supplies the queue
 * links so final release and shutdown never need to allocate memory.
 * Because note_presence() runs under p->mutex before any job completes and
 * before eviction drops the entry, node->present is guaranteed to include
 * every lane that still holds a cached copy or has a pending false report. */
static void drop_deferred(scheduler_t *p, logical_t *node, uint32_t *wake_mask) {
    while (node && --node->refs == 0) {
        logical_t *parent = node->parent;
        if (node->published)
            --p->logical_count;
        free((void *)node->view.commands);
#ifdef NMO_COW_ENABLED
        run_node_transfer_free(node->view.transfer);
#endif
        free((void *)node->view.observation);
        queue_forget(p, node, wake_mask);
        if (!node->pending_forget)
            free(node);
        node = parent;
    }
    if (node)
        maybe_mark_ephemeral(p, node, wake_mask);
}

static void drop(scheduler_t *p, logical_t *node) {
    drop_deferred(p, node, NULL);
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

static size_t handle_bucket(uint64_t id) {
    return (size_t)(id & (HANDLE_BUCKETS - 1u));
}

static size_t job_bucket(uint64_t id) {
    return (size_t)(id & (JOB_BUCKETS - 1u));
}

static logical_handle_t **find_handle(scheduler_t *p, uint64_t id) {
    logical_handle_t **slot = &p->handle_buckets[handle_bucket(id)];
    while (*slot && (*slot)->id != id)
        slot = &(*slot)->next;
    return slot;
}

static job_t **find_job(scheduler_t *p, uint64_t id) {
    job_t **slot = &p->job_buckets[job_bucket(id)];
    while (*slot && (*slot)->id != id)
        slot = &(*slot)->next;
    return slot;
}

static void insert_job(scheduler_t *p, job_t *job) {
    size_t bucket = job_bucket(job->id);
    job->next = p->job_buckets[bucket];
    p->job_buckets[bucket] = job;
    ++p->job_count;
}

static void unlink_job(scheduler_t *p, job_t **slot) {
    job_t *job = *slot;
    *slot = job->next;
    job->next = NULL;
    --p->job_count;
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
    ++node->handle_refs;
    if (!node->published) {
        yyjson_mut_val *size = yyjson_mut_obj_get(out, "bytes");
        uint64_t bytes = yyjson_mut_get_uint(size);
        bytes += nmo_platform_heap_bytes(h, sizeof(*h));
        bytes += nmo_platform_heap_bytes(node, sizeof(*node));
        if (node->view.commands)
            bytes += nmo_platform_heap_bytes(node->view.commands, node->command_bytes);
#ifdef NMO_COW_ENABLED
        bytes += node->view.transfer_bytes;
#endif
        bytes += run_pool_observation_bytes(node->view.observation);
        yyjson_mut_set_uint(size, bytes);
        node->published = true;
        ++p->logical_count;
    }
    uint32_t id = ++p->next_handle;
    size_t bucket = handle_bucket(id);
    *h = (logical_handle_t){p->handle_buckets[bucket], node, id, false};
    p->handle_buckets[bucket] = h;
    ++p->handle_count;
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

static void clear_planned(const run_pool_lane_t *lane, logical_t *source) {
    if (!source)
        return;
    if (lane->active && lane->active->source == source)
        return;
    for (const job_t *j = lane->head; j; j = j->queue_next)
        if (j->source == source)
            return;
    source->planned &= ~(1u << lane->index);
}

static void enqueue(job_t *job) {
    run_pool_lane_t *lane = job->lane;
    job->state = QUEUED;
    (void)nmo_platform_monotonic_ns(&job->queued_at);
    if (job->source)
        job->source->planned |= 1u << lane->index;
    if (lane->tail)
        lane->tail->queue_next = job;
    else
        lane->head = job;
    lane->tail = job;
    nmo_platform_cond_broadcast(&lane->wake);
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
    if (job->action == UNROOT) {
        /* Releasing memory is still useful on a retired worker. */
        if (!run_pool_local_unroot(local, job->serial))
            job->error = "release_failed";
    } else if (run_pool_local_retired(local)) {
        job->error = "worker_retired";
    } else if (job->action == SETUP) {
        job->error = run_pool_local_setup(local, job->setup_command, job->observe, doc, out);
    } else if (job->action == ROOT) {
        job->error = run_pool_local_root(local, job->serial, job->observe, doc, out,
                                         &job->observation);
        if (!job->error && job->prepared)
            job->error = run_pool_local_prepare(local, job->prepared, job->setup_command,
                                                &job->prepared_digest, doc, out);
    } else if (job->action == REBASE) {
        job->error = run_pool_local_rebase(local, &job->source->view, job->keep, doc, out);
    } else {
        const char *op = job->action == ADVANCE ? "advance" :
                         job->action == PROBE ? "probe" : "restore";
        job->error = run_pool_local_execute_ex(local, op, &job->source->view,
                                               job->child ? &job->child->view : NULL,
                                               (const char *const *)job->commands, job->count,
                                               job->observe, job->omit_bodies, doc, out,
                                               &job->observation);
        if (!job->error && job->child && !run_pool_local_freeze(local, &job->child->view, out))
            job->error = "release_failed";
    }
}

/* Presence steers lane choice and filters reclaim notifications. Once shutdown
 * starts, nodes may be freed without per-lane forgets, so later reports are ignored. */
static void note_presence(void *context, const run_logical_node_t *view, bool present) {
    run_pool_lane_t *lane = context;
    scheduler_t *p = lane->pool;
    nmo_platform_mutex_lock(&p->mutex);
    if (!p->stopping) {
        logical_t *node = (logical_t *)(void *)view;
        uint32_t bit = 1u << lane->index;
        node->present = present ? node->present | bit : node->present & ~bit;
    }
    nmo_platform_mutex_unlock(&p->mutex);
}

bool run_pool_lane_serve(run_pool_lane_t *lane, run_pool_worker_t *worker) {
    scheduler_t *p = lane->pool;
    run_pool_local_t *local = run_pool_local_create(worker, p->cache_limit);
    if (!local)
        return false;
    run_pool_local_set_presence(local, note_presence, lane);
    nmo_platform_mutex_lock(&p->mutex);
    lane->ready = true;
    nmo_platform_cond_broadcast(&p->coord_wake);
    for (;;) {
        if (lane->reclaim) {
            /* Drain the entire pending reclaim batch outside p->mutex to avoid
             * lock ping-pong when release_batch drops dozens of nodes at once. */
            logical_t *batch = lane->reclaim;
            lane->reclaim = NULL;
            uint32_t idx = lane->index;
            nmo_platform_mutex_unlock(&p->mutex);
            bool ok = true;
            for (logical_t *cur = batch; cur; cur = cur->reclaim_next[idx]) {
                if (!run_pool_local_forget(local, cur->view.serial))
                    ok = false;
            }
            nmo_platform_mutex_lock(&p->mutex);
            if (!ok)
                lane->retired = true;
            run_pool_local_stats(local, &lane->stats);
            while (batch) {
                logical_t *next = batch->reclaim_next[idx];
                batch->forget_mask &= ~(1u << idx);
                batch->present &= ~(1u << idx);
                if (--batch->pending_forget == 0) {
                    --p->reclaim_count;
                    if (batch->refs == 0)
                        free(batch);
                }
                batch = next;
            }
            continue;
        }
        job_t *job = lane->head;
        if (!job) {
            if (p->stopping)
                break;
            nmo_platform_cond_wait(&lane->wake, &p->mutex);
            continue;
        }
        unqueue(job);
        job->state = RUNNING;
        lane->active = job;
        lane->running = true;
        uint64_t now = 0;
        if (nmo_platform_monotonic_ns(&now) && job->queued_at && now >= job->queued_at)
            lane->queue_wait_ns += now - job->queued_at;
        bool retired = lane->retired && job->action != UNROOT;
        uint64_t began = now, ended;
        nmo_platform_mutex_unlock(&p->mutex);
        if (retired)
            job->error = "worker_retired";
        else
            execute(local, job);
        if (!job->error) {
            job->frame = nmo_engine_frame(worker->world.engine);
            /* Pre-serialize the potentially large "state" object on the worker
             * thread so wait_any() copies one raw node under p->mutex and
             * send_reply() avoids formatting floats on the coordinator thread. */
            if (job->observe && job->reply) {
                yyjson_mut_val *rroot = yyjson_mut_doc_get_root(job->reply);
                yyjson_mut_val *st = rroot ? yyjson_mut_obj_get(rroot, "state") : NULL;
                if (st && yyjson_mut_is_obj(st)) {
                    size_t slen = 0;
                    char *sjson = yyjson_mut_val_write(st, 0, &slen);
                    if (sjson) {
                        yyjson_mut_val *raw = yyjson_mut_rawncpy(job->reply, sjson, slen);
                        free(sjson);
                        if (raw)
                            (void)yyjson_mut_obj_replace(rroot, yyjson_mut_str(job->reply, "state"),
                                                         raw);
                    }
                }
            }
        }
        bool timed = nmo_platform_monotonic_ns(&ended) && ended >= began;
        nmo_platform_mutex_lock(&p->mutex);
        if (timed)
            lane->busy_ns += ended - began;
        lane->retired |= run_pool_local_retired(local);
        run_pool_local_stats(local, &lane->stats);
        ++lane->executed;
        --lane->load;
        lane->backlog -= job->estimate;
        lane->active = NULL;
        lane->running = false;
        job->state = DONE;
        clear_planned(lane, job->source);
        if (job->detached)
            free_job(p, job);
        nmo_platform_cond_broadcast(&p->coord_wake);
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
    nmo_platform_cond_broadcast(&p->coord_wake);
    nmo_platform_mutex_unlock(&p->mutex);
}

static void wait_done(scheduler_t *p, job_t *job) {
    while (job->state != DONE)
        nmo_platform_cond_wait(&p->coord_wake, &p->mutex);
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
    if (p->root_count)
        return root ? "invalid_root" : "invalid_setup";
    job_t *jobs[MAX_WORKERS] = {0};
    logical_t *node = root ? new_node(p, NULL, 0) : NULL;
    const char *error = NULL;
    if (root && !node)
        return "allocation_failed";
    /* Reserve an internal serial. It never becomes a public handle. */
    uint32_t prepared = root && command ? ++p->next_serial : 0;
    for (uint32_t i = 0; i < p->count; ++i) {
        job_t *j = jobs[i] = new_job(root ? ROOT : SETUP, &p->lanes[i], observe && !i);
        if (!j) {
            error = "allocation_failed";
            break;
        }
        j->setup_command = command;
        j->prepared = prepared;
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
                (!run_pool_observation_equal(jobs[0]->observation, jobs[i]->observation) ||
                 (prepared && !run_pool_observation_equal(&jobs[0]->prepared_digest,
                                                          &jobs[i]->prepared_digest))))
                error = "root_mismatch";
        }
        if (!error) {
            take_doc(out, jobs[0]);
            if (root) {
                node->view.observation = jobs[0]->observation;
                node->frame = jobs[0]->frame;
                jobs[0]->observation = NULL;
                if (publish(p, node, *out)) {
                    node->root = true;
                    p->roots[p->root_count++] = node;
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

/* A direct import and verification cost one estimated edge regardless of parent depth. */
static uint64_t replay_cost(const logical_t *node, uint32_t lane) {
    const logical_t *top = node;
    uint64_t edges = 0, ephemeral_edges = 0;
    while (!top->root && !((top->present | top->planned) & (1u << lane)) && top->parent) {
#ifdef NMO_COW_ENABLED
        if (top == node && node->view.transfer) return EDGE_COST;
#endif
        if (top != node && run_pool_atomic_load_bool(&top->view.ephemeral))
            ++ephemeral_edges;
        else
            ++edges;
        top = top->parent;
    }
    return (node->frame > top->frame ? node->frame - top->frame : 0) +
           edges * EDGE_COST + ephemeral_edges * EPHEMERAL_EDGE_COST;
}

/* Replaying a deep chain once warms that lane's cache for subsequent descendants.
 * Amortize large replay distances in lane selection so one hot lane cannot hoard
 * an entire deep frontier while idle lanes sit unused, while keeping selection
 * strictly monotonic in actual replay cost. */
static uint64_t effective_replay_cost(uint64_t replay) {
    if (replay <= REPLAY_AMORTIZE_START)
        return replay;
    return REPLAY_AMORTIZE_START + (replay - REPLAY_AMORTIZE_START) / REPLAY_AMORTIZE_DIV;
}

/* Choose the lane expected to finish this job first: its backlog plus amortized
 * replay cost. Ties prefer smaller actual replay, then the publisher, then rotate. */
static run_pool_lane_t *choose_lane(scheduler_t *p, yyjson_val *requested, logical_t *source,
                                    uint64_t *replay) {
    if (requested) {
        if (!yyjson_is_uint(requested) || yyjson_get_uint(requested) >= p->count)
            return NULL;
        run_pool_lane_t *lane = &p->lanes[yyjson_get_uint(requested)];
        *replay = replay_cost(source, lane->index);
        return lane;
    }
    run_pool_lane_t *best = NULL;
    uint64_t best_score = 0, best_replay = 0;
#ifdef NMO_COW_ENABLED
    /* A structural edit can invalidate the entire portable schema. Prefer
     * a live copy while one exists. Explicit worker requests above still
     * exercise verified replay, as do evicted parents. */
    uint32_t resident = !source->root && !source->view.transfer &&
        source->view.transfer_status == NMO_ENGINE_TRANSFER_TOPOLOGY
        ? source->present & ~source->forget_mask : 0;
    for (uint32_t i = 0; resident && i < p->count; ++i)
        if (p->lanes[i].retired) resident &= ~(1u << i);
#endif
    for (uint32_t n = 0; n < p->count; ++n) {
        run_pool_lane_t *lane = &p->lanes[(p->cursor + n) % p->count];
        if (lane->retired)
            continue;
#ifdef NMO_COW_ENABLED
        if (resident && !(resident & (1u << lane->index))) continue;
#endif
        uint64_t cost = replay_cost(source, lane->index);
        uint64_t score = lane->backlog + effective_replay_cost(cost);
        if (!best || score < best_score ||
            (score == best_score &&
             (cost < best_replay || (cost == best_replay && source->origin == lane->index)))) {
            best = lane;
            best_score = score;
            best_replay = cost;
        }
    }
    if (best)
        p->cursor = (best->index + 1) % p->count;
    *replay = best_replay;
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
        node->frame = job->frame;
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
    yyjson_val *bodies = yyjson_obj_get(req, "bodies");
    uint64_t replay = 0;
    run_pool_lane_t *lane = choose_lane(p, worker, source, &replay);
    if (worker && !lane)
        return "invalid_worker";
    if (!lane || lane->retired)
        return "worker_retired";
    if ((held && (!async || !yyjson_is_bool(held))) || (bodies && !yyjson_is_bool(bodies)))
        return "invalid_request";
    if (async && p->next_job == UINT32_MAX)
        return "job_limit";
    job_t *job = new_job(action, lane, observe);
    if (!job)
        return "allocation_failed";
    job->omit_bodies = bodies && !yyjson_get_bool(bodies);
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
    job->estimate = replay + (job->commands ?
        EDGE_COST + run_pool_estimate_command_frames(job->commands, job->count) : 0);
    ++lane->load;
    lane->backlog += job->estimate;
    if (async) {
        job->id = ++p->next_job;
        insert_job(p, job);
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

static const char *submit_batch(scheduler_t *p, yyjson_val *items, yyjson_mut_doc **out) {
    if (!yyjson_is_arr(items))
        return "invalid_request";
    size_t count = yyjson_arr_size(items);
    if (!count)
        return "invalid_request";
    if (count > (size_t)(UINT32_MAX - p->next_job))
        return "job_limit";

    job_t **batch = calloc(count, sizeof(*batch));
    bool *held_flags = calloc(count, sizeof(*held_flags));
    if (!batch || !held_flags) {
        free(batch);
        free(held_flags);
        return "allocation_failed";
    }

    typedef struct planned_mark {
        logical_t *node;
        uint32_t bit;
    } planned_mark_t;
    planned_mark_t *marks = NULL;
    size_t mark_count = 0, mark_cap = 0;

    yyjson_mut_val *root = yyjson_mut_doc_get_root(*out);
    yyjson_mut_val *out_jobs = yyjson_mut_obj_add_arr(*out, root, "jobs");
    const char *error = out_jobs ? NULL : "allocation_failed";
    uint32_t saved_cursor = p->cursor;
    size_t prepared = 0;
    bool movable = true, would_replay = false;

    size_t i, arr_n;
    yyjson_val *item;
    yyjson_arr_foreach(items, i, arr_n, item) {
        if (error)
            break;
        if (!yyjson_is_obj(item)) {
            error = "invalid_request";
            break;
        }
        const char *action_name = string_field(yyjson_obj_get(item, "action"));
        if (!action_name || (strcmp(action_name, "advance") && strcmp(action_name, "probe"))) {
            error = "invalid_action";
            break;
        }
        action_t action = !strcmp(action_name, "advance") ? ADVANCE : PROBE;
        yyjson_val *observe = yyjson_obj_get(item, "observe");
        yyjson_val *bodies = yyjson_obj_get(item, "bodies");
        yyjson_val *held = yyjson_obj_get(item, "held");
        yyjson_val *worker = yyjson_obj_get(item, "worker");
        yyjson_val *node_val = yyjson_obj_get(item, "node");
        if ((observe && !yyjson_is_bool(observe)) || (bodies && !yyjson_is_bool(bodies)) ||
            (held && !yyjson_is_bool(held))) {
            error = "invalid_request";
            break;
        }
        if (!yyjson_is_uint(node_val)) {
            error = "missing_node";
            break;
        }
        logical_handle_t *h = *find_handle(p, yyjson_get_uint(node_val));
        if (!h) {
            error = "stale_node";
            break;
        }
        uint64_t replay = 0;
        run_pool_lane_t *lane = choose_lane(p, worker, h->node, &replay);
        if (worker && !lane) {
            error = "invalid_worker";
            break;
        }
        if (!lane || lane->retired) {
            error = "worker_retired";
            break;
        }
        bool want_state = !observe || yyjson_get_bool(observe);
        job_t *job = new_job(action, lane, want_state);
        if (!job) {
            error = "allocation_failed";
            break;
        }
        job->omit_bodies = bodies && !yyjson_get_bool(bodies);
        if (!retain(h->node)) {
            error = "allocation_failed";
        } else {
            job->source = h->node;
            error = copy_commands(yyjson_obj_get(item, "commands"), job);
            if (!error && action == ADVANCE) {
                job->child = new_node(p, h->node, lane->index);
                if (!job->child)
                    error = "allocation_failed";
                else
                    job->serial = job->child->view.serial;
            }
        }
        if (!error) {
            yyjson_mut_val *entry = yyjson_mut_arr_add_obj(*out, out_jobs);
            uint32_t next_id = p->next_job + (uint32_t)i + 1u;
            if (!entry || !yyjson_mut_obj_add_uint(*out, entry, "job", next_id) ||
                !yyjson_mut_obj_add_uint(*out, entry, "worker", lane->index))
                error = "allocation_failed";
        }
        if (error) {
            free_job(p, job);
            break;
        }
        job->command_cost = EDGE_COST + run_pool_estimate_command_frames(job->commands, job->count);
        job->estimate = replay + job->command_cost;
        lane->backlog += job->estimate;
        batch[prepared] = job;
        bool is_held = held && yyjson_get_bool(held);
        held_flags[prepared] = is_held;
        movable = movable && !worker && !is_held && !h->node->root;
        would_replay = would_replay || replay != 0;
        ++prepared;
        /* Mark source and its uncached ancestors as temporarily planned on this
         * lane so sibling items in the same batch see the replay already scheduled
         * instead of triggering redundant replays across multiple cold workers. */
        if (!is_held) {
            uint32_t bit = 1u << lane->index;
            for (logical_t *anc = h->node;
                 anc && !anc->root && !((anc->present | anc->planned) & bit);
                 anc = anc->parent) {
                if (anc != h->node && run_pool_atomic_load_bool(&anc->view.ephemeral))
                    continue;
                if (mark_count == mark_cap) {
                    size_t next_cap = mark_cap ? mark_cap * 2u : 32u;
                    planned_mark_t *grown = realloc(marks, next_cap * sizeof(*grown));
                    if (!grown)
                        break;
                    marks = grown;
                    mark_cap = next_cap;
                }
                anc->planned |= bit;
                marks[mark_count++] = (planned_mark_t){anc, bit};
            }
        }
    }

    /* Restore all temporary planned bits; enqueue() below installs the exact
     * canonical job->source->planned bits for every non-held item. */
    for (size_t m = 0; m < mark_count; ++m)
        marks[m].node->planned &= ~marks[m].bit;
    free(marks);

    if (error) {
        for (size_t k = 0; k < prepared; ++k) {
            batch[k]->lane->backlog -= batch[k]->estimate;
            free_job(p, batch[k]);
        }
        p->cursor = saved_cursor;
        free(batch);
        free(held_flags);
        return error;
    }

    if (movable && would_replay)
        run_pool_balance_resident(p, batch, prepared, out_jobs);
    for (size_t k = 0; k < prepared; ++k) {
        job_t *job = batch[k];
        job->id = ++p->next_job;
        ++job->lane->load;
        insert_job(p, job);
        if (!held_flags[k])
            enqueue(job);
    }
    free(batch);
    free(held_flags);
    return NULL;
}

static const char *wait_any(scheduler_t *p, yyjson_val *ids, yyjson_mut_doc **out) {
    if (!yyjson_is_arr(ids))
        return "missing_job";
    size_t count = yyjson_arr_size(ids);
    if (!count)
        return "missing_job";
    job_t **targets = calloc(count, sizeof(*targets));
    if (!targets)
        return "allocation_failed";

    const char *error = NULL;
    size_t marked = 0, i, arr_n;
    yyjson_val *val;
    yyjson_arr_foreach(ids, i, arr_n, val) {
        if (!yyjson_is_uint(val)) {
            error = "missing_job";
            break;
        }
        job_t *job = *find_job(p, yyjson_get_uint(val));
        if (!job) {
            error = "stale_job";
            break;
        }
        if (job->state == HELD) {
            error = "job_held";
            break;
        }
        if (job->in_wait) {
            error = "invalid_request";
            break;
        }
        job->in_wait = true;
        targets[marked++] = job;
    }
    if (error) {
        for (size_t k = 0; k < marked; ++k)
            targets[k]->in_wait = false;
        free(targets);
        return error;
    }

    for (;;) {
        bool any_done = false;
        for (size_t k = 0; k < count; ++k) {
            if (targets[k]->state == DONE) {
                any_done = true;
                break;
            }
        }
        if (any_done)
            break;
        nmo_platform_cond_wait(&p->coord_wake, &p->mutex);
    }

    yyjson_mut_doc *doc = *out;
    yyjson_mut_val *root = yyjson_mut_doc_get_root(doc);
    yyjson_mut_val *results = yyjson_mut_obj_add_arr(doc, root, "results");
    yyjson_mut_doc **item_docs = results ? calloc(count, sizeof(*item_docs)) : NULL;
    if (!results || !item_docs) {
        free(item_docs);
        for (size_t k = 0; k < count; ++k)
            targets[k]->in_wait = false;
        free(targets);
        return "allocation_failed";
    }
    for (size_t k = 0; k < count; ++k) {
        if (targets[k]->state != DONE)
            continue;
        item_docs[k] = result_doc();
        if (!item_docs[k]) {
            for (size_t j = 0; j < k; ++j)
                yyjson_mut_doc_free(item_docs[j]);
            free(item_docs);
            for (size_t j = 0; j < count; ++j)
                targets[j]->in_wait = false;
            free(targets);
            return "allocation_failed";
        }
    }

    for (size_t k = 0; k < count; ++k) {
        job_t *job = targets[k];
        job->in_wait = false;
        if (job->state != DONE)
            continue;
        job_t **slot = find_job(p, job->id);
        if (*slot == job)
            unlink_job(p, slot);
        yyjson_mut_doc *item_doc = item_docs[k];
        const char *item_err = finish(p, job, &item_doc);
        if (!error) {
            yyjson_mut_val *entry = NULL;
            if (!item_err) {
                entry = yyjson_mut_val_mut_copy(doc, yyjson_mut_doc_get_root(item_doc));
                if (!entry || !yyjson_mut_obj_add_uint(doc, entry, "job", job->id) ||
                    !yyjson_mut_obj_add_bool(doc, entry, "ok", true) ||
                    !yyjson_mut_arr_append(results, entry))
                    error = "allocation_failed";
            } else {
                entry = yyjson_mut_arr_add_obj(doc, results);
                if (!entry || !yyjson_mut_obj_add_uint(doc, entry, "job", job->id) ||
                    !yyjson_mut_obj_add_bool(doc, entry, "ok", false) ||
                    !yyjson_mut_obj_add_str(doc, entry, "error", item_err))
                    error = "allocation_failed";
            }
        }
        yyjson_mut_doc_free(item_doc);
        free_job(p, job);
    }
    free(item_docs);
    free(targets);
    return error;
}

static const char *release_batch(scheduler_t *p, yyjson_val *nodes) {
    if (!yyjson_is_arr(nodes))
        return "missing_node";
    size_t count = yyjson_arr_size(nodes);
    if (!count)
        return NULL;
    logical_handle_t **handles = calloc(count, sizeof(*handles));
    if (!handles)
        return "allocation_failed";

    const char *error = NULL;
    size_t marked = 0, i, arr_n;
    yyjson_val *val;
    yyjson_arr_foreach(nodes, i, arr_n, val) {
        if (!yyjson_is_uint(val)) {
            error = "missing_node";
            break;
        }
        logical_handle_t *h = *find_handle(p, yyjson_get_uint(val));
        if (!h) {
            error = "stale_node";
            break;
        }
        if (h->marked) {
            error = "invalid_request";
            break;
        }
        h->marked = true;
        handles[marked++] = h;
    }
    if (error) {
        for (size_t k = 0; k < marked; ++k)
            handles[k]->marked = false;
        free(handles);
        return error;
    }

    uint32_t wake_mask = 0;
    for (size_t k = 0; k < marked; ++k) {
        logical_handle_t *h = handles[k];
        logical_handle_t **slot = find_handle(p, h->id);
        if (*slot == h) {
            *slot = h->next;
            --p->handle_count;
        }
        --h->node->handle_refs;
        drop_deferred(p, h->node, &wake_mask);
        free(h);
    }
    wake_lanes(p, wake_mask);
    free(handles);
    return NULL;
}

/* An unroot runs after every job already queued on the lane. A failed release
 * retires the lane, whose remaining work then reports worker_retired. */
static bool unroot_lanes(scheduler_t *p, const logical_t *root) {
    job_t *jobs[MAX_WORKERS] = {0};
    for (uint32_t i = 0; i < p->count; ++i) {
        run_pool_lane_t *lane = &p->lanes[i];
        if (lane->exited)
            continue;
        if (!(jobs[i] = new_job(UNROOT, lane, false))) {
            for (uint32_t j = 0; j < i; ++j)
                free_job(p, jobs[j]);
            return false;
        }
        jobs[i]->serial = root->view.serial;
        jobs[i]->detached = true;
    }
    for (uint32_t i = 0; i < p->count; ++i) {
        if (jobs[i]) {
            ++jobs[i]->lane->load;
            enqueue(jobs[i]);
        }
    }
    return true;
}

/* A root stays installed while a live reference reaches it without passing through
 * the next root: a handle, job or child anywhere on the path between the two. */
static bool root_needed(const logical_t *root, const logical_t *next) {
    for (const logical_t *n = next->parent; n != root; n = n->parent)
        if (n->refs != 1)
            return true;
    return root->refs != 2; /* the root list and the path toward next */
}

/* Once next is installed as a root on every live lane and root_needed(root, next)
 * is false, nothing can traverse or replay the segment [root, next). Detach
 * next from those dead ancestors while keeping any older root's ancestor chain. */
static void splice_out_root(scheduler_t *p, logical_t *root, logical_t *next) {
    free((void *)next->view.commands);
    next->view.commands = NULL;
    next->view.count = 0;
    next->command_bytes = 0;
    logical_t *new_parent = root->parent;
    logical_t *old_parent = next->parent;
    root->parent = NULL;
    root->view.parent = NULL;
    next->parent = new_parent;
    next->view.parent = new_parent ? &new_parent->view : NULL;
    drop(p, old_parent);
}

static void retire_roots(scheduler_t *p) {
    for (size_t k = 0; k + 1 < p->root_count;) {
        logical_t *root = p->roots[k];
        logical_t *next = p->roots[k + 1];
        if (root_needed(root, next)) {
            ++k;
            continue;
        }
        if (!unroot_lanes(p, root))
            return; /* Retry after the next request. */
        splice_out_root(p, root, next);
        root->root = false;
        root->present = 0;
        memmove(&p->roots[k], &p->roots[k + 1], (p->root_count - k - 1) * sizeof(*p->roots));
        --p->root_count;
        drop(p, root);
    }
}

/* Every live lane captures node as its new encoding root. Only a strict descendant
 * of the newest root moves it; any other node leaves the roots as they are. A lane
 * that fails while others succeed is retired so that all remaining lanes share one
 * root chain. If no lane succeeds, the earlier roots remain the baseline. */
static const char *rebase(scheduler_t *p, logical_t *node, yyjson_mut_doc **out) {
    if (!p->root_count)
        return "invalid_root";
    logical_t *newest = p->roots[p->root_count - 1];
    const logical_t *above = node->parent;
    while (above && above != newest)
        above = above->parent;
    yyjson_mut_val *result = yyjson_mut_doc_get_root(*out);
    bool moved = above != NULL;
    if (moved) {
        /* Without other users, every lane releases the current root before capturing. */
        bool keep = root_needed(newest, node);
        if (keep && p->root_count == RUN_POOL_ROOT_LIMIT)
            return "root_limit";
        job_t *jobs[MAX_WORKERS] = {0};
        const char *error = NULL;
        uint32_t succeeded = 0;
        for (uint32_t i = 0; i < p->count && !error; ++i) {
            run_pool_lane_t *lane = &p->lanes[i];
            if (lane->retired)
                continue;
            if (!(jobs[i] = new_job(REBASE, lane, false)) || !retain(node)) {
                free_job(p, jobs[i]);
                jobs[i] = NULL;
                error = "allocation_failed";
                break;
            }
            jobs[i]->source = node;
            jobs[i]->serial = node->view.serial;
            jobs[i]->keep = keep;
            jobs[i]->estimate = replay_cost(node, i);
        }
        for (uint32_t i = 0; i < p->count && !error; ++i) {
            if (jobs[i]) {
                ++jobs[i]->lane->load;
                jobs[i]->lane->backlog += jobs[i]->estimate;
                enqueue(jobs[i]);
            }
        }
        const char *failure = error ? error : "worker_retired";
        for (uint32_t i = 0; i < p->count && !error; ++i) {
            if (!jobs[i])
                continue;
            wait_done(p, jobs[i]);
            if (jobs[i]->error)
                failure = jobs[i]->error;
            else
                ++succeeded;
        }
        for (uint32_t i = 0; i < p->count && !error; ++i) {
            if (jobs[i] && jobs[i]->error && succeeded)
                p->lanes[i].retired = true;
        }
        for (uint32_t i = 0; i < p->count; ++i)
            free_job(p, jobs[i]);
        if (!succeeded)
            return failure;
        if (!retain(node))
            return "allocation_failed";
        free((void *)node->view.commands);
        node->view.commands = NULL;
        node->view.count = 0;
        node->command_bytes = 0;
        if (!keep) {
            splice_out_root(p, newest, node);
            newest->root = false;
            newest->present = 0;
            --p->root_count;
            drop(p, newest);
        }
        node->root = true;
        p->roots[p->root_count++] = node;
    }
    retire_roots(p);
    return yyjson_mut_obj_add_bool(*out, result, "rebased", moved) &&
                   yyjson_mut_obj_add_uint(*out, result, "roots", p->root_count)
               ? NULL
               : "allocation_failed";
}

static void discard_job(scheduler_t *p, job_t *job) {
    if (job->state == RUNNING) {
        job->detached = true;
        return;
    }
    if (job->state == QUEUED) {
        unqueue(job);
        clear_planned(job->lane, job->source);
    }
    if (job->state != DONE) {
        --job->lane->load;
        job->lane->backlog -= job->estimate;
    }
    free_job(p, job);
}

static const char *manage_job(scheduler_t *p, const char *op, yyjson_val *id,
                              yyjson_mut_doc **out) {
    if (!yyjson_is_uint(id))
        return "missing_job";
    job_t **slot = find_job(p, yyjson_get_uint(id));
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
        unlink_job(p, slot);
        ++p->cancelled;
        discard_job(p, job);
        return NULL;
    }
    if (job->state == HELD)
        return "job_held";
    wait_done(p, job);
    slot = find_job(p, job->id);
    if (*slot == job)
        unlink_job(p, slot);
    const char *error = finish(p, job, out);
    free_job(p, job);
    return error;
}

static bool simulation_stats(yyjson_mut_doc *doc, yyjson_mut_val *out,
                             const run_pool_local_stats_t *s) {
    static const char *const causes[RUN_REPLAY_REASONS] = {
        [RUN_REPLAY_DISABLED] = "disabled",
#ifdef NMO_COW_ENABLED
        [NMO_ENGINE_TRANSFER_BOUNDARY] = "boundary",
        [NMO_ENGINE_TRANSFER_TOPOLOGY] = "topology",
        [NMO_ENGINE_TRANSFER_RESOURCES] = "resources",
        [NMO_ENGINE_TRANSFER_REGION_SIZE] = "region_size",
        [NMO_ENGINE_TRANSFER_UNMAPPED] = "unmapped",
        [NMO_ENGINE_TRANSFER_SCHEMA] = "schema",
        [NMO_ENGINE_TRANSFER_STORAGE] = "storage",
        [NMO_ENGINE_TRANSFER_BINDING] = "binding",
        [NMO_ENGINE_TRANSFER_PROVIDER] = "provider",
        [RUN_REPLAY_ROOT] = "root",
        [RUN_REPLAY_IMPORT] = "import",
#endif
        [RUN_REPLAY_DEFERRED] = "deferred",
    };
    yyjson_mut_val *sim = yyjson_mut_obj_add_obj(doc, out, "simulation");
    if (!sim) return false;
    yyjson_mut_val *replay = yyjson_mut_obj_add_obj(doc, sim, "replay");
    if (!replay) return false;
    for (size_t i = 0; i < RUN_REPLAY_REASONS; ++i) {
        const run_replay_stats_t *r = &s->replay[i];
        if (!r->requests) continue;
        yyjson_mut_val *item = yyjson_mut_obj_add_obj(doc, replay, causes[i]);
        if (!item || !yyjson_mut_obj_add_uint(doc, item, "requests", r->requests) ||
            !yyjson_mut_obj_add_uint(doc, item, "frames", r->frames) ||
            !yyjson_mut_obj_add_uint(doc, item, "ns", r->ns)) return false;
    }
    return yyjson_mut_obj_add_uint(doc, sim, "materialize_ns", s->elapsed_ns[SIM_MATERIALIZE]) &&
           yyjson_mut_obj_add_uint(doc, sim, "execute_ns", s->elapsed_ns[SIM_EXECUTE]) &&
           yyjson_mut_obj_add_uint(doc, sim, "observe_ns", s->elapsed_ns[SIM_OBSERVE]) &&
           yyjson_mut_obj_add_uint(doc, sim, "capture_ns", s->elapsed_ns[SIM_CAPTURE]) &&
           yyjson_mut_obj_add_uint(doc, sim, "rollback_ns", s->elapsed_ns[SIM_ROLLBACK]) &&
           yyjson_mut_obj_add_uint(doc, sim, "freeze_ns", s->freeze_ns) &&
           yyjson_mut_obj_add_uint(doc, sim, "imports", s->imports) &&
           yyjson_mut_obj_add_uint(doc, sim, "ancestor_imports", s->ancestor_imports);
}

static bool cache_stats(yyjson_mut_doc *doc, yyjson_mut_val *out,
                        const run_pool_local_stats_t *s) {
    return simulation_stats(doc, out, s) &&
           yyjson_mut_obj_add_uint(doc, out, "local_hits", s->local_hits) &&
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
    size_t held = 0, queued = 0, running = 0, completed = 0;
    uint64_t queue_wait_ns = 0, busy_ns = 0;
    run_pool_local_stats_t totals = {0};
    if (!workers)
        return false;
    for (size_t b = 0; b < JOB_BUCKETS; ++b) {
        for (job_t *j = p->job_buckets[b]; j; j = j->next) {
            held += j->state == HELD;
            queued += j->state == QUEUED;
            completed += j->state == DONE;
        }
    }
    for (uint32_t i = 0; i < p->count; ++i) {
        run_pool_lane_t *lane = &p->lanes[i];
        const run_pool_local_stats_t *s = &lane->stats;
        running += lane->running;
        queue_wait_ns += lane->queue_wait_ns;
        busy_ns += lane->busy_ns;
        for (size_t k = 0; k < SIM_PHASE_COUNT; ++k)
            totals.elapsed_ns[k] += s->elapsed_ns[k];
        for (size_t k = 0; k < RUN_REPLAY_REASONS; ++k) {
            totals.replay[k].requests += s->replay[k].requests;
            totals.replay[k].frames += s->replay[k].frames;
            totals.replay[k].ns += s->replay[k].ns;
        }
        totals.imports += s->imports;
        totals.ancestor_imports += s->ancestor_imports;
        totals.freeze_ns += s->freeze_ns;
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
            !yyjson_mut_obj_add_uint(doc, item, "busy_ns", lane->busy_ns) ||
            !cache_stats(doc, item, s))
            return false;
    }
    uint64_t geometry = p->shared_geometry_bytes ? p->shared_geometry_bytes(p->context) : 0;
    uint64_t modules = p->shared_module_bytes ? p->shared_module_bytes(p->context) : 0;
    return yyjson_mut_obj_add_uint(doc, out, "shared_geometry_bytes", geometry) &&
           yyjson_mut_obj_add_uint(doc, out, "shared_module_bytes", modules) &&
           yyjson_mut_obj_add_uint(doc, out, "roots", p->root_count) &&
           yyjson_mut_obj_add_uint(doc, out, "handles", p->handle_count) &&
           yyjson_mut_obj_add_uint(doc, out, "logical_nodes", p->logical_count) &&
           yyjson_mut_obj_add_uint(doc, out, "pending_reclaims", p->reclaim_count) &&
           yyjson_mut_obj_add_uint(doc, out, "jobs", p->job_count) &&
           yyjson_mut_obj_add_uint(doc, out, "held", held) &&
           yyjson_mut_obj_add_uint(doc, out, "queued", queued) &&
           yyjson_mut_obj_add_uint(doc, out, "running", running) &&
           yyjson_mut_obj_add_uint(doc, out, "completed", completed) &&
           yyjson_mut_obj_add_uint(doc, out, "cancelled", p->cancelled) &&
           yyjson_mut_obj_add_uint(doc, out, "queue_wait_ns", queue_wait_ns) &&
           yyjson_mut_obj_add_uint(doc, out, "busy_ns", busy_ns) &&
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
    bool batch_submit = !strcmp(op, "submit_batch");
    bool batch_wait = !strcmp(op, "wait_any");
    bool batch_release = !strcmp(op, "release_batch");
    bool stop = !strcmp(op, "close");
    if (!setup && !root && !advance && !probe && !submit && !restore && !clone && !release &&
        !status && !manage && !batch_submit && !batch_wait && !batch_release && !stop)
        return "unknown_operation";
    if ((yyjson_obj_get(req, "prepare_frames") && (!root || node)) ||
        (node && (setup || status || manage || batch_submit || batch_wait || batch_release || stop)) ||
        (yyjson_obj_get(req, "worker") && !advance && !probe && !restore && !submit) ||
        (yyjson_obj_get(req, "bodies") && !advance && !probe && !restore && !submit) ||
        (yyjson_obj_get(req, "commands") && !advance && !probe && !submit) ||
        (yyjson_obj_get(req, "command") && !setup) || (yyjson_obj_get(req, "job") && !manage) ||
        ((yyjson_obj_get(req, "held") || yyjson_obj_get(req, "action")) && !submit) ||
        (yyjson_obj_get(req, "items") && !batch_submit) ||
        (yyjson_obj_get(req, "jobs") && !batch_wait) ||
        (yyjson_obj_get(req, "nodes") && !batch_release) ||
        (observe && (batch_submit || batch_wait || batch_release)))
        return "invalid_request";
    if (stop) {
        *close = true;
        return NULL;
    }
    if (status) {
        if (!p->broken && p->root_count > 1)
            retire_roots(p);
        return stats(p, *reply) ? NULL : "allocation_failed";
    }
    if (p->broken)
        return "pool_unavailable";
    if (manage)
        return manage_job(p, op, yyjson_obj_get(req, "job"), reply);
    if (batch_submit)
        return submit_batch(p, yyjson_obj_get(req, "items"), reply);
    if (batch_wait)
        return wait_any(p, yyjson_obj_get(req, "jobs"), reply);
    if (batch_release)
        return release_batch(p, yyjson_obj_get(req, "nodes"));
    if (setup || (root && !node)) {
        yyjson_val *value = yyjson_obj_get(req, "command");
        const char *command = string_field(value);
        if (value && !command)
            return "invalid_command";
        char neutral[32];
        yyjson_val *prepare = yyjson_obj_get(req, "prepare_frames");
        if (root && prepare) {
            if (!yyjson_is_uint(prepare) || !yyjson_get_uint(prepare) || yyjson_get_uint(prepare) > 256 ||
                p->next_serial >= UINT32_MAX - 1) return "invalid_request";
            snprintf(neutral, sizeof(neutral), "step %u 0", (unsigned)yyjson_get_uint(prepare));
            command = neutral;
        }
        return broadcast(p, root, command, want_state, reply);
    }
    if (!yyjson_is_uint(node))
        return "missing_node";
    logical_handle_t **slot = find_handle(p, yyjson_get_uint(node));
    logical_handle_t *h = *slot;
    if (!h)
        return "stale_node";
    if (root)
        return rebase(p, h->node, reply);
    if (clone)
        return publish(p, h->node, *reply) ? NULL : "clone_failed";
    if (release) {
        *slot = h->next;
        --p->handle_count;
        --h->node->handle_refs;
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
    for (size_t b = 0; b < JOB_BUCKETS; ++b) {
        while (p->job_buckets[b]) {
            job_t *job = p->job_buckets[b];
            p->job_buckets[b] = job->next;
            --p->job_count;
            if (job->state == QUEUED || job->state == RUNNING)
                job->detached = true;
            else
                discard_job(p, job);
        }
    }
    for (size_t b = 0; b < HANDLE_BUCKETS; ++b) {
        while (p->handle_buckets[b]) {
            logical_handle_t *h = p->handle_buckets[b];
            p->handle_buckets[b] = h->next;
            --p->handle_count;
            --h->node->handle_refs;
            drop(p, h->node);
            free(h);
        }
    }
    while (p->root_count) {
        logical_t *root = p->roots[--p->root_count];
        root->root = false;
        drop(p, root);
    }
    for (uint32_t i = 0; i < p->count; ++i) {
        if (p->lanes[i].wake_init)
            nmo_platform_cond_broadcast(&p->lanes[i].wake);
    }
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
    size_t len = 0;
    char *json = yyjson_mut_write(doc, 0, &len);
    bool ok = json && fwrite(json, 1, len, stdout) == len && fputc('\n', stdout) != EOF &&
              fflush(stdout) == 0;
    free(json);
    return ok;
}

bool run_pool_scheduler_serve(uint32_t count, uint32_t cache_limit, run_pool_launch_fn launch,
                              uint64_t (*shared_geometry_bytes)(void *context),
                              uint64_t (*shared_module_bytes)(void *context), void *context) {
    if (!count || count > MAX_WORKERS || !cache_limit || !launch)
        return false;
    scheduler_t *pool = calloc(1, sizeof(*pool));
    if (!pool)
        return false;
    pool->count = count;
    pool->cache_limit = cache_limit;
    pool->launch = launch;
    pool->shared_geometry_bytes = shared_geometry_bytes;
    pool->shared_module_bytes = shared_module_bytes;
    pool->context = context;
    if (!nmo_platform_mutex_init(&pool->mutex)) {
        free(pool);
        return false;
    }
    if (!nmo_platform_cond_init(&pool->coord_wake)) {
        nmo_platform_mutex_destroy(&pool->mutex);
        free(pool);
        return false;
    }
    bool ok = true, closed = false;
    for (uint32_t i = 0; i < count; ++i) {
        run_pool_lane_t *lane = &pool->lanes[i];
        lane->pool = pool;
        lane->index = i;
        lane->wake_init = nmo_platform_cond_init(&lane->wake);
        if (!lane->wake_init) {
            ok = false;
            break;
        }
    }
    for (uint32_t i = 0; ok && i < count; ++i) {
        run_pool_lane_t *lane = &pool->lanes[i];
        lane->started = nmo_platform_thread_start(&lane->thread, launch_lane, lane);
        if (!lane->started) {
            ok = false;
            break;
        }
    }
    nmo_platform_mutex_lock(&pool->mutex);
    for (uint32_t i = 0; ok && i < count; ++i) {
        while (!pool->lanes[i].ready && !pool->lanes[i].exited)
            nmo_platform_cond_wait(&pool->coord_wake, &pool->mutex);
        ok = pool->lanes[i].ready;
    }
    nmo_platform_mutex_unlock(&pool->mutex);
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
            nmo_platform_mutex_lock(&pool->mutex);
            error = dispatch(pool, req, &reply, &closed);
            /* Releases, cancellations and completed waits can free an older root. */
            if (!closed && pool->root_count > 1)
                retire_roots(pool);
            nmo_platform_mutex_unlock(&pool->mutex);
        }
        if (closed && !stop_lanes(pool)) {
            error = "close_failed";
            ok = false;
        }
        if (!reply || !send_reply(reply, id, error))
            ok = false;
        yyjson_mut_doc_free(reply);
        yyjson_doc_free(request);
    }
    if (!closed && !stop_lanes(pool))
        ok = false;
    for (uint32_t i = 0; i < count; ++i) {
        if (pool->lanes[i].wake_init)
            nmo_platform_cond_destroy(&pool->lanes[i].wake);
    }
    nmo_platform_cond_destroy(&pool->coord_wake);
    nmo_platform_mutex_destroy(&pool->mutex);
    free(pool);
    return ok;
}
#endif
