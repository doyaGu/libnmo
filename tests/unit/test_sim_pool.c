#include "test_framework.h"
#include "../../src/sim_pool/sim_pool.h"
#include "../../src/sim_pool/scheduler.h"

typedef struct world {
    int value, captured;
    bool fail_rollback, fail_capture;
} world_t;

typedef struct input {
    int delta;
    bool fail;
} input_t;

static uint64_t ticks, broken;
static bool now(uint64_t *ns) {
    *ns = ++ticks;
    return ticks != broken;
}

static const char *load(void *ctx, const void *snapshot, uint32_t *borrowed) {
    ((world_t *)ctx)->value = *(const int *)snapshot;
    *borrowed = 19;
    return NULL;
}

static const char *step(void *ctx, const void *input, bool *mutated) {
    const input_t *op = input;
    ((world_t *)ctx)->value += op->delta;
    *mutated = op->delta != 0;
    return op->fail ? "partial" : NULL;
}

static const char *read_value(void *ctx, void *out) {
    *(int *)out = ((world_t *)ctx)->value;
    return NULL;
}

static const char *save(void *ctx, const void *child) {
    world_t *w = ctx;
    if (!child || w->fail_capture) return "capture";
    w->captured = w->value;
    return NULL;
}

static const char *rollback(void *ctx, const void *snapshot, uint32_t borrowed) {
    world_t *w = ctx;
    if (borrowed != 19 || w->fail_rollback) return "rollback";
    w->value = *(const int *)snapshot;
    return NULL;
}

static bool stop(void *ctx, size_t count) {
    return count == 2 && ((world_t *)ctx)->value == 14;
}

static const sim_ops_t ops = {
    .clock_ns = now, .materialize = load, .apply = step, .observe = read_value,
    .capture = save, .rollback = rollback
};

TEST(sim_pool, ordered_binary_probes_stop_and_rollback) {
    sim_worker_t lane = {0};
    world_t w = {0};
    int source = 10, output[3] = {0};
    input_t inputs[] = {{1, false}, {3, false}, {8, false}};
    sim_request_t batch[3];
    for (size_t i = 0; i < 3; ++i) {
        batch[i] = (sim_request_t){.action = SIM_PROBE, .source = &source,
                                   .inputs = inputs, .count = 3, .stride = sizeof(input_t),
                                   .output = &output[i], .stop = i ? NULL : stop};
    }
    size_t done = 0;
    ASSERT_NULL(sim_pool_probe_batch(&lane, &ops, &w, batch, 3, &done));
    ASSERT_EQ(3u, done);
    ASSERT_EQ(14, output[0]);
    ASSERT_EQ(22, output[1]);
    ASSERT_EQ(22, output[2]);
    ASSERT_EQ(10, w.value);
    ASSERT_EQ(3u, lane.elapsed_ns[SIM_ROLLBACK]);
    ASSERT_EQ(0u, lane.elapsed_ns[SIM_CAPTURE]);

    inputs[2] = (input_t){0, true};
    ASSERT_STR_EQ("partial", sim_pool_probe_batch(&lane, &ops, &w, batch, 3, &done));
    ASSERT_EQ(1u, done);
    ASSERT_EQ(10, w.value);
    w.fail_rollback = true;
    ASSERT_STR_EQ("rollback", sim_pool_execute(&lane, &ops, &w, &batch[1]));
    ASSERT_STR_EQ("worker_retired", sim_pool_execute(&lane, &ops, &w, &batch[0]));
}

TEST(sim_pool, capture_and_clock_failures_preserve_transaction_boundaries) {
    sim_worker_t lane = {0};
    world_t w = {.fail_capture = true};
    int source = 4, child = 1, output = 0;
    input_t input = {7, false};
    sim_request_t r = {.action = SIM_ADVANCE, .source = &source, .child = &child,
                       .inputs = &input, .stride = sizeof(input), .count = 1, .output = &output};
    ASSERT_STR_EQ("capture", sim_pool_execute(&lane, &ops, &w, &r));
    ASSERT_EQ(4, w.value);
    ASSERT_EQ(0, w.captured);
    w.fail_capture = false;
    broken = ticks + 4;
    ASSERT_STR_EQ("clock_failed", sim_pool_execute(&lane, &ops, &w, &r));
    ASSERT_EQ(4, w.value);
    broken = ticks + 8;
    ASSERT_NULL(sim_pool_execute(&lane, &ops, &w, &r));
    ASSERT_EQ(11, w.captured);
    ASSERT_EQ(11, w.value);
    r.count = SIZE_MAX;
    ASSERT_STR_EQ("invalid_request", sim_pool_execute(&lane, &ops, &w, &r));
}

TEST(sim_pool, handles_keep_ancestors_and_release_atomically)
{
    scheduler_t p = {0};
    logical_t *root = sim_new_node(&p, NULL, 0);
    ASSERT_NOT_NULL(root);
    logical_handle_t *first = sim_publish(&p, root);
    logical_handle_t *clone = sim_publish(&p, root);
    ASSERT_NOT_NULL(first);
    ASSERT_NOT_NULL(clone);
    logical_t *child = sim_new_node(&p, root, 1);
    ASSERT_NOT_NULL(child);
    sim_drop(&p, root);
    uint64_t ids[] = {first->id, first->id};
    ASSERT_STR_EQ("invalid_request", sim_release_handles(&p, ids, 2));
    ASSERT_EQ(2u, p.handle_count);
    ASSERT_NULL(sim_release_handles(&p, ids, 1));
    ASSERT_STR_EQ("stale_node", sim_release_handles(&p, ids, 1));
    ASSERT_TRUE(*sim_find_handle(&p, clone->id) == clone);
    ids[0] = clone->id;
    ASSERT_NULL(sim_release_handles(&p, ids, 1));
    ASSERT_EQ(1u, p.logical_count);
    ASSERT_TRUE(child->parent == root && child->view.parent == &root->view);
    sim_drop(&p, child);
    ASSERT_EQ(0u, p.logical_count);
}

TEST(sim_pool, lane_choice_accounts_for_backlog_and_residency)
{
    scheduler_t p = {.count = 2};
    p.lanes[1].index = 1;
    logical_t root = {.root = true};
    logical_t child = {.parent = &root, .present = 2, .frame = 10};
    uint64_t replay = 0;
    ASSERT_TRUE(sim_choose_lane(&p, NULL, &child, &replay) == &p.lanes[1]);
    ASSERT_EQ(0u, replay);
    p.lanes[1].backlog = 1000;
    ASSERT_TRUE(sim_choose_lane(&p, NULL, &child, &replay) == &p.lanes[0]);
    ASSERT_EQ(10u + EDGE_COST, replay);
    p.lanes[0].retired = true;
    ASSERT_TRUE(sim_choose_lane(&p, NULL, &child, &replay) == &p.lanes[1]);
    uint64_t invalid = UINT64_MAX;
    ASSERT_NULL(sim_choose_lane(&p, &invalid, &child, &replay));
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(sim_pool, handles_keep_ancestors_and_release_atomically);
    REGISTER_TEST(sim_pool, lane_choice_accounts_for_backlog_and_residency);
    REGISTER_TEST(sim_pool, ordered_binary_probes_stop_and_rollback);
    REGISTER_TEST(sim_pool, capture_and_clock_failures_preserve_transaction_boundaries);
TEST_MAIN_END()
