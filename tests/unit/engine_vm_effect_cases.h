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

#endif
