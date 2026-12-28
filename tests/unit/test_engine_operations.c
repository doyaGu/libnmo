/**
 * @file test_engine_operations.c
 * @brief The parameter operations the engine runs itself because they read
 *        its state: Per Second (the frame's delta) and Random (its random
 *        sequence), and the math operations of the registry reached through
 *        a derived type (Angle finds the Float function, as CK does).
 */

#include "engine_fixture.h"

#include "object/builtin/nmo_curve_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "type/nmo_operations.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#include <math.h>

#define GUID_IDENTITY NMO_GUID(0x15151652, 0xaeefffd5)
#define GUID_OP NMO_GUID(0x2d5d6d01, 0x6a353eb0)
#define OP_CONVERT NMO_GUID(0x428009b4, 0x1caa5c78)
#define OP_GET_WIDTH NMO_GUID(0x5a4e13fe, 0x628b7ca2)
#define OP_GET_VIEW_RECT NMO_GUID(0x2a143038, 0x03d126b9)
#define OP_GET_MOUSE_POSITION NMO_GUID(0x06ea0201, 0x680e3a62)
#define OP_GET_MOUSE_X NMO_GUID(0x53c51abe, 0x0eba68de)
#define OP_IS_DERIVED_FROM NMO_GUID(0x6ab94f5a, 0x1a6376a9)
#define OP_DYNAMIC_CAST NMO_GUID(0x39697e76, 0x538376ec)
#define OP_GET_GROUP_TYPE NMO_GUID(0x429c3ff2, 0x0e4a4938)
#define OP_IS_CONTENT_EQUAL NMO_GUID(0x3dda41e5, 0x036c6833)
#define OP_IS_IN NMO_GUID(0x540e1450, 0x593f1692)
#define OP_IS_COLLISION NMO_GUID(0x66ae6c61, 0x038658e8)
#define OP_GET_GEOMETRIC_CENTER NMO_GUID(0x6a8c4838, 0x7b026566)
#define OP_GET_SIZE NMO_GUID(0x54f52b51, 0x564c4812)
#define OP_GET_CURVE_POINT NMO_GUID(0x4e9426c2, 0x04e50e5f)
#define OP_GET_CURVE_POSITION NMO_GUID(0x61323b67, 0x3a282f1c)
#define OP_GET_CURVE_TANGENT NMO_GUID(0x54ba6299, 0x51bf236d)
#define OP_GET_OUT_TANGENT NMO_GUID(0xabc16e82, 0x73ef6952)

/* A local parameter of the script of `type` holding `size` bytes of `data`; a string holds
   its text, its buffer grown to it (it starts as large as a pointer) */
static nmo_object_id_t local_value(engine_fixture_t *f, nmo_guid_t type, const char *name,
                                   const void *data, size_t size)
{
    nmo_object_id_t id = 0;
    if (nmo_script_edit_add_parameter(f->tx, f->script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, type,
                                      name, &id) != NMO_OK) {
        return 0;
    }
    nmo_status_t status =
        nmo_guid_equals(type, CKPGUID_STRING)
            ? nmo_script_edit_set_parameter_value(f->tx, id, (const char *)data)
            : nmo_script_edit_set_parameter_bytes(f->tx, id, (const uint8_t *)data, size);
    return status == NMO_OK ? id : 0;
}

static nmo_object_id_t local_float(engine_fixture_t *f, nmo_guid_t type, const char *name,
                                   float value)
{
    return local_value(f, type, name, &value, sizeof(value));
}

static nmo_object_id_t local_int(engine_fixture_t *f, const char *name, int32_t value)
{
    return local_value(f, CKPGUID_INT, name, &value, sizeof(value));
}

/*
 * An operation on `in1` and `in2` (either may be 0: that input reads nothing
 * and is of type None), its output of `type`; the output's ID.
 */
static nmo_object_id_t operation(engine_fixture_t *f, nmo_guid_t guid, nmo_object_id_t in1,
                                 nmo_object_id_t in2, nmo_guid_t type)
{
    nmo_object_id_t op = 0;
    if (nmo_script_edit_add_operation(f->tx, f->script_id, guid, in1, in2, 0, &op) != NMO_OK) {
        return 0;
    }
    const nmo_parameteroperation_state_t *state =
        (const nmo_parameteroperation_state_t *)fixture_state(f, op);
    nmo_object_id_t out = state != NULL ? nmo_parameteroperation_out_id(state) : 0;
    nmo_parameter_state_t *out_state = (nmo_parameter_state_t *)fixture_state(f, out);
    if (out_state == NULL) {
        return 0;
    }
    const nmo_object_id_t inputs[2] = {in1, in2};
    const nmo_object_id_t pins[2] = {nmo_parameteroperation_in1_id(state),
                                     nmo_parameteroperation_in2_id(state)};
    for (int i = 0; i < 2; i++) {
        nmo_parameterin_state_t *pin = (nmo_parameterin_state_t *)fixture_state(f, pins[i]);
        const nmo_parameter_state_t *source =
            inputs[i] != 0 ? (const nmo_parameter_state_t *)fixture_state(f, inputs[i]) : NULL;
        if (pin == NULL) {
            return 0;
        }
        /* The operation takes its operands' types, as the operation that matches them does */
        pin->type_guid = source != NULL ? source->type_guid : CKPGUID_NONE;
    }
    out_state->type_guid = type;
    return out;
}

/* An Identity reading `source` as `type`, activated after `after` */
static nmo_object_id_t identity_of(engine_fixture_t *f, nmo_object_id_t source, nmo_guid_t type,
                                   nmo_object_id_t after)
{
    nmo_object_id_t identity = fixture_block(f, GUID_IDENTITY, "Identity");
    nmo_parameterin_state_t *pin =
        (nmo_parameterin_state_t *)fixture_state(f, BLOCK_PIN(f, identity, 0));
    nmo_parameter_state_t *pout = (nmo_parameter_state_t *)fixture_state(f, BLOCK_POUT(f, identity, 0));
    if (pin == NULL || pout == NULL) {
        return 0;
    }
    pin->type_guid = type;
    pout->type_guid = type;
    if (nmo_script_edit_connect_parameter(f->tx, source, BLOCK_PIN(f, identity, 0)) != NMO_OK) {
        return 0;
    }
    fixture_link(f, after, BLOCK_IN(f, identity, 0), 0);
    return identity;
}

static void run_frame(engine_fixture_t *f, float delta_ms)
{
    ASSERT_EQ(NMO_OK, nmo_engine_start(f->engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f->engine, delta_ms));
}

TEST(engine_operations, op_block_uses_the_same_integer_modulo_as_parameter_operations)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t block = fixture_block(&f, GUID_OP, "Modulo");
    nmo_behavior_state_t *state = fixture_state(&f, block);
    ASSERT_NOT_NULL(state);
    const nmo_guid_t guid = NMO_OP_GUID_MODULO;
    const uint32_t words[] = {guid.d1, guid.d2};
    for (size_t i = 0; i < 2; i++) {
        nmo_object_id_t local = nmo_behavior_ref_array_get_id(&state->local_parameters, i + 1);
        ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(f.tx, local,
                                                              (const uint8_t *)&words[i], sizeof(words[i])));
    }
    nmo_object_id_t a = local_int(&f, "A", -1), b = local_int(&f, "B", 3);
    nmo_object_id_t out = BLOCK_POUT(&f, block, 0);
    nmo_parameter_state_t *output = fixture_state(&f, out);
    ASSERT_NOT_NULL(output);
    output->type_guid = CKPGUID_INT;
    const nmo_object_id_t locals[] = {a, b};
    for (size_t i = 0; i < 2; i++) {
        nmo_object_id_t input = BLOCK_PIN(&f, block, i);
        nmo_parameterin_state_t *pin = fixture_state(&f, input);
        ASSERT_NOT_NULL(pin);
        pin->type_guid = CKPGUID_INT;
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, locals[i], input));
    }
    fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 0);
    fixture_commit(&f, NULL);
    run_frame(&f, 16.0f);

    int32_t actual = 0;
    read_value(&f, out, &actual, sizeof(actual));
    ASSERT_EQ(2, actual);
    const int32_t zero = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, b, &zero, sizeof(zero)));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    read_value(&f, out, &actual, sizeof(actual));
    ASSERT_EQ(0, actual);
    fixture_end(&f);
}

TEST(engine_operations, matrix_operations_preserve_native_rounding_and_replace_singular_results)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const float matrix[16] = {
        16777216.0f, 0.0f, 0.0f, 0.0f,
        1.0f, 1.0f, 0.0f, 0.0f,
        -16777216.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    };
    const float vector[3] = {1.0f, 1.0f, 1.0f};
    const float singular[16] = {0};
    nmo_object_id_t transform = local_value(&f, CKPGUID_MATRIX, "Matrix", matrix, sizeof(matrix));
    nmo_object_id_t input = local_value(&f, CKPGUID_VECTOR, "Vector", vector, sizeof(vector));
    nmo_object_id_t zero = local_value(&f, CKPGUID_MATRIX, "Singular", singular, sizeof(singular));
    nmo_object_id_t product = operation(&f, NMO_OP_GUID_MULTIPLY, input, transform, CKPGUID_VECTOR);
    nmo_object_id_t inverse = operation(&f, NMO_OP_GUID_INVERSE, zero, 0, CKPGUID_MATRIX);
    ASSERT_TRUE(product != 0 && inverse != 0);
    nmo_object_id_t vector_reader = identity_of(&f, product, CKPGUID_VECTOR, f.script_in);
    nmo_object_id_t matrix_reader = identity_of(&f, inverse, CKPGUID_MATRIX, f.script_in);
    ASSERT_TRUE(vector_reader != 0 && matrix_reader != 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, inverse, matrix, sizeof(matrix)));
    run_frame(&f, 16.0f);

    float actual[16];
    read_value(&f, BLOCK_POUT(&f, vector_reader, 0), actual, sizeof(vector));
    ASSERT_FLOAT_EQ(0.0f, actual[0], 0.0f);
    ASSERT_FLOAT_EQ(1.0f, actual[1], 0.0f);
    ASSERT_FLOAT_EQ(1.0f, actual[2], 0.0f);
    read_value(&f, BLOCK_POUT(&f, matrix_reader, 0), actual, sizeof(actual));
    ASSERT_EQ(0, memcmp(actual, singular, sizeof(actual)));
    fixture_end(&f);
}

#ifdef NMO_TEST_X87_EMULATION
TEST(engine_operations, x87_matrix_inverse_matches_nemo2_output_words)
{
    static const struct {
        const char *name;
        uint32_t matrix[16];
        uint32_t expected[16];
    } cases[] = {
        {"General matrix",
         {0x45558000u, 0xc58b9800u, 0xc4d48000u, 0x00000000u,
          0x458e6800u, 0xc4eea000u, 0x444a8000u, 0x00000000u,
          0x45929000u, 0xc4b36000u, 0x452b4000u, 0x00000000u,
          0x00000000u, 0x00000000u, 0x00000000u, 0x3f800000u},
         {0xb94d0af7u, 0x3a38f4d7u, 0xb9acf643u, 0x00000000u,
          0xb9daeb62u, 0x3a5a64cfu, 0xba047982u, 0x00000000u,
          0x38f35298u, 0xba4a354du, 0x3a2e5219u, 0x00000000u,
          0x80000000u, 0x80000000u, 0x80000000u, 0x3f800000u}},
        {"Near-singular matrix",
         {0x42405319u, 0xbe54b379u, 0x438e153fu, 0x00000000u,
          0x42405319u, 0xbe54b37au, 0x438e153fu, 0x00000000u,
          0x40b61bbdu, 0xbd9bf459u, 0x3b884e85u, 0x00000000u,
          0xbe5bbec2u, 0xbc083d18u, 0xbe69aa6cu, 0x3f800000u},
         {0x495b4099u, 0xc95b4099u, 0x3e33f584u, 0x00000000u,
          0x4c7ffffbu, 0xcc7ffffbu, 0x80000000u, 0x00000000u,
          0xc7c8f8ebu, 0x47c8f8ecu, 0xbcf3980au, 0x00000000u,
          0x49318e7bu, 0xc9318e7bu, 0x3cfd5c5eu, 0x3f800000u}},
        {"Signed zeros after overflow",
         {0x5eb19845u, 0x1fdb6a38u, 0x21e05246u, 0x00000000u,
          0x9b8bd74fu, 0xb43621a5u, 0xe178f795u, 0x00000000u,
          0xb1e5b631u, 0x46462359u, 0x530f1041u, 0x00000000u,
          0x303800d3u, 0xe0304893u, 0x3496a259u, 0x3f800000u},
         {0x00000000u, 0x80000000u, 0x80000000u, 0x00000000u,
          0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
          0x80000000u, 0x80000000u, 0x80000000u, 0x00000000u,
          0x80000000u, 0x00000000u, 0x00000000u, 0x3f800000u}},
    };
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t readers[sizeof(cases) / sizeof(cases[0])];
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        nmo_object_id_t input = local_value(&f, CKPGUID_MATRIX, cases[i].name,
                                            cases[i].matrix, sizeof(cases[i].matrix));
        nmo_object_id_t output = operation(&f, NMO_OP_GUID_INVERSE, input, 0, CKPGUID_MATRIX);
        ASSERT_TRUE(output != 0);
        readers[i] = identity_of(&f, output, CKPGUID_MATRIX, f.script_in);
        ASSERT_TRUE(readers[i] != 0);
    }
    fixture_commit(&f, NULL);
    run_frame(&f, 16.0f);

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        uint32_t actual[16];
        read_value(&f, BLOCK_POUT(&f, readers[i], 0), actual, sizeof(actual));
        for (size_t j = 0; j < sizeof(actual) / sizeof(actual[0]); j++)
            ASSERT_EQ(cases[i].expected[j], actual[j]);
    }
    fixture_end(&f);
}
#endif

static void check_bool_publication(nmo_guid_t gate, uint32_t initial_left, uint32_t seed_value,
                                   uint32_t expected_left, uint32_t expected_result)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t left = local_value(&f, CKPGUID_BOOL, "Left", &initial_left, sizeof(initial_left));
    nmo_object_id_t seed = local_value(&f, CKPGUID_BOOL, "Seed", &seed_value, sizeof(seed_value));
    nmo_object_id_t inner = operation(&f, NMO_OP_GUID_NOT, seed, 0, CKPGUID_BOOL);
    nmo_object_id_t right = operation(&f, NMO_OP_GUID_NOT, inner, 0, CKPGUID_BOOL);
    nmo_object_id_t result = operation(&f, gate, left, right, CKPGUID_BOOL);
    ASSERT_TRUE(left && seed && inner && right && result);
    /* Computing the right operand overwrites the already sampled left with NOT(seed). */
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, inner, left));
    nmo_object_id_t reader = identity_of(&f, result, CKPGUID_BOOL, f.script_in);
    ASSERT_TRUE(reader != 0);
    fixture_commit(&f, NULL);
    const uint32_t old_result[] = {0xff00u, 37u};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, result, old_result, sizeof(old_result)));
    run_frame(&f, 16.0f);

    uint32_t word = 0;
    read_value(&f, left, &word, sizeof(word));
    ASSERT_EQ(expected_left, word);
    read_value(&f, BLOCK_POUT(&f, reader, 0), &word, sizeof(word));
    ASSERT_EQ(expected_result, word);
    uint32_t storage[2] = {0};
    read_value(&f, result, storage, sizeof(storage));
    ASSERT_EQ(old_result[1], storage[1]);
    fixture_end(&f);
}

TEST(engine_operations, bool_not_reads_low_byte_and_publishes_full_ckbool)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const uint32_t low_zero = 0x100u, low_two = 2u;
    nmo_object_id_t a = local_value(&f, CKPGUID_BOOL, "Low byte zero", &low_zero, sizeof(low_zero));
    nmo_object_id_t b = local_value(&f, CKPGUID_BOOL, "Low byte two", &low_two, sizeof(low_two));
    nmo_object_id_t left = operation(&f, NMO_OP_GUID_NOT, a, 0, CKPGUID_BOOL);
    nmo_object_id_t right = operation(&f, NMO_OP_GUID_NOT, b, 0, CKPGUID_BOOL);
    nmo_object_id_t equal = operation(&f, NMO_OP_GUID_EQUAL, left, right, CKPGUID_BOOL);
    nmo_object_id_t sink = local_value(&f, CKPGUID_BOOL, "Right destination", &low_two, sizeof(low_two));
    ASSERT_TRUE(a && b && left && right && equal && sink);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, right, sink));
    nmo_object_id_t reader = identity_of(&f, equal, CKPGUID_BOOL, f.script_in);
    ASSERT_TRUE(reader != 0);
    fixture_commit(&f, NULL);

    const uint32_t old[] = {0xa5000000u, 37u};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, left, old, sizeof(old)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, right, old, sizeof(old)));
    run_frame(&f, 16.0f);

    uint32_t words[2];
    read_value(&f, left, words, sizeof(words));
    ASSERT_EQ(1u, words[0]);
    ASSERT_EQ(old[1], words[1]);
    read_value(&f, right, words, sizeof(words));
    ASSERT_EQ(0u, words[0]);
    ASSERT_EQ(old[1], words[1]);
    uint32_t result;
    read_value(&f, sink, &result, sizeof(result));
    ASSERT_EQ(0u, result);
    read_value(&f, BLOCK_POUT(&f, reader, 0), &result, sizeof(result));
    ASSERT_EQ(0u, result);
    fixture_end(&f);
}

TEST(engine_operations, bool_and_keeps_left_decision_across_right_publication)
{
    check_bool_publication(NMO_OP_GUID_AND, 1, 1, 0, 1);
    /* False in the low byte: the nested write to left must not run. */
    check_bool_publication(NMO_OP_GUID_AND, 0x100, 1, 0x100, 0);
}

TEST(engine_operations, bool_or_keeps_left_decision_across_right_publication)
{
    /* Nonzero low byte stops OR before the feedback write. */
    check_bool_publication(NMO_OP_GUID_OR, 2, 0, 2, 1);
    /* The right updates left to 1, then returns 0. OR already consumed left as false. */
    check_bool_publication(NMO_OP_GUID_OR, 0x100, 0, 1, 0);
}

TEST(engine_operations, bool_xor_samples_left_before_right_publication)
{
    /* Both calls change the truth of left during the right-hand update. */
    check_bool_publication(NMO_OP_GUID_XOR, 2, 1, 0, 0);
    check_bool_publication(NMO_OP_GUID_XOR, 0x100, 0, 1, 0);
}

TEST(engine_operations, bool_comparisons_capture_low_byte_truth_before_feedback)
{
    /* The first pair starts true and the second false. Both right updates flip left. */
    check_bool_publication(NMO_OP_GUID_EQUAL, 2, 1, 0, 1);
    check_bool_publication(NMO_OP_GUID_NOT_EQUAL, 2, 1, 0, 0);
    check_bool_publication(NMO_OP_GUID_EQUAL, 0x100, 0, 1, 1);
    check_bool_publication(NMO_OP_GUID_NOT_EQUAL, 0x100, 0, 1, 0);
}

static void check_two_comparison_reads(engine_fixture_t *f, nmo_object_id_t result,
                                       uint32_t first_result, uint32_t second_result)
{
    nmo_object_id_t first = identity_of(f, result, CKPGUID_BOOL, f->script_in);
    ASSERT_TRUE(first != 0);
    nmo_object_id_t second = identity_of(f, result, CKPGUID_BOOL, BLOCK_OUT(f, first, 0));
    ASSERT_TRUE(second != 0);
    fixture_commit(f, NULL);
    const uint32_t old[] = {0xa55ac347u, 37u};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f->engine, result, old, sizeof(old)));
    run_frame(f, 16.0f);

    uint32_t word = 0;
    read_value(f, BLOCK_POUT(f, first, 0), &word, sizeof(word));
    ASSERT_EQ(first_result, word);
    read_value(f, BLOCK_POUT(f, second, 0), &word, sizeof(word));
    ASSERT_EQ(second_result, word);
    uint32_t storage[2];
    read_value(f, result, storage, sizeof(storage));
    ASSERT_EQ(old[1], storage[1]);
    ASSERT_EQ(second_result, storage[0]);
}

static void check_comparison_feedback(nmo_guid_t type, nmo_guid_t guid, uint32_t first_result,
                                      uint32_t second_result)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const bool floating = nmo_guid_equals(type, CKPGUID_FLOAT);
    nmo_object_id_t a = floating ? local_float(&f, type, "Left seed", 3.0f) : local_int(&f, "Left seed", 3);
    nmo_object_id_t b = floating ? local_float(&f, type, "Right seed", 7.0f) : local_int(&f, "Right seed", 7);
    nmo_object_id_t left = operation(&f, NMO_OP_GUID_NEGATE, a, 0, type);
    nmo_object_id_t right = operation(&f, NMO_OP_GUID_NEGATE, b, 0, type);
    nmo_object_id_t result = operation(&f, guid, left, right, CKPGUID_BOOL);
    ASSERT_TRUE(a && b && left && right && result);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, right, b));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, right, left));
    check_two_comparison_reads(&f, result, first_result, second_result);
    fixture_end(&f);
}

TEST(engine_operations, signed_int_order_captures_left_before_right_publication)
{
    check_comparison_feedback(CKPGUID_INT, NMO_OP_GUID_LESS, 0, 1);
    check_comparison_feedback(CKPGUID_INT, NMO_OP_GUID_LESS_EQ, 0, 1);
    check_comparison_feedback(CKPGUID_INT, NMO_OP_GUID_GREATER, 1, 0);
    check_comparison_feedback(CKPGUID_INT, NMO_OP_GUID_GREATER_EQ, 1, 0);
}

TEST(engine_operations, float_order_captures_left_before_right_publication)
{
    check_comparison_feedback(CKPGUID_FLOAT, NMO_OP_GUID_LESS, 0, 1);
    check_comparison_feedback(CKPGUID_FLOAT, NMO_OP_GUID_LESS_EQ, 0, 1);
    check_comparison_feedback(CKPGUID_FLOAT, NMO_OP_GUID_GREATER, 1, 0);
    check_comparison_feedback(CKPGUID_FLOAT, NMO_OP_GUID_GREATER_EQ, 1, 0);
}

TEST(engine_operations, float_equality_samples_both_words_after_right_publication)
{
    check_comparison_feedback(CKPGUID_FLOAT, NMO_OP_GUID_EQUAL, 1, 1);
    check_comparison_feedback(CKPGUID_FLOAT, NMO_OP_GUID_NOT_EQUAL, 0, 0);
}

static void check_mixed_comparison(nmo_guid_t guid, bool float_first, uint32_t first, uint32_t second)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const bool ordering = !nmo_guid_equals(guid, NMO_OP_GUID_EQUAL) && !nmo_guid_equals(guid, NMO_OP_GUID_NOT_EQUAL);
    nmo_object_id_t a = local_int(&f, "INT seed", ordering ? 3 : 7);
    nmo_object_id_t b = local_int(&f, "Convert seed", 7);
    nmo_object_id_t integer = operation(&f, NMO_OP_GUID_NEGATE, a, 0, CKPGUID_INT);
    nmo_object_id_t feedback = operation(&f, NMO_OP_GUID_NEGATE, b, 0, CKPGUID_INT);
    nmo_object_id_t real = operation(&f, OP_CONVERT, feedback, 0, CKPGUID_FLOAT);
    ASSERT_TRUE(a && b && integer && feedback && real);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, feedback, b));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, feedback, integer));
    if (ordering && float_first) {
        /* Reading the right INT must overwrite the left FLOAT in this declaration, too.
         * The local holds the just-published FLOAT without demanding the left a second time. */
        nmo_object_id_t relay = local_float(&f, CKPGUID_FLOAT, "FLOAT relay", 0);
        nmo_object_id_t neg = operation(&f, NMO_OP_GUID_NEGATE, relay, 0, CKPGUID_FLOAT);
        integer = operation(&f, OP_CONVERT, neg, 0, CKPGUID_INT);
        ASSERT_TRUE(relay && neg && integer);
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, real, relay));
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, neg, real));
    }
    /* Declare the pin types in file order before wiring the operation. */
    nmo_object_id_t op = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation_ex(f.tx, f.script_id, guid, CKPGUID_BOOL,
        float_first ? CKPGUID_FLOAT : CKPGUID_INT, float_first ? CKPGUID_INT : CKPGUID_FLOAT,
        0, 0, 0, &op));
    const nmo_parameteroperation_state_t *state = fixture_state(&f, op);
    ASSERT_TRUE(state != NULL);
    nmo_object_id_t result = nmo_parameteroperation_out_id(state);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, float_first ? real : integer,
                                                        nmo_parameteroperation_in1_id(state)));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, float_first ? integer : real,
                                                        nmo_parameteroperation_in2_id(state)));
    check_two_comparison_reads(&f, result, first, second);
    fixture_end(&f);
}

TEST(engine_operations, mixed_order_captures_left_in_both_declarations)
{
    check_mixed_comparison(NMO_OP_GUID_LESS, false, 0, 1);
    check_mixed_comparison(NMO_OP_GUID_LESS_EQ, false, 0, 1);
    check_mixed_comparison(NMO_OP_GUID_GREATER, false, 1, 0);
    check_mixed_comparison(NMO_OP_GUID_GREATER_EQ, false, 1, 0);
    check_mixed_comparison(NMO_OP_GUID_LESS, true, 1, 0);
    check_mixed_comparison(NMO_OP_GUID_LESS_EQ, true, 1, 0);
    check_mixed_comparison(NMO_OP_GUID_GREATER, true, 0, 1);
    check_mixed_comparison(NMO_OP_GUID_GREATER_EQ, true, 0, 1);
}

/* The first operand produces -3. Reading the second publishes -7 into
 * the first operand's seed and its own seed. Whichever operand wins, its
 * next demand now produces +7. Only the winning seed is evaluated twice. */
static void check_extremum_feedback(nmo_guid_t guid, bool float_first)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t a = local_int(&f, "INT seed", 3);
    nmo_object_id_t b = local_int(&f, "FLOAT producer seed", 7);
    nmo_object_id_t integer = operation(&f, NMO_OP_GUID_NEGATE, a, 0, CKPGUID_INT);
    nmo_object_id_t negate = operation(&f, NMO_OP_GUID_NEGATE, b, 0, CKPGUID_INT);
    nmo_object_id_t real = operation(&f, OP_CONVERT, negate, 0, CKPGUID_FLOAT);
    ASSERT_TRUE(a && b && integer && negate && real);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, negate, a));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, negate, b));
    nmo_object_id_t result = operation(&f, guid, float_first ? real : integer,
                                       float_first ? integer : real, CKPGUID_INT);
    ASSERT_TRUE(result && identity_of(&f, result, CKPGUID_INT, f.script_in));
    fixture_commit(&f, NULL);
    const uint32_t old[] = {0xa55ac34e, 37};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, result, old, sizeof(old)));
    run_frame(&f, 16.0f);
    uint32_t storage[2];
    read_value(&f, result, storage, sizeof(storage));
    ASSERT_EQ(7u, storage[0]);
    ASSERT_EQ(old[1], storage[1]);
    int32_t seed;
    read_value(&f, b, &seed, sizeof(seed));
    ASSERT_EQ(nmo_guid_equals(guid, NMO_OP_GUID_MIN) ? 7 : -7, seed);
    fixture_end(&f);
}

/* The right producer starts at -7 (Min) or +7 (Max). The left producer
 * publishes +3 into its output. Both producers also flip their own seed
 * so an extra active read of either winner remains visible. */
static void check_same_extremum(nmo_guid_t guid, bool floating)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const bool minimum = nmo_guid_equals(guid, NMO_OP_GUID_MIN);
    const nmo_guid_t type = floating ? CKPGUID_FLOAT : CKPGUID_INT;
    const int right_seed = minimum ? 7 : -7;
    nmo_object_id_t a = floating ? local_float(&f, type, "Left seed", -3.0f) : local_int(&f, "Left seed", -3);
    nmo_object_id_t b = floating ? local_float(&f, type, "Right seed", (float)right_seed) : local_int(&f, "Right seed", right_seed);
    nmo_object_id_t left = operation(&f, NMO_OP_GUID_NEGATE, a, 0, type);
    nmo_object_id_t right = operation(&f, NMO_OP_GUID_NEGATE, b, 0, type);
    ASSERT_TRUE(left && right);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, left, a));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, right, b));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, left, right));
    nmo_object_id_t out = operation(&f, guid, left, right, type);
    ASSERT_TRUE(out && identity_of(&f, out, type, f.script_in));
    fixture_commit(&f, NULL);
    const uint32_t old[] = {0xa55ac34e, 37};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, out, old, sizeof(old)));
    run_frame(&f, 16.0f);
    uint32_t words[2], right_word, left_seed;
    read_value(&f, out, words, sizeof(words));
    read_value(&f, right, &right_word, 4);
    read_value(&f, a, &left_seed, 4);
    ASSERT_EQ(floating ? 0x40400000u : (uint32_t)-right_seed, words[0]);
    ASSERT_EQ(old[1], words[1]);
    ASSERT_EQ(floating ? 0x40400000u : 3u, right_word);
    ASSERT_EQ(right_word, left_seed);
    uint32_t remaining_seed;
    read_value(&f, b, &remaining_seed, 4);
    /* Publishing into right after the left read also propagates into b. */
    ASSERT_EQ(right_word, remaining_seed);
    fixture_end(&f);
}

TEST(engine_operations, custom_min_alias_keeps_its_registered_function)
{
    const nmo_guid_t alias = NMO_GUID(0x70423876, 0x99da1a2f);
    const nmo_guid_t minimum = NMO_OP_GUID_MIN;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t left = local_int(&f, "Left", 2);
        nmo_object_id_t right = local_int(&f, "Right", 7);
        /* Model a plugin-authored graph before installing its runtime binding. */
        nmo_object_id_t op = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, minimum,
                                                       left, right, 0, &op));
        nmo_parameteroperation_state_t *state = fixture_state(&f, op);
        ASSERT_NOT_NULL(state);
        state->operation_guid = alias;
        nmo_object_id_t out = nmo_parameteroperation_out_id(state);
        ASSERT_TRUE(out && identity_of(&f, out, CKPGUID_INT, f.script_in));
        nmo_engine_options_t options = nmo_engine_options_default();
        if (i) options.exec_flags |= NMO_ENGINE_EXEC_DISABLE_VM;
        fixture_commit(&f, &options);
        nmo_engine_t *e = f.engine;
        const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(e->types, CKPGUID_INT);
        const nmo_operation_tree_cell_t *cell = NULL;
        ASSERT_EQ(NMO_OK, nmo_operation_registry_find_typed(e->operations_registry, &minimum,
                                                           type, type, type, e->types, &cell));
        ASSERT_NOT_NULL(cell);
        nmo_operation_desc_t desc = cell->desc;
        nmo_operation_registry_t *stock = e->operations_registry;
        nmo_allocator_t heap = nmo_allocator_default();
        nmo_arena_t *arena = nmo_arena_create(&heap, 4096);
        ASSERT_NOT_NULL(arena);
        nmo_operation_registry_t *registry = nmo_operation_registry_create(arena);
        ASSERT_NOT_NULL(registry);
        ASSERT_EQ(NMO_OK, nmo_operation_registry_register(registry, &desc, e->types));
        desc.operation_guid = alias;
        desc.name = "Custom minimum";
        ASSERT_EQ(NMO_OK, nmo_operation_registry_register(registry, &desc, e->types));
        ASSERT_EQ(NMO_OK, nmo_operation_registry_finalize(registry, e->types));
        e->operations_registry = registry;
        eng_param_t value = {.type = CKPGUID_INT, .type_desc = type};
        eng_op_fast_desc_t fast;
        ASSERT_TRUE(eng_op_classify(e, minimum, &value, &value, &value, &fast));
        ASSERT_EQ(ENG_SC_MIN, fast.op);
        ASSERT_FALSE(eng_op_classify(e, alias, &value, &value, &value, &fast));
        run_frame(&f, 16);
        int32_t result = 0;
        read_value(&f, out, &result, sizeof(result));
        ASSERT_EQ(2, result);
        e->operations_registry = stock;
        fixture_end(&f);
        nmo_operation_registry_destroy(registry);
        nmo_arena_destroy(arena);
    }
}

TEST(engine_operations, same_extrema_sample_right_at_the_registered_time)
{
    check_same_extremum(NMO_OP_GUID_MIN, false);
    check_same_extremum(NMO_OP_GUID_MAX, false);
    check_same_extremum(NMO_OP_GUID_MIN, true);
    check_same_extremum(NMO_OP_GUID_MAX, true);
}

TEST(engine_operations, mixed_extrema_demand_the_winner_after_feedback)
{
    check_extremum_feedback(NMO_OP_GUID_MIN, false);
    check_extremum_feedback(NMO_OP_GUID_MIN, true);
    check_extremum_feedback(NMO_OP_GUID_MAX, false);
    check_extremum_feedback(NMO_OP_GUID_MAX, true);
}

TEST(engine_operations, mixed_equality_samples_int_first_in_both_declarations)
{
    check_mixed_comparison(NMO_OP_GUID_EQUAL, false, 1, 0);
    check_mixed_comparison(NMO_OP_GUID_EQUAL, true, 1, 0);
    check_mixed_comparison(NMO_OP_GUID_NOT_EQUAL, false, 0, 1);
    check_mixed_comparison(NMO_OP_GUID_NOT_EQUAL, true, 0, 1);
}

TEST(engine_operations, int_comparisons_replace_the_full_ckbool)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const uint32_t a = 0x80000111u, b = 0x111u;
    nmo_object_id_t left = local_value(&f, CKPGUID_INT, "Left", &a, sizeof(a));
    nmo_object_id_t right = local_value(&f, CKPGUID_INT, "Right", &b, sizeof(b));
    nmo_object_id_t equal = operation(&f, NMO_OP_GUID_EQUAL, left, right, CKPGUID_BOOL);
    nmo_object_id_t unequal = operation(&f, NMO_OP_GUID_NOT_EQUAL, left, right, CKPGUID_BOOL);
    ASSERT_TRUE(left && right && equal && unequal);
    nmo_object_id_t read_eq = identity_of(&f, equal, CKPGUID_BOOL, f.script_in);
    ASSERT_TRUE(read_eq != 0);
    ASSERT_TRUE(identity_of(&f, unequal, CKPGUID_BOOL, BLOCK_OUT(&f, read_eq, 0)) != 0);
    fixture_commit(&f, NULL);
    const uint32_t old[] = {0xa5000047u, 37u};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, equal, old, sizeof(old)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, unequal, old, sizeof(old)));
    run_frame(&f, 16.0f);
    uint32_t value[2] = {0};
    read_value(&f, equal, value, sizeof(value));
    ASSERT_EQ(0u, value[0]);
    ASSERT_EQ(old[1], value[1]);
    read_value(&f, unequal, value, sizeof(value));
    ASSERT_EQ(1u, value[0]);
    ASSERT_EQ(old[1], value[1]);
    fixture_end(&f);
}

TEST(engine_operations, float_equality_compares_the_saved_word)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const uint32_t positive_zero = 0;
    const uint32_t negative_zero = UINT32_C(0x80000000);
    const uint32_t nan_word = UINT32_C(0x7fc00001);
    nmo_object_id_t pos = local_value(&f, CKPGUID_FLOAT, "Positive zero", &positive_zero, sizeof(positive_zero));
    nmo_object_id_t neg = local_value(&f, CKPGUID_FLOAT, "Negative zero", &negative_zero, sizeof(negative_zero));
    nmo_object_id_t nan = local_value(&f, CKPGUID_FLOAT, "NaN", &nan_word, sizeof(nan_word));
    nmo_object_id_t eq_zero = operation(&f, NMO_OP_GUID_EQUAL, pos, neg, CKPGUID_BOOL);
    nmo_object_id_t ne_zero = operation(&f, NMO_OP_GUID_NOT_EQUAL, pos, neg, CKPGUID_BOOL);
    nmo_object_id_t eq_nan = operation(&f, NMO_OP_GUID_EQUAL, nan, nan, CKPGUID_BOOL);
    ASSERT_TRUE(pos && neg && nan && eq_zero && ne_zero && eq_nan);
    nmo_object_id_t first = identity_of(&f, eq_zero, CKPGUID_BOOL, f.script_in);
    ASSERT_TRUE(first != 0);
    nmo_object_id_t second = identity_of(&f, ne_zero, CKPGUID_BOOL, BLOCK_OUT(&f, first, 0));
    ASSERT_TRUE(second != 0);
    ASSERT_TRUE(identity_of(&f, eq_nan, CKPGUID_BOOL, BLOCK_OUT(&f, second, 0)) != 0);
    fixture_commit(&f, NULL);

    const uint32_t old = UINT32_C(0xffffff00);
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, eq_zero, &old, sizeof(old)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, ne_zero, &old, sizeof(old)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, eq_nan, &old, sizeof(old)));
    run_frame(&f, 16.0f);

    uint32_t value;
    read_value(&f, eq_zero, &value, sizeof(value));
    ASSERT_EQ(0u, value);
    read_value(&f, ne_zero, &value, sizeof(value));
    ASSERT_EQ(1u, value);
    read_value(&f, eq_nan, &value, sizeof(value));
    ASSERT_EQ(1u, value);
    fixture_end(&f);
}

TEST(engine_operations, unbound_function_copies_first_input_without_updating_second)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t first = local_float(&f, CKPGUID_FLOAT, "First", 37.0f);
    nmo_object_id_t speed = local_float(&f, CKPGUID_FLOAT, "Speed", 100.0f);
    nmo_object_id_t second = operation(&f, NMO_OP_GUID_PER_SECOND, speed, 0, CKPGUID_FLOAT);
    ASSERT_TRUE(first && speed && second);
    nmo_object_id_t op = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, NMO_OP_GUID_ADD, first, second, 0, &op));
    nmo_parameteroperation_state_t *state = fixture_state(&f, op);
    ASSERT_NOT_NULL(state);
    state->operation_guid = NMO_GUID(0x701cca10, 0x399eada1);
    nmo_object_id_t read = identity_of(&f, nmo_parameteroperation_out_id(state), CKPGUID_FLOAT, f.script_in);
    ASSERT_TRUE(read != 0);
    fixture_commit(&f, NULL);
    const float sentinel = 71.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, second, &sentinel, sizeof(sentinel)));

    run_frame(&f, 20.0f);
    float value = 0;
    read_value(&f, BLOCK_POUT(&f, read, 0), &value, sizeof(value));
    ASSERT_FLOAT_EQ(37.0f, value, 1e-6f);
    float cached = 0;
    read_value(&f, second, &cached, sizeof(cached));
    ASSERT_FLOAT_EQ(sentinel, cached, 1e-6f);
    fixture_end(&f);
}

TEST(engine_operations, per_second_scales_by_the_frame_delta)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t speed = local_float(&f, CKPGUID_FLOAT, "Speed", 100.0f);
    const float velocity[3] = {10.0f, 20.0f, 30.0f};
    nmo_object_id_t motion = local_value(&f, CKPGUID_VECTOR, "Motion", velocity, sizeof(velocity));
    ASSERT_TRUE(speed != 0 && motion != 0);
    nmo_object_id_t per_frame = operation(&f, NMO_OP_GUID_PER_SECOND, speed, 0, CKPGUID_FLOAT);
    nmo_object_id_t step = operation(&f, NMO_OP_GUID_PER_SECOND, motion, 0, CKPGUID_VECTOR);
    ASSERT_TRUE(per_frame != 0 && step != 0);
    nmo_object_id_t read_speed = identity_of(&f, per_frame, CKPGUID_FLOAT, f.script_in);
    ASSERT_TRUE(read_speed != 0);
    nmo_object_id_t read_motion =
        identity_of(&f, step, CKPGUID_VECTOR, BLOCK_OUT(&f, read_speed, 0));
    ASSERT_TRUE(read_motion != 0);
    fixture_commit(&f, NULL);

    run_frame(&f, 20.0f);
    /* 100 per second over 20 ms; the plugin's vector version scales by a tenth of that */
    float value = 0.0f;
    read_value(&f, BLOCK_POUT(&f, read_speed, 0), &value, sizeof(value));
    ASSERT_FLOAT_EQ(2.0f, value, 1e-6f);
    float scaled[3] = {0, 0, 0};
    read_value(&f, BLOCK_POUT(&f, read_motion, 0), scaled, sizeof(scaled));
    ASSERT_FLOAT_EQ(0.02f, scaled[0], 1e-6f);
    ASSERT_FLOAT_EQ(0.04f, scaled[1], 1e-6f);
    ASSERT_FLOAT_EQ(0.06f, scaled[2], 1e-6f);
    fixture_end(&f);
}

typedef struct random_run {
    int32_t whole;
    float real;
    uint32_t flag;
    float color[4];
} random_run_t;

/* One engine's Random values of a frame */
static void random_frame(random_run_t *out)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t low = local_int(&f, "Low", 5), high = local_int(&f, "High", 7);
    nmo_object_id_t from = local_float(&f, CKPGUID_FLOAT, "From", 1.0f);
    nmo_object_id_t to = local_float(&f, CKPGUID_FLOAT, "To", 2.0f);
    ASSERT_TRUE(low != 0 && high != 0 && from != 0 && to != 0);
    nmo_object_id_t whole = operation(&f, NMO_OP_GUID_RANDOM, low, high, CKPGUID_INT);
    nmo_object_id_t real = operation(&f, NMO_OP_GUID_RANDOM, from, to, CKPGUID_FLOAT);
    nmo_object_id_t flag = operation(&f, NMO_OP_GUID_RANDOM, 0, 0, CKPGUID_BOOL);
    nmo_object_id_t color = operation(&f, NMO_OP_GUID_RANDOM, 0, 0, CKPGUID_COLOR);
    ASSERT_TRUE(whole != 0 && real != 0 && flag != 0 && color != 0);
    nmo_object_id_t read_whole = identity_of(&f, whole, CKPGUID_INT, f.script_in);
    nmo_object_id_t read_real = identity_of(&f, real, CKPGUID_FLOAT, BLOCK_OUT(&f, read_whole, 0));
    nmo_object_id_t read_flag = identity_of(&f, flag, CKPGUID_BOOL, BLOCK_OUT(&f, read_real, 0));
    nmo_object_id_t read_color = identity_of(&f, color, CKPGUID_COLOR, BLOCK_OUT(&f, read_flag, 0));
    ASSERT_TRUE(read_whole != 0 && read_real != 0 && read_flag != 0 && read_color != 0);
    fixture_commit(&f, NULL);

    run_frame(&f, 16.0f);
    read_value(&f, BLOCK_POUT(&f, read_whole, 0), &out->whole, sizeof(out->whole));
    read_value(&f, BLOCK_POUT(&f, read_real, 0), &out->real, sizeof(out->real));
    read_value(&f, BLOCK_POUT(&f, read_flag, 0), &out->flag, sizeof(out->flag));
    read_value(&f, BLOCK_POUT(&f, read_color, 0), out->color, sizeof(out->color));
    fixture_end(&f);
}

TEST(engine_operations, random_stays_in_its_bounds_and_repeats_with_the_seed)
{
    random_run_t first, second;
    memset(&first, 0, sizeof(first));
    memset(&second, 0xff, sizeof(second));
    random_frame(&first);
    random_frame(&second);
    /* Between the bounds, the integer ones inclusive; the color is opaque */
    ASSERT_TRUE(first.whole >= 5 && first.whole <= 7);
    ASSERT_TRUE(first.real >= 1.0f && first.real < 2.0f);
    ASSERT_TRUE(first.flag == 0u || first.flag == 1u);
    for (int i = 0; i < 3; i++) {
        ASSERT_TRUE(first.color[i] >= 0.0f && first.color[i] < 1.0f);
    }
    ASSERT_FLOAT_EQ(1.0f, first.color[3], 0.0f);
    /* The engine's random sequence, seeded the same, gives the same values */
    ASSERT_EQ(0, memcmp(&first, &second, sizeof(first)));
}

TEST(engine_operations, derived_types_find_the_float_functions)
{
    engine_fixture_t f;
    fixture_begin(&f);
    /* Square Root is registered for Float; an Angle operand finds it through its base type */
    nmo_object_id_t square = local_float(&f, CKPGUID_ANGLE, "Square", 9.0f);
    ASSERT_TRUE(square != 0);
    nmo_object_id_t root = operation(&f, NMO_OP_GUID_SQRT, square, 0, CKPGUID_ANGLE);
    ASSERT_TRUE(root != 0);
    nmo_object_id_t read_root = identity_of(&f, root, CKPGUID_ANGLE, f.script_in);
    ASSERT_TRUE(read_root != 0);
    fixture_commit(&f, NULL);

    run_frame(&f, 16.0f);
    float value = 0.0f;
    read_value(&f, BLOCK_POUT(&f, read_root, 0), &value, sizeof(value));
    ASSERT_FLOAT_EQ(3.0f, value, 0.0f);
    fixture_end(&f);
}

/* The engine ID an Identity block's output holds */
static uint32_t read_id(engine_fixture_t *f, nmo_object_id_t identity)
{
    uint32_t id = 0xFFFFFFFFu;
    read_value(f, BLOCK_POUT(f, identity, 0), &id, sizeof(id));
    return id;
}

static nmo_status_t sample_no_inputs(const void *a, const nmo_type_descriptor_t *ta,
                                     const void *b, const nmo_type_descriptor_t *tb,
                                     void *out, const nmo_type_descriptor_t *type, void *user)
{
    if (a || b || ta || tb || !nmo_guid_equals(type->guid, CKPGUID_INT))
        return NMO_ERR_INVALID_ARGUMENT;
    int32_t value = ++*(int32_t *)user;
    memcpy(out, &value, sizeof(value));
    return NMO_OK;
}

static nmo_status_t install_no_inputs(nmo_type_registry_t *types, nmo_operation_registry_t *ops, void *user)
{
    const nmo_operation_desc_t desc = {
        .operation_guid = NMO_GUID(0x70423876, 0x99da1a30), .name = "Sample",
        .p1_type_guid = CKPGUID_NONE, .flags = NMO_OP_UNARY, .result_type_guid = CKPGUID_INT,
        .function = sample_no_inputs, .user_data = user
    };
    return nmo_operation_registry_register(ops, &desc, types);
}

TEST(engine_operations, plugin_no_inputs_runs_per_demand)
{
    for (int vm = 0; vm < 2; ++vm) {
        int32_t calls = 0;
        engine_fixture_t f = {0};
        f.ctx = nmo_context_create_with_catalog(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR},
                                                install_no_inputs, &calls);
        ASSERT_NOT_NULL(f.ctx);
        f.document = nmo_document_create(f.ctx, NULL);
        ASSERT_NOT_NULL(f.document);
        f.repo = nmo_document_internal_repository(f.document);
        f.owner_id = fixture_create(&f, NMO_CID_3DENTITY, "Owner");
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        nmo_object_id_t out = operation(&f, NMO_GUID(0x70423876, 0x99da1a30), 0, 0, CKPGUID_INT);
        ASSERT_TRUE(out != 0);
        nmo_object_id_t first = identity_of(&f, out, CKPGUID_INT, f.script_in);
        ASSERT_TRUE(first != 0);
        ASSERT_TRUE(identity_of(&f, out, CKPGUID_INT, BLOCK_OUT(&f, first, 0)) != 0);
        nmo_engine_options_t options = nmo_engine_options_default();
        if (!vm) options.exec_flags |= NMO_ENGINE_EXEC_DISABLE_VM;
        fixture_commit(&f, &options);
        ASSERT_EQ(0, calls);
        run_frame(&f, 16);
        int32_t result = 0;
        read_value(&f, out, &result, sizeof(result));
        ASSERT_EQ(2, calls);
        ASSERT_EQ(2, result);
        fixture_end(&f);
    }
}

TEST(engine_operations, render_context_and_mouse_getters)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const int32_t yes = 1;
    nmo_object_id_t absolute = local_value(&f, CKPGUID_BOOL, "Absolute", &yes, sizeof(yes));
    ASSERT_TRUE(absolute != 0);
    nmo_object_id_t width = operation(&f, OP_GET_WIDTH, 0, 0, CKPGUID_INT);
    nmo_object_id_t view = operation(&f, OP_GET_VIEW_RECT, 0, 0, CKPGUID_RECT);
    nmo_object_id_t mouse_x = operation(&f, OP_GET_MOUSE_X, 0, 0, CKPGUID_INT);
    nmo_object_id_t clamped = operation(&f, OP_GET_MOUSE_POSITION, absolute, 0, CKPGUID_2DVECTOR);
    ASSERT_TRUE(width != 0 && view != 0 && mouse_x != 0 && clamped != 0);
    nmo_object_id_t read_width = identity_of(&f, width, CKPGUID_INT, f.script_in);
    nmo_object_id_t read_view = identity_of(&f, view, CKPGUID_RECT, BLOCK_OUT(&f, read_width, 0));
    nmo_object_id_t read_x = identity_of(&f, mouse_x, CKPGUID_INT, BLOCK_OUT(&f, read_view, 0));
    nmo_object_id_t read_clamped = identity_of(&f, clamped, CKPGUID_2DVECTOR, BLOCK_OUT(&f, read_x, 0));
    ASSERT_TRUE(read_width != 0 && read_view != 0 && read_x != 0 && read_clamped != 0);
    fixture_commit(&f, NULL);
    /* Off the window to the left and below it */
    nmo_engine_set_mouse_position(f.engine, -5.5f, 700.0f);

    run_frame(&f, 16.0f);
    /* This graph runs without a player render context. */
    ASSERT_EQ(0u, read_id(&f, read_width));
    float rect[4] = {1, 1, 1, 1};
    read_value(&f, BLOCK_POUT(&f, read_view, 0), rect, sizeof(rect));
    ASSERT_FLOAT_EQ(0.0f, rect[0], 0.0f);
    ASSERT_FLOAT_EQ(0.0f, rect[1], 0.0f);
    ASSERT_FLOAT_EQ(640.0f, rect[2], 0.0f);
    ASSERT_FLOAT_EQ(480.0f, rect[3], 0.0f);
    ASSERT_EQ((uint32_t)-5, read_id(&f, read_x));
    float position[2] = {1, 1};
    read_value(&f, BLOCK_POUT(&f, read_clamped, 0), position, sizeof(position));
    ASSERT_FLOAT_EQ(0.0f, position[0], 0.0f);
    ASSERT_FLOAT_EQ(479.0f, position[1], 0.0f);
    fixture_end(&f);
}

/* A local parameter of the script of object type `type`; its object is set in the engine */
static nmo_object_id_t local_object(engine_fixture_t *f, const char *name, nmo_guid_t type)
{
    nmo_object_id_t param = 0;
    return nmo_script_edit_add_parameter(f->tx, f->script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, type,
                                         name, &param) == NMO_OK
               ? param
               : 0;
}

TEST(engine_operations, object_class_group_and_collection_getters)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t other = fixture_create(&f, NMO_CID_3DENTITY, "Other");
    nmo_object_id_t group = fixture_create(&f, NMO_CID_GROUP, "Group");
    nmo_group_state_t *state = (nmo_group_state_t *)fixture_state(&f, group);
    ASSERT_TRUE(other != 0 && state != NULL);
    nmo_ref_t *members = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&state->object_ids, 2u, (void **)&members));
    members[0] = nmo_ref_from_id(f.owner_id);
    members[1] = nmo_ref_from_id(other);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t object = local_object(&f, "Object", CKPGUID_3DENTITY);
    nmo_object_id_t owner = local_object(&f, "Owner", CKPGUID_3DENTITY);
    nmo_object_id_t in_group = local_object(&f, "Group", CKPGUID_GROUP);
    nmo_object_id_t collection = local_object(&f, "Collection", CKPGUID_OBJECTARRAY);
    ASSERT_TRUE(object != 0 && owner != 0 && in_group != 0 && collection != 0);
    nmo_object_id_t derived = operation(&f, OP_IS_DERIVED_FROM, object, owner, CKPGUID_BOOL);
    nmo_object_id_t as_entity = operation(&f, OP_DYNAMIC_CAST, object, 0, CKPGUID_3DENTITY);
    nmo_object_id_t as_camera = operation(&f, OP_DYNAMIC_CAST, object, 0, CKPGUID_CAMERA);
    nmo_object_id_t group_type = operation(&f, OP_GET_GROUP_TYPE, in_group, 0, CKPGUID_CLASSID);
    nmo_object_id_t same = operation(&f, OP_IS_CONTENT_EQUAL, in_group, in_group, CKPGUID_BOOL);
    nmo_object_id_t in = operation(&f, OP_IS_IN, collection, owner, CKPGUID_BOOL);
    ASSERT_TRUE(derived != 0 && as_entity != 0 && as_camera != 0 && group_type != 0 && same != 0 && in != 0);
    nmo_object_id_t read_derived = identity_of(&f, derived, CKPGUID_BOOL, f.script_in);
    nmo_object_id_t read_entity = identity_of(&f, as_entity, CKPGUID_3DENTITY, BLOCK_OUT(&f, read_derived, 0));
    nmo_object_id_t read_camera = identity_of(&f, as_camera, CKPGUID_CAMERA, BLOCK_OUT(&f, read_entity, 0));
    nmo_object_id_t read_type = identity_of(&f, group_type, CKPGUID_CLASSID, BLOCK_OUT(&f, read_camera, 0));
    nmo_object_id_t read_same = identity_of(&f, same, CKPGUID_BOOL, BLOCK_OUT(&f, read_type, 0));
    nmo_object_id_t read_in = identity_of(&f, in, CKPGUID_BOOL, BLOCK_OUT(&f, read_same, 0));
    ASSERT_TRUE(read_derived != 0 && read_entity != 0 && read_camera != 0 && read_type != 0 &&
                read_same != 0 && read_in != 0);
    fixture_commit(&f, NULL);
    const uint32_t ids[3] = {(uint32_t)other, (uint32_t)f.owner_id, (uint32_t)group};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, object, &ids[0], sizeof(ids[0])));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, owner, &ids[1], sizeof(ids[1])));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, in_group, &ids[2], sizeof(ids[2])));
    /* The collection holds the other entity and the owner */
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, collection, ids, 2u * sizeof(ids[0])));

    run_frame(&f, 16.0f);
    ASSERT_EQ(1u, read_id(&f, read_derived));
    ASSERT_EQ((uint32_t)other, read_id(&f, read_entity));
    ASSERT_EQ(0u, read_id(&f, read_camera));
    ASSERT_EQ((uint32_t)NMO_CID_3DENTITY, read_id(&f, read_type));
    ASSERT_EQ(1u, read_id(&f, read_same));
    ASSERT_EQ(1u, read_id(&f, read_in));
    fixture_end(&f);
}

TEST(engine_operations, box_and_rectangle_getters)
{
    engine_fixture_t f;
    fixture_begin(&f);
    /* A VxBbox is its maximum then its minimum */
    const float box[6] = {4.0f, 6.0f, 8.0f, 0.0f, 2.0f, 4.0f};
    const float inside[3] = {1.0f, 3.0f, 5.0f}, outside[3] = {5.0f, 3.0f, 5.0f};
    const float rect[4] = {10.0f, 20.0f, 30.0f, 60.0f};
    nmo_object_id_t b = local_value(&f, CKPGUID_BOX, "Box", box, sizeof(box));
    nmo_object_id_t in = local_value(&f, CKPGUID_VECTOR, "Inside", inside, sizeof(inside));
    nmo_object_id_t out = local_value(&f, CKPGUID_VECTOR, "Outside", outside, sizeof(outside));
    nmo_object_id_t r = local_value(&f, CKPGUID_RECT, "Rect", rect, sizeof(rect));
    ASSERT_TRUE(b != 0 && in != 0 && out != 0 && r != 0);
    nmo_object_id_t hit = operation(&f, OP_IS_COLLISION, b, in, CKPGUID_BOOL);
    nmo_object_id_t miss = operation(&f, OP_IS_COLLISION, b, out, CKPGUID_BOOL);
    nmo_object_id_t center = operation(&f, OP_GET_GEOMETRIC_CENTER, b, 0, CKPGUID_VECTOR);
    nmo_object_id_t size = operation(&f, OP_GET_SIZE, r, 0, CKPGUID_2DVECTOR);
    nmo_object_id_t middle = operation(&f, OP_GET_GEOMETRIC_CENTER, r, 0, CKPGUID_2DVECTOR);
    ASSERT_TRUE(hit != 0 && miss != 0 && center != 0 && size != 0 && middle != 0);
    nmo_object_id_t read_hit = identity_of(&f, hit, CKPGUID_BOOL, f.script_in);
    nmo_object_id_t read_miss = identity_of(&f, miss, CKPGUID_BOOL, BLOCK_OUT(&f, read_hit, 0));
    nmo_object_id_t read_center = identity_of(&f, center, CKPGUID_VECTOR, BLOCK_OUT(&f, read_miss, 0));
    nmo_object_id_t read_size = identity_of(&f, size, CKPGUID_2DVECTOR, BLOCK_OUT(&f, read_center, 0));
    nmo_object_id_t read_middle = identity_of(&f, middle, CKPGUID_2DVECTOR, BLOCK_OUT(&f, read_size, 0));
    ASSERT_TRUE(read_hit != 0 && read_miss != 0 && read_center != 0 && read_size != 0 && read_middle != 0);
    fixture_commit(&f, NULL);

    run_frame(&f, 16.0f);
    ASSERT_EQ(1u, read_id(&f, read_hit));
    ASSERT_EQ(0u, read_id(&f, read_miss));
    float v[3] = {0, 0, 0};
    read_value(&f, BLOCK_POUT(&f, read_center, 0), v, sizeof(v));
    ASSERT_FLOAT_EQ(2.0f, v[0], 0.0f);
    ASSERT_FLOAT_EQ(4.0f, v[1], 0.0f);
    ASSERT_FLOAT_EQ(6.0f, v[2], 0.0f);
    read_value(&f, BLOCK_POUT(&f, read_size, 0), v, 2u * sizeof(v[0]));
    ASSERT_FLOAT_EQ(20.0f, v[0], 0.0f);
    ASSERT_FLOAT_EQ(40.0f, v[1], 0.0f);
    read_value(&f, BLOCK_POUT(&f, read_middle, 0), v, 2u * sizeof(v[0]));
    ASSERT_FLOAT_EQ(20.0f, v[0], 0.0f);
    ASSERT_FLOAT_EQ(40.0f, v[1], 0.0f);
    fixture_end(&f);
}

/* An open curve of three TCB points along x, two apart */
TEST(engine_operations, curve_getters)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t path = fixture_create(&f, NMO_CID_CURVE, "Path");
    nmo_curve_state_t *curve = (nmo_curve_state_t *)fixture_state(&f, path);
    ASSERT_TRUE(curve != NULL);
    curve->opened = 1;
    curve->control_point_count = 3u;
    curve->control_point_ids = nmo_arena_alloc(nmo_document_internal_arena(f.document), 3u * sizeof(nmo_ref_t),
                                               _Alignof(nmo_ref_t));
    ASSERT_TRUE(curve->control_point_ids != NULL);
    nmo_object_id_t points[3];
    for (size_t i = 0; i < 3; i++) {
        points[i] = fixture_create(&f, NMO_CID_CURVEPOINT, "Point");
        nmo_curvepoint_state_t *p = (nmo_curvepoint_state_t *)fixture_state(&f, points[i]);
        ASSERT_TRUE(p != NULL);
        p->base.parent = nmo_ref_from_id(path);
        p->base.has_entityndata_chunk = 1;
        p->curve = nmo_ref_from_id(path);
        nmo_curvepoint_set_position(p, 2.0f * (float)i, 0.0f, 0.0f);
        curve->control_point_ids[i] = nmo_ref_from_id(points[i]);
    }
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t on_curve = local_object(&f, "Curve", CKPGUID_CURVE);
    nmo_object_id_t half = local_float(&f, CKPGUID_FLOAT, "Half", 0.5f);
    const int32_t one = 1;
    nmo_object_id_t index = local_value(&f, CKPGUID_INT, "Index", &one, sizeof(one));
    ASSERT_TRUE(on_curve != 0 && half != 0 && index != 0);
    nmo_object_id_t point = operation(&f, OP_GET_CURVE_POINT, on_curve, index, CKPGUID_CURVEPOINT);
    nmo_object_id_t position = operation(&f, OP_GET_CURVE_POSITION, half, on_curve, CKPGUID_VECTOR);
    nmo_object_id_t tangent = operation(&f, OP_GET_CURVE_TANGENT, half, on_curve, CKPGUID_VECTOR);
    nmo_object_id_t outgoing = operation(&f, OP_GET_OUT_TANGENT, point, 0, CKPGUID_VECTOR);
    ASSERT_TRUE(point != 0 && position != 0 && tangent != 0 && outgoing != 0);
    nmo_object_id_t read_point = identity_of(&f, point, CKPGUID_CURVEPOINT, f.script_in);
    nmo_object_id_t read_position = identity_of(&f, position, CKPGUID_VECTOR, BLOCK_OUT(&f, read_point, 0));
    nmo_object_id_t read_tangent = identity_of(&f, tangent, CKPGUID_VECTOR, BLOCK_OUT(&f, read_position, 0));
    nmo_object_id_t read_outgoing = identity_of(&f, outgoing, CKPGUID_VECTOR, BLOCK_OUT(&f, read_tangent, 0));
    ASSERT_TRUE(read_point != 0 && read_position != 0 && read_tangent != 0 && read_outgoing != 0);
    fixture_commit(&f, NULL);
    const uint32_t id = (uint32_t)path;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, on_curve, &id, sizeof(id)));

    run_frame(&f, 16.0f);
    ASSERT_EQ((uint32_t)points[1], read_id(&f, read_point));
    float v[3] = {0, 0, 0};
    read_value(&f, BLOCK_POUT(&f, read_position, 0), v, sizeof(v));
    ASSERT_FLOAT_EQ(2.0f, v[0], 1e-4f);
    ASSERT_FLOAT_EQ(0.0f, v[1], 1e-6f);
    /* A thousandth of the curve's length of 4, along x */
    read_value(&f, BLOCK_POUT(&f, read_tangent, 0), v, sizeof(v));
    ASSERT_FLOAT_EQ(0.004f, v[0], 1e-4f);
    ASSERT_FLOAT_EQ(0.0f, v[1], 1e-6f);
    /* The middle point's TCB out tangent: half the way from the previous to the next point */
    read_value(&f, BLOCK_POUT(&f, read_outgoing, 0), v, sizeof(v));
    ASSERT_FLOAT_EQ(2.0f, v[0], 1e-5f);
    ASSERT_FLOAT_EQ(0.0f, v[1], 1e-6f);
    ASSERT_FLOAT_EQ(0.0f, v[2], 1e-6f);
    fixture_end(&f);
}

/* An Identity per output, each activated after the one before; the last one's ID */
static nmo_object_id_t read_chain(engine_fixture_t *f, const nmo_object_id_t *outputs,
                                  const nmo_guid_t *types, nmo_object_id_t *identities, size_t count)
{
    nmo_object_id_t after = f->script_in;
    for (size_t i = 0; i < count; i++) {
        identities[i] = identity_of(f, outputs[i], types[i], after);
        if (identities[i] == 0) {
            return 0;
        }
        after = BLOCK_OUT(f, identities[i], 0);
    }
    return identities[count - 1];
}

TEST(engine_operations, plugin_value_operations_on_mixed_and_compound_types)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const nmo_guid_t add = NMO_GUID(0x33cc6b49, 0x3589282b), div = NMO_GUID(0x748c3502, 0x0fea0cf1);
    const nmo_guid_t and_op = NMO_GUID(0x4a450980, 0x6b230426), opposite = NMO_GUID(0x599c2cb6, 0x3e7d4de8);
    const nmo_guid_t inferior = NMO_GUID(0x74a36ef4, 0x61262b24), distance = NMO_GUID(0x265c7d00, 0x5c8f1702);
    const nmo_guid_t length = NMO_GUID(0x556a69af, 0x076e3f09);
    nmo_object_id_t one_half = local_float(&f, CKPGUID_FLOAT, "OneHalf", 1.5f);
    nmo_object_id_t two = local_int(&f, "Two", 2), zero = local_int(&f, "Zero", 0);
    nmo_object_id_t six = local_int(&f, "Six", 6), three = local_int(&f, "Three", 3);
    nmo_object_id_t almost_two = local_float(&f, CKPGUID_FLOAT, "AlmostTwo", 1.9f);
    const int32_t no = 0;
    nmo_object_id_t off = local_value(&f, CKPGUID_BOOL, "Off", &no, sizeof(no));
    const float origin[3] = {0, 0, 0}, distant[3] = {3, 4, 0};
    nmo_object_id_t a = local_value(&f, CKPGUID_VECTOR, "A", origin, sizeof(origin));
    nmo_object_id_t b = local_value(&f, CKPGUID_VECTOR, "B", distant, sizeof(distant));
    const float bright[4] = {0.6f, 0.2f, 0.9f, 1.0f};
    nmo_object_id_t color = local_value(&f, CKPGUID_COLOR, "Color", bright, sizeof(bright));
    nmo_object_id_t curve = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_2DCURVE, "Curve", &curve));
    ASSERT_TRUE(one_half && two && zero && six && three && almost_two && off && a && b && color);
    const nmo_object_id_t outputs[] = {
        operation(&f, add, one_half, two, CKPGUID_FLOAT),      /* CKFloatAddFloatInt */
        operation(&f, add, two, almost_two, CKPGUID_INT),      /* CKIntAddIntFloat: 2 + (int)1.9 */
        operation(&f, and_op, six, three, CKPGUID_INT),        /* CKIntAndIntInt */
        operation(&f, opposite, off, 0, CKPGUID_BOOL),         /* CKBoolNotBool */
        operation(&f, inferior, one_half, two, CKPGUID_BOOL),  /* CKBoolInfFloatInt */
        operation(&f, div, one_half, zero, CKPGUID_FLOAT),     /* divides by one instead */
        operation(&f, distance, a, b, CKPGUID_FLOAT),          /* CKFloatGetDistanceVector */
        operation(&f, add, color, color, CKPGUID_COLOR),       /* CKColorAddColorColor: capped */
        operation(&f, length, curve, 0, CKPGUID_FLOAT),        /* CKFloatGetLength2dCurve */
    };
    const nmo_guid_t types[] = {CKPGUID_FLOAT, CKPGUID_INT, CKPGUID_INT, CKPGUID_BOOL, CKPGUID_BOOL,
                                CKPGUID_FLOAT, CKPGUID_FLOAT, CKPGUID_COLOR, CKPGUID_FLOAT};
    const size_t count = sizeof(types) / sizeof(types[0]);
    for (size_t i = 0; i < count; i++) {
        ASSERT_TRUE(outputs[i] != 0);
    }
    nmo_object_id_t reads[sizeof(types) / sizeof(types[0])];
    ASSERT_TRUE(read_chain(&f, outputs, types, reads, count) != 0);
    fixture_commit(&f, NULL);

    run_frame(&f, 16.0f);
    float value = 0.0f;
    int32_t integer = 0;
    read_value(&f, BLOCK_POUT(&f, reads[0], 0), &value, sizeof(value));
    ASSERT_FLOAT_EQ(3.5f, value, 0.0f);
    read_value(&f, BLOCK_POUT(&f, reads[1], 0), &integer, sizeof(integer));
    ASSERT_EQ(3, integer);
    read_value(&f, BLOCK_POUT(&f, reads[2], 0), &integer, sizeof(integer));
    ASSERT_EQ(2, integer);
    read_value(&f, BLOCK_POUT(&f, reads[3], 0), &integer, sizeof(integer));
    ASSERT_EQ(1, integer);
    read_value(&f, BLOCK_POUT(&f, reads[4], 0), &integer, sizeof(integer));
    ASSERT_EQ(1, integer);
    read_value(&f, BLOCK_POUT(&f, reads[5], 0), &value, sizeof(value));
    ASSERT_FLOAT_EQ(1.5f, value, 0.0f);
    read_value(&f, BLOCK_POUT(&f, reads[6], 0), &value, sizeof(value));
    ASSERT_FLOAT_EQ(5.0f, value, 1e-6f);
    float sum[4] = {0, 0, 0, 0};
    read_value(&f, BLOCK_POUT(&f, reads[7], 0), sum, sizeof(sum));
    ASSERT_FLOAT_EQ(1.0f, sum[0], 0.0f);
    ASSERT_FLOAT_EQ(0.4f, sum[1], 1e-6f);
    ASSERT_FLOAT_EQ(1.0f, sum[2], 0.0f);
    ASSERT_FLOAT_EQ(1.0f, sum[3], 0.0f);
    /* The default curve from (0, 0) to (1, 1): at least the straight line's length */
    read_value(&f, BLOCK_POUT(&f, reads[8], 0), &value, sizeof(value));
    ASSERT_TRUE(value >= 1.4142f && value < 1.6f);
    fixture_end(&f);
}

TEST(engine_operations, grids_layer_by_name)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const nmo_guid_t by_name = NMO_GUID(0x470c4e6c, 0x144748b6);
    nmo_object_id_t known = local_value(&f, CKPGUID_STRING, "Known", "Nothing", 8);
    nmo_object_id_t unknown = local_value(&f, CKPGUID_STRING, "Unknown", "Nothing", 8);
    ASSERT_TRUE(known != 0 && unknown != 0);
    const nmo_object_id_t outputs[] = {operation(&f, by_name, known, 0, CKPGUID_LAYERTYPE),
                                       operation(&f, by_name, unknown, 0, CKPGUID_LAYERTYPE)};
    const nmo_guid_t types[] = {CKPGUID_LAYERTYPE, CKPGUID_LAYERTYPE};
    nmo_object_id_t reads[2];
    ASSERT_TRUE(outputs[0] != 0 && outputs[1] != 0);
    ASSERT_TRUE(read_chain(&f, outputs, types, reads, 2) != 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, known, "- default -", 12));

    run_frame(&f, 16.0f);
    int32_t type = -1;
    read_value(&f, BLOCK_POUT(&f, reads[0], 0), &type, sizeof(type));
    ASSERT_EQ(1, type);
    read_value(&f, BLOCK_POUT(&f, reads[1], 0), &type, sizeof(type));
    ASSERT_EQ(0, type);
    fixture_end(&f);
}

static void vm_compare_readers(engine_fixture_t pair[2])
{
    nmo_engine_vm_frame_t frame[2];
    for (int i = 0; i < 2; ++i) {
        nmo_engine_options_t o = nmo_engine_options_default();
        o.exec_flags = NMO_ENGINE_EXEC_VERIFY_VM | (i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
        fixture_commit(&pair[i], &o);
        run_frame(&pair[i], 16);
        ASSERT_TRUE(nmo_engine_vm_frame(pair[i].engine, &frame[i]));
    }
    ASSERT_TRUE(frame[0].graphs > 0 && frame[0].inline_calls > 0);
    ASSERT_EQ(0u, frame[1].graphs);
    ASSERT_TRUE(frame[0].size > 0);
    ASSERT_EQ(frame[1].size, frame[0].size);
    ASSERT_EQ(0, memcmp(frame[0].bytes, frame[1].bytes, frame[0].size));
}

TEST(engine_operations, vm_order_feedback_short_circuit_and_repeated_demand)
{
    engine_fixture_t pair[2];
    nmo_object_id_t accumulator = 0;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
        const nmo_guid_t ops[] = {NMO_OP_GUID_MIN, NMO_OP_GUID_MAX, NMO_OP_GUID_DIVIDE,
                                   NMO_GUID(0x30547441, 0x611f682c), NMO_OP_GUID_LESS};
        for (int j = 0; j < 2; ++j) {
            nmo_guid_t type = j ? CKPGUID_FLOAT : CKPGUID_INT;
            for (unsigned k = 0; k < 5; ++k) {
                if (!j && k == 3) continue;
                nmo_object_id_t a = j ? local_float(f, type, "Left", 3) : local_int(f, "Left", 3);
                nmo_object_id_t b = j ? local_float(f, type, "Right", 7) : local_int(f, "Right", 7);
                nmo_object_id_t c = j ? local_float(f, type, "Step", 1) : local_int(f, "Step", 1);
                nmo_object_id_t left = operation(f, NMO_OP_GUID_ADD, a, c, type);
                nmo_object_id_t right = operation(f, NMO_OP_GUID_ADD, b, c, type);
                ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f->tx, left, b));
                ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f->tx, right, a));
                nmo_guid_t dest = k == 4 ? CKPGUID_BOOL : type;
                nmo_object_id_t root = operation(f, ops[k], left, right, dest);
                ASSERT_TRUE(identity_of(f, root, dest, f->script_in) != 0);
            }
        }
        for (unsigned k = 0; k < 4; ++k) {
            uint32_t value = 0x100u | (k & 1), truth = 1;
            nmo_object_id_t a = local_value(f, CKPGUID_BOOL, "Gate", &value, sizeof(value));
            nmo_object_id_t b = local_value(f, CKPGUID_BOOL, "One", &truth, sizeof(truth));
            nmo_object_id_t rhs = operation(f, NMO_OP_GUID_EQUAL, b, b, CKPGUID_BOOL);
            ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f->tx, rhs, a));
            nmo_object_id_t root = operation(f, k < 2 ? NMO_OP_GUID_AND : NMO_OP_GUID_OR, a, rhs, CKPGUID_BOOL);
            ASSERT_TRUE(identity_of(f, root, CKPGUID_BOOL, f->script_in) != 0);
        }
        accumulator = local_int(f, "Accumulator", 0);
        nmo_object_id_t one = local_int(f, "One", 1);
        nmo_object_id_t incr = operation(f, NMO_OP_GUID_ADD, accumulator, one, CKPGUID_INT);
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f->tx, incr, accumulator));
        nmo_object_id_t twice = operation(f, NMO_OP_GUID_ADD, incr, incr, CKPGUID_INT);
        ASSERT_TRUE(identity_of(f, twice, CKPGUID_INT, f->script_in) != 0);
    }
    vm_compare_readers(pair);
    int32_t result = -1;
    read_value(pair, accumulator, &result, sizeof(result));
    ASSERT_EQ(2, result);
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_operations, vm_float_word_equality_includes_nan_payload_and_zero_sign)
{
    engine_fixture_t pair[2];
    nmo_object_id_t results[6];
    const uint32_t words[] = {0u, 0x80000000u, 0x7fc00001u, 0x7fc00002u};
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
        nmo_object_id_t ids[4];
        for (int j = 0; j < 4; ++j)
            ids[j] = local_value(f, CKPGUID_FLOAT, "Word", &words[j], 4);
        for (int j = 0; j < 6; ++j) {
            results[j] = operation(f, j % 2 ? NMO_OP_GUID_NOT_EQUAL : NMO_OP_GUID_EQUAL,
                                   ids[j < 2 ? 0 : 2], ids[1 + j / 2], CKPGUID_BOOL);
            ASSERT_TRUE(identity_of(f, results[j], CKPGUID_BOOL, f->script_in) != 0);
        }
    }
    vm_compare_readers(pair);
    for (int j = 0; j < 6; ++j) {
        uint32_t result = UINT32_MAX;
        read_value(pair, results[j], &result, sizeof(result));
        ASSERT_EQ((uint32_t)((j / 2 == 1) != (j % 2 != 0)), result);
    }
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_operations, vm_recursive_input_uses_running_guard)
{
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t one = local_int(&f, "One", 1);
        nmo_object_id_t op_id = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation_ex(f.tx, f.script_id, NMO_OP_GUID_ADD,
                                                           CKPGUID_INT, CKPGUID_INT, CKPGUID_INT,
                                                           one, one, 0, &op_id));
        const nmo_parameteroperation_state_t *saved = fixture_state(&f, op_id);
        nmo_object_id_t sum = nmo_parameteroperation_out_id(saved);
        nmo_parameterin_state_t *pin = fixture_state(&f, nmo_parameteroperation_in1_id(saved));
        nmo_parameterin_set_source_id(pin, sum);
        ASSERT_TRUE(identity_of(&f, sum, CKPGUID_INT, f.script_in) != 0);
        nmo_engine_options_t o = nmo_engine_options_default();
        o.fail_on = NMO_ENGINE_FAIL_OPERATION_ERROR;
        if (i) o.exec_flags = NMO_ENGINE_EXEC_DISABLE_VM;
        fixture_commit(&f, &o);
        int32_t idx = eng_map_get(&f.engine->param_map, sum);
        eng_param_t *params = f.engine->params.data;
        eng_operation_t *op = &NMO_ARRAY_DATA(eng_operation_t, &f.engine->operations)[params[idx].operation];
        ASSERT_EQ(idx, params[op->in1].source);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_engine_step(f.engine, 16));
        ASSERT_FALSE(op->running);
        nmo_engine_event_t event;
        ASSERT_TRUE(nmo_engine_failure(f.engine, &event));
        ASSERT_EQ(NMO_ENGINE_EVENT_OPERATION, event.kind);
        ASSERT_EQ(NMO_ERR_INVALID_STATE, event.result);
        ASSERT_EQ(0u, f.engine->vm_host->inline_calls);
        if (!i) ASSERT_TRUE(f.engine->vm_host->graphs > 0);
        fixture_end(&f);
    }
}

TEST(engine_operations, vm_bounds_repeated_short_circuit_inputs)
{
    engine_fixture_t pair[2];
    nmo_engine_vm_frame_t frame[2];
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = &pair[i];
        fixture_begin(f);
        uint32_t zero = 0;
        nmo_object_id_t p = local_value(f, CKPGUID_BOOL, "Off", &zero, sizeof(zero));
        for (unsigned depth = 0; depth < 12; ++depth) {
            p = operation(f, NMO_OP_GUID_AND, p, p, CKPGUID_BOOL);
            ASSERT_TRUE(p != 0);
        }
        ASSERT_TRUE(identity_of(f, p, CKPGUID_BOOL, f->script_in) != 0);
        nmo_engine_options_t opts = nmo_engine_options_default();
        opts.exec_flags = NMO_ENGINE_EXEC_VERIFY_VM | (i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
        fixture_commit(f, &opts);
        run_frame(f, 16);
        ASSERT_TRUE(nmo_engine_vm_frame(f->engine, &frame[i]));
    }
    nmo_engine_t *e = pair[0].engine;
    eng_vm_plan_t *plan = eng_vm_compile(e, (uint32_t)eng_map_get(&e->node_map, pair[0].script_id));
    ASSERT_NOT_NULL(plan);
    ASSERT_TRUE(plan->proto.exit_pc < 32);
    ASSERT_FALSE(plan->proto.children[0].inlined);
    ASSERT_TRUE(frame[0].size > 0);
    ASSERT_EQ(frame[1].size, frame[0].size);
    ASSERT_EQ(0, memcmp(frame[0].bytes, frame[1].bytes, frame[0].size));
    fixture_end(&pair[1]);
    fixture_end(&pair[0]);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_operations, vm_bounds_repeated_short_circuit_inputs);
    REGISTER_TEST(engine_operations, custom_min_alias_keeps_its_registered_function);
    REGISTER_TEST(engine_operations, vm_recursive_input_uses_running_guard);
    REGISTER_TEST(engine_operations, vm_float_word_equality_includes_nan_payload_and_zero_sign);
    REGISTER_TEST(engine_operations, vm_order_feedback_short_circuit_and_repeated_demand);
REGISTER_TEST(engine_operations, op_block_uses_the_same_integer_modulo_as_parameter_operations);
REGISTER_TEST(engine_operations, matrix_operations_preserve_native_rounding_and_replace_singular_results);
#ifdef NMO_TEST_X87_EMULATION
REGISTER_TEST(engine_operations, x87_matrix_inverse_matches_nemo2_output_words);
#endif
    REGISTER_TEST(engine_operations, signed_int_order_captures_left_before_right_publication);
    REGISTER_TEST(engine_operations, float_order_captures_left_before_right_publication);
    REGISTER_TEST(engine_operations, bool_not_reads_low_byte_and_publishes_full_ckbool);
    REGISTER_TEST(engine_operations, mixed_order_captures_left_in_both_declarations);
    REGISTER_TEST(engine_operations, same_extrema_sample_right_at_the_registered_time);
    REGISTER_TEST(engine_operations, mixed_extrema_demand_the_winner_after_feedback);
    REGISTER_TEST(engine_operations, mixed_equality_samples_int_first_in_both_declarations);
    REGISTER_TEST(engine_operations, float_equality_compares_the_saved_word);
    REGISTER_TEST(engine_operations, float_equality_samples_both_words_after_right_publication);
    REGISTER_TEST(engine_operations, unbound_function_copies_first_input_without_updating_second);
    REGISTER_TEST(engine_operations, int_comparisons_replace_the_full_ckbool);
    REGISTER_TEST(engine_operations, bool_comparisons_capture_low_byte_truth_before_feedback);
    REGISTER_TEST(engine_operations, bool_xor_samples_left_before_right_publication);
    REGISTER_TEST(engine_operations, bool_or_keeps_left_decision_across_right_publication);
    REGISTER_TEST(engine_operations, bool_and_keeps_left_decision_across_right_publication);
    REGISTER_TEST(engine_operations, per_second_scales_by_the_frame_delta);
    REGISTER_TEST(engine_operations, random_stays_in_its_bounds_and_repeats_with_the_seed);
    REGISTER_TEST(engine_operations, derived_types_find_the_float_functions);
    REGISTER_TEST(engine_operations, plugin_no_inputs_runs_per_demand);
    REGISTER_TEST(engine_operations, render_context_and_mouse_getters);
    REGISTER_TEST(engine_operations, object_class_group_and_collection_getters);
    REGISTER_TEST(engine_operations, box_and_rectangle_getters);
    REGISTER_TEST(engine_operations, curve_getters);
    REGISTER_TEST(engine_operations, plugin_value_operations_on_mixed_and_compound_types);
    REGISTER_TEST(engine_operations, grids_layer_by_name);
TEST_MAIN_END()
