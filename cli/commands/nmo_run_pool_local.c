#include "nmo_run_pool_local.h"

#ifdef NMO_HAS_CHECKPOINT_PROBE
#include "../../src/platform/platform.h"

#include <stdlib.h>
#include <string.h>

bool run_pool_observation_equal(const run_pool_observation_t *a, const run_pool_observation_t *b) {
    return a && b && a->lo == b->lo && a->hi == b->hi;
}

size_t run_pool_observation_bytes(const run_pool_observation_t *observation) {
    return observation ? nmo_platform_heap_bytes(observation, sizeof(*observation)) : 0;
}

/* node identifies a live logical node to the presence callback only. It stays valid
 * while this entry exists because the scheduler frees a node after every lane forgets it. */
typedef struct cached_node {
    struct cached_node *next, *prev;
    const run_logical_node_t *node;
    uint32_t serial, base; /* base: the root serial the image was encoded against */
    uint64_t bytes;
#ifdef NMO_COW_ENABLED
    uint64_t engine_bytes;
#endif
} cached_node_t;

typedef struct local_root {
    uint32_t serial;
    run_pool_observation_t *observation;
    uint64_t bytes;
} local_root_t;

struct run_pool_local {
    run_pool_worker_t *worker;
    cached_node_t *recent, *oldest;
    run_index_t by_serial;
    size_t capacity;
    local_root_t roots[RUN_POOL_ROOT_LIMIT]; /* oldest first */
    size_t root_count, encoding; /* encoding: index of the root new captures are relative to */
    local_root_t prepared; /* private encoding image of the initial logical root, if any */
    run_pool_presence_fn presence;
    void *presence_context;
    sim_worker_t lane;
    run_pool_local_stats_t stats;
};

run_pool_local_t *run_pool_local_create(run_pool_worker_t *worker, size_t capacity) {
    if (!worker || !worker->digest || !worker->store || worker->store->root || !capacity)
        return NULL;
    run_pool_local_t *local = calloc(1, sizeof(*local));
    if (local) {
        local->worker = worker;
        local->capacity = capacity;
        worker->store->external_history = true;
    }
    return local;
}

bool run_pool_local_retired(const run_pool_local_t *local) {
    return local->lane.retired;
}

static size_t index_bytes(const run_pool_local_t *local) {
    return (local->by_serial.capacity + local->worker->store->by_serial.capacity) *
           sizeof(run_slot_t);
}

void run_pool_local_stats(const run_pool_local_t *local, run_pool_local_stats_t *out) {
    *out = local->stats;
    memcpy(out->elapsed_ns, local->lane.elapsed_ns, sizeof(out->elapsed_ns));
    out->root_bytes += index_bytes(local);
}

void run_pool_local_set_presence(run_pool_local_t *local, run_pool_presence_fn presence,
                                 void *context) {
    local->presence = presence;
    local->presence_context = context;
}

static void report(run_pool_local_t *local, const run_logical_node_t *node, bool present) {
    if (local->presence && node)
        local->presence(local->presence_context, node, present);
}

static local_root_t *find_root(run_pool_local_t *local, uint32_t serial) {
    for (size_t i = 0; i < local->root_count; ++i)
        if (local->roots[i].serial == serial)
            return &local->roots[i];
    return NULL;
}

static uint32_t encoding_root(const run_pool_local_t *local) {
    return local->roots[local->encoding].serial;
}

/* The one full image: packets and local deltas are relative to it. */
static uint32_t encoding_image(const run_pool_local_t *local) {
    return !local->encoding && local->prepared.serial ? local->prepared.serial : encoding_root(local);
}

static cached_node_t *find_cached(run_pool_local_t *local, uint32_t serial) {
    return run_index_get(&local->by_serial, serial);
}

static void unlink_cached(run_pool_local_t *local, cached_node_t *entry) {
    if (entry->prev)
        entry->prev->next = entry->next;
    else
        local->recent = entry->next;
    if (entry->next)
        entry->next->prev = entry->prev;
    else
        local->oldest = entry->prev;
}

static void push_recent(run_pool_local_t *local, cached_node_t *entry) {
    entry->prev = NULL;
    entry->next = local->recent;
    if (entry->next)
        entry->next->prev = entry;
    else
        local->oldest = entry;
    local->recent = entry;
}

static bool drop(run_pool_local_t *local, cached_node_t *entry, bool live) {
    if (live)
        report(local, entry->node, false);
    bool ok = run_node_drop(local->worker->store, entry->serial);
    unlink_cached(local, entry);
    run_index_remove(&local->by_serial, entry->serial);
    local->stats.cache_bytes -= entry->bytes;
    --local->stats.cached_nodes;
    free(entry);
    if (!ok)
        local->lane.retired = true;
    return ok;
}

bool run_pool_local_forget(run_pool_local_t *local, uint32_t serial) {
    cached_node_t *entry = find_cached(local, serial);
    return !entry || drop(local, entry, false);
}

bool run_pool_local_destroy(run_pool_local_t *local) {
    if (!local)
        return true;
    while (local->recent) {
        cached_node_t *entry = local->recent;
        local->recent = entry->next;
        free(entry);
    }
    bool ok = run_node_store_close(local->worker->store);
    for (size_t i = 0; i < local->root_count; ++i)
        free(local->roots[i].observation);
    free(local->prepared.observation);
    free(local->by_serial.slots);
    free(local);
    return ok;
}

/* A successful capture may transiently add one extra entry. Trim after the
 * operation commits so its source remains available if constructing the reply fails. */
static bool trim_cache(run_pool_local_t *local) {
    if (local->stats.cached_nodes <= local->capacity)
        return true;
    ++local->stats.evictions;
    return drop(local, local->oldest, true);
}

static const char *restore(run_pool_local_t *local, uint32_t serial, bool rollback) {
    run_pool_worker_t *w = local->worker;
    run_restore_result_t result = run_node_restore(w->store, &w->world, serial);
    if (result == RUN_RESTORE_COMPLETE)
        return NULL;
    if (rollback || result == RUN_RESTORE_CLEANUP_FAILED)
        local->lane.retired = true;
    return rollback ? "rollback_failed" : "restore_failed";
}

static const char *observe_state(run_pool_local_t *local, yyjson_mut_doc *doc, yyjson_mut_val *out,
                                 bool observe, bool omit_bodies,
                                 run_pool_observation_t **observation) {
    run_pool_worker_t *w = local->worker;
    if (observe) {
        yyjson_mut_val *state = yyjson_mut_obj(doc);
        if (!state)
            return "allocation_failed";
        run_node_world_t view = w->world;
        run_control_t control;
        if (omit_bodies && view.control) {
            control = *view.control;
            control.bodies = 0;
            view.control = &control;
        }
        if (!w->snapshot(w->context, &view, doc, state))
            return "snapshot_failed";
        if (omit_bodies)
            (void)yyjson_mut_obj_remove_key(state, "bodies");
        if (!yyjson_mut_obj_add_val(doc, out, "state", state))
            return "allocation_failed";
    }
    if (observation) {
        run_pool_observation_t proof;
        if (!w->digest(w->context, &w->world, &proof))
            return "snapshot_failed";
        *observation = malloc(sizeof(proof));
        if (!*observation)
            return "allocation_failed";
        **observation = proof;
    }
    return NULL;
}

static const char *verify_state(run_pool_local_t *local, const run_pool_observation_t *expected) {
    run_pool_worker_t *w = local->worker;
    run_pool_observation_t actual;
    if (!w->digest(w->context, &w->world, &actual))
        return "snapshot_failed";
    if (!run_pool_observation_equal(&actual, expected)) {
        local->lane.retired = true;
        return "replay_mismatch";
    }
    return NULL;
}

static uint64_t roots_bytes(const run_pool_local_t *local) {
    uint64_t bytes = nmo_platform_heap_bytes(local, sizeof(*local)) + local->prepared.bytes;
    for (size_t i = 0; i < local->root_count; ++i)
        bytes += local->roots[i].bytes;
    return bytes;
}

static uint64_t node_bytes(const run_node_metrics_t *m) {
    return m->host + m->image.engine_bytes + m->image.physics_bytes + m->image.handle_bytes +
           m->image.wave_bytes + m->image.geometry_bytes;
}

static bool add_metrics(yyjson_mut_doc *doc, yyjson_mut_val *out, const run_node_metrics_t *m,
                        uint64_t bytes) {
    return yyjson_mut_obj_add_uint(doc, out, "bytes", bytes) &&
           yyjson_mut_obj_add_uint(doc, out, "workspace", m->workspace) &&
           yyjson_mut_obj_add_uint(doc, out, "geometry_bytes", m->image.geometry_bytes) &&
           yyjson_mut_obj_add_uint(doc, out, "wave_bytes", m->image.wave_bytes) &&
           yyjson_mut_obj_add_uint(doc, out, "capture_ns", m->capture_ns);
}

const char *run_pool_local_setup(run_pool_local_t *local, const char *command, bool observe,
                                 yyjson_mut_doc *doc, yyjson_mut_val *out) {
    if (local->lane.retired)
        return "worker_retired";
    if (local->root_count)
        return "invalid_setup";
    run_pool_worker_t *w = local->worker;
    if (command) {
        int status = w->command(w->context, &w->world, command);
        if (status < 0)
            local->lane.retired = true;
        if (status <= 0)
            return "command_failed";
    }
    return observe_state(local, doc, out, observe, false, NULL);
}

const char *run_pool_local_root(run_pool_local_t *local, uint32_t serial, bool observe,
                                yyjson_mut_doc *doc, yyjson_mut_val *out,
                                run_pool_observation_t **observation) {
    *observation = NULL;
    if (local->lane.retired)
        return "worker_retired";
    if (local->root_count)
        return "invalid_root";
    run_pool_observation_t *observed = NULL;
    const char *error = observe_state(local, doc, out, observe, false, &observed);
    if (error)
        return error;
    size_t length = sizeof(*observed);
    run_pool_observation_t *copy = malloc(length);
    run_node_metrics_t m;
    run_pool_worker_t *w = local->worker;
    if (!copy || !run_node_capture(w->store, &w->world, serial, &m)) {
        free(observed);
        free(copy);
        return "capture_failed";
    }
    memcpy(copy, observed, length);
    uint64_t bytes = node_bytes(&m) + run_pool_observation_bytes(copy);
    local->roots[local->root_count++] = (local_root_t){serial, copy, bytes};
    local->stats.root_bytes = roots_bytes(local);
    if (!add_metrics(doc, out, &m, local->stats.root_bytes + index_bytes(local))) {
        free(observed);
        local->lane.retired = true;
        return "allocation_failed";
    }
    *observation = observed;
    return NULL;
}

const char *run_pool_local_prepare(run_pool_local_t *local, uint32_t serial, const char *command,
                                   run_pool_observation_t *digest, yyjson_mut_doc *doc,
                                   yyjson_mut_val *out) {
    if (!serial || local->root_count != 1 || local->prepared.serial) return "invalid_root";
    run_pool_worker_t *w = local->worker;
    local_root_t *root = &local->roots[0];
    run_node_metrics_t anchor, original;
    run_pool_observation_t *proof = malloc(sizeof(*proof));
    if (!proof) return "allocation_failed";
    w->store->at_saved_boundary = false;
    int status = w->command(w->context, &w->world, command);
    bool saved = status > 0 && w->digest(w->context, &w->world, digest) &&
                 run_node_rebase(w->store, &w->world, serial, false, &anchor);
    /* Restore host, file branch, engine and providers before accepting work.
     * Re-encode the original search root so only one full image is retained. */
    const char *error = restore(local, root->serial, true);
    if (!error) error = verify_state(local, root->observation);
    if (error) {
        free(proof);
        return error;
    }
    if (!saved || !run_node_drop(w->store, root->serial) ||
        !run_node_capture(w->store, &w->world, root->serial, &original)) {
        free(proof);
        local->lane.retired = true;
        return "capture_failed";
    }
    *proof = *digest;
    local->prepared = (local_root_t){serial, proof, node_bytes(&anchor) + run_pool_observation_bytes(proof)};
    /* Dropping the original full image also drops its platform overlay.
     * Reload its compact replacement once to track the new encoding root. */
    w->store->at_saved_boundary = false;
    error = restore(local, root->serial, true);
    if (error) return error;
    root->bytes = node_bytes(&original) + run_pool_observation_bytes(root->observation);
    local->stats.root_bytes = roots_bytes(local);
    yyjson_mut_val *bytes = yyjson_mut_obj_get(out, "bytes");
    yyjson_mut_val *time = yyjson_mut_obj_get(out, "capture_ns");
    return yyjson_mut_set_uint(bytes, local->stats.root_bytes + index_bytes(local)) &&
           yyjson_mut_set_uint(time, yyjson_mut_get_uint(time) + anchor.capture_ns + original.capture_ns) &&
           yyjson_mut_obj_add_uint(doc, out, "encoding_serial", serial) ? NULL : "allocation_failed";
}

static const char *save_child(run_pool_local_t *local, const run_logical_node_t *node,
                              yyjson_mut_doc *doc, yyjson_mut_val *out) {
    uint32_t serial = node->serial;
    if (!run_index_reserve(&local->by_serial))
        return "allocation_failed";
    cached_node_t *entry = malloc(sizeof(*entry));
    if (!entry)
        return "allocation_failed";
    run_node_metrics_t m;
    run_pool_worker_t *w = local->worker;
#ifdef NMO_COW_ENABLED
    w->store->publishing = out && local->presence;
#endif
    bool captured = run_node_capture(w->store, &w->world, serial, &m);
#ifdef NMO_COW_ENABLED
    w->store->publishing = false;
#endif
    if (!captured) {
        free(entry);
        return "capture_failed";
    }
    uint64_t bytes = node_bytes(&m) + nmo_platform_heap_bytes(entry, sizeof(*entry));
    *entry = (cached_node_t){.node = node, .serial = serial, .base = encoding_root(local),
                             .bytes = bytes};
#ifdef NMO_COW_ENABLED
    entry->engine_bytes = m.image.engine_bytes;
#endif
    run_index_insert(&local->by_serial, serial, entry);
    push_recent(local, entry);
    ++local->stats.cached_nodes;
    local->stats.cache_bytes += bytes;
    if (out && !add_metrics(doc, out, &m, bytes)) {
        if (!drop(local, entry, false))
            return "release_failed";
        return "allocation_failed";
    }
    report(local, node, true);
    return NULL;
}

static const char *execute_commands(run_pool_local_t *local, const char *const *commands,
                                    size_t count, bool *mutated) {
    run_pool_worker_t *w = local->worker;
    for (size_t i = 0; i < count; ++i) {
        const char *line = commands[i];
        if (!line || (strncmp(line, "step ", 5) && strncmp(line, "steer ", 6)))
            return "command_failed";
        int status = w->command(w->context, &w->world, line);
        if (status != 0)
            *mutated = true;
        if (status <= 0)
            return "command_failed";
    }
    return NULL;
}

bool run_pool_local_freeze(run_pool_local_t *local, run_logical_node_t *child, yyjson_mut_val *out) {
    child->deferred = yyjson_mut_get_bool(yyjson_mut_obj_get(out, "deferred"));
#ifdef NMO_COW_ENABLED
    if (!child->parent || !local->worker->store->external_history || child->deferred) return true;
    uint64_t start, end;
    bool timed = nmo_platform_monotonic_ns(&start);
    child->transfer = run_node_freeze(local->worker->store, &local->worker->world,
                                      child->serial, &child->transfer_bytes,
                                      &child->transfer_status);
    if (timed && nmo_platform_monotonic_ns(&end) && end >= start)
        local->stats.freeze_ns += end - start;
    /* A projection has no local engine image. Retire its staging entry
     * immediately. Failed exports always keep their restorable fallback.
     * The packet retains the dynamics and moved host storage. */
    if (!child->transfer) return true;
    cached_node_t *entry = find_cached(local, child->serial);
    if (!entry || (entry->engine_bytes && entry->bytes + child->transfer_bytes <= 176u * 1024u))
        return true;
    uint64_t released = entry->engine_bytes;
    if (!drop(local, entry, true)) return false;
    ++local->stats.evictions;
    yyjson_mut_val *size = yyjson_mut_obj_get(out, "bytes");
    if (size && yyjson_mut_get_uint(size) >= released)
        yyjson_mut_set_uint(size, yyjson_mut_get_uint(size) - released);
#else
    (void)local;
#endif
    return true;
}

static const char *replay_edge(run_pool_local_t *local, const run_logical_node_t *node,
                               bool cache_node, uint32_t rollback_serial) {
    const nmo_engine_t *engine = local->worker->world.engine;
    uint64_t before = nmo_engine_frame(engine);
    bool mutated = false;
    const char *error = execute_commands(local, node->commands, node->count, &mutated);
    local->stats.replayed_frames += nmo_engine_frame(engine) - before;
    if (!error && cache_node)
        error = verify_state(local, node->observation);
    if (!error && cache_node)
        error = save_child(local, node, NULL, NULL);
    if (error && mutated) {
        const char *rollback = restore(local, rollback_serial, true);
        if (rollback)
            return rollback;
    }
    if (!error) {
        ++local->stats.replayed_edges;
        if (cache_node && !trim_cache(local))
            return "release_failed";
    }
    return error;
}

static const char *materialize(run_pool_local_t *local, const run_logical_node_t *source,
                               uint32_t *borrowed_root) {
#ifndef NMO_COW_ENABLED
    (void)borrowed_root;
#endif
    /* Walk from target to its closest local ancestor before executing any commands.
     * An exact hit uses no temporary path allocation. */
    const run_logical_node_t *ancestor = source;
    cached_node_t *hit = find_cached(local, ancestor->serial);
    local_root_t *root = hit ? NULL : find_root(local, ancestor->serial);
    size_t depth = 0;
    while (!hit && !root && ancestor->parent) {
        ++depth;
        ancestor = ancestor->parent;
        hit = find_cached(local, ancestor->serial);
        root = hit ? NULL : find_root(local, ancestor->serial);
    }
    if (!hit && (!root || !run_pool_observation_equal(ancestor->observation,
                                                        root->observation))) {
        local->lane.retired = true;
        return "root_mismatch";
    }
    unsigned reason = source->deferred ? RUN_REPLAY_DEFERRED : RUN_REPLAY_DISABLED;
#ifdef NMO_COW_ENABLED
    if (!source->deferred) reason = source->transfer_status;
    /* Only consider packets closer than the best local hit. Packets are
     * relative to the full encoding root, never to their search parent. */
    const run_logical_node_t *packet = source;
    size_t suffix = 0;
    while (suffix < depth && !packet->transfer) {
        ++suffix;
        packet = packet->parent;
    }
    bool imported = false;
    if (suffix < depth) {
        if (!suffix) reason = RUN_REPLAY_ROOT;
        uint32_t base = encoding_root(local);
        const run_logical_node_t *owner = ancestor;
        while (owner && owner->serial != base) owner = owner->parent;
        local_root_t *boundary = owner ? find_root(local, base) : NULL;
        if (boundary && run_pool_observation_equal(owner->observation, boundary->observation)) {
            base = encoding_image(local);
            const char *error = restore(local, base, false);
            if (error) return error;
            for (; suffix < depth; ++suffix, packet = packet->parent) {
                if (!packet->transfer) continue;
                if (!suffix) reason = RUN_REPLAY_IMPORT;
                if (!run_node_import(local->worker->store, &local->worker->world, base,
                                     packet->transfer)) continue;
                error = verify_state(local, packet->observation);
                if (!error && !suffix && borrowed_root) {
                    ++local->stats.imports;
                    *borrowed_root = base;
                    return NULL;
                }
                if (!error && !suffix) error = save_child(local, source, NULL, NULL);
                if (error) {
                    const char *rollback = restore(local, base, true);
                    return rollback ? rollback : error;
                }
                if (!suffix) {
                    ++local->stats.imports;
                    return trim_cache(local) ? NULL : "release_failed";
                }
                /* Borrow this verified prefix for the lifetime of the job.
                 * Until we save a suffix edge the full local root remains
                 * the rollback point. No extra checkpoint or LRU eviction. */
                ++local->stats.ancestor_imports;
                depth = suffix;
                ancestor = owner;
                imported = true;
                break;
            }
        }
    }
#else
    const bool imported = false;
#endif
    const run_logical_node_t **path = NULL;
    if (depth) {
        if (depth > SIZE_MAX / sizeof(*path) || !(path = malloc(depth * sizeof(*path))))
            return "allocation_failed";
        const run_logical_node_t *node = source;
        for (size_t i = depth; i > 0; --i) {
            path[i - 1] = node;
            node = node->parent;
        }
    }
    const char *error = imported ? NULL : restore(local, ancestor->serial, false);
    if (!error && !imported) {
        if (!depth)
            ++local->stats.local_hits;
        else if (!root)
            ++local->stats.ancestor_hits;
        if (hit && hit != local->recent) {
            unlink_cached(local, hit);
            push_recent(local, hit);
        }
    }
    if (!depth || error) {
        free(path);
        return error;
    }
    /* Attribute the entire replay suffix to the requested snapshot, once. */
    run_replay_stats_t *sample = &local->stats.replay[reason];
    ++sample->requests;
    uint64_t before = local->stats.replayed_frames, start, end;
    bool timed = nmo_platform_monotonic_ns(&start);
    uint32_t last_saved = imported ? encoding_image(local) : ancestor->serial;
    for (size_t i = 0; i < depth && !error; ++i) {
        bool cache_node = (i + 1u == depth) || !run_pool_atomic_load_bool(&path[i]->ephemeral);
        error = replay_edge(local, path[i], cache_node, last_saved);
        if (!error && cache_node)
            last_saved = path[i]->serial;
    }
    sample->frames += local->stats.replayed_frames - before;
    if (timed && nmo_platform_monotonic_ns(&end) && end >= start)
        sample->ns += end - start;
    free(path);
    return error;
}

/* Children encoded against a full root keep its bytes alive. */
static bool drop_encoded_against(run_pool_local_t *local, uint32_t base) {
    bool ok = true;
    for (cached_node_t *entry = local->recent, *next; entry; entry = next) {
        next = entry->next;
        if (entry->base == base)
            ok &= drop(local, entry, true);
    }
    return ok;
}

static void remove_root(run_pool_local_t *local, local_root_t *root) {
    free(root->observation);
    size_t index = (size_t)(root - local->roots);
    memmove(root, root + 1, (local->root_count - index - 1) * sizeof(*root));
    --local->root_count;
    if (local->encoding > index)
        --local->encoding;
}

/* The prepared image serves only the initial root and leaves together with it. */
static bool drop_prepared(run_pool_local_t *local) {
    bool ok = !local->prepared.serial || run_node_drop(local->worker->store, local->prepared.serial);
    free(local->prepared.observation);
    local->prepared = (local_root_t){0};
    return ok;
}

/* Re-encode one root against the full image. A rejected restore leaves it as it
 * was. Once its image has been dropped, a failed capture loses it, which retires
 * the worker. */
static void compact_root(run_pool_local_t *local, local_root_t *root) {
    run_pool_worker_t *w = local->worker;
    run_node_metrics_t m;
    if (local->lane.retired || !root->serial || root->serial == encoding_image(local) ||
        restore(local, root->serial, false))
        return;
    if (!run_node_drop(w->store, root->serial) ||
        !run_node_capture(w->store, &w->world, root->serial, &m)) {
        local->lane.retired = true;
        return;
    }
    root->bytes = node_bytes(&m) + run_pool_observation_bytes(root->observation);
}

/* Only the encoding root keeps a full image. */
static void compact_roots(run_pool_local_t *local) {
    compact_root(local, &local->prepared);
    for (size_t i = 0; i < local->root_count; ++i)
        compact_root(local, &local->roots[i]);
}

/* Give an installed root the full image again. Its earlier packets apply to the new
 * image because it holds the same verified state. Everything cached against the
 * previous root goes, as when a new root is installed. */
static const char *select_root(run_pool_local_t *local, size_t index) {
    if (index == local->encoding)
        return NULL;
    run_pool_worker_t *w = local->worker;
    local_root_t *root = !index && local->prepared.serial ? &local->prepared : &local->roots[index];
    const char *error = restore(local, root->serial, false);
    if (!error)
        error = verify_state(local, root->observation);
    if (error)
        return error;
    run_node_metrics_t m;
    uint32_t previous = encoding_root(local);
    if (!run_node_drop(w->store, root->serial) ||
        !run_node_rebase(w->store, &w->world, root->serial, false, &m)) {
        local->lane.retired = true;
        return "capture_failed";
    }
    root->bytes = node_bytes(&m) + run_pool_observation_bytes(root->observation);
    if (!drop_encoded_against(local, previous))
        local->lane.retired = true;
    local->encoding = index;
    compact_roots(local);
    local->stats.root_bytes = roots_bytes(local);
    return local->lane.retired ? "release_failed" : NULL;
}

const char *run_pool_local_rebase(run_pool_local_t *local, const run_logical_node_t *node,
                                  bool keep_previous, yyjson_mut_doc *doc,
                                  yyjson_mut_val *out) {
    if (local->lane.retired)
        return "worker_retired";
    if (!node || !local->root_count)
        return "missing_node";
    local_root_t *installed = find_root(local, node->serial);
    if (installed)
        return select_root(local, (size_t)(installed - local->roots));
    if (local->encoding + 1 != local->root_count)
        return "invalid_root";
    if (keep_previous && local->root_count == RUN_POOL_ROOT_LIMIT)
        return "root_limit";
    size_t length = sizeof(*node->observation);
    run_pool_observation_t *copy = malloc(length);
    if (!copy)
        return "allocation_failed";
    memcpy(copy, node->observation, length);
    /* A cached hit restores without a replay proof. Check the live state before it
     * becomes the exact restore source for every later capture on this worker. */
    const char *error = materialize(local, node, NULL);
    if (!error)
        error = verify_state(local, node->observation);
    if (error) {
        free(copy);
        return error;
    }
    /* The store keeps one image per serial. The new root replaces the cached child,
     * which leaves the live world at the same verified state. Every cached child is
     * encoded against the current full root, so neither survives a release. */
    local_root_t *previous = &local->roots[local->root_count - 1];
    cached_node_t *entry = find_cached(local, node->serial);
    if ((entry && !drop(local, entry, true)) ||
        (!keep_previous && !drop_encoded_against(local, previous->serial))) {
        free(copy);
        local->lane.retired = true;
        return "release_failed";
    }
    run_node_metrics_t m;
    run_pool_worker_t *w = local->worker;
    if (!run_node_rebase(w->store, &w->world, node->serial, !keep_previous, &m)) {
        free(copy);
        if (!keep_previous)
            local->lane.retired = true; /* No root remains. */
        return keep_previous ? "capture_failed" : "rebase_failed";
    }
    if (keep_previous) {
        if (!drop_encoded_against(local, previous->serial))
            local->lane.retired = true;
    } else {
        if (local->root_count == 1 && local->prepared.serial) {
            /* rebase(release) disposed the prepared image, not the logical root. */
            free(local->prepared.observation);
            local->prepared = (local_root_t){0};
            if (!run_node_drop(w->store, previous->serial))
                local->lane.retired = true;
        }
        remove_root(local, previous);
    }
    uint64_t bytes = node_bytes(&m) + run_pool_observation_bytes(copy);
    local->encoding = local->root_count;
    local->roots[local->root_count++] = (local_root_t){node->serial, copy, bytes};
    compact_roots(local);
    local->stats.root_bytes = roots_bytes(local);
    if (local->lane.retired)
        return "release_failed";
    return add_metrics(doc, out, &m, bytes) ? NULL : "allocation_failed";
}

bool run_pool_local_unroot(run_pool_local_t *local, uint32_t serial) {
    local_root_t *root = find_root(local, serial);
    if (!root || root == &local->roots[local->encoding])
        return root == NULL;
    bool ok = drop_encoded_against(local, serial) &&
              run_node_drop(local->worker->store, serial) &&
              (root != local->roots || drop_prepared(local));
    remove_root(local, root);
    local->stats.root_bytes = roots_bytes(local);
    if (!ok)
        local->lane.retired = true;
    return ok;
}

typedef struct run_rollout {
    run_pool_local_t *local;
    yyjson_mut_doc *doc;
    yyjson_mut_val *out;
    bool observe, omit_bodies, lookahead, advance;
    uint64_t deaths; /* at the source */
} run_rollout_t;

static uint64_t death_count(const run_pool_local_t *local) {
    const run_progress_t *progress = local->worker->world.progress;
    return progress ? progress->gameplay.deaths : 0;
}

static const char *load_source(void *ctx, const void *source, uint32_t *borrowed) {
    run_rollout_t *r = ctx;
    const char *error = materialize(r->local, source, borrowed);
    r->deaths = death_count(r->local);
#ifdef NMO_COW_ENABLED
    if (!error && r->advance && r->local->presence)
        nmo_engine_transfer_begin(r->local->worker->world.engine);
#endif
    return error;
}

static const char *apply_input(void *ctx, const void *input, bool *mutated) {
    run_rollout_t *r = ctx;
    if (!r->lookahead) return execute_commands(r->local, input, 1, mutated);
    run_pool_worker_t *w = r->local->worker;
    *mutated = true;
    const char *command = *(const char *const *)input;
    return w->lookahead(w->context, &w->world, command + 10, r->doc, r->out)
               ? NULL : "command_failed";
}

static const char *observe_output(void *ctx, void *output) {
    run_rollout_t *r = ctx;
    if (r->lookahead) return NULL;
    return observe_state(r->local, r->doc, r->out, r->observe, r->omit_bodies,
                         r->advance ? output : NULL);
}

static const char *capture_output(void *ctx, const void *child) {
    run_rollout_t *r = ctx;
    /* A search almost never continues past a death, so its scheduler gets the
     * observation without an image. The parent edge can still rebuild the node. */
    if (r->local->presence && death_count(r->local) > r->deaths) {
        const run_node_metrics_t none = {0};
        return add_metrics(r->doc, r->out, &none, 0) &&
               yyjson_mut_obj_add_bool(r->doc, r->out, "deferred", true)
                   ? NULL : "allocation_failed";
    }
    return save_child(r->local, child, r->doc, r->out);
}

/* An imported source has no local image. Return to the encoding root it was applied
 * to. Every request materializes its own source, and the next import starts there. */
static const char *rollback_source(void *ctx, const void *snapshot, uint32_t borrowed) {
    const run_logical_node_t *source = snapshot;
    return restore(((run_rollout_t *)ctx)->local, borrowed ? borrowed : source->serial, true);
}

static const char *report_time(void *ctx, sim_phase_t phase, uint64_t ns) {
    run_rollout_t *r = ctx;
    const char *key = phase == SIM_MATERIALIZE ? "restore_ns" : "rollback_ns";
    return yyjson_mut_obj_add_uint(r->doc, r->out, key, ns) ? NULL : "allocation_failed";
}

const char *run_pool_local_execute_ex(run_pool_local_t *local, const char *action,
                                      const run_logical_node_t *source,
                                      const run_logical_node_t *child,
                                      const char *const *commands, size_t count, bool observe,
                                      bool omit_bodies, yyjson_mut_doc *doc, yyjson_mut_val *out,
                                      run_pool_observation_t **observation) {
    *observation = NULL;
    if (local->lane.retired)
        return "worker_retired";
    if (!source || !local->root_count)
        return "missing_node";
    bool advance = !strcmp(action, "advance"), probe = !strcmp(action, "probe");
    if (advance != (child != NULL) || (child && child->parent != source))
        return "invalid_request";
    if (!advance && !probe && strcmp(action, "restore"))
        return "unknown_operation";
    if ((advance || probe) && (!commands || !count))
        return "missing_commands";
    if (!advance && !probe && count)
        return "invalid_request";

    static const sim_ops_t ops = {
        .clock_ns = nmo_platform_monotonic_ns, .materialize = load_source, .apply = apply_input,
        .observe = observe_output, .capture = capture_output, .rollback = rollback_source,
        .report = report_time
    };
    run_pool_observation_t *observed = NULL;
    run_rollout_t r = {
        .local = local, .doc = doc, .out = out, .observe = observe, .omit_bodies = omit_bodies,
        .advance = advance,
        .lookahead = count && run_pool_is_lookahead(probe, count, commands[0]) && local->worker->lookahead
    };
    sim_request_t request = {
        .action = advance ? SIM_ADVANCE : probe ? SIM_PROBE : SIM_RESTORE,
        .source = source, .child = child, .inputs = commands, .count = count,
        .stride = sizeof(*commands), .output = &observed
    };
    const char *error = sim_pool_execute(&local->lane, &ops, &r, &request);
    if (!error && advance && !trim_cache(local))
        error = "release_failed";
    if (error)
        free(observed);
    else
        *observation = observed;
    return error;
}

const char *run_pool_local_execute(run_pool_local_t *local, const char *action,
                                   const run_logical_node_t *source,
                                   const run_logical_node_t *child,
                                   const char *const *commands, size_t count, bool observe,
                                   yyjson_mut_doc *doc, yyjson_mut_val *out,
                                   run_pool_observation_t **observation) {
    return run_pool_local_execute_ex(local, action, source, child, commands, count, observe, false,
                                     doc, out, observation);
}
#endif
