#include "bb_fixture.h"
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
#define GUID_SEQUENCER NMO_GUID(0x42530844, 0x257b6053)
#define GUID_WAIT NMO_GUID(0x4587ffee, 0x4587ffdd)
#define GUID_SWITCH NMO_GUID(0x1bb23f1d, 0x17ff14b9)
#define GUID_STATS NMO_GUID(0x5fb70201, 0x65595af3)

static eng_node_t *vm_node(engine_fixture_t *f, nmo_object_id_t id)
{
    return &NMO_ARRAY_DATA(eng_node_t, &f->engine->nodes)[eng_map_get(&f->engine->node_map, id)];
}

static void vm_start(engine_fixture_t *f, uint32_t flags)
{
    nmo_engine_options_t options = nmo_engine_options_default();
    options.exec_flags = flags | NMO_ENGINE_EXEC_VERIFY_VM;
    fixture_commit(f, &options);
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

TEST(engine_vm, external_pulse_and_preactivated_child)
{
    engine_fixture_t pair[2];
    uint64_t compiled = 0;
    nmo_object_id_t a = 0, b = 0, c = 0;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
        a = fixture_block(f, GUID_NOP, "External");
        b = fixture_block(f, GUID_NOP, "Sink");
        c = fixture_block(f, GUID_NOP, "Ready");
        nmo_object_id_t unused = fixture_block(f, GUID_COUNTER, "Unrelated");
        fixture_link(f, BLOCK_OUT(f, a, 0), BLOCK_IN(f, b, 0), 0);
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
        if (!i) {
            ASSERT_NOT_NULL(eng_vm_compile(f->engine, eng_map_get(&f->engine->node_map, f->script_id)));
            compiled = f->engine->vm_host->compiled;
        }
        /* Pulses between an unrelated resize and the next dispatch must survive. */
        uint8_t large[17] = {0};
        uint64_t epoch = f->engine->vm_host->vm_epoch;
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f->engine, BLOCK_POUT(f, unused, 0), large, sizeof(large)));
        ASSERT_TRUE(f->engine->vm_host->vm_epoch > epoch);
        ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f->engine, BLOCK_OUT(f, a, 0), true));
        eng_set_node_active(f->engine, eng_map_get(&f->engine->node_map, c), true);
    }
    vm_pair_step(pair);
    ASSERT_EQ(compiled, pair->engine->vm_host->compiled);
    ASSERT_EQ(0u, runs(pair, a));
    ASSERT_EQ(1u, runs(pair, b));
    ASSERT_EQ(1u, runs(pair, c));
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, resize_invalidates_expanded_destination)
{
    engine_fixture_t pair[2];
    uint64_t compiled = 0;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
        nmo_guid_t delta = NMO_GUID(0x47dc3232, 0x64bf203a);
        nmo_object_id_t src = fixture_block(f, delta, "Delta");
        nmo_object_id_t dst = fixture_block(f, delta, "Destination");
        nmo_object_id_t target = BLOCK_POUT(f, dst, 0);
        fixture_link(f, f->script_in, BLOCK_IN(f, src, 0), 0);
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f->tx, BLOCK_POUT(f, src, 0), target));
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
        if (!i) {
            ASSERT_NOT_NULL(eng_vm_compile(f->engine, eng_map_get(&f->engine->node_map, f->script_id)));
            compiled = f->engine->vm_host->compiled;
        }
        uint8_t large[17] = {0};
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f->engine, target, large, sizeof(large)));
    }
    vm_pair_step(pair);
    ASSERT_TRUE(pair->engine->vm_host->compiled > compiled);
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, message_wait_keeps_script_until_stop)
{
    engine_fixture_t pair[2];
    nmo_object_id_t wait = 0;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin_document(f);
        const char *names[] = {"Wake"};
        fixture_install_messages(f, names, 1);
        f->script_id = fixture_add_script(f, "Script", &f->script_in);
        fixture_begin_edit(f);
        wait = fixture_block(f, GUID_WAIT, "Wait");
        fixture_link(f, f->script_in, BLOCK_IN(f, wait, 0), 0);
        fixture_input_int(f, BLOCK_PIN(f, wait, 0), 0);
        if (fixture_target(f, wait)) fixture_input_int(f, fixture_target(f, wait), f->owner_id);
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
    }
    vm_pair_step(pair);
    vm_pair_step(pair);
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        ASSERT_TRUE(eng_node_wait_msg(f->engine, eng_map_get(&f->engine->node_map, wait)));
        ASSERT_TRUE(nmo_engine_behavior_is_active(f->engine, f->script_id));
        ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f->engine, f->script_id, false, true));
    }
    vm_pair_step(pair);
    ASSERT_FALSE(nmo_engine_behavior_is_active(pair->engine, pair->script_id));
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, tail_jump_requires_single_output_and_inline_target)
{
    for (int mode = 0; mode < 3; ++mode) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t a = fixture_block(&f, mode == 1 ? GUID_COUNTER : GUID_NOP, "A");
        nmo_object_id_t b = fixture_block(&f, GUID_NOP, "B");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, a, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, a, 0), BLOCK_IN(&f, b, 0), 0);
        ((nmo_behavior_state_t *)fixture_state(&f, a))->priority = 1;
        vm_order_t log = {0};
        if (mode == 2) {
            fixture_commit_bare(&f, NULL);
            vm_bind_recorder(&f, &log);
        } else vm_start(&f, 0);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_TRUE(f.engine->vm_host->graphs > 0);
        ASSERT_EQ(mode == 0 ? 1u : 0u, f.engine->vm_host->tails);
        if (mode != 1) ASSERT_EQ(1u, runs(&f, b));
        fixture_end(&f);
    }
}
TEST(engine_vm, copy_retains_versioned_functions_and_switch_off_wins)
{
    for (int v2 = 0; v2 < 2; ++v2) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t ids[] = {
            fixture_block(&f, GUID_COUNTER, "Count"),
            fixture_block(&f, GUID_SEQUENCER, "Sequence")
        };
        for (unsigned i = 0; i < 2; ++i)
            ((nmo_behavior_state_t *)fixture_state(&f, ids[i]))->block_version = v2 ? 0x20000u : 0x10000u;
        nmo_object_id_t sw = fixture_block(&f, GUID_SWITCH, "On or off");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, sw, 0), 0);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, sw, 1), 0);
        vm_start(&f, 0);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_TRUE(f.engine->vm_host->inline_calls > 0);
        ASSERT_TRUE(nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, sw, 0)));
        ASSERT_FALSE(nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, sw, 1)));
        ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, sw));
        nmo_object_id_t copies[2];
        ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, ids, 2, false, copies));
        for (unsigned j = 0; j < 2; ++j) {
            eng_node_t *old = vm_node(&f, ids[j]), *copy = vm_node(&f, copies[j]);
            ASSERT_EQ(j ? (v2 ? NMO_ENGINE_INTRINSIC_SEQUENCER_V2 : NMO_ENGINE_INTRINSIC_SEQUENCER_V1)
                        : (v2 ? NMO_ENGINE_INTRINSIC_COUNTER_V2 : NMO_ENGINE_INTRINSIC_COUNTER_V1),
                      old->intrinsic);
            ASSERT_EQ(old->intrinsic, copy->intrinsic);
            ASSERT_EQ(old->caps, copy->caps);
            ASSERT_TRUE(old->fn == copy->fn);
        }
        fixture_end(&f);
    }
}

TEST(engine_vm, delayer_and_timer_reset_publish_before_read)
{
    engine_fixture_t pair[2];
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
        nmo_object_id_t ids[] = {
            fixture_block(f, NMO_GUID(0x15d472a5, 0x3bea409f), "Delayer"),
            fixture_block(f, NMO_GUID(0xa2a5a63a, 0xe4e7e8e5), "Timer")
        };
        for (unsigned j = 0; j < 2; ++j) {
            nmo_object_id_t out = BLOCK_POUT(f, ids[j], 0);
            ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f->tx, out, BLOCK_PIN(f, ids[j], 0)));
            fixture_link(f, f->script_in, BLOCK_IN(f, ids[j], 0), 0);
        }
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
        float duration = 120;
        for (unsigned j = 0; j < 2; ++j)
            ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f->engine, BLOCK_POUT(f, ids[j], 0),
                                                         &duration, sizeof(duration)));
    }
    vm_pair_step(pair);
    ASSERT_EQ(2u, pair->engine->vm_host->inline_calls);
    vm_pair_step(pair);
    fixture_end(pair);
    fixture_end(pair + 1);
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

TEST(engine_vm, statistics_forces_counters_and_strict_failure_stops_dispatch)
{
    for (int mode = 0; mode < 3; ++mode) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t block = fixture_block(&f, GUID_NOP, "Run");
        nmo_object_id_t sink = fixture_block(&f, GUID_NOP, "Sink");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, block, 0), BLOCK_IN(&f, sink, 0), 0);
        if (mode == 1) ASSERT_TRUE(fixture_block(&f, GUID_STATS, "Statistics") != 0);
        if (mode == 2) {
            nmo_engine_options_t o = nmo_engine_options_default();
            o.fail_on = NMO_ENGINE_FAIL_UNKNOWN_BLOCK;
            fixture_commit_bare(&f, &o);
            ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
            ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_engine_step(f.engine, 16));
            ASSERT_EQ(1u, runs(&f, block));
            ASSERT_EQ(0u, runs(&f, sink));
        } else {
            vm_start(&f, NMO_ENGINE_EXEC_SKIP_COUNTERS);
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
            ASSERT_EQ((uint64_t)mode, nmo_engine_behavior_execution_count(f.engine, block));
            ASSERT_EQ((uint64_t)mode, runs(&f, sink));
        }
        ASSERT_TRUE(f.engine->vm_host->graphs > 0);
        fixture_end(&f);
    }
}

TEST(engine_vm, copied_graph_keeps_a_ready_child_without_a_new_edge)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t graph = 0, copy = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_graph(f.tx, f.script_id, "Ready", &graph));
    nmo_object_id_t child = fixture_block_in(&f, graph, GUID_NOP, "Ready child");
    vm_start(&f, 0);
    eng_set_node_active(f.engine, eng_map_get(&f.engine->node_map, child), true);
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &graph, 1, false, &copy));
    eng_node_t *node = vm_node(&f, copy);
    ASSERT_EQ(1u, node->child_count);
    uint32_t index = *eng_index(f.engine, node->first_child);
    ASSERT_TRUE(eng_node_active(f.engine, index));
    nmo_object_id_t copied = NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[index].id;
    nmo_engine_call_behavior(f.engine, copy, false);
    ASSERT_EQ(1u, runs(&f, copied));
    ASSERT_EQ(0u, runs(&f, child));
    ASSERT_TRUE(f.engine->vm_host->inline_calls > 0);
    fixture_end(&f);
}

TEST(engine_vm, prism_materials_follow_live_inputs_in_face_order)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t a = fixture_create(&f, NMO_CID_MATERIAL, "East");
    nmo_object_id_t b = fixture_create(&f, NMO_CID_MATERIAL, "West");
    nmo_object_id_t sky = fixture_block(&f, NMO_GUID(0x36691920, 0x3b261630), "Sky");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, sky, 0), 0);
    /* The base prototype has no variable material pins. */
    const nmo_behavior_state_t *node = fixture_state(&f, sky);
    for (size_t i = node->in_parameters.count; i < 11; ++i) {
        nmo_object_id_t pin;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, sky, NMO_SCRIPT_EDIT_PARAM_IN,
                                                       CKPGUID_MATERIAL, "Face", &pin));
    }
    const nmo_object_id_t materials[] = {a, 0, b, a};
    for (int i = 0; i < 4; ++i) {
        ASSERT_TRUE(BLOCK_PIN(&f, sky, 7 + i) != 0);
        fixture_input_int(&f, BLOCK_PIN(&f, sky, 7 + i), (int32_t)materials[i]);
    }
    fixture_commit(&f, NULL);
    nmo_engine_block_t block = {.engine = f.engine, .node = eng_map_get(&f.engine->node_map, sky)};
    nmo_object_id_t sides = nmo_engine_block_local_parameter_id(&block, 0);
    nmo_object_id_t top = nmo_engine_block_local_parameter_id(&block, 1);
    nmo_object_id_t bottom = nmo_engine_block_local_parameter_id(&block, 2);
    const int32_t four = 4, no = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, sides, &four, sizeof(four)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, top, &no, sizeof(no)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, bottom, &no, sizeof(no)));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    nmo_object_id_t mesh = nmo_engine_object_named(f.engine, "TT_Sky_Mesh", NMO_CID_MESH);
    ASSERT_TRUE(mesh != 0);
    const eng_vm_inputs_t *inputs = f.engine->vm_host->vm_cache[block.node].inputs;
    ASSERT_NOT_NULL(inputs);
    ASSERT_EQ(15u, (inputs->words >> 7) & 15u);
    for (int i = 0; i < 4; ++i)
        ASSERT_EQ(materials[i], nmo_engine_mesh_material(f.engine, mesh, i));
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_input_source_value(&block, 8, &b, sizeof(b)));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(b, nmo_engine_mesh_material(f.engine, mesh, 1));
    ASSERT_EQ(a, nmo_engine_mesh_material(f.engine, mesh, 3));
    fixture_end(&f);
}

TEST(engine_vm, countdown_defers_only_without_input_pulses)
{
    engine_fixture_t pair[2];
    nmo_object_id_t block = 0, delay = 0;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
#ifdef NMO_HAS_CHECKPOINTS
        f->region_capacity = 8u * 1024u * 1024u;
#endif
        block = fixture_block(f, NMO_GUID(0x2a2a63ca, 0x00826175), "Countdown");
        for (int pos = 0; pos < 8; ++pos) fixture_input_int(f, BLOCK_PIN(f, block, pos), 0);
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
        int32_t index = eng_map_get(&f->engine->node_map, block);
        nmo_engine_block_t b = {.engine = f->engine, .node = index};
        delay = nmo_engine_block_local_parameter_id(&b, 1);
        int32_t initial = 66;
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f->engine, delay, &initial, sizeof(initial)));
        eng_set_node_active(f->engine, index, true);
    }
    vm_pair_step(pair);
    int32_t value = 0;
    read_value(pair, delay, &value, sizeof(value));
    ASSERT_EQ(65, value);
    uint32_t root = (uint32_t)eng_map_get(&pair->engine->node_map, pair->script_id);
    ASSERT_TRUE(pair->engine->vm_host->vm_cache[root].plan->sleepers != 0);
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *saved[2] = {NULL, NULL};
    for (int i = 0; i < 2; ++i)
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(pair[i].engine, 0, &saved[i]));
#endif
    for (int i = 0; i < 2; ++i) {
        int32_t edit = 4;
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(pair[i].engine, delay, &edit, sizeof(edit)));
    }
    vm_pair_step(pair);
    read_value(pair, delay, &value, sizeof(value));
    ASSERT_EQ(3, value);
    ASSERT_TRUE(pair->engine->vm_host->inline_calls > 0);
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f->engine, BLOCK_IN(f, block, 0), true));
        ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f->engine, BLOCK_IN(f, block, 1), true));
    }
    vm_pair_step(pair);
    read_value(pair, delay, &value, sizeof(value));
    ASSERT_EQ(3, value);
    ASSERT_TRUE(nmo_engine_io_is_active(pair->engine, BLOCK_IN(pair, block, 0)));
    ASSERT_FALSE(nmo_engine_behavior_is_active(pair->engine, block));
#ifdef NMO_HAS_CHECKPOINTS
    /* Restore after editing the aliased counter and waking both pins.
       The next tick must use the restored value and rebuilt bindings. */
    for (int i = 0; i < 2; ++i) {
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(pair[i].engine, saved[i]));
        nmo_engine_checkpoint_destroy(saved[i]);
    }
    vm_pair_step(pair);
    read_value(pair, delay, &value, sizeof(value));
    ASSERT_EQ(64, value);
#endif
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, idle_polls_observe_live_words_messages_and_pending_outputs)
{
    engine_fixture_t pair[2];
    nmo_object_id_t key = 0, sw = 0, sink = 0;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin_document(f);
        const char *names[] = {"Wake", "Stop"};
        fixture_install_messages(f, names, 2);
        f->script_id = fixture_add_script(f, "Script", &f->script_in);
        fixture_begin_edit(f);
        key = fixture_block(f, NMO_GUID(0x1af2274b, 0x6b8c1524), "Key");
        sw = fixture_block(f, GUID_SWITCH, "Messages");
        sink = fixture_block(f, GUID_NOP, "Wake");
        fixture_input_int(f, BLOCK_PIN(f, key, 0), 0x2d);
        fixture_input_int(f, BLOCK_PIN(f, sw, 0), 0);
        fixture_input_int(f, BLOCK_PIN(f, sw, 1), 1);
        fixture_link(f, f->script_in, BLOCK_IN(f, key, 0), 0);
        fixture_link(f, f->script_in, BLOCK_IN(f, sw, 0), 0);
        fixture_link(f, BLOCK_OUT(f, sw, 0), BLOCK_IN(f, sink, 0), 0);
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
        nmo_engine_set_key(f->engine, 0x2d, true);
    }
    vm_pair_step(pair);
    vm_pair_step(pair);
    const eng_vm_host_t *host = pair->engine->vm_host;
    const eng_vm_plan_t *armed = host->vm_cache[eng_map_get(&pair->engine->node_map, pair->script_id)].plan;
    ASSERT_TRUE(armed->sleep.keys && armed->sleep.messages && !armed->sleep.dirty);
    ASSERT_EQ(armed->active, armed->sleep.ready);
    const nmo_object_id_t ids[] = {key, sw};
    for (int j = 0; j < 2; ++j) {
        const eng_vm_slot_t *slot = &host->vm_cache[eng_map_get(&pair->engine->node_map, ids[j])];
        const eng_vm_plan_t *plan = host->vm_cache[slot->parent].plan;
        ASSERT_TRUE(plan->proto.children[slot->ordinal].poll.mask != 0);
        ASSERT_TRUE(plan->proto.polls & (UINT64_C(1) << slot->ordinal));
    }
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        uint32_t noncanonical = 256;
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f->engine, BLOCK_POUT(f, key, 0),
                                                    &noncanonical, sizeof(noncanonical)));
        if (!i) ASSERT_TRUE(armed->sleep.dirty);
        ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f->engine, BLOCK_OUT(f, sw, 1), true));
        ASSERT_EQ(NMO_OK, nmo_engine_send_message(f->engine, 0, f->owner_id, 0));
    }
    vm_pair_step(pair);
    uint32_t state = 0;
    read_value(pair, BLOCK_POUT(pair, key, 0), &state, sizeof(state));
    ASSERT_EQ(1u, state);
    ASSERT_FALSE(nmo_engine_io_is_active(pair->engine, BLOCK_OUT(pair, sw, 1)));
    ASSERT_EQ(0u, runs(pair, sink));
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        nmo_engine_block_t b = {.engine = f->engine, .node = eng_map_get(&f->engine->node_map, key)};
        uint32_t other_key = 0x2e;
        ASSERT_EQ(NMO_OK, nmo_engine_block_set_input_source_value(&b, 0, &other_key, sizeof(other_key)));
    }
    vm_pair_step(pair);
    read_value(pair, BLOCK_POUT(pair, key, 0), &state, sizeof(state));
    ASSERT_EQ(0u, state);
    ASSERT_EQ(1u, runs(pair, sink));
    ASSERT_EQ(4u, runs(pair, sw));
    ASSERT_EQ(4u, runs(pair, key));
    fixture_end(pair);
    fixture_end(pair + 1);
}

typedef struct vm_control_log {
    nmo_engine_event_t events[96];
    unsigned count, keys, mask, stack, delayed, arrived, deferred, pressed, released, polls, sleeps;
} vm_control_log_t;

static void vm_control_event(const nmo_engine_event_t *e, void *user)
{
    vm_control_log_t *log = user;
    if (e->kind == NMO_ENGINE_EVENT_VM_DISPATCH) {
        log->keys += e->result == NMO_ENGINE_VM_KEY_EVENT;
        log->deferred += e->result == NMO_ENGINE_VM_DEFER;
        log->polls += e->result == NMO_ENGINE_VM_KEY_POLL;
        log->sleeps += e->result == NMO_ENGINE_VM_KEY_SLEEP;
        log->pressed += e->result == NMO_ENGINE_VM_KEY_PRESS;
        log->released += e->result == NMO_ENGINE_VM_KEY_RELEASE;
        log->mask += e->result == NMO_ENGINE_VM_MASK_POP;
        log->stack += e->result == NMO_ENGINE_VM_STACK_POP;
        return;
    }
    log->delayed += e->kind == NMO_ENGINE_EVENT_LINK_DELAYED;
    log->arrived += e->kind == NMO_ENGINE_EVENT_LINK_ARRIVED;
    if (log->count < 96) log->events[log->count] = *e;
    ++log->count;
}

TEST(engine_vm, traced_feedback_matches_ordinary_control_events)
{
    engine_fixture_t pair[2];
    vm_control_log_t logs[2] = {0};
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
        nmo_object_id_t key = fixture_block(f, NMO_GUID(0x1af2274b, 0x6b8c1524), "Key");
        nmo_object_id_t sink = fixture_block(f, GUID_NOP, "Delayed");
        fixture_input_int(f, BLOCK_PIN(f, key, 0), 0x2d);
        fixture_link(f, f->script_in, BLOCK_IN(f, key, 0), 0);
        fixture_link(f, BLOCK_OUT(f, key, 0), BLOCK_IN(f, key, 1), 0);
        fixture_link(f, BLOCK_OUT(f, key, 0), BLOCK_IN(f, sink, 0), 1);
        vm_start(f, NMO_ENGINE_EXEC_TRACE_VM | (i ? NMO_ENGINE_EXEC_DISABLE_VM : 0));
        nmo_engine_set_trace(f->engine, vm_control_event, &logs[i]);
    }
    for (int frame = 0; frame < 5; ++frame) {
        for (int i = 0; i < 2; ++i) nmo_engine_set_key(pair[i].engine, 0x2d, frame == 2);
        vm_pair_step(pair);
    }
    ASSERT_EQ(4u, logs[0].keys); /* two idle polls, press, same-frame Off */
    ASSERT_EQ(0u, logs[1].keys);
    ASSERT_TRUE(logs[0].mask > 0 && logs[0].stack > 0);
    ASSERT_EQ(1u, logs[0].delayed);
    ASSERT_EQ(1u, logs[0].arrived);
    ASSERT_TRUE(logs[0].count < 96);
    ASSERT_EQ(logs[0].count, logs[1].count);
    for (unsigned j = 0; j < logs[0].count; ++j) {
        const nmo_engine_event_t *a = &logs[0].events[j], *b = &logs[1].events[j];
        ASSERT_EQ(a->kind, b->kind);
        ASSERT_EQ(a->frame, b->frame);
        ASSERT_EQ(a->depth, b->depth);
        ASSERT_EQ(a->behavior_id, b->behavior_id);
        ASSERT_EQ(a->object_id, b->object_id);
        ASSERT_EQ(a->result, b->result);
    }
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, dispatch_only_observes_sleep_and_keyboard_wakeup)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t key = fixture_block(&f, NMO_GUID(0x1af2274b, 0x6b8c1524), "Key");
    fixture_input_int(&f, BLOCK_PIN(&f, key, 0), 0x2d);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, key, 0), 0);
    vm_start(&f, NMO_ENGINE_EXEC_TRACE_VM);
    vm_control_log_t log = {0};
    nmo_engine_set_trace(f.engine, vm_control_event, &log);
    nmo_engine_set_trace_events(f.engine, UINT64_C(1) << NMO_ENGINE_EVENT_VM_DISPATCH);
    for (int i = 0; i < 7; ++i) {
        nmo_engine_set_key(f.engine, 0x2d, i >= 2 && i < 6);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    }
    ASSERT_EQ(0u, log.count);
    ASSERT_EQ(1u, log.pressed);
    ASSERT_EQ(1u, log.released);
    ASSERT_TRUE(log.polls > 0 && log.sleeps > 0);
    ASSERT_EQ(log.deferred, log.polls + log.sleeps);
    ASSERT_EQ(7u, log.deferred + log.keys);
    ASSERT_EQ(7u, runs(&f, key));
    fixture_end(&f);
}

TEST(engine_vm, key_program_dependencies_and_revalidation)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t key = fixture_block(&f, NMO_GUID(0x1af2274b, 0x6b8c1524), "Key");
    nmo_object_id_t unused = fixture_block(&f, GUID_COUNTER, "Unrelated");
    fixture_input_int(&f, BLOCK_PIN(&f, key, 0), 0x2d);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, key, 0), 0);
    vm_start(&f, 0);
    nmo_engine_t *e = f.engine;
    nmo_engine_vm_key_info_t k;
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16));
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16));
    ASSERT_FALSE(nmo_engine_vm_key_info(e, unused, &k));
    ASSERT_TRUE(nmo_engine_vm_key_info(e, key, &k));
    ASSERT_EQ(VM_BB_KEY_EVENT, (uint8_t)k.instruction);
    ASSERT_EQ(k.source, (uint32_t)(k.instruction >> 8) & 0xffffffu);
    ASSERT_EQ(k.state, (uint32_t)(k.instruction >> 32));
    ASSERT_EQ(3u, k.readers);
    ASSERT_EQ(15u, k.wake);
    ASSERT_FALSE(k.dirty);
    ASSERT_EQ(k.active, k.ready);
    ASSERT_EQ(k.keyboard, k.armed_keyboard);
    ASSERT_EQ(k.pc + 2, k.next_pc);
    ASSERT_EQ(VM_FIRE_OUT_MULTI, (uint8_t)k.route);
    uint64_t compiled = e->vm_host->compiled;
    uint8_t wide[17] = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(e, BLOCK_POUT(&f, unused, 0), wide, sizeof(wide)));
    ASSERT_TRUE(nmo_engine_vm_key_info(e, key, &k));
    ASSERT_TRUE(k.program_epoch < k.live_epoch);
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16));
    ASSERT_TRUE(nmo_engine_vm_key_info(e, key, &k));
    ASSERT_EQ(k.live_epoch, k.program_epoch);
    ASSERT_EQ(compiled, e->vm_host->compiled);
    /* Each input or output transition must invalidate the sleeping plan,
       even if the pulse is withdrawn before the next frame. */
    for (unsigned j = 0; j < 4; ++j) {
        nmo_object_id_t io = j < 2 ? BLOCK_IN(&f, key, j) : BLOCK_OUT(&f, key, j - 2);
        ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(e, io, true));
        ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(e, io, false));
        ASSERT_TRUE(nmo_engine_vm_key_info(e, key, &k));
        ASSERT_TRUE(k.dirty);
        ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16));
        ASSERT_TRUE(nmo_engine_vm_key_info(e, key, &k));
        ASSERT_FALSE(k.dirty);
    }
    eng_bump_vm_epoch(e);
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16));
    ASSERT_TRUE(e->vm_host->compiled > compiled);
    ASSERT_TRUE(nmo_engine_vm_key_info(e, key, &k));
    ASSERT_EQ(k.live_epoch, k.program_epoch);
    ASSERT_EQ(3u, k.readers);
    fixture_end(&f);
}

TEST(engine_vm, parameter_trace_keeps_every_store)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t key = fixture_block(&f, NMO_GUID(0x1af2274b, 0x6b8c1524), "Key");
    fixture_input_int(&f, BLOCK_PIN(&f, key, 0), 0x2d);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, key, 0), 0);
    vm_start(&f, NMO_ENGINE_EXEC_TRACE_VM);
    vm_control_log_t log = {0};
    nmo_engine_set_trace(f.engine, vm_control_event, &log);
    nmo_engine_set_trace_events(f.engine, UINT64_MAX);
    nmo_engine_set_key(f.engine, 0x2d, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(0u, f.engine->vm_host->graphs);
    ASSERT_TRUE(log.count < 96);
    unsigned writes = 0;
    for (unsigned i = 0; i < log.count; ++i)
        writes += log.events[i].kind == NMO_ENGINE_EVENT_PARAMETER_WRITE &&
                  log.events[i].object_id == BLOCK_POUT(&f, key, 0);
    ASSERT_EQ(2u, writes); /* reset followed by sampled state */
    nmo_engine_set_trace(f.engine, vm_control_event, &log);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, log.keys);
    fixture_end(&f);
}

TEST(engine_vm, key_event_preserves_priority_and_transitions)
{
    engine_fixture_t pair[2];
    nmo_object_id_t key = 0;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
        key = fixture_block(f, NMO_GUID(0x1af2274b, 0x6b8c1524), "Key");
        fixture_link(f, f->script_in, BLOCK_IN(f, key, 0), 0);
        fixture_input_int(f, BLOCK_PIN(f, key, 0), 0x2d);
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
    }
    for (int step = 0; step < 5; ++step) {
        for (int i = 0; i < 2; ++i) {
            engine_fixture_t *f = &pair[i];
            nmo_engine_set_key(f->engine, 0x2d, step == 1 || step == 2);
            if (step == 4) {
                ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f->engine, BLOCK_IN(f, key, 0), true));
                ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f->engine, BLOCK_IN(f, key, 1), true));
            }
        }
        vm_pair_step(pair);
    }
    ASSERT_TRUE(nmo_engine_io_is_active(pair->engine, BLOCK_IN(pair, key, 0)));
    ASSERT_TRUE(pair->engine->vm_host->inline_calls > 0);
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, numeric_test_rounds_integers_and_handles_disabled_operator)
{
    engine_fixture_t pair[2];
    nmo_object_id_t yes = 0, no = 0;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
        yes = fixture_block(f, GUID_NOP, "Match");
        no = fixture_block(f, GUID_NOP, "Miss");
        for (int op = 0; op <= 1; ++op) {
            nmo_object_id_t test = fixture_block(f, NMO_GUID(0x17d66d26, 0x726b7dec), "Test");
            for (int j = 1; j <= 2; ++j) {
                nmo_parameterin_state_t *pin = fixture_state(f, BLOCK_PIN(f, test, j));
                pin->type_guid = CKPGUID_INT;
                fixture_input_int(f, BLOCK_PIN(f, test, j), 16777215 + j);
            }
            fixture_input_int(f, BLOCK_PIN(f, test, 0), op);
            fixture_link(f, f->script_in, BLOCK_IN(f, test, 0), 0);
            fixture_link(f, BLOCK_OUT(f, test, 0), BLOCK_IN(f, op ? yes : no, 0), 0);
            fixture_link(f, BLOCK_OUT(f, test, 1), BLOCK_IN(f, no, 0), 0);
        }
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
    }
    vm_pair_step(pair);
    ASSERT_EQ(1u, runs(pair, yes));
    ASSERT_EQ(0u, runs(pair, no));
    ASSERT_EQ(3u, pair->engine->vm_host->inline_calls);
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, numeric_defaults_and_word_switch_use_live_slots)
{
    engine_fixture_t pair[2];
    nmo_object_id_t yes = 0, no = 0;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
        yes = fixture_block(f, GUID_NOP, "True");
        no = fixture_block(f, GUID_NOP, "False");
        nmo_object_id_t test = fixture_block(f, NMO_GUID(0x17d66d26, 0x726b7dec), "Equal");
        nmo_object_id_t sw = fixture_block(f, NMO_GUID(0xeb506901, 0x984afccc), "Switch");
        fixture_input_int(f, BLOCK_PIN(f, test, 0), 1);
        nmo_parameterin_state_t *pin = fixture_state(f, BLOCK_PIN(f, test, 1));
        pin->type_guid = CKPGUID_BOOL;
        fixture_input_int(f, BLOCK_PIN(f, test, 1), 0);
        pin = fixture_state(f, BLOCK_PIN(f, test, 2));
        pin->type_guid = CKPGUID_INT;
        fixture_input_int(f, BLOCK_PIN(f, sw, 0), 256);
        fixture_link(f, f->script_in, BLOCK_IN(f, test, 0), 0);
        fixture_link(f, BLOCK_OUT(f, test, 0), BLOCK_IN(f, sw, 0), 0);
        fixture_link(f, BLOCK_OUT(f, sw, 0), BLOCK_IN(f, yes, 0), 0);
        fixture_link(f, BLOCK_OUT(f, sw, 1), BLOCK_IN(f, no, 0), 0);
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
    }
    vm_pair_step(pair);
    ASSERT_EQ(1u, runs(pair, yes));
    ASSERT_EQ(0u, runs(pair, no));
    ASSERT_EQ(3u, pair->engine->vm_host->inline_calls);
    int32_t root = eng_map_get(&pair->engine->node_map, pair->script_id);
    const nmo_vm_proto_t *proto = &pair->engine->vm_host->vm_cache[root].plan->proto;
    ASSERT_EQ(1u, proto->reg_count);
    ASSERT_EQ(2u + 2u * proto->child_count, proto->exit_pc);
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, wide_fanout_rearms_above_bit_63_and_delayed_sibling_survives)
{
    engine_fixture_t pair[2];
    nmo_object_id_t ids[72];
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
        for (unsigned j = 0; j < 72; ++j) {
            ids[j] = fixture_block(f, GUID_NOP, "Sibling");
            fixture_link(f, f->script_in, BLOCK_IN(f, ids[j], 0), j == 71 ? 2 : 0);
        }
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
    }
    vm_pair_step(pair);
    ASSERT_EQ(71u, pair->engine->vm_host->inline_calls);
    ASSERT_EQ(0u, runs(pair, ids[71]));
    vm_pair_step(pair);
    ASSERT_TRUE(nmo_engine_behavior_is_active(pair->engine, pair->script_id));
    vm_pair_step(pair);
    ASSERT_EQ(1u, runs(pair, ids[71]));
    for (int i = 0; i < 2; ++i)
        ASSERT_EQ(NMO_OK, nmo_engine_activate_script(pair[i].engine, pair[i].script_id, true, true));
    vm_pair_step(pair);
    ASSERT_EQ(2u, runs(pair, ids[70]));
    vm_pair_step(pair);
    vm_pair_step(pair);
    ASSERT_EQ(2u, runs(pair, ids[71]));
    ASSERT_FALSE(nmo_engine_behavior_is_active(pair->engine, pair->script_id));
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, fused_switch_preserves_delays_and_pending_outputs)
{
    engine_fixture_t pair[2];
    nmo_object_id_t sw = 0, sink = 0;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
        sw = fixture_block(f, NMO_GUID(0xeb506901, 0x984afccc), "Branch");
        sink = fixture_block(f, GUID_NOP, "Delayed");
        fixture_input_int(f, BLOCK_PIN(f, sw, 0), 0);
        fixture_link(f, f->script_in, BLOCK_IN(f, sw, 0), 0);
        fixture_link(f, BLOCK_OUT(f, sw, 1), BLOCK_IN(f, sink, 0), 2);
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
    }
    for (unsigned round = 0; round < 2; ++round) {
        if (round) {
            for (int i = 0; i < 2; ++i) {
                engine_fixture_t *f = &pair[i];
                ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f->engine, f->script_id, true, true));
                /* No link subscribes to arm zero. It survives graph entry
                   and must be cleared alongside the selected delayed arm. */
                ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f->engine, BLOCK_OUT(f, sw, 0), true));
            }
        }
        vm_pair_step(pair);
        ASSERT_FALSE(nmo_engine_io_is_active(pair->engine, BLOCK_OUT(pair, sw, 0)));
        ASSERT_EQ(round, runs(pair, sink));
        vm_pair_step(pair);
        ASSERT_EQ(round, runs(pair, sink));
        vm_pair_step(pair);
        ASSERT_EQ(round + 1, runs(pair, sink));
    }
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, object_cell_filters_live_classes_before_both_test_operands)
{
    engine_fixture_t pair[2];
    nmo_object_id_t get = 0, test = 0, table = 0, target = 0, entity = 0, yes = 0;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
        table = fixture_create(f, NMO_CID_DATAARRAY, "Table");
        entity = fixture_create(f, NMO_CID_3DENTITY, "Entity");
        get = fixture_block(f, NMO_GUID(0x33b99f51, 0x07d95c45), "Get");
        test = fixture_block(f, NMO_GUID(0x17d66d26, 0x726b7dec), "Compare");
        yes = fixture_block(f, GUID_NOP, "True");
        ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f->tx, fixture_target(f, get), &target));
        fixture_input_int(f, BLOCK_PIN(f, get, 0), 0);
        fixture_input_int(f, BLOCK_PIN(f, get, 1), 0);
        fixture_input_int(f, BLOCK_PIN(f, test, 0), 1);
        nmo_object_id_t out = BLOCK_POUT(f, get, 0);
        ((nmo_parameter_state_t *)fixture_state(f, out))->type_guid = CKPGUID_3DENTITY;
        for (int j = 1; j <= 2; ++j) {
            nmo_object_id_t pin = BLOCK_PIN(f, test, j);
            ((nmo_parameterin_state_t *)fixture_state(f, pin))->type_guid = CKPGUID_3DENTITY;
            ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f->tx, out, pin));
        }
        fixture_link(f, f->script_in, BLOCK_IN(f, get, 0), 0);
        fixture_link(f, BLOCK_OUT(f, get, 0), BLOCK_IN(f, test, 0), 0);
        fixture_link(f, BLOCK_OUT(f, test, 0), BLOCK_IN(f, yes, 0), 0);
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
        ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f->engine, table, -1, CKARRAYTYPE_OBJECT, NMO_GUID_NULL));
        int32_t row;
        ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f->engine, table, -1, &row));
    }
    for (int step = 0; step < 4; ++step) {
        for (int i = 0; i < 2; ++i) {
            engine_fixture_t *f = &pair[i];
            nmo_object_id_t id = step == 2 ? entity : table;
            ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f->engine, target, &id, sizeof(id)));
            nmo_engine_cell_t cell = {.type = CKARRAYTYPE_OBJECT, .value = step == 1 ? table : entity};
            ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f->engine, table, 0, 0, &cell));
            if (step) ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f->engine, f->script_id, true, true));
        }
        vm_pair_step(pair);
        uint32_t word;
        read_value(pair, BLOCK_POUT(pair, get, 0), &word, sizeof(word));
        ASSERT_EQ(step == 1 || step == 2 ? 0u : entity, word);
        if (!step) {
            const eng_vm_host_t *h = pair->engine->vm_host;
            const eng_vm_slot_t *s = &h->vm_cache[eng_map_get(&pair->engine->node_map, get)];
            const nmo_vm_proto_t *p = &h->vm_cache[s->parent].plan->proto;
            uint64_t ins = p->code[p->children[s->ordinal].pc];
            ASSERT_EQ(VM_BB_GET_CELL, (uint8_t)ins);
            ASSERT_EQ(1u, h->tails);
        }
    }
    ASSERT_EQ(3u, runs(pair, yes));
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, direct_cell_comparison_preserves_queue_and_pulses)
{
    for (unsigned mode = 0; mode < 5; ++mode) {
        engine_fixture_t pair[2];
        nmo_object_id_t yes = 0, get = 0;
        for (int i = 0; i < 2; ++i) {
            engine_fixture_t *f = &pair[i];
            fixture_begin(f);
            nmo_object_id_t table = fixture_create(f, NMO_CID_DATAARRAY, "Table");
            get = fixture_block(f, NMO_GUID(0x33b99f51, 0x07d95c45), "Get");
            nmo_object_id_t test = fixture_block(f, NMO_GUID(0x17d66d26, 0x726b7dec), "Compare");
            yes = fixture_block(f, GUID_NOP, "True");
            fixture_input_int(f, fixture_target(f, get), (int32_t)table);
            fixture_input_int(f, BLOCK_PIN(f, get, 0), mode == 4 ? -1 : 0);
            fixture_input_int(f, BLOCK_PIN(f, get, 1), 0);
            fixture_input_int(f, BLOCK_PIN(f, test, 0), 1);
            for (int j = 1; j <= 2; ++j) {
                nmo_parameterin_state_t *pin = fixture_state(f, BLOCK_PIN(f, test, j));
                pin->type_guid = CKPGUID_INT;
            }
            fixture_input_int(f, BLOCK_PIN(f, test, 2), 17);
            ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f->tx, BLOCK_POUT(f, get, 0),
                                                               BLOCK_PIN(f, test, 1)));
            fixture_link(f, f->script_in, BLOCK_IN(f, get, 0), 0);
            fixture_link(f, BLOCK_OUT(f, get, 0), BLOCK_IN(f, test, 0), 0);
            fixture_link(f, BLOCK_OUT(f, test, 0), BLOCK_IN(f, yes, 0), 0);
            ((nmo_behavior_state_t *)fixture_state(f, get))->priority = 3;
            if (mode == 3) {
                nmo_object_id_t other = fixture_block(f, GUID_NOP, "Higher Priority");
                ((nmo_behavior_state_t *)fixture_state(f, other))->priority = 2;
                fixture_link(f, f->script_in, BLOCK_IN(f, other, 0), 0);
            }
            vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
            ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f->engine, table, -1, CKARRAYTYPE_INT, NMO_GUID_NULL));
            int32_t row = -1;
            ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f->engine, table, -1, &row));
            nmo_engine_cell_t cell = {.type = CKARRAYTYPE_INT, .value = 17};
            ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f->engine, table, row, 0, &cell));
            if (mode == 1) ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f->engine, BLOCK_OUT(f, get, 1), true));
            if (mode == 2) eng_set_node_active(f->engine, eng_map_get(&f->engine->node_map, test), true);
        }
        vm_pair_step(pair);
        ASSERT_EQ(mode == 4 ? 0u : 1u, runs(pair, yes));
        ASSERT_EQ(mode == 0 ? 1u : 0u, pair->engine->vm_host->tails);
        ASSERT_EQ(NMO_ENGINE_INTRINSIC_GET_CELL, vm_node(pair, get)->intrinsic);
        fixture_end(pair);
        fixture_end(pair + 1);
    }
}

TEST(engine_vm, calculator_guards_live_text_and_reads_live_operands)
{
    engine_fixture_t pair[2];
    nmo_object_id_t id = 0;
    const char *expr[] = {"2-(a*3)", "2-(a*3)", "7+(a*4)", "a/(a-a)", "a+$", "2-(a*3)"};
    const float expected[] = {-1, -4, 19, 0, 0, -16};
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
        id = fixture_block(f, NMO_GUID(0x4bc209b8, 0x5b3679b0), "Calculate");
        fixture_input_value(f, BLOCK_PIN(f, id, 0), expr[0], strlen(expr[0]) + 1);
        const float input = 1;
        fixture_input_value(f, BLOCK_PIN(f, id, 1), &input, sizeof(input));
        fixture_link(f, f->script_in, BLOCK_IN(f, id, 0), 0);
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
    }
    for (unsigned j = 0; j < sizeof(expr) / sizeof(*expr); ++j) {
        for (int i = 0; j && i < 2; ++i) {
            engine_fixture_t *f = &pair[i];
            nmo_engine_block_t b = {.engine = f->engine, .node = eng_map_get(&f->engine->node_map, id)};
            float input = (float)(j + 1);
            ASSERT_EQ(NMO_OK, nmo_engine_block_set_input_source_value(&b, 1, &input, sizeof(input)));
            ASSERT_EQ(NMO_OK, nmo_engine_block_set_input_source_value(&b, 0, expr[j], strlen(expr[j]) + 1));
            ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f->engine, f->script_id, true, true));
        }
        vm_pair_step(pair);
        if (!j && eng_calc_environment()) ASSERT_EQ(1u, pair->engine->vm_host->inline_calls);
        float value;
        read_value(pair, BLOCK_POUT(pair, id, 0), &value, sizeof(value));
        ASSERT_FLOAT_EQ(expected[j], value, 0.00001f);
    }
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, derived_float_subtraction_publishes_before_test)
{
    engine_fixture_t pair[2];
    nmo_object_id_t yes = 0, out = 0;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
        nmo_object_id_t op = fixture_block(f, NMO_GUID(0x2d5d6d01, 0x6a353eb0), "Subtract");
        nmo_object_id_t test = fixture_block(f, NMO_GUID(0x17d66d26, 0x726b7dec), "Compare");
        yes = fixture_block(f, GUID_NOP, "Match");
        nmo_behavior_state_t *state = fixture_state(f, op);
        out = BLOCK_POUT(f, op, 0);
        ((nmo_parameter_state_t *)fixture_state(f, out))->type_guid = CKPGUID_TIME;
        const uint32_t guid[] = {NMO_OP_GUID_SUBTRACT.d1, NMO_OP_GUID_SUBTRACT.d2};
        const float inputs[] = {1.25f, 2.75f};
        for (unsigned k = 0; k < 2; ++k) {
            nmo_object_id_t local = nmo_behavior_ref_array_get_id(&state->local_parameters, k + 1);
            ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(f->tx, local,
                       (const uint8_t *)&guid[k], sizeof(guid[k])));
            nmo_object_id_t pin = BLOCK_PIN(f, op, k);
            ((nmo_parameterin_state_t *)fixture_state(f, pin))->type_guid = CKPGUID_TIME;
            fixture_input_value(f, pin, &inputs[k], sizeof(inputs[k]));
            ((nmo_parameterin_state_t *)fixture_state(f, BLOCK_PIN(f, test, k + 1)))->type_guid = CKPGUID_TIME;
        }
        const float expected = -1.5f;
        fixture_input_int(f, BLOCK_PIN(f, test, 0), 1);
        fixture_input_value(f, BLOCK_PIN(f, test, 2), &expected, sizeof(expected));
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f->tx, out, BLOCK_PIN(f, test, 1)));
        fixture_link(f, f->script_in, BLOCK_IN(f, op, 0), 0);
        fixture_link(f, BLOCK_OUT(f, op, 0), BLOCK_IN(f, test, 0), 0);
        fixture_link(f, BLOCK_OUT(f, test, 0), BLOCK_IN(f, yes, 0), 0);
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
    }
    vm_pair_step(pair);
    float result;
    read_value(pair, out, &result, sizeof(result));
    ASSERT_FLOAT_EQ(-1.5f, result, 0.00001f);
#ifndef NMO_KERNEL_PROBE_COPIES
    ASSERT_TRUE(pair->engine->vm_host->forwarded > 0);
#endif
    ASSERT_EQ(1u, runs(pair, yes));
    ASSERT_EQ(3u, pair->engine->vm_host->inline_calls);
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, delayed_switch_group_wakes_on_last_dependency)
{
    engine_fixture_t pair[2];
    nmo_object_id_t sw[2], sink;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
        sink = fixture_block(f, GUID_NOP, "Changed");
        for (int j = 0; j < 2; ++j) {
            sw[j] = fixture_block(f, NMO_GUID(0xeb506901, 0x984afccc), "Poll");
            fixture_input_int(f, BLOCK_PIN(f, sw[j], 0), j);
            fixture_link(f, f->script_in, BLOCK_IN(f, sw[j], 0), 0);
            fixture_link(f, BLOCK_OUT(f, sw[j], 1 - j), BLOCK_IN(f, sw[j], 0), 1);
            fixture_link(f, BLOCK_OUT(f, sw[j], j), BLOCK_IN(f, sink, 0), 0);
        }
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
    }
    vm_pair_step(pair);
    vm_pair_step(pair);
    ASSERT_EQ(0u, runs(pair, sink));
    for (int i = 0; i < 2; ++i) {
        nmo_engine_t *e = pair[i].engine;
        nmo_engine_block_t b = {.engine = e, .node = eng_map_get(&e->node_map, sw[1])};
        int32_t zero = 0;
        ASSERT_EQ(NMO_OK, nmo_engine_block_set_input_source_value(&b, 0, &zero, sizeof(zero)));
    }
    vm_pair_step(pair);
    vm_pair_step(pair);
    ASSERT_EQ(4u, runs(pair, sw[0]));
    ASSERT_EQ(3u, runs(pair, sw[1]));
    ASSERT_EQ(1u, runs(pair, sink));
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, wave_control_region_reads_live_words)
{
    engine_fixture_t pair[2];
    nmo_object_id_t sound, controls[3];
    const nmo_guid_t kinds[] = {NMO_GUID(0x33613f21, 0x776b185b), NMO_GUID(0x7b7c731e, 0x175b27a3),
                                NMO_GUID(0x6a5f17af, 0x63480864)};
    const nmo_engine_sound_control_t fields[] = {NMO_ENGINE_SOUND_GAIN, NMO_ENGINE_SOUND_PITCH, NMO_ENGINE_SOUND_PAN};
    const float values[] = {0.75f, 1.25f, -0.0f};
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin_document(f);
        sound = fixture_create(f, NMO_CID_WAVESOUND, "Sound");
        f->script_id = fixture_add_script(f, "Script", &f->script_in);
        fixture_begin_edit(f);
        nmo_object_id_t from = f->script_in;
        for (int j = 0; j < 3; ++j) {
            controls[j] = fixture_block(f, kinds[j], "Control");
            fixture_input_int(f, fixture_target(f, controls[j]), (int32_t)sound);
            fixture_input_value(f, BLOCK_PIN(f, controls[j], 0), &values[j], sizeof(float));
            fixture_link(f, from, BLOCK_IN(f, controls[j], 0), 0);
            from = BLOCK_OUT(f, controls[j], 0);
        }
        fixture_link(f, from, BLOCK_IN(f, controls[0], 0), 1);
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
    }
    for (int round = 0; round < 2; ++round) {
        vm_pair_step(pair);
        if (!round) ASSERT_EQ(3u, pair->engine->vm_host->inline_calls);
        for (int i = 0; i < 2; ++i) {
            nmo_engine_t *e = pair[i].engine;
            for (int j = 0; j < 3; ++j) {
                float value;
                ASSERT_TRUE(nmo_engine_sound_read_control(e, sound, fields[j], &value));
                /* A nonpositive pitch is stored verbatim but plays at unity. */
                if (fields[j] == NMO_ENGINE_SOUND_PITCH && round) {
                    ASSERT_FLOAT_EQ(1.0f, value, 0.0f);
                    value = eng_sound_state(e, sound)->pitch;
                }
                float expected = values[(j + round) % 3];
                ASSERT_EQ(0, memcmp(&value, &expected, sizeof(float)));
                if (round) continue;
                nmo_engine_block_t b = {.engine = e, .node = eng_map_get(&e->node_map, controls[j])};
                ASSERT_EQ(NMO_OK, nmo_engine_block_set_input_source_value(&b, 0, &values[(j + 1) % 3], sizeof(float)));
            }
        }
    }
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, nested_feedback_wakes_and_counts_once)
{
    engine_fixture_t pair[2];
    nmo_object_id_t graph = 0, sw, sink;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_graph(f->tx, f->script_id, "Poll", &graph));
        sw = fixture_block_in(f, graph, NMO_GUID(0xeb506901, 0x984afccc), "Check");
        sink = fixture_block_in(f, graph, GUID_NOP, "Wake");
        fixture_input_int(f, BLOCK_PIN(f, sw, 0), 0);
        fixture_link_in(f, graph, BLOCK_OUT(f, sw, 1), BLOCK_IN(f, sw, 0), 1);
        fixture_link_in(f, graph, BLOCK_OUT(f, sw, 0), BLOCK_IN(f, sink, 0), 0);
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
        eng_set_node_active(f->engine, eng_map_get(&f->engine->node_map, graph), true);
        eng_set_node_active(f->engine, eng_map_get(&f->engine->node_map, sw), true);
    }
    vm_pair_step(pair);
    vm_pair_step(pair);
    ASSERT_EQ(2u, runs(pair, graph));
    ASSERT_EQ(0u, runs(pair, sink));
    for (int i = 0; i < 2; ++i) {
        nmo_engine_t *e = pair[i].engine;
        nmo_engine_block_t b = {.engine = e, .node = eng_map_get(&e->node_map, sw)};
        int32_t on = 1;
        ASSERT_EQ(NMO_OK, nmo_engine_block_set_input_source_value(&b, 0, &on, sizeof(on)));
    }
    vm_pair_step(pair);
    ASSERT_EQ(3u, runs(pair, graph));
    ASSERT_EQ(3u, runs(pair, sw));
    ASSERT_EQ(1u, runs(pair, sink));
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_vm, wave_chain_forwards_only_shared_words)
{
    engine_fixture_t pair[2];
    nmo_object_id_t sound, controls[3], source = 0;
    const float initial = 0.75f, last = 0.5f;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin_document(f);
        sound = fixture_create(f, NMO_CID_WAVESOUND, "Sound");
        f->script_id = fixture_add_script(f, "Script", &f->script_in);
        fixture_begin_edit(f);
        nmo_object_id_t from = f->script_in;
        for (int j = 0; j < 3; ++j) {
            controls[j] = fixture_block(f, j == 0 ? NMO_GUID(0x33613f21, 0x776b185b) :
                j == 1 ? NMO_GUID(0x7b7c731e, 0x175b27a3) : NMO_GUID(0x6a5f17af, 0x63480864), "Control");
            fixture_input_int(f, fixture_target(f, controls[j]), (int32_t)sound);
            nmo_object_id_t pin = BLOCK_PIN(f, controls[j], 0);
            if (j == 1) {
                ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f->tx, source, pin));
            } else {
                fixture_input_value(f, pin, j == 0 ? &initial : &last, sizeof(float));
                if (!j) source = f->values[f->value_count - 1].param;
            }
            fixture_link(f, from, BLOCK_IN(f, controls[j], 0), 0);
            from = BLOCK_OUT(f, controls[j], 0);
        }
        fixture_link(f, from, BLOCK_IN(f, controls[0], 0), 1);
        vm_start(f, i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
    }
    for (int j = 0; j < 2; ++j) {
        float expected = initial + j;
        for (int i = 0; i < 2; ++i)
            ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(pair[i].engine, source, &expected, sizeof(float)));
        vm_pair_step(pair);
        const eng_vm_host_t *h = pair->engine->vm_host;
        for (int k = 0; k < 2; ++k) {
            const eng_vm_slot_t *slot = &h->vm_cache[eng_map_get(&pair->engine->node_map, controls[k])];
            const nmo_vm_proto_t *p = &h->vm_cache[slot->parent].plan->proto;
            uint64_t ins = p->code[p->children[slot->ordinal].pc];
            ASSERT_EQ(VM_BB_SOUND_CONTROL, (uint8_t)ins);
            ASSERT_EQ(k == 0, (uint16_t)(ins >> 16) != 0);
        }
        const nmo_wavesound_state_t *s = eng_sound_state(pair->engine, sound);
        ASSERT_FLOAT_EQ(expected, s->gain, 0.0f);
        ASSERT_FLOAT_EQ(expected, s->pitch, 0.0f);
        ASSERT_FLOAT_EQ(last, s->pan, 0.0f);
    }
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_vm, sibling_countdowns_observe_local_edits_and_stop);
    REGISTER_TEST(engine_vm, spring_reads_live_pins_and_honors_stop_after_resume);
    REGISTER_TEST(engine_vm, nested_idle_keys_rebuild_the_execution_mask);
    REGISTER_TEST(engine_vm, nested_feedback_wakes_and_counts_once);
    REGISTER_TEST(engine_vm, wave_chain_forwards_only_shared_words);
    REGISTER_TEST(engine_vm, wave_control_region_reads_live_words);
    REGISTER_TEST(engine_vm, latched_feedback_wakes_on_change_and_pending_output);
    REGISTER_TEST(engine_vm, delayed_switch_group_wakes_on_last_dependency);
    REGISTER_TEST(engine_vm, idle_polls_observe_live_words_messages_and_pending_outputs);
    REGISTER_TEST(engine_vm, derived_float_subtraction_publishes_before_test);
    REGISTER_TEST(engine_vm, calculator_guards_live_text_and_reads_live_operands);
    REGISTER_TEST(engine_vm, fused_switch_preserves_delays_and_pending_outputs);
    REGISTER_TEST(engine_vm, object_cell_filters_live_classes_before_both_test_operands);
    REGISTER_TEST(engine_vm, direct_cell_comparison_preserves_queue_and_pulses);
    REGISTER_TEST(engine_vm, numeric_defaults_and_word_switch_use_live_slots);
    REGISTER_TEST(engine_vm, prism_materials_follow_live_inputs_in_face_order);
    REGISTER_TEST(engine_vm, countdown_defers_only_without_input_pulses);
    REGISTER_TEST(engine_vm, wide_fanout_rearms_above_bit_63_and_delayed_sibling_survives);
    REGISTER_TEST(engine_vm, numeric_test_rounds_integers_and_handles_disabled_operator);
    REGISTER_TEST(engine_vm, traced_feedback_matches_ordinary_control_events);
    REGISTER_TEST(engine_vm, dispatch_only_observes_sleep_and_keyboard_wakeup);
    REGISTER_TEST(engine_vm, key_program_dependencies_and_revalidation);
    REGISTER_TEST(engine_vm, parameter_trace_keeps_every_store);
    REGISTER_TEST(engine_vm, key_event_preserves_priority_and_transitions);
    REGISTER_TEST(engine_vm, copied_graph_keeps_a_ready_child_without_a_new_edge);
    REGISTER_TEST(engine_vm, external_pulse_and_preactivated_child);
    REGISTER_TEST(engine_vm, resize_invalidates_expanded_destination);
    REGISTER_TEST(engine_vm, message_wait_keeps_script_until_stop);
    REGISTER_TEST(engine_vm, tail_jump_requires_single_output_and_inline_target);
    REGISTER_TEST(engine_vm, copy_retains_versioned_functions_and_switch_off_wins);
    REGISTER_TEST(engine_vm, delayer_and_timer_reset_publish_before_read);
    REGISTER_TEST(engine_vm, direct_group_queries_follow_membership_and_preserve_invalid_inputs);
    REGISTER_TEST(engine_vm, rate_feedback_preserves_signed_zero_and_wakes_on_resize);
    REGISTER_TEST(engine_vm, direct_diamond_publishes_every_distinct_slot);
    REGISTER_TEST(engine_vm, statistics_forces_counters_and_strict_failure_stops_dispatch);
TEST_MAIN_END()
