#include "engine_fixture.h"
#include "../../src/engine/io/media/media.h"
#include "behavior/nmo_behavior_analyze.h"
#include "engine/sdk/nmo_engine_files.h"

#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "type/nmo_operations.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#include <math.h>

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)
#define GUID_COUNTER NMO_GUID(0x998f000f, 0xf000f899)
#define GUID_BINARY_SWITCH NMO_GUID(0xeb506901, 0x984afccc)
#define GUID_DELAYER NMO_GUID(0x15d472a5, 0x3bea409f)
#define GUID_CHRONO NMO_GUID(0x5e2f1788, 0x4f965a44)
#define GUID_TIME_SETTINGS NMO_GUID(0x060a0f8c, 0x09203b5f)
#define GUID_IDENTITY NMO_GUID(0x15151652, 0xaeefffd5)
#define GUID_SHOW NMO_GUID(0xa85a213a, 0xef78d52a)
#define GUID_FLUSH_TEXTURES NMO_GUID(0x734f73b4, 0x01fc79ac)
#define GUID_PER_SECOND NMO_GUID(0x448e54ce, 0x75a655c5)
#define GUID_THRESHOLD NMO_GUID(0x655e6af4, 0x08c0596f)
#define GUID_INTERPOLATOR NMO_GUID(0x35503950, 0x2dde7a65)
#define GUID_SET_COMPONENT NMO_GUID(0x6e800755, 0x57b64acb)
#define GUID_CALL_SCRIPT NMO_GUID(0x1a7d5b17, 0x70630fed)

static void input_float(engine_fixture_t *f, nmo_object_id_t pin, float value)
{
    fixture_input_value(f, pin, &value, sizeof(value));
}

typedef struct event_log {
    size_t infinite_loops;
    size_t unknown_blocks;
    size_t operations_run;
    size_t effects;
    nmo_object_id_t effect_target;
} event_log_t;

static void log_event(const nmo_engine_event_t *event, void *user_data)
{
    event_log_t *log = (event_log_t *)user_data;
    log->infinite_loops += event->kind == NMO_ENGINE_EVENT_INFINITE_LOOP;
    log->unknown_blocks += event->kind == NMO_ENGINE_EVENT_UNKNOWN_BLOCK;
    log->operations_run += event->kind == NMO_ENGINE_EVENT_OPERATION && event->result == NMO_OK;
    if (event->kind == NMO_ENGINE_EVENT_EFFECT) {
        log->effects++;
        log->effect_target = event->object_id;
    }
}

/* ========================================================================== */

TEST(engine, script_start_runs_first_block_and_finishes)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t a = fixture_block(&f, GUID_NOP, "A");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, a, 0), 0);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, f.script_id));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, a));
    ASSERT_EQ(1u, runs(&f, f.script_id));
    /* Nothing left to run: the script deactivates and is not executed again */
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, f.script_id));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, f.script_id));
    ASSERT_EQ(2u, nmo_engine_frame(f.engine));
    fixture_end(&f);
}

typedef struct frame_reentry {
    nmo_engine_t *engine;
    unsigned frames;
    nmo_status_t status;
} frame_reentry_t;

static void try_nested_step(const nmo_engine_event_t *event, void *user_data)
{
    frame_reentry_t *frame = user_data;
    if (event->kind == NMO_ENGINE_EVENT_FRAME_BEGIN && frame->frames++ == 0) {
        frame->status = nmo_engine_step(frame->engine, 1.0f);
    }
}

TEST(engine, frame_steps_reject_invalid_deltas_and_reentry)
{
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit(&f, NULL);
    frame_reentry_t reentry = {.engine = f.engine};
    nmo_engine_set_trace(f.engine, try_nested_step, &reentry);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_engine_step(f.engine, NAN));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_engine_step(f.engine, INFINITY));
    ASSERT_EQ(0u, nmo_engine_frame(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, reentry.status);
    ASSERT_EQ(1u, reentry.frames);
    ASSERT_EQ(1u, nmo_engine_frame(f.engine));
    fixture_end(&f);
}

TEST(engine, delayed_link_activates_its_target_after_the_delay)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t a = fixture_block(&f, GUID_NOP, "A");
    nmo_object_id_t b = fixture_block(&f, GUID_NOP, "B");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, a, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, a, 0), BLOCK_IN(&f, b, 0), 2);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, a));
    ASSERT_EQ(0u, runs(&f, b));
    ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, f.script_id));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(0u, runs(&f, b));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, b));
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, f.script_id));
    fixture_end(&f);
}

TEST(engine, deleting_a_pending_link_or_its_input_cancels_activation)
{
    for (int delete_input = 0; delete_input < 2; delete_input++) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t target = fixture_block(&f, GUID_NOP, "Target");
        nmo_object_id_t input = BLOCK_IN(&f, target, 0);
        nmo_object_id_t link = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_behavior_link(f.tx, f.script_id, f.script_in,
                                                            input, 2, &link));
        fixture_commit(&f, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, f.script_id));

        nmo_engine_destroy_object(f.engine, delete_input ? input : link);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        ASSERT_EQ(0u, runs(&f, target));
        ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, f.script_id));
        fixture_end(&f);
    }
}

TEST(engine, immediate_loop_runs_within_one_frame)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t counter = fixture_block(&f, GUID_COUNTER, "Counter");
    nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Done");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, counter, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, counter, 1), BLOCK_IN(&f, counter, 1), 0);
    fixture_link(&f, BLOCK_OUT(&f, counter, 0), BLOCK_IN(&f, done, 0), 0);
    int32_t count = 5;
    fixture_input_value(&f, BLOCK_PIN(&f, counter, 0), &count, sizeof(count));
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    /* CounterV2 with Start Index and Step unset (1): five loops, then Out */
    ASSERT_EQ(6u, runs(&f, counter));
    ASSERT_EQ(1u, runs(&f, done));
    int32_t value = 0;
    read_value(&f, BLOCK_POUT(&f, counter, 0), &value, sizeof(value));
    ASSERT_EQ(6, value);
    fixture_end(&f);
}

typedef struct execution_order {
    nmo_object_id_t first, second;
    nmo_object_id_t done[2];
    unsigned count;
} execution_order_t;

static void record_execution_order(const nmo_engine_event_t *event, void *user_data)
{
    execution_order_t *order = user_data;
    if (event->kind == NMO_ENGINE_EVENT_EXECUTE && order->count < 2 &&
        (event->behavior_id == order->first || event->behavior_id == order->second)) {
        order->done[order->count++] = event->behavior_id;
    }
}

TEST(engine, explicit_pulses_are_consumed_by_the_called_graph)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t source = fixture_block(&f, GUID_NOP, "Source");
    nmo_object_id_t sink = fixture_block(&f, GUID_NOP, "Sink");
    nmo_object_id_t output = BLOCK_OUT(&f, source, 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, source, 0), 0);
    fixture_link(&f, output, BLOCK_IN(&f, sink, 0), 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_engine_set_io_active(NULL, output, true));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_engine_set_io_active(f.engine, source, true));
    ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f.engine, f.script_in, false));
    ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f.engine, output, true));
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, output));
    ASSERT_EQ(0u, nmo_engine_behavior_execution_count(f.engine, sink));
    nmo_engine_call_behavior(f.engine, f.script_id, false);
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, output));
    ASSERT_EQ(0u, nmo_engine_behavior_execution_count(f.engine, source));
    ASSERT_EQ(1u, nmo_engine_behavior_execution_count(f.engine, sink));
    nmo_engine_call_behavior(f.engine, f.script_id, false);
    ASSERT_EQ(1u, nmo_engine_behavior_execution_count(f.engine, sink));
    ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f.engine, f.script_in, true));
    nmo_engine_call_behavior(f.engine, f.script_id, false);
    ASSERT_EQ(1u, nmo_engine_behavior_execution_count(f.engine, source));
    ASSERT_EQ(2u, nmo_engine_behavior_execution_count(f.engine, sink));
    fixture_end(&f);
}

TEST(engine, output_links_have_an_order_independent_of_the_graph)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t source = fixture_block(&f, GUID_NOP, "Source");
    execution_order_t order = {fixture_block(&f, GUID_NOP, "First"),
                               fixture_block(&f, GUID_NOP, "Second"), {0}, 0};
    nmo_object_id_t output = BLOCK_OUT(&f, source, 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, source, 0), 0);
    fixture_link(&f, output, BLOCK_IN(&f, order.first, 0), 0);
    fixture_link(&f, output, BLOCK_IN(&f, order.second, 0), 0);
    nmo_behavior_state_t *script = fixture_state(&f, f.script_id);
    ASSERT_NOT_NULL(script);
    ASSERT_EQ(3u, script->sub_behavior_links.count);
    nmo_behavior_ref_t *links = script->sub_behavior_links.data;
    nmo_behavior_ref_t first = links[1];
    links[1] = links[2];
    links[2] = first;
    fixture_commit(&f, NULL);
    nmo_engine_set_trace(f.engine, record_execution_order, &order);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(2u, order.count);
    ASSERT_EQ(order.second, order.done[0]);
    ASSERT_EQ(order.first, order.done[1]);
    order.count = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_move_io_link(f.engine, output, 1, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(2u, order.count);
    ASSERT_EQ(order.first, order.done[0]);
    ASSERT_EQ(order.second, order.done[1]);
    fixture_end(&f);
}

TEST(engine, binary_switch_follows_its_condition)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t sw = fixture_block(&f, GUID_BINARY_SWITCH, "Switch");
    nmo_object_id_t yes = fixture_block(&f, GUID_NOP, "Yes");
    nmo_object_id_t no = fixture_block(&f, GUID_NOP, "No");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, sw, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, sw, 0), BLOCK_IN(&f, yes, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, sw, 1), BLOCK_IN(&f, no, 0), 0);
    int32_t condition = 0;
    fixture_input_value(&f, BLOCK_PIN(&f, sw, 0), &condition, sizeof(condition));
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(0u, runs(&f, yes));
    ASSERT_EQ(1u, runs(&f, no));
    fixture_end(&f);
}

TEST(engine, delayer_waits_for_its_time)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t delayer = fixture_block(&f, GUID_DELAYER, "Delayer");
    nmo_object_id_t after = fixture_block(&f, GUID_NOP, "After");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, delayer, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, delayer, 0), BLOCK_IN(&f, after, 0), 0);
    float wait = 100.0f;
    fixture_input_value(&f, BLOCK_PIN(&f, delayer, 0), &wait, sizeof(wait));
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 3; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
        ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, delayer));
    }
    ASSERT_EQ(0u, runs(&f, after));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
    ASSERT_EQ(4u, runs(&f, delayer));
    ASSERT_EQ(1u, runs(&f, after));
    float elapsed = 0.0f;
    read_value(&f, BLOCK_POUT(&f, delayer, 0), &elapsed, sizeof(elapsed));
    ASSERT_TRUE(elapsed >= 100.0f);
    fixture_end(&f);
}

TEST(engine, elapsed_step_keeps_raw_chrono_and_scaled_delayer_time)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t settings = fixture_block(&f, GUID_TIME_SETTINGS, "Time Settings");
    nmo_object_id_t chrono = fixture_block(&f, GUID_CHRONO, "Chrono");
    nmo_object_id_t delayer = fixture_block(&f, GUID_DELAYER, "Delayer");
    nmo_object_id_t after = fixture_block(&f, GUID_NOP, "Done");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, settings, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, settings, 0), BLOCK_IN(&f, chrono, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, settings, 0), BLOCK_IN(&f, delayer, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, delayer, 0), BLOCK_IN(&f, after, 0), 0);
    input_float(&f, BLOCK_PIN(&f, settings, 2), 0.5f);
    input_float(&f, BLOCK_PIN(&f, settings, 6), 200.0f);
    input_float(&f, BLOCK_PIN(&f, delayer, 0), 150.0f);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_step_elapsed(f.engine, 500));
    float elapsed = 0;
    read_value(&f, BLOCK_POUT(&f, chrono, 0), &elapsed, sizeof(elapsed));
    ASSERT_FLOAT_EQ(500.0f, elapsed, 0.001f);
    ASSERT_EQ(0u, runs(&f, after));
    ASSERT_FLOAT_EQ(100.0f, nmo_engine_time(f.engine), 0.001f);
    ASSERT_EQ(NMO_OK, nmo_engine_step_elapsed(f.engine, 100));
    read_value(&f, BLOCK_POUT(&f, chrono, 0), &elapsed, sizeof(elapsed));
    ASSERT_FLOAT_EQ(600.0f, elapsed, 0.001f);
    ASSERT_EQ(1u, runs(&f, after));
    ASSERT_FLOAT_EQ(150.0f, nmo_engine_time(f.engine), 0.001f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25));
    read_value(&f, BLOCK_POUT(&f, chrono, 0), &elapsed, sizeof(elapsed));
    ASSERT_FLOAT_EQ(625.0f, elapsed, 0.001f);
    ASSERT_FLOAT_EQ(175.0f, nmo_engine_time(f.engine), 0.001f);
    fixture_end(&f);
}

typedef struct story_time_log {
    double story_time[2];
    double frame_start[2];
    unsigned observations, frames;
} story_time_log_t;

static int observe_story_time(nmo_engine_block_t *block)
{
    story_time_log_t *log = nmo_engine_block_user_data(block);
    if (log->observations < 2) {
        log->story_time[log->observations++] = nmo_engine_time(nmo_engine_block_engine(block));
    }
    nmo_engine_block_activate_input(block, 0, false);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static void record_frame_start(const nmo_engine_event_t *event, void *user_data)
{
    story_time_log_t *log = user_data;
    if (event->kind == NMO_ENGINE_EVENT_FRAME_BEGIN && log->frames < 2) {
        log->frame_start[log->frames++] = event->time;
    }
}

TEST(engine, story_time_advances_before_behaviors_on_variable_frames)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t observer = fixture_block(&f, GUID_NOP, "Time Observer");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, observer, 0), 0);
    fixture_commit(&f, NULL);
    story_time_log_t log = {0};
    nmo_engine_block_desc_t block = {
        .guid = GUID_NOP, .name = "Time Observer", .function = observe_story_time, .user_data = &log,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &block));
    nmo_engine_set_trace(f.engine, record_frame_start, &log);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20));
    ASSERT_EQ(2u, log.observations);
    ASSERT_EQ(2u, log.frames);
    ASSERT_FLOAT_EQ(10, log.story_time[0], 0);
    ASSERT_FLOAT_EQ(30, log.story_time[1], 0);
    ASSERT_FLOAT_EQ(0, log.frame_start[0], 0);
    ASSERT_FLOAT_EQ(10, log.frame_start[1], 0);
    ASSERT_FLOAT_EQ(30, nmo_engine_time(f.engine), 0);
    fixture_end(&f);
}

TEST(engine, output_writes_reach_the_end_of_a_long_destination_chain)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t first = 0, previous = 0;
    for (unsigned i = 0; i < 80; i++) {
        nmo_object_id_t output = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id,
                    NMO_SCRIPT_EDIT_PARAM_OUT, CKPGUID_INT, "Forward", &output));
        if (previous != 0) {
            ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, previous, output));
        } else {
            first = output;
        }
        previous = output;
    }
    nmo_object_id_t local = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id,
                  NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_INT, "Result", &local));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, previous, local));
    fixture_commit(&f, NULL);

    int32_t written = 271, value = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, first, &written, sizeof(written)));
    read_value(&f, local, &value, sizeof(value));
    ASSERT_EQ(written, value);
    fixture_end(&f);
}

TEST(engine, operation_output_is_computed_when_read)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t identity = fixture_block(&f, GUID_IDENTITY, "Identity");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, identity, 0), 0);

    nmo_object_id_t a = 0, b = 0, op = 0;
    float va = 2.5f, vb = 3.0f;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_FLOAT, "A", &a));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_FLOAT, "B", &b));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(f.tx, a, (const uint8_t *)&va, 4));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(f.tx, b, (const uint8_t *)&vb, 4));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, NMO_OP_GUID_ADD, a, b, 0,
                                                    &op));
    const nmo_parameteroperation_state_t *op_state =
        (const nmo_parameteroperation_state_t *)fixture_state(&f, op);
    ASSERT_NOT_NULL(op_state);
    /* Both pairs read the sum. Only the FLOAT destination should demand it. */
    nmo_object_id_t sum = nmo_parameteroperation_out_id(op_state);
    nmo_object_id_t rejected = BLOCK_POUT(&f, identity, 0), pin = 0, accepted = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, rejected, CKPGUID_BOOL));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, sum, BLOCK_PIN(&f, identity, 0)));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, identity, NMO_SCRIPT_EDIT_PARAM_IN,
                                                    CKPGUID_FLOAT, "Sum", &pin));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, identity, NMO_SCRIPT_EDIT_PARAM_OUT,
                                                    CKPGUID_FLOAT, "Accepted", &accepted));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, sum, pin));
    fixture_commit(&f, NULL);

    event_log_t log = {0};
    nmo_engine_set_trace(f.engine, log_event, &log);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, identity));
    ASSERT_EQ(1u, log.operations_run);
    float result = 0.0f;
    read_value(&f, accepted, &result, sizeof(result));
    ASSERT_TRUE(result == 5.5f);

    /* The engine's values change; the document's do not */
    float changed = 10.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, a, &changed, sizeof(changed)));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(2u, log.operations_run);
    read_value(&f, accepted, &result, sizeof(result));
    ASSERT_TRUE(result == 13.0f);
    fixture_end(&f);
}

TEST(engine, mixed_addition_converts_operands_for_the_declared_result)
{
    for (unsigned integer_result = 0; integer_result < 2; integer_result++) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t identity = fixture_block(&f, GUID_IDENTITY, "Read sum");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, identity, 0), 0);
        nmo_guid_t result_type = integer_result ? CKPGUID_INT : CKPGUID_FLOAT;
        if (integer_result) {
            ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, BLOCK_PIN(&f, identity, 0), result_type));
            ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, BLOCK_POUT(&f, identity, 0), result_type));
        }
        nmo_object_id_t integer = 0, real = 0, op = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                       CKPGUID_INT, "Integer", &integer));
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                       CKPGUID_FLOAT, "Float", &real));
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation_ex(
            f.tx, f.script_id, NMO_OP_GUID_ADD, result_type,
            integer_result ? CKPGUID_INT : CKPGUID_FLOAT, integer_result ? CKPGUID_FLOAT : CKPGUID_INT,
            integer_result ? integer : real, integer_result ? real : integer, 0, &op));
        const nmo_parameteroperation_state_t *state = fixture_state(&f, op);
        ASSERT_NOT_NULL(state);
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(
            f.tx, nmo_parameteroperation_out_id(state), BLOCK_PIN(&f, identity, 0)));
        fixture_commit(&f, NULL);
        /* The FLOAT binding keeps the INT exact until the sum is stored.
         * The INT binding truncates its FLOAT operand before adding. */
        const struct {
            int32_t integer;
            float real;
            uint32_t float_word, int_word;
        } samples[] = {
            {16777217, -16777216.0f, 0x3f800000u, 1u},
            {1, -0.75f, 0x3e800000u, 1u},
        };
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        for (size_t i = 0; i < sizeof(samples) / sizeof(samples[0]); ++i) {
            ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, integer, &samples[i].integer,
                                                         sizeof(samples[i].integer)));
            ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, real, &samples[i].real,
                                                         sizeof(samples[i].real)));
            if (i != 0)
                ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
            uint32_t result = UINT32_MAX;
            read_value(&f, BLOCK_POUT(&f, identity, 0), &result, sizeof(result));
            ASSERT_EQ(integer_result ? samples[i].int_word : samples[i].float_word, result);
        }
        fixture_end(&f);
    }
}

TEST(engine, unknown_block_stops_or_passes_the_flow)
{
    nmo_engine_options_t options = nmo_engine_options_default();
    for (int pass = 0; pass < 2; pass++) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t a = fixture_block(&f, GUID_NOP, "A");
        nmo_object_id_t b = fixture_block(&f, GUID_NOP, "B");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, a, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, a, 0), BLOCK_IN(&f, b, 0), 0);
        options.unknown_block = pass ? NMO_ENGINE_UNKNOWN_BLOCK_PASS : NMO_ENGINE_UNKNOWN_BLOCK_STOP;
        fixture_commit_bare(&f, &options);

        event_log_t log = {0};
        nmo_engine_set_trace(f.engine, log_event, &log);
        ASSERT_FALSE(nmo_engine_has_block(f.engine, GUID_NOP));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        ASSERT_EQ(1u, runs(&f, a));
        ASSERT_EQ(pass ? 1u : 0u, runs(&f, b));
        ASSERT_EQ(pass ? 2u : 1u, log.unknown_blocks);
        fixture_end(&f);
    }
}

TEST(engine, effect_block_reports_its_target_and_continues)
{
    const nmo_guid_t guids[] = {GUID_SHOW, GUID_FLUSH_TEXTURES};
    const char *names[] = {"Show", "TT_FlushTextures"};
    for (size_t i = 0; i < sizeof(guids) / sizeof(guids[0]); ++i) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t effect = fixture_block(&f, guids[i], names[i]);
        nmo_object_id_t after = fixture_block(&f, GUID_NOP, "After");
        ASSERT_TRUE(effect != 0);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, effect, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, effect, 0), BLOCK_IN(&f, after, 0), 0);
        if (fixture_target(&f, effect) != 0)
            fixture_input_int(&f, fixture_target(&f, effect), (int32_t)f.owner_id);
        fixture_commit(&f, NULL);

        event_log_t log = {0};
        nmo_engine_set_trace(f.engine, log_event, &log);
        ASSERT_TRUE(nmo_engine_has_block(f.engine, guids[i]));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        ASSERT_EQ(1u, log.effects);
        ASSERT_EQ(f.owner_id, log.effect_target);
        ASSERT_EQ(0u, log.unknown_blocks);
        ASSERT_EQ(1u, runs(&f, after));
        fixture_end(&f);
    }
}

TEST(engine, calculator_blocks_compute_their_outputs)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t per_second = fixture_block(&f, GUID_PER_SECOND, "Per Second");
    nmo_object_id_t interpolator = fixture_block(&f, GUID_INTERPOLATOR, "Interpolator");
    nmo_object_id_t set_component = fixture_block(&f, GUID_SET_COMPONENT, "Set Component");
    ASSERT_TRUE(per_second != 0 && interpolator != 0 && set_component != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, per_second, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, interpolator, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, set_component, 0), 0);
    input_float(&f, BLOCK_PIN(&f, per_second, 0), 10.0f);
    input_float(&f, BLOCK_PIN(&f, interpolator, 0), 2.0f);
    input_float(&f, BLOCK_PIN(&f, interpolator, 1), 4.0f);
    input_float(&f, BLOCK_PIN(&f, interpolator, 2), 0.25f);
    for (int i = 0; i < 3; i++) {
        input_float(&f, BLOCK_PIN(&f, set_component, (size_t)i), (float)(i + 1));
    }
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 500.0f));
    float value = 0.0f;
    read_value(&f, BLOCK_POUT(&f, per_second, 0), &value, sizeof(value));
    ASSERT_TRUE(value == 5.0f); /* 10 per second over half a second */
    read_value(&f, BLOCK_POUT(&f, interpolator, 0), &value, sizeof(value));
    ASSERT_TRUE(value == 2.5f);
    float vector[3] = {0};
    read_value(&f, BLOCK_POUT(&f, set_component, 0), vector, sizeof(vector));
    ASSERT_TRUE(vector[0] == 1.0f && vector[1] == 2.0f && vector[2] == 3.0f);
    fixture_end(&f);
}

TEST(engine, threshold_picks_the_output_and_clamps)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t above = fixture_block(&f, GUID_THRESHOLD, "Above");
    nmo_object_id_t inside = fixture_block(&f, GUID_THRESHOLD, "Inside");
    nmo_object_id_t was_above = fixture_block(&f, GUID_NOP, "Was Above");
    nmo_object_id_t was_inside = fixture_block(&f, GUID_NOP, "Was Inside");
    ASSERT_TRUE(above != 0 && inside != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, above, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, inside, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, above, 1), BLOCK_IN(&f, was_above, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, inside, 2), BLOCK_IN(&f, was_inside, 0), 0);
    const float xs[2] = {12.0f, 5.0f};
    const nmo_object_id_t blocks[2] = {above, inside};
    for (int i = 0; i < 2; i++) {
        input_float(&f, BLOCK_PIN(&f, blocks[i], 0), xs[i]);
        input_float(&f, BLOCK_PIN(&f, blocks[i], 1), 0.0f);
        input_float(&f, BLOCK_PIN(&f, blocks[i], 2), 10.0f);
    }
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, was_above));
    ASSERT_EQ(1u, runs(&f, was_inside));
    float value = 0.0f;
    read_value(&f, BLOCK_POUT(&f, above, 0), &value, sizeof(value));
    ASSERT_TRUE(value == 10.0f);
    read_value(&f, BLOCK_POUT(&f, inside, 0), &value, sizeof(value));
    ASSERT_TRUE(value == 5.0f);
    fixture_end(&f);
}

static int custom_nop_calls;

static int custom_nop(nmo_engine_block_t *block)
{
    custom_nop_calls++;
    nmo_engine_block_activate_input(block, 0, false);
    nmo_engine_block_activate_output(block, 0, true);
    return NMO_ENGINE_BR_OK;
}

TEST(engine, registered_block_replaces_the_builtin)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t a = fixture_block(&f, GUID_NOP, "A");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, a, 0), 0);
    fixture_commit(&f, NULL);

    custom_nop_calls = 0;
    nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Nop", .function = custom_nop};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1, custom_nop_calls);
    fixture_end(&f);
}

typedef struct function_script_log {
    unsigned loads, resets, edited, calls, unselected_calls;
    nmo_object_id_t owner;
    uint32_t version;
} function_script_log_t;

static int selected_script_function(nmo_engine_block_t *block)
{
    function_script_log_t *log = nmo_engine_block_user_data(block);
    log->calls++;
    log->owner = nmo_engine_block_owner(block);
    log->version = nmo_engine_block_version(block);
    nmo_engine_block_activate_input(block, 0, false);
    return NMO_ENGINE_BR_OK;
}

static int unselected_script_function(nmo_engine_block_t *block)
{
    function_script_log_t *log = nmo_engine_block_user_data(block);
    log->unselected_calls++;
    return NMO_ENGINE_BR_OK;
}

static int function_script_callback(nmo_engine_block_t *block, uint32_t message)
{
    function_script_log_t *log = nmo_engine_block_user_data(block);
    if (message == NMO_ENGINE_MSG_LOAD) {
        log->loads++;
        nmo_engine_block_set_function(block, selected_script_function);
    } else if (message == NMO_ENGINE_MSG_RESET) {
        log->resets++;
    } else if (message == NMO_ENGINE_MSG_EDITED) {
        log->edited++;
    }
    return NMO_ENGINE_BR_OK;
}

TEST(engine, function_script_binds_callbacks_and_the_selected_function)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_behavior_state_t *script = fixture_state(&f, f.script_id);
    script->flags |= CKBEHAVIOR_BUILDINGBLOCK | CKBEHAVIOR_USEFUNCTION;
    script->block_guid = GUID_NOP;
    script->block_version = 0x00010001u;
    fixture_commit_bare(&f, NULL);
    function_script_log_t log = {0};
    const nmo_engine_block_desc_t desc = {
        .guid = GUID_NOP, .name = "Function Script", .function = unselected_script_function,
        .callback = function_script_callback, .user_data = &log,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_edited(f.engine, f.script_id, NULL));
    ASSERT_EQ(1u, log.edited);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(1u, log.loads);
    ASSERT_EQ(1u, log.resets);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, log.calls);
    ASSERT_EQ(0u, log.unselected_calls);
    ASSERT_EQ(f.owner_id, log.owner);
    ASSERT_EQ(0x00010001u, log.version);
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, f.script_id));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, log.calls);
    fixture_end(&f);
}

TEST(engine, building_block_role_without_function_mode_executes_its_graph)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t graph = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_graph(f.tx, f.script_id, "Graph", &graph));
    nmo_object_id_t graph_in = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f.tx, graph, NMO_SCRIPT_EDIT_IO_INPUT, "In", &graph_in));
    nmo_object_id_t child = fixture_block_in(&f, graph, GUID_NOP, "Child");
    fixture_link(&f, f.script_in, graph_in, 0);
    fixture_link_in(&f, graph, graph_in, BLOCK_IN(&f, child, 0), 0);
    nmo_behavior_state_t *state = fixture_state(&f, graph);
    state->flags |= CKBEHAVIOR_BUILDINGBLOCK;
    state->flags &= ~(uint32_t)CKBEHAVIOR_USEFUNCTION;
    state->block_guid = GUID_NOP;
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, child));
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, graph));
    fixture_end(&f);
}

TEST(engine, graph_role_with_function_mode_calls_the_registered_function)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t block = fixture_block(&f, GUID_NOP, "Function");
    nmo_behavior_state_t *state = fixture_state(&f, block);
    state->flags &= ~(uint32_t)CKBEHAVIOR_BUILDINGBLOCK;
    ASSERT_TRUE((state->flags & CKBEHAVIOR_USEFUNCTION) != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 0);
    fixture_commit_bare(&f, NULL);
    custom_nop_calls = 0;
    const nmo_engine_block_desc_t desc = {
        .guid = GUID_NOP, .name = "Function", .function = custom_nop,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1, custom_nop_calls);
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, f.script_id));
    fixture_end(&f);
}

static bool count_deep_behavior(nmo_object_id_t id, const nmo_behavior_state_t *state,
                                uint32_t depth, bool is_block, void *user)
{
    (void)id; (void)state; (void)depth; (void)is_block;
    (*(unsigned *)user)++;
    return true;
}

TEST(engine, deep_graphs_keep_every_descendant_and_ancestor_relationship)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t parent = f.script_id, input = f.script_in;
    for (unsigned depth = 1; depth <= 520; depth++) {
        nmo_object_id_t graph = 0, graph_in = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_graph(f.tx, parent, "Nested", &graph));
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f.tx, graph, NMO_SCRIPT_EDIT_IO_INPUT, "In", &graph_in));
        fixture_link_in(&f, parent, input, graph_in, 0);
        parent = graph;
        input = graph_in;
    }
    nmo_object_id_t child = fixture_block_in(&f, parent, GUID_NOP, "Leaf");
    ASSERT_TRUE(child != 0);
    fixture_link_in(&f, parent, input, BLOCK_IN(&f, child, 0), 0);
    fixture_commit(&f, NULL);
    nmo_script_model_t *model = NULL;
    ASSERT_EQ(NMO_OK, nmo_script_model_build(f.document, NULL, &model));
    const nmo_script_node_t *leaf = nmo_script_model_find_node(model, child);
    ASSERT_NOT_NULL(leaf);
    ASSERT_EQ(521u, leaf->depth);
    ASSERT_TRUE(nmo_script_model_is_ancestor(model, f.script_id, child));
    unsigned visited = 0;
    ASSERT_EQ(NMO_OK, nmo_behavior_walk(f.document, f.script_id, count_deep_behavior, &visited));
    ASSERT_EQ(522u, visited);
    nmo_behavior_graph_t graph;
    ASSERT_TRUE(nmo_behavior_graph_build(f.document, f.script_id, 521, &graph));
    unsigned links = 0;
    for (size_t i = 0; i < graph.edge_count; i++) links += strcmp(graph.edges[i].kind, "behavior_link") == 0;
    ASSERT_EQ(521u, links);
    nmo_behavior_graph_free(&graph);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    nmo_script_model_destroy(model);
    ASSERT_EQ(1u, runs(&f, child));
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, f.script_id));
    fixture_end(&f);
}

static int callback_only(nmo_engine_block_t *block, uint32_t message)
{
    (void)block;
    (void)message;
    return NMO_ENGINE_BR_OK;
}

typedef struct lifecycle_log {
    unsigned messages[19], calls;
    void *argument;
    bool argument_matches;
} lifecycle_log_t;

static int observe_lifecycle(nmo_engine_block_t *block, uint32_t message)
{
    lifecycle_log_t *log = nmo_engine_block_user_data(block);
    if (message < 19) log->messages[message]++;
    log->argument_matches = nmo_engine_block_callback_arg(block) == log->argument;
    return message == NMO_ENGINE_MSG_SETTINGSEDITED ? 123 : NMO_ENGINE_BR_OK;
}

static int keep_running(nmo_engine_block_t *block)
{
    lifecycle_log_t *log = nmo_engine_block_user_data(block);
    log->calls++;
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

TEST(engine, callback_mask_argument_and_settings_notification_are_independent)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t child = fixture_block(&f, GUID_NOP, "Observer");
    fixture_commit_bare(&f, NULL);
    int argument = 9;
    lifecycle_log_t log = {.argument = &argument};
    const nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Observer",
        .callback = observe_lifecycle, .user_data = &log};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_configure_block_callback(f.engine, GUID_NOP, 0, NULL));
    int32_t suppressed = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, child, &suppressed));
    ASSERT_EQ(NMO_ENGINE_BR_OK, suppressed);
    ASSERT_EQ(0u, log.messages[NMO_ENGINE_MSG_SETTINGSEDITED]);
    ASSERT_EQ(NMO_OK, nmo_engine_configure_block_callback(f.engine, GUID_NOP,
        NMO_ENGINE_CB_LOAD | NMO_ENGINE_CB_RESET | NMO_ENGINE_CB_SETTINGSEDITED, &argument));
    int32_t result = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_edited(f.engine, child, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    ASSERT_EQ(0u, log.messages[NMO_ENGINE_MSG_EDITED]);
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, child, &result));
    ASSERT_EQ(123, result);
    ASSERT_EQ(1u, log.messages[NMO_ENGINE_MSG_SETTINGSEDITED]);
    ASSERT_TRUE(log.argument_matches);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(1u, log.messages[NMO_ENGINE_MSG_LOAD]);
    ASSERT_EQ(1u, log.messages[NMO_ENGINE_MSG_RESET]);
    ASSERT_EQ(0u, log.messages[NMO_ENGINE_MSG_RESUME]);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_configure_block_callback(f.engine, GUID_NOP, 0, NULL));
    fixture_end(&f);
}

TEST(engine, pause_resume_are_idempotent_and_preserve_pending_behavior_state)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t child = fixture_block(&f, GUID_NOP, "Running");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, child, 0), 0);
    nmo_object_id_t unowned = fixture_create(&f, NMO_CID_BEHAVIOR, "Unowned");
    nmo_behavior_state_t *unowned_state = fixture_state(&f, unowned);
    unowned_state->flags |= CKBEHAVIOR_BUILDINGBLOCK | CKBEHAVIOR_USEFUNCTION;
    unowned_state->block_guid = GUID_NOP;
    fixture_commit_bare(&f, NULL);
    lifecycle_log_t log = {0};
    const nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Running",
        .function = keep_running, .callback = observe_lifecycle, .user_data = &log};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_pause(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_TRUE(nmo_engine_is_playing(f.engine));
    ASSERT_EQ(1u, log.messages[NMO_ENGINE_MSG_RESUME]);
    ASSERT_EQ(1u, log.messages[NMO_ENGINE_MSG_RESET]); /* the unowned block is not warned */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, log.calls);
    ASSERT_EQ(NMO_OK, nmo_engine_pause(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_pause(f.engine));
    ASSERT_FALSE(nmo_engine_is_playing(f.engine));
    ASSERT_EQ(1u, log.messages[NMO_ENGINE_MSG_PAUSE]);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 500));
    ASSERT_EQ(1u, log.calls);
    ASSERT_EQ(1u, nmo_engine_frame(f.engine));
    ASSERT_FLOAT_EQ(16, nmo_engine_time(f.engine), 0);
    ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, child));
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    ASSERT_EQ(2u, log.messages[NMO_ENGINE_MSG_RESUME]);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 4));
    ASSERT_EQ(2u, log.calls);
    ASSERT_FLOAT_EQ(20, nmo_engine_time(f.engine), 0);
    fixture_end(&f);
}

TEST(engine, registered_null_function_preserves_activation_on_error)
{
    for (int strict = 0; strict < 2; strict++) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t block = fixture_block(&f, GUID_NOP, "Callback Only");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 0);
        nmo_engine_options_t options = nmo_engine_options_default();
        options.fail_on = strict ? NMO_ENGINE_FAIL_BLOCK_ERROR : 0;
        fixture_commit_bare(&f, &options);
        const nmo_engine_block_desc_t desc = {
            .guid = GUID_NOP, .name = "Callback Only", .callback = callback_only,
        };
        ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(strict ? NMO_ERR_VALIDATION_FAILED : NMO_OK,
                  nmo_engine_step(f.engine, 16.0f));
        ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, block));
        ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, f.script_id));
        ASSERT_EQ(1u, runs(&f, block));
        if (strict) {
            nmo_engine_event_t failure;
            ASSERT_TRUE(nmo_engine_failure(f.engine, &failure));
            ASSERT_EQ(block, failure.behavior_id);
            ASSERT_EQ(NMO_ENGINE_BR_GENERICERROR, failure.result);
        } else {
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
            ASSERT_EQ(2u, runs(&f, block));
        }
        fixture_end(&f);
    }
}

TEST(engine, iteration_limit_stops_an_infinite_loop)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t a = fixture_block(&f, GUID_NOP, "A");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, a, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, a, 0), BLOCK_IN(&f, a, 0), 0);
    nmo_engine_options_t options = nmo_engine_options_default();
    options.max_iterations = 20;
    fixture_commit(&f, &options);

    event_log_t log = {0};
    nmo_engine_set_trace(f.engine, log_event, &log);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, log.infinite_loops);
    ASSERT_EQ(21u, runs(&f, a));
    fixture_end(&f);
}

TEST(engine, saved_iteration_budget_and_explicit_override_keep_the_exact_boundary)
{
    const int32_t budgets[] = {2, 0, -1, 2};
    const uint64_t expected[] = {3, 1, 0, 6};
    for (unsigned i = 0; i < 4; i++) {
        engine_fixture_t f;
        fixture_begin(&f);
        fixture_install_behavior_budget(&f, budgets[i], true);
        nmo_object_id_t a = fixture_block(&f, GUID_NOP, "Loop");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, a, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, a, 0), BLOCK_IN(&f, a, 0), 0);
        nmo_engine_options_t options = nmo_engine_options_default();
        if (i == 3) options.max_iterations = 5;
        fixture_commit(&f, i == 0 ? NULL : &options);
        event_log_t log = {0};
        nmo_engine_set_trace(f.engine, log_event, &log);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_EQ(expected[i], runs(&f, a));
        ASSERT_EQ(1u, log.infinite_loops);
        fixture_end(&f);
    }
}

TEST(engine, destroyed_children_leave_the_schedule_and_destroyed_scripts_cannot_reactivate)
{
    for (unsigned graph_mode = 0; graph_mode < 2; graph_mode++) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t child = 0, leaf = 0, input = 0;
        if (graph_mode) {
            ASSERT_EQ(NMO_OK, nmo_script_edit_add_graph(f.tx, f.script_id, "Child Graph", &child));
            ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f.tx, child, NMO_SCRIPT_EDIT_IO_INPUT, "In", &input));
            leaf = fixture_block_in(&f, child, GUID_NOP, "Leaf");
            fixture_link_in(&f, child, input, BLOCK_IN(&f, leaf, 0), 0);
        } else {
            child = leaf = fixture_block(&f, GUID_NOP, "Child");
            input = BLOCK_IN(&f, child, 0);
        }
        fixture_link(&f, f.script_in, input, 0);
        fixture_commit(&f, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        nmo_engine_destroy_object(f.engine, child);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_EQ(0u, runs(&f, child));
        ASSERT_EQ(0u, runs(&f, leaf));
        nmo_engine_destroy_object(f.engine, f.script_id);
        ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_engine_activate_script(f.engine, f.script_id, true, true));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, f.script_id));
        fixture_end(&f);
    }
}

static int request_child_deletion(nmo_engine_block_t *block)
{
    nmo_object_id_t child = *(nmo_object_id_t *)nmo_engine_block_user_data(block);
    nmo_engine_destroy_object(nmo_engine_block_engine(block), child);
    nmo_engine_block_activate_input(block, 0, false);
    nmo_engine_block_activate_output(block, 0, true);
    return NMO_ENGINE_BR_OK;
}

TEST(engine, child_deletion_requested_in_a_frame_takes_effect_at_postprocess)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t killer = fixture_block(&f, GUID_NOP, "Delete");
    nmo_object_id_t child = fixture_block(&f, GUID_NOP, "Child");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, killer, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, killer, 0), BLOCK_IN(&f, child, 0), 0);
    fixture_commit(&f, NULL);
    const nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Delete",
        .function = request_child_deletion, .user_data = &child};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, runs(&f, child)); /* a deferred request does not change this frame's flow */
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, runs(&f, child));
    ASSERT_EQ(2u, runs(&f, killer));
    fixture_end(&f);
}

TEST(engine, scripts_start_only_when_asked)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t a = fixture_block(&f, GUID_NOP, "A");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, a, 0), 0);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(0u, runs(&f, a));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_engine_activate_script(f.engine, a, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, a));
    fixture_end(&f);
}

TEST(engine, strict_unknown_stops_flow_and_other_scripts_without_a_trace)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "First", &f.script_in);
    nmo_object_id_t other_in = 0;
    nmo_object_id_t other_script = fixture_add_script(&f, "Other", &other_in);
    fixture_begin_edit(&f);
    nmo_object_id_t unknown = fixture_block(&f, GUID_NOP, "Unknown");
    nmo_object_id_t after = fixture_block(&f, GUID_NOP, "After");
    nmo_object_id_t other = fixture_block_in(&f, other_script, GUID_NOP, "Other Block");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, unknown, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, unknown, 0), BLOCK_IN(&f, after, 0), 0);
    fixture_link_in(&f, other_script, other_in, BLOCK_IN(&f, other, 0), 0);
    nmo_engine_options_t options = nmo_engine_options_default();
    options.unknown_block = NMO_ENGINE_UNKNOWN_BLOCK_PASS;
    options.fail_on = NMO_ENGINE_FAIL_UNKNOWN_BLOCK;
    fixture_commit_bare(&f, &options);

    ASSERT_FALSE(nmo_engine_failure(f.engine, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, unknown));
    ASSERT_EQ(0u, runs(&f, after));
    ASSERT_EQ(0u, runs(&f, other));
    nmo_engine_event_t failure;
    ASSERT_TRUE(nmo_engine_failure(f.engine, &failure));
    ASSERT_EQ(NMO_ENGINE_EVENT_UNKNOWN_BLOCK, failure.kind);
    ASSERT_EQ(unknown, failure.behavior_id);
    ASSERT_EQ(0u, failure.frame);
    ASSERT_EQ(1u, nmo_engine_frame(f.engine));
    ASSERT_TRUE(nmo_engine_time(f.engine) == 16.0);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, nmo_engine_frame(f.engine));
    ASSERT_EQ(1u, runs(&f, unknown));
    ASSERT_TRUE(nmo_engine_failure(f.engine, &failure));
    ASSERT_EQ(unknown, failure.behavior_id);
    fixture_end(&f);
}

static int block_return_value(nmo_engine_block_t *block)
{
    nmo_engine_block_activate_input(block, 0, false);
    nmo_engine_block_activate_output(block, 0, true);
    return *(const int *)nmo_engine_block_user_data(block);
}

static void count_simulation(void *user_data, nmo_engine_t *engine, float seconds)
{
    (void)engine;
    (void)seconds;
    (*(int *)user_data)++;
}

TEST(engine, strict_block_results_keep_success_and_fail_on_errors)
{
    int results[] = {NMO_ENGINE_BR_OK, NMO_ENGINE_BR_ACTIVATENEXTFRAME,
                     NMO_ENGINE_BR_GENERICERROR, NMO_ENGINE_BR_GENERICERROR | 1,
                     NMO_ENGINE_BR_BREAK, NMO_ENGINE_BR_INFINITELOOP,
                     NMO_ENGINE_BR_INFINITELOOP, NMO_ENGINE_BR_GENERICERROR};
    for (size_t i = 0; i < sizeof(results) / sizeof(results[0]); i++) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t block = fixture_block(&f, GUID_NOP, "Result");
        nmo_object_id_t after = fixture_block(&f, GUID_NOP, "After");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, block, 0), BLOCK_IN(&f, after, 0), 0);
        nmo_engine_options_t options = nmo_engine_options_default();
        options.fail_on = i < 6 ? NMO_ENGINE_FAIL_ALL : i == 6 ? NMO_ENGINE_FAIL_BLOCK_ERROR
                                                               : NMO_ENGINE_FAIL_INFINITE_LOOP;
        fixture_commit_bare(&f, &options);
        int simulations = 0;
        ASSERT_EQ(NMO_OK, nmo_bb_physics_register(f.engine));
        nmo_engine_physics_provider_t provider = {.user_data = &simulations,
                                                 .simulate = count_simulation};
        nmo_engine_set_physics_provider(f.engine, &provider);
        nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Result",
                                       .function = block_return_value, .user_data = &results[i]};
        ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        bool fails = i < 6 && results[i] != NMO_ENGINE_BR_OK &&
                     results[i] != NMO_ENGINE_BR_ACTIVATENEXTFRAME;
        ASSERT_EQ(fails ? NMO_ERR_VALIDATION_FAILED : NMO_OK,
                  nmo_engine_step(f.engine, 16.0f));
        ASSERT_EQ(fails ? 0u : 1u, runs(&f, after));
        ASSERT_EQ(fails ? 0 : 1, simulations);
        nmo_engine_event_t failure;
        ASSERT_EQ(fails, nmo_engine_failure(f.engine, &failure));
        if (fails) {
            ASSERT_EQ(NMO_ENGINE_EVENT_EXECUTE, failure.kind);
            ASSERT_EQ(block, failure.behavior_id);
            ASSERT_EQ(results[i], failure.result);
        }
        fixture_end(&f);
    }
}

TEST(engine, call_script_can_execute_a_function_behavior)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t call = fixture_block(&f, GUID_CALL_SCRIPT, "Call");
    nmo_object_id_t callee = fixture_block(&f, GUID_NOP, "Unlinked callee");
    ASSERT_TRUE(call && callee);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, call, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, call, 1), (int32_t)callee);
    fixture_input_int(&f, BLOCK_PIN(&f, call, 2), 0);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, callee));
    fixture_end(&f);
}

TEST(engine, strict_call_script_stops_on_nested_errors_and_its_own_iteration_limit)
{
    for (int loop = 0; loop < 2; loop++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        f.script_id = fixture_add_script(&f, "Main", &f.script_in);
        nmo_object_id_t nested_in = 0;
        nmo_object_id_t nested = fixture_add_script(&f, "Nested", &nested_in);
        fixture_begin_edit(&f);
        nmo_object_id_t call = fixture_block(&f, GUID_CALL_SCRIPT, "Call");
        nmo_object_id_t after = fixture_block(&f, GUID_NOP, "After");
        nmo_object_id_t inner = fixture_block_in(&f, nested, loop ? GUID_DELAYER : GUID_NOP, "Inner");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, call, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, call, 0), BLOCK_IN(&f, after, 0), 0);
        fixture_link_in(&f, nested, nested_in, BLOCK_IN(&f, inner, 0), 0);
        fixture_input_int(&f, BLOCK_PIN(&f, call, 0), 1);
        fixture_input_int(&f, BLOCK_PIN(&f, call, 1), (int32_t)nested);
        fixture_input_int(&f, BLOCK_PIN(&f, call, 2), 1);
        if (loop) {
            input_float(&f, BLOCK_PIN(&f, inner, 0), 1000.0f);
        }
        nmo_engine_options_t options = nmo_engine_options_default();
        options.fail_on = NMO_ENGINE_FAIL_ALL;
        options.max_iterations = 3;
        fixture_commit(&f, &options);
        int result = NMO_ENGINE_BR_PARAMETERERROR;
        if (!loop) {
            nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Error",
                                           .function = block_return_value, .user_data = &result};
            ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
        }
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
        ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
        ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_engine_step(f.engine, 16.0f));
        ASSERT_EQ(0u, runs(&f, after));
        ASSERT_EQ(loop ? 4u : 1u, runs(&f, inner));
        nmo_engine_event_t failure;
        ASSERT_TRUE(nmo_engine_failure(f.engine, &failure));
        ASSERT_EQ(loop ? NMO_ENGINE_EVENT_INFINITE_LOOP : NMO_ENGINE_EVENT_EXECUTE, failure.kind);
        ASSERT_EQ(loop ? nested : inner, failure.behavior_id);
        fixture_end(&f);
    }
}

TEST(engine, strict_iteration_limit_returns_failure)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t block = fixture_block(&f, GUID_NOP, "Loop");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, block, 0), BLOCK_IN(&f, block, 0), 0);
    nmo_engine_options_t options = nmo_engine_options_default();
    options.max_iterations = 3;
    options.fail_on = NMO_ENGINE_FAIL_INFINITE_LOOP;
    fixture_commit(&f, &options);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_engine_step(f.engine, 16.0f));
    nmo_engine_event_t failure;
    ASSERT_TRUE(nmo_engine_failure(f.engine, &failure));
    ASSERT_EQ(NMO_ENGINE_EVENT_INFINITE_LOOP, failure.kind);
    ASSERT_EQ(f.script_id, failure.behavior_id);
    ASSERT_EQ(4, failure.result);
    fixture_end(&f);
}

TEST(engine, strict_parameter_operation_failure_keeps_the_original_event)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t identity = fixture_block(&f, GUID_IDENTITY, "Identity");
    nmo_object_id_t after = fixture_block(&f, GUID_NOP, "After");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, identity, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, identity, 0), BLOCK_IN(&f, after, 0), 0);
    nmo_object_id_t a = 0, b = 0, op = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id,
                          NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_FLOAT, "A", &a));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id,
                          NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_FLOAT, "B", &b));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, NMO_OP_GUID_ADD, a, b,
                                                    0, &op));
    nmo_parameteroperation_state_t *state = fixture_state(&f, op);
    ASSERT_NOT_NULL(state);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, nmo_parameteroperation_out_id(state),
                                                        BLOCK_PIN(&f, identity, 0)));
    state->operation_guid = NMO_GUID(0xdeadbeef, 0x12345678);
    nmo_engine_options_t options = nmo_engine_options_default();
    options.fail_on = NMO_ENGINE_FAIL_ALL;
    fixture_commit(&f, &options);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(0u, runs(&f, after));
    nmo_engine_event_t failure;
    ASSERT_TRUE(nmo_engine_failure(f.engine, &failure));
    ASSERT_EQ(NMO_ENGINE_EVENT_OPERATION, failure.kind);
    ASSERT_EQ(op, failure.object_id);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, failure.result);
    fixture_end(&f);
}

TEST(engine, failure_policies_are_opt_in_and_preserve_old_option_sizes)
{
    struct old_options {
        size_t struct_size;
        int32_t max_iterations;
        nmo_engine_unknown_block_t unknown_block;
        uint32_t random_seed;
    };
    _Static_assert(offsetof(nmo_engine_options_t, fail_on) >= sizeof(struct old_options),
                   "Old options padding must not enable failure policies");
    for (int old = 0; old < 2; old++) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t unknown = fixture_block(&f, GUID_NOP, "Unknown");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, unknown, 0), 0);
        nmo_engine_options_t options = nmo_engine_options_default();
        ASSERT_EQ(0u, options.fail_on);
        options.fail_on = old ? NMO_ENGINE_FAIL_ALL : NMO_ENGINE_FAIL_BLOCK_ERROR;
        if (old) {
            options.struct_size = sizeof(struct old_options);
        }
        fixture_commit_bare(&f, &options);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        ASSERT_FALSE(nmo_engine_failure(f.engine, NULL));
        fixture_end(&f);
    }
}

typedef struct callback_reentry_probe {
    nmo_engine_t *engine;
    bool called;
#ifdef NMO_HAS_CHECKPOINTS
    nmo_status_t checkpoint_status;
#endif
} callback_reentry_probe_t;

static bool probe_file_exists(void *user_data, const char *name)
{
    (void)name;
    callback_reentry_probe_t *probe = (callback_reentry_probe_t *)user_data;
    probe->called = true;
#ifdef NMO_HAS_CHECKPOINTS
    probe->checkpoint_status = nmo_engine_checkpoint_status(
        probe->engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED);
#endif
    /* Destroying during a host callback must defer instead of freeing engine live. */
    nmo_engine_destroy(probe->engine);
    return true;
}

static bool probe_monotonic_clock(void *user_data, uint64_t *out_ns)
{
    callback_reentry_probe_t *probe = (callback_reentry_probe_t *)user_data;
    probe->called = true;
#ifdef NMO_HAS_CHECKPOINTS
    probe->checkpoint_status = nmo_engine_checkpoint_status(
        probe->engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED);
#endif
    *out_ns = 1000000ull;
    nmo_engine_destroy(probe->engine);
    return true;
}

static int call_monotonic_clock_block(nmo_engine_block_t *block)
{
    uint64_t now = 0;
    nmo_engine_block_monotonic_ns(block, &now);
    return NMO_ENGINE_BR_OK;
}

static bool probe_pick(void *user_data, int32_t x, int32_t y, nmo_engine_pick_t *out)
{
    (void)x;
    (void)y;
    callback_reentry_probe_t *probe = (callback_reentry_probe_t *)user_data;
    probe->called = true;
#ifdef NMO_HAS_CHECKPOINTS
    probe->checkpoint_status = nmo_engine_checkpoint_status(
        probe->engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED);
#endif
    if (out != NULL) {
        memset(out, 0, sizeof(*out));
        out->object = 1u;
    }
    nmo_engine_destroy(probe->engine);
    return true;
}

TEST(engine, host_callbacks_defer_destroy_and_guard_checkpoint_boundary)
{
    {
        engine_fixture_t f;
        fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
        f.region_capacity = 64u * 1024u * 1024u;
#endif
        fixture_commit(&f, NULL);
#ifdef NMO_HAS_CHECKPOINTS
        fixture_attach_stub_checkpoint_provider(&f);
#endif

        callback_reentry_probe_t probe = {
            .engine = f.engine,
            .called = false,
#ifdef NMO_HAS_CHECKPOINTS
            .checkpoint_status = NMO_OK,
#endif
        };
        nmo_engine_file_system_t files = {
            .user_data = &probe,
            .exists = probe_file_exists,
        };
        nmo_engine_set_file_system(f.engine, &files);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

        /* Outside nmo_engine_step(), callback_depth alone defers destroy cleanly. */
        ASSERT_TRUE(nmo_engine_file_exists(f.engine, "probe.txt"));
        ASSERT_TRUE(probe.called);
#ifdef NMO_HAS_CHECKPOINTS
        ASSERT_EQ(NMO_ERR_INVALID_STATE, probe.checkpoint_status);
#endif
        ASSERT_TRUE(nmo_engine_exit_requested(f.engine));
        ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_step(f.engine, 16.0f));
        fixture_end(&f);
    }

    {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t blk = fixture_block(&f, GUID_NOP, "Monotonic");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, blk, 0), 0);
#ifdef NMO_HAS_CHECKPOINTS
        f.region_capacity = 64u * 1024u * 1024u;
#endif
        fixture_commit(&f, NULL);
#ifdef NMO_HAS_CHECKPOINTS
        fixture_attach_stub_checkpoint_provider(&f);
#endif

        callback_reentry_probe_t probe = {
            .engine = f.engine,
            .called = false,
#ifdef NMO_HAS_CHECKPOINTS
            .checkpoint_status = NMO_OK,
#endif
        };
        const nmo_engine_block_desc_t desc = {
            .guid = GUID_NOP,
            .name = "Monotonic",
            .function = call_monotonic_clock_block,
        };
        ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
        ASSERT_EQ(NMO_OK, nmo_engine_set_monotonic_clock(f.engine, probe_monotonic_clock, &probe));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

        ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_step(f.engine, 16.0f));
        ASSERT_TRUE(probe.called);
#ifdef NMO_HAS_CHECKPOINTS
        ASSERT_EQ(NMO_ERR_INVALID_STATE, probe.checkpoint_status);
#endif
        ASSERT_TRUE(nmo_engine_exit_requested(f.engine));
        fixture_end(&f);
    }

    {
        engine_fixture_t f;
        fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
        f.region_capacity = 64u * 1024u * 1024u;
#endif
        fixture_commit(&f, NULL);
#ifdef NMO_HAS_CHECKPOINTS
        fixture_attach_stub_checkpoint_provider(&f);
#endif

        callback_reentry_probe_t probe = {
            .engine = f.engine,
            .called = false,
#ifdef NMO_HAS_CHECKPOINTS
            .checkpoint_status = NMO_OK,
#endif
        };
        nmo_engine_set_picker(f.engine, probe_pick, &probe);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

        nmo_engine_pick_t pick;
        ASSERT_TRUE(nmo_engine_pick(f.engine, 10, 20, &pick));
        ASSERT_TRUE(probe.called);
#ifdef NMO_HAS_CHECKPOINTS
        ASSERT_EQ(NMO_ERR_INVALID_STATE, probe.checkpoint_status);
#endif
        ASSERT_TRUE(nmo_engine_exit_requested(f.engine));
        ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_step(f.engine, 16.0f));
        fixture_end(&f);
    }
}

#ifdef NMO_HAS_CHECKPOINTS
TEST(engine, checkpoint_tristate_binding_supports_absent_rejects_unsupported_and_includes_capable)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 4u * 1024u * 1024u;
    nmo_object_id_t counter = fixture_block(&f, GUID_COUNTER, "Counter");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, counter, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, counter, 1), BLOCK_IN(&f, counter, 1), 1);
    int32_t limit = 10;
    fixture_input_value(&f, BLOCK_PIN(&f, counter, 0), &limit, sizeof(limit));
    fixture_commit(&f, NULL);

    /* Unstarted engine with absent external physics returns INVALID_STATE rather than NOT_SUPPORTED. */
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_checkpoint_status(f.engine, 0u));

    /* 1. Absent external provider: pure behavior engine captures & restores cleanly. */
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_status(f.engine, 0u));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    int32_t value = 0;
    read_value(&f, BLOCK_POUT(&f, counter, 0), &value, sizeof(value));
    ASSERT_EQ(1, value);

    nmo_engine_checkpoint_t *root = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &root));
    ASSERT_NOT_NULL(root);

    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    read_value(&f, BLOCK_POUT(&f, counter, 0), &value, sizeof(value));
    ASSERT_EQ(2, value);

    nmo_engine_checkpoint_t *child = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_relative(f.engine, root, &child));
    ASSERT_NOT_NULL(child);

    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    read_value(&f, BLOCK_POUT(&f, counter, 0), &value, sizeof(value));
    ASSERT_EQ(3, value);

    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, root));
    ASSERT_EQ(1u, nmo_engine_frame(f.engine));
    read_value(&f, BLOCK_POUT(&f, counter, 0), &value, sizeof(value));
    ASSERT_EQ(1, value);
    ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, root));

    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    read_value(&f, BLOCK_POUT(&f, counter, 0), &value, sizeof(value));
    ASSERT_EQ(2, value);
    ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, child));

    /* 2. Active physics provider without checkpoint ops: rejected even with HOST_MANAGED. */
    int unsupported_tag = 42;
    const nmo_engine_physics_provider_t plain_physics = {.user_data = &unsupported_tag};
    ASSERT_EQ(NMO_OK, nmo_engine_replace_physics_provider(f.engine, &plain_physics, NULL));
    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED, nmo_engine_checkpoint_status(f.engine, 0u));
    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED,
              nmo_engine_checkpoint_status(f.engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED));
    nmo_engine_checkpoint_t *rejected = NULL;
    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED,
              nmo_engine_checkpoint_capture(f.engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &rejected));
    ASSERT_NULL(rejected);
    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED, nmo_engine_checkpoint_restore(f.engine, root));
    ASSERT_EQ(2u, nmo_engine_frame(f.engine));

    /* 3. Capable checkpoint provider: included and restored cleanly. */
    fixture_attach_stub_checkpoint_provider(&f);
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_status(f.engine, 0u));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_checkpoint_restore(f.engine, root));

    nmo_engine_checkpoint_t *with_provider = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &with_provider));
    ASSERT_NOT_NULL(with_provider);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    read_value(&f, BLOCK_POUT(&f, counter, 0), &value, sizeof(value));
    ASSERT_EQ(3, value);

    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, with_provider));
    ASSERT_EQ(2u, nmo_engine_frame(f.engine));
    read_value(&f, BLOCK_POUT(&f, counter, 0), &value, sizeof(value));
    ASSERT_EQ(2, value);

    nmo_engine_checkpoint_destroy(with_provider);
    nmo_engine_checkpoint_destroy(child);
    nmo_engine_checkpoint_destroy(root);
    fixture_end(&f);
}

typedef struct dual_mock_resource {
    size_t refs;
    uint32_t tag;
} dual_mock_resource_t;

typedef struct dual_mock_image {
    const void *owner;
    uint8_t bytes[16];
    uint32_t watermark;
    uint64_t step;
    dual_mock_resource_t *resource;
} dual_mock_image_t;

typedef struct dual_mock_provider {
    uint8_t bytes[16];
    uint32_t watermark;
    uint64_t step;
    dual_mock_resource_t *current_resource;
    bool fail_prepare;
    unsigned prepare_calls;
    unsigned abort_calls;
    unsigned commit_calls;
} dual_mock_provider_t;

typedef struct dual_mock_token {
    const dual_mock_image_t *image;
} dual_mock_token_t;

static bool dual_mock_ready(const void *provider)
{
    return provider != NULL;
}

static void *dual_mock_capture(void *provider, const void *root)
{
    (void)root;
    const dual_mock_provider_t *p = (const dual_mock_provider_t *)provider;
    dual_mock_image_t *img = calloc(1, sizeof(*img));
    if (img == NULL) {
        return NULL;
    }
    img->owner = p;
    memcpy(img->bytes, p->bytes, sizeof(img->bytes));
    img->watermark = p->watermark;
    img->step = p->step;
    img->resource = p->current_resource;
    if (img->resource != NULL) {
        img->resource->refs++;
    }
    return img;
}

static bool dual_mock_belongs(const void *provider, const void *root)
{
    const dual_mock_image_t *img = (const dual_mock_image_t *)root;
    return img != NULL && img->owner == provider;
}

static bool dual_mock_matches(const void *provider, const void *image)
{
    const dual_mock_provider_t *p = (const dual_mock_provider_t *)provider;
    const dual_mock_image_t *img = (const dual_mock_image_t *)image;
    return img != NULL && img->owner == p &&
           memcmp(p->bytes, img->bytes, sizeof(p->bytes)) == 0 &&
           p->watermark == img->watermark && p->step == img->step &&
           p->current_resource == img->resource;
}

static size_t dual_mock_bytes(const void *image, nmo_engine_checkpoint_stats_t *stats)
{
    (void)stats;
    return image != NULL ? sizeof(dual_mock_image_t) : 0u;
}

static size_t dual_mock_workspace_bytes(const void *provider)
{
    return provider != NULL ? sizeof(dual_mock_provider_t) : 0u;
}

static bool dual_mock_prepare(void *provider, const void *image, void **out_token)
{
    dual_mock_provider_t *p = (dual_mock_provider_t *)provider;
    const dual_mock_image_t *img = (const dual_mock_image_t *)image;
    p->prepare_calls++;
    if (p->fail_prepare || img == NULL || img->owner != p) {
        return false;
    }
    dual_mock_token_t *token = calloc(1, sizeof(*token));
    if (token == NULL) {
        return false;
    }
    if (img->resource != NULL) {
        img->resource->refs++;
    }
    token->image = img;
    *out_token = token;
    return true;
}

static void dual_mock_abort(void *provider, void *token)
{
    dual_mock_provider_t *p = (dual_mock_provider_t *)provider;
    dual_mock_token_t *t = (dual_mock_token_t *)token;
    p->abort_calls++;
    if (t != NULL) {
        if (t->image != NULL && t->image->resource != NULL) {
            t->image->resource->refs--;
        }
        free(t);
    }
}

static void dual_mock_commit(void *provider, void *token)
{
    dual_mock_provider_t *p = (dual_mock_provider_t *)provider;
    dual_mock_token_t *t = (dual_mock_token_t *)token;
    const dual_mock_image_t *img = t->image;
    p->commit_calls++;
    if (p->current_resource != NULL) {
        p->current_resource->refs--;
    }
    memcpy(p->bytes, img->bytes, sizeof(p->bytes));
    p->watermark = img->watermark;
    p->step = img->step;
    p->current_resource = img->resource;
    free(t);
}

static void dual_mock_destroy(void *image)
{
    dual_mock_image_t *img = (dual_mock_image_t *)image;
    if (img != NULL) {
        if (img->resource != NULL) {
            img->resource->refs--;
        }
        free(img);
    }
}

static const nmo_engine_checkpoint_provider_t dual_mock_ops = {
    .ready = dual_mock_ready,
    .capture = dual_mock_capture,
    .belongs = dual_mock_belongs,
    .matches = dual_mock_matches,
    .bytes = dual_mock_bytes,
    .workspace_bytes = dual_mock_workspace_bytes,
    .prepare = dual_mock_prepare,
    .abort = dual_mock_abort,
    .commit = dual_mock_commit,
    .destroy = dual_mock_destroy,
};

typedef struct dual_mock_mgr_state {
    dual_mock_provider_t *provider;
    uint8_t delta;
} dual_mock_mgr_state_t;

static nmo_engine_checkpoint_binding_t dual_mock_binding(const void *state)
{
    const dual_mock_mgr_state_t *s = (const dual_mock_mgr_state_t *)state;
    return (nmo_engine_checkpoint_binding_t){
        .kind = NMO_CHECKPOINT_BINDING_CAPABLE,
        .ops = &dual_mock_ops,
        .provider = s->provider,
        .quiescent = true,
        .ready = true,
    };
}

static void dual_mock_post_process(nmo_engine_t *engine, void *state)
{
    (void)engine;
    dual_mock_mgr_state_t *s = (dual_mock_mgr_state_t *)state;
    dual_mock_provider_t *p = s->provider;
    if (p != NULL) {
        p->step++;
        p->watermark += s->delta;
        for (size_t i = 0; i < sizeof(p->bytes); ++i) {
            p->bytes[i] = (uint8_t)(p->bytes[i] + s->delta + i);
        }
    }
}

static const eng_manager_desc_t dual_mock_mgr_a = {
    .name = "Dual Mock A",
    .state_size = sizeof(dual_mock_mgr_state_t),
    .post_process = dual_mock_post_process,
    .checkpoint_binding = dual_mock_binding,
};

static const eng_manager_desc_t dual_mock_mgr_b = {
    .name = "Dual Mock B",
    .state_size = sizeof(dual_mock_mgr_state_t),
    .post_process = dual_mock_post_process,
    .checkpoint_binding = dual_mock_binding,
};

TEST(engine, dual_provider_checkpoint_aborts_prepared_sibling_when_second_provider_fails)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 4u * 1024u * 1024u;
    nmo_object_id_t counter = fixture_block(&f, GUID_COUNTER, "Counter");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, counter, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, counter, 1), BLOCK_IN(&f, counter, 1), 1);
    int32_t limit = 20;
    fixture_input_value(&f, BLOCK_PIN(&f, counter, 0), &limit, sizeof(limit));
    fixture_commit(&f, NULL);

    dual_mock_resource_t res_a_root = {.refs = 1, .tag = 101};
    dual_mock_resource_t res_b_root = {.refs = 1, .tag = 202};
    dual_mock_resource_t res_a_branch = {.refs = 0, .tag = 303};
    dual_mock_resource_t res_b_branch = {.refs = 0, .tag = 404};

    dual_mock_provider_t prov_a = {
        .bytes = {1, 2, 3, 4},
        .watermark = 10u,
        .step = 0u,
        .current_resource = &res_a_root,
    };
    dual_mock_provider_t prov_b = {
        .bytes = {9, 8, 7, 6},
        .watermark = 20u,
        .step = 0u,
        .current_resource = &res_b_root,
    };

    void *raw_a = NULL;
    void *raw_b = NULL;
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &dual_mock_mgr_a, &raw_a));
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &dual_mock_mgr_b, &raw_b));
    dual_mock_mgr_state_t *mgr_a = (dual_mock_mgr_state_t *)raw_a;
    dual_mock_mgr_state_t *mgr_b = (dual_mock_mgr_state_t *)raw_b;
    mgr_a->provider = &prov_a;
    mgr_a->delta = 3u;
    mgr_b->provider = &prov_b;
    mgr_b->delta = 5u;

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));

    nmo_engine_checkpoint_t *root = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &root));
    ASSERT_NOT_NULL(root);
    ASSERT_EQ(2u, res_a_root.refs);
    ASSERT_EQ(2u, res_b_root.refs);

    /* Diverge onto branch resources and step two frames forward. */
    prov_a.current_resource->refs--;
    prov_a.current_resource = &res_a_branch;
    prov_a.current_resource->refs++;
    prov_b.current_resource->refs--;
    prov_b.current_resource = &res_b_branch;
    prov_b.current_resource->refs++;

    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(3u, nmo_engine_frame(f.engine));

    uint8_t pre_a[16], pre_b[16];
    memcpy(pre_a, prov_a.bytes, sizeof(pre_a));
    memcpy(pre_b, prov_b.bytes, sizeof(pre_b));
    const uint32_t pre_wm_a = prov_a.watermark;
    const uint32_t pre_wm_b = prov_b.watermark;
    const uint64_t pre_step_a = prov_a.step;
    const uint64_t pre_step_b = prov_b.step;

    /* Fail in second provider's prepare() after first provider's prepare() succeeds. */
    prov_b.fail_prepare = true;
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_checkpoint_restore(f.engine, root));
    ASSERT_EQ(1u, prov_a.prepare_calls);
    ASSERT_EQ(1u, prov_a.abort_calls);
    ASSERT_EQ(0u, prov_a.commit_calls);
    ASSERT_EQ(1u, prov_b.prepare_calls);
    ASSERT_EQ(0u, prov_b.abort_calls);
    ASSERT_EQ(0u, prov_b.commit_calls);

    /* Engine + A + B bytes, watermarks, ownership, refcounts, and counter are unchanged. */
    ASSERT_EQ(3u, nmo_engine_frame(f.engine));
    int32_t counter_val = 0;
    read_value(&f, BLOCK_POUT(&f, counter, 0), &counter_val, sizeof(counter_val));
    ASSERT_EQ(3, counter_val);
    ASSERT_MEM_EQ(pre_a, prov_a.bytes, sizeof(pre_a));
    ASSERT_MEM_EQ(pre_b, prov_b.bytes, sizeof(pre_b));
    ASSERT_EQ(pre_wm_a, prov_a.watermark);
    ASSERT_EQ(pre_wm_b, prov_b.watermark);
    ASSERT_EQ(pre_step_a, prov_a.step);
    ASSERT_EQ(pre_step_b, prov_b.step);
    ASSERT_TRUE(prov_a.current_resource == &res_a_branch);
    ASSERT_TRUE(prov_b.current_resource == &res_b_branch);
    ASSERT_EQ(1u, res_a_root.refs);
    ASSERT_EQ(1u, res_b_root.refs);
    ASSERT_EQ(1u, res_a_branch.refs);
    ASSERT_EQ(1u, res_b_branch.refs);

    /* Next-frame trajectory continues uninterrupted from frame 3 to frame 4. */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(4u, nmo_engine_frame(f.engine));
    read_value(&f, BLOCK_POUT(&f, counter, 0), &counter_val, sizeof(counter_val));
    ASSERT_EQ(4, counter_val);
    ASSERT_EQ(pre_wm_a + mgr_a->delta, prov_a.watermark);
    ASSERT_EQ(pre_wm_b + mgr_b->delta, prov_b.watermark);
    ASSERT_EQ(pre_step_a + 1u, prov_a.step);
    ASSERT_EQ(pre_step_b + 1u, prov_b.step);

    /* Clearing fault injection allows atomic dual-provider restore to succeed. */
    prov_b.fail_prepare = false;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, root));
    ASSERT_EQ(1u, prov_a.commit_calls);
    ASSERT_EQ(1u, prov_b.commit_calls);
    ASSERT_EQ(1u, nmo_engine_frame(f.engine));
    read_value(&f, BLOCK_POUT(&f, counter, 0), &counter_val, sizeof(counter_val));
    ASSERT_EQ(1, counter_val);
    ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, root));
    ASSERT_TRUE(prov_a.current_resource == &res_a_root);
    ASSERT_TRUE(prov_b.current_resource == &res_b_root);
    ASSERT_EQ(2u, res_a_root.refs);
    ASSERT_EQ(2u, res_b_root.refs);
    ASSERT_EQ(0u, res_a_branch.refs);
    ASSERT_EQ(0u, res_b_branch.refs);

    nmo_engine_checkpoint_destroy(root);
    ASSERT_EQ(1u, res_a_root.refs);
    ASSERT_EQ(1u, res_b_root.refs);
    fixture_end(&f);
}
#endif

TEST(engine, world_and_host_allocators_honor_tracking_context_without_leaks)
{
    nmo_allocator_stats_t stats = {0};
    nmo_allocator_tracking_t tracking = {0};
    nmo_allocator_t alloc = nmo_allocator_tracking_init(&tracking, nmo_allocator_default(), &stats);
    nmo_context_desc_t ctx_desc = {.allocator = &alloc};
    nmo_context_t *ctx = nmo_context_create(&ctx_desc);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(doc);

    /* Non-region engine routes both world and host allocations through context allocator. */
    const size_t base_bytes = stats.current_bytes;
    const size_t base_allocs = stats.total_allocations;
    nmo_engine_t *engine = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(doc, NULL, &engine));
    ASSERT_NOT_NULL(engine);
    ASSERT_EQ(NMO_OK, nmo_bb_virtools_register(engine));
    ASSERT_EQ(NMO_OK, nmo_engine_start(engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(engine, 16.0f));
    ASSERT_TRUE(stats.total_allocations > base_allocs);
    ASSERT_TRUE(stats.current_bytes > base_bytes);
    nmo_engine_destroy(engine);
    ASSERT_EQ(base_bytes, stats.current_bytes);

#ifdef NMO_HAS_CHECKPOINTS
    /* Region engine routes host allocations cleanly and leaves zero tracked host bytes on destroy. */
    const size_t region_base_bytes = stats.current_bytes;
    const size_t region_base_allocs = stats.total_allocations;
    nmo_engine_t *region_engine = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create_with_region(doc, NULL, 4u * 1024u * 1024u, &region_engine));
    ASSERT_NOT_NULL(region_engine);
    ASSERT_EQ(NMO_OK, nmo_bb_virtools_register(region_engine));
    ASSERT_EQ(NMO_OK, nmo_engine_start(region_engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(region_engine, 16.0f));
    ASSERT_TRUE(stats.total_allocations > region_base_allocs);
    nmo_engine_destroy(region_engine);
    ASSERT_EQ(region_base_bytes, stats.current_bytes);
#endif

    nmo_document_release(doc);
    nmo_context_release(ctx);
    ASSERT_EQ(0u, stats.current_bytes);
}

typedef struct mock_font_service_state {
    float scale;
} mock_font_service_state_t;

static bool mock_font_coordinates(nmo_engine_t *engine, void *state, int32_t font, float out[256][6])
{
    (void)engine;
    const mock_font_service_state_t *s = state;
    if (font != 1) return false;
    memset(out, 0, sizeof(float[256][6]));
    out[0][0] = s->scale;
    out[0][5] = s->scale * 2.0f;
    return true;
}

TEST(engine, font_service_resolves_and_supports_active_provider_replacement)
{
    static const eng_font_manager_interface_t iface = {
        .base = {ENG_FONT_MANAGER_GUID},
        .coordinates = mock_font_coordinates,
    };
    static const eng_manager_desc_t provider_a = {
        .name = "Font Provider A",
        .guid = ENG_FONT_MANAGER_GUID,
        .state_size = sizeof(mock_font_service_state_t),
        .service = &iface.base,
    };
    static const eng_manager_desc_t provider_b = {
        .name = "Font Provider B",
        .guid = ENG_FONT_MANAGER_GUID,
        .state_size = sizeof(mock_font_service_state_t),
        .service = &iface.base,
    };

    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit_bare(&f, NULL);

    void *raw_a = NULL, *raw_b = NULL;
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &provider_a, &raw_a));
    ((mock_font_service_state_t *)raw_a)->scale = 1.5f;
    ASSERT_EQ(NMO_ERR_ALREADY_EXISTS, eng_add_manager(f.engine, &provider_b, &raw_b));
    ((mock_font_service_state_t *)raw_b)->scale = 4.25f;

    float glyphs[256][6];
    ASSERT_FALSE(eng_font_coordinates(f.engine, 99, glyphs));
    ASSERT_TRUE(eng_font_coordinates(f.engine, 1, glyphs));
    ASSERT_FLOAT_EQ(1.5f, glyphs[0][0], 1e-6f);
    ASSERT_FLOAT_EQ(3.0f, glyphs[0][5], 1e-6f);

    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, &provider_b, true));
    ASSERT_TRUE(eng_font_coordinates(f.engine, 1, glyphs));
    ASSERT_FLOAT_EQ(4.25f, glyphs[0][0], 1e-6f);
    ASSERT_FLOAT_EQ(8.5f, glyphs[0][5], 1e-6f);

    fixture_end(&f);
}

typedef struct stage_log_state {
    char id;
    char *begin_log;
    size_t *begin_len;
    char *after_pre_log;
    size_t *after_pre_len;
    char *after_post_log;
    size_t *after_post_len;
    char *end_log;
    size_t *end_len;
} stage_log_state_t;

static void record_stage_begin(nmo_engine_t *engine, void *raw)
{
    (void)engine;
    const stage_log_state_t *s = raw;
    s->begin_log[(*s->begin_len)++] = s->id;
    s->begin_log[*s->begin_len] = '\0';
}

static void record_stage_after_pre(nmo_engine_t *engine, void *raw)
{
    (void)engine;
    const stage_log_state_t *s = raw;
    s->after_pre_log[(*s->after_pre_len)++] = s->id;
    s->after_pre_log[*s->after_pre_len] = '\0';
}

static void record_stage_after_post(nmo_engine_t *engine, void *raw)
{
    (void)engine;
    const stage_log_state_t *s = raw;
    s->after_post_log[(*s->after_post_len)++] = s->id;
    s->after_post_log[*s->after_post_len] = '\0';
}

static void record_stage_end(nmo_engine_t *engine, void *raw)
{
    (void)engine;
    const stage_log_state_t *s = raw;
    s->end_log[(*s->end_len)++] = s->id;
    s->end_log[*s->end_len] = '\0';
}

TEST(engine, engine_stage_hooks_run_in_explicit_stage_order_regardless_of_registration_order)
{
    static const eng_engine_hooks_t hooks_c = {
        .order = ENG_STAGE_PHYSICS + 300,
        .begin_frame = record_stage_begin,
        .after_pre_process = record_stage_after_pre,
        .after_post_process = record_stage_after_post,
        .end_frame = record_stage_end,
    };
    static const eng_engine_hooks_t hooks_a = {
        .order = ENG_STAGE_PHYSICS + 100,
        .begin_frame = record_stage_begin,
        .after_pre_process = record_stage_after_pre,
        .after_post_process = record_stage_after_post,
        .end_frame = record_stage_end,
    };
    static const eng_engine_hooks_t hooks_b = {
        .order = ENG_STAGE_PHYSICS + 200,
        .begin_frame = record_stage_begin,
        .after_pre_process = record_stage_after_pre,
        .after_post_process = record_stage_after_post,
        .end_frame = record_stage_end,
    };
    static const eng_manager_desc_t mgr_c = {.name = "Stage C", .state_size = sizeof(stage_log_state_t), .engine_hooks = &hooks_c};
    static const eng_manager_desc_t mgr_a = {.name = "Stage A", .state_size = sizeof(stage_log_state_t), .engine_hooks = &hooks_a};
    static const eng_manager_desc_t mgr_b = {.name = "Stage B", .state_size = sizeof(stage_log_state_t), .engine_hooks = &hooks_b};

    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit_bare(&f, NULL);

    char begin_log[16] = {0}, after_pre_log[16] = {0}, after_post_log[16] = {0}, end_log[16] = {0};
    size_t begin_len = 0, after_pre_len = 0, after_post_len = 0, end_len = 0;

    void *raw_c = NULL, *raw_a = NULL, *raw_b = NULL;
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &mgr_c, &raw_c));
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &mgr_a, &raw_a));
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &mgr_b, &raw_b));

    stage_log_state_t init = {
        .begin_log = begin_log, .begin_len = &begin_len,
        .after_pre_log = after_pre_log, .after_pre_len = &after_pre_len,
        .after_post_log = after_post_log, .after_post_len = &after_post_len,
        .end_log = end_log, .end_len = &end_len,
    };
    *(stage_log_state_t *)raw_c = init; ((stage_log_state_t *)raw_c)->id = 'C';
    *(stage_log_state_t *)raw_a = init; ((stage_log_state_t *)raw_a)->id = 'A';
    *(stage_log_state_t *)raw_b = init; ((stage_log_state_t *)raw_b)->id = 'B';

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_STR_EQ("ABC", begin_log);
    ASSERT_STR_EQ("ABC", after_pre_log);
    ASSERT_STR_EQ("ABC", after_post_log);
    ASSERT_STR_EQ("ABC", end_log);

    fixture_end(&f);
}

TEST(engine, manager_slots_provide_constant_time_lookup_for_builtin_and_dynamic_managers)
{
    static const eng_manager_desc_t dyn_a = {
        .name = "Dyn Slot A",
        .state_size = sizeof(int32_t),
    };
    static const eng_manager_desc_t dyn_b = {
        .name = "Dyn Slot B",
        .state_size = sizeof(int32_t),
    };

    engine_fixture_t f;
    fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 4u << 20;
#endif
    fixture_commit(&f, NULL);

    /* Built-in manager slots match descriptor lookup. */
    ASSERT_NOT_NULL(eng_manager_slot_state(f.engine, ENG_MANAGER_SLOT_SOUNDS));
    ASSERT_TRUE(eng_manager_slot_state(f.engine, ENG_MANAGER_SLOT_SOUNDS) ==
                eng_manager_state(f.engine, &eng_sounds_desc));
    ASSERT_TRUE(eng_manager_slot_state(f.engine, ENG_MANAGER_SLOT_NONE) == NULL);
    ASSERT_TRUE(eng_manager_slot_state(f.engine, ENG_MANAGER_MAX_SLOTS) == NULL);

    void *state_a = NULL, *state_b = NULL, *state_a_again = NULL;
    uint32_t slot_a = 0, slot_b = 0, slot_a_again = 0;
    ASSERT_EQ(NMO_OK, eng_add_manager_ex(f.engine, &dyn_a, &state_a, &slot_a));
    ASSERT_EQ(NMO_OK, eng_add_manager_ex(f.engine, &dyn_b, &state_b, &slot_b));
    ASSERT_TRUE(slot_a >= ENG_MANAGER_BUILTIN_SLOT_COUNT && slot_a < ENG_MANAGER_MAX_SLOTS);
    ASSERT_TRUE(slot_b >= ENG_MANAGER_BUILTIN_SLOT_COUNT && slot_b < ENG_MANAGER_MAX_SLOTS);
    ASSERT_TRUE(slot_a != slot_b);
    ASSERT_TRUE(eng_manager_slot_state(f.engine, slot_a) == state_a);
    ASSERT_TRUE(eng_manager_slot_state(f.engine, slot_b) == state_b);

    /* Re-registering returns the existing state and slot idempotently. */
    ASSERT_EQ(NMO_OK, eng_add_manager_ex(f.engine, &dyn_a, &state_a_again, &slot_a_again));
    ASSERT_EQ(slot_a, slot_a_again);
    ASSERT_TRUE(state_a_again == state_a);

#ifdef NMO_HAS_CHECKPOINTS
    *(int32_t *)state_a = 111;
    *(int32_t *)state_b = 222;
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0, &cp));
    ASSERT_NOT_NULL(cp);

    *(int32_t *)state_a = 999;
    *(int32_t *)state_b = 888;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    ASSERT_EQ(111, *(int32_t *)eng_manager_slot_state(f.engine, slot_a));
    ASSERT_EQ(222, *(int32_t *)eng_manager_slot_state(f.engine, slot_b));
    nmo_engine_checkpoint_destroy(cp);
#endif

    fixture_end(&f);
}

TEST(engine, bb_host_allocations_use_engine_allocator_without_leaks)
{
    nmo_allocator_stats_t stats = {0};
    nmo_allocator_tracking_t tracking = {0};
    nmo_allocator_t alloc = nmo_allocator_tracking_init(&tracking, nmo_allocator_default(), &stats);

    engine_fixture_t f;
    fixture_begin_document_with_allocator(&f, &alloc);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    ASSERT_TRUE(f.script_id != 0);
    fixture_begin_edit(&f);

    /* "Set Caret Position" {0x0f760d6e, 0x7ce7589a} allocates output scratch via nmo_engine_host_allocator. */
    nmo_object_id_t caret_bb = fixture_block(&f, NMO_GUID(0x0f760d6e, 0x7ce7589a), "SetCaret");
    ASSERT_TRUE(caret_bb != 0);
    int32_t caret_pos = 2;
    fixture_input_value(&f, BLOCK_PIN(&f, caret_bb, 0), "hello", 6u);
    fixture_input_value(&f, BLOCK_PIN(&f, caret_bb, 1), &caret_pos, sizeof(caret_pos));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, caret_bb, 0), 0);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_bb_virtools_register(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    const size_t allocs_before_step = stats.total_allocations;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_TRUE(stats.total_allocations > allocs_before_step);

    const void *text = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, BLOCK_POUT(&f, caret_bb, 0), &text, NULL, NULL));
    ASSERT_NOT_NULL(text);
    ASSERT_STR_EQ("he\bllo", (const char *)text);

    fixture_end(&f);
    ASSERT_EQ(0u, stats.current_bytes);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine, script_start_runs_first_block_and_finishes);
REGISTER_TEST(engine, frame_steps_reject_invalid_deltas_and_reentry);
REGISTER_TEST(engine, delayed_link_activates_its_target_after_the_delay);
REGISTER_TEST(engine, deleting_a_pending_link_or_its_input_cancels_activation);
REGISTER_TEST(engine, immediate_loop_runs_within_one_frame);
REGISTER_TEST(engine, explicit_pulses_are_consumed_by_the_called_graph);
REGISTER_TEST(engine, output_links_have_an_order_independent_of_the_graph);
REGISTER_TEST(engine, binary_switch_follows_its_condition);
REGISTER_TEST(engine, delayer_waits_for_its_time);
REGISTER_TEST(engine, elapsed_step_keeps_raw_chrono_and_scaled_delayer_time);
REGISTER_TEST(engine, story_time_advances_before_behaviors_on_variable_frames);
REGISTER_TEST(engine, operation_output_is_computed_when_read);
REGISTER_TEST(engine, mixed_addition_converts_operands_for_the_declared_result);
REGISTER_TEST(engine, output_writes_reach_the_end_of_a_long_destination_chain);
REGISTER_TEST(engine, unknown_block_stops_or_passes_the_flow);
REGISTER_TEST(engine, effect_block_reports_its_target_and_continues);
REGISTER_TEST(engine, calculator_blocks_compute_their_outputs);
REGISTER_TEST(engine, threshold_picks_the_output_and_clamps);
REGISTER_TEST(engine, registered_block_replaces_the_builtin);
REGISTER_TEST(engine, function_script_binds_callbacks_and_the_selected_function);
REGISTER_TEST(engine, building_block_role_without_function_mode_executes_its_graph);
REGISTER_TEST(engine, graph_role_with_function_mode_calls_the_registered_function);
REGISTER_TEST(engine, deep_graphs_keep_every_descendant_and_ancestor_relationship);
REGISTER_TEST(engine, registered_null_function_preserves_activation_on_error);
REGISTER_TEST(engine, callback_mask_argument_and_settings_notification_are_independent);
REGISTER_TEST(engine, pause_resume_are_idempotent_and_preserve_pending_behavior_state);
REGISTER_TEST(engine, iteration_limit_stops_an_infinite_loop);
REGISTER_TEST(engine, saved_iteration_budget_and_explicit_override_keep_the_exact_boundary);
REGISTER_TEST(engine, destroyed_children_leave_the_schedule_and_destroyed_scripts_cannot_reactivate);
REGISTER_TEST(engine, child_deletion_requested_in_a_frame_takes_effect_at_postprocess);
REGISTER_TEST(engine, scripts_start_only_when_asked);
REGISTER_TEST(engine, strict_unknown_stops_flow_and_other_scripts_without_a_trace);
REGISTER_TEST(engine, strict_block_results_keep_success_and_fail_on_errors);
REGISTER_TEST(engine, strict_call_script_stops_on_nested_errors_and_its_own_iteration_limit);
REGISTER_TEST(engine, call_script_can_execute_a_function_behavior);
REGISTER_TEST(engine, strict_iteration_limit_returns_failure);
REGISTER_TEST(engine, strict_parameter_operation_failure_keeps_the_original_event);
REGISTER_TEST(engine, failure_policies_are_opt_in_and_preserve_old_option_sizes);
REGISTER_TEST(engine, host_callbacks_defer_destroy_and_guard_checkpoint_boundary);
#ifdef NMO_HAS_CHECKPOINTS
REGISTER_TEST(engine, checkpoint_tristate_binding_supports_absent_rejects_unsupported_and_includes_capable);
REGISTER_TEST(engine, dual_provider_checkpoint_aborts_prepared_sibling_when_second_provider_fails);
#endif
REGISTER_TEST(engine, world_and_host_allocators_honor_tracking_context_without_leaks);
REGISTER_TEST(engine, font_service_resolves_and_supports_active_provider_replacement);
REGISTER_TEST(engine, engine_stage_hooks_run_in_explicit_stage_order_regardless_of_registration_order);
REGISTER_TEST(engine, manager_slots_provide_constant_time_lookup_for_builtin_and_dynamic_managers);
REGISTER_TEST(engine, bb_host_allocations_use_engine_allocator_without_leaks);
TEST_MAIN_END()
