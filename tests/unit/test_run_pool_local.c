#include "test_framework.h"
#include "../../cli/commands/nmo_run_pool_local.h"
#include "../../src/platform/platform.h"

/* This backend makes the frame, canonical observation and injected rollback failure
 * directly observable, independently of engine timing and installed game assets. */
struct nmo_engine {
    uint64_t frame;
    unsigned hidden_physics;
    run_progress_t progress;
    bool reject_restore, reject_capture;
#ifdef NMO_COW_ENABLED
    run_node_transfer_t *packet;
    size_t image_bytes, begins;
#endif
};

struct run_node {
    struct run_node *next;
    uint32_t serial;
    uint64_t frame;
};

uint64_t nmo_engine_frame(const nmo_engine_t *engine) {
    return engine->frame;
}

bool nmo_platform_monotonic_ns(uint64_t *out) {
    static uint64_t tick;
    *out = ++tick;
    return true;
}

size_t nmo_platform_heap_bytes(const void *ptr, size_t size) {
    return ptr ? size : 0;
}

bool run_node_capture(run_node_store_t *store, run_node_world_t *world, uint32_t serial,
                      run_node_metrics_t *out) {
    struct run_node *node = world->engine->reject_capture ? NULL : malloc(sizeof(*node));
    if (!node)
        return false;
    *node = (struct run_node){store->latest, serial, world->engine->frame};
    store->latest = node;
    if (!store->root)
        store->root = node;
    *out = (run_node_metrics_t){.host = sizeof(*node), .capture_ns = 1};
#ifdef NMO_COW_ENABLED
    out->image.engine_bytes = world->engine->image_bytes;
#endif
    return true;
}

bool run_node_rebase(run_node_store_t *store, run_node_world_t *world, uint32_t serial,
                     bool release, run_node_metrics_t *out) {
    if (release) {
        struct run_node **link = &store->latest;
        while (*link != store->root)
            link = &(*link)->next;
        *link = store->root->next;
        free(store->root);
        store->root = NULL;
    }
    struct run_node *previous = store->root;
    store->root = NULL;
    if (run_node_capture(store, world, serial, out))
        return true;
    store->root = previous;
    return false;
}

run_restore_result_t run_node_restore(run_node_store_t *store, run_node_world_t *world,
                                      uint32_t serial) {
    for (struct run_node *n = store->latest; n; n = n->next) {
        if (n->serial == serial && !world->engine->reject_restore) {
            world->engine->frame = n->frame;
            return RUN_RESTORE_COMPLETE;
        }
    }
    return RUN_RESTORE_REJECTED;
}

bool run_node_drop(run_node_store_t *store, uint32_t serial) {
    struct run_node **link = &store->latest;
    while (*link && (*link)->serial != serial)
        link = &(*link)->next;
    if (!*link || *link == store->root)
        return false;
    struct run_node *node = *link;
    *link = node->next;
    free(node);
    return true;
}

bool run_node_store_close(run_node_store_t *store) {
    while (store->latest) {
        struct run_node *n = store->latest;
        store->latest = n->next;
        free(n);
    }
    *store = (run_node_store_t){0};
    return true;
}

static int command(void *ctx, run_node_world_t *world, const char *line) {
    (void)ctx;
    if (!strcmp(line, "step 2 0"))
        world->engine->frame += 2;
    else if (!strcmp(line, "step 3 1"))
        world->engine->frame += 3;
    else if (!strcmp(line, "step 4 0")) {
        world->engine->frame += 4;
        ++world->progress->gameplay.deaths;
    } else if (!strcmp(line, "step fail-rollback")) {
        ++world->engine->frame;
        world->engine->reject_restore = true;
        return -1;
    } else {
        return 0;
    }
    return 1;
}

static bool snapshot(void *ctx, const run_node_world_t *world, yyjson_mut_doc *doc,
                     yyjson_mut_val *out) {
    (void)ctx;
    return yyjson_mut_obj_add_uint(doc, out, "frame", world->engine->frame);
}

static bool digest(void *ctx, const run_node_world_t *world, run_pool_observation_t *out) {
    (void)ctx;
    *out = (run_pool_observation_t){world->engine->frame, world->engine->hidden_physics};
    return true;
}

typedef struct local_fixture {
    run_pool_worker_t worker;
    run_node_store_t store;
    nmo_engine_t engine;
    run_pool_local_t *local;
    yyjson_mut_doc *doc;
    run_logical_node_t root;
    run_pool_observation_t *root_observation;
} local_fixture_t;

static bool start(local_fixture_t *f, size_t cap) {
    f->worker = (run_pool_worker_t){.store = &f->store,
                                    .world = {.engine = &f->engine, .progress = &f->engine.progress},
                                    .command = command,
                                    .snapshot = snapshot,
                                    .digest = digest};
    f->local = run_pool_local_create(&f->worker, cap);
    f->doc = yyjson_mut_doc_new(NULL);
    if (!f->local || !f->doc ||
        run_pool_local_root(f->local, 1, false, f->doc, yyjson_mut_obj(f->doc),
                            &f->root_observation))
        return false;
    f->root = (run_logical_node_t){.serial = 1, .observation = f->root_observation};
    return true;
}

static void finish(local_fixture_t *f) {
    free(f->root_observation);
    yyjson_mut_doc_free(f->doc);
    ASSERT_TRUE(run_pool_local_destroy(f->local));
}

static const char *request(local_fixture_t *f, const char *op, const run_logical_node_t *source,
                           const run_logical_node_t *child, const char *const *commands,
                           size_t count, run_pool_observation_t **state) {
    return run_pool_local_execute(f->local, op, source, child, commands, count, false, f->doc,
                                  yyjson_mut_obj(f->doc), state);
}

static run_pool_observation_t *observation(uint64_t frame, uint64_t physics) {
    run_pool_observation_t *obs = malloc(sizeof(*obs));
    if (obs) *obs = (run_pool_observation_t){frame, physics};
    return obs;
}

static void track_presence(void *context, const run_logical_node_t *node, bool present) {
    (void)node;
    if (context) *(int *)context += present ? 1 : -1;
}

#ifdef NMO_COW_ENABLED
void nmo_engine_transfer_begin(nmo_engine_t *engine) {
    ++engine->begins;
}

struct run_node_transfer {
    uint64_t frame;
    bool rejected;
};

run_node_transfer_t *run_node_freeze(run_node_store_t *store, run_node_world_t *world,
                                     uint32_t serial, size_t *bytes,
                                     nmo_engine_transfer_status_t *status) {
    (void)store;
    (void)serial;
    if (world->engine->packet) {
        *bytes = 48u * 1024u;
        *status = NMO_ENGINE_TRANSFER_OK;
        return world->engine->packet;
    }
    *status = NMO_ENGINE_TRANSFER_REGION_SIZE;
    return NULL;
}

bool run_node_import(run_node_store_t *store, run_node_world_t *world, uint32_t serial,
                     const run_node_transfer_t *transfer) {
    if (transfer->rejected || serial != store->root->serial ||
        world->engine->frame != store->root->frame) return false;
    world->engine->frame = transfer->frame;
    return true;
}

TEST(pool_local, releases_only_the_duplicate_delta_after_successful_export) {
    local_fixture_t f = {0};
    ASSERT_TRUE(start(&f, 2));
    run_pool_local_set_presence(f.local, track_presence, NULL);
    f.engine.image_bytes = 160u * 1024u;
    const char *steps[] = {"step 2 0"};
    run_logical_node_t child = {.parent = &f.root, .serial = 2, .commands = steps, .count = 1};
    yyjson_mut_val *out = yyjson_mut_obj(f.doc);
    run_pool_observation_t *obs, *unused;
    ASSERT_NULL(run_pool_local_execute(f.local, "advance", &f.root, &child, steps, 1, false,
                                       f.doc, out, &obs));
    ASSERT_EQ(1u, f.engine.begins);
    child.observation = obs;
    uint64_t bytes = yyjson_mut_get_uint(yyjson_mut_obj_get(out, "bytes"));
    ASSERT_TRUE(run_pool_local_freeze(f.local, &child, out));
    run_pool_local_stats_t stats;
    run_pool_local_stats(f.local, &stats);
    ASSERT_EQ(1u, stats.cached_nodes);
    ASSERT_EQ(bytes, yyjson_mut_get_uint(yyjson_mut_obj_get(out, "bytes")));
    run_node_transfer_t packet = {2, false};
    f.engine.packet = &packet;
    ASSERT_TRUE(run_pool_local_freeze(f.local, &child, out));
    run_pool_local_stats(f.local, &stats);
    ASSERT_EQ(0u, stats.cached_nodes);
    ASSERT_EQ(bytes - f.engine.image_bytes, yyjson_mut_get_uint(yyjson_mut_obj_get(out, "bytes")));
    ASSERT_NULL(request(&f, "restore", &child, NULL, NULL, 0, &unused));
    ASSERT_EQ(2u, f.engine.frame);
    run_pool_local_stats(f.local, &stats);
    ASSERT_EQ(1u, stats.imports);
    ASSERT_EQ(0u, stats.replayed_frames);
    finish(&f);
    free(obs);
}

TEST(pool_local, borrows_verified_prefix_and_checks_rejected_imports) {
    local_fixture_t f = {0};
    ASSERT_TRUE(start(&f, 1));
    const char *two[] = {"step 2 0"}, *three[] = {"step 3 1"};
    run_pool_observation_t obs[] = {{2, 0}, {5, 0}, {7, 0}}, *unused;
    run_node_transfer_t packets[] = {{2, false}, {5, true}};
    run_logical_node_t a = {.parent = &f.root, .serial = 2, .commands = two, .count = 1,
                            .observation = &obs[0], .transfer = &packets[0]};
    run_logical_node_t b = {.parent = &a, .serial = 3, .commands = three, .count = 1,
                            .observation = &obs[1], .transfer = &packets[1]};
    run_logical_node_t c = {.parent = &b, .serial = 4, .commands = two, .count = 1,
                            .observation = &obs[2]};
    ASSERT_TRUE(run_pool_local_freeze(f.local, &c, NULL));
    ASSERT_NULL(request(&f, "probe", &c, NULL, three, 1, &unused));
    ASSERT_EQ(0u, f.engine.begins);
    ASSERT_EQ(7u, f.engine.frame);
    run_pool_local_stats_t stats;
    run_pool_local_stats(f.local, &stats);
    ASSERT_EQ(1u, stats.ancestor_imports);
    ASSERT_EQ(5u, stats.replayed_frames);
    ASSERT_EQ(5u, stats.replay[NMO_ENGINE_TRANSFER_REGION_SIZE].frames);
    ASSERT_EQ(1u, stats.evictions);
    ASSERT_TRUE(run_pool_local_forget(f.local, c.serial));

    packets[1].rejected = false;
    ASSERT_NULL(request(&f, "probe", &b, NULL, three, 1, &unused));
    /* The imported source has no image here, so the probe returns to the root. */
    ASSERT_EQ(0u, f.engine.frame);
    ASSERT_NULL(request(&f, "restore", &b, NULL, NULL, 0, &unused));
    ASSERT_EQ(5u, f.engine.frame);
    packets[1].frame = 6;
    ASSERT_STR_EQ("replay_mismatch", request(&f, "restore", &c, NULL, NULL, 0, &unused));
    ASSERT_EQ(0u, f.engine.frame);
    ASSERT_TRUE(run_pool_local_retired(f.local));
    finish(&f);
}
#endif

TEST(pool_local, defers_the_image_of_a_death_until_a_search_continues_from_it) {
    local_fixture_t f = {0};
    ASSERT_TRUE(start(&f, 4));
    int present = 0;
    run_pool_local_set_presence(f.local, track_presence, &present);
    const char *alive[] = {"step 2 0"}, *dies[] = {"step 3 1", "step 4 0"};
    run_pool_observation_t *a_obs, *b_obs, *c_obs, *unused;
    run_logical_node_t a = {.parent = &f.root, .serial = 2, .commands = alive, .count = 1};
    ASSERT_NULL(request(&f, "advance", &f.root, &a, alive, 1, &a_obs));
    a.observation = a_obs;
    ASSERT_EQ(1, present);

    run_logical_node_t b = {.parent = &a, .serial = 3, .commands = dies, .count = 2};
    yyjson_mut_val *out = yyjson_mut_obj(f.doc);
    ASSERT_NULL(run_pool_local_execute(f.local, "advance", &a, &b, dies, 2, false, f.doc, out,
                                       &b_obs));
    ASSERT_TRUE(yyjson_mut_get_bool(yyjson_mut_obj_get(out, "deferred")));
    ASSERT_TRUE(yyjson_mut_is_uint(yyjson_mut_obj_get(out, "bytes")));
    b.observation = b_obs;
    ASSERT_TRUE(run_pool_local_freeze(f.local, &b, out));
    ASSERT_TRUE(b.deferred);
    ASSERT_EQ(9u, b_obs->lo);
    ASSERT_EQ(1, present);

    /* Continuing rebuilds and verifies the state once, then keeps its image.
     * An earlier death is part of the source and does not defer the child. */
    f.engine.progress.gameplay.deaths = 1;
    run_logical_node_t c = {.parent = &b, .serial = 4, .commands = alive, .count = 1};
    ASSERT_NULL(request(&f, "advance", &b, &c, alive, 1, &c_obs));
    c.observation = c_obs;
    ASSERT_EQ(11u, c_obs->lo);
    ASSERT_EQ(3, present);
    ASSERT_NULL(request(&f, "restore", &b, NULL, NULL, 0, &unused));
    ASSERT_EQ(9u, f.engine.frame);
    run_pool_local_stats_t stats;
    run_pool_local_stats(f.local, &stats);
    ASSERT_EQ(1u, stats.replay[RUN_REPLAY_DEFERRED].requests);
    ASSERT_EQ(7u, stats.replayed_frames);
    ASSERT_EQ(3u, stats.cached_nodes);

    /* The replay still has to reproduce the published observation. */
    ASSERT_TRUE(run_pool_local_forget(f.local, 3));
    f.engine.hidden_physics = 1;
    ASSERT_STR_EQ("replay_mismatch", request(&f, "restore", &b, NULL, NULL, 0, &unused));
    ASSERT_TRUE(run_pool_local_retired(f.local));
    finish(&f);
    free(a_obs);
    free(b_obs);
    free(c_obs);
}

TEST(pool_local, replays_missing_edges_from_the_closest_verified_ancestor) {
    local_fixture_t f = {0};
    ASSERT_TRUE(start(&f, 2));
    ASSERT_TRUE(f.store.external_history);
    const char *first[] = {"step 2 0"}, *second[] = {"step 3 1"};
    run_pool_observation_t *a_obs, *b_obs, *c_obs, *unused;
    run_logical_node_t a = {&f.root, 2, first, 1, NULL, .ephemeral = false};
    ASSERT_NULL(request(&f, "advance", &f.root, &a, first, 1, &a_obs));
    a.observation = a_obs;
    run_logical_node_t b = {&a, 3, second, 1, NULL, .ephemeral = false};
    ASSERT_NULL(request(&f, "advance", &a, &b, second, 1, &b_obs));
    b.observation = b_obs;
    run_logical_node_t c = {&b, 4, first, 1, NULL, .ephemeral = false};
    ASSERT_NULL(request(&f, "advance", &b, &c, first, 1, &c_obs));
    c.observation = c_obs;
    run_pool_observation_t *seven = observation(7, 0);
    ASSERT_TRUE(run_pool_observation_equal(seven, c_obs));
    free(seven);

    /* First eviction removed a. Keep b as a verified ancestor of c. */
    ASSERT_TRUE(run_pool_local_forget(f.local, 4));
    ASSERT_NULL(request(&f, "restore", &c, NULL, NULL, 0, &unused));
    ASSERT_NULL(unused);
    ASSERT_EQ(7u, f.engine.frame);
    ASSERT_TRUE(run_pool_local_forget(f.local, 3));
    ASSERT_TRUE(run_pool_local_forget(f.local, 4));
    ASSERT_TRUE(run_pool_local_forget(f.local, 4));
    ASSERT_NULL(request(&f, "restore", &c, NULL, NULL, 0, &unused));
    run_pool_local_stats_t stats;
    run_pool_local_stats(f.local, &stats);
    ASSERT_EQ(3u, stats.local_hits);
    ASSERT_EQ(1u, stats.ancestor_hits);
    ASSERT_EQ(4u, stats.replayed_edges);
    ASSERT_EQ(9u, stats.replayed_frames);
    ASSERT_EQ(2u, stats.evictions);
    ASSERT_EQ(2u, stats.cached_nodes);
    ASSERT_TRUE(stats.root_bytes && stats.cache_bytes);
    ASSERT_EQ(7u, f.engine.frame);
    ASSERT_TRUE(run_pool_local_forget(f.local, 3));
    ASSERT_TRUE(run_pool_local_forget(f.local, 4));
    run_pool_local_stats(f.local, &stats);
    ASSERT_EQ(0u, stats.cache_bytes);
    ASSERT_EQ(0u, stats.cached_nodes);
    finish(&f);
    free(a_obs);
    free(b_obs);
    free(c_obs);
}

TEST(pool_local, validates_replayed_observations_and_discards_unpublished_state) {
    local_fixture_t f = {0};
    ASSERT_TRUE(start(&f, 1));
    const char *partial[] = {"step 2 0", "invalid"};
    run_pool_observation_t *state;
    run_logical_node_t child = {&f.root, 2, partial, 2, NULL, .ephemeral = false};
    ASSERT_STR_EQ("command_failed", request(&f, "advance", &f.root, &child, partial, 2, &state));
    ASSERT_NULL(state);
    ASSERT_EQ(0u, f.engine.frame);
    ASSERT_FALSE(run_pool_local_retired(f.local));

    const char *first[] = {"step 2 0"};
    run_pool_observation_t *three = observation(3, 0);
    run_logical_node_t missing = {&f.root, 2, first, 1, three, .ephemeral = false};
    ASSERT_STR_EQ("replay_mismatch", request(&f, "restore", &missing, NULL, NULL, 0, &state));
    ASSERT_EQ(0u, f.engine.frame);
    ASSERT_TRUE(run_pool_local_retired(f.local));
    run_pool_local_stats_t stats;
    run_pool_local_stats(f.local, &stats);
    ASSERT_EQ(0u, stats.cached_nodes);
    ASSERT_EQ(2u, stats.replayed_frames);
    free(three);
    finish(&f);
}

TEST(pool_local, retires_a_worker_when_a_failed_batch_cannot_roll_back) {
    local_fixture_t f = {0};
    ASSERT_TRUE(start(&f, 1));
    const char *fail[] = {"step fail-rollback"};
    run_pool_observation_t *state;
    ASSERT_STR_EQ("rollback_failed", request(&f, "probe", &f.root, NULL, fail, 1, &state));
    ASSERT_TRUE(run_pool_local_retired(f.local));
    ASSERT_STR_EQ("worker_retired", request(&f, "restore", &f.root, NULL, NULL, 0, &state));
    finish(&f);
}

TEST(pool_local, returns_the_probe_observation_and_rejects_a_different_root) {
    local_fixture_t f = {0};
    ASSERT_TRUE(start(&f, 1));
    const char *commands[] = {"step 3 1"};
    run_pool_observation_t *saved;
    yyjson_mut_val *out = yyjson_mut_obj(f.doc);
    ASSERT_NULL(run_pool_local_execute(f.local, "probe", &f.root, NULL, commands, 1, true,
                                       f.doc, out, &saved));
    ASSERT_NULL(saved);
    yyjson_mut_val *state = yyjson_mut_obj_get(out, "state");
    ASSERT_EQ(3u, yyjson_mut_get_uint(yyjson_mut_obj_get(state, "frame")));
    ASSERT_TRUE(yyjson_mut_is_uint(yyjson_mut_obj_get(out, "rollback_ns")));
    ASSERT_EQ(0u, f.engine.frame);
    run_pool_observation_t *five = observation(5, 0);
    run_logical_node_t foreign = {.serial = f.root.serial, .observation = five};
    ASSERT_STR_EQ("root_mismatch", request(&f, "restore", &foreign, NULL, NULL, 0, &saved));
    free(five);
    ASSERT_TRUE(run_pool_local_retired(f.local));
    finish(&f);
}

TEST(pool_local, checks_physics_even_when_clients_hide_it_from_the_response) {
    local_fixture_t f = {.engine = {.hidden_physics = 7}};
    ASSERT_TRUE(start(&f, 1));
    const char *commands[] = {"step 3 1"};
    yyjson_mut_val *out = yyjson_mut_obj(f.doc);
    run_pool_observation_t *signature, *unused;
    run_logical_node_t source = {&f.root, 2, commands, 1, NULL, .ephemeral = false};
    ASSERT_NULL(run_pool_local_execute(f.local, "advance", &f.root, &source, commands, 1, true,
                                       f.doc, out, &signature));
    source.observation = signature;
    run_pool_observation_t *expected = observation(3, 7);
    ASSERT_TRUE(run_pool_observation_equal(expected, signature));
    free(expected);
    ASSERT_NULL(yyjson_mut_obj_get(yyjson_mut_obj_get(out, "state"), "physics"));
    ASSERT_TRUE(run_pool_local_forget(f.local, 2));
    f.engine.hidden_physics = 8;
    ASSERT_STR_EQ("replay_mismatch", request(&f, "restore", &source, NULL, NULL, 0, &unused));
    finish(&f);
    free(signature);
}

typedef struct presence_log {
    int present, absent;
} presence_log_t;

static void count_presence(void *context, const run_logical_node_t *node, bool present) {
    presence_log_t *log = context;
    (void)node;
    if (present)
        ++log->present;
    else
        ++log->absent;
}

/* root(0) -> a(2) -> b(5) -> c(7), each published by an advance on this worker. */
typedef struct chain {
    run_logical_node_t a, b, c;
    run_pool_observation_t *obs[3];
} chain_t;

static const char *chain_first[] = {"step 2 0"}, *chain_second[] = {"step 3 1"};

static bool build_chain(local_fixture_t *f, chain_t *n) {
    n->a = (run_logical_node_t){&f->root, 2, chain_first, 1, NULL, .ephemeral = false};
    n->b = (run_logical_node_t){&n->a, 3, chain_second, 1, NULL, .ephemeral = false};
    n->c = (run_logical_node_t){&n->b, 4, chain_first, 1, NULL, .ephemeral = false};
    if (request(f, "advance", &f->root, &n->a, chain_first, 1, &n->obs[0]) ||
        request(f, "advance", &n->a, &n->b, chain_second, 1, &n->obs[1]) ||
        request(f, "advance", &n->b, &n->c, chain_first, 1, &n->obs[2]))
        return false;
    n->a.observation = n->obs[0];
    n->b.observation = n->obs[1];
    n->c.observation = n->obs[2];
    return true;
}

static void free_chain(chain_t *n) {
    for (int i = 0; i < 3; ++i)
        free(n->obs[i]);
}

TEST(pool_local, rebase_releases_an_unneeded_root_and_rebuilds_from_the_new_one) {
    local_fixture_t f = {0};
    ASSERT_TRUE(start(&f, 4));
    presence_log_t log = {0};
    run_pool_local_set_presence(f.local, count_presence, &log);
    chain_t n;
    ASSERT_TRUE(build_chain(&f, &n));
    ASSERT_EQ(3, log.present);
    run_pool_local_stats_t before, after;
    run_pool_local_stats(f.local, &before);
    ASSERT_NULL(run_pool_local_rebase(f.local, &n.b, false, f.doc, yyjson_mut_obj(f.doc)));
    run_pool_local_stats(f.local, &after);
    /* Every cached child was encoded against the released root. */
    ASSERT_EQ(0u, after.cached_nodes);
    ASSERT_EQ(3, log.absent);
    ASSERT_EQ(before.root_bytes, after.root_bytes);
    /* Rebasing onto an installed root is a no-op. */
    ASSERT_NULL(run_pool_local_rebase(f.local, &n.b, false, f.doc, yyjson_mut_obj(f.doc)));
    run_pool_observation_t *unused;
    ASSERT_NULL(request(&f, "restore", &n.c, NULL, NULL, 0, &unused));
    ASSERT_EQ(7u, f.engine.frame);
    run_pool_local_stats(f.local, &after);
    ASSERT_EQ(before.replayed_edges + 1, after.replayed_edges);
    ASSERT_EQ(before.replayed_frames + 2, after.replayed_frames);
    /* A node above the released root can no longer be rebuilt here. */
    ASSERT_STR_EQ("root_mismatch", request(&f, "restore", &n.a, NULL, NULL, 0, &unused));
    ASSERT_TRUE(run_pool_local_retired(f.local));
    finish(&f);
    free_chain(&n);
}

TEST(pool_local, rebase_keeps_a_needed_root_until_it_is_dropped) {
    local_fixture_t f = {0};
    ASSERT_TRUE(start(&f, 4));
    chain_t n;
    ASSERT_TRUE(build_chain(&f, &n));
    ASSERT_NULL(run_pool_local_rebase(f.local, &n.b, true, f.doc, yyjson_mut_obj(f.doc)));
    ASSERT_FALSE(run_pool_local_unroot(f.local, n.b.serial)); /* the newest root */
    ASSERT_TRUE(run_pool_local_unroot(f.local, 99));          /* not a root here */
    /* a hangs off the old root, which was re-encoded against b and stays restorable. */
    run_pool_observation_t *unused;
    ASSERT_NULL(request(&f, "restore", &n.a, NULL, NULL, 0, &unused));
    ASSERT_EQ(2u, f.engine.frame);
    ASSERT_NULL(request(&f, "restore", &n.c, NULL, NULL, 0, &unused));
    ASSERT_EQ(7u, f.engine.frame);
    run_pool_local_stats_t stats;
    run_pool_local_stats(f.local, &stats);
    ASSERT_EQ(2u, stats.cached_nodes);
    ASSERT_TRUE(run_pool_local_unroot(f.local, f.root.serial));
    ASSERT_TRUE(run_pool_local_forget(f.local, n.a.serial));
    ASSERT_STR_EQ("root_mismatch", request(&f, "restore", &n.a, NULL, NULL, 0, &unused));
    finish(&f);
    free_chain(&n);
}

TEST(pool_local, rebase_onto_an_older_root_makes_it_the_encoding_root_again) {
    local_fixture_t f = {0};
    ASSERT_TRUE(start(&f, 4));
    chain_t n;
    ASSERT_TRUE(build_chain(&f, &n));
    ASSERT_NULL(run_pool_local_rebase(f.local, &n.b, true, f.doc, yyjson_mut_obj(f.doc)));
    ASSERT_EQ(n.b.serial, f.store.root->serial);
    ASSERT_NULL(run_pool_local_rebase(f.local, &f.root, true, f.doc, yyjson_mut_obj(f.doc)));
    ASSERT_EQ(f.root.serial, f.store.root->serial);
    run_pool_local_stats_t stats;
    run_pool_local_stats(f.local, &stats);
    ASSERT_EQ(0u, stats.cached_nodes);
    /* The newer root stays restorable, but no root is added while it exists. */
    run_pool_observation_t *unused;
    ASSERT_NULL(request(&f, "restore", &n.b, NULL, NULL, 0, &unused));
    ASSERT_EQ(5u, f.engine.frame);
    ASSERT_STR_EQ("invalid_root",
                  run_pool_local_rebase(f.local, &n.c, true, f.doc, yyjson_mut_obj(f.doc)));
    ASSERT_FALSE(run_pool_local_unroot(f.local, f.root.serial));
    ASSERT_TRUE(run_pool_local_unroot(f.local, n.b.serial));
    ASSERT_NULL(run_pool_local_rebase(f.local, &n.c, true, f.doc, yyjson_mut_obj(f.doc)));
    ASSERT_EQ(n.c.serial, f.store.root->serial);
    /* A root whose image cannot be captured again is lost. */
    f.engine.reject_capture = true;
    ASSERT_STR_EQ("capture_failed",
                  run_pool_local_rebase(f.local, &f.root, true, f.doc, yyjson_mut_obj(f.doc)));
    ASSERT_TRUE(run_pool_local_retired(f.local));
    finish(&f);
    free_chain(&n);
}

TEST(pool_local, failed_rebase_keeps_the_previous_baseline_or_retires) {
    local_fixture_t f = {0};
    ASSERT_TRUE(start(&f, 4));
    chain_t n;
    ASSERT_TRUE(build_chain(&f, &n));
    run_pool_observation_t *unused;
    f.engine.reject_capture = true;
    ASSERT_STR_EQ("capture_failed",
                  run_pool_local_rebase(f.local, &n.b, true, f.doc, yyjson_mut_obj(f.doc)));
    ASSERT_FALSE(run_pool_local_retired(f.local));
    f.engine.reject_capture = false;
    ASSERT_NULL(request(&f, "restore", &f.root, NULL, NULL, 0, &unused));
    ASSERT_EQ(0u, f.engine.frame);
    ASSERT_NULL(request(&f, "restore", &n.c, NULL, NULL, 0, &unused));
    ASSERT_EQ(7u, f.engine.frame);
    /* A replay that does not reproduce the node never becomes a root. */
    run_pool_observation_t *wrong = observation(8, 0);
    run_logical_node_t bad = {&n.c, 9, chain_first, 1, wrong, .ephemeral = false};
    ASSERT_STR_EQ("replay_mismatch",
                  run_pool_local_rebase(f.local, &bad, true, f.doc, yyjson_mut_obj(f.doc)));
    ASSERT_TRUE(run_pool_local_retired(f.local));
    free(wrong);
    finish(&f);

    local_fixture_t g = {0};
    ASSERT_TRUE(start(&g, 4));
    chain_t m;
    ASSERT_TRUE(build_chain(&g, &m));
    /* Releasing first leaves no root if the capture then fails. */
    g.engine.reject_capture = true;
    ASSERT_STR_EQ("rebase_failed",
                  run_pool_local_rebase(g.local, &m.b, false, g.doc, yyjson_mut_obj(g.doc)));
    ASSERT_TRUE(run_pool_local_retired(g.local));
    finish(&g);
    free_chain(&m);
    free_chain(&n);
}

TEST(pool_local, canonical_digest_distinguishes_bits_and_string_boundaries) {
    run_digest_t a = {0}, b = {0};
    run_digest_name(&a, "ab");
    run_digest_name(&a, "c");
    run_digest_name(&b, "a");
    run_digest_name(&b, "bc");
    run_pool_observation_t first = run_digest_finish(a), other = run_digest_finish(b);
    ASSERT_EQ(16u, sizeof(first));
    ASSERT_FALSE(run_pool_observation_equal(&first, &other));
    b = a;
    run_digest_f64(&a, -0.0);
    run_digest_f64(&b, 0.0);
    first = run_digest_finish(a);
    other = run_digest_finish(b);
    ASSERT_FALSE(run_pool_observation_equal(&first, &other));
    ASSERT_FALSE(run_pool_observation_equal(&first, NULL));
    ASSERT_TRUE(run_pool_observation_equal(&first, &first));
}

TEST(pool_local, serial_index_closes_wrapped_clusters) {
    run_index_t index = {0};
    uint32_t keys[80];
    for (unsigned i = 0; i < 80; i++) {
        keys[i] = UINT32_MAX - 256u * i;
        ASSERT_TRUE(run_index_reserve(&index));
        run_index_insert(&index, keys[i], &keys[i]);
    }
    for (unsigned i = 0; i < 80; i += 2)
        run_index_remove(&index, keys[i]);
    for (unsigned i = 0; i < 80; i++)
        ASSERT_TRUE(run_index_get(&index, keys[i]) == (i % 2 ? &keys[i] : NULL));
    ASSERT_TRUE(run_index_reserve(&index));
    run_index_insert(&index, 0, keys);
    ASSERT_TRUE(run_index_get(&index, 0) == keys);
    free(index.slots);
}

TEST(pool_local, skips_caching_ephemeral_intermediates_during_replay) {
    local_fixture_t f = {0};
    ASSERT_TRUE(start(&f, 2));
    chain_t n;
    ASSERT_TRUE(build_chain(&f, &n));
    /* Forget a, b, c and mark a, b as ephemeral linear intermediates. Replaying c
     * must verify all 3 edges while caching only c (zero evictions, cached_nodes == 1). */
    ASSERT_TRUE(run_pool_local_forget(f.local, n.a.serial));
    ASSERT_TRUE(run_pool_local_forget(f.local, n.b.serial));
    ASSERT_TRUE(run_pool_local_forget(f.local, n.c.serial));
    run_pool_atomic_store_bool(&n.a.ephemeral, true);
    run_pool_atomic_store_bool(&n.b.ephemeral, true);
    run_pool_local_stats_t before, after;
    run_pool_local_stats(f.local, &before);
    run_pool_observation_t *unused;
    ASSERT_NULL(request(&f, "restore", &n.c, NULL, NULL, 0, &unused));
    ASSERT_EQ(7u, f.engine.frame);
    run_pool_local_stats(f.local, &after);
    ASSERT_EQ(before.replayed_edges + 3u, after.replayed_edges);
    ASSERT_EQ(before.evictions, after.evictions);
    ASSERT_EQ(1u, after.cached_nodes);
    finish(&f);
    free_chain(&n);
}

TEST_MAIN_BEGIN()
#ifdef NMO_COW_ENABLED
    REGISTER_TEST(pool_local, releases_only_the_duplicate_delta_after_successful_export);
    REGISTER_TEST(pool_local, borrows_verified_prefix_and_checks_rejected_imports);
#endif
    REGISTER_TEST(pool_local, canonical_digest_distinguishes_bits_and_string_boundaries);
    REGISTER_TEST(pool_local, serial_index_closes_wrapped_clusters);
    REGISTER_TEST(pool_local, defers_the_image_of_a_death_until_a_search_continues_from_it);
    REGISTER_TEST(pool_local, replays_missing_edges_from_the_closest_verified_ancestor);
    REGISTER_TEST(pool_local, skips_caching_ephemeral_intermediates_during_replay);
    REGISTER_TEST(pool_local, validates_replayed_observations_and_discards_unpublished_state);
    REGISTER_TEST(pool_local, retires_a_worker_when_a_failed_batch_cannot_roll_back);
    REGISTER_TEST(pool_local, returns_the_probe_observation_and_rejects_a_different_root);
    REGISTER_TEST(pool_local, checks_physics_even_when_clients_hide_it_from_the_response);
    REGISTER_TEST(pool_local, rebase_releases_an_unneeded_root_and_rebuilds_from_the_new_one);
    REGISTER_TEST(pool_local, rebase_keeps_a_needed_root_until_it_is_dropped);
    REGISTER_TEST(pool_local, rebase_onto_an_older_root_makes_it_the_encoding_root_again);
    REGISTER_TEST(pool_local, failed_rebase_keeps_the_previous_baseline_or_retires);
TEST_MAIN_END()
