#include "engine_fixture.h"
#include "engine/nmo_engine_render.h"
#include "type/nmo_object_guids.h"
#include "object/builtin/nmo_behaviorlink_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "engine/nmo_engine_diagnostics.h"
#include "engine/sdk/nmo_engine_block.h"
#include "engine/sdk/nmo_engine_sound.h"
#include "engine/io/audio/audio.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_operations.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "type/nmo_type_guids.h"

#include <stdlib.h>
#include <string.h>

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)
#define GUID_COUNTER NMO_GUID(0x998f000f, 0xf000f899)

static void vm_start(engine_fixture_t *f, uint32_t flags)
{
    nmo_engine_options_t options = nmo_engine_options_default();
    options.exec_flags = flags | NMO_ENGINE_EXEC_VERIFY_VM;
    fixture_commit_nop(f, &options);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f->engine, NMO_ENGINE_START_ALL));
}

static void vm_pair_step(engine_fixture_t pair[2])
{
    nmo_engine_vm_frame_t frames[2];
    for (int i = 0; i < 2; ++i) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(pair[i].engine, 16));
        ASSERT_TRUE(nmo_engine_vm_frame(pair[i].engine, &frames[i]));
    }
    ASSERT_TRUE(frames[0].graphs > 0);
    ASSERT_EQ(0u, frames[1].graphs);
    ASSERT_TRUE(frames[0].size > 0);
    ASSERT_EQ(frames[0].size, frames[1].size);
    ASSERT_EQ(0, memcmp(frames[0].bytes, frames[1].bytes, frames[0].size));
}

typedef struct vm_order {
    nmo_object_id_t ids[8];
    int count;
    bool edit, rewired;
    nmo_object_id_t rewire;
} vm_order_t;

static int vm_record(nmo_engine_block_t *b)
{
    vm_order_t *log = nmo_engine_block_user_data(b);
    if (log->count < 8) log->ids[log->count++] = nmo_engine_block_id(b);
    nmo_engine_block_activate_input(b, 0, false);
    nmo_engine_block_activate_output(b, 0, true);
    if (log->rewire && log->count == 1)
        log->rewired = nmo_engine_replace_named_input_sources(b->engine, log->rewire, "New",
                                                              log->rewire, "Old");
    if (log->edit && log->count == 1)
        (void)nmo_engine_notify_behavior_settings_edited(b->engine, log->ids[0], NULL);
    return NMO_ENGINE_BR_OK;
}

static void vm_bind_recorder(engine_fixture_t *f, vm_order_t *log)
{
    const nmo_engine_block_desc_t desc = {
        .guid = GUID_NOP, .name = "Record", .function = vm_record, .user_data = log
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f->engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f->engine, NMO_ENGINE_START_ALL));
}

TEST(engine_vm, equal_priority_fanout_is_lifo)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t a = fixture_block(&f, GUID_NOP, "A");
    nmo_object_id_t b = fixture_block(&f, GUID_NOP, "B");
    nmo_object_id_t c = fixture_block(&f, GUID_NOP, "C");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, a, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, a, 0), BLOCK_IN(&f, b, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, a, 0), BLOCK_IN(&f, c, 0), 0);
    fixture_commit_bare(&f, NULL);
    vm_order_t log = {0};
    vm_bind_recorder(&f, &log);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_TRUE(f.engine->vm_host->graphs > 0);
    ASSERT_EQ(3, log.count);
    ASSERT_EQ(a, log.ids[0]);
    ASSERT_EQ(c, log.ids[1]);
    ASSERT_EQ(b, log.ids[2]);
    fixture_end(&f);
}

TEST(engine_vm, entry_self_loop_clears_before_it_fires)
{
    engine_fixture_t pair[2];
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
        nmo_object_id_t sink = fixture_block(f, GUID_NOP, "Sink");
        nmo_object_id_t edge = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_behavior_link(f->tx, f->script_id, f->script_in,
                                                            BLOCK_IN(f, sink, 0), 0, &edge));
        fixture_link(f, f->script_in, BLOCK_IN(f, sink, 0), 1);
        /* Only a loaded graph can have its input as the destination. */
        nmo_behaviorlink_set_out_io_id(fixture_state(f, edge), f->script_in);
        nmo_engine_options_t options = nmo_engine_options_default();
        options.exec_flags = NMO_ENGINE_EXEC_VERIFY_VM | (i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
        fixture_commit_nop(f, &options);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f->engine, NMO_ENGINE_START_ALL));
    }
    vm_pair_step(pair);
    for (int i = 0; i < 2; ++i) {
        ASSERT_TRUE(nmo_engine_io_is_active(pair[i].engine, pair[i].script_in));
        fixture_end(&pair[i]);
    }
}

static void vm_copy_hook(const nmo_engine_t *e, nmo_object_id_t dst, void *to, size_t size,
                         nmo_object_id_t src, const void *from, size_t len, void *data)
{
    (void)e;
    (void)src;
    (void)dst;
    ++*(int *)data;
    if (size == len && size) memcpy(to, from, len);
}

TEST(engine_vm, repeated_publication_repairs_an_independently_written_leaf)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t src = fixture_block(&f, GUID_COUNTER, "Producer");
    nmo_object_id_t dst = fixture_block(&f, GUID_COUNTER, "Leaf");
    nmo_object_id_t from = BLOCK_POUT(&f, src, 0), to = BLOCK_POUT(&f, dst, 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, from, to));
    fixture_commit_nop(&f, NULL);
    const uint32_t words[] = {0x80000000u, 0x7fc01234u};
    for (unsigned j = 0; j < 2; ++j) {
        uint32_t replacement = 0, read = 0;
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, from, words + j, 4));
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, to, &replacement, 4));
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, from, words + j, 4));
        read_value(&f, to, &read, 4);
        ASSERT_EQ(words[j], read);
    }
    /* Changing the output width also changes the publication plan.
       Repeating the same vector must still repair a stale leaf. */
    const uint32_t vector[3] = {0x80000000u, 0x7fc01234u, 0x3f800000u};
    uint32_t leaf[3] = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, from, vector, sizeof(vector)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, to, leaf, sizeof(leaf)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, from, vector, sizeof(vector)));
    read_value(&f, to, leaf, sizeof(leaf));
    ASSERT_MEM_EQ(vector, leaf, sizeof(leaf));
    int copies = 0;
    eng_param_t *params = f.engine->params.data;
    nmo_engine_param_delete_hooks_t hooks = {
        .type = params[eng_map_get(&f.engine->param_map, from)].type,
        .copy_value = vm_copy_hook, .user_data = &copies
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_param_delete_hooks(f.engine, &hooks));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, from, words + 1, 4));
    ASSERT_EQ(1, copies);
    fixture_end(&f);
}

TEST(engine_vm, publish_diamond_repeats_join_and_hooks_disable_lowering)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t ids[4];
    for (int i = 0; i < 4; ++i) {
        nmo_object_id_t block = fixture_block(&f, GUID_COUNTER, "Count");
        ids[i] = BLOCK_POUT(&f, block, 0);
    }
    for (unsigned i = 1; i <= 2; ++i) {
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, ids[0], ids[i]));
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, ids[i], ids[3]));
    }
    fixture_commit_nop(&f, NULL);
    nmo_engine_t *e = f.engine;
    eng_param_h slots[4];
    for (int i = 0; i < 4; ++i) slots[i].idx = eng_map_get(&e->param_map, ids[i]);
    eng_publish_plan_t plan;
#ifdef NMO_KERNEL_PROBE_COPIES
    ASSERT_FALSE(eng_param_publish_plan(e, slots[0], &plan));
#else
    ASSERT_TRUE(eng_param_publish_plan(e, slots[0], &plan));
    ASSERT_EQ(4u, plan.count);
    ASSERT_EQ(slots[1].idx, plan.dest[0].idx);
    ASSERT_EQ(slots[3].idx, plan.dest[1].idx);
    ASSERT_EQ(slots[2].idx, plan.dest[2].idx);
    ASSERT_EQ(slots[3].idx, plan.dest[3].idx);
#endif
    const void *borrowed = eng_param_value_ro(e, slots[1], NULL);
    ASSERT_NOT_NULL(borrowed);
    eng_param_store_u32_fast(e, slots[0], 123);
    ASSERT_TRUE(borrowed == eng_param_value_ro(e, slots[1], NULL));
    int copies = 0;
    nmo_engine_param_delete_hooks_t hooks = {
        .type = NMO_ARRAY_DATA(eng_param_t, &e->params)[slots[0].idx].type,
        .copy_value = vm_copy_hook, .user_data = &copies
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_param_delete_hooks(e, &hooks));
    ASSERT_FALSE(eng_param_publish_plan(e, slots[0], &plan));
    ASSERT_EQ(NMO_OK, nmo_engine_start(e, NMO_ENGINE_START_ALL));
    copies = 0;
    int value = 42;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(e, ids[0], &value, sizeof(value)));
    ASSERT_EQ(4, copies);
    ASSERT_EQ(42u, eng_param_load_u32_fast(e, slots[3]));
    fixture_end(&f);
}

#include "object/builtin/nmo_group_schemas.h"
#include "engine/sdk/nmo_engine_object.h"

static int vm_leaf_change(nmo_engine_block_t *block)
{
    vm_order_t *log = nmo_engine_block_user_data(block);
    ++log->count;
    if (log->count == 2) {
        nmo_engine_block_set_function(block, vm_record);
        nmo_engine_block_activate_output(block, 0, true);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

TEST(engine_vm, single_host_region_resumes_after_replacement)
{
    engine_fixture_t pair[2];
    vm_order_t log[2] = {0};
    nmo_object_id_t id = 0;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = pair + i;
        fixture_begin(f);
        id = fixture_block(f, GUID_NOP, "Host");
        nmo_engine_options_t o = nmo_engine_options_default();
        o.exec_flags = NMO_ENGINE_EXEC_VERIFY_VM | (i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
        fixture_commit_bare(f, &o);
        const nmo_engine_block_desc_t desc = {
            .guid = GUID_NOP, .name = "Host", .function = vm_leaf_change, .user_data = log + i
        };
        ASSERT_EQ(NMO_OK, nmo_engine_register_block(f->engine, &desc));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f->engine, NMO_ENGINE_START_ALL));
        eng_set_node_active(f->engine, eng_map_get(&f->engine->node_map, id), true);
    }
    vm_pair_step(pair);
    uint32_t root = (uint32_t)eng_map_get(&pair->engine->node_map, pair->script_id);
    ASSERT_TRUE(pair->engine->vm_host->vm_cache[root].plan->proto.host_leaf);
    vm_pair_step(pair);
    ASSERT_EQ(1u, pair->engine->vm_host->osr_exits);
    ASSERT_FALSE(nmo_engine_io_is_active(pair->engine, BLOCK_OUT(pair, id, 0)));
    vm_pair_step(pair);
    ASSERT_EQ(3, log[0].count);
    ASSERT_EQ(3, log[1].count);
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, editing_callback_resumes_after_fanout_with_exact_budget)
{
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t a = fixture_block(&f, GUID_NOP, "Edit");
        nmo_object_id_t b = fixture_block(&f, GUID_NOP, "Loop");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, a, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, a, 0), BLOCK_IN(&f, b, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, b, 0), BLOCK_IN(&f, b, 0), 0);
        nmo_engine_options_t o = nmo_engine_options_default();
        o.max_iterations = 3;
        o.fail_on = NMO_ENGINE_FAIL_INFINITE_LOOP;
        if (i) o.exec_flags = NMO_ENGINE_EXEC_DISABLE_VM;
        fixture_commit_bare(&f, &o);
        vm_order_t log = {.edit = true};
        vm_bind_recorder(&f, &log);
        ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_engine_step(f.engine, 16));
        ASSERT_EQ(i ? 0u : 1u, f.engine->vm_host->osr_exits);
        ASSERT_EQ(4, log.count);
        ASSERT_EQ(a, log.ids[0]);
        ASSERT_EQ(b, log.ids[1]);
        ASSERT_EQ(3u, runs(&f, b));
        fixture_end(&f);
    }
}

#ifdef NMO_HAS_CHECKPOINTS
TEST(engine_vm, restore_pending_script_request)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 8u * 1024u * 1024u;
    nmo_object_id_t a = fixture_block(&f, GUID_NOP, "Pulse");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, a, 0), 0);
    vm_start(&f, 0);
    for (int i = 0; i < 2; ++i)
        ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, false, false));
    ASSERT_EQ(1u, f.engine->pending_scripts);
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0, &cp));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(1u, f.engine->pending_scripts);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(0u, f.engine->pending_scripts);
    ASSERT_EQ(1u, runs(&f, a));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    ASSERT_EQ(1u, f.engine->pending_scripts);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(0u, f.engine->pending_scripts);
    ASSERT_EQ(0u, runs(&f, a));
    nmo_engine_checkpoint_destroy(cp);
    fixture_end(&f);
}

TEST(engine_vm, restore_invalidates_host_cache_and_replays_same_frame)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 8u * 1024u * 1024u;
    nmo_object_id_t a = fixture_block(&f, GUID_NOP, "Pulse");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, a, 0), 0);
    vm_start(&f, 0);
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0, &cp));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    nmo_engine_vm_frame_t first, second;
    ASSERT_TRUE(nmo_engine_vm_frame(f.engine, &first));
    ASSERT_TRUE(first.size && first.graphs);
    uint8_t *snapshot = malloc(first.size);
    ASSERT_NOT_NULL(snapshot);
    memcpy(snapshot, first.bytes, first.size);
    int32_t child = eng_map_get(&f.engine->node_map, a);
    eng_set_node_wait_msg(f.engine, child, true);
    eng_set_node_active(f.engine, child, true);
    uint64_t before = f.engine->vm_host->vm_epoch;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    ASSERT_TRUE(before < f.engine->vm_host->vm_epoch);
    ASSERT_TRUE(nmo_engine_vm_frame(f.engine, &second));
    ASSERT_EQ(0u, second.size);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_TRUE(nmo_engine_vm_frame(f.engine, &second));
    ASSERT_EQ(first.compiled, second.compiled);
    ASSERT_TRUE(f.engine->vm_host->rebound > 0);
    ASSERT_EQ(first.size, second.size);
    ASSERT_EQ(0, memcmp(snapshot, second.bytes, second.size));
    /* A function edit forbids reusing the program across the same restore. */
    uint64_t rebound = f.engine->vm_host->rebound;
    nmo_engine_block_t block = {.engine = f.engine, .node = child};
    nmo_engine_block_set_function(&block, vm_record);
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_TRUE(nmo_engine_vm_frame(f.engine, &second));
    ASSERT_EQ(rebound, f.engine->vm_host->rebound);
    ASSERT_TRUE(second.compiled > first.compiled);
    ASSERT_EQ(first.size, second.size);
    ASSERT_EQ(0, memcmp(snapshot, second.bytes, second.size));
    free(snapshot);
    nmo_engine_checkpoint_destroy(cp);
    fixture_end(&f);
}
#endif

TEST(engine_vm, replacing_named_sources_resumes_with_updated_input)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t a = fixture_block(&f, GUID_NOP, "Replace");
    nmo_object_id_t b = fixture_block(&f, GUID_COUNTER, "Consumer");
    nmo_object_id_t old = 0, replacement = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Old", &old));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "New", &replacement));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, old, BLOCK_PIN(&f, b, 0)));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, a, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, a, 0), BLOCK_IN(&f, b, 0), 0);
    fixture_commit_bare(&f, NULL);
    vm_order_t log = {.rewire = f.script_id};
    vm_bind_recorder(&f, &log);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_TRUE(log.rewired);
    ASSERT_EQ(1u, f.engine->vm_host->osr_exits);
    ASSERT_EQ(1u, runs(&f, b));
    nmo_engine_block_t block = {.engine = f.engine, .node = eng_map_get(&f.engine->node_map, b)};
    ASSERT_EQ(replacement, nmo_engine_block_input_source(&block, 0));
    fixture_end(&f);
}

TEST(engine_vm, fanout_consumes_unconnected_outputs_across_mask_limit)
{
    for (unsigned width = 16; width <= 17; ++width) {
        engine_fixture_t pair[2];
        nmo_object_id_t source = 0, sink = 0;
        for (int i = 0; i < 2; ++i) {
            engine_fixture_t *f = &pair[i];
            fixture_begin(f);
            source = fixture_block(f, GUID_NOP, "Fanout");
            nmo_object_id_t last = 0;
            for (unsigned j = 1; j < width; ++j)
                ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f->tx, source, NMO_SCRIPT_EDIT_IO_OUTPUT, "Pulse", &last));
            sink = fixture_block(f, GUID_NOP, "Last");
            fixture_link(f, f->script_in, BLOCK_IN(f, source, 0), 0);
            fixture_link(f, last, BLOCK_IN(f, sink, 0), 0);
            vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
        }
        vm_pair_step(pair);
        ASSERT_EQ(1u, runs(pair, sink));
        for (unsigned j = 0; j < width; ++j)
            ASSERT_FALSE(nmo_engine_io_is_active(pair->engine, BLOCK_OUT(pair, source, j)));
        fixture_end(pair);
        fixture_end(pair + 1);
    }
}

TEST(engine_vm, local_word_reads_follow_resizes_and_preserve_short_tails)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t id = fixture_block(&f, GUID_NOP, "Locals"), local;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Value", &local));
    vm_start(&f, 0);
    nmo_engine_block_t block = {.engine = f.engine, .node = eng_map_get(&f.engine->node_map, id)};
    const size_t sizes[] = {4, 32, 2, 4};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
        uint8_t src[32], dst[4] = {0}, expected[4] = {0};
        memset(src, (int)i + 1, sizeof(src));
        memcpy(expected, src, sizes[i] < sizeof(dst) ? sizes[i] : sizeof(dst));
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local, src, sizes[i]));
        ASSERT_EQ(NMO_OK, nmo_engine_block_get_local_value(&block, 0, dst, sizeof(dst)));
        ASSERT_EQ(0, memcmp(expected, dst, sizeof(dst)));
    }
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_engine_block_get_local_value(&block, 0, NULL, 4));
    fixture_end(&f);
}

static int vm_read_and_rewire(nmo_engine_block_t *b)
{
    nmo_engine_block_activate_input(b, 0, false);
    int32_t value = 0;
    nmo_engine_block_get_input_value(b, 0, &value, sizeof(value));
    int32_t scratch[4] = {0};
    if (!nmo_engine_block_try_read_inputs(b, 0, 1, 4, scratch) || scratch[0] != value ||
        nmo_engine_block_try_read_inputs(b, 0, 2, 4, scratch) ||
        nmo_engine_block_try_read_inputs(b, 0, 1, 16, scratch) ||
        nmo_engine_block_try_read_inputs(b, 0, UINT32_MAX, 4, scratch) ||
        nmo_engine_block_try_read_inputs(b, UINT32_MAX, 1, 4, scratch))
        return NMO_ENGINE_BR_GENERICERROR;
    if (value == 22) {
        /* Both changes happen before returning to the VM's epoch check. */
        uint32_t large[5] = {33};
        nmo_engine_block_set_input_source_value(b, 0, large, sizeof(large));
        nmo_engine_block_get_input_value(b, 0, &value, sizeof(value));
        if (value != 33 || nmo_engine_block_try_read_inputs(b, 0, 1, 4, scratch))
            return NMO_ENGINE_BR_GENERICERROR;
        const eng_node_t *nodes = b->engine->nodes.data;
        nmo_object_id_t graph = nodes[nodes[b->node].parent].id;
        nmo_engine_replace_named_input_sources(b->engine, graph, "New", graph, "Old");
        if (nmo_engine_block_try_read_inputs(b, 0, 1, 4, scratch)) return NMO_ENGINE_BR_GENERICERROR;
        nmo_engine_block_get_input_value(b, 0, &value, sizeof(value));
    }
    nmo_engine_block_set_output_value(b, 0, &value, sizeof(value));
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

TEST(engine_vm, bound_inputs_follow_in_call_resize_and_rewire)
{
    engine_fixture_t f;
    fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    nmo_object_id_t block = fixture_block(&f, GUID_NOP, "Read"), old, next, out;
    fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Old", &old));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "New", &next));
    for (unsigned i = 0; i < ENG_VM_MIN_BOUND_INPUTS; ++i) {
        nmo_object_id_t pin;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, block, NMO_SCRIPT_EDIT_PARAM_IN,
                                                        CKPGUID_INT, "Value", &pin));
        if (!i) ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, old, pin));
    }
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, block, NMO_SCRIPT_EDIT_PARAM_OUT,
                                                    CKPGUID_INT, "Read", &out));
    fixture_commit_bare(&f, NULL);
    const nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Read", .function = vm_read_and_rewire};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block_ex(f.engine, &desc, NMO_ENGINE_BLOCK_CHECKPOINT_SAFE));
    int32_t value = 11;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, old, &value, sizeof(value)));
    value = 44;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, next, &value, sizeof(value)));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    read_value(&f, out, &value, sizeof(value));
    ASSERT_EQ(11, value);
    uint32_t index = eng_map_get(&f.engine->node_map, block);
    ASSERT_NOT_NULL(f.engine->vm_host->vm_cache[index].inputs);
    ASSERT_EQ((uint32_t)eng_map_get(&f.engine->param_map, old),
              f.engine->vm_host->vm_cache[index].inputs->source[0].idx);
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0, &cp));
#endif
    value = 22;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, old, &value, sizeof(value)));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    read_value(&f, out, &value, sizeof(value));
    ASSERT_EQ(44, value);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ((uint32_t)eng_map_get(&f.engine->param_map, next),
              f.engine->vm_host->vm_cache[index].inputs->source[0].idx);
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    value = 55;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, old, &value, sizeof(value)));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    read_value(&f, out, &value, sizeof(value));
    ASSERT_EQ(55, value);
    nmo_engine_checkpoint_destroy(cp);
#endif
    fixture_end(&f);
}

static int vm_read_full_span(nmo_engine_block_t *b)
{
    uint32_t words[64];
    for (unsigned first = 0; first <= 1; ++first) {
        if (!nmo_engine_block_try_read_inputs(b, first, 64 - first, 4, words))
            return NMO_ENGINE_BR_GENERICERROR;
        for (unsigned i = first; i < 64; ++i)
            if (words[i - first] != 100 + i) return NMO_ENGINE_BR_GENERICERROR;
    }
    uint32_t large[5] = {999};
    nmo_engine_block_set_input_source_value(b, 63, large, sizeof(large));
    if (nmo_engine_block_try_read_inputs(b, 0, 64, 4, words) ||
        !nmo_engine_block_try_read_inputs(b, 0, 63, 4, words)) return NMO_ENGINE_BR_GENERICERROR;
    nmo_engine_block_set_output_value(b, 0, &words[62], sizeof(words[62]));
    return NMO_ENGINE_BR_OK;
}

TEST(engine_vm, bound_inputs_split_full_mask_across_pages)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t block = fixture_block(&f, GUID_NOP, "Read"), src[64], out;
    fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 0);
    for (unsigned i = 0; i < (1u << ENG_HOT_PAGE_SHIFT) - 32; ++i) {
        nmo_object_id_t pad;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                        CKPGUID_INT, "Pad", &pad));
    }
    for (unsigned i = 0; i < 64; ++i)
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                        CKPGUID_INT, "Word", &src[i]));
    for (unsigned i = 0; i < 64; ++i) {
        nmo_object_id_t pin;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, block, NMO_SCRIPT_EDIT_PARAM_IN,
                                                        CKPGUID_INT, "Value", &pin));
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, src[i], pin));
    }
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, block, NMO_SCRIPT_EDIT_PARAM_OUT,
                                                    CKPGUID_INT, "Read", &out));
    fixture_commit_bare(&f, NULL);
    const nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Read", .function = vm_read_full_span};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block_ex(f.engine, &desc, NMO_ENGINE_BLOCK_CHECKPOINT_SAFE));
    for (uint32_t i = 0; i < 64; ++i) {
        uint32_t value = 100 + i;
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, src[i], &value, sizeof(value)));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    uint32_t value = 0;
    read_value(&f, out, &value, sizeof(value));
    ASSERT_EQ(162, value);
    const eng_vm_inputs_t *map = f.engine->vm_host->vm_cache[eng_map_get(&f.engine->node_map, block)].inputs;
    ASSERT_NOT_NULL(map);
    ASSERT_TRUE(map->contiguous == UINT64_MAX - 1);
    ASSERT_TRUE((map->source[0].idx >> ENG_HOT_PAGE_SHIFT) != (map->source[63].idx >> ENG_HOT_PAGE_SHIFT));
    fixture_end(&f);
}

static int vm_read_shared(nmo_engine_block_t *b)
{
    int32_t words[2];
    if (!nmo_engine_block_try_read_inputs(b, 0, 2, 4, words) || words[0] != words[1])
        return NMO_ENGINE_BR_GENERICERROR;
    int32_t value = words[0] + 1;
    nmo_engine_block_set_input_source_value(b, 0, &value, sizeof(value));
    if (!nmo_engine_block_try_read_inputs(b, 0, 2, 4, words) || words[1] != value)
        return NMO_ENGINE_BR_GENERICERROR;
    nmo_engine_block_set_output_value(b, 0, &words[1], sizeof(words[1]));
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

TEST(engine_vm, shared_pin_reads_live_writes_through_direct_alias)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t block = fixture_block(&f, GUID_NOP, "Read"), shared, src, out;
    fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_IN,
                                                    CKPGUID_INT, "Shared", &shared));
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, shared, &src));
    for (int i = 0; i < 2; ++i) {
        nmo_object_id_t pin;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, block, NMO_SCRIPT_EDIT_PARAM_IN,
                                                        CKPGUID_INT, "Value", &pin));
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, i ? shared : src, pin));
    }
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, block, NMO_SCRIPT_EDIT_PARAM_OUT,
                                                    CKPGUID_INT, "Read", &out));
    fixture_commit_bare(&f, NULL);
    const nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Read", .function = vm_read_shared};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block_ex(f.engine, &desc, NMO_ENGINE_BLOCK_CHECKPOINT_SAFE));
    int32_t value = 7;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, src, &value, sizeof(value)));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int i = 0; i < 2; ++i) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        read_value(&f, out, &value, sizeof(value));
        ASSERT_EQ(8 + i, value);
    }
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_vm, single_host_region_resumes_after_replacement);
    REGISTER_TEST(engine_vm, shared_pin_reads_live_writes_through_direct_alias);
    REGISTER_TEST(engine_vm, fanout_consumes_unconnected_outputs_across_mask_limit);
    REGISTER_TEST(engine_vm, local_word_reads_follow_resizes_and_preserve_short_tails);
    REGISTER_TEST(engine_vm, bound_inputs_follow_in_call_resize_and_rewire);
    REGISTER_TEST(engine_vm, bound_inputs_split_full_mask_across_pages);
    REGISTER_TEST(engine_vm, replacing_named_sources_resumes_with_updated_input);
    REGISTER_TEST(engine_vm, equal_priority_fanout_is_lifo);
    REGISTER_TEST(engine_vm, entry_self_loop_clears_before_it_fires);
    REGISTER_TEST(engine_vm, repeated_publication_repairs_an_independently_written_leaf);
    REGISTER_TEST(engine_vm, publish_diamond_repeats_join_and_hooks_disable_lowering);
    REGISTER_TEST(engine_vm, editing_callback_resumes_after_fanout_with_exact_budget);
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_vm, restore_invalidates_host_cache_and_replays_same_frame);
    REGISTER_TEST(engine_vm, restore_pending_script_request);
#endif
TEST_MAIN_END()
