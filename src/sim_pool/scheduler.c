#include "scheduler.h"
#include "platform/nmo_platform.h"
#include <stdlib.h>
#include <string.h>

bool sim_retain(logical_t *node) {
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
 * Because sim_note_presence() runs under p->mutex before any job completes and
 * before eviction drops the entry, node->present is guaranteed to include
 * every lane that still holds a cached copy or has a pending false report. */
static void drop_deferred(scheduler_t *p, logical_t *node, uint32_t *wake_mask) {
    while (node && --node->refs == 0) {
        logical_t *parent = node->parent;
        if (node->published)
            --p->logical_count;
        free((void *)node->view.commands);
#ifdef NMO_COW_ENABLED
        if (node->view.transfer) p->release_transfer(node->view.transfer);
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

void sim_drop(scheduler_t *p, logical_t *node) {
    drop_deferred(p, node, NULL);
}

logical_t *sim_new_node(scheduler_t *p, logical_t *parent, uint32_t origin) {
    if (p->next_serial == UINT32_MAX)
        return NULL;
    logical_t *node = calloc(1, sizeof(*node));
    if (!node || !sim_retain(parent)) {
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

logical_handle_t **sim_find_handle(scheduler_t *p, uint64_t id) {
    logical_handle_t **slot = &p->handle_buckets[handle_bucket(id)];
    while (*slot && (*slot)->id != id)
        slot = &(*slot)->next;
    return slot;
}

job_t **sim_find_job(scheduler_t *p, uint64_t id) {
    job_t **slot = &p->job_buckets[job_bucket(id)];
    while (*slot && (*slot)->id != id)
        slot = &(*slot)->next;
    return slot;
}

void sim_insert_job(scheduler_t *p, job_t *job) {
    size_t bucket = job_bucket(job->id);
    job->next = p->job_buckets[bucket];
    p->job_buckets[bucket] = job;
    ++p->job_count;
}

void sim_unlink_job(scheduler_t *p, job_t **slot) {
    job_t *job = *slot;
    *slot = job->next;
    job->next = NULL;
    --p->job_count;
}

logical_handle_t *sim_publish(scheduler_t *p, logical_t *node) {
    if (p->next_handle == UINT32_MAX || !node)
        return NULL;
    logical_handle_t *h = malloc(sizeof(*h));
    if (!h || !sim_retain(node)) {
        free(h);
        return NULL;
    }
    ++node->handle_refs;
    if (!node->published) {
        node->published = true;
        ++p->logical_count;
    }
    uint32_t id = ++p->next_handle;
    size_t bucket = handle_bucket(id);
    *h = (logical_handle_t){p->handle_buckets[bucket], node, id, false};
    p->handle_buckets[bucket] = h;
    ++p->handle_count;
    return h;
}

static void release_slot(scheduler_t *p, logical_handle_t **slot, uint32_t *wake_mask) {
    logical_handle_t *h = *slot;
    *slot = h->next;
    --p->handle_count;
    --h->node->handle_refs;
    drop_deferred(p, h->node, wake_mask);
    free(h);
}

void sim_release_handle(scheduler_t *p, logical_handle_t **slot) {
    release_slot(p, slot, NULL);
}

const char *sim_release_handles(scheduler_t *p, const uint64_t *ids, size_t count) {
    if (!count)
        return NULL;
    const char *error = NULL;
    size_t marked = 0;
    for (; marked < count; ++marked) {
        logical_handle_t *h = *sim_find_handle(p, ids[marked]);
        if (!h || h->marked) {
            error = h ? "invalid_request" : "stale_node";
            break;
        }
        h->marked = true;
    }
    uint32_t wake_mask = 0;
    for (size_t k = 0; k < marked; ++k) {
        logical_handle_t **slot = sim_find_handle(p, ids[k]);
        if (error)
            (*slot)->marked = false;
        else
            release_slot(p, slot, &wake_mask);
    }
    wake_lanes(p, wake_mask);
    return error;
}

void sim_free_job(scheduler_t *p, job_t *job) {
    if (!job)
        return;
    sim_drop(p, job->source);
    sim_drop(p, job->child);
    free(job->commands);
    free(job->observation);
    if (job->reply) p->release_reply(job->reply);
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

void sim_enqueue(job_t *job) {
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

/* Presence steers lane choice and filters reclaim notifications. Once shutdown
 * starts, nodes may be freed without per-lane forgets, so later reports are ignored. */
void sim_note_presence(void *context, const run_logical_node_t *view, bool present) {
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

void sim_run_lane(run_pool_lane_t *lane, run_pool_local_t *local, const sim_lane_ops_t *ops,
                  void *context) {
    scheduler_t *p = lane->pool;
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
                if (!ops->forget(local, cur->view.serial))
                    ok = false;
            }
            nmo_platform_mutex_lock(&p->mutex);
            if (!ok)
                lane->retired = true;
            ops->stats(local, &lane->stats);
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
            ops->execute(local, job, context);
        bool timed = nmo_platform_monotonic_ns(&ended) && ended >= began;
        nmo_platform_mutex_lock(&p->mutex);
        if (timed)
            lane->busy_ns += ended - began;
        lane->retired |= ops->retired(local);
        ops->stats(local, &lane->stats);
        ++lane->executed;
        --lane->load;
        lane->backlog -= job->estimate;
        lane->active = NULL;
        lane->running = false;
        job->state = DONE;
        clear_planned(lane, job->source);
        if (job->detached)
            sim_free_job(p, job);
        nmo_platform_cond_broadcast(&p->coord_wake);
    }
    nmo_platform_mutex_unlock(&p->mutex);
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

void sim_wait_done(scheduler_t *p, job_t *job) {
    while (job->state != DONE)
        nmo_platform_cond_wait(&p->coord_wake, &p->mutex);
}

void sim_discard_job(scheduler_t *p, job_t *job) {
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
    sim_free_job(p, job);
}

job_t *sim_new_job(action_t action, run_pool_lane_t *lane, bool observe) {
    job_t *job = calloc(1, sizeof(*job));
    if (!job)
        return NULL;
    job->reply = lane->pool->make_reply();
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

/* An unroot runs after every job already queued on the lane. A failed release
 * retires the lane, whose remaining work then reports worker_retired. */
static bool unroot_lanes(scheduler_t *p, const logical_t *root) {
    job_t *jobs[MAX_WORKERS] = {0};
    for (uint32_t i = 0; i < p->count; ++i) {
        run_pool_lane_t *lane = &p->lanes[i];
        if (lane->exited)
            continue;
        if (!(jobs[i] = sim_new_job(UNROOT, lane, false))) {
            for (uint32_t j = 0; j < i; ++j)
                sim_free_job(p, jobs[j]);
            return false;
        }
        jobs[i]->serial = root->view.serial;
        jobs[i]->detached = true;
    }
    for (uint32_t i = 0; i < p->count; ++i) {
        if (jobs[i]) {
            ++jobs[i]->lane->load;
            sim_enqueue(jobs[i]);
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
    sim_drop(p, old_parent);
}

/* Forget a root that no live node, handle or job reaches. */
static void remove_root(scheduler_t *p, size_t index) {
    logical_t *root = p->roots[index];
    root->root = false;
    root->present = 0;
    --p->root_count;
    memmove(&p->roots[index], &p->roots[index + 1], (p->root_count - index) * sizeof(*p->roots));
    if (p->encoding > index)
        --p->encoding;
    sim_drop(p, root);
}

void sim_retire_roots(scheduler_t *p) {
    /* After a return to an older root, an abandoned newest root holds only its list
     * reference. Removing it lets the live branch install roots of its own. */
    while (p->encoding + 1 < p->root_count && p->roots[p->root_count - 1]->refs == 1) {
        if (!unroot_lanes(p, p->roots[p->root_count - 1]))
            return; /* Retry after the next request. */
        remove_root(p, p->root_count - 1);
    }
    for (size_t k = 0; k + 1 < p->root_count;) {
        logical_t *root = p->roots[k];
        logical_t *next = p->roots[k + 1];
        if (k == p->encoding || root_needed(root, next)) {
            ++k;
            continue;
        }
        if (!unroot_lanes(p, root))
            return;
        splice_out_root(p, root, next);
        remove_root(p, k);
    }
}

/* Every live lane encodes new captures against node. A lane that fails while others
 * succeed is retired so that all remaining lanes share one root chain. If no lane
 * succeeds, the earlier encoding root remains the baseline. */
static const char *rebase_lanes(scheduler_t *p, logical_t *node, bool keep) {
    job_t *jobs[MAX_WORKERS] = {0};
    const char *error = NULL;
    uint32_t succeeded = 0;
    for (uint32_t i = 0; i < p->count && !error; ++i) {
        run_pool_lane_t *lane = &p->lanes[i];
        if (lane->retired)
            continue;
        if (!(jobs[i] = sim_new_job(REBASE, lane, false)) || !sim_retain(node)) {
            sim_free_job(p, jobs[i]);
            jobs[i] = NULL;
            error = "allocation_failed";
            break;
        }
        jobs[i]->source = node;
        jobs[i]->serial = node->view.serial;
        jobs[i]->keep = keep;
        jobs[i]->estimate = run_pool_replay_cost(node, i);
    }
    for (uint32_t i = 0; i < p->count && !error; ++i) {
        if (jobs[i]) {
            ++jobs[i]->lane->load;
            jobs[i]->lane->backlog += jobs[i]->estimate;
            sim_enqueue(jobs[i]);
        }
    }
    const char *failure = error ? error : "worker_retired";
    for (uint32_t i = 0; i < p->count && !error; ++i) {
        if (!jobs[i])
            continue;
        sim_wait_done(p, jobs[i]);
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
        sim_free_job(p, jobs[i]);
    return succeeded ? NULL : failure;
}

/* Return to the closest installed root above node, so that packets on its branch can
 * cross workers again. A strict descendant of the newest root then becomes the next
 * root. On an older branch that waits until nothing needs the roots beyond it. */
const char *sim_rebase(scheduler_t *p, logical_t *node, bool *rebased) {
    if (!p->root_count)
        return "invalid_root";
    logical_t *base = node;
    while (base && !base->root)
        base = base->parent;
    size_t index = 0;
    while (base && p->roots[index] != base)
        ++index;
    if (base && index != p->encoding) {
        const char *error = rebase_lanes(p, base, true);
        if (error)
            return error;
        p->encoding = index;
        sim_retire_roots(p);
    }
    logical_t *newest = p->roots[p->root_count - 1];
    bool moved = base == newest && node != newest;
    if (moved) {
        /* Without other users, every lane releases the current root before capturing. */
        bool keep = root_needed(newest, node);
        if (keep && p->root_count == RUN_POOL_ROOT_LIMIT)
            return "root_limit";
        const char *error = rebase_lanes(p, node, keep);
        if (error)
            return error;
        if (!sim_retain(node))
            return "allocation_failed";
        free((void *)node->view.commands);
        node->view.commands = NULL;
        node->view.count = 0;
        node->command_bytes = 0;
        if (!keep) {
            splice_out_root(p, newest, node);
            remove_root(p, p->root_count - 1);
        }
        node->root = true;
        p->encoding = p->root_count;
        p->roots[p->root_count++] = node;
    }
    sim_retire_roots(p);
    *rebased = moved;
    return NULL;
}

/* Close cancels never-started held work. Already runnable jobs drain in FIFO
 * order before their worlds, local snapshots and temporary files are destroyed. */
bool sim_stop_lanes(scheduler_t *p) {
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
                sim_discard_job(p, job);
        }
    }
    for (size_t b = 0; b < HANDLE_BUCKETS; ++b) {
        while (p->handle_buckets[b]) {
            sim_release_handle(p, &p->handle_buckets[b]);
        }
    }
    while (p->root_count) {
        logical_t *root = p->roots[--p->root_count];
        root->root = false;
        sim_drop(p, root);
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

bool sim_start_lanes(scheduler_t *pool) {
    uint32_t count = pool->count;
    bool ok = true;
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
    return ok;
}

void sim_destroy_lanes(scheduler_t *pool) {
    for (uint32_t i = 0; i < pool->count; ++i) {
        if (pool->lanes[i].wake_init)
            nmo_platform_cond_destroy(&pool->lanes[i].wake);
    }
    nmo_platform_cond_destroy(&pool->coord_wake);
    nmo_platform_mutex_destroy(&pool->mutex);
}
