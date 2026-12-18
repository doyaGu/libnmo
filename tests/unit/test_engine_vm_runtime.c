#include "engine_fixture.h"
#include "engine/sdk/nmo_engine_block.h"
#include "engine/sdk/nmo_engine_object.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)

typedef struct search_log {
    unsigned originals, replacements, redirects;
} search_log_t;

static int search_test_original(nmo_engine_block_t *block)
{
    search_log_t *log = nmo_engine_block_user_data(block);
    log->originals++;
    nmo_engine_block_activate_input(block, 0, false);
    return NMO_ENGINE_BR_OK;
}

static int search_test_flow(nmo_engine_block_t *block)
{
    search_log_t *log = nmo_engine_block_user_data(block);
    log->redirects++;
    nmo_engine_block_activate_input(block, 0, false);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static int search_replacement(nmo_engine_block_t *block)
{
    /* Distinct observable effects keep the linker from folding both callbacks. */
    search_log_t *log = nmo_engine_block_user_data(block);
    log->replacements++;
    nmo_engine_block_activate_input(block, 0, false);
    return NMO_ENGINE_BR_OK;
}

static int search_load_rebind(nmo_engine_block_t *block, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD) nmo_engine_block_set_function(block, search_replacement);
    return NMO_ENGINE_BR_OK;
}

static int search_test_rebind(nmo_engine_block_t *block, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_EDITED) nmo_engine_block_set_function(block, search_replacement);
    return NMO_ENGINE_BR_OK;
}

static void check_search_leaf(bool replace_at_load)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t id = fixture_block(&f, GUID_NOP, "Overlay");
    ASSERT_TRUE(id != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, id, 0), 0);
    fixture_commit_bare(&f, NULL);
    search_log_t log = {0};
    const nmo_engine_block_desc_t desc = {
        .guid = GUID_NOP, .name = "Overlay", .function = search_test_original,
        .callback = replace_at_load ? search_load_rebind : search_test_rebind, .user_data = &log,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_register_search_leaf(f.engine, GUID_NOP,
              search_test_original, search_test_flow));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, nmo_engine_block_executions(f.engine));
    if (!replace_at_load) {
        ASSERT_EQ(1u, log.redirects);
        ASSERT_EQ(0u, log.replacements);
        ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_edited(f.engine, id, NULL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    }
    ASSERT_EQ(replace_at_load ? 0u : 1u, log.redirects);
    ASSERT_EQ(0u, log.originals);
    ASSERT_EQ(1u, log.replacements);
    fixture_end(&f);
}

TEST(engine, search_leaf_rechecks_the_live_function)
{
    check_search_leaf(true);
    check_search_leaf(false);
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

static int grow_behavior_rows(nmo_engine_block_t *b)
{
    uint32_t *calls = nmo_engine_block_user_data(b);
    nmo_engine_block_activate_input(b, 0, false);
    if ((*calls)++ == 0) {
        /* Relocate the sparse slice while the manager is walking its owner. */
        for (unsigned i = 0; i < 64; ++i) {
            nmo_object_id_t id = nmo_engine_object_create(b->engine, NMO_CID_3DENTITY, "Extra", true);
            if (!id || !eng_beobject_ensure(b->engine, id)) return NMO_ENGINE_BR_GENERICERROR;
        }
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

TEST(engine_runtime_opt, scheduler_refreshes_rows_after_a_callback)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t block = fixture_block(&f, GUID_NOP, "Grow");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 0);
    fixture_commit_bare(&f, NULL);
    uint32_t calls = 0;
    const nmo_engine_block_desc_t desc = {
        .guid = GUID_NOP, .name = "Grow", .function = grow_behavior_rows, .user_data = &calls,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    uint32_t generation = f.engine->beobject_generation;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_TRUE(f.engine->beobject_generation >= generation + 64u);
    ASSERT_EQ(1u, calls);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(2u, calls);
    fixture_end(&f);
}

static int hide_successor(nmo_engine_block_t *b)
{
    nmo_object_id_t *target = nmo_engine_block_user_data(b);
    nmo_engine_block_activate_input(b, 0, false);
    nmo_engine_block_activate_output(b, 0, true);
    if (*target && nmo_world_set_hidden(b->engine->world, *target, true) != NMO_OK)
        return NMO_ENGINE_BR_GENERICERROR;
    return NMO_ENGINE_BR_OK;
}

TEST(engine_runtime_opt, vm_child_visibility_changes_during_host_call)
{
    engine_fixture_t f;
    fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    nmo_object_id_t first = fixture_block(&f, GUID_NOP, "First");
    nmo_object_id_t next = fixture_block(&f, GUID_NOP, "Next");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, first, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, first, 0), BLOCK_IN(&f, next, 0), 0);
    fixture_commit_bare(&f, NULL);
    nmo_object_id_t target = next;
    const nmo_engine_block_desc_t desc = {
        .guid = GUID_NOP, .name = "Hide", .function = hide_successor, .user_data = &target,
    };
    nmo_engine_t *e = f.engine;
    ASSERT_EQ(NMO_OK, nmo_engine_register_block_ex(e, &desc, NMO_ENGINE_BLOCK_CHECKPOINT_SAFE));
    ASSERT_EQ(NMO_OK, nmo_engine_start(e, NMO_ENGINE_START_ALL));
    uint64_t version = e->world->visibility_version;
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(e, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &cp));
#endif
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16));
    ASSERT_TRUE(e->vm_host->osr_exits > 0);
    ASSERT_TRUE(e->world->visibility_version > version);
    ASSERT_EQ(1u, nmo_engine_block_executions(e));
    ASSERT_FALSE(nmo_world_has(e->world, next));
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, cp));
    ASSERT_EQ(version, e->world->visibility_version);
    target = 0;
    ASSERT_TRUE(nmo_world_has(e->world, next));
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16));
    ASSERT_EQ(2u, nmo_engine_block_executions(e));
    nmo_engine_checkpoint_destroy(cp);
#endif
    fixture_end(&f);
}

typedef struct queue_observation {
    nmo_object_id_t trigger;
    uint32_t used;
    nmo_object_id_t rows[8][7];
} queue_observation_t;

static int observe_ready_queue(nmo_engine_block_t *b)
{
    queue_observation_t *log = nmo_engine_block_user_data(b);
    nmo_engine_t *e = b->engine;
    const eng_node_t *nodes = e->nodes.data;
    const eng_node_t *graph = &nodes[nodes[b->node].parent];
    if (log->used >= 8 || graph->stack_count > 5 || eng_node_in_stack(e, b->node))
        return NMO_ENGINE_BR_GENERICERROR;
    nmo_object_id_t *row = log->rows[log->used++];
    row[0] = nodes[b->node].id;
    row[1] = graph->stack_count;
    for (uint32_t i = 0; i < graph->stack_count; ++i) {
        int32_t index = *eng_index(e, graph->first_stack + i);
        if (!eng_node_in_stack(e, index)) return NMO_ENGINE_BR_GENERICERROR;
        row[i + 2] = nodes[index].id;
    }
    nmo_engine_block_activate_input(b, 0, false);
    if (log->used <= 3) return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    if (row[0] == log->trigger) nmo_engine_block_activate_output(b, 0, true);
    return NMO_ENGINE_BR_OK;
}

TEST(engine_runtime_opt, vm_ready_prefix_tracks_pops_and_equal_priority_insertions)
{
    queue_observation_t logs[2] = {0};
    for (unsigned i = 0; i < 2; ++i) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t ids[5];
        for (int j = 0; j < 5; ++j) ids[j] = fixture_block(&f, GUID_NOP, "Observe");
        for (int j = 0; j < 3; ++j) fixture_link(&f, f.script_in, BLOCK_IN(&f, ids[j], 0), 0);
        for (int j = 3; j < 5; ++j)
            fixture_link(&f, BLOCK_OUT(&f, ids[1], 0), BLOCK_IN(&f, ids[j], 0), 0);
        logs[i].trigger = ids[1];
        nmo_engine_options_t options = nmo_engine_options_default();
        if (i) options.exec_flags |= NMO_ENGINE_EXEC_DISABLE_VM;
        fixture_commit_bare(&f, &options);
        const nmo_engine_block_desc_t desc = {
            .guid = GUID_NOP, .name = "Observe", .function = observe_ready_queue, .user_data = &logs[i],
        };
        ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_EQ(3u, logs[i].used);
        /* No entry pulses. The second caller inserts two new siblings
           ahead of the last surviving member of the original stack. */
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_EQ(8u, logs[i].used);
        ASSERT_EQ(ids[4], logs[i].rows[5][0]);
        ASSERT_EQ(ids[3], logs[i].rows[5][3]);
        ASSERT_EQ(ids[2], logs[i].rows[5][2]);
        if (!i) ASSERT_TRUE(f.engine->vm_host->graphs >= 2);
        fixture_end(&f);
    }
    ASSERT_EQ(0, memcmp(logs[0].rows, logs[1].rows, sizeof(logs[0].rows)));
}

/* Test-only call counters distinguish a cache hit from recomputation. */
static unsigned decode_count;
static uint32_t decoded_words[2];

static void decode_words(nmo_engine_block_t *b, void *data)
{
    ++decode_count;
    uint32_t *words = data;
    words[0] = words[1] = 0;
    nmo_engine_block_get_input_value(b, 1, words, 4);
    nmo_engine_block_get_local_value(b, 0, words + 1, 4);
}

static unsigned resumed_decodes;

static int decode_block(nmo_engine_block_t *b)
{
    if (nmo_engine_block_resume_parameters(b, 2, 1, decode_words, decoded_words, sizeof(decoded_words))) {
        ++resumed_decodes;
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    nmo_engine_block_activate_input(b, 0, false);
    nmo_engine_block_decode_parameters(b, 2, 1, decode_words, decoded_words, sizeof(decoded_words));
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

TEST(engine_runtime_opt, decoder_reuses_unconnected_defaults_until_rebinding)
{
    engine_fixture_t f;
    fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    nmo_object_id_t id = fixture_block(&f, GUID_NOP, "Optional input"), local, pin;
    fixture_link(&f, f.script_in, BLOCK_IN(&f, id, 0), 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Setting", &local));
    for (int i = 0; i < 2; ++i)
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, id, NMO_SCRIPT_EDIT_PARAM_IN,
                                                        CKPGUID_INT, "Optional", &pin));
    fixture_commit_bare(&f, NULL);
    const nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Decode", .function = decode_block};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block_ex(f.engine, &desc, NMO_ENGINE_BLOCK_CHECKPOINT_SAFE));
    uint32_t value = 17;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local, &value, sizeof(value)));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    resumed_decodes = decode_count = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, decode_count);
    ASSERT_EQ(1u, resumed_decodes);
    ASSERT_EQ(0u, decoded_words[0]);
    ASSERT_EQ(value, decoded_words[1]);
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0, &cp));
#endif
    value = 23;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local, &value, sizeof(value)));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(2u, decode_count);
    ASSERT_EQ(0u, decoded_words[0]);
    ASSERT_EQ(value, decoded_words[1]);

    /* Simulate a topology edit that connects the optional pin. */
    eng_param_t *params = NMO_ARRAY_DATA(eng_param_t, &f.engine->params);
    int32_t input = eng_map_get(&f.engine->param_map, pin);
    int32_t source = eng_map_get(&f.engine->param_map, local);
    ASSERT_TRUE(input >= 0 && source >= 0);
    params[input].source = source;
    eng_bump_vm_epoch(f.engine);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(value, decoded_words[0]);
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(0u, decoded_words[0]);
    ASSERT_EQ(17u, decoded_words[1]);
    nmo_engine_checkpoint_destroy(cp);
#endif
    fixture_end(&f);
}

TEST(engine_runtime_opt, parameter_dependencies_track_shared_writes_locals_and_restore)
{
    engine_fixture_t f;
    fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    nmo_object_id_t id = fixture_block(&f, GUID_NOP, "Decode"), src, local;
    fixture_link(&f, f.script_in, BLOCK_IN(&f, id, 0), 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Source", &src));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Setting", &local));
    for (int i = 0; i < 2; ++i) {
        nmo_object_id_t pin;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, id, NMO_SCRIPT_EDIT_PARAM_IN,
                                                        CKPGUID_INT, "Input", &pin));
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, src, pin));
    }
    fixture_commit_bare(&f, NULL);
    const nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Decode", .function = decode_block};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block_ex(f.engine, &desc, NMO_ENGINE_BLOCK_CHECKPOINT_SAFE));
    uint32_t value = 0x80000000u;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, src, &value, 4));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local, &value, 4));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    resumed_decodes = decode_count = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, resumed_decodes);
    ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f.engine, BLOCK_IN(&f, id, 0), true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, resumed_decodes);
    ASSERT_EQ(1u, decode_count);
    ASSERT_EQ(value, decoded_words[0]);
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0, &cp));
#endif
    nmo_engine_block_t b = {.engine = f.engine, .node = eng_map_get(&f.engine->node_map, id)};
    ASSERT_FALSE(nmo_engine_block_try_decode_parameters(&b, 2, 1, decode_words, decoded_words, sizeof(decoded_words)));
    ASSERT_EQ(1u, decode_count);
    value = 0x7fc01234u;
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_input_source_value(&b, 0, &value, 4));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(value, decoded_words[0]);
    ASSERT_EQ(0x80000000u, decoded_words[1]);
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&b, 0, &value, 4));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(value, decoded_words[1]);
    unsigned before = decode_count;
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&b, 0, &value, 4));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(before, decode_count);
    uint32_t wide[5] = {17};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, src, wide, sizeof(wide)));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(17u, decoded_words[0]);
    unsigned calls = decode_count;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(calls + 1, decode_count);
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(0x80000000u, decoded_words[0]);
    ASSERT_EQ(0x80000000u, decoded_words[1]);
    nmo_engine_checkpoint_destroy(cp);
#endif
    fixture_end(&f);
}

TEST(engine_runtime_opt, decoder_invalidates_only_readers_of_the_written_slot)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t src[2], id[3];
    for (int i = 0; i < 2; ++i)
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                        CKPGUID_INT, "Source", src + i));
    for (int i = 0; i < 3; ++i) {
        id[i] = fixture_block(&f, GUID_NOP, "Reader");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, id[i], 0), 0);
        nmo_object_id_t local;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, id[i], NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                        CKPGUID_INT, "Setting", &local));
        for (int j = 0; j < 2; ++j) {
            nmo_object_id_t pin;
            ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, id[i], NMO_SCRIPT_EDIT_PARAM_IN,
                                                            CKPGUID_INT, "Pin", &pin));
            ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, src[i / 2], pin));
        }
    }
    fixture_commit_bare(&f, NULL);
    const nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Reader", .function = decode_block};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    uint32_t value = 1;
    for (int i = 0; i < 2; ++i)
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, src[i], &value, 4));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    decode_count = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(3u, decode_count);
    nmo_engine_block_t alias = {.engine = f.engine, .node = eng_map_get(&f.engine->node_map, id[0])};
    value = 2;
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_input_source_value(&alias, 0, &value, 4));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(5u, decode_count);
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, src[1], &value, 4));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(6u, decode_count);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(6u, decode_count);
    fixture_end(&f);
}

static int listener_probe(nmo_engine_block_t *b)
{
    ++*(unsigned *)nmo_engine_block_user_data(b);
    if (!nmo_engine_block_state(b, sizeof(int32_t))) return NMO_ENGINE_BR_GENERICERROR;
    nmo_engine_block_activate_input(b, 0, false);
    nmo_engine_block_activate_input(b, 1, false);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

TEST(engine_runtime_opt, listener_group_requires_state_and_wakes_on_pending_output)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t id = fixture_block(&f, GUID_NOP, "Listener"), extra;
    fixture_link(&f, f.script_in, BLOCK_IN(&f, id, 0), 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f.tx, id, NMO_SCRIPT_EDIT_IO_INPUT, "Stop", &extra));
    fixture_commit_bare(&f, NULL);
    unsigned calls = 0;
    const nmo_engine_block_desc_t desc = {
        .guid = GUID_NOP, .name = "Listener", .function = listener_probe, .user_data = &calls,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block_intrinsic(f.engine, &desc, 0, NMO_ENGINE_INTRINSIC_LISTENER));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_block_t b = {.engine = f.engine, .node = eng_map_get(&f.engine->node_map, id)};
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, calls);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, calls);
    nmo_engine_block_activate_output(&b, 0, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(2u, calls);
    ASSERT_FALSE(nmo_engine_block_is_output_active(&b, 0));
    nmo_engine_block_activate_input(&b, 1, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(3u, calls);
    nmo_engine_block_set_function(&b, listener_probe);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(4u, calls);
    fixture_end(&f);
}

static int inline_listener_probe(nmo_engine_block_t *b)
{
    ++*(unsigned *)nmo_engine_block_user_data(b);
    nmo_engine_block_activate_input(b, 0, false);
    nmo_engine_block_activate_input(b, 1, false);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

TEST(engine_runtime_opt, inline_listener_sleeps_without_private_storage_and_wakes_on_pulses)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t id = fixture_block(&f, GUID_NOP, "Listener"), extra;
    fixture_link(&f, f.script_in, BLOCK_IN(&f, id, 0), 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f.tx, id, NMO_SCRIPT_EDIT_IO_INPUT, "Stop", &extra));
    fixture_commit_bare(&f, NULL);
    unsigned calls = 0;
    const nmo_engine_block_desc_t desc = {
        .guid = GUID_NOP, .name = "Listener", .function = inline_listener_probe, .user_data = &calls,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block_intrinsic(f.engine, &desc, 0, NMO_ENGINE_INTRINSIC_INLINE_LISTENER));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_block_t b = {.engine = f.engine, .node = eng_map_get(&f.engine->node_map, id)};
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, calls);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, calls);
    ASSERT_NULL(nmo_engine_block_state(&b, 0));
    nmo_engine_block_activate_output(&b, 0, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(2u, calls);
    ASSERT_FALSE(nmo_engine_block_is_output_active(&b, 0));
    nmo_engine_block_activate_input(&b, 1, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(3u, calls);
    nmo_engine_block_set_function(&b, inline_listener_probe);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(4u, calls);
    fixture_end(&f);
}

typedef struct nested_probe {
    nmo_object_id_t trigger;
    unsigned calls, visits;
    bool fused;
} nested_probe_t;

static int visit_nested(nmo_engine_block_t *b)
{
    nested_probe_t *probe = nmo_engine_block_user_data(b);
    ++probe->calls;
    if (nmo_engine_block_id(b) == probe->trigger && ++probe->visits == 2) {
        eng_vm_host_t *h = b->engine->vm_host;
        const eng_node_t *n = &NMO_ARRAY_DATA(eng_node_t, &b->engine->nodes)[b->node];
        if (h && h->vm_regs.sp) {
            eng_vm_plan_t *sub = h->vm_cache[n->parent].plan;
            probe->fused = sub && sub->running && sub->frame.caller && sub->frame.caller->caller;
        }
        /* Invalidate all three running plans after the innermost call. */
        nmo_engine_block_set_function(b, visit_nested);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

TEST(engine_runtime_opt, nested_static_regions_resume_each_parent_once_on_invalidation)
{
    engine_fixture_t pair[2];
    nested_probe_t probes[2] = {0};
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = pair + i;
        fixture_begin(f);
        nmo_object_id_t ids[5];
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_graph(f->tx, f->script_id, "Outer", ids));
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_graph(f->tx, ids[0], "Inner", ids + 1));
        probes[i].trigger = ids[2] = fixture_block_in(f, ids[1], GUID_NOP, "Trigger");
        ids[3] = fixture_block_in(f, ids[0], GUID_NOP, "Outer sibling");
        ids[4] = fixture_block(f, GUID_NOP, "Root sibling");
        nmo_engine_options_t options = nmo_engine_options_default();
        options.exec_flags = NMO_ENGINE_EXEC_VERIFY_VM | (i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
        fixture_commit_bare(f, &options);
        const nmo_engine_block_desc_t desc = {
            .guid = GUID_NOP, .name = "Visit", .function = visit_nested, .user_data = probes + i,
        };
        ASSERT_EQ(NMO_OK, nmo_engine_register_block(f->engine, &desc));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f->engine, NMO_ENGINE_START_ALL));
        for (int j = 0; j < 5; ++j)
            eng_set_node_active(f->engine, eng_map_get(&f->engine->node_map, ids[j]), true);
    }
    for (unsigned t = 1; t <= 4; ++t) {
        nmo_engine_vm_frame_t frames[2];
        for (int i = 0; i < 2; ++i) {
            nmo_engine_t *e = pair[i].engine;
            ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16));
            ASSERT_EQ(3u * t, probes[i].calls);
            ASSERT_TRUE(nmo_engine_vm_frame(e, &frames[i]));
            ASSERT_EQ(0u, e->vm_host->vm_regs.sp);
        }
        ASSERT_EQ(frames[0].size, frames[1].size);
        ASSERT_EQ(0, memcmp(frames[0].bytes, frames[1].bytes, frames[0].size));
    }
    ASSERT_TRUE(probes[0].fused);
    ASSERT_FALSE(probes[1].fused);
    fixture_end(pair);
    fixture_end(pair + 1);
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
    REGISTER_TEST(engine_runtime_opt, nested_static_regions_resume_each_parent_once_on_invalidation);
    REGISTER_TEST(engine_runtime_opt, decoder_invalidates_only_readers_of_the_written_slot);
    REGISTER_TEST(engine_runtime_opt, decoder_reuses_unconnected_defaults_until_rebinding);
    REGISTER_TEST(engine_runtime_opt, parameter_dependencies_track_shared_writes_locals_and_restore);
    REGISTER_TEST(engine_runtime_opt, inline_listener_sleeps_without_private_storage_and_wakes_on_pulses);
    REGISTER_TEST(engine_runtime_opt, listener_group_requires_state_and_wakes_on_pending_output);
    REGISTER_TEST(engine_runtime_opt, vm_ready_prefix_tracks_pops_and_equal_priority_insertions);
    REGISTER_TEST(engine_runtime_opt, scheduler_refreshes_rows_after_a_callback);
    REGISTER_TEST(engine_runtime_opt, vm_child_visibility_changes_during_host_call);
    REGISTER_TEST(engine_runtime_opt, hot_parameter_transitions_and_function_contract);
    REGISTER_TEST(engine, search_leaf_rechecks_the_live_function);
TEST_MAIN_END()
