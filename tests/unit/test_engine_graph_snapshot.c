#include "fail_once_allocator.h"
#include "engine_fixture.h"
#include "engine/nmo_engine_checkpoint_provider.h"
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
    ASSERT_TRUE(eng_paged_reserve(&engine, &engine.hot.link_delay_hot, 1, 4, ENG_BITMAP_PAGE_SHIFT + 1));
    ASSERT_TRUE(eng_bit_set(&engine, &engine.hot.node_active_bits, 4096, true));
    eng_graph_snapshot_t *parent = eng_graph_snapshot_capture(&engine.hot, NULL);
    ASSERT_NOT_NULL(parent);
    eng_graph_snapshot_t *image = eng_graph_snapshot_capture(&engine.hot, parent);
    ASSERT_NOT_NULL(image);
    /* 4097 nodes occupy 65 counter pages and two pages per bitmap.
     * The IO and link columns contribute one apiece. */
    ASSERT_EQ(65u, engine.hot.node_executions_hot.page_count);
    ASSERT_EQ(65u + 4u * 2u + 2u, eng_graph_snapshot_shared_pages(image));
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

typedef struct param_worker {
    eng_param_snapshot_t *image;
    uint32_t word;
    bool ok;
} param_worker_t;

static void destroy_params(nmo_engine_t *engine)
{
    nmo_array_dispose(&engine->heap_payloads);
    eng_paged_destroy(engine, &engine->param_slots);
    eng_paged_destroy(engine, &engine->param_tags);
}

static void run_param_fork(void *arg)
{
    param_worker_t *job = arg;
    nmo_allocator_t heap = nmo_allocator_default();
    nmo_engine_t engine = {.world_allocator = &heap};
    eng_param_h h = {1};
    eng_param_t param = {.slot_plus_one = 2, .value.size = 4};
    if (!eng_param_snapshot_fork(&engine, job->image)) return;
    void *slots = engine.param_slots.pages[0], *tags = engine.param_tags.pages[0];
    eng_param_store_u32_fast(&engine, h, job->word);
    eng_param_set_tag(&engine, h, 4);
    bool ok = slots != engine.param_slots.pages[0] && tags == engine.param_tags.pages[0] &&
              eng_param_resize(&engine, &param, 32) && param.value.payload &&
              eng_param_size_tag(&engine, h) == ENG_PARAM_TAG_OVERFLOW &&
              tags != engine.param_tags.pages[0] && eng_param_resize(&engine, &param, 8) &&
              !param.value.payload && eng_param_size_tag(&engine, h) == 8 &&
              eng_param_load_u32_fast(&engine, h) == job->word;
    eng_param_snapshot_t *child = eng_param_snapshot_capture(&engine, job->image);
    eng_param_release_data(&engine, &param);
    destroy_params(&engine);
    if (!child) return;
    job->ok = ok && eng_param_snapshot_shared_pages(child) == 2 &&
              eng_param_snapshot_fork(&engine, child);
    eng_param_snapshot_release(child);
    if (job->ok)
        job->ok = eng_param_reserve(&engine, 10 * ENG_HOT_PAGE_SIZE) &&
                  eng_param_size_tag(&engine, h) == 8 &&
                  eng_param_load_u32_fast(&engine, h) == job->word;
    destroy_params(&engine);
}

TEST(graph_snapshot, parameter_slots_and_tags_detach_independently)
{
    nmo_allocator_t heap = nmo_allocator_default();
    nmo_engine_t engine = {.world_allocator = &heap};
    ASSERT_TRUE(eng_param_reserve(&engine, 2 * ENG_HOT_PAGE_SIZE));
    eng_param_h h = {1};
    eng_param_set_tag(&engine, h, 4);
    eng_param_store_u32_fast(&engine, h, 17);
    eng_param_snapshot_t *parent = eng_param_snapshot_capture(&engine, NULL);
    ASSERT_NOT_NULL(parent);
    ASSERT_FALSE(eng_param_snapshot_fork(&engine, parent));
    destroy_params(&engine);
    param_worker_t jobs[] = {{parent, 31, false}, {parent, 59, false}};
    nmo_platform_thread_t threads[2];
    size_t n = 0;
    for (; n < 2; ++n)
        if (!nmo_platform_thread_start(&threads[n], run_param_fork, &jobs[n])) break;
    for (size_t i = 0; i < n; ++i) nmo_platform_thread_join(&threads[i]);
    ASSERT_EQ(2u, n);
    ASSERT_TRUE(jobs[0].ok && jobs[1].ok);

    fail_once_state_t fault = {.fail_at = 4};
    nmo_allocator_t allocator = fail_once_allocator(&fault);
    engine.world_allocator = &allocator;
    ASSERT_FALSE(eng_param_snapshot_fork(&engine, parent));
    ASSERT_TRUE(!engine.param_slots.pages && !engine.param_tags.pages);
    ASSERT_TRUE(eng_param_snapshot_fork(&engine, parent));
    eng_param_snapshot_release(parent);
    nmo_type_descriptor_t word_type = {.size = 4};
    eng_param_t output = {.slot_plus_one = 2, .value.size = 4, .type_desc = &word_type};
    fault.fail_at = fault.calls + 1;
    ASSERT_EQ(NMO_ERR_NOMEM, eng_publish_word(&engine, &output, 42));
    ASSERT_TRUE(engine.failed);
    ASSERT_EQ(17u, eng_param_load_u32_fast(&engine, h));
    engine.failed = false;
    fault.fail_at = fault.calls + 2;
    eng_param_t param = {.slot_plus_one = 2, .value.size = 4};
    ASSERT_FALSE(eng_param_resize(&engine, &param, 8));
    ASSERT_TRUE(engine.failed);
    ASSERT_EQ(4u, param.value.size);
    ASSERT_EQ(4u, eng_param_size_tag(&engine, h));
    ASSERT_EQ(17u, eng_param_load_u32_fast(&engine, h));
    engine.failed = false;
    /* The image has already gone away. Both slots are in its last shared
     * page and the source borrow must survive the destination barrier. */
    const uint8_t *borrow = eng_param_slot_ro(&engine, h.idx);
    eng_param_t dest = {.slot_plus_one = 3, .kind = ENG_PARAM_OUTPUT};
    ASSERT_EQ(NMO_OK, eng_param_write(&engine, &dest, borrow, 8));
    ASSERT_EQ(17u, eng_param_load_u32_fast(&engine, (eng_param_h){2}));
    ASSERT_EQ(1u, engine.param_borrow_count);
    eng_param_release_borrows(&engine);
    ASSERT_EQ(0u, engine.param_borrow_count);
    destroy_params(&engine);
}

TEST(graph_snapshot, large_transfer_survives_dictionary_replacement)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t id = fixture_block(&f, NMO_GUID(0x302561c4, 0x0d282980), "Nop");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, id, 0), 0);
    f.region_capacity = 8u * 1024u * 1024u;
    fixture_commit(&f, NULL);
    nmo_engine_t *e = f.engine;
    ASSERT_EQ(NMO_OK, nmo_engine_start(e, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
    /* The scratch queue is declared as a capacity-sized field stream.
     * Its logical length stays zero throughout these sibling captures. */
    enum { WORDS = 65536 };
    ASSERT_TRUE(NMO_ARRAY_RESERVE(int32_t, &e->scratch_io, WORDS, e->world_allocator));
    int32_t *words = NMO_ARRAY_DATA(int32_t, &e->scratch_io);
    memset(words, 0, e->scratch_io.capacity * sizeof(*words));
    nmo_engine_checkpoint_t *root = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_sector_root(e, 0, &root));
    nmo_engine_transfer_t *images[3];
    for (int j = 0; j < 3; ++j) {
        nmo_engine_transfer_begin(e);
        for (int i = 0; i < WORDS; ++i)
            words[i] = (i % 61 + 1) * (j == 2 ? 0x01010101 : 1);
        words[129] = j + 3;
        nmo_engine_checkpoint_stats_t stats;
        size_t bytes = 0;
        images[j] = nmo_engine_transfer_publish(e, root, 23, NULL, &bytes, NULL, &stats, NULL);
        ASSERT_NOT_NULL(images[j]);
        ASSERT_TRUE(bytes > 0);
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
    }
    nmo_engine_transfer_release(images[0]);
    for (int j = 2; j >= 1; --j) {
        ASSERT_FALSE(nmo_engine_transfer_apply(e, root, 24, images[j]));
        ASSERT_TRUE(nmo_engine_checkpoint_matches(e, root));
        ASSERT_TRUE(nmo_engine_transfer_apply(e, root, 23, images[j]));
        nmo_engine_transfer_release(images[j]);
        for (int i = 0; i < WORDS; ++i) {
            int value = i == 129 ? j + 3 : (i % 61 + 1) * (j == 2 ? 0x01010101 : 1);
            ASSERT_EQ(value, words[i]);
        }
        if (j == 1) {
            /* Forward the imported lanes after releasing the parent packet.
             * One changed lane shares a page with the previous residual. */
            nmo_engine_transfer_begin(e);
            words[256] ^= 0x1234;
            nmo_engine_checkpoint_stats_t stats;
            size_t bytes = 0;
            nmo_engine_transfer_t *child =
                nmo_engine_transfer_publish(e, root, 23, NULL, &bytes, NULL, &stats, NULL);
            ASSERT_NOT_NULL(child);
            for (int pass = 0; pass < 2; ++pass) {
                ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
                ASSERT_TRUE(nmo_engine_transfer_apply(e, root, 23, child));
                for (int i = 0; i < WORDS; ++i) {
                    int value = i == 129 ? 4 : i % 61 + 1;
                    ASSERT_EQ(i == 256 ? value ^ 0x1234 : value, words[i]);
                }
                words[WORDS - 1] = -1;
            }
            nmo_engine_transfer_release(child);
        }
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
    nmo_engine_checkpoint_destroy(root);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(graph_snapshot, large_transfer_survives_dictionary_replacement);
    REGISTER_TEST(graph_snapshot, parameter_slots_and_tags_detach_independently);
    REGISTER_TEST(graph_snapshot, worker_writes_detach_only_touched_pages);
TEST_MAIN_END()
