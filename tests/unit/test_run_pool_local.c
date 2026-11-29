#include "test_framework.h"
#include "../../cli/commands/nmo_run_pool_local.h"
#include "../../src/platform/platform.h"

/* This backend makes the frame, canonical observation and injected rollback failure
 * directly observable, independently of engine timing and installed game assets. */
struct nmo_engine {
    uint64_t frame;
    unsigned hidden_physics;
    bool reject_restore;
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
    struct run_node *node = malloc(sizeof(*node));
    if (!node)
        return false;
    *node = (struct run_node){store->latest, serial, world->engine->frame};
    store->latest = node;
    if (!store->root)
        store->root = node;
    *out = (run_node_metrics_t){.host = sizeof(*node), .capture_ns = 1};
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
    else if (!strcmp(line, "step fail-rollback")) {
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

static bool full_snapshot(void *ctx, const run_node_world_t *world, yyjson_mut_doc *doc,
                          yyjson_mut_val *out, bool *matches_request) {
    *matches_request = !world->engine->hidden_physics;
    return snapshot(ctx, world, doc, out) &&
           (*matches_request ||
            yyjson_mut_obj_add_uint(doc, out, "physics", world->engine->hidden_physics));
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
                                    .world = {.engine = &f->engine},
                                    .command = command,
                                    .snapshot = snapshot,
                                    .full_snapshot = full_snapshot};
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

static run_pool_observation_t *observation(const char *json) {
    return run_pool_observation_create(json, strlen(json));
}

TEST(pool_local, replays_missing_edges_from_the_closest_verified_ancestor) {
    local_fixture_t f = {0};
    ASSERT_TRUE(start(&f, 2));
    ASSERT_TRUE(f.store.external_history);
    const char *first[] = {"step 2 0"}, *second[] = {"step 3 1"};
    run_pool_observation_t *a_obs, *b_obs, *c_obs, *unused;
    run_logical_node_t a = {&f.root, 2, first, 1, NULL};
    ASSERT_NULL(request(&f, "advance", &f.root, &a, first, 1, &a_obs));
    a.observation = a_obs;
    run_logical_node_t b = {&a, 3, second, 1, NULL};
    ASSERT_NULL(request(&f, "advance", &a, &b, second, 1, &b_obs));
    b.observation = b_obs;
    run_logical_node_t c = {&b, 4, first, 1, NULL};
    ASSERT_NULL(request(&f, "advance", &b, &c, first, 1, &c_obs));
    c.observation = c_obs;
    run_pool_observation_t *seven = observation("{\"frame\":7}");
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
    run_logical_node_t child = {&f.root, 2, partial, 2, NULL};
    ASSERT_STR_EQ("command_failed", request(&f, "advance", &f.root, &child, partial, 2, &state));
    ASSERT_NULL(state);
    ASSERT_EQ(0u, f.engine.frame);
    ASSERT_FALSE(run_pool_local_retired(f.local));

    const char *first[] = {"step 2 0"};
    run_pool_observation_t *three = observation("{\"frame\":3}");
    run_logical_node_t missing = {&f.root, 2, first, 1, three};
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
    run_pool_observation_t *five = observation("{\"frame\":5}");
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
    run_logical_node_t source = {&f.root, 2, commands, 1, NULL};
    ASSERT_NULL(run_pool_local_execute(f.local, "advance", &f.root, &source, commands, 1, true,
                                       f.doc, out, &signature));
    source.observation = signature;
    run_pool_observation_t *expected = observation("{\"frame\":3,\"physics\":7}");
    ASSERT_TRUE(run_pool_observation_equal(expected, signature));
    free(expected);
    ASSERT_NULL(yyjson_mut_obj_get(yyjson_mut_obj_get(out, "state"), "physics"));
    ASSERT_TRUE(run_pool_local_forget(f.local, 2));
    f.engine.hidden_physics = 8;
    ASSERT_STR_EQ("replay_mismatch", request(&f, "restore", &source, NULL, NULL, 0, &unused));
    finish(&f);
    free(signature);
}

TEST(pool_local, compressed_observations_distinguish_one_changed_byte) {
    char text[8192];
    memset(text, '7', sizeof(text));
    run_pool_observation_t *first = run_pool_observation_create(text, sizeof(text));
    run_pool_observation_t *same = run_pool_observation_create(text, sizeof(text));
    text[sizeof(text) - 1] = '8';
    run_pool_observation_t *different = run_pool_observation_create(text, sizeof(text));
    ASSERT_NOT_NULL(first);
    ASSERT_NOT_NULL(same);
    ASSERT_NOT_NULL(different);
    ASSERT_TRUE(run_pool_observation_bytes(first) < sizeof(text));
    ASSERT_TRUE(run_pool_observation_equal(first, same));
    ASSERT_FALSE(run_pool_observation_equal(first, different));
    ASSERT_FALSE(run_pool_observation_equal(first, NULL));
    free(first);
    free(same);
    free(different);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(pool_local, compressed_observations_distinguish_one_changed_byte);
    REGISTER_TEST(pool_local, replays_missing_edges_from_the_closest_verified_ancestor);
    REGISTER_TEST(pool_local, validates_replayed_observations_and_discards_unpublished_state);
    REGISTER_TEST(pool_local, retires_a_worker_when_a_failed_batch_cannot_roll_back);
    REGISTER_TEST(pool_local, returns_the_probe_observation_and_rejects_a_different_root);
    REGISTER_TEST(pool_local, checks_physics_even_when_clients_hide_it_from_the_response);
TEST_MAIN_END()
