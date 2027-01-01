#include "bb_fixture.h"
#include "engine/sdk/nmo_engine_block.h"
#include "engine/sdk/nmo_engine_object.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

typedef struct search_log {
    unsigned originals, replacements, redirects;
} search_log_t;

static int search_replacement(nmo_engine_block_t *block)
{
    /* Distinct observable effects keep the linker from folding both callbacks. */
    search_log_t *log = nmo_engine_block_user_data(block);
    log->replacements++;
    nmo_engine_block_activate_input(block, 0, false);
    return NMO_ENGINE_BR_OK;
}

TEST(engine_runtime_opt, hot_parameter_transitions_and_function_contract)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t counter = fixture_block(&f, NMO_GUID(0x998f000f, 0xf000f899), "Counter");
    nmo_object_id_t out = BLOCK_POUT(&f, counter, 0);
    fixture_input_int(&f, BLOCK_PIN(&f, counter, 0), 3);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    fixture_link(&f, f.script_in, BLOCK_IN(&f, counter, 0), 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_t *e = f.engine;
    eng_param_h h = {(uint32_t)eng_map_get(&e->param_map, out)};
    ASSERT_TRUE(h.idx < e->params.count);
    eng_param_t *p = &NMO_ARRAY_DATA(eng_param_t, &e->params)[h.idx];
    ASSERT_TRUE(eng_param_resize(e, p, 4));
    eng_param_store_u32_fast(e, h, 0x12345678u);
    ASSERT_EQ(4u, eng_param_size_tag(e, h));
    ASSERT_EQ(0u, (uintptr_t)eng_param_value_ro(e, h, NULL) % 16u);
    uint64_t epoch = e->vm_host->vm_epoch;
    /* SetValue with no explicit size may borrow the very slot it replaces. */
    ASSERT_EQ(NMO_OK, eng_param_write(e, p, eng_param_value_ro(e, h, NULL), 0));
    ASSERT_EQ(0x12345678u, eng_param_load_u32_fast(e, h));
    ASSERT_EQ(epoch, e->vm_host->vm_epoch);
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(e, 0, &cp));
#endif
    ASSERT_TRUE(eng_param_resize(e, p, 17));
    ASSERT_TRUE(e->vm_host->vm_epoch > epoch);
    ASSERT_EQ(ENG_PARAM_TAG_OVERFLOW, eng_param_size_tag(e, h));
    ASSERT_EQ(0, ((uint8_t *)eng_param_value_mut(e, h, NULL))[16]);
    ASSERT_TRUE(eng_param_resize(e, p, 16));
    ASSERT_EQ(16u, eng_param_size_tag(e, h));
    ASSERT_EQ(0x12345678u, eng_param_load_u32_fast(e, h));
    ASSERT_TRUE(eng_param_resize(e, p, 0));
    ASSERT_NULL(eng_param_value_ro(e, h, NULL));
    ASSERT_EQ(0u, eng_param_size_tag(e, h));
    int32_t index = eng_map_get(&e->node_map, counter);
    nmo_engine_block_t block = {.engine = e, .node = index};
    eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &e->nodes)[index];
    nmo_engine_block_set_function_intrinsic(&block, search_replacement, NMO_ENGINE_BLOCK_NO_REENTRY,
                                            NMO_ENGINE_INTRINSIC_NOP);
    ASSERT_EQ(NMO_ENGINE_BLOCK_NO_REENTRY, node->caps);
    ASSERT_EQ(NMO_ENGINE_INTRINSIC_NOP, node->intrinsic);
    nmo_engine_block_set_function(&block, search_replacement);
    ASSERT_EQ(0u, node->caps);
    ASSERT_EQ(NMO_ENGINE_INTRINSIC_NONE, node->intrinsic);
#ifdef NMO_HAS_CHECKPOINTS
    epoch = e->vm_host->vm_epoch;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, cp));
    ASSERT_TRUE(e->vm_host->vm_epoch > epoch);
    ASSERT_EQ(4u, eng_param_size_tag(e, h));
    ASSERT_EQ(0x12345678u, eng_param_load_u32_fast(e, h));
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
    ASSERT_EQ(1u, runs(&f, counter));
    nmo_engine_checkpoint_destroy(cp);
#endif
    fixture_end(&f);
}

static void compare_scalar_exit(bool shared)
{
    engine_fixture_t pair[2];
    nmo_object_id_t graph, output, producer, use;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = pair + i;
        fixture_begin(f);
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_graph(f->tx, f->script_id, "Producer", &graph));
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f->tx, graph, NMO_SCRIPT_EDIT_IO_OUTPUT, "Out", &output));
        producer = fixture_block_in(f, graph, NMO_GUID(0x47dc3232, 0x64bf203a), "Delta");
        use = fixture_block(f, NMO_GUID(0x15151652, 0xaeefffd5), "Use");
        fixture_link_in(f, graph, BLOCK_OUT(f, producer, 0), output, 0);
        fixture_link(f, output, BLOCK_IN(f, use, 0), 0);
        if (shared) {
            ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f->tx, BLOCK_POUT(f, producer, 0),
                                                                BLOCK_PIN(f, use, 0)));
        } else {
            fixture_input_int(f, BLOCK_PIN(f, use, 0), 73);
        }
        nmo_engine_options_t options = nmo_engine_options_default();
        options.exec_flags = NMO_ENGINE_EXEC_VERIFY_VM | (i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
        fixture_commit(f, &options);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f->engine, NMO_ENGINE_START_ALL));
    }
    for (int t = 0; t < 3; ++t) {
        nmo_engine_vm_frame_t frames[2];
        for (int i = 0; i < 2; ++i) {
            nmo_engine_t *e = pair[i].engine;
            eng_set_node_active(e, eng_map_get(&e->node_map, pair[i].script_id), true);
            eng_set_node_active(e, eng_map_get(&e->node_map, graph), true);
            eng_set_node_active(e, eng_map_get(&e->node_map, producer), true);
            ASSERT_EQ(NMO_OK, nmo_engine_step(e, (float)(16 + t)));
            ASSERT_TRUE(nmo_engine_vm_frame(e, &frames[i]));
        }
        ASSERT_EQ(frames[0].size, frames[1].size);
        ASSERT_EQ(0, memcmp(frames[0].bytes, frames[1].bytes, frames[0].size));
    }
#ifdef NMO_VM_GRAPH_SSA
    ASSERT_EQ(shared, pair[0].engine->vm_host->forwarded > 0);
#endif
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_runtime_opt, nested_scalar_exit_forwards_only_the_matching_slot)
{
    compare_scalar_exit(true);
    compare_scalar_exit(false);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_runtime_opt, nested_scalar_exit_forwards_only_the_matching_slot);
    REGISTER_TEST(engine_runtime_opt, hot_parameter_transitions_and_function_contract);
TEST_MAIN_END()
