/**
 * @file test_data_roundtrip.c
 * @brief Test data section serialization round-trip
 * 
 * This suite validates data section round-trip with VERSION1-compatible
 * chunk serialization, including chunk payload parsing.
 */

#include "../test_framework.h"
#include <string.h>
#include "format/nmo_data.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_chunk_pool.h"
#include "core/nmo_arena.h"
#include "core/nmo_guid.h"
#include "core/nmo_utils.h"

/* Test registration */
static void test_empty_data_section(void);
static void test_manager_guid_roundtrip(void);
static void test_object_metadata_roundtrip(void);
static void test_mixed_data_roundtrip(void);
static void test_manager_with_chunk_data(void);
static void test_manager_preserves_serialized_file_option(void);
static void test_manager_chunk_with_data_size_unset(void);
static void test_object_chunk_with_data_size_unset(void);
static void test_parse_with_chunk_pool(void);
static void test_parse_failure_is_atomic(void);
static void test_parse_ex_keeps_chunks_past_scratch(void);

static void register_tests(void) {
    test_register("data_roundtrip", "empty_data_section", test_empty_data_section);
    test_register("data_roundtrip", "manager_guid_roundtrip", test_manager_guid_roundtrip);
    test_register("data_roundtrip", "object_metadata_roundtrip", test_object_metadata_roundtrip);
    test_register("data_roundtrip", "mixed_data_roundtrip", test_mixed_data_roundtrip);
    test_register("data_roundtrip", "manager_with_chunk_data", test_manager_with_chunk_data);
    test_register("data_roundtrip", "manager_preserves_serialized_file_option",
                  test_manager_preserves_serialized_file_option);
    test_register("data_roundtrip", "manager_chunk_with_data_size_unset", test_manager_chunk_with_data_size_unset);
    test_register("data_roundtrip", "object_chunk_with_data_size_unset", test_object_chunk_with_data_size_unset);
    test_register("data_roundtrip", "parse_with_chunk_pool", test_parse_with_chunk_pool);
    test_register("data_roundtrip", "parse_failure_is_atomic", test_parse_failure_is_atomic);
    test_register("data_roundtrip", "parse_ex_keeps_chunks_past_scratch",
                  test_parse_ex_keeps_chunks_past_scratch);
}

static void test_empty_data_section(void) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    
    nmo_data_section_t data = {0};
    data.manager_count = 0;
    data.object_count = 0;
    
    /* Calculate size */
    size_t size = nmo_data_section_calculate_size(&data, 8, arena);
    ASSERT_EQ(size, 0);
    
    /* Serialize */
    uint8_t buffer[100];
    size_t bytes_written = 0;
    nmo_status_t result = nmo_data_section_serialize(&data, 8, buffer, sizeof(buffer), &bytes_written, arena);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_EQ(bytes_written, 0);
    
    /* Parse back */
    nmo_data_section_t parsed = {0};
    result = nmo_data_section_parse(buffer, bytes_written, 8, &parsed, NULL, arena);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_EQ(parsed.manager_count, 0);
    ASSERT_EQ(parsed.object_count, 0);
    
    nmo_arena_destroy(arena);
}

static void test_manager_guid_roundtrip(void) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    
    /* Create data section with one manager */
    nmo_data_section_t data = {0};
    data.manager_count = 1;
    data.managers = (nmo_manager_data_t*)nmo_arena_alloc(arena, sizeof(nmo_manager_data_t), 8);
    ASSERT_NOT_NULL(data.managers);
    memset(data.managers, 0, sizeof(nmo_manager_data_t));
    
    /* Setup manager GUID */
    data.managers[0].guid.d1 = 0x12345678;
    data.managers[0].guid.d2 = 0x9ABCDEF0;
    data.managers[0].data_size = 0;  /* No chunk data */
    data.managers[0].chunk = NULL;
    
    /* Calculate size: GUID (8) + size (4) = 12 bytes */
    size_t expected_size = 12;
    size_t calculated_size = nmo_data_section_calculate_size(&data, 8, arena);
    ASSERT_EQ(calculated_size, expected_size);
    
    /* Serialize */
    uint8_t* buffer = (uint8_t*)nmo_arena_alloc(arena, calculated_size + 100, 16);
    ASSERT_NOT_NULL(buffer);
    size_t bytes_written = 0;
    nmo_status_t result = nmo_data_section_serialize(&data, 8, buffer, calculated_size + 100, &bytes_written, arena);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_EQ(bytes_written, expected_size);
    
    /* Parse it back */
    nmo_data_section_t parsed = {0};
    parsed.manager_count = 1;
    result = nmo_data_section_parse(buffer, bytes_written, 8, &parsed, NULL, arena);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_EQ(parsed.manager_count, 1);
    ASSERT_NOT_NULL(parsed.managers);
    
    /* Verify GUID */
    ASSERT_EQ(parsed.managers[0].guid.d1, 0x12345678);
    ASSERT_EQ(parsed.managers[0].guid.d2, 0x9ABCDEF0);
    ASSERT_EQ(parsed.managers[0].data_size, 0);
    ASSERT_NULL(parsed.managers[0].chunk);
    
    nmo_arena_destroy(arena);
}

static void test_object_metadata_roundtrip(void) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    
    /* Create data section with two objects */
    nmo_data_section_t data = {0};
    data.object_count = 2;
    data.objects = (nmo_object_data_t*)nmo_arena_alloc(arena, sizeof(nmo_object_data_t) * 2, 8);
    ASSERT_NOT_NULL(data.objects);
    memset(data.objects, 0, sizeof(nmo_object_data_t) * 2);
    
    /* No chunk data for now */
    data.objects[0].data_size = 0;
    data.objects[0].chunk = NULL;
    data.objects[1].data_size = 0;
    data.objects[1].chunk = NULL;
    
    /* Calculate size: 2 * size (4) = 8 bytes */
    size_t expected_size = 8;
    size_t calculated_size = nmo_data_section_calculate_size(&data, 8, arena);
    ASSERT_EQ(calculated_size, expected_size);
    
    /* Serialize */
    uint8_t* buffer = (uint8_t*)nmo_arena_alloc(arena, calculated_size + 100, 16);
    ASSERT_NOT_NULL(buffer);
    size_t bytes_written = 0;
    nmo_status_t result = nmo_data_section_serialize(&data, 8, buffer, calculated_size + 100, &bytes_written, arena);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_EQ(bytes_written, expected_size);
    
    /* Parse it back */
    nmo_data_section_t parsed = {0};
    parsed.object_count = 2;
    result = nmo_data_section_parse(buffer, bytes_written, 8, &parsed, NULL, arena);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_EQ(parsed.object_count, 2);
    ASSERT_NOT_NULL(parsed.objects);
    
    /* Verify objects */
    ASSERT_EQ(parsed.objects[0].data_size, 0);
    ASSERT_NULL(parsed.objects[0].chunk);
    ASSERT_EQ(parsed.objects[1].data_size, 0);
    ASSERT_NULL(parsed.objects[1].chunk);
    
    nmo_arena_destroy(arena);
}

static void test_mixed_data_roundtrip(void) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    
    /* Create data section */
    nmo_data_section_t data = {0};
    data.manager_count = 2;
    data.object_count = 3;
    
    /* Allocate arrays */
    data.managers = (nmo_manager_data_t*)nmo_arena_alloc(arena, sizeof(nmo_manager_data_t) * 2, 8);
    data.objects = (nmo_object_data_t*)nmo_arena_alloc(arena, sizeof(nmo_object_data_t) * 3, 8);
    ASSERT_NOT_NULL(data.managers);
    ASSERT_NOT_NULL(data.objects);
    memset(data.managers, 0, sizeof(nmo_manager_data_t) * 2);
    memset(data.objects, 0, sizeof(nmo_object_data_t) * 3);
    
    /* Setup managers */
    data.managers[0].guid.d1 = 0xAAAAAAAA;
    data.managers[0].guid.d2 = 0xBBBBBBBB;
    data.managers[1].guid.d1 = 0xCCCCCCCC;
    data.managers[1].guid.d2 = 0xDDDDDDDD;
    
    /* Calculate size: 2 * (GUID + size) + 3 * size = 2*12 + 3*4 = 36 bytes */
    size_t expected_size = 36;
    size_t calculated_size = nmo_data_section_calculate_size(&data, 8, arena);
    ASSERT_EQ(calculated_size, expected_size);
    
    /* Serialize */
    uint8_t* buffer = (uint8_t*)nmo_arena_alloc(arena, calculated_size + 100, 16);
    ASSERT_NOT_NULL(buffer);
    size_t bytes_written = 0;
    nmo_status_t result = nmo_data_section_serialize(&data, 8, buffer, calculated_size + 100, &bytes_written, arena);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_EQ(bytes_written, expected_size);
    
    /* Parse it back */
    nmo_data_section_t parsed = {0};
    parsed.manager_count = 2;
    parsed.object_count = 3;
    result = nmo_data_section_parse(buffer, bytes_written, 8, &parsed, NULL, arena);
    ASSERT_EQ(result, NMO_OK);
    
    /* Verify managers */
    ASSERT_EQ(parsed.managers[0].guid.d1, 0xAAAAAAAA);
    ASSERT_EQ(parsed.managers[0].guid.d2, 0xBBBBBBBB);
    ASSERT_EQ(parsed.managers[1].guid.d1, 0xCCCCCCCC);
    ASSERT_EQ(parsed.managers[1].guid.d2, 0xDDDDDDDD);
    
    nmo_arena_destroy(arena);
}

static void test_manager_with_chunk_data(void) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    
    /* Create data section with one manager */
    nmo_data_section_t data = {0};
    data.manager_count = 1;
    data.managers = (nmo_manager_data_t*)nmo_arena_alloc(arena, sizeof(nmo_manager_data_t), 8);
    ASSERT_NOT_NULL(data.managers);
    memset(data.managers, 0, sizeof(nmo_manager_data_t));
    
    /* Setup manager GUID */
    data.managers[0].guid.d1 = 0x12345678;
    data.managers[0].guid.d2 = 0x9ABCDEF0;
    
    /* Create a chunk with some data */
    nmo_chunk_t* chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    
    /* Set chunk properties using API */
    nmo_chunk_set_data_version(chunk, 1);
    // Note: chunk_version and chunk_class_id don't have public setters,
    // they are set during chunk creation/serialization
    
    /* Write data using API instead of direct manipulation */
    nmo_status_t write_result = nmo_chunk_start_write(chunk);
    ASSERT_EQ(write_result, NMO_OK);
    write_result = nmo_chunk_write_dword(chunk, 0xDEADBEEF);
    ASSERT_EQ(write_result, NMO_OK);
    write_result = nmo_chunk_write_dword(chunk, 0xCAFEBABE);
    ASSERT_EQ(write_result, NMO_OK);
    write_result = nmo_chunk_write_dword(chunk, 0x12345678);
    ASSERT_EQ(write_result, NMO_OK);
    nmo_chunk_close(chunk);
    
    /* Serialize chunk to get its size */
    void* chunk_data = NULL;
    size_t chunk_size = 0;
    nmo_status_t result = nmo_chunk_serialize_version1(chunk, &chunk_data, &chunk_size, arena);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_NOT_NULL(chunk_data);
    ASSERT_GT(chunk_size, 0);
    
    printf("  Chunk serialized to %zu bytes\n", chunk_size);
    
    data.managers[0].chunk = chunk;
    data.managers[0].data_size = (uint32_t)chunk_size;
    
    /* Calculate total size: GUID (8) + size (4) + chunk_data */
    size_t expected_size = 8 + 4 + chunk_size;
    size_t calculated_size = nmo_data_section_calculate_size(&data, 8, arena);
    ASSERT_EQ(calculated_size, expected_size);
    
    /* Serialize */
    uint8_t* buffer = (uint8_t*)nmo_arena_alloc(arena, calculated_size + 100, 16);
    ASSERT_NOT_NULL(buffer);
    size_t bytes_written = 0;
    result = nmo_data_section_serialize(&data, 8, buffer, calculated_size + 100, &bytes_written, arena);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_EQ(bytes_written, expected_size);
    
    printf("  Data section serialized to %zu bytes\n", bytes_written);
    
    /* Parse it back */
    nmo_data_section_t parsed = {0};
    parsed.manager_count = 1;
    result = nmo_data_section_parse(buffer, bytes_written, 8, &parsed, NULL, arena);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_EQ(parsed.manager_count, 1);
    ASSERT_NOT_NULL(parsed.managers);
    
    /* Verify GUID */
    ASSERT_EQ(parsed.managers[0].guid.d1, 0x12345678);
    ASSERT_EQ(parsed.managers[0].guid.d2, 0x9ABCDEF0);
    ASSERT_EQ(parsed.managers[0].data_size, chunk_size);
    ASSERT_NOT_NULL(parsed.managers[0].chunk);
    
    /* Verify chunk properties using API */
    nmo_chunk_t* parsed_chunk = parsed.managers[0].chunk;
    ASSERT_EQ(nmo_chunk_get_data_version(parsed_chunk), 1);
    // Note: chunk_version and chunk_class_id don't have public getters
    // We verify the data size and content instead
    ASSERT_EQ(nmo_chunk_get_data_size(parsed_chunk), 12);  /* 3 DWORDs = 12 bytes */
    
    /* Verify chunk data by reading it back */
    nmo_status_t read_result = nmo_chunk_start_read(parsed_chunk);
    ASSERT_EQ(read_result, NMO_OK);
    uint32_t dword1, dword2, dword3;
    read_result = nmo_chunk_read_dword(parsed_chunk, &dword1);
    ASSERT_EQ(read_result, NMO_OK);
    ASSERT_EQ(dword1, 0xDEADBEEF);
    read_result = nmo_chunk_read_dword(parsed_chunk, &dword2);
    ASSERT_EQ(read_result, NMO_OK);
    ASSERT_EQ(dword2, 0xCAFEBABE);
    read_result = nmo_chunk_read_dword(parsed_chunk, &dword3);
    ASSERT_EQ(read_result, NMO_OK);
    ASSERT_EQ(dword3, 0x12345678);
    
    nmo_arena_destroy(arena);
}

static void test_manager_preserves_serialized_file_option(void)
{
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);

    for (unsigned file = 0; file < 2; ++file) {
        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
        if (file != 0) {
            chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
            ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 42));
        } else {
            /* A standalone chunk can carry its own object-ID tracking table. */
            ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(chunk, 42));
            ASSERT_EQ(1u, chunk->ids.count);
        }
        nmo_chunk_close(chunk);
        nmo_manager_data_t manager = {.guid = {0x12345678, 0x9abcdef0}, .chunk = chunk};
        nmo_data_section_t source = {.manager_count = 1, .managers = &manager};
        uint8_t before[64], after[64];
        size_t before_size, after_size;
        ASSERT_EQ(NMO_OK, nmo_data_section_serialize(
            &source, 8, before, sizeof(before), &before_size, arena));
        ASSERT_EQ(file != 0, (before[15] & NMO_CHUNK_OPTION_FILE) != 0);

        nmo_data_section_t parsed = {.manager_count = 1};
        ASSERT_EQ(NMO_OK, nmo_data_section_parse(before, before_size, 8, &parsed, NULL, arena));
        ASSERT_NOT_NULL(parsed.managers[0].chunk);
        ASSERT_TRUE((parsed.managers[0].chunk->chunk_options & NMO_CHUNK_OPTION_FILE) != 0);
        ASSERT_EQ(NMO_OK, nmo_data_section_serialize(
            &parsed, 8, after, sizeof(after), &after_size, arena));
        ASSERT_EQ(before_size, after_size);
        ASSERT_EQ(0, memcmp(before, after, before_size));
        ASSERT_TRUE((parsed.managers[0].chunk->chunk_options & NMO_CHUNK_OPTION_FILE) != 0);
    }
    nmo_arena_destroy(arena);
}

static void test_manager_chunk_with_data_size_unset(void) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);

    nmo_data_section_t data = {0};
    data.manager_count = 1;
    data.managers = (nmo_manager_data_t*)nmo_arena_alloc(arena, sizeof(nmo_manager_data_t), 8);
    ASSERT_NOT_NULL(data.managers);
    memset(data.managers, 0, sizeof(nmo_manager_data_t));

    data.managers[0].guid.d1 = 0x11112222;
    data.managers[0].guid.d2 = 0x33334444;

    nmo_chunk_t* chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);

    nmo_status_t result = nmo_chunk_start_write(chunk);
    ASSERT_EQ(result, NMO_OK);
    result = nmo_chunk_write_dword(chunk, 0x01020304u);
    ASSERT_EQ(result, NMO_OK);
    result = nmo_chunk_write_dword(chunk, 0xA0B0C0D0u);
    ASSERT_EQ(result, NMO_OK);
    nmo_chunk_close(chunk);

    data.managers[0].chunk = chunk;
    data.managers[0].data_size = 0;

    size_t calc_size = nmo_data_section_calculate_size(&data, 8, arena);
    ASSERT_GT(calc_size, 12u);

    uint8_t* buffer = (uint8_t*)nmo_arena_alloc(arena, calc_size + 64u, 16);
    ASSERT_NOT_NULL(buffer);
    size_t bytes_written = 0;
    result = nmo_data_section_serialize(&data, 8, buffer, calc_size + 64u, &bytes_written, arena);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_GT(bytes_written, 12u);

    nmo_data_section_t parsed = {0};
    parsed.manager_count = 1;
    result = nmo_data_section_parse(buffer, bytes_written, 8, &parsed, NULL, arena);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_NOT_NULL(parsed.managers);
    ASSERT_NOT_NULL(parsed.managers[0].chunk);

    nmo_chunk_t* parsed_chunk = parsed.managers[0].chunk;
    result = nmo_chunk_start_read(parsed_chunk);
    ASSERT_EQ(result, NMO_OK);

    uint32_t v1 = 0;
    uint32_t v2 = 0;
    result = nmo_chunk_read_dword(parsed_chunk, &v1);
    ASSERT_EQ(result, NMO_OK);
    result = nmo_chunk_read_dword(parsed_chunk, &v2);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_EQ(v1, 0x01020304u);
    ASSERT_EQ(v2, 0xA0B0C0D0u);

    nmo_arena_destroy(arena);
}

static void test_object_chunk_with_data_size_unset(void) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);

    nmo_data_section_t data = {0};
    data.object_count = 1;
    data.objects = (nmo_object_data_t*)nmo_arena_alloc(arena, sizeof(nmo_object_data_t), 8);
    ASSERT_NOT_NULL(data.objects);
    memset(data.objects, 0, sizeof(nmo_object_data_t));

    nmo_chunk_t* chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);

    nmo_status_t result = nmo_chunk_start_write(chunk);
    ASSERT_EQ(result, NMO_OK);
    result = nmo_chunk_write_dword(chunk, 0xABCDEF01u);
    ASSERT_EQ(result, NMO_OK);
    result = nmo_chunk_write_dword(chunk, 0x10203040u);
    ASSERT_EQ(result, NMO_OK);
    nmo_chunk_close(chunk);

    data.objects[0].object_id = 7;
    data.objects[0].chunk = chunk;
    data.objects[0].data_size = 0;

    size_t calc_size = nmo_data_section_calculate_size(&data, 8, arena);
    ASSERT_GT(calc_size, 4u);

    uint8_t* buffer = (uint8_t*)nmo_arena_alloc(arena, calc_size + 64u, 16);
    ASSERT_NOT_NULL(buffer);
    size_t bytes_written = 0;
    result = nmo_data_section_serialize(&data, 8, buffer, calc_size + 64u, &bytes_written, arena);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_GT(bytes_written, 4u);

    nmo_data_section_t parsed = {0};
    parsed.object_count = 1;
    result = nmo_data_section_parse(buffer, bytes_written, 8, &parsed, NULL, arena);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_NOT_NULL(parsed.objects);
    ASSERT_NOT_NULL(parsed.objects[0].chunk);

    nmo_chunk_t* parsed_chunk = parsed.objects[0].chunk;
    result = nmo_chunk_start_read(parsed_chunk);
    ASSERT_EQ(result, NMO_OK);

    uint32_t v1 = 0;
    uint32_t v2 = 0;
    result = nmo_chunk_read_dword(parsed_chunk, &v1);
    ASSERT_EQ(result, NMO_OK);
    result = nmo_chunk_read_dword(parsed_chunk, &v2);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_EQ(v1, 0xABCDEF01u);
    ASSERT_EQ(v2, 0x10203040u);

    nmo_arena_destroy(arena);
}

static void test_parse_with_chunk_pool(void) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);

    nmo_chunk_pool_t *pool = nmo_chunk_pool_create(4, arena);
    ASSERT_NOT_NULL(pool);

    /* Build a simple chunk and serialize it to VERSION1 format */
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);

    nmo_status_t write_result = nmo_chunk_start_write(chunk);
    ASSERT_EQ(write_result, NMO_OK);
    write_result = nmo_chunk_write_dword(chunk, 0xDEADBEEF);
    ASSERT_EQ(write_result, NMO_OK);
    write_result = nmo_chunk_write_dword(chunk, 0xCAFEBABE);
    ASSERT_EQ(write_result, NMO_OK);
    nmo_chunk_close(chunk);

    void *chunk_data = NULL;
    size_t chunk_size = 0;
    nmo_status_t ser_result = nmo_chunk_serialize_version1(chunk, &chunk_data, &chunk_size, arena);
    ASSERT_EQ(ser_result, NMO_OK);
    ASSERT_NOT_NULL(chunk_data);
    ASSERT_GT(chunk_size, 0u);

    const size_t buffer_size = 4 + chunk_size; /* data_size + chunk payload */
    uint8_t *buffer = (uint8_t *)nmo_arena_alloc(arena, buffer_size, 4);
    ASSERT_NOT_NULL(buffer);

    nmo_write_u32_le(buffer, (uint32_t)chunk_size);
    memcpy(buffer + 4, chunk_data, chunk_size);

    nmo_data_section_t parsed = {0};
    parsed.object_count = 1;

    nmo_status_t parse_result = nmo_data_section_parse(buffer, buffer_size, 8, &parsed, pool, arena);
    ASSERT_EQ(parse_result, NMO_OK);
    ASSERT_NOT_NULL(parsed.objects);
    ASSERT_EQ(parsed.object_count, 1u);
    ASSERT_NOT_NULL(parsed.objects[0].chunk);

    size_t total = 0, available = 0, in_use = 0;
    nmo_chunk_pool_get_stats(pool, &total, &available, &in_use);
    ASSERT_EQ(total, 1u);
    ASSERT_EQ(in_use, 1u);
    ASSERT_EQ(available, 0u);

    nmo_arena_destroy(arena);
}

static void test_parse_failure_is_atomic(void) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_pool_t *pool = nmo_chunk_pool_create(2, arena);
    ASSERT_NOT_NULL(pool);

    nmo_chunk_t *source = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(source);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(source));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(source, 0x12345678u));
    nmo_chunk_close(source);

    void *chunk_data = NULL;
    size_t chunk_size = 0;
    ASSERT_EQ(NMO_OK,
              nmo_chunk_serialize_version1(
                  source, &chunk_data, &chunk_size, arena));
    ASSERT_NOT_NULL(chunk_data);

    size_t buffer_size = sizeof(uint32_t) + chunk_size;
    uint8_t *buffer = (uint8_t *)nmo_arena_alloc(arena, buffer_size, 4);
    ASSERT_NOT_NULL(buffer);
    nmo_write_u32_le(buffer, (uint32_t)chunk_size);
    memcpy(buffer + sizeof(uint32_t), chunk_data, chunk_size);

    nmo_object_data_t sentinel_object = {0};
    nmo_data_section_t parsed = {0};
    parsed.object_count = 2;
    parsed.objects = &sentinel_object;

    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,
              nmo_data_section_parse(
                  buffer, buffer_size, 8, &parsed, pool, arena));
    ASSERT_EQ(2u, parsed.object_count);
    ASSERT_EQ(&sentinel_object, parsed.objects);

    size_t total = 0;
    size_t available = 0;
    size_t in_use = 0;
    nmo_chunk_pool_get_stats(pool, &total, &available, &in_use);
    ASSERT_EQ(1u, total);
    ASSERT_EQ(1u, available);
    ASSERT_EQ(0u, in_use);

    nmo_arena_destroy(arena);
}

int main(void) {
    register_tests();
    return test_framework_run();
}

/* A loader parses into two arenas and drops the scratch one once the chunks
 * are handed on: the managers and every chunk must outlive it. */
static void test_parse_ex_keeps_chunks_past_scratch(void) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0xDEADBEEFu));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0xCAFEBABEu));
    nmo_chunk_close(chunk);
    void *chunk_data = NULL;
    size_t chunk_size = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_serialize_version1(chunk, &chunk_data, &chunk_size, arena));

    nmo_data_section_t data = {0};
    data.manager_count = 1;
    data.object_count = 1;
    data.managers = (nmo_manager_data_t *)nmo_arena_alloc(arena, sizeof(nmo_manager_data_t), 8);
    data.objects = (nmo_object_data_t *)nmo_arena_alloc(arena, sizeof(nmo_object_data_t), 8);
    ASSERT_NOT_NULL(data.managers);
    ASSERT_NOT_NULL(data.objects);
    memset(data.managers, 0, sizeof(nmo_manager_data_t));
    memset(data.objects, 0, sizeof(nmo_object_data_t));
    data.managers[0].guid.d1 = 0x12345678u;
    data.managers[0].chunk = chunk;
    data.managers[0].data_size = (uint32_t)chunk_size;
    data.objects[0].chunk = chunk;
    data.objects[0].data_size = (uint32_t)chunk_size;

    size_t size = nmo_data_section_calculate_size(&data, 8, arena);
    uint8_t *buffer = (uint8_t *)nmo_arena_alloc(arena, size, 16);
    ASSERT_NOT_NULL(buffer);
    size_t written = 0;
    ASSERT_EQ(NMO_OK, nmo_data_section_serialize(&data, 8, buffer, size, &written, arena));

    nmo_arena_t *keep = nmo_arena_create(NULL, 1024);
    nmo_arena_t *scratch = nmo_arena_create(NULL, 1024);
    ASSERT_NOT_NULL(keep);
    ASSERT_NOT_NULL(scratch);
    nmo_data_section_t parsed = {0};
    parsed.manager_count = 1;
    parsed.object_count = 1;
    ASSERT_EQ(NMO_OK, nmo_data_section_parse_ex(
        buffer, written, 8, &parsed, NULL, keep, scratch));
    nmo_chunk_t *object_chunk = parsed.objects[0].chunk;
    ASSERT_NOT_NULL(object_chunk);
    nmo_arena_destroy(scratch);

    ASSERT_EQ(0x12345678u, parsed.managers[0].guid.d1);
    ASSERT_NOT_NULL(parsed.managers[0].chunk);
    ASSERT_EQ((size_t)8, nmo_chunk_get_data_size(parsed.managers[0].chunk));
    ASSERT_EQ((size_t)8, nmo_chunk_get_data_size(object_chunk));
    const uint32_t *words = (const uint32_t *)nmo_chunk_get_data(object_chunk, NULL);
    ASSERT_NOT_NULL(words);
    ASSERT_EQ(0xDEADBEEFu, words[0]);
    ASSERT_EQ(0xCAFEBABEu, words[1]);

    nmo_arena_destroy(keep);
    nmo_arena_destroy(arena);
}
