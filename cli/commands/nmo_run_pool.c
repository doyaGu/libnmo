#include "nmo_run_pool.h"
#ifdef NMO_HAS_CHECKPOINT_PROBE
#include "../../src/platform/platform.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct pool_handle {
    struct pool_handle *next;
    uint32_t id, serial;
    bool marked;
} pool_handle_t;

typedef struct pool {
    run_pool_worker_t *worker;
    pool_handle_t *handles;
    uint32_t issued;
    bool closing, failed;
} pool_t;

static pool_handle_t **find_handle(pool_t *pool, uint64_t id) {
    pool_handle_t **slot = &pool->handles;
    while (*slot && (*slot)->id != id)
        slot = &(*slot)->next;
    return slot;
}

static bool release(pool_t *pool, pool_handle_t **slot) {
    pool_handle_t *handle = *slot;
    uint32_t serial = handle->serial;
    *slot = handle->next;
    free(handle);
    for (handle = pool->handles; handle; handle = handle->next)
        if (handle->serial == serial)
            return true;
    return run_node_drop(pool->worker->store, serial);
}

static bool publish(pool_t *pool, uint32_t source, bool capture, yyjson_mut_doc *doc,
                    yyjson_mut_val *out) {
    if (pool->issued == UINT32_MAX)
        return false;
    pool_handle_t *handle = malloc(sizeof(*handle));
    if (!handle)
        return false;
    uint32_t id = pool->issued + 1;
    bool ok = true;
    if (capture) {
        run_node_metrics_t m;
        ok = run_node_capture(pool->worker->store, &pool->worker->world, id, &m);
        if (ok) {
            size_t bytes = m.host + m.image.engine_bytes + m.image.physics_bytes +
                           m.image.handle_bytes + m.image.wave_bytes + m.image.geometry_bytes +
                           nmo_platform_heap_bytes(handle, sizeof(*handle));
            ok = yyjson_mut_obj_add_uint(doc, out, "bytes", bytes) &&
                 yyjson_mut_obj_add_uint(doc, out, "workspace", m.workspace) &&
                 yyjson_mut_obj_add_uint(doc, out, "geometry_bytes", m.image.geometry_bytes) &&
                 yyjson_mut_obj_add_uint(doc, out, "wave_bytes", m.image.wave_bytes) &&
                 yyjson_mut_obj_add_uint(doc, out, "capture_ns", m.capture_ns);
            if (!ok)
                pool->failed = true;
        }
    }
    if (ok && !yyjson_mut_obj_add_uint(doc, out, "node", id)) {
        pool->failed = true;
        ok = false;
    }
    if (!ok) {
        free(handle);
        return false;
    }
    *handle = (pool_handle_t){pool->handles, id, capture ? id : source, false};
    pool->handles = handle;
    pool->issued = id;
    return true;
}

static const char *release_batch(pool_t *pool, yyjson_val *nodes) {
    if (!yyjson_is_arr(nodes))
        return "missing_node";
    size_t count = yyjson_arr_size(nodes);
    if (!count)
        return NULL;
    pool_handle_t **handles = calloc(count, sizeof(*handles));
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
        pool_handle_t *h = *find_handle(pool, yyjson_get_uint(val));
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
    for (size_t k = 0; k < marked; ++k) {
        pool_handle_t **slot = find_handle(pool, handles[k]->id);
        if (*slot == handles[k] && !release(pool, slot)) {
            pool->failed = true;
            error = "release_failed";
        }
    }
    free(handles);
    return error;
}

static const char *string_value(yyjson_val *v) {
    const char *s = yyjson_get_str(v);
    return s && strlen(s) == yyjson_get_len(v) ? s : NULL;
}

static bool snapshot(pool_t *pool, yyjson_mut_doc *doc, yyjson_mut_val *out, bool observe,
                     bool omit_bodies) {
    if (!observe)
        return true;
    yyjson_mut_val *state = yyjson_mut_obj_add_obj(doc, out, "state");
    if (!state)
        return false;
    run_pool_worker_t *w = pool->worker;
    bool ok;
    if (omit_bodies && w->world.control && w->world.control->bodies) {
        uint32_t saved_bodies = w->world.control->bodies;
        w->world.control->bodies = 0;
        ok = w->snapshot(w->context, &w->world, doc, state);
        w->world.control->bodies = saved_bodies;
    } else {
        ok = w->snapshot(w->context, &w->world, doc, state);
    }
    if (ok && omit_bodies)
        (void)yyjson_mut_obj_remove_key(state, "bodies");
    return ok;
}

static const char *timed_restore(pool_t *pool, uint32_t serial, bool rollback, yyjson_mut_doc *doc,
                                 yyjson_mut_val *out) {
    run_pool_worker_t *worker = pool->worker;
    uint64_t start, end;
    if (!nmo_platform_monotonic_ns(&start)) {
        pool->failed = true;
        return "clock_failed";
    }
    run_restore_result_t result = run_node_restore(worker->store, &worker->world, serial);
    if (result != RUN_RESTORE_COMPLETE) {
        pool->failed = rollback || result == RUN_RESTORE_CLEANUP_FAILED;
        return rollback ? "rollback_failed" : "restore_failed";
    }
    if (!nmo_platform_monotonic_ns(&end)) {
        pool->failed = true;
        return "clock_failed";
    }
    if (!yyjson_mut_obj_add_uint(doc, out, rollback ? "rollback_ns" : "restore_ns", end - start)) {
        pool->failed = true;
        return "allocation_failed";
    }
    return NULL;
}

/* One ordered list of step/steer choices per level. Bound both recursion
 * and the number of snapshots accumulated in a single atomic response. */
enum { TREE_MAX_LEVELS = 32, TREE_MAX_EDGES = 512 };

typedef struct probe_tree {
    pool_t *pool;
    yyjson_mut_doc *doc;
    yyjson_mut_val *results;
    yyjson_val *levels[TREE_MAX_LEVELS];
    size_t depth;
    bool observe, omit_bodies, replay_last, retain;
} probe_tree_t;

/* Enter at parent. Each leaf restores exactly once, to the nearest ancestor
 * with a pending sibling, or to the caller's original node at the very end. */
static const char *visit_tree(probe_tree_t *tree, size_t level, uint32_t parent,
                              uint32_t return_to, const char *prefix) {
    pool_t *pool = tree->pool;
    run_pool_worker_t *w = pool->worker;
    size_t i, count;
    yyjson_val *choice;
    yyjson_arr_foreach(tree->levels[level], i, count, choice) {
        if (i && prefix && w->command(w->context, &w->world, prefix) <= 0)
            return "command_failed";
        const char *line = string_value(choice);
        if (!line || (strncmp(line, "step ", 5) && strncmp(line, "steer ", 6)) ||
            w->command(w->context, &w->world, line) <= 0)
            return "command_failed";
        yyjson_mut_val *entry = yyjson_mut_arr_add_obj(tree->doc, tree->results);
        if (!entry || !snapshot(pool, tree->doc, entry, tree->observe, tree->omit_bodies))
            return "snapshot_failed";
        uint32_t next = i + 1 == count ? return_to : parent;
        const char *error;
        if (tree->retain) {
            /* Dynamic pruning needs a resumable frontier. Like advance, leave
             * the last successful child live until the next request. */
            if (!publish(pool, parent, true, tree->doc, entry))
                return "capture_failed";
            if (i + 1 == count)
                return NULL;
            error = timed_restore(pool, parent, true, tree->doc, entry);
        } else if (level + 1 == tree->depth) {
            error = timed_restore(pool, next, true, tree->doc, entry);
        } else if (yyjson_arr_size(tree->levels[level + 1]) == 1 ||
                   (tree->replay_last && !prefix && level + 2 == tree->depth)) {
            /* A single child never needs to revisit this edge. For a short
             * penultimate command the caller may also choose to repeat it
             * before each subsequent leaf. If an earlier singleton edge was
             * skipped, parent is farther back and replaying line alone would
             * lose that input. Capture the full path in that case. */
            error = visit_tree(tree, level + 1, parent, next, line);
        } else {
            /* No public handles are issued while dispatch owns this request.
             * Reuse one temporary serial per active depth across siblings. */
            uint32_t child = pool->issued + 1 + (uint32_t)level;
            run_node_metrics_t m;
            if (!run_node_capture(w->store, &w->world, child, &m))
                return "capture_failed";
            if (!yyjson_mut_obj_add_uint(tree->doc, entry, "capture_ns", m.capture_ns) ||
                !yyjson_mut_obj_add_uint(tree->doc, entry, "workspace", m.workspace))
                error = "allocation_failed";
            else
                error = visit_tree(tree, level + 1, child, next, NULL);
            if (!run_node_drop(w->store, child)) {
                pool->failed = true;
                return "rollback_failed";
            }
        }
        if (error)
            return error;
    }
    return NULL;
}

static const char *run_tree(pool_t *pool, uint32_t serial, yyjson_val *req,
                            yyjson_mut_doc *doc, yyjson_mut_val *out, bool observe,
                            bool omit_bodies, bool retain) {
    probe_tree_t tree = {.pool = pool, .doc = doc, .observe = observe, .omit_bodies = omit_bodies};
    yyjson_val *levels = yyjson_obj_get(req, "levels");
    tree.replay_last = yyjson_get_bool(yyjson_obj_get(req, "replay_last"));
    tree.depth = yyjson_arr_size(levels);
    tree.retain = retain;
    /* Stop at the first decision boundary. Temporary serials used by
     * deeper probes must never overlap newly published handles. */
    if (retain && (tree.depth != 1 || yyjson_obj_get(req, "replay_last")))
        return "invalid_tree";
    if (!tree.depth || tree.depth > TREE_MAX_LEVELS || tree.depth - 1 > UINT32_MAX - pool->issued)
        return "invalid_tree";
    size_t i, count, width = 1, edges = 0;
    yyjson_val *level;
    yyjson_arr_foreach(levels, i, count, level) {
        size_t choices = yyjson_arr_size(level);
        if (!choices || choices > (TREE_MAX_EDGES - edges) / width)
            return "invalid_tree";
        width *= choices;
        edges += width;
        tree.levels[i] = level;
    }
    tree.results = yyjson_mut_obj_add_arr(doc, out, "results");
    if (!tree.results)
        return "allocation_failed";
    const char *error = timed_restore(pool, serial, false, doc, out);
    if (error)
        return error;
    pool_handle_t *saved = pool->handles;
    uint32_t issued = pool->issued;
    error = visit_tree(&tree, 0, serial, serial, NULL);
    if (error && !pool->failed) {
        const char *rollback = timed_restore(pool, serial, true, doc, out);
        if (rollback)
            return rollback;
        /* No handle escaped this failed atomic request. */
        while (pool->handles != saved) {
            if (!release(pool, &pool->handles)) {
                pool->failed = true;
                return "rollback_failed";
            }
        }
        pool->issued = issued;
    }
    return error;
}

/* Restoring the source on a rejected command also discards its file writes.
 * If that rollback fails, retire the worker before taking another request. */
static const char *dispatch(pool_t *pool, yyjson_val *req, yyjson_mut_doc *doc,
                            yyjson_mut_val *out) {
    const char *op = string_value(yyjson_obj_get(req, "op"));
    yyjson_val *node = yyjson_obj_get(req, "node");
    yyjson_val *commands = yyjson_obj_get(req, "commands");
    yyjson_val *observe = yyjson_obj_get(req, "observe");
    yyjson_val *bodies = yyjson_obj_get(req, "bodies");
    bool want_state = !observe || yyjson_get_bool(observe);
    bool omit_bodies = bodies && !yyjson_get_bool(bodies);
    run_pool_worker_t *w = pool->worker;
    if (!op || (observe && !yyjson_is_bool(observe)) || (bodies && !yyjson_is_bool(bodies)))
        return "invalid_request";
    bool advance = !strcmp(op, "advance"), probe = !strcmp(op, "probe");
    bool clone = !strcmp(op, "clone") || !strcmp(op, "fork");
    bool retain = !strcmp(op, "advance_tree");
    bool tree = retain || !strcmp(op, "probe_tree");
    yyjson_val *replay = yyjson_obj_get(req, "replay_last");
    bool batch_release = !strcmp(op, "release_batch");
    if (!advance && !probe && !tree && !clone && !batch_release && strcmp(op, "restore") &&
        strcmp(op, "release") && strcmp(op, "setup") && strcmp(op, "close") && strcmp(op, "root"))
        return "unknown_operation";
    if ((commands && !advance && !probe) ||
        (yyjson_obj_get(req, "levels") && !tree) ||
        (replay && (!tree || !yyjson_is_bool(replay))) ||
        (bodies && !advance && !probe && !tree && strcmp(op, "restore")) ||
        (yyjson_obj_get(req, "command") && strcmp(op, "setup")) ||
        (yyjson_obj_get(req, "nodes") && !batch_release) ||
        (batch_release && (node || observe)))
        return "invalid_request";
    if (batch_release)
        return release_batch(pool, yyjson_obj_get(req, "nodes"));
    if (!strcmp(op, "close")) {
        if (node)
            return "invalid_request";
        pool->closing = true;
        return NULL;
    }
    if (!strcmp(op, "setup")) {
        if (w->store->root || node || commands)
            return "invalid_setup";
        yyjson_val *cmd = yyjson_obj_get(req, "command");
        if (cmd) {
            const char *line = string_value(cmd);
            if (!line)
                return "invalid_command";
            int result = w->command(w->context, &w->world, line);
            if (result < 0)
                pool->failed = true;
            if (result <= 0)
                return "command_failed";
        }
        return snapshot(pool, doc, out, want_state, false) ? NULL : "snapshot_failed";
    }
    if (!strcmp(op, "root")) {
        if (w->store->root || node || commands)
            return "invalid_root";
        if (!snapshot(pool, doc, out, want_state, false))
            return "snapshot_failed";
        return publish(pool, 0, true, doc, out) ? NULL : "capture_failed";
    }
    if (!yyjson_is_uint(node))
        return "missing_node";
    pool_handle_t **slot = find_handle(pool, yyjson_get_uint(node));
    if (!*slot)
        return "stale_node";
    uint32_t serial = (*slot)->serial;
    if (!strcmp(op, "release")) {
        if (!release(pool, slot)) {
            pool->failed = true;
            return "release_failed";
        }
        return NULL;
    }
    if (clone)
        return publish(pool, serial, false, doc, out) ? NULL : "clone_failed";
    if (tree)
        return run_tree(pool, serial, req, doc, out, want_state, omit_bodies, retain);
    if (advance || probe) {
        if (!yyjson_is_arr(commands) || !yyjson_arr_size(commands))
            return "missing_commands";
    } else if (commands)
        return "invalid_request";
    const char *error = timed_restore(pool, serial, false, doc, out);
    if (error)
        return error;

    bool mutated = false;
    bool sampled = false;
    size_t i, count;
    yyjson_val *cmd;
    yyjson_arr_foreach(commands, i, count, cmd) {
        const char *line = string_value(cmd);
        int status = 0;
        if (run_pool_is_lookahead(probe, count, line) && w->lookahead) {
            sampled = true;
            status = w->lookahead(w->context, &w->world, line + 10, doc, out) ? 1 : -1;
        } else if (line && (!strncmp(line, "step ", 5) || !strncmp(line, "steer ", 6))) {
            status = w->command(w->context, &w->world, line);
        }
        /* A syntax rejection precedes mutation. A failed step may be partial. */
        if (status != 0)
            mutated = true;
        if (status <= 0) {
            error = "command_failed";
            break;
        }
    }
    if (!error && !sampled && !snapshot(pool, doc, out, want_state, omit_bodies))
        error = "snapshot_failed";
    if (!error && advance && !publish(pool, serial, true, doc, out))
        error = "capture_failed";
    if (mutated && (probe || error)) {
        const char *rollback_error = timed_restore(pool, serial, true, doc, out);
        if (rollback_error)
            return rollback_error;
    }
    return error;
}

bool run_pool_serve(run_pool_worker_t *worker) {
    pool_t pool = {.worker = worker};
    while (!pool.closing && !pool.failed) {
        size_t length;
        char *line = run_control_line(&length);
        if (!line) {
            pool.failed = !feof(stdin) || ferror(stdin);
            break;
        }
        yyjson_doc *request = yyjson_read(line, length, 0);
        free(line);
        yyjson_val *req = yyjson_doc_get_root(request), *id = yyjson_obj_get(req, "id");
        yyjson_mut_doc *doc = yyjson_mut_doc_new(NULL);
        yyjson_mut_val *out = yyjson_mut_obj(doc);
        yyjson_mut_doc_set_root(doc, out);
        const char *error =
            out && yyjson_is_uint(id) ? dispatch(&pool, req, doc, out) : "invalid_id";
        /* Only committed results are visible on the wire. */
        if (out && error)
            yyjson_mut_obj_clear(out);
        bool ok = out &&
                  (yyjson_is_uint(id) ? yyjson_mut_obj_add_uint(doc, out, "id", yyjson_get_uint(id))
                                      : yyjson_mut_obj_add_null(doc, out, "id")) &&
                  yyjson_mut_obj_add_bool(doc, out, "ok", !error) &&
                  (!error || yyjson_mut_obj_add_str(doc, out, "error", error));
        char *json = ok ? yyjson_mut_write(doc, 0, NULL) : NULL;
        if (!json || puts(json) < 0 || fflush(stdout) != 0)
            pool.failed = true;
        free(json);
        yyjson_mut_doc_free(doc);
        yyjson_doc_free(request);
    }
    while (pool.handles) {
        pool_handle_t *next = pool.handles->next;
        free(pool.handles);
        pool.handles = next;
    }
    return !pool.failed;
}
#endif
