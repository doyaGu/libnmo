#include "bb_fixture.h"
#include "engine/io/media/media.h"
#include "behavior/nmo_behavior_analyze.h"
#include "engine/sdk/nmo_engine_files.h"

#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "type/nmo_operations.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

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
REGISTER_TEST(engine, immediate_loop_runs_within_one_frame);
REGISTER_TEST(engine, binary_switch_follows_its_condition);
REGISTER_TEST(engine, delayer_waits_for_its_time);
REGISTER_TEST(engine, elapsed_step_keeps_raw_chrono_and_scaled_delayer_time);
REGISTER_TEST(engine, operation_output_is_computed_when_read);
REGISTER_TEST(engine, mixed_addition_converts_operands_for_the_declared_result);
REGISTER_TEST(engine, effect_block_reports_its_target_and_continues);
REGISTER_TEST(engine, calculator_blocks_compute_their_outputs);
REGISTER_TEST(engine, threshold_picks_the_output_and_clamps);
REGISTER_TEST(engine, strict_block_results_keep_success_and_fail_on_errors);
REGISTER_TEST(engine, strict_call_script_stops_on_nested_errors_and_its_own_iteration_limit);
REGISTER_TEST(engine, call_script_can_execute_a_function_behavior);
REGISTER_TEST(engine, strict_parameter_operation_failure_keeps_the_original_event);
REGISTER_TEST(engine, host_callbacks_defer_destroy_and_guard_checkpoint_boundary);
#ifdef NMO_HAS_CHECKPOINTS
REGISTER_TEST(engine, checkpoint_tristate_binding_supports_absent_rejects_unsupported_and_includes_capable);
REGISTER_TEST(engine, dual_provider_checkpoint_aborts_prepared_sibling_when_second_provider_fails);
#endif
REGISTER_TEST(engine, bb_host_allocations_use_engine_allocator_without_leaks);
TEST_MAIN_END()
