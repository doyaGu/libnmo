/**
 * @file test_chunk_serialization.c
 * @brief Unit tests for CKStateChunk serialization/deserialization
 *
 * This test verifies the fix for the Version Info packing bug described
 * in IMPLEMENTATION_PLAN.md Phase 1.
 */

#include "../test_framework.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "core/nmo_arena.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

/**
 * Test that Version Info is packed and unpacked correctly
 *
 * The bug was that ChunkOptions and ChunkClassID were being placed in the wrong bytes.
 * According to VIRTOOLS_FILE_FORMAT_SPEC.md:
 *
 * Bits [0-7]:   DataVersion    (8 bits)
 * Bits [8-15]:  ChunkClassID   (8 bits)
 * Bits [16-23]: ChunkVersion   (8 bits)
 * Bits [24-31]: ChunkOptions   (8 bits)
 */
TEST(chunk_serialization, version_info_packing) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);

    // Create a chunk with specific version values
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);

    chunk->data_version = 0x12;       // Custom data version
    chunk->chunk_class_id = 0x34;     // Class ID
    chunk->chunk_version = 7;         // CHUNK_VERSION4
    chunk->chunk_options = 0x07;      // IDS|CHN|MAN (NOT FILE - IDS aren't serialized in file mode)

    // Add some data
    nmo_status_t resize_result = nmo_chunk_array_resize(&chunk->data, chunk->arena, sizeof(uint32_t), 2);
    ASSERT_EQ(resize_result, NMO_OK);
    uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    ASSERT_NOT_NULL(data);
    data[0] = 0xAABBCCDD;
    data[1] = 0x11223344;

    // Add IDs to trigger CHNK_OPTION_IDS
    resize_result = nmo_chunk_array_resize(&chunk->ids, chunk->arena, sizeof(uint32_t), 1);
    ASSERT_EQ(resize_result, NMO_OK);
    uint32_t *ids = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->ids);
    ASSERT_NOT_NULL(ids);
    ids[0] = 0x99887766;

    // Serialize
    void *buffer = NULL;
    size_t buffer_size = 0;
    nmo_status_t result = nmo_chunk_serialize(chunk, &buffer, &buffer_size, arena);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_NOT_NULL(buffer);
    ASSERT_GT(buffer_size, 0);

    // Deserialize
    nmo_chunk_t *chunk2 = NULL;
    result = nmo_chunk_deserialize(buffer, buffer_size, arena, &chunk2);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_NOT_NULL(chunk2);

    // Verify all fields match
    ASSERT_EQ(chunk2->data_version, 0x12);
    ASSERT_EQ(chunk2->chunk_class_id, 0x34);
    ASSERT_EQ(chunk2->chunk_version, 7);

    // Check that options were set correctly (should include CHNK_OPTION_IDS)
    ASSERT_NE((chunk2->chunk_options & NMO_CHUNK_OPTION_IDS), 0);

    // Verify data
    ASSERT_EQ(chunk2->data.count, 2);
    uint32_t *data2 = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk2->data);
    ASSERT_NOT_NULL(data2);
    ASSERT_EQ(data2[0], 0xAABBCCDD);
    ASSERT_EQ(data2[1], 0x11223344);

    // Verify IDs
    ASSERT_EQ(chunk2->ids.count, 1);
    uint32_t *ids2 = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk2->ids);
    ASSERT_NOT_NULL(ids2);
    ASSERT_EQ(ids2[0], 0x99887766);

    nmo_arena_destroy(arena);
}

/**
 * Test serialization with all optional lists
 */
TEST(chunk_serialization, full_serialization) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);

    chunk->data_version = 5;
    chunk->chunk_class_id = 0x42;
    chunk->chunk_version = 7;

    // Add data
    nmo_status_t resize_result = nmo_chunk_array_resize(&chunk->data, chunk->arena, sizeof(uint32_t), 3);
    ASSERT_EQ(resize_result, NMO_OK);
    uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    ASSERT_NOT_NULL(data);
    data[0] = 100;
    data[1] = 200;
    data[2] = 300;

    // Add IDs
    resize_result = nmo_chunk_array_resize(&chunk->ids, chunk->arena, sizeof(uint32_t), 2);
    ASSERT_EQ(resize_result, NMO_OK);
    uint32_t *ids = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->ids);
    ASSERT_NOT_NULL(ids);
    ids[0] = 1001;
    ids[1] = 1002;

    // Add managers
    resize_result = nmo_chunk_array_resize(&chunk->managers, chunk->arena, sizeof(uint32_t), 1);
    ASSERT_EQ(resize_result, NMO_OK);
    uint32_t *managers = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->managers);
    ASSERT_NOT_NULL(managers);
    managers[0] = 999;

    // Set chunk options to indicate presence of IDs and managers
    chunk->chunk_options = NMO_CHUNK_OPTION_IDS | NMO_CHUNK_OPTION_MAN;

    // Serialize and deserialize
    void *buffer = NULL;
    size_t buffer_size = 0;
    nmo_status_t result = nmo_chunk_serialize(chunk, &buffer, &buffer_size, arena);
    ASSERT_EQ(result, NMO_OK);

    nmo_chunk_t *chunk2 = NULL;
    result = nmo_chunk_deserialize(buffer, buffer_size, arena, &chunk2);
    ASSERT_EQ(result, NMO_OK);

    // Verify all data
    ASSERT_EQ(chunk2->data_version, 5);
    ASSERT_EQ(chunk2->chunk_class_id, 0x42);
    ASSERT_EQ(chunk2->chunk_version, 7);

    ASSERT_EQ(chunk2->data.count, 3);
    uint32_t *data2 = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk2->data);
    ASSERT_NOT_NULL(data2);
    ASSERT_EQ(data2[0], 100);
    ASSERT_EQ(data2[1], 200);
    ASSERT_EQ(data2[2], 300);

    ASSERT_EQ(chunk2->ids.count, 2);
    uint32_t *ids2 = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk2->ids);
    ASSERT_NOT_NULL(ids2);
    ASSERT_EQ(ids2[0], 1001);
    ASSERT_EQ(ids2[1], 1002);

    ASSERT_EQ(chunk2->managers.count, 1);
    uint32_t *managers2 = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk2->managers);
    ASSERT_NOT_NULL(managers2);
    ASSERT_EQ(managers2[0], 999);

    // Check options flags
    ASSERT_NE((chunk2->chunk_options & NMO_CHUNK_OPTION_IDS), 0);
    ASSERT_NE((chunk2->chunk_options & NMO_CHUNK_OPTION_MAN), 0);

    nmo_arena_destroy(arena);
}

/**
 * Test empty chunk serialization
 */
TEST(chunk_serialization, empty_chunk) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);

    chunk->data_version = 1;
    chunk->chunk_class_id = 0xFF;
    chunk->chunk_version = 7;

    // No data, no lists

    // Serialize and deserialize
    void *buffer = NULL;
    size_t buffer_size = 0;
    nmo_status_t result = nmo_chunk_serialize(chunk, &buffer, &buffer_size, arena);
    ASSERT_EQ(result, NMO_OK);

    nmo_chunk_t *chunk2 = NULL;
    result = nmo_chunk_deserialize(buffer, buffer_size, arena, &chunk2);
    ASSERT_EQ(result, NMO_OK);

    // Verify
    ASSERT_EQ(chunk2->data_version, 1);
    ASSERT_EQ(chunk2->chunk_class_id, 0xFF);
    ASSERT_EQ(chunk2->chunk_version, 7);
    ASSERT_EQ(chunk2->data.count, 0);
    ASSERT_EQ(chunk2->ids.count, 0);
    ASSERT_EQ(chunk2->managers.count, 0);

    nmo_arena_destroy(arena);
}

/**
 * Test round-trip with specific bit patterns to catch endianness issues
 */
TEST(chunk_serialization, bit_pattern_integrity) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);

    // Test with all possible byte values
    for (uint8_t dv = 0; dv < 16; dv++) {
        for (uint8_t cid = 0; cid < 16; cid++) {
            nmo_chunk_t *chunk = nmo_chunk_create(arena);

            chunk->data_version = dv;
            chunk->chunk_class_id = cid;
            chunk->chunk_version = 7;

            void *buffer = NULL;
            size_t buffer_size = 0;
            nmo_status_t result = nmo_chunk_serialize(chunk, &buffer, &buffer_size, arena);
            ASSERT_EQ(result, NMO_OK);

            nmo_chunk_t *chunk2 = NULL;
            result = nmo_chunk_deserialize(buffer, buffer_size, arena, &chunk2);
            ASSERT_EQ(result, NMO_OK);

            ASSERT_EQ(chunk2->data_version, dv);
            ASSERT_EQ(chunk2->chunk_class_id, cid);
        }
    }

    nmo_arena_destroy(arena);
}

TEST(chunk_serialization, rejects_invalid_public_array_state) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);

#if SIZE_MAX > UINT32_MAX
    nmo_chunk_array_t *arrays[] = {
        &chunk->data,
        &chunk->ids,
        &chunk->chunk_refs,
        &chunk->managers,
    };
    for (size_t i = 0; i < sizeof(arrays) / sizeof(arrays[0]); ++i) {
        arrays[i]->count = (size_t)UINT32_MAX + 1u;
        arrays[i]->data = (void *)(uintptr_t)1;

        void *output = (void *)(uintptr_t)1;
        size_t output_size = 123;
        ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
            nmo_chunk_serialize(chunk, &output, &output_size, arena));
        ASSERT_NULL(output);
        ASSERT_EQ(0u, output_size);

        output = (void *)(uintptr_t)1;
        output_size = 123;
        ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
            nmo_chunk_serialize_version1(
                chunk, &output, &output_size, arena));
        ASSERT_NULL(output);
        ASSERT_EQ(0u, output_size);

        arrays[i]->count = 0;
        arrays[i]->data = NULL;
    }
#endif

    nmo_chunk_array_t *invalid_arrays[] = {
        &chunk->data,
        &chunk->ids,
        &chunk->chunk_refs,
        &chunk->managers,
    };
    for (size_t i = 0;
         i < sizeof(invalid_arrays) / sizeof(invalid_arrays[0]); ++i) {
        invalid_arrays[i]->count = 1;
        invalid_arrays[i]->data = (void *)(uintptr_t)1;

        void *invalid_output = (void *)(uintptr_t)1;
        size_t invalid_size = 123;
        ASSERT_EQ(NMO_ERR_INVALID_STATE,
            nmo_chunk_serialize(chunk, &invalid_output, &invalid_size, arena));
        ASSERT_NULL(invalid_output);
        ASSERT_EQ(0u, invalid_size);

        invalid_output = (void *)(uintptr_t)1;
        invalid_size = 123;
        ASSERT_EQ(NMO_ERR_INVALID_STATE,
            nmo_chunk_serialize_version1(
                chunk, &invalid_output, &invalid_size, arena));
        ASSERT_NULL(invalid_output);
        ASSERT_EQ(0u, invalid_size);

        invalid_arrays[i]->count = 0;
        invalid_arrays[i]->capacity = 0;
        invalid_arrays[i]->data = NULL;
    }

    chunk->data.count = 1;
    void *output = (void *)(uintptr_t)1;
    size_t output_size = 123;
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
        nmo_chunk_serialize(chunk, &output, &output_size, arena));
    ASSERT_NULL(output);
    ASSERT_EQ(0u, output_size);

    output = (void *)(uintptr_t)1;
    output_size = 123;
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
        nmo_chunk_serialize_version1(chunk, &output, &output_size, arena));
    ASSERT_NULL(output);
    ASSERT_EQ(0u, output_size);

    nmo_arena_destroy(arena);
}

TEST(chunk_serialization, invalid_arguments_clear_outputs) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);

    void *output = (void *)(uintptr_t)1;
    size_t output_size = 123;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
        nmo_chunk_serialize(NULL, &output, &output_size, arena));
    ASSERT_NULL(output);
    ASSERT_EQ(0u, output_size);

    output = (void *)(uintptr_t)1;
    output_size = 123;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
        nmo_chunk_serialize(chunk, &output, &output_size, NULL));
    ASSERT_NULL(output);
    ASSERT_EQ(0u, output_size);

    output = (void *)(uintptr_t)1;
    output_size = 123;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
        nmo_chunk_serialize_version1(NULL, &output, &output_size, arena));
    ASSERT_NULL(output);
    ASSERT_EQ(0u, output_size);

    output = (void *)(uintptr_t)1;
    output_size = 123;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
        nmo_chunk_serialize_version1(chunk, &output, &output_size, NULL));
    ASSERT_NULL(output);
    ASSERT_EQ(0u, output_size);

    const uint32_t payload[] = {0, 0};
    nmo_chunk_t *deserialized = (nmo_chunk_t *)(uintptr_t)1;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
        nmo_chunk_deserialize(NULL, sizeof(payload), arena, &deserialized));
    ASSERT_NULL(deserialized);

    deserialized = (nmo_chunk_t *)(uintptr_t)1;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
        nmo_chunk_deserialize(
            payload, sizeof(payload), NULL, &deserialized));
    ASSERT_NULL(deserialized);

    nmo_arena_destroy(arena);
}

TEST(chunk_serialization, rejects_truncated_counts_before_allocation) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);

    const uint32_t data_payload[] = {
        (uint32_t)NMO_CHUNK_VERSION4 << 16,
        UINT32_MAX,
    };
    nmo_chunk_t *chunk = (nmo_chunk_t *)(uintptr_t)1;
    ASSERT_EQ(NMO_ERR_BUFFER_OVERRUN,
        nmo_chunk_deserialize(
            data_payload, sizeof(data_payload), arena, &chunk));
    ASSERT_NULL(chunk);

    const uint32_t option_flags[] = {
        NMO_CHUNK_OPTION_IDS,
        NMO_CHUNK_OPTION_CHN,
        NMO_CHUNK_OPTION_MAN,
    };
    for (size_t i = 0;
         i < sizeof(option_flags) / sizeof(option_flags[0]); ++i) {
        const uint32_t optional_payload[] = {
            ((uint32_t)NMO_CHUNK_VERSION4 << 16) |
                (option_flags[i] << 24),
            0,
            UINT32_MAX,
        };
        chunk = (nmo_chunk_t *)(uintptr_t)1;
        ASSERT_EQ(NMO_ERR_BUFFER_OVERRUN,
            nmo_chunk_deserialize(
                optional_payload, sizeof(optional_payload), arena, &chunk));
        ASSERT_NULL(chunk);
    }

    nmo_arena_destroy(arena);
}

TEST(chunk_serialization, legacy_headers_preserve_16_bit_versions) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);

    const uint32_t legacy_versions[] = {
        NMO_CHUNK_VERSION1,
        NMO_CHUNK_VERSION2,
    };
    for (size_t i = 0;
         i < sizeof(legacy_versions) / sizeof(legacy_versions[0]); ++i) {
        nmo_chunk_t *source = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(source);
        source->class_id = 0x12345678u;
        source->data_version = 0xABCDu;
        source->chunk_version = legacy_versions[i];

        void *buffer = NULL;
        size_t buffer_size = 0;
        ASSERT_EQ(NMO_OK, nmo_chunk_serialize_version1(
            source, &buffer, &buffer_size, arena));
        ASSERT_EQ(0xABCDu, ((const uint32_t *)buffer)[0] & 0xFFFFu);

        nmo_chunk_t *loaded = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(loaded);
        ASSERT_EQ(NMO_OK, nmo_chunk_parse(loaded, buffer, buffer_size));
        ASSERT_EQ(0xABCDu, loaded->data_version);
        ASSERT_EQ(legacy_versions[i], loaded->chunk_version);

        nmo_chunk_t *deserialized = NULL;
        ASSERT_EQ(NMO_OK, nmo_chunk_deserialize(buffer, buffer_size, arena, &deserialized));
        ASSERT_NOT_NULL(deserialized);
        ASSERT_EQ(0x12345678u, deserialized->class_id);
        ASSERT_EQ(0xABCDu, deserialized->data_version);
        ASSERT_EQ(legacy_versions[i], deserialized->chunk_version);
    }

    nmo_arena_destroy(arena);
}

TEST(chunk_serialization, deserialize_legacy_versions_with_lists_and_subchunks) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);

    nmo_chunk_t *child = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(child);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(child));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(child, 0x0BADF00Du));
    nmo_chunk_close(child);

    const uint32_t legacy_versions[] = {
        NMO_CHUNK_VERSION1,
        NMO_CHUNK_VERSION2,
    };
    for (size_t i = 0; i < sizeof(legacy_versions) / sizeof(legacy_versions[0]); ++i) {
        nmo_chunk_t *source = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(source);
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(source));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk(source, child));
        nmo_chunk_close(source);

        source->class_id = 0x10203040u;
        source->data_version = 0x1357u;
        source->chunk_version = legacy_versions[i];

        ASSERT_EQ(NMO_OK, nmo_chunk_array_resize(&source->ids, arena, sizeof(uint32_t), 1u));
        NMO_ARENA_ARRAY_DATA(uint32_t, &source->ids)[0] = 777u;

        if (legacy_versions[i] == NMO_CHUNK_VERSION2) {
            ASSERT_EQ(NMO_OK, nmo_chunk_array_resize(&source->managers, arena, sizeof(uint32_t), 2u));
            NMO_ARENA_ARRAY_DATA(uint32_t, &source->managers)[0] = 11u;
            NMO_ARENA_ARRAY_DATA(uint32_t, &source->managers)[1] = 22u;
        }

        void *buffer = NULL;
        size_t buffer_size = 0;
        ASSERT_EQ(NMO_OK, nmo_chunk_serialize_version1(source, &buffer, &buffer_size, arena));

        nmo_chunk_t *loaded = NULL;
        ASSERT_EQ(NMO_OK, nmo_chunk_deserialize(buffer, buffer_size, arena, &loaded));
        ASSERT_NOT_NULL(loaded);
        ASSERT_EQ(0x10203040u, loaded->class_id);
        ASSERT_EQ(0x1357u, loaded->data_version);
        ASSERT_EQ(legacy_versions[i], loaded->chunk_version);
        ASSERT_EQ(1u, loaded->ids.count);
        ASSERT_EQ(777u, NMO_ARENA_ARRAY_DATA(uint32_t, &loaded->ids)[0]);
        ASSERT_EQ(1u, nmo_chunk_get_sub_chunk_count(loaded));

        nmo_chunk_t *loaded_child = nmo_chunk_get_sub_chunk(loaded, 0u);
        ASSERT_NOT_NULL(loaded_child);
        ASSERT_EQ(NMO_OK, nmo_chunk_start_read(loaded_child));
        uint32_t val = 0u;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(loaded_child, &val));
        ASSERT_EQ(0x0BADF00Du, val);

        if (legacy_versions[i] == NMO_CHUNK_VERSION2) {
            ASSERT_EQ(2u, loaded->managers.count);
            ASSERT_EQ(11u, NMO_ARENA_ARRAY_DATA(uint32_t, &loaded->managers)[0]);
            ASSERT_EQ(22u, NMO_ARENA_ARRAY_DATA(uint32_t, &loaded->managers)[1]);
        }

        /* Truncated header before all header fields are present must fail cleanly. */
        nmo_chunk_t *truncated = (nmo_chunk_t *)(uintptr_t)1;
        ASSERT_EQ(NMO_ERR_BUFFER_OVERRUN,
                  nmo_chunk_deserialize(buffer, 16u, arena, &truncated));
        ASSERT_NULL(truncated);
    }

    const uint32_t unsupported[] = {
        ((uint32_t)99u << 16),
        0u,
    };
    nmo_chunk_t *bad_chunk = (nmo_chunk_t *)(uintptr_t)1;
    ASSERT_EQ(NMO_ERR_UNSUPPORTED_VERSION,
              nmo_chunk_deserialize(unsupported, sizeof(unsupported), arena, &bad_chunk));
    ASSERT_NULL(bad_chunk);

    nmo_arena_destroy(arena);
}

TEST(chunk_serialization, deserialize_materializes_subchunks_and_rejects_duplicates) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);

    nmo_chunk_t *child = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(child);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(child));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(child, 0xCAFEBABEu));
    nmo_chunk_close(child);

    nmo_chunk_t *parent = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(parent);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(parent));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk(parent, child));
    nmo_chunk_close(parent);

    void *buffer = NULL;
    size_t buffer_size = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_serialize(parent, &buffer, &buffer_size, arena));

    nmo_chunk_t *loaded = NULL;
    ASSERT_EQ(NMO_OK, nmo_chunk_deserialize(buffer, buffer_size, arena, &loaded));
    ASSERT_NOT_NULL(loaded);
    ASSERT_EQ(1u, nmo_chunk_get_sub_chunk_count(loaded));
    nmo_chunk_t *loaded_child = nmo_chunk_get_sub_chunk(loaded, 0u);
    ASSERT_NOT_NULL(loaded_child);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(loaded_child));
    uint32_t value = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(loaded_child, &value));
    ASSERT_EQ(0xCAFEBABEu, value);

    /* Duplicate sub-chunk offset in chunk_refs must be rejected. */
    ASSERT_EQ(NMO_OK, nmo_chunk_array_append(&parent->chunk_refs, arena, sizeof(uint32_t),
                                             NMO_ARENA_ARRAY_DATA(uint32_t, &parent->chunk_refs)));
    void *dup_buf = NULL;
    size_t dup_size = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_serialize(parent, &dup_buf, &dup_size, arena));
    nmo_chunk_t *dup_loaded = NULL;
    ASSERT_EQ(NMO_ERR_CORRUPT, nmo_chunk_deserialize(dup_buf, dup_size, arena, &dup_loaded));

    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_serialization, version_info_packing);
    REGISTER_TEST(chunk_serialization, full_serialization);
    REGISTER_TEST(chunk_serialization, empty_chunk);
    REGISTER_TEST(chunk_serialization, bit_pattern_integrity);
    REGISTER_TEST(chunk_serialization, rejects_invalid_public_array_state);
    REGISTER_TEST(chunk_serialization, invalid_arguments_clear_outputs);
    REGISTER_TEST(chunk_serialization, rejects_truncated_counts_before_allocation);
    REGISTER_TEST(chunk_serialization, legacy_headers_preserve_16_bit_versions);
    REGISTER_TEST(chunk_serialization, deserialize_legacy_versions_with_lists_and_subchunks);
    REGISTER_TEST(chunk_serialization, deserialize_materializes_subchunks_and_rejects_duplicates);
TEST_MAIN_END()
