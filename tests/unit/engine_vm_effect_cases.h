/* VM publication and feedback cases using the paired engine fixtures. */
#ifndef ENGINE_VM_EFFECT_CASES_H
#define ENGINE_VM_EFFECT_CASES_H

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
    fixture_commit(&f, NULL);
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
    fixture_commit(&f, NULL);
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

TEST(engine_vm, direct_diamond_publishes_every_distinct_slot)
{
    engine_fixture_t pair[2];
    nmo_object_id_t out[4], producer = 0;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = pair + i;
        fixture_begin(f);
        for (int j = 0; j < 4; ++j) {
            nmo_object_id_t node = fixture_block(f, NMO_GUID(0x47dc3232, 0x64bf203a), "Delta");
            ((nmo_behavior_state_t *)fixture_state(f, node))->block_version = 0x00020000u;
            out[j] = BLOCK_POUT(f, node, 0);
            if (!j) {
                producer = node;
                fixture_link(f, f->script_in, BLOCK_IN(f, producer, 0), 0);
            }
        }
        for (int j = 1; j <= 2; ++j) {
            ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f->tx, out[0], out[j]));
            ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f->tx, out[j], out[3]));
        }
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
    }
    vm_pair_step(pair);
    for (int j = 0; j < 4; ++j) {
        float value = 0;
        read_value(pair, out[j], &value, sizeof(value));
        ASSERT_TRUE(value == 16.0f);
    }
#ifndef NMO_KERNEL_PROBE_COPIES
    nmo_engine_t *e = pair->engine;
    const eng_vm_slot_t *src = &e->vm_host->vm_cache[eng_map_get(&e->node_map, producer)];
    const nmo_vm_proto_t *p = &e->vm_host->vm_cache[src->parent].plan->proto;
    unsigned joins = 0;
    uint32_t slot = (uint32_t)eng_map_get(&e->param_map, out[3]);
    uint32_t next = src->ordinal + 1u;
    uint32_t end = next < p->child_count ? p->children[next].pc : p->exit_pc;
    for (uint32_t pc = p->children[src->ordinal].pc; pc < end; ++pc)
        if ((uint8_t)p->code[pc] == VM_ST_U32 && (uint32_t)(p->code[pc] >> 32) == slot) ++joins;
    ASSERT_EQ(1u, joins);
#endif
    fixture_end(pair);
    fixture_end(pair + 1);
}

static int replace_latch(nmo_engine_block_t *block)
{
    nmo_engine_block_activate_input(block, 0, false);
    nmo_engine_block_activate_output(block, 0, true);
    return NMO_ENGINE_BR_OK;
}

TEST(engine_vm, latched_feedback_wakes_on_change_and_pending_output)
{
    for (unsigned version = 1; version <= 2; ++version) {
        engine_fixture_t pair[2];
        nmo_object_id_t sw, latch, sink;
        for (int i = 0; i < 2; ++i) {
            engine_fixture_t *f = pair + i;
            fixture_begin(f);
            sw = fixture_block(f, NMO_GUID(0xeb506901, 0x984afccc), "Poll");
            latch = fixture_block(f, NMO_GUID(0x1f0b52bf, 0x4c3342dd), "Latch");
            ((nmo_behavior_state_t *)fixture_state(f, latch))->block_version = version << 16;
            sink = fixture_block(f, GUID_NOP, "Seen");
            fixture_input_int(f, BLOCK_PIN(f, sw, 0), 1);
            fixture_link(f, f->script_in, BLOCK_IN(f, sw, 0), 0);
            for (int j = 0; j < 2; ++j) {
                fixture_link(f, BLOCK_OUT(f, sw, j), BLOCK_IN(f, latch, 1 - j), 0);
                fixture_link(f, BLOCK_OUT(f, sw, j), BLOCK_IN(f, sw, 0), 1);
                fixture_link(f, BLOCK_OUT(f, latch, j), BLOCK_IN(f, sink, 0), 0);
            }
            vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
        }
        vm_pair_step(pair);
        ASSERT_EQ(1u, runs(pair, sink));
        uint64_t before = pair->engine->vm_host->inline_calls;
        vm_pair_step(pair);
        ASSERT_EQ(before + 2, pair->engine->vm_host->inline_calls);
        ASSERT_EQ(1u, runs(pair, sink));
        for (int i = 0; i < 2; ++i) {
            engine_fixture_t *f = pair + i;
            ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f->engine, BLOCK_OUT(f, latch, 0), true));
        }
        vm_pair_step(pair);
        ASSERT_EQ(2u, runs(pair, sink));
        for (int i = 0; i < 2; ++i) {
            nmo_engine_t *e = pair[i].engine;
            nmo_engine_block_t b = {.engine = e, .node = eng_map_get(&e->node_map, sw)};
            int32_t zero = 0;
            ASSERT_EQ(NMO_OK, nmo_engine_block_set_input_source_value(&b, 0, &zero, sizeof(zero)));
        }
        vm_pair_step(pair);
        vm_pair_step(pair);
        ASSERT_EQ(5u, runs(pair, latch));
        ASSERT_EQ(3u, runs(pair, sink));
        for (int i = 0; i < 2; ++i) {
            engine_fixture_t *f = pair + i;
            ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f->engine, BLOCK_IN(f, latch, 1), true));
        }
        vm_pair_step(pair);
        ASSERT_EQ(4u, runs(pair, sink));
        /* An external write can rearm the latch without any change to the
           switch. A replacement function must also revoke the proof. */
        for (int i = 0; i < 2; ++i) {
            nmo_engine_t *e = pair[i].engine;
            nmo_engine_block_t b = {.engine = e, .node = eng_map_get(&e->node_map, latch)};
            int32_t reset = version == 1 ? -1 : 0;
            if (version == 1)
                ASSERT_EQ(NMO_OK, nmo_engine_block_set_output_value(&b, 0, &reset, 4));
            else
                ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&b, 0, &reset, 4));
        }
        vm_pair_step(pair);
        vm_pair_step(pair);
        ASSERT_EQ(5u, runs(pair, sink));
        for (int i = 0; i < 2; ++i) {
            nmo_engine_t *e = pair[i].engine;
            nmo_engine_block_t b = {.engine = e, .node = eng_map_get(&e->node_map, latch)};
            nmo_engine_block_set_function(&b, replace_latch);
        }
        vm_pair_step(pair);
        ASSERT_EQ(6u, runs(pair, sink));
        fixture_end(pair);
        fixture_end(pair + 1);
    }
}


#include "object/builtin/nmo_group_schemas.h"
#include "engine/sdk/nmo_engine_object.h"

static uint8_t vm_entry_op(engine_fixture_t *f, nmo_object_id_t id)
{
    const eng_vm_host_t *h = f->engine->vm_host;
    const eng_vm_slot_t *s = &h->vm_cache[eng_map_get(&f->engine->node_map, id)];
    const nmo_vm_proto_t *p = &h->vm_cache[s->parent].plan->proto;
    return (uint8_t)p->code[p->children[s->ordinal].pc];
}

TEST(engine_vm, direct_group_queries_follow_membership_and_preserve_invalid_inputs)
{
    engine_fixture_t pair[2];
    nmo_object_id_t group = 0, it = 0, near_id = 0, member = 0;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = pair + i;
        fixture_begin_document(f);
        member = fixture_create(f, NMO_CID_3DENTITY, "Member");
        group = fixture_create(f, NMO_CID_GROUP, "Group");
        nmo_group_state_t *state = fixture_state(f, group);
        nmo_ref_t ref = nmo_ref_from_id(member);
        ASSERT_EQ(NMO_OK, nmo_array_append(&state->object_ids, &ref));
        f->script_id = fixture_add_script(f, "Script", &f->script_in);
        fixture_begin_edit(f);
        it = fixture_block(f, NMO_GUID(0x6050252f, 0x3aa82d40), "Iterator");
        near_id = fixture_block(f, NMO_GUID(0x085207eb, 0x584950d8), "Nearest");
        fixture_link(f, f->script_in, BLOCK_IN(f, it, 0), 0);
        fixture_link(f, f->script_in, BLOCK_IN(f, near_id, 0), 0);
        fixture_input_int(f, BLOCK_PIN(f, it, 0), (int32_t)group);
        fixture_input_int(f, BLOCK_PIN(f, near_id, 0), (int32_t)group);
        const float xyz[3] = {2.0f, 0, 0};
        fixture_input_value(f, BLOCK_PIN(f, near_id, 1), xyz, sizeof(xyz));
        fixture_input_int(f, BLOCK_PIN(f, near_id, 2), 0);
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
    }
    vm_pair_step(pair);
#ifndef NMO_KERNEL_PROBE_COPIES
    ASSERT_EQ(VM_BB_GROUP_NEXT, vm_entry_op(pair, it));
    ASSERT_EQ(VM_BB_GROUP_NEAREST, vm_entry_op(pair, near_id));
#endif
    uint32_t value = 0;
    read_value(pair, BLOCK_POUT(pair, it, 0), &value, sizeof(value));
    ASSERT_EQ(member, value);
    read_value(pair, BLOCK_POUT(pair, near_id, 0), &value, sizeof(value));
    ASSERT_EQ(member, value);
    for (int round = 0; round < 2; ++round) {
        for (int i = 0; i < 2; ++i) {
            engine_fixture_t *f = pair + i;
            ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f->engine, f->script_id, true, true));
            if (!round) nmo_engine_group_clear(f->engine, group);
            else for (int j = 0; j < 2; ++j) {
                nmo_engine_block_t b = {.engine = f->engine,
                    .node = eng_map_get(&f->engine->node_map, j ? it : near_id)};
                uint32_t zero = 0;
                ASSERT_EQ(NMO_OK, nmo_engine_block_set_input_source_value(&b, 0, &zero, 4));
            }
        }
        vm_pair_step(pair);
        read_value(pair, BLOCK_POUT(pair, near_id, 0), &value, sizeof(value));
        ASSERT_EQ(0u, value);
    }
    ASSERT_TRUE(nmo_engine_io_is_active(pair->engine, BLOCK_IN(pair, it, 0)));
    ASSERT_FALSE(nmo_engine_io_is_active(pair->engine, BLOCK_IN(pair, near_id, 0)));
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, rate_feedback_preserves_signed_zero_and_wakes_on_resize)
{
    engine_fixture_t pair[2];
    nmo_object_id_t rate = 0;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = pair + i;
        fixture_begin(f);
        rate = fixture_block(f, NMO_GUID(0x448e54ce, 0x75a655c5), "Rate");
        nmo_object_id_t src = BLOCK_PIN(f, rate, 0), dst = BLOCK_POUT(f, rate, 0);
        ((nmo_parameterin_state_t *)fixture_state(f, src))->type_guid = CKPGUID_FLOAT;
        ((nmo_parameter_state_t *)fixture_state(f, dst))->type_guid = CKPGUID_FLOAT;
        const float value = -0.0f;
        fixture_input_value(f, src, &value, sizeof(value));
        fixture_link(f, f->script_in, BLOCK_IN(f, rate, 0), 0);
        fixture_link(f, BLOCK_OUT(f, rate, 0), BLOCK_IN(f, rate, 0), 1);
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
    }
    for (unsigned j = 0; j < 3; ++j) vm_pair_step(pair);
    ASSERT_EQ(VM_BB_PER_SECOND, vm_entry_op(pair, rate));
    uint32_t bits;
    read_value(pair, BLOCK_POUT(pair, rate, 0), &bits, sizeof(bits));
    ASSERT_EQ(0x80000000u, bits);
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = pair + i;
        const float wider[2] = {1, 2};
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f->engine, BLOCK_POUT(f, rate, 0), wider, sizeof(wider)));
    }
    vm_pair_step(pair);
    ASSERT_EQ(VM_CALL_BB_HOST, vm_entry_op(pair, rate));
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, nested_idle_keys_rebuild_the_execution_mask)
{
    engine_fixture_t pair[2];
    nmo_object_id_t graph = 0, key[2];
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *saved[2] = {NULL, NULL};
#endif
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
#ifdef NMO_HAS_CHECKPOINTS
        f->region_capacity = 8u * 1024u * 1024u;
#endif
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_graph(f->tx, f->script_id, "Keys", &graph));
        for (int j = 0; j < 2; ++j) {
            key[j] = fixture_block_in(f, graph, NMO_GUID(0x1af2274b, 0x6b8c1524), "Key");
            fixture_input_int(f, BLOCK_PIN(f, key[j], 0), 0x2d + j);
        }
        vm_start(f, NMO_ENGINE_EXEC_SKIP_COUNTERS | (i ? NMO_ENGINE_EXEC_DISABLE_VM : 0));
        eng_set_node_active(f->engine, eng_map_get(&f->engine->node_map, graph), true);
        for (int j = 0; j < 2; ++j)
            eng_set_node_active(f->engine, eng_map_get(&f->engine->node_map, key[j]), true);
    }
    nmo_engine_t *e = pair->engine;
    uint32_t sub = (uint32_t)eng_map_get(&e->node_map, graph);
    uint32_t first = (uint32_t)eng_map_get(&e->node_map, key[0]);
    for (int step = 0; step < 7; ++step) {
        for (int i = 0; i < 2; ++i) {
            engine_fixture_t *f = &pair[i];
            if (step == 2) nmo_engine_set_key(f->engine, 0x2e, true);
            if (step == 3) ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f->engine, BLOCK_IN(f, key[0], 1), true));
#ifdef NMO_HAS_CHECKPOINTS
            if (step == 1) ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f->engine, 0, &saved[i]));
            if (step == 5) {
                /* The host just ran a different active subset. Restore
                   both keys and exercise the next frame before any edit. */
                ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f->engine, saved[i]));
                nmo_engine_checkpoint_destroy(saved[i]);
            }
#else
            if (step == 5) eng_set_node_active(f->engine, eng_map_get(&f->engine->node_map, key[0]), true);
#endif
        }
        vm_pair_step(pair);
        ASSERT_EQ(pair[1].engine->block_executions, e->block_executions);
        ASSERT_EQ(step != 4, eng_node_exec_last(e, first));
        if (step == 1 || step == 4 || step == 6) {
            const eng_vm_plan_t *plan = e->vm_host->vm_cache[sub].plan;
            ASSERT_TRUE(plan->accounting.nodes != 0);
            ASSERT_TRUE(plan->sleep.keys && !plan->sleep.dirty);
            ASSERT_EQ(plan->active, plan->sleep.ready);
            ASSERT_EQ(plan->active, plan->accounting.ready);
        }
    }
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, spring_reads_live_pins_and_honors_stop_after_resume)
{
    engine_fixture_t pair[2];
    nmo_object_id_t follower = 0, leader = 0, ref = 0, block = 0;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = pair + i;
        fixture_begin_document(f);
        follower = fixture_create(f, NMO_CID_3DENTITY, "Follower");
        leader = fixture_create(f, NMO_CID_3DENTITY, "Leader");
        ref = fixture_create(f, NMO_CID_3DENTITY, "Frame");
        f->script_id = fixture_add_script(f, "Script", &f->script_in);
        fixture_begin_edit(f);
        block = fixture_block(f, NMO_GUID(0x0fd4755f, 0x7de22dc8), "Spring");
        fixture_link(f, f->script_in, BLOCK_IN(f, block, 0), 0);
        fixture_input_int(f, fixture_target(f, block), (int32_t)follower);
        fixture_input_int(f, BLOCK_PIN(f, block, 0), (int32_t)leader);
        fixture_input_int(f, BLOCK_PIN(f, block, 10), (int32_t)ref);
        for (int k = 1; k < 12; ++k) {
            if (k == 10) continue;
            const float value = k <= 3 ? 0.5f : 0.0f;
            fixture_input_value(f, BLOCK_PIN(f, block, k), &value, sizeof(value));
        }
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
    }
    for (int step = 0; step < 7; ++step) {
        for (int i = 0; i < 2; ++i) {
            nmo_engine_t *e = pair[i].engine;
            float m[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 12,2,-3,1};
            ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(e, leader, m, false));
            m[0] = step < 3 ? 2.0f : -1.0f;
            m[12] = step < 3 ? 1.0f : -2.0f;
            ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(e, ref, m, false));
            if (step == 4) {
                const float force = -0.25f;
                nmo_engine_block_t b = {.engine = e, .node = eng_map_get(&e->node_map, block)};
                ASSERT_EQ(NMO_OK, nmo_engine_block_set_input_source_value(&b, 1, &force, sizeof(force)));
            }
            if (step == 6)
                ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(e, BLOCK_IN(&pair[i], block, 1), true));
        }
        vm_pair_step(pair);
        float a[16], b[16];
        ASSERT_TRUE(nmo_engine_entity_world_matrix(pair[0].engine, follower, a));
        ASSERT_TRUE(nmo_engine_entity_world_matrix(pair[1].engine, follower, b));
        ASSERT_MEM_EQ(a, b, sizeof(a));
        ASSERT_EQ(step != 6, nmo_engine_behavior_is_active(pair->engine, block));
    }
    fixture_end(pair);
    fixture_end(pair + 1);
}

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

TEST(engine_vm, sibling_countdowns_observe_local_edits_and_stop)
{
    engine_fixture_t pair[2];
    nmo_object_id_t graph[2], block[2], delay[2];
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = pair + i;
        fixture_begin(f);
        for (int j = 0; j < 2; ++j) {
            ASSERT_EQ(NMO_OK, nmo_script_edit_add_graph(f->tx, f->script_id, "Sub", &graph[j]));
            block[j] = fixture_block_in(f, graph[j], NMO_GUID(0x2a2a63ca, 0x00826175), "Countdown");
            for (int k = 0; k < 8; ++k) fixture_input_int(f, BLOCK_PIN(f, block[j], k), 0);
        }
        vm_start(f, NMO_ENGINE_EXEC_SKIP_COUNTERS | (i ? NMO_ENGINE_EXEC_DISABLE_VM : 0));
        for (int j = 0; j < 2; ++j) {
            int32_t idx = eng_map_get(&f->engine->node_map, block[j]);
            nmo_engine_block_t b = {.engine = f->engine, .node = idx};
            delay[j] = nmo_engine_block_local_parameter_id(&b, 1);
            int32_t initial = 24;
            ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f->engine, delay[j], &initial, 4));
            eng_set_node_active(f->engine, eng_map_get(&f->engine->node_map, graph[j]), true);
            eng_set_node_active(f->engine, idx, true);
        }
    }
    for (int step = 0; step < 6; ++step) {
        for (int i = 0; i < 2; ++i) {
            engine_fixture_t *f = pair + i;
            int32_t edit = 8;
            if (step == 3) ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f->engine, delay[0], &edit, 4));
            if (step == 4)
                ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f->engine, BLOCK_IN(f, block[1], 1), true));
        }
        vm_pair_step(pair);
        ASSERT_EQ(pair[1].engine->block_executions, pair->engine->block_executions);
    }
    int32_t left = 0;
    read_value(pair, delay[0], &left, 4);
    ASSERT_EQ(5, left);
    read_value(pair, delay[1], &left, 4);
    ASSERT_EQ(20, left);
    fixture_end(pair);
    fixture_end(pair + 1);
}

#endif
