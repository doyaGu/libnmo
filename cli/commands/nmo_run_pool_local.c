#include "nmo_run_pool_local.h"

#ifdef NMO_HAS_CHECKPOINT_PROBE
#include "../../src/platform/platform.h"
#include "../../deps/lz4/lz4.h"

#include <stdlib.h>
#include <string.h>

struct run_pool_observation {
    size_t full_size, stored_size;
    unsigned char bytes[];
};

run_pool_observation_t *run_pool_observation_create(const char *json, size_t length) {
    if (!json || length > SIZE_MAX - sizeof(run_pool_observation_t))
        return NULL;
    /* Compress typical observations on the stack so allocation is exact in one
     * malloc without a subsequent realloc shrink. */
    char stacked[16384];
    if (length >= 64 && length <= sizeof(stacked) && length <= LZ4_MAX_INPUT_SIZE) {
        int packed = LZ4_compress_default(json, stacked, (int)length, (int)length - 1);
        size_t stored = packed > 0 ? (size_t)packed : length;
        run_pool_observation_t *value = malloc(sizeof(*value) + stored);
        if (!value)
            return NULL;
        value->full_size = length;
        value->stored_size = stored;
        memcpy(value->bytes, packed > 0 ? stacked : json, stored);
        return value;
    }
    run_pool_observation_t *value = malloc(sizeof(*value) + length);
    if (!value)
        return NULL;
    value->full_size = length;
    value->stored_size = length;
    /* Every worker uses the same codec, input and capacity. A zero result means
     * that compression cannot fit below the length of the original bytes. */
    int packed = 0;
    if (length >= 64 && length <= LZ4_MAX_INPUT_SIZE)
        packed = LZ4_compress_default(json, (char *)value->bytes, (int)length, (int)length - 1);
    if (packed > 0) {
        value->stored_size = (size_t)packed;
        run_pool_observation_t *exact = realloc(value, sizeof(*value) + value->stored_size);
        if (!exact) {
            free(value);
            return NULL;
        }
        return exact;
    }
    memcpy(value->bytes, json, length);
    return value;
}

bool run_pool_observation_equal(const run_pool_observation_t *a, const run_pool_observation_t *b) {
    return a && b && a->full_size == b->full_size && a->stored_size == b->stored_size &&
           !memcmp(a->bytes, b->bytes, a->stored_size);
}

size_t run_pool_observation_bytes(const run_pool_observation_t *observation) {
    return observation ? nmo_platform_heap_bytes(observation,
                                                sizeof(*observation) + observation->stored_size)
                       : 0;
}

/* node identifies a live logical node to the presence callback only. It stays valid
 * while this entry exists because the scheduler frees a node after every lane forgets it. */
typedef struct cached_node {
    struct cached_node *next;
    const run_logical_node_t *node;
    uint32_t serial, base; /* base: the root serial the image was encoded against */
    uint64_t bytes;
} cached_node_t;

typedef struct local_root {
    uint32_t serial;
    run_pool_observation_t *observation;
    uint64_t bytes;
} local_root_t;

struct run_pool_local {
    run_pool_worker_t *worker;
    cached_node_t *recent;
    size_t capacity;
    local_root_t roots[RUN_POOL_ROOT_LIMIT]; /* oldest first; the last encodes new captures */
    size_t root_count;
    run_pool_presence_fn presence;
    void *presence_context;
    bool retired;
    run_pool_local_stats_t stats;
};

run_pool_local_t *run_pool_local_create(run_pool_worker_t *worker, size_t capacity) {
    if (!worker || !worker->store || worker->store->root || !capacity)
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
    return local->retired;
}

void run_pool_local_stats(const run_pool_local_t *local, run_pool_local_stats_t *out) {
    *out = local->stats;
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
    return local->roots[local->root_count - 1].serial;
}

static cached_node_t **find_cached(run_pool_local_t *local, uint32_t serial) {
    cached_node_t **link = &local->recent;
    while (*link && (*link)->serial != serial)
        link = &(*link)->next;
    return link;
}

static bool drop(run_pool_local_t *local, cached_node_t **link, bool live) {
    cached_node_t *entry = *link;
    if (live)
        report(local, entry->node, false);
    bool ok = run_node_drop(local->worker->store, entry->serial);
    *link = entry->next;
    local->stats.cache_bytes -= entry->bytes;
    --local->stats.cached_nodes;
    free(entry);
    if (!ok)
        local->retired = true;
    return ok;
}

bool run_pool_local_forget(run_pool_local_t *local, uint32_t serial) {
    cached_node_t **link = find_cached(local, serial);
    return !*link || drop(local, link, false);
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
    free(local);
    return ok;
}

/* A successful capture may transiently add one extra entry. Trim after the
 * operation commits so its source remains available if constructing the reply fails. */
static bool trim_cache(run_pool_local_t *local) {
    if (local->stats.cached_nodes <= local->capacity)
        return true;
    cached_node_t **oldest = &local->recent;
    while ((*oldest)->next)
        oldest = &(*oldest)->next;
    ++local->stats.evictions;
    return drop(local, oldest, true);
}

static const char *restore(run_pool_local_t *local, uint32_t serial, bool rollback) {
    run_pool_worker_t *w = local->worker;
    run_restore_result_t result = run_node_restore(w->store, &w->world, serial);
    if (result == RUN_RESTORE_COMPLETE)
        return NULL;
    if (rollback || result == RUN_RESTORE_CLEANUP_FAILED)
        local->retired = true;
    return rollback ? "rollback_failed" : "restore_failed";
}

static const char *build_state(run_pool_local_t *local, yyjson_mut_doc *doc, yyjson_mut_val *out,
                               bool observe, bool omit_bodies,
                               run_pool_observation_t **observation) {
    if (!observe && !observation)
        return NULL;
    yyjson_mut_val *state = yyjson_mut_obj(doc);
    run_pool_worker_t *w = local->worker;
    bool matches_request = true;
    if (!state)
        return "allocation_failed";
    bool ok;
    if (observation && w->full_snapshot) {
        ok = w->full_snapshot(w->context, &w->world, doc, state, &matches_request);
    } else if (omit_bodies && w->world.control && w->world.control->bodies) {
        uint32_t saved_bodies = w->world.control->bodies;
        w->world.control->bodies = 0;
        ok = w->snapshot(w->context, &w->world, doc, state);
        w->world.control->bodies = saved_bodies;
    } else {
        ok = w->snapshot(w->context, &w->world, doc, state);
    }
    if (!ok)
        return "snapshot_failed";
    /* When a full replay-proof observation is stripped in-place for the client
     * reply (keeping "bodies"), pre-serialize "bodies" once so floats are not
     * formatted twice. When omit_bodies is true, "bodies" is removed in O(1). */
    bool can_strip = observe && observation && !matches_request && w->strip_to_request != NULL;
    if (can_strip && !omit_bodies) {
        yyjson_mut_val *bodies = yyjson_mut_obj_get(state, "bodies");
        if (bodies && yyjson_mut_is_arr(bodies)) {
            size_t blen = 0;
            char *bjson = yyjson_mut_val_write(bodies, 0, &blen);
            if (bjson) {
                yyjson_mut_val *raw = yyjson_mut_rawncpy(doc, bjson, blen);
                free(bjson);
                if (!raw || !yyjson_mut_obj_replace(state, yyjson_mut_str(doc, "bodies"), raw))
                    return "allocation_failed";
            }
        }
    }
    if (observation) {
        size_t length;
        char *json = yyjson_mut_val_write(state, 0, &length);
        if (!json)
            return "snapshot_failed";
        *observation = run_pool_observation_create(json, length);
        free(json);
        if (!*observation)
            return "allocation_failed";
    }
    if (observe) {
        yyjson_mut_val *requested = state;
        if (!matches_request) {
            if (can_strip && w->strip_to_request(w->context, &w->world, state)) {
                requested = state;
            } else {
                requested = yyjson_mut_obj(doc);
                bool snap_ok = false;
                if (requested) {
                    if (omit_bodies && w->world.control && w->world.control->bodies) {
                        uint32_t saved_bodies = w->world.control->bodies;
                        w->world.control->bodies = 0;
                        snap_ok = w->snapshot(w->context, &w->world, doc, requested);
                        w->world.control->bodies = saved_bodies;
                    } else {
                        snap_ok = w->snapshot(w->context, &w->world, doc, requested);
                    }
                }
                if (!snap_ok)
                    return "snapshot_failed";
            }
        }
        if (omit_bodies)
            (void)yyjson_mut_obj_remove_key(requested, "bodies");
        if (!yyjson_mut_obj_add_val(doc, out, "state", requested))
            return "allocation_failed";
    }
    return NULL;
}

static const char *observe_state(run_pool_local_t *local, yyjson_mut_doc *doc, yyjson_mut_val *out,
                                 bool observe, bool omit_bodies,
                                 run_pool_observation_t **observation) {
    if (observe || !observation)
        return build_state(local, doc, out, observe, omit_bodies, observation);
    /* A completed asynchronous job may retain its reply until collection. Keep
     * the full temporary observation out of that reply when only its proof is needed. */
    yyjson_mut_doc *temporary = yyjson_mut_doc_new(NULL);
    if (!temporary)
        return "allocation_failed";
    const char *error = build_state(local, temporary, NULL, false, false, observation);
    yyjson_mut_doc_free(temporary);
    return error;
}

static const char *verify_state(run_pool_local_t *local, const run_pool_observation_t *expected) {
    run_pool_observation_t *observed = NULL;
    const char *error = observe_state(local, NULL, NULL, false, false, &observed);
    if (!error && !run_pool_observation_equal(observed, expected)) {
        local->retired = true;
        error = "replay_mismatch";
    }
    free(observed);
    return error;
}

static uint64_t roots_bytes(const run_pool_local_t *local) {
    uint64_t bytes = nmo_platform_heap_bytes(local, sizeof(*local));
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
    if (local->retired)
        return "worker_retired";
    if (local->root_count)
        return "invalid_setup";
    run_pool_worker_t *w = local->worker;
    if (command) {
        int status = w->command(w->context, &w->world, command);
        if (status < 0)
            local->retired = true;
        if (status <= 0)
            return "command_failed";
    }
    return observe_state(local, doc, out, observe, false, NULL);
}

const char *run_pool_local_root(run_pool_local_t *local, uint32_t serial, bool observe,
                                yyjson_mut_doc *doc, yyjson_mut_val *out,
                                run_pool_observation_t **observation) {
    *observation = NULL;
    if (local->retired)
        return "worker_retired";
    if (local->root_count)
        return "invalid_root";
    run_pool_observation_t *observed = NULL;
    const char *error = observe_state(local, doc, out, observe, false, &observed);
    if (error)
        return error;
    size_t length = sizeof(*observed) + observed->stored_size;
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
    if (!add_metrics(doc, out, &m, local->stats.root_bytes)) {
        free(observed);
        local->retired = true;
        return "allocation_failed";
    }
    *observation = observed;
    return NULL;
}

static const char *save_child(run_pool_local_t *local, const run_logical_node_t *node,
                              yyjson_mut_doc *doc, yyjson_mut_val *out) {
    uint32_t serial = node->serial;
    cached_node_t *entry = malloc(sizeof(*entry));
    if (!entry)
        return "allocation_failed";
    run_node_metrics_t m;
    run_pool_worker_t *w = local->worker;
    if (!run_node_capture(w->store, &w->world, serial, &m)) {
        free(entry);
        return "capture_failed";
    }
    uint64_t bytes = node_bytes(&m) + nmo_platform_heap_bytes(entry, sizeof(*entry));
    *entry = (cached_node_t){local->recent, node, serial, encoding_root(local), bytes};
    local->recent = entry;
    ++local->stats.cached_nodes;
    local->stats.cache_bytes += bytes;
    if (out && !add_metrics(doc, out, &m, bytes)) {
        if (!drop(local, &local->recent, false))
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

static const char *materialize(run_pool_local_t *local, const run_logical_node_t *source) {
    /* Walk from target to its closest local ancestor before executing any commands.
     * An exact hit uses no temporary path allocation. */
    const run_logical_node_t *ancestor = source;
    cached_node_t **link = find_cached(local, ancestor->serial);
    local_root_t *root = *link ? NULL : find_root(local, ancestor->serial);
    size_t depth = 0;
    while (!*link && !root && ancestor->parent) {
        ++depth;
        ancestor = ancestor->parent;
        link = find_cached(local, ancestor->serial);
        root = *link ? NULL : find_root(local, ancestor->serial);
    }
    if (!*link && (!root || !run_pool_observation_equal(ancestor->observation,
                                                        root->observation))) {
        local->retired = true;
        return "root_mismatch";
    }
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
    const char *error = restore(local, ancestor->serial, false);
    if (!error) {
        if (!depth)
            ++local->stats.local_hits;
        else if (!root)
            ++local->stats.ancestor_hits;
        if (*link) {
            cached_node_t *entry = *link;
            *link = entry->next;
            entry->next = local->recent;
            local->recent = entry;
        }
    }
    uint32_t last_saved = ancestor->serial;
    for (size_t i = 0; i < depth && !error; ++i) {
        bool cache_node = (i + 1u == depth) || !run_pool_atomic_load_bool(&path[i]->ephemeral);
        error = replay_edge(local, path[i], cache_node, last_saved);
        if (!error && cache_node)
            last_saved = path[i]->serial;
    }
    free(path);
    return error;
}

/* Children encoded against a full root keep its bytes alive. */
static bool drop_encoded_against(run_pool_local_t *local, uint32_t base) {
    bool ok = true;
    for (cached_node_t **link = &local->recent; *link;) {
        if ((*link)->base == base)
            ok &= drop(local, link, true);
        else
            link = &(*link)->next;
    }
    return ok;
}

static void remove_root(run_pool_local_t *local, local_root_t *root) {
    free(root->observation);
    size_t index = (size_t)(root - local->roots);
    memmove(root, root + 1, (local->root_count - index - 1) * sizeof(*root));
    --local->root_count;
}

/* Re-encode each older root against the newest one so that only one full image
 * stays resident. A rejected restore leaves that root as it was. Once its image
 * has been dropped, a failed capture loses it, which retires the worker. */
static void compact_roots(run_pool_local_t *local) {
    run_pool_worker_t *w = local->worker;
    for (size_t i = 0; i + 1 < local->root_count && !local->retired; ++i) {
        local_root_t *root = &local->roots[i];
        run_node_metrics_t m;
        if (restore(local, root->serial, false))
            continue;
        if (!run_node_drop(w->store, root->serial) ||
            !run_node_capture(w->store, &w->world, root->serial, &m)) {
            local->retired = true;
            return;
        }
        root->bytes = node_bytes(&m) + run_pool_observation_bytes(root->observation);
    }
}

const char *run_pool_local_rebase(run_pool_local_t *local, const run_logical_node_t *node,
                                  bool keep_previous, yyjson_mut_doc *doc,
                                  yyjson_mut_val *out) {
    if (local->retired)
        return "worker_retired";
    if (!node || !local->root_count)
        return "missing_node";
    if (find_root(local, node->serial))
        return NULL;
    if (keep_previous && local->root_count == RUN_POOL_ROOT_LIMIT)
        return "root_limit";
    size_t length = sizeof(run_pool_observation_t) + node->observation->stored_size;
    run_pool_observation_t *copy = malloc(length);
    if (!copy)
        return "allocation_failed";
    memcpy(copy, node->observation, length);
    /* A cached hit restores without a replay proof. Check the live state before it
     * becomes the exact restore source for every later capture on this worker. */
    const char *error = materialize(local, node);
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
    cached_node_t **link = find_cached(local, node->serial);
    if ((*link && !drop(local, link, true)) ||
        (!keep_previous && !drop_encoded_against(local, previous->serial))) {
        free(copy);
        local->retired = true;
        return "release_failed";
    }
    run_node_metrics_t m;
    run_pool_worker_t *w = local->worker;
    if (!run_node_rebase(w->store, &w->world, node->serial, !keep_previous, &m)) {
        free(copy);
        if (!keep_previous)
            local->retired = true; /* No root remains. */
        return keep_previous ? "capture_failed" : "rebase_failed";
    }
    if (!keep_previous)
        remove_root(local, previous);
    else if (!drop_encoded_against(local, previous->serial))
        local->retired = true;
    uint64_t bytes = node_bytes(&m) + run_pool_observation_bytes(copy);
    local->roots[local->root_count++] = (local_root_t){node->serial, copy, bytes};
    compact_roots(local);
    local->stats.root_bytes = roots_bytes(local);
    if (local->retired)
        return "release_failed";
    return add_metrics(doc, out, &m, bytes) ? NULL : "allocation_failed";
}

bool run_pool_local_unroot(run_pool_local_t *local, uint32_t serial) {
    local_root_t *root = find_root(local, serial);
    if (!root || root == &local->roots[local->root_count - 1])
        return root == NULL;
    bool ok = drop_encoded_against(local, serial) &&
              run_node_drop(local->worker->store, serial);
    remove_root(local, root);
    local->stats.root_bytes = roots_bytes(local);
    if (!ok)
        local->retired = true;
    return ok;
}

static const char *elapsed(yyjson_mut_doc *doc, yyjson_mut_val *out, const char *key,
                           uint64_t start) {
    uint64_t end;
    if (!nmo_platform_monotonic_ns(&end) || end < start)
        return "clock_failed";
    return yyjson_mut_obj_add_uint(doc, out, key, end - start) ? NULL : "allocation_failed";
}

const char *run_pool_local_execute_ex(run_pool_local_t *local, const char *action,
                                      const run_logical_node_t *source,
                                      const run_logical_node_t *child,
                                      const char *const *commands, size_t count, bool observe,
                                      bool omit_bodies, yyjson_mut_doc *doc, yyjson_mut_val *out,
                                      run_pool_observation_t **observation) {
    *observation = NULL;
    if (local->retired)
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

    uint64_t start;
    if (!nmo_platform_monotonic_ns(&start))
        return "clock_failed";
    const char *error = materialize(local, source);
    if (error)
        return error;
    error = elapsed(doc, out, "restore_ns", start);
    if (error)
        return error;
    bool mutated = false;
    run_pool_observation_t *observed = NULL;
    run_pool_worker_t *w = local->worker;
    if (count && run_pool_is_lookahead(probe, count, commands[0]) && w->lookahead) {
        mutated = true;
        if (!w->lookahead(w->context, &w->world, commands[0] + 10, doc, out))
            error = "command_failed";
    } else {
        error = execute_commands(local, commands, count, &mutated);
        if (!error)
            error = observe_state(local, doc, out, observe, omit_bodies,
                                  advance ? &observed : NULL);
    }
    if (!error && advance)
        error = save_child(local, child, doc, out);
    if (mutated && (probe || error)) {
        /* A clock failure still requires rollback of speculative world and file effects. */
        bool timed = nmo_platform_monotonic_ns(&start);
        const char *rollback = restore(local, source->serial, true);
        if (rollback)
            error = rollback;
        else if (!error)
            error = timed ? elapsed(doc, out, "rollback_ns", start) : "clock_failed";
    }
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
