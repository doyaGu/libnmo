#include "nmo_run_checkpoint.h"
#include <stdlib.h>
#include <string.h>

void run_free_route(run_route_t *route) {
    for (long i = 0; route->waits != NULL && i < route->count; i++) {
        free(route->waits[i]);
    }
    free(route->waits);
    free(route->wait_at);
    free(route->points);
    *route = (run_route_t){0};
}

#ifdef NMO_HAS_CHECKPOINT_PROBE
#include "../nmo_run_file_branch.h"
#include "engine/nmo_engine.h"
#include "../../src/platform/platform.h"
#include <errno.h>
#include <limits.h>
#include <stdio.h>

/* A worker may drop an intermediate image while a descendant still needs the
 * original command chain. Only the small immutable edges retain one another. */
typedef struct run_edge {
    struct run_edge *parent;
    size_t references;
    uint32_t serial;
    char commands[];
} run_edge_t;

typedef struct run_node {
    struct run_node *previous, *next;
    run_edge_t *edge;
    nmo_engine_checkpoint_t *image;
#ifdef NMO_COW_ENABLED
    run_node_transfer_t *pending;
    size_t pending_bytes;
    nmo_engine_transfer_status_t status;
    bool projected;
#endif
    nmo_run_file_branch_t *files;
    run_progress_t progress;
    run_steer_t steer;
    run_control_t control;
    bool has_camera;
    float camera[16];
} run_node_t;

static void *copy_array(const void *source, size_t count, size_t unit, size_t *bytes) {
    if (!source || !count || count > SIZE_MAX / unit)
        return NULL;
    size_t length = count * unit;
    void *copy = malloc(length);
    if (copy) {
        memcpy(copy, source, length);
        if (bytes)
            *bytes += nmo_platform_heap_bytes(copy, length);
    }
    return copy;
}

static void release_host(run_steer_t *steer, run_progress_t *progress) {
    run_free_route(&steer->route);
    free(steer->ids);
    free(progress->unknown);
}

/* All allocations are staged before either live region changes. */
static bool copy_host(run_steer_t *dst, run_progress_t *progress, const run_steer_t *src,
                      const run_progress_t *from, size_t *bytes) {
    *dst = *src;
    *progress = *from;
    progress->unknown_capacity = from->unknown_count;
    progress->unknown =
        copy_array(from->unknown, from->unknown_count, sizeof(*from->unknown), bytes);
    dst->ids = copy_array(src->ids, src->id_count, sizeof(*src->ids), bytes);
    const run_route_t *route = &src->route;
    size_t count = (size_t)route->count;
    dst->route.points = copy_array(route->points, count, 4 * sizeof(float), bytes);
    dst->route.wait_at = copy_array(route->wait_at, count, 3 * sizeof(float), bytes);
    dst->route.waits = route->waits ? calloc(count, sizeof(char *)) : NULL;
    if ((from->unknown_count && !progress->unknown) || (src->ids && !dst->ids) ||
        (route->points && !dst->route.points) || (route->wait_at && !dst->route.wait_at) ||
        (route->waits && !dst->route.waits))
        return false;
    if (route->waits) {
        if (bytes)
            *bytes += nmo_platform_heap_bytes(dst->route.waits, count * sizeof(char *));
        for (size_t i = 0; i < count; ++i) {
            if (!route->waits[i])
                continue;
            dst->route.waits[i] =
                copy_array(route->waits[i], strlen(route->waits[i]) + 1, 1, bytes);
            if (!dst->route.waits[i])
                return false;
        }
    }
    return true;
}

#ifdef NMO_COW_ENABLED
#include "engine/nmo_engine_checkpoint_provider.h"
#ifdef NMO_HAS_PHYSICS_IVP
#include "engine/nmo_physics_ivp.h"
#endif

struct run_node_transfer {
    nmo_engine_transfer_t *engine;
    run_control_t control;
    run_progress_t progress;
    run_steer_t steer;
    bool has_camera;
    float camera[16];
};

void run_node_transfer_free(run_node_transfer_t *t) {
    if (!t) return;
    release_host(&t->steer, &t->progress);
    nmo_engine_transfer_release(t->engine);
    free(t);
}

run_node_transfer_t *run_node_freeze(run_node_store_t *store, run_node_world_t *world,
                                     uint32_t serial, size_t *bytes,
                                     nmo_engine_transfer_status_t *status) {
    *status = NMO_ENGINE_TRANSFER_BOUNDARY;
    run_node_t *node = store->current, *root = store->root;
    if (!store->at_saved_boundary || !node || !root || root == node ||
        node->edge->serial != serial ||
        !nmo_run_same_edits(root->files, node->files)) return NULL;
    if (node->projected) {
        /* Successful publication consumes this staging node. Route and
         * progress storage was copied once at the capture boundary. */
        *status = node->status;
        run_node_transfer_t *t = node->pending;
        if (!t) return NULL;
        node->pending = NULL;
        t->control = node->control;
        t->steer = node->steer;
        t->steer.objects = NULL;
        t->progress = node->progress;
        memset(&node->steer, 0, sizeof(node->steer));
        memset(&node->progress, 0, sizeof(node->progress));
        t->has_camera = node->has_camera;
        if (t->has_camera) memcpy(t->camera, node->camera, sizeof(t->camera));
        *bytes = sizeof(*t) + node->pending_bytes;
        return t;
    }
    const nmo_engine_transfer_codec_t *codec = NULL;
#ifdef NMO_HAS_PHYSICS_IVP
    codec = nmo_physics_ivp_transfer_codec();
#endif
    size_t size;
    nmo_engine_transfer_t *engine = nmo_engine_transfer_capture_saved_ex(
        world->engine, node->image, root->edge->serial, codec, &size, status);
    if (!engine) return NULL;
    *status = NMO_ENGINE_TRANSFER_STORAGE;
    run_node_transfer_t *t = calloc(1, sizeof(*t));
    if (!t) {
        nmo_engine_transfer_release(engine);
        return NULL;
    }
    t->engine = engine;
    t->control = node->control;
    if (!copy_host(&t->steer, &t->progress, &node->steer, &node->progress, &size)) {
        run_node_transfer_free(t);
        return NULL;
    }
    /* The immutable object list comes from the receiving worker's launch
     * options. The packet owns all route, wait string and lookup arrays. */
    t->steer.objects = NULL;
    t->has_camera = node->has_camera;
    if (t->has_camera) memcpy(t->camera, node->camera, sizeof(t->camera));
    *status = NMO_ENGINE_TRANSFER_OK;
    *bytes = sizeof(*t) + size;
    return t;
}

bool run_node_import(run_node_store_t *store, run_node_world_t *world, uint32_t serial,
                     const run_node_transfer_t *t) {
    const run_node_t *root = store->root;
    if (!t || !root || root != store->current || !store->at_saved_boundary ||
        serial != root->edge->serial) return false;
    run_steer_t steer;
    run_progress_t progress;
    if (!copy_host(&steer, &progress, &t->steer, &t->progress, NULL) ||
        !nmo_engine_transfer_apply_saved_root(world->engine, root->image, serial, t->engine)) {
        release_host(&steer, &progress);
        return false;
    }
    steer.objects = root->steer.objects;
    release_host(world->steer, world->progress);
    *world->steer = steer;
    store->at_saved_boundary = false;
    *world->control = t->control;
    *world->progress = progress;
    world->has_camera = t->has_camera;
    if (t->has_camera) memcpy(world->camera, t->camera, sizeof(t->camera));
    return true;
}
#endif

/* Preserve accepted inputs on the actual search edge. Restoring any node starts
 * a fresh edge, including when it is an already-expanded sibling. */
bool run_node_record_input(run_node_store_t *store, const char *line) {
    if (store->external_history)
        return true;
    if (!store->root)
        return true;
    size_t n = strlen(line);
    if (store->command_bytes > SIZE_MAX - 2 || n > SIZE_MAX - 2 - store->command_bytes)
        return false;
    size_t size = store->command_bytes + n + (store->command_bytes != 0);
    char *next = realloc(store->commands, size + 1);
    if (!next)
        return false;
    if (store->command_bytes)
        next[store->command_bytes++] = '\n';
    memcpy(next + store->command_bytes, line, n + 1);
    store->commands = next;
    store->command_bytes = size;
    return true;
}

static void clear_commands(run_node_store_t *store) {
    free(store->commands);
    store->commands = NULL;
    store->command_bytes = 0;
}

static run_node_t *lookup(const run_node_store_t *store, uint32_t serial) {
    return run_index_get(&store->by_serial, serial);
}

static void unlink_node(run_node_store_t *store, run_node_t *node) {
    run_index_remove(&store->by_serial, node->edge->serial);
    if (node->next)
        node->next->previous = node->previous;
    else
        store->latest = node->previous;
    if (node->previous)
        node->previous->next = node->next;
}

static bool dispose(run_node_t *node) {
    bool ok = nmo_run_file_branch_close(node->files);
    release_host(&node->steer, &node->progress);
#ifdef NMO_COW_ENABLED
    run_node_transfer_free(node->pending);
#endif
    nmo_engine_checkpoint_destroy(node->image);
    run_edge_t *edge = node->edge;
    while (edge && --edge->references == 0) {
        run_edge_t *parent = edge->parent;
        free(edge);
        edge = parent;
    }
    free(node);
    return ok;
}

bool run_node_store_close(run_node_store_t *store) {
    bool ok = true;
#ifdef NMO_COW_ENABLED
    nmo_engine_checkpoint_destroy(store->undo);
#endif
    while (store->latest) {
        run_node_t *node = store->latest;
        store->latest = node->previous;
        if (!dispose(node))
            ok = false;
    }
    clear_commands(store);
    free(store->by_serial.slots);
    *store = (run_node_store_t){0};
    return ok;
}

static bool capture(run_node_store_t *store, run_node_world_t *world, uint32_t serial,
                    bool root, run_node_metrics_t *metrics) {
    const char *commands = store->commands ? store->commands : "";
    uint64_t start, end;
    if (!nmo_platform_monotonic_ns(&start) || lookup(store, serial))
        return false;
    size_t old_capacity = store->by_serial.capacity;
    if (!run_index_reserve(&store->by_serial))
        return false;
    size_t length = strlen(commands) + 1;
    run_edge_t *parent = store->current && !store->external_history ? store->current->edge : NULL;
    if (length > SIZE_MAX - sizeof(run_edge_t) || (parent && parent->references == SIZE_MAX))
        return false;
    run_node_t *node = calloc(1, sizeof(*node));
    if (!node)
        return false;
    node->edge = malloc(sizeof(*node->edge) + length);
    if (!node->edge)
        goto fail;
    *node->edge = (run_edge_t){.parent = parent, .references = 1, .serial = serial};
    if (parent)
        ++parent->references;
    memcpy(node->edge->commands, commands, length);
    size_t host_bytes = nmo_platform_heap_bytes(node, sizeof(*node)) +
                        nmo_platform_heap_bytes(node->edge, sizeof(*node->edge) + length);
    node->control = *world->control;
    node->has_camera = world->has_camera;
    if (node->has_camera)
        memcpy(node->camera, world->camera, sizeof(node->camera));
    if (!copy_host(&node->steer, &node->progress, world->steer, world->progress, &host_bytes))
        goto fail;
    nmo_status_t status = NMO_OK;
    bool portable = false;
    nmo_engine_checkpoint_stats_t projected = {0};
#ifdef NMO_COW_ENABLED
    nmo_engine_checkpoint_destroy(store->undo);
    store->undo = NULL;
    if (!store->current) store->at_saved_boundary = false;
    if (!root && store->publishing && store->external_history &&
        nmo_run_same_edits(store->root->files, world->files->branch)) {
        node->projected = true;
        node->status = NMO_ENGINE_TRANSFER_STORAGE;
        node->pending = calloc(1, sizeof(*node->pending));
        if (node->pending) {
            const nmo_engine_transfer_codec_t *codec = NULL;
#ifdef NMO_HAS_PHYSICS_IVP
            codec = nmo_physics_ivp_transfer_codec();
#endif
            node->pending->engine = nmo_engine_transfer_publish(
                world->engine, store->root->image, store->root->edge->serial, codec,
                &node->pending_bytes, &node->status, &projected, &node->image);
            if (!node->pending->engine) {
                free(node->pending);
                node->pending = NULL;
            }
        }
    }
    portable = node->pending != NULL;
#endif
    if (!root) {
        if (!portable)
            status = nmo_engine_checkpoint_capture_relative(world->engine, store->root->image,
                                                             &node->image);
#ifdef NMO_COW_ENABLED
    } else if (!store->external_history) {
        status = nmo_engine_checkpoint_capture_local_root(
            world->engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &node->image);
#endif
    } else {
        status = nmo_engine_checkpoint_capture_sector_root(
            world->engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &node->image);
    }
    if (status != NMO_OK)
        goto fail;
    nmo_run_file_branch_t *live = nmo_run_file_branch_create(world->files->branch);
    if (!live)
        goto fail;
    node->files = nmo_run_files_exchange_branch(world->files, live);
    run_index_insert(&store->by_serial, serial, node);
    node->previous = store->latest;
    if (node->previous)
        node->previous->next = node;
    store->latest = store->current = node;
    store->at_saved_boundary = true;
    if (root)
        store->root = node;
    clear_commands(store);
    if (!nmo_platform_monotonic_ns(&end))
        end = start;
    host_bytes += nmo_run_file_branch_bytes(node->files);
    /* The pool accounts for the live table separately, even after eviction.
     * The single-stream protocol reports incremental capture bytes. */
    if (!store->external_history)
        host_bytes += (store->by_serial.capacity - old_capacity) * sizeof(run_slot_t);
    if (node == store->root)
        host_bytes += sizeof(*store);
    *metrics =
        (run_node_metrics_t){.root = store->root->edge->serial,
                             .has_parent = parent != NULL,
                             .parent = parent ? parent->serial : 0,
                             .input = length - 1,
                             .host = host_bytes,
                             .image = portable ? projected : nmo_engine_checkpoint_stats(node->image),
                             .workspace = nmo_engine_checkpoint_workspace_bytes(world->engine) +
                                 (portable ? nmo_engine_checkpoint_stats(node->image).engine_bytes : 0),
                             .capture_ns = end - start};
    return true;
fail:
    dispose(node);
    return false;
}

bool run_node_capture(run_node_store_t *store, run_node_world_t *world, uint32_t serial,
                      run_node_metrics_t *metrics) {
    return capture(store, world, serial, !store->root, metrics);
}

bool run_node_rebase(run_node_store_t *store, run_node_world_t *world, uint32_t serial,
                     bool release, run_node_metrics_t *metrics) {
    run_node_t *old = store->root;
    if (!old || !store->external_history)
        return false;
    if (release) {
        unlink_node(store, old);
        if (store->current == old) {
            store->current = NULL;
            store->at_saved_boundary = false;
        }
        store->root = NULL;
        if (!dispose(old))
            return false;
    }
    return capture(store, world, serial, true, metrics);
}

bool run_node_drop(run_node_store_t *store, uint32_t serial) {
    run_node_t *node = lookup(store, serial);
    if (!node)
        return false;
    if (node == store->root)
        return true; /* pinned by the sector */
    if (node == store->current) {
        store->current = NULL;
#ifdef NMO_COW_ENABLED
        if (store->at_saved_boundary && node->projected && node->status == NMO_ENGINE_TRANSFER_OK) {
            store->undo = node->image;
            node->image = NULL;
        } else
#endif
            store->at_saved_boundary = false;
    }
    unlink_node(store, node);
    return dispose(node);
}

static run_restore_result_t restore(run_node_store_t *store, run_node_world_t *world,
                                    uint32_t serial, nmo_engine_checkpoint_timings_t *times) {
    run_node_t *node = lookup(store, serial);
    if (!node || !node->image)
        return RUN_RESTORE_REJECTED;
    run_steer_t steer;
    run_progress_t progress;
    nmo_run_file_branch_t *next = nmo_run_file_branch_create(node->files);
    if (!next)
        return RUN_RESTORE_REJECTED;
    const nmo_engine_checkpoint_t *source = NULL;
    if (store->at_saved_boundary) {
        if (store->current) source = store->current->image;
#ifdef NMO_COW_ENABLED
        else source = store->undo;
#endif
    }
    if (!copy_host(&steer, &progress, &node->steer, &node->progress, NULL) ||
        nmo_engine_checkpoint_restore_timed(world->engine, node->image, source, times) != NMO_OK) {
        release_host(&steer, &progress);
        nmo_run_file_branch_close(next);
        return RUN_RESTORE_REJECTED;
    }
#ifdef NMO_COW_ENABLED
    nmo_engine_checkpoint_destroy(store->undo);
    store->undo = NULL;
#endif
    release_host(world->steer, world->progress);
    *world->steer = steer;
    *world->control = node->control;
    *world->progress = progress;
    world->has_camera = node->has_camera;
    if (world->has_camera)
        memcpy(world->camera, node->camera, sizeof(node->camera));
    store->current = node;
    store->at_saved_boundary = true;
    clear_commands(store);
    return nmo_run_file_branch_close(nmo_run_files_exchange_branch(world->files, next))
               ? RUN_RESTORE_COMPLETE
               : RUN_RESTORE_CLEANUP_FAILED;
}

run_restore_result_t run_node_restore(run_node_store_t *store, run_node_world_t *world,
                                      uint32_t serial) {
    /* Both pool modes invalidate this boundary before executing commands, even
     * when no frame advances. Input history ownership is independent of that.
     * Single-stream load/bench/profile still perform the requested restore. */
    if (store->at_saved_boundary && store->current && store->current->edge->serial == serial)
        return RUN_RESTORE_COMPLETE;
    return restore(store, world, serial, NULL);
}

static bool read_serial(const char **cursor, uint32_t *serial) {
    const char *p = *cursor;
    while (*p == ' ')
        ++p;
    if (*p < '0' || *p > '9')
        return false;
    if (!nmo_run_frame_number(&p, serial) || (*p && *p != ' '))
        return false;
    *cursor = p;
    return true;
}

bool run_node_command(run_node_store_t *store, run_node_world_t *world, const char *command) {
    uint32_t id;
    if (!strncmp(command, "save ", 5)) {
        command += 5;
        run_node_metrics_t m;
        if (!read_serial(&command, &id) || *command || !run_node_capture(store, world, id, &m))
            return false;
        printf("{\"root_serial\":%u,\"parent_serial\":", m.root);
        if (m.has_parent)
            printf("%u", m.parent);
        else
            fputs("null", stdout);
        printf(",\"input_bytes\":%zu,\"engine\":%zu,\"physics\":%zu,\"handle\":%zu,\"host\":%zu,"
               "\"waves\":%zu,\"geometry\":%zu,\"raw_engine\":%zu,\"raw_physics\":%zu,"
               "\"workspace\":%zu,\"capture_ns\":%llu}\n",
               m.input, m.image.engine_bytes, m.image.physics_bytes, m.image.handle_bytes, m.host,
               m.image.wave_bytes, m.image.geometry_bytes, m.image.engine_raw_bytes,
               m.image.physics_raw_bytes, m.workspace, (unsigned long long)m.capture_ns);
        return true;
    }
    if (!strncmp(command, "load ", 5)) {
        command += 5;
        return read_serial(&command, &id) && !*command &&
               restore(store, world, id, NULL) == RUN_RESTORE_COMPLETE;
    }
    if (!strcmp(command, "verify"))
        return store->current &&
               nmo_engine_checkpoint_matches(world->engine, store->current->image);
    if (!strncmp(command, "profile ", 8)) {
        command += 8;
        nmo_engine_checkpoint_timings_t times = {0};
        uint64_t start, end;
        if (!read_serial(&command, &id) || *command || !nmo_platform_monotonic_ns(&start) ||
            restore(store, world, id, &times) != RUN_RESTORE_COMPLETE ||
            !nmo_platform_monotonic_ns(&end) || !times.available || end < start)
            return false;
        /* The three consecutive inner intervals telescope to one uint64_t duration. */
        uint64_t engine_ns = times.prepare_ns + times.physics_ns + times.commit_ns;
        if (engine_ns > end - start)
            return false;
        printf("{\"engine_prepare\":%llu,\"physics_restore\":%llu,\"engine_commit\":%llu,\"host_"
               "restore\":%llu,\"workspace_bytes\":%zu}\n",
               (unsigned long long)times.prepare_ns, (unsigned long long)times.physics_ns,
               (unsigned long long)times.commit_ns,
               (unsigned long long)(end - start - engine_ns),
               nmo_engine_checkpoint_workspace_bytes(world->engine));
        return true;
    }
    if (strncmp(command, "bench ", 6))
        return false;
    command += 6;
    const char *cursor = command;
    size_t count = 0;
    while (*cursor) {
        if (!read_serial(&cursor, &id))
            return false;
        ++count;
    }
    if (!count || count > SIZE_MAX / sizeof(uint64_t))
        return false;
    uint64_t *samples = malloc(count * sizeof(*samples));
    if (!samples)
        return false;
    for (size_t i = 0; i < count; ++i) {
        uint64_t start, end;
        if (!read_serial(&command, &id) || !nmo_platform_monotonic_ns(&start) ||
            restore(store, world, id, NULL) != RUN_RESTORE_COMPLETE ||
            !nmo_platform_monotonic_ns(&end)) {
            free(samples);
            return false;
        }
        samples[i] = end - start;
    }
    fputs("{\"restore_ns\":[", stdout);
    for (size_t i = 0; i < count; ++i) {
        printf("%s%llu", i ? "," : "", (unsigned long long)samples[i]);
    }
    puts("]}");
    free(samples);
    return true;
}
#endif
