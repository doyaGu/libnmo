/**
 * @file test_type_string.c
 * @brief Unit tests for type string conversion system (Phase 6.4.4)
 *
 * Tests all type-to-string and string-to-type converters:
 * - Float (normal, scientific, special values)
 * - Int (decimal, hexadecimal)
 * - Bool (true/false/1/0)
 * - Vector (3D)
 * - Quaternion (4D)
 * - Enum (name and value)
 * - Flags (names and hex)
 * - String (with escaping)
 * - ObjectID (stub)
 */

#include "test_framework.h"
#include "type/nmo_type_string.h"
#include "type/nmo_type_system.h"
#include "type/nmo_dynamic_types.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_operations.h"
#include "type/nmo_reflection.h"
#include "core/nmo_array.h"
#include "core/nmo_arena.h"
#include "core/nmo_guid.h"
#include "core/nmo_allocator.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ============================================================================
 * Test Setup
 * ============================================================================ */

static nmo_arena_t *arena = NULL;
static nmo_type_registry_t *registry = NULL;

typedef struct metadata_fail_allocator_state {
    nmo_allocator_t base;
    size_t alloc_calls;
    size_t successful_allocations;
    size_t frees;
    size_t fail_on_call;
} metadata_fail_allocator_state_t;

static void *metadata_fail_alloc(void *user_data, size_t size, size_t alignment) {
    metadata_fail_allocator_state_t *state =
        (metadata_fail_allocator_state_t *)user_data;
    size_t call = state->alloc_calls++;
    if (call == state->fail_on_call) {
        return NULL;
    }

    void *ptr = nmo_alloc(&state->base, size, alignment);
    if (ptr) {
        state->successful_allocations++;
    }
    return ptr;
}

static void metadata_fail_free(void *user_data, void *ptr) {
    metadata_fail_allocator_state_t *state =
        (metadata_fail_allocator_state_t *)user_data;
    if (ptr) {
        state->frees++;
    }
    nmo_free(&state->base, ptr);
}

static void setup(void) {
    arena = nmo_arena_create(NULL, 65536);
    ASSERT_NE(NULL, arena);
    
    registry = nmo_type_registry_create(arena);
    ASSERT_NE(NULL, registry);
}

static void teardown(void) {
    if (registry) {
        nmo_type_registry_destroy(registry);
        registry = NULL;
    }
    if (arena) {
        nmo_arena_destroy(arena);
        arena = NULL;
    }
}

static const nmo_type_descriptor_t *test_builtin_type(nmo_guid_t guid) {
    const nmo_type_descriptor_t *type =
        nmo_type_registry_find_by_guid(registry, guid);
    if (type) {
        return type;
    }

    if (nmo_register_builtin_types(registry) != NMO_OK) {
        return NULL;
    }

    return nmo_type_registry_find_by_guid(registry, guid);
}

static nmo_status_t test_builtin_to_string(
    nmo_guid_t guid,
    const void *value,
    char *buffer,
    size_t buffer_size)
{
    const nmo_type_descriptor_t *type = test_builtin_type(guid);
    if (!type) {
        return NMO_ERR_NOT_FOUND;
    }

    return nmo_type_value_to_string(value, type, registry, buffer, buffer_size);
}

static nmo_status_t test_builtin_from_string(
    nmo_guid_t guid,
    void *value,
    const char *string)
{
    const nmo_type_descriptor_t *type = test_builtin_type(guid);
    if (!type) {
        return NMO_ERR_NOT_FOUND;
    }

    return nmo_type_value_from_string(value, type, registry, string);
}

typedef struct test_inline_array_t {
    uint32_t total;
    nmo_array_t values;
} test_inline_array_t;

static const nmo_type_field_t test_inline_array_fields[] = {
    NMO_FIELD(test_inline_array_t, total, CKPGUID_UINT32),
    NMO_FIELD_ARRAY(test_inline_array_t, values, CKPGUID_UINT32),
};

static nmo_status_t register_test_inline_array_type(const nmo_type_descriptor_t **out_type) {
    nmo_type_descriptor_t desc = {
        .guid = NMO_GUID(0xDEADBEEFu, 0x00000003u),
        .id = NMO_TYPE_ID_INVALID,
        .category = NMO_TYPE_CATEGORY_STRUCT,
        .name = "TestInlineArray",
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(test_inline_array_t),
        .alignment = (uint32_t)alignof(test_inline_array_t),
        .fields = test_inline_array_fields,
        .field_count = sizeof(test_inline_array_fields) / sizeof(test_inline_array_fields[0]),
        .creator_plugin_guid = NMO_NULL_GUID,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
    };

    nmo_status_t status = nmo_type_registry_register(registry, &desc);
    if (status != NMO_OK) {
        return status;
    }

    const nmo_type_descriptor_t *type =
        nmo_type_registry_find_by_guid(registry, desc.guid);
    if (type == NULL) {
        return NMO_ERR_NOT_FOUND;
    }

    *out_type = type;
    return NMO_OK;
}

static nmo_status_t test_base_alias_to_string(
    const void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *reg,
    char *buffer,
    size_t buffer_size,
    int depth)
{
    (void)value;
    (void)type;
    (void)reg;
    (void)depth;
    int written = snprintf(buffer, buffer_size, "base-vtable");
    if (written < 0 || (size_t)written >= buffer_size) {
        return NMO_ERR_BUFFER_OVERRUN;
    }
    return NMO_OK;
}

static nmo_status_t test_base_alias_from_string(
    void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *reg,
    const char *string)
{
    (void)type;
    (void)reg;
    if (strcmp(string, "base-vtable") != 0) {
        return NMO_ERR_INVALID_FORMAT;
    }
    *(uint32_t *)value = 99u;
    return NMO_OK;
}

static nmo_status_t test_partial_validate(
    const void *instance,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)instance;
    (void)type;
    (void)context;
    return NMO_OK;
}

static nmo_status_t test_default_create(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)instance;
    (void)type;
    (void)context;
    return NMO_OK;
}

static uint32_t test_default_hash(const void *instance)
{
    (void)instance;
    return 0xA5A5A5A5u;
}

TEST(type_string, vtable_source_public_values_are_stable) {
    ASSERT_EQ(0, NMO_TYPE_VTABLE_SOURCE_NONE);
    ASSERT_EQ(1, NMO_TYPE_VTABLE_SOURCE_EXPLICIT);
    ASSERT_EQ(2, NMO_TYPE_VTABLE_SOURCE_BASE_DEFAULT);
    ASSERT_EQ(3, NMO_TYPE_VTABLE_SOURCE_CATEGORY_DEFAULT);
    ASSERT_EQ(4, NMO_TYPE_VTABLE_SOURCE_METADATA_DEFAULT);
    ASSERT_EQ(5, NMO_TYPE_VTABLE_SOURCE_MERGED_DEFAULT);
}

/* ============================================================================
 * Float Conversion Tests
 * ============================================================================ */

TEST(type_string, float_to_string_normal) {
    setup();
    
    char buffer[64];
    float value = 3.14159f;
    nmo_status_t result =
        test_builtin_to_string(CKPGUID_FLOAT, &value, buffer, sizeof(buffer));
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("3.14159", buffer);
    
    teardown();
}

TEST(type_string, float_to_string_negative) {
    setup();
    
    char buffer[64];
    float value = -2.71828f;
    nmo_status_t result =
        test_builtin_to_string(CKPGUID_FLOAT, &value, buffer, sizeof(buffer));
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("-2.71828", buffer);
    
    teardown();
}

TEST(type_string, float_to_string_nan) {
    setup();
    
    char buffer[64];
    float value = NAN;
    nmo_status_t result =
        test_builtin_to_string(CKPGUID_FLOAT, &value, buffer, sizeof(buffer));
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("NaN", buffer);
    
    teardown();
}

TEST(type_string, float_to_string_infinity) {
    setup();
    
    char buffer[64];
    float value = INFINITY;
    nmo_status_t result =
        test_builtin_to_string(CKPGUID_FLOAT, &value, buffer, sizeof(buffer));
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("Infinity", buffer);
    
    teardown();
}

TEST(type_string, float_from_string_normal) {
    setup();
    
    float value = 0.0f;
    nmo_status_t result =
        test_builtin_from_string(CKPGUID_FLOAT, &value, "3.14159");
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_FLOAT_EQ(3.14159f, value, 0.00001f);
    
    teardown();
}

TEST(type_string, float_from_string_scientific) {
    setup();
    
    float value = 0.0f;
    nmo_status_t result =
        test_builtin_from_string(CKPGUID_FLOAT, &value, "2.5e-3");
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_FLOAT_EQ(0.0025f, value, 0.000001f);
    
    teardown();
}

TEST(type_string, float_from_string_nan) {
    setup();
    
    float value = 0.0f;
    nmo_status_t result =
        test_builtin_from_string(CKPGUID_FLOAT, &value, "NaN");
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_TRUE(isnan(value));
    
    teardown();
}

TEST(type_string, float_roundtrip) {
    setup();
    
    float original = 123.456f;
    char buffer[64];
    float parsed = 0.0f;
    
    nmo_status_t r1 =
        test_builtin_to_string(CKPGUID_FLOAT, &original, buffer, sizeof(buffer));
    ASSERT_EQ(NMO_OK, r1);
    
    nmo_status_t r2 =
        test_builtin_from_string(CKPGUID_FLOAT, &parsed, buffer);
    ASSERT_EQ(NMO_OK, r2);
    
    ASSERT_FLOAT_EQ(original, parsed, 0.001f);
    
    teardown();
}

/* ============================================================================
 * Int Conversion Tests
 * ============================================================================ */

TEST(type_string, int_to_string_decimal) {
    setup();
    
    char buffer[64];
    int32_t value = 42;
    nmo_status_t result =
        test_builtin_to_string(CKPGUID_INT, &value, buffer, sizeof(buffer));
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("42", buffer);
    
    teardown();
}

TEST(type_string, int_to_string_negative) {
    setup();
    
    char buffer[64];
    int32_t value = -100;
    nmo_status_t result =
        test_builtin_to_string(CKPGUID_INT, &value, buffer, sizeof(buffer));
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("-100", buffer);
    
    teardown();
}

TEST(type_string, int_from_string_decimal) {
    setup();
    
    int32_t value = 0;
    nmo_status_t result =
        test_builtin_from_string(CKPGUID_INT, &value, "42");
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(42, value);
    
    teardown();
}

TEST(type_string, int_from_string_hex) {
    setup();
    
    int32_t value = 0;
    nmo_status_t result =
        test_builtin_from_string(CKPGUID_INT, &value, "0x2A");
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(42, value);
    
    teardown();
}

TEST(type_string, int_from_string_negative) {
    setup();
    
    int32_t value = 0;
    nmo_status_t result =
        test_builtin_from_string(CKPGUID_INT, &value, "-100");
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(-100, value);
    
    teardown();
}

TEST(type_string, int_roundtrip_decimal) {
    setup();
    
    int32_t original = 12345;
    char buffer[64];
    int32_t parsed = 0;
    
    nmo_status_t r1 =
        test_builtin_to_string(CKPGUID_INT, &original, buffer, sizeof(buffer));
    ASSERT_EQ(NMO_OK, r1);
    
    nmo_status_t r2 =
        test_builtin_from_string(CKPGUID_INT, &parsed, buffer);
    ASSERT_EQ(NMO_OK, r2);
    
    ASSERT_EQ(original, parsed);
    
    teardown();
}

/* ============================================================================
 * Bool Conversion Tests
 * ============================================================================ */

TEST(type_string, bool_to_string_true) {
    setup();
    
    char buffer[64];
    uint32_t value = 1u;
    nmo_status_t result =
        test_builtin_to_string(CKPGUID_BOOL, &value, buffer, sizeof(buffer));
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("true", buffer);
    
    teardown();
}

TEST(type_string, bool_to_string_false) {
    setup();
    
    char buffer[64];
    uint32_t value = 0u;
    nmo_status_t result =
        test_builtin_to_string(CKPGUID_BOOL, &value, buffer, sizeof(buffer));
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("false", buffer);
    
    teardown();
}

TEST(type_string, bool_from_string_true) {
    setup();
    
    uint32_t value = 0u;
    nmo_status_t result =
        test_builtin_from_string(CKPGUID_BOOL, &value, "true");
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(1u, value);
    
    teardown();
}

TEST(type_string, bool_from_string_false) {
    setup();
    
    uint32_t value = 1u;
    nmo_status_t result =
        test_builtin_from_string(CKPGUID_BOOL, &value, "false");
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(0u, value);
    
    teardown();
}

TEST(type_string, bool_from_string_one) {
    setup();
    
    uint32_t value = 0u;
    nmo_status_t result =
        test_builtin_from_string(CKPGUID_BOOL, &value, "1");
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(1u, value);
    
    teardown();
}

TEST(type_string, bool_from_string_zero) {
    setup();
    
    uint32_t value = 1u;
    nmo_status_t result =
        test_builtin_from_string(CKPGUID_BOOL, &value, "0");
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(0u, value);
    
    teardown();
}

TEST(type_string, bool_roundtrip) {
    setup();
    
    uint32_t original = 1u;
    char buffer[64];
    uint32_t parsed = 0u;
    
    nmo_status_t r1 =
        test_builtin_to_string(CKPGUID_BOOL, &original, buffer, sizeof(buffer));
    ASSERT_EQ(NMO_OK, r1);
    
    nmo_status_t r2 =
        test_builtin_from_string(CKPGUID_BOOL, &parsed, buffer);
    ASSERT_EQ(NMO_OK, r2);
    
    ASSERT_EQ(original, parsed);
    
    teardown();
}

TEST(type_string, type_value_from_string_bool_writes_int_sized_value) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, CKPGUID_BOOL);
    ASSERT_NE(NULL, type);
    ASSERT_EQ(sizeof(uint32_t), type->size);

    uint32_t value = 0xFFFFFFFFu;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&value, type, registry, "false"));
    ASSERT_EQ(0u, value);

    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&value, type, registry, "true"));
    ASSERT_EQ(1u, value);

    teardown();
}

TEST(type_string, type_value_bool_uses_full_int_sized_value) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, CKPGUID_BOOL);
    ASSERT_NE(NULL, type);
    ASSERT_NE(NULL, type->vtable);
    ASSERT_NE(NULL, type->vtable->equals);

    uint32_t false_value = 0u;
    uint32_t high_byte_true = 0x00000100u;
    char buffer[64];

    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(&high_byte_true, type, registry, buffer, sizeof(buffer)));
    ASSERT_STR_EQ("true", buffer);
    ASSERT_FALSE(type->vtable->equals(&false_value, &high_byte_true));

    teardown();
}

/* ============================================================================
 * Vector Conversion Tests
 * ============================================================================ */

TEST(type_string, vector_to_string) {
    setup();
    
    char buffer[128];
    float value[3] = {1.0f, 2.0f, 3.0f};
    nmo_status_t result =
        test_builtin_to_string(CKPGUID_VECTOR, value, buffer, sizeof(buffer));
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("(1, 2, 3)", buffer);
    
    teardown();
}

TEST(type_string, vector_from_string) {
    setup();
    
    float value[3] = {0.0f, 0.0f, 0.0f};
    nmo_status_t result =
        test_builtin_from_string(CKPGUID_VECTOR, value, "(1.5, 2.5, 3.5)");
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_FLOAT_EQ(1.5f, value[0], 0.001f);
    ASSERT_FLOAT_EQ(2.5f, value[1], 0.001f);
    ASSERT_FLOAT_EQ(3.5f, value[2], 0.001f);
    
    teardown();
}

TEST(type_string, vector_from_string_spaces) {
    setup();
    
    float value[3] = {0.0f, 0.0f, 0.0f};
    nmo_status_t result =
        test_builtin_from_string(CKPGUID_VECTOR, value, "( 10 , 20 , 30 )");
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_FLOAT_EQ(10.0f, value[0], 0.001f);
    ASSERT_FLOAT_EQ(20.0f, value[1], 0.001f);
    ASSERT_FLOAT_EQ(30.0f, value[2], 0.001f);
    
    teardown();
}

TEST(type_string, vector_roundtrip) {
    setup();
    
    float original[3] = {-5.5f, 10.25f, 0.333f};
    char buffer[128];
    float parsed[3] = {0.0f, 0.0f, 0.0f};
    
    nmo_status_t r1 =
        test_builtin_to_string(CKPGUID_VECTOR, original, buffer, sizeof(buffer));
    ASSERT_EQ(NMO_OK, r1);
    
    nmo_status_t r2 =
        test_builtin_from_string(CKPGUID_VECTOR, parsed, buffer);
    ASSERT_EQ(NMO_OK, r2);
    
    ASSERT_FLOAT_EQ(original[0], parsed[0], 0.001f);
    ASSERT_FLOAT_EQ(original[1], parsed[1], 0.001f);
    ASSERT_FLOAT_EQ(original[2], parsed[2], 0.001f);
    
    teardown();
}

/* ============================================================================
 * Quaternion Conversion Tests
 * ============================================================================ */

TEST(type_string, quaternion_to_string) {
    setup();
    
    char buffer[128];
    float value[4] = {0.707f, 0.0f, 0.707f, 0.0f};
    nmo_status_t result =
        test_builtin_to_string(CKPGUID_QUATERNION, value, buffer, sizeof(buffer));
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("(0.707, 0, 0.707, 0)", buffer);
    
    teardown();
}

TEST(type_string, quaternion_from_string) {
    setup();
    
    float value[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    nmo_status_t result = test_builtin_from_string(
        CKPGUID_QUATERNION, value, "(0.5, 0.5, 0.5, 0.5)");
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_FLOAT_EQ(0.5f, value[0], 0.001f);
    ASSERT_FLOAT_EQ(0.5f, value[1], 0.001f);
    ASSERT_FLOAT_EQ(0.5f, value[2], 0.001f);
    ASSERT_FLOAT_EQ(0.5f, value[3], 0.001f);
    
    teardown();
}

TEST(type_string, quaternion_roundtrip) {
    setup();
    
    float original[4] = {0.707f, 0.0f, 0.707f, 0.0f};
    char buffer[128];
    float parsed[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    
    nmo_status_t r1 = test_builtin_to_string(
        CKPGUID_QUATERNION, original, buffer, sizeof(buffer));
    ASSERT_EQ(NMO_OK, r1);
    
    nmo_status_t r2 =
        test_builtin_from_string(CKPGUID_QUATERNION, parsed, buffer);
    ASSERT_EQ(NMO_OK, r2);
    
    ASSERT_FLOAT_EQ(original[0], parsed[0], 0.001f);
    ASSERT_FLOAT_EQ(original[1], parsed[1], 0.001f);
    ASSERT_FLOAT_EQ(original[2], parsed[2], 0.001f);
    ASSERT_FLOAT_EQ(original[3], parsed[3], 0.001f);
    
    teardown();
}

/* ============================================================================
 * Virtools Default Text Tests
 * ============================================================================ */

TEST(type_string, angle_from_string_turns_and_degrees) {
    setup();

    float value = 0.0f;
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_ANGLE, &value, "0:20"));
    ASSERT_FLOAT_EQ(20.0f * (float)M_PI / 180.0f, value, 0.0001f);
    /* CK2 adds the turns as degrees */
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_ANGLE, &value, "1:90"));
    ASSERT_FLOAT_EQ(91.0f * (float)M_PI / 180.0f, value, 0.0001f);
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_ANGLE, &value, "0:-45"));
    ASSERT_FLOAT_EQ(-45.0f * (float)M_PI / 180.0f, value, 0.0001f);
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_ANGLE, &value, "1.5"));
    ASSERT_FLOAT_EQ(1.5f, value, 0.0001f);
    ASSERT_NE(NMO_OK, test_builtin_from_string(CKPGUID_ANGLE, &value, "0:x"));

    teardown();
}

TEST(type_string, angle_roundtrip_through_degrees) {
    setup();

    float original = 0.75f;
    float parsed = 0.0f;
    char buffer[64];
    ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_ANGLE, &original, buffer, sizeof(buffer)));
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_ANGLE, &parsed, buffer));
    ASSERT_FLOAT_EQ(original, parsed, 0.0001f);

    teardown();
}

TEST(type_string, color_from_string_bytes) {
    setup();

    float value[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_COLOR, value, "255,51,0,102"));
    ASSERT_FLOAT_EQ(1.0f, value[0], 0.001f);
    ASSERT_FLOAT_EQ(0.2f, value[1], 0.001f);
    ASSERT_FLOAT_EQ(0.0f, value[2], 0.001f);
    ASSERT_FLOAT_EQ(0.4f, value[3], 0.001f);
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_COLOR, value, "0,0,255"));
    ASSERT_FLOAT_EQ(1.0f, value[2], 0.001f);
    ASSERT_FLOAT_EQ(1.0f, value[3], 0.001f);
    /* The parenthesized form stays in 0..1 */
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_COLOR, value, "(0.5, 0.25, 1, 1)"));
    ASSERT_FLOAT_EQ(0.5f, value[0], 0.001f);

    teardown();
}

TEST(type_string, vectors_from_string_without_parentheses) {
    setup();

    float vector[3] = {0.0f, 0.0f, 0.0f};
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_VECTOR, vector, "1.5,-2,3"));
    ASSERT_FLOAT_EQ(1.5f, vector[0], 0.001f);
    ASSERT_FLOAT_EQ(-2.0f, vector[1], 0.001f);
    ASSERT_FLOAT_EQ(3.0f, vector[2], 0.001f);
    float vector2[2] = {0.0f, 0.0f};
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_2DVECTOR, vector2, "16,8"));
    ASSERT_FLOAT_EQ(16.0f, vector2[0], 0.001f);
    ASSERT_FLOAT_EQ(8.0f, vector2[1], 0.001f);
    ASSERT_NE(NMO_OK, test_builtin_from_string(CKPGUID_2DVECTOR, vector2, "16"));

    teardown();
}

/* ============================================================================
 * Enum Conversion Tests
 * ============================================================================ */

TEST(type_string, enum_to_string_by_name) {
    setup();
    
    nmo_guid_t enum_guid = {0x12345678, 0x00000001};
    nmo_status_t reg_result = nmo_type_registry_register_enum_string(
        registry, enum_guid, "Color", "RED=1,GREEN=2,BLUE=3");
    ASSERT_EQ(NMO_OK, reg_result);
    
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, enum_guid);
    ASSERT_NE(NULL, type);
    
    char buffer[64];
    int32_t value = 2;  // GREEN
    nmo_status_t result =
        nmo_type_value_to_string(&value, type, registry, buffer, sizeof(buffer));
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("GREEN", buffer);
    
    teardown();
}

TEST(type_string, enum_to_string_unknown_value) {
    setup();
    
    nmo_guid_t enum_guid = {0x12345678, 0x00000001};
    nmo_status_t reg_result = nmo_type_registry_register_enum_string(
        registry, enum_guid, "Color", "RED=1,GREEN=2,BLUE=3");
    ASSERT_EQ(NMO_OK, reg_result);
    
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, enum_guid);
    ASSERT_NE(NULL, type);
    
    char buffer[64];
    int32_t value = 99;
    nmo_status_t result =
        nmo_type_value_to_string(&value, type, registry, buffer, sizeof(buffer));
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("Color(99)", buffer);

    teardown();
}

TEST(type_string, enum_from_string_by_name) {
    setup();
    
    nmo_guid_t enum_guid = {0x12345678, 0x00000001};
    nmo_status_t reg_result = nmo_type_registry_register_enum_string(
        registry, enum_guid, "Color", "RED=1,GREEN=2,BLUE=3");
    ASSERT_EQ(NMO_OK, reg_result);
    
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, enum_guid);
    ASSERT_NE(NULL, type);
    
    int32_t value = 0;
    nmo_status_t result =
        nmo_type_value_from_string(&value, type, registry, "BLUE");
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(3, value);
    
    teardown();
}

TEST(type_string, enum_from_string_by_value) {
    setup();
    
    nmo_guid_t enum_guid = {0x12345678, 0x00000001};
    nmo_status_t reg_result = nmo_type_registry_register_enum_string(
        registry, enum_guid, "Color", "RED=1,GREEN=2,BLUE=3");
    ASSERT_EQ(NMO_OK, reg_result);
    
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, enum_guid);
    ASSERT_NE(NULL, type);
    
    int32_t value = 0;
    nmo_status_t result =
        nmo_type_value_from_string(&value, type, registry, "2");
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(2, value);
    
    teardown();
}

TEST(type_string, enum_roundtrip) {
    setup();
    
    nmo_guid_t enum_guid = {0x12345678, 0x00000001};
    nmo_status_t reg_result = nmo_type_registry_register_enum_string(
        registry, enum_guid, "Color", "RED=1,GREEN=2,BLUE=3");
    ASSERT_EQ(NMO_OK, reg_result);
    
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, enum_guid);
    ASSERT_NE(NULL, type);
    ASSERT_NE(NULL, type->vtable);
    ASSERT_NE(NULL, type->vtable->to_string);
    ASSERT_NE(NULL, type->vtable->from_string);
    ASSERT_NE(NULL, type->vtable->equals);
    ASSERT_NE(NULL, type->vtable->hash);
    
    int32_t original = 1;  // RED
    char buffer[64];
    int32_t parsed = 0;
    
    nmo_status_t r1 = nmo_type_value_to_string(
        &original, type, registry, buffer, sizeof(buffer));
    ASSERT_EQ(NMO_OK, r1);
    
    nmo_status_t r2 = nmo_type_value_from_string(
        &parsed, type, registry, buffer);
    ASSERT_EQ(NMO_OK, r2);
    
    ASSERT_EQ(original, parsed);
    
    teardown();
}

/* ============================================================================
 * Flags Conversion Tests
 * ============================================================================ */

TEST(type_string, flags_to_string_by_names) {
    setup();
    
    nmo_guid_t flags_guid = {0x12345678, 0x00000002};
    nmo_status_t reg_result = nmo_type_registry_register_flags_string(
        registry, flags_guid, "FileMode", "READ=1,WRITE=2,EXECUTE=4");
    ASSERT_EQ(NMO_OK, reg_result);
    
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, flags_guid);
    ASSERT_NE(NULL, type);
    
    char buffer[128];
    uint32_t value = 3;  // READ | WRITE
    nmo_status_t result =
        nmo_type_value_to_string(&value, type, registry, buffer, sizeof(buffer));
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("READ|WRITE", buffer);
    
    teardown();
}

/* Names cut to a buffer of every size stay inside it: the separator once
 * took the terminator's place and the terminator went one byte past. */
TEST(type_string, flags_to_string_stays_in_short_buffers) {
    setup();

    /* names long enough to pass the smallest buffer a flags type takes */
    nmo_guid_t flags_guid = {0x12345678, 0x00000002};
    ASSERT_EQ(NMO_OK, nmo_type_registry_register_flags_string(
                          registry, flags_guid, "LongFlags",
                          "FIRST_FLAG_WITH_A_RATHER_LONG_NAME=1,"
                          "SECOND_FLAG_WITH_A_RATHER_LONG_NAME=2,"
                          "THIRD_FLAG_WITH_A_RATHER_LONG_NAME=4"));
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, flags_guid);
    ASSERT_NE(NULL, type);

    uint32_t value = 7;
    const char *whole = "FIRST_FLAG_WITH_A_RATHER_LONG_NAME|SECOND_FLAG_WITH_A_RATHER_LONG_NAME|"
                        "THIRD_FLAG_WITH_A_RATHER_LONG_NAME";
    size_t formatted = 0;
    for (size_t size = 1; size <= strlen(whole) + 1; ++size) {
        char *buffer = (char *)malloc(size); /* exact: ASan sees a write past it */
        ASSERT_NOT_NULL(buffer);
        /* a buffer below the type's minimum is refused, any other gets the text cut */
        if (nmo_type_value_to_string(&value, type, registry, buffer, size) == NMO_OK) {
            ASSERT_TRUE(strlen(buffer) < size);
            ASSERT_EQ(0, strncmp(whole, buffer, strlen(buffer)));
            formatted++;
        }
        free(buffer);
    }

    ASSERT_TRUE(formatted > 0u); /* some sizes cut the names */
    char *text = NULL;
    ASSERT_EQ(NMO_OK, nmo_type_value_dup(&value, type, registry, &text));
    ASSERT_STR_EQ(whole, text);
    free(text);

    teardown();
}

TEST(type_string, flags_to_string_unknown_bits) {
    setup();
    
    nmo_guid_t flags_guid = {0x12345678, 0x00000002};
    nmo_status_t reg_result = nmo_type_registry_register_flags_string(
        registry, flags_guid, "FileMode", "READ=1,WRITE=2,EXECUTE=4");
    ASSERT_EQ(NMO_OK, reg_result);
    
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, flags_guid);
    ASSERT_NE(NULL, type);
    
    char buffer[128];
    uint32_t value = 8;
    nmo_status_t result =
        nmo_type_value_to_string(&value, type, registry, buffer, sizeof(buffer));
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("FileMode(0x8)", buffer);

    teardown();
}

TEST(type_string, flags_from_string_by_names) {
    setup();
    
    nmo_guid_t flags_guid = {0x12345678, 0x00000002};
    nmo_status_t reg_result = nmo_type_registry_register_flags_string(
        registry, flags_guid, "FileMode", "READ=1,WRITE=2,EXECUTE=4");
    ASSERT_EQ(NMO_OK, reg_result);
    
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, flags_guid);
    ASSERT_NE(NULL, type);
    
    uint32_t value = 0;
    nmo_status_t result =
        nmo_type_value_from_string(&value, type, registry, "READ|EXECUTE");
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(5u, value);  // 1 | 4
    
    teardown();
}

TEST(type_string, flags_from_string_by_hex) {
    setup();
    
    nmo_guid_t flags_guid = {0x12345678, 0x00000002};
    nmo_status_t reg_result = nmo_type_registry_register_flags_string(
        registry, flags_guid, "FileMode", "READ=1,WRITE=2,EXECUTE=4");
    ASSERT_EQ(NMO_OK, reg_result);
    
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, flags_guid);
    ASSERT_NE(NULL, type);
    
    uint32_t value = 0;
    nmo_status_t result =
        nmo_type_value_from_string(&value, type, registry, "0x3");
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(3u, value);
    
    teardown();
}

TEST(type_string, flags_roundtrip) {
    setup();
    
    nmo_guid_t flags_guid = {0x12345678, 0x00000002};
    nmo_status_t reg_result = nmo_type_registry_register_flags_string(
        registry, flags_guid, "FileMode", "READ=1,WRITE=2,EXECUTE=4");
    ASSERT_EQ(NMO_OK, reg_result);
    
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, flags_guid);
    ASSERT_NE(NULL, type);
    ASSERT_NE(NULL, type->vtable);
    ASSERT_NE(NULL, type->vtable->to_string);
    ASSERT_NE(NULL, type->vtable->from_string);
    ASSERT_NE(NULL, type->vtable->equals);
    ASSERT_NE(NULL, type->vtable->hash);
    
    uint32_t original = 6;  // WRITE | EXECUTE
    char buffer[128];
    uint32_t parsed = 0;
    
    nmo_status_t r1 = nmo_type_value_to_string(
        &original, type, registry, buffer, sizeof(buffer));
    ASSERT_EQ(NMO_OK, r1);
    
    nmo_status_t r2 = nmo_type_value_from_string(
        &parsed, type, registry, buffer);
    ASSERT_EQ(NMO_OK, r2);
    
    ASSERT_EQ(original, parsed);
    
    teardown();
}

/* ============================================================================
 * String Escape/Unescape Tests
 * ============================================================================ */

TEST(type_string, string_escape_simple) {
    setup();
    
    char buffer[128];
    size_t len = nmo_string_escape("Hello", buffer, sizeof(buffer));
    
    ASSERT_GT(len, 0u);
    ASSERT_STR_EQ("\"Hello\"", buffer);
    
    teardown();
}

TEST(type_string, string_escape_with_quotes) {
    setup();
    
    char buffer[128];
    size_t len = nmo_string_escape("Say \"Hello\"", buffer, sizeof(buffer));
    
    ASSERT_GT(len, 0u);
    ASSERT_STR_EQ("\"Say \\\"Hello\\\"\"", buffer);
    
    teardown();
}

TEST(type_string, string_escape_with_newline) {
    setup();
    
    char buffer[128];
    size_t len = nmo_string_escape("Line1\nLine2", buffer, sizeof(buffer));
    
    ASSERT_GT(len, 0u);
    ASSERT_STR_EQ("\"Line1\\nLine2\"", buffer);
    
    teardown();
}

TEST(type_string, string_unescape_simple) {
    setup();
    
    char buffer[128];
    size_t len = nmo_string_unescape("\"Hello\"", buffer, sizeof(buffer));
    
    ASSERT_GT(len, 0u);
    ASSERT_STR_EQ("Hello", buffer);
    
    teardown();
}

TEST(type_string, string_unescape_with_quotes) {
    setup();
    
    char buffer[128];
    size_t len = nmo_string_unescape("\"Say \\\"Hello\\\"\"", buffer, sizeof(buffer));
    
    ASSERT_GT(len, 0u);
    ASSERT_STR_EQ("Say \"Hello\"", buffer);
    
    teardown();
}

TEST(type_string, string_unescape_with_newline) {
    setup();
    
    char buffer[128];
    size_t len = nmo_string_unescape("\"Line1\\nLine2\"", buffer, sizeof(buffer));
    
    ASSERT_GT(len, 0u);
    ASSERT_STR_EQ("Line1\nLine2", buffer);
    
    teardown();
}

TEST(type_string, string_escape_unescape_roundtrip) {
    setup();
    
    const char *original = "Test\nWith\t\"Escapes\"\\And\\Backslashes";
    char escaped[256];
    char unescaped[256];
    
    size_t esc_len = nmo_string_escape(original, escaped, sizeof(escaped));
    ASSERT_GT(esc_len, 0u);
    
    size_t unesc_len = nmo_string_unescape(escaped, unescaped, sizeof(unescaped));
    ASSERT_GT(unesc_len, 0u);
    
    ASSERT_STR_EQ(original, unescaped);
    
    teardown();
}

/* ============================================================================
 * Object ID Tests
 * ============================================================================ */

TEST(type_string, object_id_to_string) {
    setup();
    
    char buffer[64];
    nmo_object_id_t value = 12345;
    nmo_status_t result =
        test_builtin_to_string(CKPGUID_ID, &value, buffer, sizeof(buffer));
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("#12345", buffer);
    
    teardown();
}

TEST(type_string, object_id_from_string) {
    setup();
    
    nmo_object_id_t value = 0;
    nmo_status_t result =
        test_builtin_from_string(CKPGUID_ID, &value, "#12345");
    
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(12345u, value);
    
    teardown();
}

TEST(type_string, object_id_roundtrip) {
    setup();
    
    nmo_object_id_t original = 99999;
    char buffer[64];
    nmo_object_id_t parsed = 0;
    
    nmo_status_t r1 =
        test_builtin_to_string(CKPGUID_ID, &original, buffer, sizeof(buffer));
    ASSERT_EQ(NMO_OK, r1);
    
    nmo_status_t r2 =
        test_builtin_from_string(CKPGUID_ID, &parsed, buffer);
    ASSERT_EQ(NMO_OK, r2);
    
    ASSERT_EQ(original, parsed);
    
    teardown();
}

TEST(type_string, reflected_ref_field_get_set_is_atomic) {
    setup();
    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    typedef struct test_ref_holder_t {
        nmo_ref_t target;
    } test_ref_holder_t;

    static const nmo_type_field_t fields[] = {
        NMO_FIELD_REF(test_ref_holder_t, target),
    };
    nmo_type_descriptor_t desc = {
        .guid = NMO_GUID(0xDEADBEEFu, 0x00000005u),
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_STRUCT,
        .name = "TestRefHolder",
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(test_ref_holder_t),
        .alignment = (uint32_t)alignof(test_ref_holder_t),
        .fields = fields,
        .field_count = sizeof(fields) / sizeof(fields[0]),
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &desc));
    const nmo_type_descriptor_t *type =
        nmo_type_registry_find_by_guid(registry, desc.guid);
    ASSERT_NOT_NULL(type);

    test_ref_holder_t value = {
        .target = {
            .raw_id = 777,
            .id = NMO_OBJECT_ID_NONE,
            .state = NMO_REF_UNRESOLVED,
        },
    };
    char buffer[64];
    ASSERT_EQ(NMO_OK, nmo_type_get_field(
        &value, type, registry, "target", buffer, sizeof(buffer)));
    ASSERT_STR_EQ("#777", buffer);

    ASSERT_EQ(NMO_OK, nmo_type_set_field(
        &value, type, registry, "target", "#42"));
    ASSERT_EQ(42u, value.target.raw_id);
    ASSERT_EQ(42u, value.target.id);
    ASSERT_EQ(NMO_REF_RESOLVED, value.target.state);

    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(
        &value, type, registry, buffer, sizeof(buffer)));
    ASSERT_STR_EQ("{target=#42}", buffer);

    test_ref_holder_t parsed = {0};
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(
        &parsed, type, registry, "{target=#99}"));
    ASSERT_EQ(99u, parsed.target.raw_id);
    ASSERT_EQ(99u, parsed.target.id);
    ASSERT_EQ(NMO_REF_RESOLVED, parsed.target.state);

    teardown();
}

TEST(type_string, packed_color_field_uses_argb_hex) {
    setup();
    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    typedef struct test_packed_color_holder {
        uint32_t color;
    } test_packed_color_holder_t;

    static const nmo_type_field_t fields[] = {
        NMO_FIELD_NAMED("color", offsetof(test_packed_color_holder_t, color),
                        sizeof(uint32_t), CKPGUID_COLOR, 0, 0),
    };
    nmo_type_descriptor_t desc = {
        .guid = NMO_GUID(0xDEADBEEFu, 0x00000006u),
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_STRUCT,
        .name = "TestPackedColorHolder",
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(test_packed_color_holder_t),
        .alignment = (uint32_t)alignof(test_packed_color_holder_t),
        .fields = fields,
        .field_count = sizeof(fields) / sizeof(fields[0]),
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &desc));
    const nmo_type_descriptor_t *type =
        nmo_type_registry_find_by_guid(registry, desc.guid);
    ASSERT_NOT_NULL(type);

    test_packed_color_holder_t value = {.color = 0x80112233u};
    char buffer[64];
    ASSERT_EQ(NMO_OK, nmo_type_get_field(
        &value, type, registry, "color", buffer, sizeof(buffer)));
    ASSERT_STR_EQ("0x80112233", buffer);

    ASSERT_EQ(NMO_OK, nmo_type_set_field(
        &value, type, registry, "color", "0xFF445566"));
    ASSERT_EQ(0xFF445566u, value.color);
    ASSERT_EQ(NMO_OK, nmo_type_set_field(
        &value, type, registry, "color", "#40AABBCC"));
    ASSERT_EQ(0x40AABBCCu, value.color);
    ASSERT_EQ(NMO_OK, nmo_type_set_field(
        &value, type, registry, "color", "#102030"));
    ASSERT_EQ(0xFF102030u, value.color);
    ASSERT_EQ(NMO_OK, nmo_type_set_field(
        &value, type, registry, "color", "(1, 0, 0, 1)"));
    ASSERT_EQ(0xFFFF0000u, value.color);

    ASSERT_NE(NMO_OK, nmo_type_set_field(
        &value, type, registry, "color", "0xFF44556"));
    ASSERT_NE(NMO_OK, nmo_type_set_field(
        &value, type, registry, "color", "#FF445566zz"));
    ASSERT_EQ(0xFFFF0000u, value.color);

    teardown();
}

TEST(type_string, type_value_to_string_object_id) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, CKPGUID_ID);
    ASSERT_NE(NULL, type);

    nmo_object_id_t value = 42;
    char buffer[64];
    nmo_status_t result = nmo_type_value_to_string(&value, type, registry, buffer, sizeof(buffer));

    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("#42", buffer);

    teardown();
}

TEST(type_string, type_value_to_string_struct_with_object_id_field) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    typedef struct test_material_group_t {
        nmo_object_id_t material_id;
    } test_material_group_t;

    static const nmo_struct_field_def_t fields[] = {
        {
            .name = "material_id",
            .type_name = NULL,
            .type_guid = CKPGUID_ID_INIT,
            .description = NULL,
            .flags = NMO_FIELD_REFERENCE,
            .default_value = NULL
        }
    };

    const nmo_struct_type_def_t def = {
        .name = "TestMaterialGroup",
        .description = NULL,
        .guid = NMO_NULL_GUID,
        .fields = fields,
        .field_count = 1,
        .alignment = 0,
        .packed = false
    };

    nmo_status_t reg_res = nmo_type_registry_register_struct(registry, &def, NULL);
    ASSERT_EQ(NMO_OK, reg_res);

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_name(registry, "TestMaterialGroup");
    ASSERT_NE(NULL, type);

    test_material_group_t value = { .material_id = 7 };
    char buffer[128];
    nmo_status_t result = nmo_type_value_to_string(&value, type, registry, buffer, sizeof(buffer));

    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("{material_id=#7}", buffer);

    test_material_group_t parsed = {0};
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&parsed, type, registry, buffer));
    ASSERT_EQ(7u, parsed.material_id);

    teardown();
}

TEST(type_string, type_value_from_string_struct_with_reflected_fields) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    typedef struct test_struct_parse_t {
        uint32_t count;
        bool enabled;
        nmo_object_id_t target;
    } test_struct_parse_t;

    static const nmo_type_field_t fields[] = {
        NMO_FIELD(test_struct_parse_t, count, CKPGUID_UINT32),
        NMO_FIELD(test_struct_parse_t, enabled, CKPGUID_BOOL),
        NMO_FIELD(test_struct_parse_t, target, CKPGUID_ID),
    };

    nmo_type_descriptor_t desc = {
        .guid = NMO_GUID(0xDEADBEEFu, 0x00000004u),
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_STRUCT,
        .flags = 0,
        .name = "TestStructParse",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(test_struct_parse_t),
        .alignment = (uint32_t)alignof(test_struct_parse_t),
        .fields = fields,
        .field_count = sizeof(fields) / sizeof(fields[0]),
        .vtable = NULL,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };

    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &desc));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, desc.guid);
    ASSERT_NE(NULL, type);
    ASSERT_NE(NULL, type->vtable);
    ASSERT_NE(NULL, type->vtable->to_string);
    ASSERT_NE(NULL, type->vtable->from_string);

    test_struct_parse_t value = {0};
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(
        &value, type, registry, "{count=42, enabled=true, target=#7}"));

    ASSERT_EQ(42u, value.count);
    ASSERT_TRUE(value.enabled);
    ASSERT_EQ(7u, value.target);

    teardown();
}

TEST(type_string, type_value_to_string_object_ref_with_fields) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    typedef struct test_objref_t {
        nmo_object_id_t material_id;
    } test_objref_t;

    static const nmo_type_field_t fields[] = {
        NMO_FIELD(test_objref_t, material_id, CKPGUID_ID)
    };

    nmo_type_descriptor_t desc = {
        .guid = NMO_GUID(0xDEADBEEFu, 0x00000001u),
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_OBJECT_REF,
        .flags = 0,
        .name = "TestObjRef",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(test_objref_t),
        .alignment = (uint32_t)alignof(test_objref_t),
        .fields = fields,
        .field_count = sizeof(fields) / sizeof(fields[0]),
        .vtable = NULL,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };

    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &desc));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, desc.guid);
    ASSERT_NE(NULL, type);
    ASSERT_NE(NULL, type->vtable);
    ASSERT_NE(NULL, type->vtable->to_string);
    ASSERT_NE(NULL, type->vtable->from_string);

    test_objref_t value = { .material_id = 7 };
    char buffer[128];
    nmo_status_t result = nmo_type_value_to_string(&value, type, registry, buffer, sizeof(buffer));
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("{material_id=#7}", buffer);

    test_objref_t parsed = {0};
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&parsed, type, registry, buffer));
    ASSERT_EQ(7u, parsed.material_id);

    teardown();
}

TEST(type_string, type_value_to_string_pointer_array_uses_metadata_count) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    typedef struct test_widget_array_t {
        uint32_t widget_count;
        uint32_t *widgets;
    } test_widget_array_t;

    static const nmo_type_field_t fields[] = {
        NMO_FIELD(test_widget_array_t, widget_count, CKPGUID_UINT32),
        NMO_FIELD_PTR_ARRAY(test_widget_array_t, widgets, widget_count, CKPGUID_UINT32),
    };

    nmo_type_descriptor_t desc = {
        .guid = NMO_GUID(0xDEADBEEFu, 0x00000002u),
        .id = NMO_TYPE_ID_INVALID,
        .category = NMO_TYPE_CATEGORY_STRUCT,
        .name = "TestWidgetArray",
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(test_widget_array_t),
        .alignment = (uint32_t)alignof(test_widget_array_t),
        .fields = fields,
        .field_count = sizeof(fields) / sizeof(fields[0]),
        .creator_plugin_guid = NMO_NULL_GUID,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
    };

    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &desc));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, desc.guid);
    ASSERT_NE(NULL, type);

    uint32_t widgets[] = {10u, 20u, 30u};
    test_widget_array_t value = {
        .widget_count = 3,
        .widgets = widgets,
    };

    char buffer[128];
    nmo_status_t result = nmo_type_value_to_string(&value, type, registry, buffer, sizeof(buffer));
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("{widget_count=3, widgets=[3 items]}", buffer);
    nmo_arena_t *storage = nmo_arena_create(NULL, 4096);
    ASSERT_EQ(NMO_OK, nmo_type_struct_from_string_in_arena(
        &value, type, registry, "{widget_count=3, widgets=[4, 5, 6]}", storage));
    ASSERT_EQ(5u, value.widgets[1]);
    ASSERT_NE(NMO_OK, nmo_type_struct_from_string_in_arena(
        &value, type, registry, "{widget_count=1, widgets=[7, 8]}", storage));
    ASSERT_NE(NMO_OK, nmo_type_struct_from_string_in_arena(
        &value, type, registry, "{widgets=[], widget_count=1}", storage));
    ASSERT_EQ(6u, value.widgets[2]);
    nmo_arena_destroy(storage);

    teardown();
}

TEST(type_string, type_value_to_string_nmo_array_uses_array_count) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));
    const nmo_type_descriptor_t *type = NULL;
    ASSERT_EQ(NMO_OK, register_test_inline_array_type(&type));

    uint32_t items[] = {11u, 22u};
    test_inline_array_t value;
    memset(&value, 0, sizeof(value));
    value.total = 2;
    value.values.data = items;
    value.values.count = 2;
    value.values.capacity = 2;
    value.values.element_size = sizeof(items[0]);

    char buffer[128];
    nmo_status_t result = nmo_type_value_to_string(&value, type, registry, buffer, sizeof(buffer));
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("{total=2, values=[2]}", buffer);
    nmo_arena_t *storage = nmo_arena_create(NULL, 4096);
    ASSERT_EQ(NMO_OK, nmo_type_struct_from_string_in_arena(
        &value, type, registry, "{total=3, values=[4, 5, 6]}", storage));
    ASSERT_EQ(3u, value.values.count);
    ASSERT_EQ(6u, ((uint32_t *)value.values.data)[2]);
    nmo_arena_destroy(storage);

    teardown();
}

TEST(type_string, type_field_to_string_reports_array_count_not_storage_bytes) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));
    const nmo_type_descriptor_t *type = NULL;
    ASSERT_EQ(NMO_OK, register_test_inline_array_type(&type));

    uint32_t items[] = {11u, 22u};
    test_inline_array_t value;
    memset(&value, 0, sizeof(value));
    value.total = 2;
    value.values.data = items;
    value.values.count = 2;
    value.values.capacity = 2;
    value.values.element_size = sizeof(items[0]);

    const nmo_type_field_t *field = nmo_type_get_field_by_name(type, "values");
    ASSERT_NOT_NULL(field);

    char buffer[64];
    ASSERT_EQ(NMO_OK, nmo_type_field_to_string(
        &value, type, field, registry, buffer, sizeof(buffer)));
    ASSERT_STR_EQ("[2]", buffer);

    ASSERT_EQ(NMO_OK, nmo_type_get_field(
        &value, type, registry, "values", buffer, sizeof(buffer)));
    ASSERT_STR_EQ("[2]", buffer);

    ASSERT_EQ(NMO_OK, nmo_type_get_field(
        &value, type, registry, "total", buffer, sizeof(buffer)));
    ASSERT_STR_EQ("2", buffer);

    teardown();
}

TEST(type_string, type_field_to_string_pointer_array_uses_metadata_count) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    typedef struct test_field_widget_array_t {
        uint32_t widget_count;
        uint32_t *widgets;
    } test_field_widget_array_t;

    static const nmo_type_field_t fields[] = {
        NMO_FIELD(test_field_widget_array_t, widget_count, CKPGUID_UINT32),
        NMO_FIELD_PTR_ARRAY(test_field_widget_array_t, widgets, widget_count, CKPGUID_UINT32),
    };

    nmo_type_descriptor_t desc = {
        .guid = NMO_GUID(0xDEADBEEFu, 0x00000012u),
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_STRUCT,
        .flags = 0,
        .name = "TestFieldWidgetArray",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(test_field_widget_array_t),
        .alignment = (uint32_t)alignof(test_field_widget_array_t),
        .fields = fields,
        .field_count = sizeof(fields) / sizeof(fields[0]),
        .vtable = NULL,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &desc));
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, desc.guid);
    ASSERT_NOT_NULL(type);

    uint32_t widgets[] = {10u, 20u, 30u};
    test_field_widget_array_t value = {
        .widget_count = 3,
        .widgets = widgets,
    };

    char buffer[64];
    ASSERT_EQ(NMO_OK, nmo_type_get_field(
        &value, type, registry, "widgets", buffer, sizeof(buffer)));
    ASSERT_STR_EQ("[3 items]", buffer);

    teardown();
}

TEST(type_string, type_field_to_string_describes_pointer_scalars_by_type) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    typedef struct test_pointer_holder_t {
        uint32_t tag;
        void *chunk;
    } test_pointer_holder_t;

    static const nmo_type_field_t fields[] = {
        NMO_FIELD(test_pointer_holder_t, tag, CKPGUID_UINT32),
        NMO_FIELD(test_pointer_holder_t, chunk, CKPGUID_STATECHUNK),
    };

    nmo_type_descriptor_t desc = {
        .guid = NMO_GUID(0xDEADBEEFu, 0x00000013u),
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_STRUCT,
        .flags = 0,
        .name = "TestPointerHolder",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(test_pointer_holder_t),
        .alignment = (uint32_t)alignof(test_pointer_holder_t),
        .fields = fields,
        .field_count = sizeof(fields) / sizeof(fields[0]),
        .vtable = NULL,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &desc));
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, desc.guid);
    ASSERT_NOT_NULL(type);

    int payload = 0;
    test_pointer_holder_t value = { .tag = 7, .chunk = &payload };

    char buffer[64];
    ASSERT_EQ(NMO_OK, nmo_type_get_field(
        &value, type, registry, "chunk", buffer, sizeof(buffer)));
    ASSERT_STR_EQ("<chunk>", buffer);
    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(
        &value, type, registry, buffer, sizeof(buffer)));
    ASSERT_STR_EQ("{tag=7, chunk=<chunk>}", buffer);

    value.chunk = NULL;
    ASSERT_EQ(NMO_OK, nmo_type_get_field(
        &value, type, registry, "chunk", buffer, sizeof(buffer)));
    ASSERT_STR_EQ("null", buffer);

    teardown();
}

TEST(type_string, type_value_to_string_empty_nmo_array_reports_zero_count) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));
    const nmo_type_descriptor_t *type = NULL;
    ASSERT_EQ(NMO_OK, register_test_inline_array_type(&type));

    test_inline_array_t value;
    memset(&value, 0, sizeof(value));
    value.values.element_size = sizeof(uint32_t);

    char buffer[128];
    nmo_status_t result = nmo_type_value_to_string(&value, type, registry, buffer, sizeof(buffer));
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("{total=0, values=[0]}", buffer);

    teardown();
}

TEST(type_string, type_value_to_string_uint16) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, CKPGUID_UINT16);
    ASSERT_NE(NULL, type);

    uint16_t value = 65535u;
    char buffer[64];
    nmo_status_t result = nmo_type_value_to_string(&value, type, registry, buffer, sizeof(buffer));

    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("65535", buffer);

    teardown();
}

TEST(type_string, type_value_to_string_guid) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, CKPGUID_GUID);
    ASSERT_NE(NULL, type);

    nmo_guid_t value = NMO_GUID(0x12345678u, 0x9ABCDEF0u);
    char buffer[64];
    nmo_status_t result = nmo_type_value_to_string(&value, type, registry, buffer, sizeof(buffer));

    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("{12345678-9ABCDEF0}", buffer);

    teardown();
}

TEST(type_string, type_value_to_string_string_quotes) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, CKPGUID_STRING);
    ASSERT_NE(NULL, type);

    const char *value = "hello\nworld";
    char buffer[128];
    nmo_status_t result = nmo_type_value_to_string(&value, type, registry, buffer, sizeof(buffer));

    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("\"hello\\nworld\"", buffer);

    teardown();
}

TEST(type_string, type_value_from_string_guid) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, CKPGUID_GUID);
    ASSERT_NE(NULL, type);

    nmo_guid_t value = NMO_NULL_GUID;
    nmo_status_t result = nmo_type_value_from_string(&value, type, registry, "{12345678-9ABCDEF0}");

    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(0x12345678u, value.d1);
    ASSERT_EQ(0x9ABCDEF0u, value.d2);

    teardown();
}

TEST(type_string, type_value_from_string_angle_fallback) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, CKPGUID_ANGLE);
    ASSERT_NE(NULL, type);

    float value = 0.0f;
    nmo_status_t result = nmo_type_value_from_string(&value, type, registry, "90.0");

    ASSERT_EQ(NMO_OK, result);
    ASSERT_TRUE(fabs(value - 90.0f) < 0.00001f);

    teardown();
}

TEST(type_string, type_value_roundtrip_rect) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, CKPGUID_RECT);
    ASSERT_NE(NULL, type);

    nmo_rect_t r = { .left = 1.0f, .top = 2.0f, .right = 3.0f, .bottom = 4.0f };
    char buffer[128];
    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(&r, type, registry, buffer, sizeof(buffer)));
    ASSERT_STR_EQ("(1, 2, 3, 4)", buffer);

    nmo_rect_t parsed = {0};
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&parsed, type, registry, buffer));
    ASSERT_TRUE(fabs(parsed.left - 1.0f) < 0.00001f);
    ASSERT_TRUE(fabs(parsed.top - 2.0f) < 0.00001f);
    ASSERT_TRUE(fabs(parsed.right - 3.0f) < 0.00001f);
    ASSERT_TRUE(fabs(parsed.bottom - 4.0f) < 0.00001f);

    teardown();
}

TEST(type_string, type_value_from_string_rect_accepts_virtools_margin_pair) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, CKPGUID_RECT);
    ASSERT_NE(NULL, type);

    nmo_rect_t parsed = {0};
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&parsed, type, registry, "(2,2),(2,2)"));
    ASSERT_TRUE(fabs(parsed.left - 2.0f) < 0.00001f);
    ASSERT_TRUE(fabs(parsed.top - 2.0f) < 0.00001f);
    ASSERT_TRUE(fabs(parsed.right - 2.0f) < 0.00001f);
    ASSERT_TRUE(fabs(parsed.bottom - 2.0f) < 0.00001f);

    teardown();
}

TEST(type_string, type_value_roundtrip_box) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, CKPGUID_BOX);
    ASSERT_NE(NULL, type);

    nmo_box_t b = { .min = {1.0f, 2.0f, 3.0f}, .max = {4.0f, 5.0f, 6.0f} };
    char buffer[128];
    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(&b, type, registry, buffer, sizeof(buffer)));
    ASSERT_STR_EQ("((1, 2, 3), (4, 5, 6))", buffer);

    nmo_box_t parsed = {0};
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&parsed, type, registry, buffer));
    ASSERT_TRUE(fabs(parsed.min.x - 1.0f) < 0.00001f);
    ASSERT_TRUE(fabs(parsed.min.y - 2.0f) < 0.00001f);
    ASSERT_TRUE(fabs(parsed.min.z - 3.0f) < 0.00001f);
    ASSERT_TRUE(fabs(parsed.max.x - 4.0f) < 0.00001f);
    ASSERT_TRUE(fabs(parsed.max.y - 5.0f) < 0.00001f);
    ASSERT_TRUE(fabs(parsed.max.z - 6.0f) < 0.00001f);

    teardown();
}

TEST(type_string, type_value_roundtrip_eulerangles) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, CKPGUID_EULERANGLES);
    ASSERT_NE(NULL, type);

    nmo_eulerangles_t e = { .x = 10.0f, .y = 20.0f, .z = 30.0f };
    char buffer[128];
    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(&e, type, registry, buffer, sizeof(buffer)));
    ASSERT_STR_EQ("(10, 20, 30)", buffer);

    nmo_eulerangles_t parsed = {0};
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&parsed, type, registry, buffer));
    ASSERT_TRUE(fabs(parsed.x - 10.0f) < 0.00001f);
    ASSERT_TRUE(fabs(parsed.y - 20.0f) < 0.00001f);
    ASSERT_TRUE(fabs(parsed.z - 30.0f) < 0.00001f);

    teardown();
}

TEST(type_string, type_value_from_string_uint32) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, CKPGUID_UINT32);
    ASSERT_NE(NULL, type);

    uint32_t value = 0;
    nmo_status_t result = nmo_type_value_from_string(&value, type, registry, "42");

    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(42u, value);

    teardown();
}

TEST(type_string, type_value_from_string_uint64) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, CKPGUID_UINT64);
    ASSERT_NE(NULL, type);

    uint64_t value = 0;
    nmo_status_t result = nmo_type_value_from_string(&value, type, registry, "18446744073709551615");

    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(UINT64_MAX, value);

    teardown();
}

TEST(type_string, type_value_from_string_double) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, CKPGUID_DOUBLE);
    ASSERT_NE(NULL, type);

    double value = 0.0;
    nmo_status_t result = nmo_type_value_from_string(&value, type, registry, "3.5");

    ASSERT_EQ(NMO_OK, result);
    ASSERT_TRUE(fabs(value - 3.5) < 0.000001);

    teardown();
}

TEST(type_string, type_value_from_string_string) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, CKPGUID_STRING);
    ASSERT_NE(NULL, type);

    const char *value = NULL;
    nmo_status_t result = nmo_type_value_from_string(&value, type, registry, "\"hello\"");

    ASSERT_EQ(NMO_OK, result);
    ASSERT_NE(NULL, value);
    ASSERT_STR_EQ("hello", value);

    teardown();
}

TEST(type_string, type_value_from_string_none_and_voidbuf_placeholders) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    const nmo_type_descriptor_t *none_type =
        nmo_type_registry_find_by_guid(registry, CKPGUID_NONE);
    ASSERT_NE(NULL, none_type);

    uint8_t placeholder = 0;
    ASSERT_EQ(NMO_OK,
              nmo_type_value_from_string(&placeholder, none_type, registry, "(none)"));

    const nmo_type_descriptor_t *voidbuf_type =
        nmo_type_registry_find_by_guid(registry, CKPGUID_VOIDBUF);
    ASSERT_NE(NULL, voidbuf_type);

    ASSERT_EQ(NMO_OK,
              nmo_type_value_from_string(&placeholder, voidbuf_type, registry, "<voidbuf>"));

    teardown();
}

TEST(type_string, type_value_from_string_uint8_overflow) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, CKPGUID_UINT8);
    ASSERT_NE(NULL, type);

    uint8_t value = 0;
    nmo_status_t result = nmo_type_value_from_string(&value, type, registry, "300");

    ASSERT_NE(NMO_OK, result);

    teardown();
}

TEST(type_string, registered_same_size_derived_type_inherits_base_vtable_before_category_default) {
    setup();

    static const nmo_type_vtable_t base_vtable = {
        .to_string = test_base_alias_to_string,
        .from_string = test_base_alias_from_string,
    };

    nmo_guid_t base_guid = NMO_GUID(0xDEADBEEFu, 0x00000021u);
    nmo_type_descriptor_t base_desc = {
        .guid = base_guid,
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_STRUCT,
        .flags = 0,
        .name = "BaseStringStruct",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(uint32_t),
        .alignment = (uint32_t)alignof(uint32_t),
        .fields = NULL,
        .field_count = 0,
        .vtable = &base_vtable,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &base_desc));
    const nmo_type_descriptor_t *base =
        nmo_type_registry_find_by_guid(registry, base_desc.guid);
    ASSERT_NE(NULL, base);
    ASSERT_NE(NULL, base->vtable);

    nmo_type_descriptor_t derived_desc = base_desc;
    derived_desc.guid = NMO_GUID(0xDEADBEEFu, 0x00000022u);
    derived_desc.name = "DerivedStringStruct";
    derived_desc.base_type = base_guid;
    derived_desc.vtable = NULL;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &derived_desc));

    const nmo_type_descriptor_t *derived =
        nmo_type_registry_find_by_guid(registry, derived_desc.guid);
    ASSERT_NE(NULL, derived);
    ASSERT_NE(NULL, derived->vtable);
    ASSERT_EQ(base->vtable->to_string, derived->vtable->to_string);
    ASSERT_EQ(base->vtable->from_string, derived->vtable->from_string);

    uint32_t value = 0u;
    char buffer[64];
    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(
        &value, derived, registry, buffer, sizeof(buffer)));
    ASSERT_STR_EQ("base-vtable", buffer);
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(
        &value, derived, registry, "base-vtable"));
    ASSERT_EQ(99u, value);

    teardown();
}

TEST(type_string, registered_enum_alias_without_explicit_vtable_inherits_base_vtable) {
    setup();

    static const nmo_type_vtable_t base_vtable = {
        .to_string = test_base_alias_to_string,
        .from_string = test_base_alias_from_string,
    };

    nmo_guid_t base_guid = NMO_GUID(0xDEADBEEFu, 0x00000024u);
    nmo_type_descriptor_t base_desc = {
        .guid = base_guid,
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_SCALAR,
        .flags = 0,
        .name = "BaseStringScalar",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(uint32_t),
        .alignment = (uint32_t)alignof(uint32_t),
        .fields = NULL,
        .field_count = 0,
        .vtable = &base_vtable,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &base_desc));

    nmo_type_descriptor_t alias_desc = base_desc;
    alias_desc.guid = NMO_GUID(0xDEADBEEFu, 0x00000025u);
    alias_desc.name = "EnumAliasWithBaseValueSemantics";
    alias_desc.category = NMO_TYPE_CATEGORY_ENUM;
    alias_desc.base_type = base_guid;
    alias_desc.vtable = NULL;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &alias_desc));

    const nmo_type_descriptor_t *base =
        nmo_type_registry_find_by_guid(registry, base_desc.guid);
    const nmo_type_descriptor_t *alias =
        nmo_type_registry_find_by_guid(registry, alias_desc.guid);
    ASSERT_NE(NULL, base);
    ASSERT_NE(NULL, alias);
    ASSERT_NE(NULL, alias->vtable);
    ASSERT_EQ(base->vtable->to_string, alias->vtable->to_string);
    ASSERT_EQ(base->vtable->from_string, alias->vtable->from_string);

    uint32_t value = 0u;
    char buffer[64];
    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(
        &value, alias, registry, buffer, sizeof(buffer)));
    ASSERT_STR_EQ("base-vtable", buffer);

    teardown();
}

TEST(type_string, child_registered_before_base_inherits_base_vtable_after_base_registration) {
    setup();

    static const nmo_type_vtable_t base_vtable = {
        .to_string = test_base_alias_to_string,
        .from_string = test_base_alias_from_string,
    };

    nmo_guid_t base_guid = NMO_GUID(0xDEADBEEFu, 0x00000031u);
    nmo_guid_t child_guid = NMO_GUID(0xDEADBEEFu, 0x00000032u);

    nmo_type_descriptor_t child_desc = {
        .guid = child_guid,
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_SCALAR,
        .flags = 0,
        .name = "LateValueAlias",
        .description = NULL,
        .base_type = base_guid,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(uint32_t),
        .alignment = (uint32_t)alignof(uint32_t),
        .fields = NULL,
        .field_count = 0,
        .vtable = NULL,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &child_desc));

    const nmo_type_descriptor_t *child =
        nmo_type_registry_find_by_guid(registry, child_guid);
    ASSERT_NE(NULL, child);
    ASSERT_EQ(NULL, child->vtable);

    nmo_type_descriptor_t base_desc = child_desc;
    base_desc.guid = base_guid;
    base_desc.name = "LateValueBase";
    base_desc.base_type = NMO_NULL_GUID;
    base_desc.vtable = &base_vtable;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &base_desc));

    const nmo_type_descriptor_t *base =
        nmo_type_registry_find_by_guid(registry, base_guid);
    child = nmo_type_registry_find_by_guid(registry, child_guid);
    ASSERT_NE(NULL, base);
    ASSERT_NE(NULL, child);
    ASSERT_NE(NULL, child->vtable);
    ASSERT_EQ(base->vtable->to_string, child->vtable->to_string);
    ASSERT_EQ(base->vtable->from_string, child->vtable->from_string);

    uint32_t value = 0u;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(
        &value, child, registry, "base-vtable"));
    ASSERT_EQ(99u, value);

    teardown();
}

TEST(type_string, default_refresh_preserves_explicit_child_vtable) {
    setup();

    static const nmo_type_vtable_t base_vtable = {
        .to_string = test_base_alias_to_string,
        .from_string = test_base_alias_from_string,
    };
    static const nmo_type_vtable_t explicit_vtable = {
        .validate = test_partial_validate,
    };

    nmo_guid_t base_guid = NMO_GUID(0xDEADBEEFu, 0x00000033u);
    nmo_guid_t child_guid = NMO_GUID(0xDEADBEEFu, 0x00000034u);

    nmo_type_descriptor_t child_desc = {
        .guid = child_guid,
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_SCALAR,
        .flags = 0,
        .name = "ExplicitLateAlias",
        .description = NULL,
        .base_type = base_guid,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(uint32_t),
        .alignment = (uint32_t)alignof(uint32_t),
        .fields = NULL,
        .field_count = 0,
        .vtable = &explicit_vtable,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &child_desc));

    nmo_type_descriptor_t base_desc = child_desc;
    base_desc.guid = base_guid;
    base_desc.name = "ExplicitLateBase";
    base_desc.base_type = NMO_NULL_GUID;
    base_desc.vtable = &base_vtable;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &base_desc));

    const nmo_type_descriptor_t *child =
        nmo_type_registry_find_by_guid(registry, child_guid);
    ASSERT_NE(NULL, child);
    ASSERT_NE(NULL, child->vtable);
    ASSERT_EQ(&test_partial_validate, child->vtable->validate);
    ASSERT_EQ(&test_base_alias_from_string, child->vtable->from_string);
    ASSERT_NE(NULL, child->ext);
    ASSERT_EQ(NMO_TYPE_VTABLE_SOURCE_MERGED_DEFAULT, child->ext->vtable_source);

    teardown();
}

TEST(type_string, direct_enum_registration_uses_metadata_default_vtable_source) {
    setup();

    nmo_enum_value_def_t values[] = {
        { .name = "Named", .value = 11, .description = NULL },
    };
    nmo_enum_type_def_t enum_def = {
        .name = "DirectMetadataEnum",
        .description = NULL,
        .guid = NMO_GUID(0xDEADBEEFu, 0x00000035u),
        .values = values,
        .value_count = 1,
        .default_value = 0,
    };
    nmo_guid_t guid = NMO_NULL_GUID;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register_enum(registry, &enum_def, &guid));

    const nmo_type_descriptor_t *type =
        nmo_type_registry_find_by_guid(registry, guid);
    ASSERT_NE(NULL, type);
    ASSERT_NE(NULL, type->vtable);
    ASSERT_NE(NULL, type->vtable->from_string);
    ASSERT_NE(NULL, type->ext);
    ASSERT_EQ(NMO_TYPE_VTABLE_SOURCE_METADATA_DEFAULT, type->ext->vtable_source);

    int32_t value = 0;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&value, type, registry, "Named"));
    ASSERT_EQ(11, value);

    teardown();
}

TEST(type_string, enum_metadata_registration_binds_enum_vtable_over_base_default) {
    setup();

    static const nmo_type_vtable_t base_vtable = {
        .to_string = test_base_alias_to_string,
        .from_string = test_base_alias_from_string,
    };

    nmo_guid_t base_guid = NMO_GUID(0xDEADBEEFu, 0x00000026u);
    nmo_type_descriptor_t base_desc = {
        .guid = base_guid,
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_SCALAR,
        .flags = 0,
        .name = "BaseEnumStorage",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(int32_t),
        .alignment = (uint32_t)alignof(int32_t),
        .fields = NULL,
        .field_count = 0,
        .vtable = &base_vtable,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &base_desc));

    nmo_type_descriptor_t enum_desc = base_desc;
    enum_desc.guid = NMO_GUID(0xDEADBEEFu, 0x00000027u);
    enum_desc.name = "MetadataEnum";
    enum_desc.category = NMO_TYPE_CATEGORY_ENUM;
    enum_desc.base_type = base_guid;
    enum_desc.vtable = NULL;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &enum_desc));

    const nmo_type_descriptor_t *registered =
        nmo_type_registry_find_by_guid(registry, enum_desc.guid);
    ASSERT_NE(NULL, registered);
    ASSERT_NE(NULL, registered->vtable);

    nmo_enum_descriptor_t values[] = {
        { .name = "Named", .value = 7, .description = NULL, .flags = 0 },
    };
    nmo_specialized_metadata_t metadata;
    memset(&metadata, 0, sizeof(metadata));
    metadata.type_id = registered->id;
    metadata.metadata_type = NMO_METADATA_TYPE_ENUM;
    metadata.enum_meta.values = values;
    metadata.enum_meta.value_count = 1;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register_metadata(registry, &metadata));

    registered = nmo_type_registry_find_by_guid(registry, enum_desc.guid);
    ASSERT_NE(NULL, registered);
    ASSERT_NE(NULL, registered->vtable);
    ASSERT_NE(base_vtable.from_string, registered->vtable->from_string);

    int32_t value = 0;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&value, registered, registry, "Named"));
    ASSERT_EQ(7, value);

    teardown();
}

TEST(type_string, enum_metadata_registration_preserves_explicit_vtable_matching_base) {
    setup();

    static const nmo_type_vtable_t base_vtable = {
        .to_string = test_base_alias_to_string,
        .from_string = test_base_alias_from_string,
    };

    nmo_guid_t base_guid = NMO_GUID(0xDEADBEEFu, 0x00000028u);
    nmo_type_descriptor_t base_desc = {
        .guid = base_guid,
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_SCALAR,
        .flags = 0,
        .name = "ExplicitBaseStorage",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(uint32_t),
        .alignment = (uint32_t)alignof(uint32_t),
        .fields = NULL,
        .field_count = 0,
        .vtable = &base_vtable,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &base_desc));

    nmo_type_descriptor_t enum_desc = base_desc;
    enum_desc.guid = NMO_GUID(0xDEADBEEFu, 0x00000029u);
    enum_desc.name = "ExplicitEnumUsesBaseVtable";
    enum_desc.category = NMO_TYPE_CATEGORY_ENUM;
    enum_desc.base_type = base_guid;
    enum_desc.vtable = &base_vtable;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &enum_desc));

    const nmo_type_descriptor_t *registered =
        nmo_type_registry_find_by_guid(registry, enum_desc.guid);
    ASSERT_NE(NULL, registered);
    ASSERT_EQ(&base_vtable, registered->vtable);

    nmo_enum_descriptor_t values[] = {
        { .name = "Named", .value = 7, .description = NULL, .flags = 0 },
    };
    nmo_specialized_metadata_t metadata;
    memset(&metadata, 0, sizeof(metadata));
    metadata.type_id = registered->id;
    metadata.metadata_type = NMO_METADATA_TYPE_ENUM;
    metadata.enum_meta.values = values;
    metadata.enum_meta.value_count = 1;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register_metadata(registry, &metadata));

    registered = nmo_type_registry_find_by_guid(registry, enum_desc.guid);
    ASSERT_NE(NULL, registered);
    ASSERT_NE(NULL, registered->vtable);
    ASSERT_EQ(base_vtable.to_string, registered->vtable->to_string);
    ASSERT_EQ(base_vtable.from_string, registered->vtable->from_string);

    uint32_t value = 0u;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(
        &value, registered, registry, "base-vtable"));
    ASSERT_EQ(99u, value);

    teardown();
}

TEST(type_string, enum_metadata_registration_replaces_previous_default_filled_slots) {
    setup();

    static const nmo_type_vtable_t base_vtable = {
        .to_string = test_base_alias_to_string,
        .from_string = test_base_alias_from_string,
    };
    static const nmo_type_vtable_t partial_vtable = {
        .validate = test_partial_validate,
    };

    nmo_guid_t base_guid = NMO_GUID(0xDEADBEEFu, 0x0000002Au);
    nmo_type_descriptor_t base_desc = {
        .guid = base_guid,
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_SCALAR,
        .flags = 0,
        .name = "DefaultFilledBase",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(uint32_t),
        .alignment = (uint32_t)alignof(uint32_t),
        .fields = NULL,
        .field_count = 0,
        .vtable = &base_vtable,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &base_desc));

    nmo_type_descriptor_t enum_desc = base_desc;
    enum_desc.guid = NMO_GUID(0xDEADBEEFu, 0x0000002Bu);
    enum_desc.name = "MetadataReplacesDefaultFilledEnum";
    enum_desc.category = NMO_TYPE_CATEGORY_ENUM;
    enum_desc.base_type = base_guid;
    enum_desc.vtable = &partial_vtable;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &enum_desc));

    const nmo_type_descriptor_t *registered =
        nmo_type_registry_find_by_guid(registry, enum_desc.guid);
    ASSERT_NE(NULL, registered);
    ASSERT_NE(NULL, registered->vtable);
    ASSERT_EQ(&test_base_alias_from_string, registered->vtable->from_string);

    nmo_enum_descriptor_t values[] = {
        { .name = "Named", .value = 7, .description = NULL, .flags = 0 },
    };
    nmo_specialized_metadata_t metadata;
    memset(&metadata, 0, sizeof(metadata));
    metadata.type_id = registered->id;
    metadata.metadata_type = NMO_METADATA_TYPE_ENUM;
    metadata.enum_meta.values = values;
    metadata.enum_meta.value_count = 1;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register_metadata(registry, &metadata));

    registered = nmo_type_registry_find_by_guid(registry, enum_desc.guid);
    ASSERT_NE(NULL, registered);
    ASSERT_NE(NULL, registered->vtable);
    ASSERT_EQ(&test_partial_validate, registered->vtable->validate);
    ASSERT_NE(&test_base_alias_from_string, registered->vtable->from_string);

    int32_t value = 0;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&value, registered, registry, "Named"));
    ASSERT_EQ(7, value);

    teardown();
}

TEST(type_string, metadata_unregister_recomputes_to_base_default) {
    setup();

    static const nmo_type_vtable_t base_vtable = {
        .to_string = test_base_alias_to_string,
        .from_string = test_base_alias_from_string,
    };

    nmo_guid_t base_guid = NMO_GUID(0xDEADBEEFu, 0x00000036u);
    nmo_type_descriptor_t base_desc = {
        .guid = base_guid,
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_SCALAR,
        .flags = 0,
        .name = "MetadataRemovalBase",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(int32_t),
        .alignment = (uint32_t)alignof(int32_t),
        .fields = NULL,
        .field_count = 0,
        .vtable = &base_vtable,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &base_desc));

    nmo_type_descriptor_t enum_desc = base_desc;
    enum_desc.guid = NMO_GUID(0xDEADBEEFu, 0x00000037u);
    enum_desc.name = "MetadataRemovalEnum";
    enum_desc.category = NMO_TYPE_CATEGORY_ENUM;
    enum_desc.base_type = base_guid;
    enum_desc.vtable = NULL;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &enum_desc));

    const nmo_type_descriptor_t *registered =
        nmo_type_registry_find_by_guid(registry, enum_desc.guid);
    ASSERT_NE(NULL, registered);

    nmo_enum_descriptor_t values[] = {
        { .name = "Named", .value = 7, .description = NULL, .flags = 0 },
    };
    nmo_specialized_metadata_t metadata;
    memset(&metadata, 0, sizeof(metadata));
    metadata.type_id = registered->id;
    metadata.metadata_type = NMO_METADATA_TYPE_ENUM;
    metadata.enum_meta.values = values;
    metadata.enum_meta.value_count = 1;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register_metadata(registry, &metadata));

    int32_t value = 0;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&value, registered, registry, "Named"));
    ASSERT_EQ(7, value);

    nmo_type_registry_unregister_metadata(registry, registered->id);

    registered = nmo_type_registry_find_by_guid(registry, enum_desc.guid);
    ASSERT_NE(NULL, registered);
    ASSERT_NE(NULL, registered->vtable);
    ASSERT_EQ(&test_base_alias_from_string, registered->vtable->from_string);
    ASSERT_NE(NULL, registered->ext);
    ASSERT_EQ(NMO_TYPE_VTABLE_SOURCE_BASE_DEFAULT, registered->ext->vtable_source);

    uint32_t base_value = 0u;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(
        &base_value, registered, registry, "base-vtable"));
    ASSERT_EQ(99u, base_value);

    teardown();
}

TEST(type_string, metadata_unregister_recomputes_merged_default_slots) {
    setup();

    static const nmo_type_vtable_t base_vtable = {
        .to_string = test_base_alias_to_string,
        .from_string = test_base_alias_from_string,
    };
    static const nmo_type_vtable_t partial_vtable = {
        .validate = test_partial_validate,
    };

    nmo_guid_t base_guid = NMO_GUID(0xDEADBEEFu, 0x00000038u);
    nmo_type_descriptor_t base_desc = {
        .guid = base_guid,
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_SCALAR,
        .flags = 0,
        .name = "MergedRemovalBase",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(uint32_t),
        .alignment = (uint32_t)alignof(uint32_t),
        .fields = NULL,
        .field_count = 0,
        .vtable = &base_vtable,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &base_desc));

    nmo_type_descriptor_t enum_desc = base_desc;
    enum_desc.guid = NMO_GUID(0xDEADBEEFu, 0x00000039u);
    enum_desc.name = "MergedRemovalEnum";
    enum_desc.category = NMO_TYPE_CATEGORY_ENUM;
    enum_desc.base_type = base_guid;
    enum_desc.vtable = &partial_vtable;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &enum_desc));

    const nmo_type_descriptor_t *registered =
        nmo_type_registry_find_by_guid(registry, enum_desc.guid);
    ASSERT_NE(NULL, registered);
    ASSERT_NE(NULL, registered->vtable);
    ASSERT_EQ(&test_base_alias_from_string, registered->vtable->from_string);

    nmo_enum_descriptor_t values[] = {
        { .name = "Named", .value = 7, .description = NULL, .flags = 0 },
    };
    nmo_specialized_metadata_t metadata;
    memset(&metadata, 0, sizeof(metadata));
    metadata.type_id = registered->id;
    metadata.metadata_type = NMO_METADATA_TYPE_ENUM;
    metadata.enum_meta.values = values;
    metadata.enum_meta.value_count = 1;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register_metadata(registry, &metadata));

    int32_t enum_value = 0;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(
        &enum_value, registered, registry, "Named"));
    ASSERT_EQ(7, enum_value);

    nmo_type_registry_unregister_metadata(registry, registered->id);

    registered = nmo_type_registry_find_by_guid(registry, enum_desc.guid);
    ASSERT_NE(NULL, registered);
    ASSERT_NE(NULL, registered->vtable);
    ASSERT_EQ(&test_partial_validate, registered->vtable->validate);
    ASSERT_EQ(&test_base_alias_from_string, registered->vtable->from_string);
    ASSERT_NE(NULL, registered->ext);
    ASSERT_EQ(NMO_TYPE_VTABLE_SOURCE_MERGED_DEFAULT, registered->ext->vtable_source);

    uint32_t base_value = 0u;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(
        &base_value, registered, registry, "base-vtable"));
    ASSERT_EQ(99u, base_value);

    teardown();
}

TEST(type_string, base_unregister_clears_inherited_default_vtable) {
    setup();

    static const nmo_type_vtable_t base_vtable = {
        .to_string = test_base_alias_to_string,
        .from_string = test_base_alias_from_string,
    };

    nmo_guid_t base_guid = NMO_GUID(0xDEADBEEFu, 0x0000003Au);
    nmo_guid_t child_guid = NMO_GUID(0xDEADBEEFu, 0x0000003Bu);
    nmo_type_descriptor_t base_desc = {
        .guid = base_guid,
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_SCALAR,
        .flags = 0,
        .name = "RemovedBase",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(uint32_t),
        .alignment = (uint32_t)alignof(uint32_t),
        .fields = NULL,
        .field_count = 0,
        .vtable = &base_vtable,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &base_desc));

    nmo_type_descriptor_t child_desc = base_desc;
    child_desc.guid = child_guid;
    child_desc.name = "ChildLosesRemovedBase";
    child_desc.base_type = base_guid;
    child_desc.vtable = NULL;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &child_desc));

    const nmo_type_descriptor_t *child =
        nmo_type_registry_find_by_guid(registry, child_guid);
    ASSERT_NE(NULL, child);
    ASSERT_EQ(&test_base_alias_from_string, child->vtable->from_string);

    ASSERT_EQ(NMO_OK, nmo_type_registry_unregister(registry, base_guid));

    child = nmo_type_registry_find_by_guid(registry, child_guid);
    ASSERT_NE(NULL, child);
    ASSERT_EQ(NULL, child->vtable);

    uint32_t value = 0u;
    ASSERT_EQ(NMO_ERR_NOT_IMPLEMENTED, nmo_type_value_from_string(
        &value, child, registry, "base-vtable"));

    teardown();
}

TEST(type_string, merged_default_vtable_is_released_with_registry) {
    nmo_allocator_stats_t stats = {0};
    nmo_allocator_tracking_t tracking;
    nmo_allocator_t tracking_allocator =
        nmo_allocator_tracking_init(&tracking, nmo_allocator_default(), &stats);

    nmo_arena_t *tracked_arena = nmo_arena_create(NULL, 65536);
    ASSERT_NE(NULL, tracked_arena);
    nmo_type_registry_t *tracked_registry =
        nmo_type_registry_create_ex(tracked_arena, tracking_allocator);
    ASSERT_NE(NULL, tracked_registry);

    static const nmo_type_vtable_t partial_vtable = {
        .validate = test_partial_validate,
    };
    nmo_type_descriptor_t desc = {
        .guid = NMO_GUID(0xDEADBEEFu, 0x00000023u),
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_OBJECT_REF,
        .flags = 0,
        .name = "PartialObjRef",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(uint32_t),
        .alignment = (uint32_t)alignof(uint32_t),
        .fields = NULL,
        .field_count = 0,
        .vtable = &partial_vtable,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(tracked_registry, &desc));

    const nmo_type_descriptor_t *registered =
        nmo_type_registry_find_by_guid(tracked_registry, desc.guid);
    ASSERT_NE(NULL, registered);
    ASSERT_NE(&partial_vtable, registered->vtable);
    ASSERT_NE(NULL, registered->vtable);
    ASSERT_EQ(&test_partial_validate, registered->vtable->validate);
    ASSERT_NE(NULL, registered->vtable->from_string);

    nmo_type_registry_destroy(tracked_registry);
    nmo_arena_destroy(tracked_arena);
    ASSERT_EQ((size_t)0, stats.current_bytes);
    ASSERT_EQ(stats.total_allocations, stats.total_frees);
}

TEST(type_string, metadata_register_rejects_finalized_registry) {
    setup();

    nmo_type_descriptor_t desc = {
        .guid = NMO_GUID(0xDEADBEEFu, 0x0000003Cu),
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_ENUM,
        .flags = 0,
        .name = "FinalizedMetadataEnum",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(int32_t),
        .alignment = (uint32_t)alignof(int32_t),
        .fields = NULL,
        .field_count = 0,
        .vtable = NULL,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &desc));

    const nmo_type_descriptor_t *registered =
        nmo_type_registry_find_by_guid(registry, desc.guid);
    ASSERT_NE(NULL, registered);
    ASSERT_EQ(NMO_SPECIALIZED_INDEX_INVALID, registered->specialized_index);
    ASSERT_EQ(NMO_OK, nmo_type_registry_finalize(registry));

    nmo_enum_descriptor_t values[] = {
        { .name = "Named", .value = 7, .description = NULL, .flags = 0 },
    };
    nmo_specialized_metadata_t metadata;
    memset(&metadata, 0, sizeof(metadata));
    metadata.type_id = registered->id;
    metadata.metadata_type = NMO_METADATA_TYPE_ENUM;
    metadata.enum_meta.values = values;
    metadata.enum_meta.value_count = 1;

    ASSERT_EQ(NMO_ERR_INVALID_STATE,
              nmo_type_registry_register_metadata(registry, &metadata));
    ASSERT_EQ(NMO_SPECIALIZED_INDEX_INVALID, registered->specialized_index);
    ASSERT_EQ(NULL, nmo_type_registry_get_metadata(registry, registered->id));

    teardown();
}

TEST(type_string, metadata_unregister_is_noop_after_finalize) {
    setup();

    nmo_type_descriptor_t desc = {
        .guid = NMO_GUID(0xDEADBEEFu, 0x0000003Du),
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_ENUM,
        .flags = 0,
        .name = "FinalizedMetadataRemovalEnum",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(int32_t),
        .alignment = (uint32_t)alignof(int32_t),
        .fields = NULL,
        .field_count = 0,
        .vtable = NULL,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &desc));

    const nmo_type_descriptor_t *registered =
        nmo_type_registry_find_by_guid(registry, desc.guid);
    ASSERT_NE(NULL, registered);

    nmo_enum_descriptor_t values[] = {
        { .name = "Named", .value = 7, .description = NULL, .flags = 0 },
    };
    nmo_specialized_metadata_t metadata;
    memset(&metadata, 0, sizeof(metadata));
    metadata.type_id = registered->id;
    metadata.metadata_type = NMO_METADATA_TYPE_ENUM;
    metadata.enum_meta.values = values;
    metadata.enum_meta.value_count = 1;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register_metadata(registry, &metadata));
    ASSERT_NE(NULL, nmo_type_registry_get_metadata(registry, registered->id));

    ASSERT_EQ(NMO_OK, nmo_type_registry_finalize(registry));
    nmo_type_registry_unregister_metadata(registry, registered->id);

    ASSERT_NE(NULL, nmo_type_registry_get_metadata(registry, registered->id));
    ASSERT_NE(NMO_SPECIALIZED_INDEX_INVALID, registered->specialized_index);

    int32_t value = 0;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(
        &value, registered, registry, "Named"));
    ASSERT_EQ(7, value);

    teardown();
}

TEST(type_string, finalized_registry_destroy_releases_metadata) {
    nmo_allocator_stats_t stats = {0};
    nmo_allocator_tracking_t tracking;
    nmo_allocator_t tracking_allocator =
        nmo_allocator_tracking_init(&tracking, nmo_allocator_default(), &stats);

    nmo_arena_t *tracked_arena = nmo_arena_create(NULL, 65536);
    ASSERT_NE(NULL, tracked_arena);
    nmo_type_registry_t *tracked_registry =
        nmo_type_registry_create_ex(tracked_arena, tracking_allocator);
    ASSERT_NE(NULL, tracked_registry);

    nmo_type_descriptor_t desc = {
        .guid = NMO_GUID(0xDEADBEEFu, 0x0000003Eu),
        .id = NMO_TYPE_ID_INVALID,
        .category = NMO_TYPE_CATEGORY_ENUM,
        .name = "FinalizedDestroyMetadataEnum",
        .size = (uint32_t)sizeof(int32_t),
        .alignment = (uint32_t)alignof(int32_t),
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .creator_plugin_guid = NMO_NULL_GUID,
        .valid = true,
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(tracked_registry, &desc));

    const nmo_type_descriptor_t *registered =
        nmo_type_registry_find_by_guid(tracked_registry, desc.guid);
    ASSERT_NE(NULL, registered);

    nmo_enum_descriptor_t values[] = {
        { .name = "Named", .value = 7, .description = "Named value", .flags = 0 },
    };
    nmo_specialized_metadata_t metadata = {0};
    metadata.type_id = registered->id;
    metadata.metadata_type = NMO_METADATA_TYPE_ENUM;
    metadata.enum_meta.values = values;
    metadata.enum_meta.value_count = 1;
    ASSERT_EQ(NMO_OK,
              nmo_type_registry_register_metadata(tracked_registry, &metadata));
    ASSERT_EQ(NMO_OK, nmo_type_registry_finalize(tracked_registry));

    nmo_type_registry_destroy(tracked_registry);
    nmo_arena_destroy(tracked_arena);

    ASSERT_EQ((size_t)0, stats.current_bytes);
    ASSERT_EQ(stats.total_allocations, stats.total_frees);
}

TEST(type_string, metadata_copy_failure_releases_partial_copy) {
    metadata_fail_allocator_state_t state = {
        .base = nmo_allocator_default(),
        .fail_on_call = SIZE_MAX,
    };
    nmo_allocator_t failing_allocator = nmo_allocator_custom(
        metadata_fail_alloc, metadata_fail_free, &state);

    nmo_arena_t *tracked_arena = nmo_arena_create(NULL, 65536);
    ASSERT_NE(NULL, tracked_arena);
    nmo_type_registry_t *tracked_registry =
        nmo_type_registry_create_ex(tracked_arena, failing_allocator);
    ASSERT_NE(NULL, tracked_registry);

    nmo_type_descriptor_t desc = {
        .guid = NMO_GUID(0xDEADBEEFu, 0x0000003Fu),
        .id = NMO_TYPE_ID_INVALID,
        .category = NMO_TYPE_CATEGORY_ENUM,
        .name = "FailingMetadataEnum",
        .size = (uint32_t)sizeof(int32_t),
        .alignment = (uint32_t)alignof(int32_t),
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .creator_plugin_guid = NMO_NULL_GUID,
        .valid = true,
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(tracked_registry, &desc));

    const nmo_type_descriptor_t *registered =
        nmo_type_registry_find_by_guid(tracked_registry, desc.guid);
    ASSERT_NE(NULL, registered);

    nmo_enum_descriptor_t values[] = {
        { .name = "First", .value = 1, .description = "First value", .flags = 0 },
        { .name = "Second", .value = 2, .description = "Second value", .flags = 0 },
    };
    nmo_specialized_metadata_t metadata = {0};
    metadata.type_id = registered->id;
    metadata.metadata_type = NMO_METADATA_TYPE_ENUM;
    metadata.enum_meta.values = values;
    metadata.enum_meta.value_count = 2;

    state.fail_on_call = state.alloc_calls + 4u;
    ASSERT_EQ(NMO_ERR_NOMEM,
              nmo_type_registry_register_metadata(tracked_registry, &metadata));
    state.fail_on_call = SIZE_MAX;
    ASSERT_EQ(NULL,
              nmo_type_registry_get_metadata(tracked_registry, registered->id));

    nmo_type_registry_destroy(tracked_registry);
    nmo_arena_destroy(tracked_arena);

    ASSERT_EQ(state.successful_allocations, state.frees);
}

TEST(type_string, base_default_inheritance_only_fills_string_slots) {
    setup();

    static const nmo_type_vtable_t base_vtable = {
        .create = test_default_create,
        .hash = test_default_hash,
        .to_string = test_base_alias_to_string,
        .from_string = test_base_alias_from_string,
    };

    nmo_guid_t base_guid = NMO_GUID(0xDEADBEEFu, 0x0000003Eu);
    nmo_guid_t child_guid = NMO_GUID(0xDEADBEEFu, 0x0000003Fu);
    nmo_type_descriptor_t base_desc = {
        .guid = base_guid,
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_SCALAR,
        .flags = 0,
        .name = "StringSlotBase",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(uint32_t),
        .alignment = (uint32_t)alignof(uint32_t),
        .fields = NULL,
        .field_count = 0,
        .vtable = &base_vtable,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &base_desc));

    nmo_type_descriptor_t child_desc = base_desc;
    child_desc.guid = child_guid;
    child_desc.name = "StringSlotChild";
    child_desc.base_type = base_guid;
    child_desc.vtable = NULL;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &child_desc));

    const nmo_type_descriptor_t *child =
        nmo_type_registry_find_by_guid(registry, child_guid);
    ASSERT_NE(NULL, child);
    ASSERT_NE(NULL, child->vtable);
    ASSERT_EQ(&test_base_alias_to_string, child->vtable->to_string);
    ASSERT_EQ(&test_base_alias_from_string, child->vtable->from_string);
    ASSERT_EQ(NULL, child->vtable->create);
    ASSERT_EQ(NULL, child->vtable->hash);

    teardown();
}

TEST(type_string, merged_category_default_only_fills_string_slots) {
    setup();

    static const nmo_type_vtable_t partial_vtable = {
        .validate = test_partial_validate,
    };

    nmo_type_descriptor_t desc = {
        .guid = NMO_GUID(0xDEADBEEFu, 0x00000040u),
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_OBJECT_REF,
        .flags = 0,
        .name = "PartialObjectRef",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(uint32_t),
        .alignment = (uint32_t)alignof(uint32_t),
        .fields = NULL,
        .field_count = 0,
        .vtable = &partial_vtable,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &desc));

    const nmo_type_descriptor_t *registered =
        nmo_type_registry_find_by_guid(registry, desc.guid);
    ASSERT_NE(NULL, registered);
    ASSERT_NE(NULL, registered->vtable);
    ASSERT_EQ(&test_partial_validate, registered->vtable->validate);
    ASSERT_NE(NULL, registered->vtable->to_string);
    ASSERT_NE(NULL, registered->vtable->from_string);
    ASSERT_EQ(NULL, registered->vtable->create);
    ASSERT_EQ(NULL, registered->vtable->destroy);
    ASSERT_EQ(NULL, registered->vtable->copy);

    teardown();
}

TEST(type_string, type_value_from_string_rejects_scalar_without_vtable) {
    setup();

    nmo_type_descriptor_t desc = {
        .guid = NMO_GUID(0xDEADBEEFu, 0x00000011u),
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_SCALAR,
        .flags = 0,
        .name = "UnhandledScalar",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(int32_t),
        .alignment = (uint32_t)alignof(int32_t),
        .fields = NULL,
        .field_count = 0,
        .vtable = NULL,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL
    };

    ASSERT_EQ(NMO_OK, nmo_type_registry_register(registry, &desc));

    const nmo_type_descriptor_t *type =
        nmo_type_registry_find_by_guid(registry, desc.guid);
    ASSERT_NE(NULL, type);
    ASSERT_EQ(NULL, type->vtable);

    int32_t value = 0;
    ASSERT_EQ(NMO_ERR_NOT_IMPLEMENTED,
              nmo_type_value_from_string(&value, type, registry, "42"));

    teardown();
}

/* ============================================================================
 * Main Test Runner
 * ============================================================================ */

TEST_MAIN_BEGIN()
    // Float tests
    REGISTER_TEST(type_string, vtable_source_public_values_are_stable);
    REGISTER_TEST(type_string, float_to_string_normal);
    REGISTER_TEST(type_string, float_to_string_negative);
    REGISTER_TEST(type_string, float_to_string_nan);
    REGISTER_TEST(type_string, float_to_string_infinity);
    REGISTER_TEST(type_string, float_from_string_normal);
    REGISTER_TEST(type_string, float_from_string_scientific);
    REGISTER_TEST(type_string, float_from_string_nan);
    REGISTER_TEST(type_string, float_roundtrip);
    
    // Int tests
    REGISTER_TEST(type_string, int_to_string_decimal);
    REGISTER_TEST(type_string, int_to_string_negative);
    REGISTER_TEST(type_string, int_from_string_decimal);
    REGISTER_TEST(type_string, int_from_string_hex);
    REGISTER_TEST(type_string, int_from_string_negative);
    REGISTER_TEST(type_string, int_roundtrip_decimal);
    
    // Bool tests
    REGISTER_TEST(type_string, bool_to_string_true);
    REGISTER_TEST(type_string, bool_to_string_false);
    REGISTER_TEST(type_string, bool_from_string_true);
    REGISTER_TEST(type_string, bool_from_string_false);
    REGISTER_TEST(type_string, bool_from_string_one);
    REGISTER_TEST(type_string, bool_from_string_zero);
    REGISTER_TEST(type_string, bool_roundtrip);
    REGISTER_TEST(type_string, type_value_from_string_bool_writes_int_sized_value);
    REGISTER_TEST(type_string, type_value_bool_uses_full_int_sized_value);
    
    // Vector tests
    REGISTER_TEST(type_string, vector_to_string);
    REGISTER_TEST(type_string, vector_from_string);
    REGISTER_TEST(type_string, vector_from_string_spaces);
    REGISTER_TEST(type_string, vector_roundtrip);
    
    // Quaternion tests
    REGISTER_TEST(type_string, quaternion_to_string);
    REGISTER_TEST(type_string, quaternion_from_string);
    REGISTER_TEST(type_string, quaternion_roundtrip);

    // Virtools default text tests
    REGISTER_TEST(type_string, angle_from_string_turns_and_degrees);
    REGISTER_TEST(type_string, angle_roundtrip_through_degrees);
    REGISTER_TEST(type_string, color_from_string_bytes);
    REGISTER_TEST(type_string, vectors_from_string_without_parentheses);
    
    // Enum tests
    REGISTER_TEST(type_string, enum_to_string_by_name);
    REGISTER_TEST(type_string, enum_to_string_unknown_value);
    REGISTER_TEST(type_string, enum_from_string_by_name);
    REGISTER_TEST(type_string, enum_from_string_by_value);
    REGISTER_TEST(type_string, enum_roundtrip);
    
    // Flags tests
    REGISTER_TEST(type_string, flags_to_string_by_names);
    REGISTER_TEST(type_string, flags_to_string_stays_in_short_buffers);
    REGISTER_TEST(type_string, flags_to_string_unknown_bits);
    REGISTER_TEST(type_string, flags_from_string_by_names);
    REGISTER_TEST(type_string, flags_from_string_by_hex);
    REGISTER_TEST(type_string, flags_roundtrip);
    
    // String escape/unescape tests
    REGISTER_TEST(type_string, string_escape_simple);
    REGISTER_TEST(type_string, string_escape_with_quotes);
    REGISTER_TEST(type_string, string_escape_with_newline);
    REGISTER_TEST(type_string, string_unescape_simple);
    REGISTER_TEST(type_string, string_unescape_with_quotes);
    REGISTER_TEST(type_string, string_unescape_with_newline);
    REGISTER_TEST(type_string, string_escape_unescape_roundtrip);
    
    // Object ID tests
    REGISTER_TEST(type_string, object_id_to_string);
    REGISTER_TEST(type_string, object_id_from_string);
    REGISTER_TEST(type_string, object_id_roundtrip);
    REGISTER_TEST(type_string, reflected_ref_field_get_set_is_atomic);
    REGISTER_TEST(type_string, packed_color_field_uses_argb_hex);
    REGISTER_TEST(type_string, type_value_to_string_object_id);
    REGISTER_TEST(type_string, type_value_to_string_struct_with_object_id_field);
    REGISTER_TEST(type_string, type_value_from_string_struct_with_reflected_fields);
    REGISTER_TEST(type_string, type_value_to_string_object_ref_with_fields);
    REGISTER_TEST(type_string, type_value_to_string_pointer_array_uses_metadata_count);
    REGISTER_TEST(type_string, type_field_to_string_reports_array_count_not_storage_bytes);
    REGISTER_TEST(type_string, type_field_to_string_pointer_array_uses_metadata_count);
    REGISTER_TEST(type_string, type_field_to_string_describes_pointer_scalars_by_type);
    REGISTER_TEST(type_string, type_value_to_string_nmo_array_uses_array_count);
    REGISTER_TEST(type_string, type_value_to_string_empty_nmo_array_reports_zero_count);
    REGISTER_TEST(type_string, type_value_to_string_uint16);
    REGISTER_TEST(type_string, type_value_to_string_guid);
    REGISTER_TEST(type_string, type_value_to_string_string_quotes);
    REGISTER_TEST(type_string, type_value_from_string_uint32);
    REGISTER_TEST(type_string, type_value_from_string_uint64);
    REGISTER_TEST(type_string, type_value_from_string_double);
    REGISTER_TEST(type_string, type_value_from_string_string);
    REGISTER_TEST(type_string, type_value_from_string_none_and_voidbuf_placeholders);
    REGISTER_TEST(type_string, type_value_from_string_uint8_overflow);
    REGISTER_TEST(type_string, registered_same_size_derived_type_inherits_base_vtable_before_category_default);
    REGISTER_TEST(type_string, registered_enum_alias_without_explicit_vtable_inherits_base_vtable);
    REGISTER_TEST(type_string, child_registered_before_base_inherits_base_vtable_after_base_registration);
    REGISTER_TEST(type_string, default_refresh_preserves_explicit_child_vtable);
    REGISTER_TEST(type_string, direct_enum_registration_uses_metadata_default_vtable_source);
    REGISTER_TEST(type_string, enum_metadata_registration_binds_enum_vtable_over_base_default);
    REGISTER_TEST(type_string, enum_metadata_registration_preserves_explicit_vtable_matching_base);
    REGISTER_TEST(type_string, enum_metadata_registration_replaces_previous_default_filled_slots);
    REGISTER_TEST(type_string, metadata_unregister_recomputes_to_base_default);
    REGISTER_TEST(type_string, metadata_unregister_recomputes_merged_default_slots);
    REGISTER_TEST(type_string, base_unregister_clears_inherited_default_vtable);
    REGISTER_TEST(type_string, merged_default_vtable_is_released_with_registry);
    REGISTER_TEST(type_string, metadata_register_rejects_finalized_registry);
    REGISTER_TEST(type_string, metadata_unregister_is_noop_after_finalize);
    REGISTER_TEST(type_string, finalized_registry_destroy_releases_metadata);
    REGISTER_TEST(type_string, metadata_copy_failure_releases_partial_copy);
    REGISTER_TEST(type_string, base_default_inheritance_only_fills_string_slots);
    REGISTER_TEST(type_string, merged_category_default_only_fills_string_slots);
    REGISTER_TEST(type_string, type_value_from_string_rejects_scalar_without_vtable);
    REGISTER_TEST(type_string, type_value_from_string_guid);
    REGISTER_TEST(type_string, type_value_from_string_angle_fallback);
    REGISTER_TEST(type_string, type_value_roundtrip_rect);
    REGISTER_TEST(type_string, type_value_from_string_rect_accepts_virtools_margin_pair);
    REGISTER_TEST(type_string, type_value_roundtrip_box);
    REGISTER_TEST(type_string, type_value_roundtrip_eulerangles);
TEST_MAIN_END()
