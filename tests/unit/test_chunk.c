/**
 * @file test_chunk.c
 * @brief Unit tests for chunk handling
 */

#include "../test_framework.h"
#include "nmo.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/**
 * Test 1: Create chunk
 */
TEST(chunk, create) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    
    nmo_chunk_t* chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    
    nmo_chunk_destroy(chunk);
    nmo_arena_destroy(arena);
}

/**
 * Test 2: Get chunk id
 */
TEST(chunk, get_id) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    
    nmo_chunk_t* chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    
    // Default chunk ID should be 0
    uint32_t id = nmo_chunk_get_class_id(chunk);
    ASSERT_EQ(id, 0);
    
    nmo_chunk_destroy(chunk);
    nmo_arena_destroy(arena);
}

/**
 * Test 3: Chunk serialization
 */
TEST(chunk, serialization) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    
    nmo_chunk_t* chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    
    // Serialize
    void* out_data = NULL;
    size_t out_size = 0;
    nmo_status_t result = nmo_chunk_serialize(chunk, &out_data, &out_size, arena);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_NOT_NULL(out_data);
    ASSERT_GT(out_size, 0);
    
    nmo_chunk_destroy(chunk);
    nmo_arena_destroy(arena);
}

/**
 * Test 4: Create chunk with NULL arena
 */
TEST(chunk, create_null_arena) {
    nmo_chunk_t* chunk = nmo_chunk_create(NULL);
    ASSERT_NULL(chunk);
}

/**
 * Test 5: Serialize with NULL parameters
 */
TEST(chunk, serialize_null_params) {
    nmo_status_t result = nmo_chunk_serialize(NULL, NULL, NULL, NULL);
    ASSERT_NE(result, NMO_OK);
}

/**
 * Test 6: Get operations with NULL chunk
 */
TEST(chunk, get_operations_null) {
    uint32_t id = nmo_chunk_get_class_id(NULL);
    ASSERT_EQ(id, 0);
    
    size_t size = nmo_chunk_get_data_size(NULL);
    ASSERT_EQ(size, 0);
    
    size_t data_size = 0;
    const void* data = nmo_chunk_get_data(NULL, &data_size);
    ASSERT_NULL(data);
    ASSERT_EQ(data_size, 0);
}

/**
 * Test 7: Add sub-chunk with NULL parameters
 */
TEST(chunk, add_subchunk_null) {
    nmo_status_t result = nmo_chunk_add_sub_chunk(NULL, NULL);
    ASSERT_NE(result, NMO_OK);
    
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    
    nmo_chunk_t* chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    
    result = nmo_chunk_add_sub_chunk(chunk, NULL);
    ASSERT_NE(result, NMO_OK);
    
    nmo_chunk_destroy(chunk);
    nmo_arena_destroy(arena);
}

/**
 * Test 8: Clone with NULL parameters
 */
TEST(chunk, clone_null_params) {
    nmo_chunk_t* cloned = nmo_chunk_clone(NULL, NULL);
    ASSERT_NULL(cloned);
    
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    
    nmo_chunk_t* chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    
    // Test with NULL arena
    cloned = nmo_chunk_clone(chunk, NULL);
    ASSERT_NULL(cloned);
    
    nmo_chunk_destroy(chunk);
    nmo_arena_destroy(arena);
}

TEST(chunk, clone_rejects_malformed_public_state) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t* chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);

    nmo_chunk_array_t* arrays[] = {
        &chunk->data,
        &chunk->ids,
        &chunk->chunk_refs,
        &chunk->managers,
        &chunk->chunks,
    };
    for (size_t i = 0; i < sizeof(arrays) / sizeof(arrays[0]); ++i) {
        arrays[i]->count = 1;
        arrays[i]->capacity = 1;
        ASSERT_NULL(nmo_chunk_clone(chunk, arena));
        ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_last_error_code());

        arrays[i]->data = (void*)(uintptr_t)1;
        arrays[i]->count = 2;
        ASSERT_NULL(nmo_chunk_clone(chunk, arena));

        arrays[i]->data = NULL;
        arrays[i]->count = 0;
        arrays[i]->capacity = 0;
    }

    nmo_arena_destroy(arena);
}

TEST(chunk, header_rejects_unencodable_public_state) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t* chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);

    nmo_chunk_header_t header;
    memset(&header, 0xFF, sizeof(header));
    chunk->data.count = (size_t)(UINT32_MAX / sizeof(uint32_t)) + 1u;
    chunk->data.data = (void *)(uintptr_t)1;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
        nmo_chunk_get_header(chunk, &header));
    nmo_chunk_header_t empty_header = {0};
    ASSERT_EQ(0, memcmp(&header, &empty_header, sizeof(header)));

    chunk->data.count = 1;
    chunk->data.data = NULL;
    memset(&header, 0xFF, sizeof(header));
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
        nmo_chunk_get_header(chunk, &header));
    ASSERT_EQ(0, memcmp(&header, &empty_header, sizeof(header)));

    size_t data_size = 123;
    ASSERT_NULL(nmo_chunk_get_data(chunk, &data_size));
    ASSERT_EQ(0u, data_size);

    nmo_arena_destroy(arena);
}

TEST(chunk, start_write_discards_previous_tracking_state) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t* chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    nmo_chunk_t* sub = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(sub);

    ASSERT_EQ(NMO_OK, nmo_chunk_array_resize(&chunk->data, chunk->arena, sizeof(uint32_t), 1u));
    ASSERT_EQ(NMO_OK, nmo_chunk_array_resize(&chunk->ids, chunk->arena, sizeof(uint32_t), 1u));
    ASSERT_EQ(NMO_OK, nmo_chunk_array_resize(&chunk->chunks, chunk->arena, sizeof(nmo_chunk_t *), 1u));
    ASSERT_EQ(NMO_OK, nmo_chunk_array_resize(&chunk->chunk_refs, chunk->arena, sizeof(uint32_t), 1u));
    ASSERT_EQ(NMO_OK, nmo_chunk_array_resize(&chunk->managers, chunk->arena, sizeof(uint32_t), 1u));
    NMO_ARENA_ARRAY_DATA(nmo_chunk_t*, &chunk->chunks)[0] = sub;
    chunk->chunk_options |= NMO_CHUNK_OPTION_IDS |
                            NMO_CHUNK_OPTION_CHN |
                            NMO_CHUNK_OPTION_MAN;

    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(0u, chunk->data.count);
    ASSERT_EQ(0u, chunk->ids.count);
    ASSERT_EQ(0u, chunk->chunks.count);
    ASSERT_EQ(0u, chunk->chunk_refs.count);
    ASSERT_EQ(0u, chunk->managers.count);
    ASSERT_EQ(0u, chunk->chunk_options &
                  (NMO_CHUNK_OPTION_IDS |
                   NMO_CHUNK_OPTION_CHN |
                   NMO_CHUNK_OPTION_MAN));

    nmo_arena_destroy(arena);
}

TEST(chunk, clone_preserves_compression_state) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t* chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    for (uint32_t i = 0; i < 128u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0x12345678u));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_compress(chunk, 6));
    ASSERT_TRUE(nmo_chunk_is_compressed(chunk));

    nmo_chunk_t* clone = nmo_chunk_clone(chunk, arena);
    ASSERT_NOT_NULL(clone);
    ASSERT_TRUE(nmo_chunk_is_compressed(clone));
    ASSERT_EQ(NMO_OK, nmo_chunk_decompress(clone));
    ASSERT_FALSE(nmo_chunk_is_compressed(clone));
    ASSERT_EQ(128u * sizeof(uint32_t), nmo_chunk_get_data_size(clone));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(clone));
    for (uint32_t i = 0; i < 128u; ++i) {
        uint32_t value = 0u;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(clone, &value));
        ASSERT_EQ(0x12345678u, value);
    }

    nmo_arena_destroy(arena);
}

TEST(chunk, clone_rejects_excessive_subchunk_depth) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 65536);
    ASSERT_NOT_NULL(arena);

    nmo_chunk_t* root = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(root);
    nmo_chunk_t* cur = root;
    for (uint32_t i = 0; i <= NMO_CHUNK_MAX_SUBCHUNK_DEPTH; ++i) {
        nmo_chunk_t* child = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(child);
        ASSERT_EQ(NMO_OK, nmo_chunk_array_append(&cur->chunks, arena, sizeof(nmo_chunk_t *), &child));
        cur = child;
    }

    ASSERT_NULL(nmo_chunk_clone(root, arena));
    ASSERT_EQ(NMO_ERR_CORRUPT, nmo_last_error_code());
    nmo_last_error_clear();

    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk, create);
    REGISTER_TEST(chunk, get_id);
    REGISTER_TEST(chunk, serialization);
    REGISTER_TEST(chunk, create_null_arena);
    REGISTER_TEST(chunk, serialize_null_params);
    REGISTER_TEST(chunk, get_operations_null);
    REGISTER_TEST(chunk, add_subchunk_null);
    REGISTER_TEST(chunk, clone_null_params);
    REGISTER_TEST(chunk, clone_rejects_malformed_public_state);
    REGISTER_TEST(chunk, header_rejects_unencodable_public_state);
    REGISTER_TEST(chunk, start_write_discards_previous_tracking_state);
    REGISTER_TEST(chunk, clone_preserves_compression_state);
    REGISTER_TEST(chunk, clone_rejects_excessive_subchunk_depth);
TEST_MAIN_END()
