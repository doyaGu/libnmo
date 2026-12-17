#include "test_framework.h"
#include "../../src/engine/engine_internal.h"
#include "../../src/engine/kernel/graph/graph_snapshot.h"
#include "platform/nmo_threads.h"

typedef struct graph_worker {
    eng_graph_snapshot_t *image;
    uint32_t index;
    bool ok;
} graph_worker_t;

static void run_fork(void *arg)
{
    graph_worker_t *job = arg;
    nmo_allocator_t heap = nmo_allocator_default();
    nmo_engine_t engine = {.world_allocator = &heap};
    if (!eng_graph_snapshot_fork(&engine, job->image, &engine.hot)) return;
    eng_paged_table_t *bits = &engine.hot.node_active_bits;
    void *old = bits->pages[0];
    void *untouched = bits->pages[1];
    bool ok = eng_bit_get(bits, 4096) && !eng_bit_set(&engine, bits, 4096, true) &&
              eng_bit_set(&engine, bits, job->index, true) &&
              bits->pages[0] != old && bits->pages[1] == untouched &&
              !eng_bit_get(bits, job->index ^ 1u) && eng_hot_nodes(&engine, &engine.hot, 20000);
    eng_graph_snapshot_t *child = eng_graph_snapshot_capture(&engine.hot, job->image);
    eng_hot_destroy(&engine, &engine.hot);
    if (!child) return;
    job->ok = ok && eng_graph_snapshot_shared_pages(child) > 0 &&
              eng_graph_snapshot_fork(&engine, child, &engine.hot);
    eng_graph_snapshot_release(child);
    if (job->ok) {
        job->ok = eng_bit_get(bits, job->index) && eng_bit_get(bits, 4096) &&
                  eng_bit_set(&engine, bits, 4096, false) && !eng_bit_get(bits, 4096);
    }
    eng_hot_destroy(&engine, &engine.hot);
}

TEST(graph_snapshot, worker_writes_detach_only_touched_pages)
{
    nmo_allocator_t heap = nmo_allocator_default();
    nmo_engine_t engine = {.world_allocator = &heap};
    ASSERT_TRUE(eng_hot_nodes(&engine, &engine.hot, 4097));
    ASSERT_TRUE(eng_hot_ios(&engine, &engine.hot, 100));
    ASSERT_TRUE(eng_paged_reserve(&engine, &engine.hot.link_delay_hot, 1, 4, ENG_HOT_PAGE_SHIFT));
    ASSERT_TRUE(eng_bit_set(&engine, &engine.hot.node_active_bits, 4096, true));
    eng_graph_snapshot_t *parent = eng_graph_snapshot_capture(&engine.hot, NULL);
    ASSERT_NOT_NULL(parent);
    eng_graph_snapshot_t *image = eng_graph_snapshot_capture(&engine.hot, parent);
    ASSERT_NOT_NULL(image);
    ASSERT_EQ(27u, eng_graph_snapshot_shared_pages(image));
    eng_graph_snapshot_release(parent);
    ASSERT_FALSE(eng_graph_snapshot_fork(&engine, image, &engine.hot));
    eng_hot_destroy(&engine, &engine.hot);
    graph_worker_t jobs[] = {{image, 0, false}, {image, 1, false}};
    nmo_platform_thread_t threads[2];
    size_t n = 0;
    for (; n < 2; ++n)
        if (!nmo_platform_thread_start(&threads[n], run_fork, &jobs[n])) break;
    for (size_t i = 0; i < n; ++i) nmo_platform_thread_join(&threads[i]);
    ASSERT_EQ(2u, n);
    ASSERT_TRUE(jobs[0].ok && jobs[1].ok);
    ASSERT_TRUE(eng_graph_snapshot_fork(&engine, image, &engine.hot));
    eng_graph_snapshot_release(image);
    ASSERT_FALSE(eng_bit_get(&engine.hot.node_active_bits, 0));
    ASSERT_FALSE(eng_bit_get(&engine.hot.node_active_bits, 1));
    ASSERT_TRUE(eng_bit_get(&engine.hot.node_active_bits, 4096));
    eng_hot_destroy(&engine, &engine.hot);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(graph_snapshot, worker_writes_detach_only_touched_pages);
TEST_MAIN_END()
