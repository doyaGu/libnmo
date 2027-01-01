#include "engine_fixture.h"
#include "engine/sdk/nmo_engine_block.h"

#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "type/nmo_type_guids.h"

#include <string.h>
#define GUID_CALCULATOR NMO_GUID(0x4bc209b8, 0x5b3679b0)

static void input_floats(engine_fixture_t *f, nmo_object_id_t pin, const float *values, size_t n)
{
    fixture_input_value(f, pin, values, n * sizeof(float));
}

/* Give an input parameter (before its source is made) or an output another type */
static void retype_input(engine_fixture_t *f, nmo_object_id_t pin, nmo_guid_t type)
{
    nmo_parameterin_state_t *state = (nmo_parameterin_state_t *)fixture_state(f, pin);
    ASSERT_NOT_NULL(state);
    state->type_guid = type;
}

static void retype_output(engine_fixture_t *f, nmo_object_id_t pout, nmo_guid_t type)
{
    nmo_parameter_state_t *state = (nmo_parameter_state_t *)fixture_state(f, pout);
    ASSERT_NOT_NULL(state);
    state->type_guid = type;
}

static float output_float(engine_fixture_t *f, nmo_object_id_t block, size_t pos)
{
    float value = 0.0f;
    read_value(f, BLOCK_POUT(f, block, pos), &value, sizeof(value));
    return value;
}

/*
 * A Calculator run from the script's start on `expression` with `count`
 * inputs of `type` (a, b, ...), each `width` floats from `values`.
 */
static nmo_object_id_t calculator(engine_fixture_t *f, const char *expression, nmo_guid_t type,
                                  const float *values, size_t count, size_t width)
{
    nmo_object_id_t block = fixture_block(f, GUID_CALCULATOR, expression);
    if (block == 0) {
        return 0;
    }
    fixture_link(f, f->script_in, BLOCK_IN(f, block, 0), 0);
    fixture_input_value(f, BLOCK_PIN(f, block, 0), expression, strlen(expression) + 1u);
    if (!nmo_guid_equals(type, CKPGUID_FLOAT)) {
        retype_input(f, BLOCK_PIN(f, block, 1), type);
        retype_output(f, BLOCK_POUT(f, block, 0), type);
    }
    for (size_t i = 0; i < count; i++) {
        nmo_object_id_t pin = BLOCK_PIN(f, block, i + 1u);
        if (pin == 0 && nmo_script_edit_add_parameter(f->tx, block, NMO_SCRIPT_EDIT_PARAM_IN, type,
                                                      "p", &pin) != NMO_OK) {
            return 0;
        }
        input_floats(f, pin, values + i * width, width);
    }
    return block;
}

TEST(engine_calculator, short_expression_boundary)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const float two = 2.0f;
    nmo_object_id_t id = calculator(&f, "a", CKPGUID_FLOAT, &two, 1, 1);
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_block_t block = {.engine = f.engine, .node = eng_map_get(&f.engine->node_map, id)};
    for (int i = 0; i < 3; ++i) {
        char expression[34];
        size_t length = i == 1 ? 33 : 32;
        memset(expression, ' ', length);
        memcpy(expression, "sqrt(9)+a+", 10);
        expression[length - 1] = (char)('1' + i);
        expression[length] = 0;
        ASSERT_EQ(NMO_OK, nmo_engine_block_set_input_source_value(&block, 0, expression, length + 1));
        ASSERT_EQ(NMO_OK, nmo_engine_block_evaluate_expression(&block));
        ASSERT_FLOAT_EQ(6.0f + i, output_float(&f, id, 0), 0.0001f);
    }
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_calculator, short_expression_boundary);
TEST_MAIN_END()
