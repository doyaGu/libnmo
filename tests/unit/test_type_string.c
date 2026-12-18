/**
 * @file test_type_string.c
 * @brief Table-driven unit tests for type string conversion, reflection, and vtable inheritance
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

#define ARR_LEN(a) (sizeof(a) / sizeof((a)[0]))

/* ============================================================================
 * Fixture & Helpers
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
    metadata_fail_allocator_state_t *state = (metadata_fail_allocator_state_t *)user_data;
    if (state->alloc_calls++ == state->fail_on_call) {
        return NULL;
    }
    void *ptr = nmo_alloc(&state->base, size, alignment);
    if (ptr) {
        state->successful_allocations++;
    }
    return ptr;
}

static void metadata_fail_free(void *user_data, void *ptr) {
    metadata_fail_allocator_state_t *state = (metadata_fail_allocator_state_t *)user_data;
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
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, guid);
    if (!type) {
        if (nmo_register_builtin_types(registry) != NMO_OK) {
            return NULL;
        }
        type = nmo_type_registry_find_by_guid(registry, guid);
    }
    return type;
}

static nmo_status_t test_builtin_to_string(
    nmo_guid_t guid, const void *value, char *buffer, size_t buffer_size)
{
    const nmo_type_descriptor_t *type = test_builtin_type(guid);
    return type ? nmo_type_value_to_string(value, type, registry, buffer, buffer_size)
                : NMO_ERR_NOT_FOUND;
}

static nmo_status_t test_builtin_from_string(
    nmo_guid_t guid, void *value, const char *string)
{
    const nmo_type_descriptor_t *type = test_builtin_type(guid);
    return type ? nmo_type_value_from_string(value, type, registry, string)
                : NMO_ERR_NOT_FOUND;
}

static nmo_type_descriptor_t make_type_desc(
    nmo_guid_t guid, const char *name, nmo_type_category_t category,
    uint32_t size, uint32_t alignment, nmo_guid_t base_type,
    const nmo_type_field_t *fields, size_t field_count,
    const nmo_type_vtable_t *vtable)
{
    return (nmo_type_descriptor_t){
        .guid = guid,
        .id = NMO_TYPE_ID_INVALID,
        .category = category,
        .name = name,
        .base_type = base_type,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = size,
        .alignment = alignment,
        .fields = fields,
        .field_count = field_count,
        .vtable = vtable,
        .creator_plugin_guid = NMO_NULL_GUID,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
    };
}

static const nmo_type_descriptor_t *register_custom_type(
    nmo_type_registry_t *reg, const nmo_type_descriptor_t *desc)
{
    if (nmo_type_registry_register(reg, desc) != NMO_OK) {
        return NULL;
    }
    return nmo_type_registry_find_by_guid(reg, desc->guid);
}

static nmo_status_t register_single_enum_meta(
    nmo_type_registry_t *reg, nmo_type_id_t type_id,
    const char *name, int32_t val, const char *desc_text)
{
    nmo_enum_descriptor_t values[] = {
        { .name = name, .value = val, .description = desc_text, .flags = 0 },
    };
    nmo_specialized_metadata_t metadata;
    memset(&metadata, 0, sizeof(metadata));
    metadata.type_id = type_id;
    metadata.metadata_type = NMO_METADATA_TYPE_ENUM;
    metadata.enum_meta.values = values;
    metadata.enum_meta.value_count = 1;
    return nmo_type_registry_register_metadata(reg, &metadata);
}

typedef struct test_inline_array_t {
    uint32_t total;
    nmo_array_t values;
} test_inline_array_t;

static const nmo_type_field_t test_inline_array_fields[] = {
    NMO_FIELD(test_inline_array_t, total, CKPGUID_UINT32),
    NMO_FIELD_ARRAY(test_inline_array_t, values, CKPGUID_UINT32),
};

static const nmo_type_descriptor_t *register_test_inline_array_type(void) {
    nmo_type_descriptor_t desc = make_type_desc(
        NMO_GUID(0xDEADBEEFu, 0x00000003u), "TestInlineArray", NMO_TYPE_CATEGORY_STRUCT,
        (uint32_t)sizeof(test_inline_array_t), (uint32_t)alignof(test_inline_array_t),
        NMO_NULL_GUID, test_inline_array_fields, ARR_LEN(test_inline_array_fields), NULL);
    return register_custom_type(registry, &desc);
}

static nmo_status_t test_base_alias_to_string(
    const void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *reg, char *buffer, size_t buffer_size, int depth)
{
    (void)value; (void)type; (void)reg; (void)depth;
    int written = snprintf(buffer, buffer_size, "base-vtable");
    if (written < 0 || (size_t)written >= buffer_size) {
        return NMO_ERR_BUFFER_OVERRUN;
    }
    return NMO_OK;
}

static nmo_status_t test_base_alias_from_string(
    void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *reg, const char *string)
{
    (void)type; (void)reg;
    if (strcmp(string, "base-vtable") != 0) {
        return NMO_ERR_INVALID_FORMAT;
    }
    *(uint32_t *)value = 99u;
    return NMO_OK;
}

static nmo_status_t test_partial_validate(
    const void *instance, const nmo_type_descriptor_t *type, void *context)
{
    (void)instance; (void)type; (void)context;
    return NMO_OK;
}

static nmo_status_t test_default_create(
    void *instance, const nmo_type_descriptor_t *type, void *context)
{
    (void)instance; (void)type; (void)context;
    return NMO_OK;
}

static uint32_t test_default_hash(const void *instance) {
    (void)instance;
    return 0xA5A5A5A5u;
}

static const nmo_type_vtable_t k_base_vtable = {
    .to_string = test_base_alias_to_string,
    .from_string = test_base_alias_from_string,
};

static const nmo_type_vtable_t k_partial_vtable = {
    .validate = test_partial_validate,
};

/* ============================================================================
 * Public Constants & Builtin Scalar / Numeric Table-Driven Conversions
 * ============================================================================ */

TEST(type_string, vtable_source_public_values_are_stable) {
    ASSERT_EQ(0, NMO_TYPE_VTABLE_SOURCE_NONE);
    ASSERT_EQ(1, NMO_TYPE_VTABLE_SOURCE_EXPLICIT);
    ASSERT_EQ(2, NMO_TYPE_VTABLE_SOURCE_BASE_DEFAULT);
    ASSERT_EQ(3, NMO_TYPE_VTABLE_SOURCE_CATEGORY_DEFAULT);
    ASSERT_EQ(4, NMO_TYPE_VTABLE_SOURCE_METADATA_DEFAULT);
    ASSERT_EQ(5, NMO_TYPE_VTABLE_SOURCE_MERGED_DEFAULT);
}

TEST(type_string, float_conversions) {
    const struct { float val; const char *text; } to_cases[] = {
        { 3.14159f, "3.14159" },
        { -2.71828f, "-2.71828" },
        { NAN, "NaN" },
        { INFINITY, "Infinity" },
    };
    for (size_t i = 0; i < ARR_LEN(to_cases); ++i) {
        char buf[64];
        float v = to_cases[i].val;
        ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_FLOAT, &v, buf, sizeof(buf)));
        ASSERT_STR_EQ(to_cases[i].text, buf);
    }

    const struct { const char *text; float expected; float eps; bool expect_nan; } from_cases[] = {
        { "3.14159", 3.14159f, 0.00001f, false },
        { "2.5e-3", 0.0025f, 0.000001f, false },
        { "NaN", 0.0f, 0.0f, true },
    };
    for (size_t i = 0; i < ARR_LEN(from_cases); ++i) {
        float v = 0.0f;
        ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_FLOAT, &v, from_cases[i].text));
        if (from_cases[i].expect_nan) {
            ASSERT_TRUE(isnan(v));
        } else {
            ASSERT_FLOAT_EQ(from_cases[i].expected, v, from_cases[i].eps);
        }
    }

    float original = 123.456f, parsed = 0.0f;
    char buf[64];
    ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_FLOAT, &original, buf, sizeof(buf)));
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_FLOAT, &parsed, buf));
    ASSERT_FLOAT_EQ(original, parsed, 0.001f);
}

TEST(type_string, integer_and_double_conversions) {
    const struct { int32_t val; const char *text; } int_to[] = {
        { 42, "42" },
        { -100, "-100" },
    };
    for (size_t i = 0; i < ARR_LEN(int_to); ++i) {
        char buf[64];
        int32_t v = int_to[i].val;
        ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_INT, &v, buf, sizeof(buf)));
        ASSERT_STR_EQ(int_to[i].text, buf);
    }

    const struct { const char *text; int32_t expected; } int_from[] = {
        { "42", 42 },
        { "0x2A", 42 },
        { "-100", -100 },
    };
    for (size_t i = 0; i < ARR_LEN(int_from); ++i) {
        int32_t v = 0;
        ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_INT, &v, int_from[i].text));
        ASSERT_EQ(int_from[i].expected, v);
    }

    int32_t original = 12345, parsed = 0;
    char buf[64];
    ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_INT, &original, buf, sizeof(buf)));
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_INT, &parsed, buf));
    ASSERT_EQ(original, parsed);

    uint16_t u16 = 65535u;
    ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_UINT16, &u16, buf, sizeof(buf)));
    ASSERT_STR_EQ("65535", buf);

    uint32_t u32 = 0u;
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_UINT32, &u32, "42"));
    ASSERT_EQ(42u, u32);

    uint64_t u64 = 0u;
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_UINT64, &u64, "18446744073709551615"));
    ASSERT_EQ(UINT64_MAX, u64);

    double dval = 0.0;
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_DOUBLE, &dval, "3.5"));
    ASSERT_TRUE(fabs(dval - 3.5) < 0.000001);

    uint8_t u8 = 0u;
    ASSERT_NE(NMO_OK, test_builtin_from_string(CKPGUID_UINT8, &u8, "300"));
}

TEST(type_string, bool_conversions_and_int_sized_semantics) {
    const struct { uint32_t val; const char *text; } to_cases[] = {
        { 1u, "true" },
        { 0u, "false" },
    };
    for (size_t i = 0; i < ARR_LEN(to_cases); ++i) {
        char buf[64];
        uint32_t v = to_cases[i].val;
        ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_BOOL, &v, buf, sizeof(buf)));
        ASSERT_STR_EQ(to_cases[i].text, buf);
    }

    const struct { const char *text; uint32_t init; uint32_t expected; } from_cases[] = {
        { "true", 0u, 1u },
        { "false", 1u, 0u },
        { "1", 0u, 1u },
        { "0", 1u, 0u },
        { "false", 0xFFFFFFFFu, 0u },
        { "true", 0u, 1u },
    };
    for (size_t i = 0; i < ARR_LEN(from_cases); ++i) {
        uint32_t v = from_cases[i].init;
        ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_BOOL, &v, from_cases[i].text));
        ASSERT_EQ(from_cases[i].expected, v);
    }

    const nmo_type_descriptor_t *type = test_builtin_type(CKPGUID_BOOL);
    ASSERT_NE(NULL, type);
    ASSERT_EQ(sizeof(uint32_t), type->size);
    ASSERT_NE(NULL, type->vtable);
    ASSERT_NE(NULL, type->vtable->equals);

    uint32_t orig = 1u, parsed = 0u;
    char buf[64];
    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(&orig, type, registry, buf, sizeof(buf)));
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&parsed, type, registry, buf));
    ASSERT_EQ(orig, parsed);

    uint32_t false_val = 0u, high_byte_true = 0x00000100u;
    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(&high_byte_true, type, registry, buf, sizeof(buf)));
    ASSERT_STR_EQ("true", buf);
    ASSERT_FALSE(type->vtable->equals(&false_val, &high_byte_true));
}

/* ============================================================================
 * Vector, Quaternion, Angle, Color, Rect, Box, EulerAngles
 * ============================================================================ */

TEST(type_string, vector_and_quaternion_conversions) {
    char buf[128];
    float v3_init[3] = {1.0f, 2.0f, 3.0f};
    ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_VECTOR, v3_init, buf, sizeof(buf)));
    ASSERT_STR_EQ("(1, 2, 3)", buf);

    const struct { const char *text; float x, y, z; } v3_from[] = {
        { "(1.5, 2.5, 3.5)", 1.5f, 2.5f, 3.5f },
        { "( 10 , 20 , 30 )", 10.0f, 20.0f, 30.0f },
        { "1.5,-2,3", 1.5f, -2.0f, 3.0f },
    };
    for (size_t i = 0; i < ARR_LEN(v3_from); ++i) {
        float v[3] = {0.0f, 0.0f, 0.0f};
        ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_VECTOR, v, v3_from[i].text));
        ASSERT_FLOAT_EQ(v3_from[i].x, v[0], 0.001f);
        ASSERT_FLOAT_EQ(v3_from[i].y, v[1], 0.001f);
        ASSERT_FLOAT_EQ(v3_from[i].z, v[2], 0.001f);
    }

    float v3_orig[3] = {-5.5f, 10.25f, 0.333f}, v3_parsed[3] = {0.0f, 0.0f, 0.0f};
    ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_VECTOR, v3_orig, buf, sizeof(buf)));
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_VECTOR, v3_parsed, buf));
    for (int i = 0; i < 3; ++i) ASSERT_FLOAT_EQ(v3_orig[i], v3_parsed[i], 0.001f);

    float v2[2] = {0.0f, 0.0f};
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_2DVECTOR, v2, "16,8"));
    ASSERT_FLOAT_EQ(16.0f, v2[0], 0.001f);
    ASSERT_FLOAT_EQ(8.0f, v2[1], 0.001f);
    ASSERT_NE(NMO_OK, test_builtin_from_string(CKPGUID_2DVECTOR, v2, "16"));

    float q_orig[4] = {0.707f, 0.0f, 0.707f, 0.0f}, q_parsed[4] = {0.0f};
    ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_QUATERNION, q_orig, buf, sizeof(buf)));
    ASSERT_STR_EQ("(0.707, 0, 0.707, 0)", buf);
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_QUATERNION, q_parsed, buf));
    for (int i = 0; i < 4; ++i) ASSERT_FLOAT_EQ(q_orig[i], q_parsed[i], 0.001f);

    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_QUATERNION, q_parsed, "(0.5, 0.5, 0.5, 0.5)"));
    for (int i = 0; i < 4; ++i) ASSERT_FLOAT_EQ(0.5f, q_parsed[i], 0.001f);
}

TEST(type_string, angle_color_rect_box_euler_conversions) {
    const struct { const char *text; float expected; bool ok; } angle_cases[] = {
        { "0:20", 20.0f * (float)M_PI / 180.0f, true },
        { "1:90", 91.0f * (float)M_PI / 180.0f, true }, /* CK2 adds turns as degrees */
        { "0:-45", -45.0f * (float)M_PI / 180.0f, true },
        { "1.5", 1.5f, true },
        { "90.0", 90.0f, true },
        { "0:x", 0.0f, false },
    };
    for (size_t i = 0; i < ARR_LEN(angle_cases); ++i) {
        float a = 0.0f;
        nmo_status_t st = test_builtin_from_string(CKPGUID_ANGLE, &a, angle_cases[i].text);
        if (angle_cases[i].ok) {
            ASSERT_EQ(NMO_OK, st);
            ASSERT_FLOAT_EQ(angle_cases[i].expected, a, 0.0001f);
        } else {
            ASSERT_NE(NMO_OK, st);
        }
    }

    char buf[128];
    float a_orig = 0.75f, a_parsed = 0.0f;
    ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_ANGLE, &a_orig, buf, sizeof(buf)));
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_ANGLE, &a_parsed, buf));
    ASSERT_FLOAT_EQ(a_orig, a_parsed, 0.0001f);

    const struct { const char *text; float c[4]; } color_cases[] = {
        { "255,51,0,102", { 1.0f, 0.2f, 0.0f, 0.4f } },
        { "0,0,255", { 0.0f, 0.0f, 1.0f, 1.0f } },
        { "(0.5, 0.25, 1, 1)", { 0.5f, 0.25f, 1.0f, 1.0f } },
    };
    for (size_t i = 0; i < ARR_LEN(color_cases); ++i) {
        float c[4] = {0.0f};
        ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_COLOR, c, color_cases[i].text));
        for (int k = 0; k < 4; ++k) ASSERT_FLOAT_EQ(color_cases[i].c[k], c[k], 0.001f);
    }

    nmo_rect_t r = { .left = 1.0f, .top = 2.0f, .right = 3.0f, .bottom = 4.0f }, rp = {0};
    ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_RECT, &r, buf, sizeof(buf)));
    ASSERT_STR_EQ("(1, 2, 3, 4)", buf);
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_RECT, &rp, buf));
    ASSERT_FLOAT_EQ(1.0f, rp.left, 0.00001f);
    ASSERT_FLOAT_EQ(2.0f, rp.top, 0.00001f);
    ASSERT_FLOAT_EQ(3.0f, rp.right, 0.00001f);
    ASSERT_FLOAT_EQ(4.0f, rp.bottom, 0.00001f);

    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_RECT, &rp, "(2,2),(2,2)"));
    ASSERT_FLOAT_EQ(2.0f, rp.left, 0.00001f);
    ASSERT_FLOAT_EQ(2.0f, rp.top, 0.00001f);
    ASSERT_FLOAT_EQ(2.0f, rp.right, 0.00001f);
    ASSERT_FLOAT_EQ(2.0f, rp.bottom, 0.00001f);

    nmo_box_t b = { .min = {1.0f, 2.0f, 3.0f}, .max = {4.0f, 5.0f, 6.0f} }, bp = {0};
    ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_BOX, &b, buf, sizeof(buf)));
    ASSERT_STR_EQ("((1, 2, 3), (4, 5, 6))", buf);
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_BOX, &bp, buf));
    ASSERT_FLOAT_EQ(1.0f, bp.min.x, 0.00001f);
    ASSERT_FLOAT_EQ(2.0f, bp.min.y, 0.00001f);
    ASSERT_FLOAT_EQ(3.0f, bp.min.z, 0.00001f);
    ASSERT_FLOAT_EQ(4.0f, bp.max.x, 0.00001f);
    ASSERT_FLOAT_EQ(5.0f, bp.max.y, 0.00001f);
    ASSERT_FLOAT_EQ(6.0f, bp.max.z, 0.00001f);

    nmo_eulerangles_t e = { .x = 10.0f, .y = 20.0f, .z = 30.0f }, ep = {0};
    ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_EULERANGLES, &e, buf, sizeof(buf)));
    ASSERT_STR_EQ("(10, 20, 30)", buf);
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_EULERANGLES, &ep, buf));
    ASSERT_FLOAT_EQ(10.0f, ep.x, 0.00001f);
    ASSERT_FLOAT_EQ(20.0f, ep.y, 0.00001f);
    ASSERT_FLOAT_EQ(30.0f, ep.z, 0.00001f);
}

/* ============================================================================
 * Enum, Flags, String Escape, Object ID, GUID, Placeholders
 * ============================================================================ */

TEST(type_string, enum_and_flags_conversions) {
    nmo_guid_t enum_guid = {0x12345678u, 0x00000001u};
    ASSERT_EQ(NMO_OK, nmo_type_registry_register_enum_string(
        registry, enum_guid, "Color", "RED=1,GREEN=2,BLUE=3"));
    const nmo_type_descriptor_t *etype = nmo_type_registry_find_by_guid(registry, enum_guid);
    ASSERT_NE(NULL, etype);
    ASSERT_NE(NULL, etype->vtable);
    ASSERT_NE(NULL, etype->vtable->to_string);
    ASSERT_NE(NULL, etype->vtable->from_string);
    ASSERT_NE(NULL, etype->vtable->equals);
    ASSERT_NE(NULL, etype->vtable->hash);

    char buf[128];
    const struct { int32_t val; const char *text; } enum_to[] = {
        { 2, "GREEN" },
        { 99, "Color(99)" },
    };
    for (size_t i = 0; i < ARR_LEN(enum_to); ++i) {
        int32_t v = enum_to[i].val;
        ASSERT_EQ(NMO_OK, nmo_type_value_to_string(&v, etype, registry, buf, sizeof(buf)));
        ASSERT_STR_EQ(enum_to[i].text, buf);
    }

    const struct { const char *text; int32_t expected; } enum_from[] = {
        { "BLUE", 3 },
        { "2", 2 },
    };
    for (size_t i = 0; i < ARR_LEN(enum_from); ++i) {
        int32_t v = 0;
        ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&v, etype, registry, enum_from[i].text));
        ASSERT_EQ(enum_from[i].expected, v);
    }
    int32_t e_orig = 1, e_parsed = 0;
    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(&e_orig, etype, registry, buf, sizeof(buf)));
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&e_parsed, etype, registry, buf));
    ASSERT_EQ(e_orig, e_parsed);

    nmo_guid_t flags_guid = {0x12345678u, 0x00000002u};
    ASSERT_EQ(NMO_OK, nmo_type_registry_register_flags_string(
        registry, flags_guid, "FileMode", "READ=1,WRITE=2,EXECUTE=4"));
    const nmo_type_descriptor_t *ftype = nmo_type_registry_find_by_guid(registry, flags_guid);
    ASSERT_NE(NULL, ftype);
    ASSERT_NE(NULL, ftype->vtable);
    ASSERT_NE(NULL, ftype->vtable->to_string);
    ASSERT_NE(NULL, ftype->vtable->from_string);
    ASSERT_NE(NULL, ftype->vtable->equals);
    ASSERT_NE(NULL, ftype->vtable->hash);

    const struct { uint32_t val; const char *text; } flags_to[] = {
        { 3u, "READ|WRITE" },
        { 8u, "FileMode(0x8)" },
    };
    for (size_t i = 0; i < ARR_LEN(flags_to); ++i) {
        uint32_t v = flags_to[i].val;
        ASSERT_EQ(NMO_OK, nmo_type_value_to_string(&v, ftype, registry, buf, sizeof(buf)));
        ASSERT_STR_EQ(flags_to[i].text, buf);
    }

    const struct { const char *text; uint32_t expected; } flags_from[] = {
        { "READ|EXECUTE", 5u },
        { "0x3", 3u },
    };
    for (size_t i = 0; i < ARR_LEN(flags_from); ++i) {
        uint32_t v = 0u;
        ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&v, ftype, registry, flags_from[i].text));
        ASSERT_EQ(flags_from[i].expected, v);
    }
    uint32_t f_orig = 6u, f_parsed = 0u;
    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(&f_orig, ftype, registry, buf, sizeof(buf)));
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&f_parsed, ftype, registry, buf));
    ASSERT_EQ(f_orig, f_parsed);
}

/* Names cut to a buffer of every size stay inside it: the separator once
 * took the terminator's place and the terminator went one byte past. */
TEST(type_string, flags_to_string_stays_in_short_buffers) {
    nmo_guid_t flags_guid = {0x12345678u, 0x00000002u};
    ASSERT_EQ(NMO_OK, nmo_type_registry_register_flags_string(
        registry, flags_guid, "LongFlags",
        "FIRST_FLAG_WITH_A_RATHER_LONG_NAME=1,"
        "SECOND_FLAG_WITH_A_RATHER_LONG_NAME=2,"
        "THIRD_FLAG_WITH_A_RATHER_LONG_NAME=4"));
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(registry, flags_guid);
    ASSERT_NE(NULL, type);

    uint32_t value = 7u;
    const char *whole = "FIRST_FLAG_WITH_A_RATHER_LONG_NAME|SECOND_FLAG_WITH_A_RATHER_LONG_NAME|"
                        "THIRD_FLAG_WITH_A_RATHER_LONG_NAME";
    size_t formatted = 0u;
    for (size_t size = 1u; size <= strlen(whole) + 1u; ++size) {
        char *buffer = (char *)malloc(size); /* exact: ASan sees a write past it */
        ASSERT_NOT_NULL(buffer);
        if (nmo_type_value_to_string(&value, type, registry, buffer, size) == NMO_OK) {
            ASSERT_TRUE(strlen(buffer) < size);
            ASSERT_EQ(0, strncmp(whole, buffer, strlen(buffer)));
            formatted++;
        }
        free(buffer);
    }

    ASSERT_TRUE(formatted > 0u);
    char *text = NULL;
    ASSERT_EQ(NMO_OK, nmo_type_value_dup(&value, type, registry, &text));
    ASSERT_STR_EQ(whole, text);
    free(text);
}

TEST(type_string, string_escape_object_id_guid_and_placeholders) {
    const struct { const char *raw; const char *escaped; } esc_cases[] = {
        { "Hello", "\"Hello\"" },
        { "Say \"Hello\"", "\"Say \\\"Hello\\\"\"" },
        { "Line1\nLine2", "\"Line1\\nLine2\"" },
    };
    char buf[256], out[256];
    for (size_t i = 0; i < ARR_LEN(esc_cases); ++i) {
        ASSERT_GT(nmo_string_escape(esc_cases[i].raw, buf, sizeof(buf)), 0u);
        ASSERT_STR_EQ(esc_cases[i].escaped, buf);
        ASSERT_GT(nmo_string_unescape(esc_cases[i].escaped, out, sizeof(out)), 0u);
        ASSERT_STR_EQ(esc_cases[i].raw, out);
    }

    const char *rt_orig = "Test\nWith\t\"Escapes\"\\And\\Backslashes";
    ASSERT_GT(nmo_string_escape(rt_orig, buf, sizeof(buf)), 0u);
    ASSERT_GT(nmo_string_unescape(buf, out, sizeof(out)), 0u);
    ASSERT_STR_EQ(rt_orig, out);

    const char *sval = "hello\nworld";
    ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_STRING, &sval, buf, sizeof(buf)));
    ASSERT_STR_EQ("\"hello\\nworld\"", buf);
    const char *sparsed = NULL;
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_STRING, &sparsed, "\"hello\""));
    ASSERT_NE(NULL, sparsed);
    ASSERT_STR_EQ("hello", sparsed);

    nmo_object_id_t oid = 12345u;
    ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_ID, &oid, buf, sizeof(buf)));
    ASSERT_STR_EQ("#12345", buf);
    oid = 42u;
    ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_ID, &oid, buf, sizeof(buf)));
    ASSERT_STR_EQ("#42", buf);
    oid = 0u;
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_ID, &oid, "#12345"));
    ASSERT_EQ(12345u, oid);
    nmo_object_id_t oid_orig = 99999u, oid_parsed = 0u;
    ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_ID, &oid_orig, buf, sizeof(buf)));
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_ID, &oid_parsed, buf));
    ASSERT_EQ(oid_orig, oid_parsed);

    nmo_guid_t gval = NMO_GUID(0x12345678u, 0x9ABCDEF0u), gparsed = NMO_NULL_GUID;
    ASSERT_EQ(NMO_OK, test_builtin_to_string(CKPGUID_GUID, &gval, buf, sizeof(buf)));
    ASSERT_STR_EQ("{12345678-9ABCDEF0}", buf);
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_GUID, &gparsed, "{12345678-9ABCDEF0}"));
    ASSERT_EQ(0x12345678u, gparsed.d1);
    ASSERT_EQ(0x9ABCDEF0u, gparsed.d2);

    uint8_t placeholder = 0u;
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_NONE, &placeholder, "(none)"));
    ASSERT_EQ(NMO_OK, test_builtin_from_string(CKPGUID_VOIDBUF, &placeholder, "<voidbuf>"));
}

/* ============================================================================
 * Reflected Struct, Field, Reference, Packed Color, and Array Conversions
 * ============================================================================ */

TEST(type_string, reflected_ref_field_get_set_is_atomic) {
    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    typedef struct { nmo_ref_t target; } test_ref_holder_t;
    static const nmo_type_field_t fields[] = { NMO_FIELD_REF(test_ref_holder_t, target) };
    nmo_type_descriptor_t desc = make_type_desc(
        NMO_GUID(0xDEADBEEFu, 0x00000005u), "TestRefHolder", NMO_TYPE_CATEGORY_STRUCT,
        (uint32_t)sizeof(test_ref_holder_t), (uint32_t)alignof(test_ref_holder_t),
        NMO_NULL_GUID, fields, ARR_LEN(fields), NULL);
    const nmo_type_descriptor_t *type = register_custom_type(registry, &desc);

    test_ref_holder_t value = {
        .target = { .raw_id = 777u, .id = NMO_OBJECT_ID_NONE, .state = NMO_REF_UNRESOLVED },
    };
    char buf[64];
    ASSERT_EQ(NMO_OK, nmo_type_get_field(&value, type, registry, "target", buf, sizeof(buf)));
    ASSERT_STR_EQ("#777", buf);

    ASSERT_EQ(NMO_OK, nmo_type_set_field(&value, type, registry, "target", "#42"));
    ASSERT_EQ(42u, value.target.raw_id);
    ASSERT_EQ(42u, value.target.id);
    ASSERT_EQ(NMO_REF_RESOLVED, value.target.state);

    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(&value, type, registry, buf, sizeof(buf)));
    ASSERT_STR_EQ("{target=#42}", buf);

    test_ref_holder_t parsed = {0};
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&parsed, type, registry, "{target=#99}"));
    ASSERT_EQ(99u, parsed.target.raw_id);
    ASSERT_EQ(99u, parsed.target.id);
    ASSERT_EQ(NMO_REF_RESOLVED, parsed.target.state);
}

TEST(type_string, packed_color_field_uses_argb_hex) {
    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    typedef struct { uint32_t color; } test_packed_color_holder_t;
    static const nmo_type_field_t fields[] = {
        NMO_FIELD_NAMED("color", offsetof(test_packed_color_holder_t, color),
                        sizeof(uint32_t), CKPGUID_COLOR, 0, 0),
    };
    nmo_type_descriptor_t desc = make_type_desc(
        NMO_GUID(0xDEADBEEFu, 0x00000006u), "TestPackedColorHolder", NMO_TYPE_CATEGORY_STRUCT,
        (uint32_t)sizeof(test_packed_color_holder_t), (uint32_t)alignof(test_packed_color_holder_t),
        NMO_NULL_GUID, fields, ARR_LEN(fields), NULL);
    const nmo_type_descriptor_t *type = register_custom_type(registry, &desc);

    test_packed_color_holder_t value = {.color = 0x80112233u};
    char buf[64];
    ASSERT_EQ(NMO_OK, nmo_type_get_field(&value, type, registry, "color", buf, sizeof(buf)));
    ASSERT_STR_EQ("0x80112233", buf);

    const struct { const char *text; uint32_t expected; bool ok; } cases[] = {
        { "0xFF445566", 0xFF445566u, true },
        { "#40AABBCC", 0x40AABBCCu, true },
        { "#102030", 0xFF102030u, true },
        { "(1, 0, 0, 1)", 0xFFFF0000u, true },
        { "0xFF44556", 0xFFFF0000u, false },
        { "#FF445566zz", 0xFFFF0000u, false },
    };
    for (size_t i = 0; i < ARR_LEN(cases); ++i) {
        nmo_status_t st = nmo_type_set_field(&value, type, registry, "color", cases[i].text);
        if (cases[i].ok) {
            ASSERT_EQ(NMO_OK, st);
        } else {
            ASSERT_NE(NMO_OK, st);
        }
        ASSERT_EQ(cases[i].expected, value.color);
    }
}

TEST(type_string, reflected_struct_and_object_ref_fields) {
    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    /* Registered via nmo_type_registry_register_struct */
    typedef struct { nmo_object_id_t material_id; } test_material_group_t;
    static const nmo_struct_field_def_t sfields[] = {
        { .name = "material_id", .type_guid = CKPGUID_ID_INIT, .flags = NMO_FIELD_REFERENCE },
    };
    const nmo_struct_type_def_t sdef = {
        .name = "TestMaterialGroup", .guid = NMO_NULL_GUID, .fields = sfields, .field_count = 1,
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_register_struct(registry, &sdef, NULL));
    const nmo_type_descriptor_t *stype = nmo_type_registry_find_by_name(registry, "TestMaterialGroup");
    ASSERT_NE(NULL, stype);

    test_material_group_t mval = { .material_id = 7u }, mparsed = {0};
    char buf[128];
    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(&mval, stype, registry, buf, sizeof(buf)));
    ASSERT_STR_EQ("{material_id=#7}", buf);
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&mparsed, stype, registry, buf));
    ASSERT_EQ(7u, mparsed.material_id);

    /* Reflected multi-field struct parse */
    typedef struct { uint32_t count; bool enabled; nmo_object_id_t target; } test_struct_parse_t;
    static const nmo_type_field_t pfields[] = {
        NMO_FIELD(test_struct_parse_t, count, CKPGUID_UINT32),
        NMO_FIELD(test_struct_parse_t, enabled, CKPGUID_BOOL),
        NMO_FIELD(test_struct_parse_t, target, CKPGUID_ID),
    };
    nmo_type_descriptor_t pdesc = make_type_desc(
        NMO_GUID(0xDEADBEEFu, 0x00000004u), "TestStructParse", NMO_TYPE_CATEGORY_STRUCT,
        (uint32_t)sizeof(test_struct_parse_t), (uint32_t)alignof(test_struct_parse_t),
        NMO_NULL_GUID, pfields, ARR_LEN(pfields), NULL);
    const nmo_type_descriptor_t *ptype = register_custom_type(registry, &pdesc);
    ASSERT_NE(NULL, ptype->vtable);
    ASSERT_NE(NULL, ptype->vtable->to_string);
    ASSERT_NE(NULL, ptype->vtable->from_string);

    test_struct_parse_t pval = {0};
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(
        &pval, ptype, registry, "{count=42, enabled=true, target=#7}"));
    ASSERT_EQ(42u, pval.count);
    ASSERT_TRUE(pval.enabled);
    ASSERT_EQ(7u, pval.target);

    /* OBJECT_REF category with reflected fields */
    static const nmo_type_field_t ofields[] = {
        NMO_FIELD(test_material_group_t, material_id, CKPGUID_ID),
    };
    nmo_type_descriptor_t odesc = make_type_desc(
        NMO_GUID(0xDEADBEEFu, 0x00000001u), "TestObjRef", NMO_TYPE_CATEGORY_OBJECT_REF,
        (uint32_t)sizeof(test_material_group_t), (uint32_t)alignof(test_material_group_t),
        NMO_NULL_GUID, ofields, ARR_LEN(ofields), NULL);
    const nmo_type_descriptor_t *otype = register_custom_type(registry, &odesc);
    ASSERT_NE(NULL, otype->vtable);
    ASSERT_NE(NULL, otype->vtable->to_string);
    ASSERT_NE(NULL, otype->vtable->from_string);

    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(&mval, otype, registry, buf, sizeof(buf)));
    ASSERT_STR_EQ("{material_id=#7}", buf);
    mparsed.material_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&mparsed, otype, registry, buf));
    ASSERT_EQ(7u, mparsed.material_id);
}

TEST(type_string, pointer_array_and_pointer_scalar_fields) {
    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));

    typedef struct { uint32_t widget_count; uint32_t *widgets; } test_widget_array_t;
    static const nmo_type_field_t wfields[] = {
        NMO_FIELD(test_widget_array_t, widget_count, CKPGUID_UINT32),
        NMO_FIELD_PTR_ARRAY(test_widget_array_t, widgets, widget_count, CKPGUID_UINT32),
    };
    nmo_type_descriptor_t wdesc = make_type_desc(
        NMO_GUID(0xDEADBEEFu, 0x00000002u), "TestWidgetArray", NMO_TYPE_CATEGORY_STRUCT,
        (uint32_t)sizeof(test_widget_array_t), (uint32_t)alignof(test_widget_array_t),
        NMO_NULL_GUID, wfields, ARR_LEN(wfields), NULL);
    const nmo_type_descriptor_t *wtype = register_custom_type(registry, &wdesc);

    uint32_t widgets[] = {10u, 20u, 30u};
    test_widget_array_t wval = { .widget_count = 3u, .widgets = widgets };
    char buf[128];
    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(&wval, wtype, registry, buf, sizeof(buf)));
    ASSERT_STR_EQ("{widget_count=3, widgets=[3 items]}", buf);
    ASSERT_EQ(NMO_OK, nmo_type_get_field(&wval, wtype, registry, "widgets", buf, sizeof(buf)));
    ASSERT_STR_EQ("[3 items]", buf);

    nmo_arena_t *storage = nmo_arena_create(NULL, 4096);
    ASSERT_EQ(NMO_OK, nmo_type_struct_from_string_in_arena(
        &wval, wtype, registry, "{widget_count=3, widgets=[4, 5, 6]}", storage));
    ASSERT_EQ(5u, wval.widgets[1]);
    ASSERT_NE(NMO_OK, nmo_type_struct_from_string_in_arena(
        &wval, wtype, registry, "{widget_count=1, widgets=[7, 8]}", storage));
    ASSERT_NE(NMO_OK, nmo_type_struct_from_string_in_arena(
        &wval, wtype, registry, "{widgets=[], widget_count=1}", storage));
    ASSERT_EQ(6u, wval.widgets[2]);
    nmo_arena_destroy(storage);

    typedef struct { uint32_t tag; void *chunk; } test_pointer_holder_t;
    static const nmo_type_field_t pfields[] = {
        NMO_FIELD(test_pointer_holder_t, tag, CKPGUID_UINT32),
        NMO_FIELD(test_pointer_holder_t, chunk, CKPGUID_STATECHUNK),
    };
    nmo_type_descriptor_t pdesc = make_type_desc(
        NMO_GUID(0xDEADBEEFu, 0x00000013u), "TestPointerHolder", NMO_TYPE_CATEGORY_STRUCT,
        (uint32_t)sizeof(test_pointer_holder_t), (uint32_t)alignof(test_pointer_holder_t),
        NMO_NULL_GUID, pfields, ARR_LEN(pfields), NULL);
    const nmo_type_descriptor_t *ptype = register_custom_type(registry, &pdesc);

    int payload = 0;
    test_pointer_holder_t holder = { .tag = 7u, .chunk = &payload };
    ASSERT_EQ(NMO_OK, nmo_type_get_field(&holder, ptype, registry, "chunk", buf, sizeof(buf)));
    ASSERT_STR_EQ("<chunk>", buf);
    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(&holder, ptype, registry, buf, sizeof(buf)));
    ASSERT_STR_EQ("{tag=7, chunk=<chunk>}", buf);
    holder.chunk = NULL;
    ASSERT_EQ(NMO_OK, nmo_type_get_field(&holder, ptype, registry, "chunk", buf, sizeof(buf)));
    ASSERT_STR_EQ("null", buf);
}

TEST(type_string, inline_nmo_array_formatting_and_arena_parsing) {
    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));
    const nmo_type_descriptor_t *type = register_test_inline_array_type();

    /* Empty nmo_array reports zero count */
    test_inline_array_t empty_val;
    memset(&empty_val, 0, sizeof(empty_val));
    empty_val.values.element_size = sizeof(uint32_t);
    char buf[128];
    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(&empty_val, type, registry, buf, sizeof(buf)));
    ASSERT_STR_EQ("{total=0, values=[0]}", buf);

    /* Non-empty nmo_array: field count, whole struct, arena parse & atomic rollback */
    uint32_t items[] = {11u, 22u};
    test_inline_array_t value;
    memset(&value, 0, sizeof(value));
    value.total = 2u;
    value.values.data = items;
    value.values.count = 2u;
    value.values.capacity = 2u;
    value.values.element_size = sizeof(items[0]);

    const nmo_type_field_t *field = nmo_type_get_field_by_name(type, "values");
    ASSERT_NOT_NULL(field);
    ASSERT_EQ(NMO_OK, nmo_type_field_to_string(&value, type, field, registry, buf, sizeof(buf)));
    ASSERT_STR_EQ("[2]", buf);
    ASSERT_EQ(NMO_OK, nmo_type_get_field(&value, type, registry, "values", buf, sizeof(buf)));
    ASSERT_STR_EQ("[2]", buf);
    ASSERT_EQ(NMO_OK, nmo_type_get_field(&value, type, registry, "total", buf, sizeof(buf)));
    ASSERT_STR_EQ("2", buf);
    ASSERT_EQ(NMO_OK, nmo_type_value_to_string(&value, type, registry, buf, sizeof(buf)));
    ASSERT_STR_EQ("{total=2, values=[2]}", buf);

    size_t live_bytes = 0u;
    nmo_allocator_t allocator = nmo_allocator_heap_counting(&live_bytes);
    nmo_arena_t *storage = nmo_arena_create(&allocator, 4096);
    ASSERT_NOT_NULL(storage);
    ASSERT_EQ(NMO_OK, nmo_type_struct_from_string_in_arena(
        &value, type, registry, "{total=3, values=[4, 5, 6]}", storage));
    ASSERT_EQ(3u, value.values.count);
    ASSERT_EQ(6u, ((uint32_t *)value.values.data)[2]);
    const bool arena_owned = nmo_arena_owns(storage, value.values.data);
    const size_t watermark = nmo_arena_bytes_used(storage);
    void *prev_values = value.values.data;
    ASSERT_NE(NMO_OK, nmo_type_struct_from_string_in_arena(
        &value, type, registry, "{total=7, values=[1, 2, 3, 4, 5, 6, invalid]}", storage));
    ASSERT_EQ(watermark, nmo_arena_bytes_used(storage));
    ASSERT_EQ(3u, value.total);
    ASSERT_EQ(3u, value.values.count);
    ASSERT_TRUE(value.values.data == prev_values);
    nmo_arena_destroy(storage);
    ASSERT_EQ((size_t)0, live_bytes);
    ASSERT_TRUE(arena_owned);
}

/* ============================================================================
 * Default Vtable Inheritance, Metadata Precedence, Finalize, and Leak Tests
 * ============================================================================ */

TEST(type_string, base_vtable_inheritance_and_late_registration) {
    /* Same-size derived struct & enum alias inherit base vtable before category default */
    const struct {
        nmo_guid_t base_guid, child_guid;
        const char *base_name, *child_name;
        nmo_type_category_t base_cat, child_cat;
        bool check_from;
    } inherit_cases[] = {
        { NMO_GUID(0xDEADBEEFu, 0x00000021u), NMO_GUID(0xDEADBEEFu, 0x00000022u),
          "BaseStringStruct", "DerivedStringStruct",
          NMO_TYPE_CATEGORY_STRUCT, NMO_TYPE_CATEGORY_STRUCT, true },
        { NMO_GUID(0xDEADBEEFu, 0x00000024u), NMO_GUID(0xDEADBEEFu, 0x00000025u),
          "BaseStringScalar", "EnumAliasWithBaseValueSemantics",
          NMO_TYPE_CATEGORY_SCALAR, NMO_TYPE_CATEGORY_ENUM, false },
    };
    for (size_t i = 0; i < ARR_LEN(inherit_cases); ++i) {
        nmo_type_descriptor_t bdesc = make_type_desc(
            inherit_cases[i].base_guid, inherit_cases[i].base_name, inherit_cases[i].base_cat,
            (uint32_t)sizeof(uint32_t), (uint32_t)alignof(uint32_t),
            NMO_NULL_GUID, NULL, 0, &k_base_vtable);
        const nmo_type_descriptor_t *base = register_custom_type(registry, &bdesc);

        nmo_type_descriptor_t cdesc = make_type_desc(
            inherit_cases[i].child_guid, inherit_cases[i].child_name, inherit_cases[i].child_cat,
            (uint32_t)sizeof(uint32_t), (uint32_t)alignof(uint32_t),
            inherit_cases[i].base_guid, NULL, 0, NULL);
        const nmo_type_descriptor_t *child = register_custom_type(registry, &cdesc);
        ASSERT_NE(NULL, child->vtable);
        ASSERT_EQ(base->vtable->to_string, child->vtable->to_string);
        ASSERT_EQ(base->vtable->from_string, child->vtable->from_string);

        uint32_t v = 0u;
        char buf[64];
        ASSERT_EQ(NMO_OK, nmo_type_value_to_string(&v, child, registry, buf, sizeof(buf)));
        ASSERT_STR_EQ("base-vtable", buf);
        if (inherit_cases[i].check_from) {
            ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&v, child, registry, "base-vtable"));
            ASSERT_EQ(99u, v);
        }
    }

    /* Child registered before base inherits base vtable after base registration */
    nmo_guid_t late_base = NMO_GUID(0xDEADBEEFu, 0x00000031u);
    nmo_guid_t late_child = NMO_GUID(0xDEADBEEFu, 0x00000032u);
    nmo_type_descriptor_t lc_desc = make_type_desc(
        late_child, "LateValueAlias", NMO_TYPE_CATEGORY_SCALAR,
        sizeof(uint32_t), alignof(uint32_t), late_base, NULL, 0, NULL);
    const nmo_type_descriptor_t *child = register_custom_type(registry, &lc_desc);
    ASSERT_EQ(NULL, child->vtable);

    nmo_type_descriptor_t lb_desc = make_type_desc(
        late_base, "LateValueBase", NMO_TYPE_CATEGORY_SCALAR,
        sizeof(uint32_t), alignof(uint32_t), NMO_NULL_GUID, NULL, 0, &k_base_vtable);
    const nmo_type_descriptor_t *base = register_custom_type(registry, &lb_desc);
    child = nmo_type_registry_find_by_guid(registry, late_child);
    ASSERT_NE(NULL, child->vtable);
    ASSERT_EQ(base->vtable->to_string, child->vtable->to_string);
    ASSERT_EQ(base->vtable->from_string, child->vtable->from_string);
    uint32_t v = 0u;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&v, child, registry, "base-vtable"));
    ASSERT_EQ(99u, v);

    /* Default refresh preserves explicit child vtable slots (merged default) */
    nmo_guid_t exp_base = NMO_GUID(0xDEADBEEFu, 0x00000033u);
    nmo_guid_t exp_child = NMO_GUID(0xDEADBEEFu, 0x00000034u);
    nmo_type_descriptor_t ec_desc = make_type_desc(
        exp_child, "ExplicitLateAlias", NMO_TYPE_CATEGORY_SCALAR,
        sizeof(uint32_t), alignof(uint32_t), exp_base, NULL, 0, &k_partial_vtable);
    (void)register_custom_type(registry, &ec_desc);
    nmo_type_descriptor_t eb_desc = make_type_desc(
        exp_base, "ExplicitLateBase", NMO_TYPE_CATEGORY_SCALAR,
        sizeof(uint32_t), alignof(uint32_t), NMO_NULL_GUID, NULL, 0, &k_base_vtable);
    (void)register_custom_type(registry, &eb_desc);
    child = nmo_type_registry_find_by_guid(registry, exp_child);
    ASSERT_NE(NULL, child->vtable);
    ASSERT_EQ(&test_partial_validate, child->vtable->validate);
    ASSERT_EQ(&test_base_alias_from_string, child->vtable->from_string);
    ASSERT_NE(NULL, child->ext);
    ASSERT_EQ(NMO_TYPE_VTABLE_SOURCE_MERGED_DEFAULT, child->ext->vtable_source);
}

TEST(type_string, enum_metadata_vtable_precedence_and_unregister) {
    /* Direct enum registration uses metadata default vtable source */
    nmo_enum_value_def_t direct_vals[] = { { .name = "Named", .value = 11 } };
    nmo_enum_type_def_t direct_def = {
        .name = "DirectMetadataEnum", .guid = NMO_GUID(0xDEADBEEFu, 0x00000035u),
        .values = direct_vals, .value_count = 1,
    };
    nmo_guid_t direct_guid = NMO_NULL_GUID;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register_enum(registry, &direct_def, &direct_guid));
    const nmo_type_descriptor_t *dtype = nmo_type_registry_find_by_guid(registry, direct_guid);
    ASSERT_NE(NULL, dtype);
    ASSERT_NE(NULL, dtype->vtable);
    ASSERT_NE(NULL, dtype->ext);
    ASSERT_EQ(NMO_TYPE_VTABLE_SOURCE_METADATA_DEFAULT, dtype->ext->vtable_source);
    int32_t iv = 0;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&iv, dtype, registry, "Named"));
    ASSERT_EQ(11, iv);

    /* Case 1: metadata overrides base default, then unregister recomputes to base default */
    nmo_guid_t b1 = NMO_GUID(0xDEADBEEFu, 0x00000026u), e1 = NMO_GUID(0xDEADBEEFu, 0x00000027u);
    nmo_type_descriptor_t b1d = make_type_desc(
        b1, "BaseEnumStorage", NMO_TYPE_CATEGORY_SCALAR,
        sizeof(int32_t), alignof(int32_t), NMO_NULL_GUID, NULL, 0, &k_base_vtable);
    nmo_type_descriptor_t e1d = make_type_desc(
        e1, "MetadataEnum", NMO_TYPE_CATEGORY_ENUM,
        sizeof(int32_t), alignof(int32_t), b1, NULL, 0, NULL);
    (void)register_custom_type(registry, &b1d);
    const nmo_type_descriptor_t *reg = register_custom_type(registry, &e1d);
    ASSERT_EQ(NMO_OK, register_single_enum_meta(registry, reg->id, "Named", 7, NULL));
    reg = nmo_type_registry_find_by_guid(registry, e1);
    ASSERT_NE(k_base_vtable.from_string, reg->vtable->from_string);
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&iv, reg, registry, "Named"));
    ASSERT_EQ(7, iv);

    nmo_type_registry_unregister_metadata(registry, reg->id);
    reg = nmo_type_registry_find_by_guid(registry, e1);
    ASSERT_EQ(&test_base_alias_from_string, reg->vtable->from_string);
    ASSERT_EQ(NMO_TYPE_VTABLE_SOURCE_BASE_DEFAULT, reg->ext->vtable_source);
    uint32_t uv = 0u;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&uv, reg, registry, "base-vtable"));
    ASSERT_EQ(99u, uv);

    /* Case 2: explicit vtable matching base is preserved on metadata registration */
    nmo_guid_t b2 = NMO_GUID(0xDEADBEEFu, 0x00000028u), e2 = NMO_GUID(0xDEADBEEFu, 0x00000029u);
    nmo_type_descriptor_t b2d = make_type_desc(
        b2, "ExplicitBaseStorage", NMO_TYPE_CATEGORY_SCALAR,
        sizeof(uint32_t), alignof(uint32_t), NMO_NULL_GUID, NULL, 0, &k_base_vtable);
    nmo_type_descriptor_t e2d = make_type_desc(
        e2, "ExplicitEnumUsesBaseVtable", NMO_TYPE_CATEGORY_ENUM,
        sizeof(uint32_t), alignof(uint32_t), b2, NULL, 0, &k_base_vtable);
    (void)register_custom_type(registry, &b2d);
    reg = register_custom_type(registry, &e2d);
    ASSERT_EQ(&k_base_vtable, reg->vtable);
    ASSERT_EQ(NMO_OK, register_single_enum_meta(registry, reg->id, "Named", 7, NULL));
    reg = nmo_type_registry_find_by_guid(registry, e2);
    ASSERT_EQ(k_base_vtable.to_string, reg->vtable->to_string);
    ASSERT_EQ(k_base_vtable.from_string, reg->vtable->from_string);
    uv = 0u;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&uv, reg, registry, "base-vtable"));
    ASSERT_EQ(99u, uv);

    /* Case 3: partial explicit vtable merges metadata default, then reverts to merged base default */
    nmo_guid_t b3 = NMO_GUID(0xDEADBEEFu, 0x0000002Au), e3 = NMO_GUID(0xDEADBEEFu, 0x0000002Bu);
    nmo_type_descriptor_t b3d = make_type_desc(
        b3, "DefaultFilledBase", NMO_TYPE_CATEGORY_SCALAR,
        sizeof(uint32_t), alignof(uint32_t), NMO_NULL_GUID, NULL, 0, &k_base_vtable);
    nmo_type_descriptor_t e3d = make_type_desc(
        e3, "MetadataReplacesDefaultFilledEnum", NMO_TYPE_CATEGORY_ENUM,
        sizeof(uint32_t), alignof(uint32_t), b3, NULL, 0, &k_partial_vtable);
    (void)register_custom_type(registry, &b3d);
    reg = register_custom_type(registry, &e3d);
    ASSERT_EQ(&test_base_alias_from_string, reg->vtable->from_string);
    ASSERT_EQ(NMO_OK, register_single_enum_meta(registry, reg->id, "Named", 7, NULL));
    reg = nmo_type_registry_find_by_guid(registry, e3);
    ASSERT_EQ(&test_partial_validate, reg->vtable->validate);
    ASSERT_NE(&test_base_alias_from_string, reg->vtable->from_string);
    iv = 0;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&iv, reg, registry, "Named"));
    ASSERT_EQ(7, iv);

    nmo_type_registry_unregister_metadata(registry, reg->id);
    reg = nmo_type_registry_find_by_guid(registry, e3);
    ASSERT_EQ(&test_partial_validate, reg->vtable->validate);
    ASSERT_EQ(&test_base_alias_from_string, reg->vtable->from_string);
    ASSERT_EQ(NMO_TYPE_VTABLE_SOURCE_MERGED_DEFAULT, reg->ext->vtable_source);
    uv = 0u;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&uv, reg, registry, "base-vtable"));
    ASSERT_EQ(99u, uv);
}

TEST(type_string, default_vtable_slot_scoping_unregister_and_missing_vtable) {
    /* Base unregister clears inherited default vtable */
    nmo_guid_t rb = NMO_GUID(0xDEADBEEFu, 0x0000003Au), rc = NMO_GUID(0xDEADBEEFu, 0x0000003Bu);
    nmo_type_descriptor_t rbd = make_type_desc(
        rb, "RemovedBase", NMO_TYPE_CATEGORY_SCALAR,
        sizeof(uint32_t), alignof(uint32_t), NMO_NULL_GUID, NULL, 0, &k_base_vtable);
    nmo_type_descriptor_t rcd = make_type_desc(
        rc, "ChildLosesRemovedBase", NMO_TYPE_CATEGORY_SCALAR,
        sizeof(uint32_t), alignof(uint32_t), rb, NULL, 0, NULL);
    (void)register_custom_type(registry, &rbd);
    const nmo_type_descriptor_t *child = register_custom_type(registry, &rcd);
    ASSERT_EQ(&test_base_alias_from_string, child->vtable->from_string);
    ASSERT_EQ(NMO_OK, nmo_type_registry_unregister(registry, rb));
    child = nmo_type_registry_find_by_guid(registry, rc);
    ASSERT_EQ(NULL, child->vtable);
    uint32_t uv = 0u;
    ASSERT_EQ(NMO_ERR_NOT_IMPLEMENTED, nmo_type_value_from_string(&uv, child, registry, "base-vtable"));

    /* Base default inheritance only fills string slots */
    static const nmo_type_vtable_t rich_base = {
        .create = test_default_create, .hash = test_default_hash,
        .to_string = test_base_alias_to_string, .from_string = test_base_alias_from_string,
    };
    nmo_guid_t sb = NMO_GUID(0xDEADBEEFu, 0x0000003Eu), sc = NMO_GUID(0xDEADBEEFu, 0x0000003Fu);
    nmo_type_descriptor_t sbd = make_type_desc(
        sb, "StringSlotBase", NMO_TYPE_CATEGORY_SCALAR,
        sizeof(uint32_t), alignof(uint32_t), NMO_NULL_GUID, NULL, 0, &rich_base);
    nmo_type_descriptor_t scd = make_type_desc(
        sc, "StringSlotChild", NMO_TYPE_CATEGORY_SCALAR,
        sizeof(uint32_t), alignof(uint32_t), sb, NULL, 0, NULL);
    (void)register_custom_type(registry, &sbd);
    child = register_custom_type(registry, &scd);
    ASSERT_EQ(&test_base_alias_to_string, child->vtable->to_string);
    ASSERT_EQ(&test_base_alias_from_string, child->vtable->from_string);
    ASSERT_EQ(NULL, child->vtable->create);
    ASSERT_EQ(NULL, child->vtable->hash);

    /* Merged category default only fills string slots */
    nmo_type_descriptor_t oref = make_type_desc(
        NMO_GUID(0xDEADBEEFu, 0x00000040u), "PartialObjectRef", NMO_TYPE_CATEGORY_OBJECT_REF,
        sizeof(uint32_t), alignof(uint32_t), NMO_NULL_GUID, NULL, 0, &k_partial_vtable);
    const nmo_type_descriptor_t *reg = register_custom_type(registry, &oref);
    ASSERT_EQ(&test_partial_validate, reg->vtable->validate);
    ASSERT_NE(NULL, reg->vtable->to_string);
    ASSERT_NE(NULL, reg->vtable->from_string);
    ASSERT_EQ(NULL, reg->vtable->create);
    ASSERT_EQ(NULL, reg->vtable->destroy);
    ASSERT_EQ(NULL, reg->vtable->copy);

    /* Scalar without vtable is rejected */
    nmo_type_descriptor_t unhandled = make_type_desc(
        NMO_GUID(0xDEADBEEFu, 0x00000011u), "UnhandledScalar", NMO_TYPE_CATEGORY_SCALAR,
        sizeof(int32_t), alignof(int32_t), NMO_NULL_GUID, NULL, 0, NULL);
    reg = register_custom_type(registry, &unhandled);
    ASSERT_EQ(NULL, reg->vtable);
    int32_t iv = 0;
    ASSERT_EQ(NMO_ERR_NOT_IMPLEMENTED, nmo_type_value_from_string(&iv, reg, registry, "42"));
}

TEST(type_string, metadata_finalize_guards) {
    /* Registering metadata on a finalized registry is rejected */
    nmo_type_descriptor_t d1 = make_type_desc(
        NMO_GUID(0xDEADBEEFu, 0x0000003Cu), "FinalizedMetadataEnum", NMO_TYPE_CATEGORY_ENUM,
        sizeof(int32_t), alignof(int32_t), NMO_NULL_GUID, NULL, 0, NULL);
    const nmo_type_descriptor_t *r1 = register_custom_type(registry, &d1);
    ASSERT_EQ(NMO_SPECIALIZED_INDEX_INVALID, r1->specialized_index);

    /* Existing metadata cannot be unregistered after finalize */
    nmo_type_descriptor_t d2 = make_type_desc(
        NMO_GUID(0xDEADBEEFu, 0x0000003Du), "FinalizedMetadataRemovalEnum", NMO_TYPE_CATEGORY_ENUM,
        sizeof(int32_t), alignof(int32_t), NMO_NULL_GUID, NULL, 0, NULL);
    const nmo_type_descriptor_t *r2 = register_custom_type(registry, &d2);
    ASSERT_EQ(NMO_OK, register_single_enum_meta(registry, r2->id, "Named", 7, NULL));
    ASSERT_NE(NULL, nmo_type_registry_get_metadata(registry, r2->id));

    ASSERT_EQ(NMO_OK, nmo_type_registry_finalize(registry));

    ASSERT_EQ(NMO_ERR_INVALID_STATE, register_single_enum_meta(registry, r1->id, "Named", 7, NULL));
    ASSERT_EQ(NMO_SPECIALIZED_INDEX_INVALID, r1->specialized_index);
    ASSERT_EQ(NULL, nmo_type_registry_get_metadata(registry, r1->id));

    nmo_type_registry_unregister_metadata(registry, r2->id);
    ASSERT_NE(NULL, nmo_type_registry_get_metadata(registry, r2->id));
    ASSERT_NE(NMO_SPECIALIZED_INDEX_INVALID, r2->specialized_index);
    int32_t iv = 0;
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&iv, r2, registry, "Named"));
    ASSERT_EQ(7, iv);
}

TEST(type_string, registry_destroy_releases_merged_vtables_and_metadata_without_leaks) {
    /* 1. Merged default vtable released on destroy */
    nmo_allocator_stats_t stats = {0};
    nmo_allocator_tracking_t tracking;
    nmo_allocator_t tracked_alloc =
        nmo_allocator_tracking_init(&tracking, nmo_allocator_default(), &stats);
    nmo_arena_t *a1 = nmo_arena_create(NULL, 65536);
    ASSERT_NE(NULL, a1);
    nmo_type_registry_t *r1 = nmo_type_registry_create_ex(a1, tracked_alloc);
    ASSERT_NE(NULL, r1);

    nmo_type_descriptor_t d1 = make_type_desc(
        NMO_GUID(0xDEADBEEFu, 0x00000023u), "PartialObjRef", NMO_TYPE_CATEGORY_OBJECT_REF,
        sizeof(uint32_t), alignof(uint32_t), NMO_NULL_GUID, NULL, 0, &k_partial_vtable);
    const nmo_type_descriptor_t *t1 = register_custom_type(r1, &d1);
    ASSERT_NE(&k_partial_vtable, t1->vtable);
    ASSERT_EQ(&test_partial_validate, t1->vtable->validate);
    ASSERT_NE(NULL, t1->vtable->from_string);

    nmo_type_registry_destroy(r1);
    nmo_arena_destroy(a1);
    ASSERT_EQ((size_t)0, stats.current_bytes);
    ASSERT_EQ(stats.total_allocations, stats.total_frees);

    /* 2. Finalized registry releases metadata on destroy */
    memset(&stats, 0, sizeof(stats));
    tracked_alloc = nmo_allocator_tracking_init(&tracking, nmo_allocator_default(), &stats);
    nmo_arena_t *a2 = nmo_arena_create(NULL, 65536);
    ASSERT_NE(NULL, a2);
    nmo_type_registry_t *r2 = nmo_type_registry_create_ex(a2, tracked_alloc);
    ASSERT_NE(NULL, r2);

    nmo_type_descriptor_t d2 = make_type_desc(
        NMO_GUID(0xDEADBEEFu, 0x0000003Eu), "FinalizedDestroyMetadataEnum", NMO_TYPE_CATEGORY_ENUM,
        sizeof(int32_t), alignof(int32_t), NMO_NULL_GUID, NULL, 0, NULL);
    const nmo_type_descriptor_t *t2 = register_custom_type(r2, &d2);
    ASSERT_EQ(NMO_OK, register_single_enum_meta(r2, t2->id, "Named", 7, "Named value"));
    ASSERT_EQ(NMO_OK, nmo_type_registry_finalize(r2));

    nmo_type_registry_destroy(r2);
    nmo_arena_destroy(a2);
    ASSERT_EQ((size_t)0, stats.current_bytes);
    ASSERT_EQ(stats.total_allocations, stats.total_frees);

    /* 3. Metadata copy OOM releases partial copy cleanly */
    metadata_fail_allocator_state_t fstate = {
        .base = nmo_allocator_default(), .fail_on_call = SIZE_MAX,
    };
    nmo_allocator_t fail_alloc = nmo_allocator_custom(metadata_fail_alloc, metadata_fail_free, &fstate);
    nmo_arena_t *a3 = nmo_arena_create(NULL, 65536);
    ASSERT_NE(NULL, a3);
    nmo_type_registry_t *r3 = nmo_type_registry_create_ex(a3, fail_alloc);
    ASSERT_NE(NULL, r3);

    nmo_type_descriptor_t d3 = make_type_desc(
        NMO_GUID(0xDEADBEEFu, 0x0000003Fu), "FailingMetadataEnum", NMO_TYPE_CATEGORY_ENUM,
        sizeof(int32_t), alignof(int32_t), NMO_NULL_GUID, NULL, 0, NULL);
    const nmo_type_descriptor_t *t3 = register_custom_type(r3, &d3);

    nmo_enum_descriptor_t vals[] = {
        { .name = "First", .value = 1, .description = "First value" },
        { .name = "Second", .value = 2, .description = "Second value" },
    };
    nmo_specialized_metadata_t meta = {0};
    meta.type_id = t3->id;
    meta.metadata_type = NMO_METADATA_TYPE_ENUM;
    meta.enum_meta.values = vals;
    meta.enum_meta.value_count = 2;

    fstate.fail_on_call = fstate.alloc_calls + 4u;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_type_registry_register_metadata(r3, &meta));
    fstate.fail_on_call = SIZE_MAX;
    ASSERT_EQ(NULL, nmo_type_registry_get_metadata(r3, t3->id));

    nmo_type_registry_destroy(r3);
    nmo_arena_destroy(a3);
    ASSERT_EQ(fstate.successful_allocations, fstate.frees);
}

/* ============================================================================
 * Main Test Runner
 * ============================================================================ */

TEST_MAIN_BEGIN()
    REGISTER_TEST(type_string, vtable_source_public_values_are_stable);
    REGISTER_TEST_WITH_FIXTURE(type_string, float_conversions, setup, teardown);
    REGISTER_TEST_WITH_FIXTURE(type_string, integer_and_double_conversions, setup, teardown);
    REGISTER_TEST_WITH_FIXTURE(type_string, bool_conversions_and_int_sized_semantics, setup, teardown);
    REGISTER_TEST_WITH_FIXTURE(type_string, vector_and_quaternion_conversions, setup, teardown);
    REGISTER_TEST_WITH_FIXTURE(type_string, angle_color_rect_box_euler_conversions, setup, teardown);
    REGISTER_TEST_WITH_FIXTURE(type_string, enum_and_flags_conversions, setup, teardown);
    REGISTER_TEST_WITH_FIXTURE(type_string, flags_to_string_stays_in_short_buffers, setup, teardown);
    REGISTER_TEST_WITH_FIXTURE(type_string, string_escape_object_id_guid_and_placeholders, setup, teardown);
    REGISTER_TEST_WITH_FIXTURE(type_string, reflected_ref_field_get_set_is_atomic, setup, teardown);
    REGISTER_TEST_WITH_FIXTURE(type_string, packed_color_field_uses_argb_hex, setup, teardown);
    REGISTER_TEST_WITH_FIXTURE(type_string, reflected_struct_and_object_ref_fields, setup, teardown);
    REGISTER_TEST_WITH_FIXTURE(type_string, pointer_array_and_pointer_scalar_fields, setup, teardown);
    REGISTER_TEST_WITH_FIXTURE(type_string, inline_nmo_array_formatting_and_arena_parsing, setup, teardown);
    REGISTER_TEST_WITH_FIXTURE(type_string, base_vtable_inheritance_and_late_registration, setup, teardown);
    REGISTER_TEST_WITH_FIXTURE(type_string, enum_metadata_vtable_precedence_and_unregister, setup, teardown);
    REGISTER_TEST_WITH_FIXTURE(type_string, default_vtable_slot_scoping_unregister_and_missing_vtable, setup, teardown);
    REGISTER_TEST_WITH_FIXTURE(type_string, metadata_finalize_guards, setup, teardown);
    REGISTER_TEST(type_string, registry_destroy_releases_merged_vtables_and_metadata_without_leaks);
TEST_MAIN_END()
