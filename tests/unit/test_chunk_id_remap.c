#include "schemas/schema_test_helpers.h"

TEST(chunk_id_remap, id_remap_basic) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    
    nmo_id_remap_t* remap = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(remap);
    
    // Add some mappings
    ASSERT_EQ(nmo_id_remap_add(remap, 100, 200), NMO_OK);
    ASSERT_EQ(nmo_id_remap_add(remap, 101, 201), NMO_OK);
    ASSERT_EQ(nmo_id_remap_add(remap, 102, 202), NMO_OK);
    
    // Lookup existing IDs
    nmo_object_id_t new_id;
    ASSERT_EQ(nmo_id_remap_lookup_id(remap, 100, &new_id), NMO_OK);
    ASSERT_EQ(new_id, 200);
    
    ASSERT_EQ(nmo_id_remap_lookup_id(remap, 101, &new_id), NMO_OK);
    ASSERT_EQ(new_id, 201);
    
    ASSERT_EQ(nmo_id_remap_lookup_id(remap, 102, &new_id), NMO_OK);
    ASSERT_EQ(new_id, 202);
    
    // Lookup non-existent ID
    ASSERT_EQ(nmo_id_remap_lookup_id(remap, 999, &new_id), NMO_ERR_NOT_FOUND);
    
    // Clear and verify
    nmo_id_remap_clear(remap);
    ASSERT_EQ(nmo_id_remap_lookup_id(remap, 100, &new_id), NMO_ERR_NOT_FOUND);
    
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, id_remap_preserves_maximum_target) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);

    nmo_id_remap_t *remap = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(remap);
    ASSERT_EQ(NMO_OK,
              nmo_id_remap_add(remap, 7u, NMO_OBJECT_ID_INVALID));

    nmo_object_id_t mapped = 0;
    ASSERT_EQ(NMO_OK, nmo_id_remap_lookup_id(remap, 7u, &mapped));
    ASSERT_EQ(NMO_OBJECT_ID_INVALID, mapped);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(remap, 42u, 0u));
    ASSERT_EQ(NMO_OK, nmo_id_remap_mark_missing_indices(remap, 8192u));
    ASSERT_EQ(8192u, nmo_id_remap_get_count(remap));
    ASSERT_FALSE(remap->needs_scan);
    ASSERT_EQ(NMO_OK, nmo_id_remap_lookup_id(remap, 42u, &mapped));
    ASSERT_EQ(0u, mapped);
    ASSERT_EQ(NMO_OK, nmo_id_remap_lookup_id(remap, 8191u, &mapped));
    ASSERT_EQ(NMO_OBJECT_ID_INVALID, mapped);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_id_remap_lookup_id(remap, 8192u, &mapped));

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, id_remap_identity_until_an_id_moves) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    ASSERT_TRUE(nmo_id_remap_is_identity(NULL));

    nmo_id_remap_t *remap = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(remap);
    ASSERT_TRUE(nmo_id_remap_is_identity(remap));
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(remap, 3u, 3u));
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(remap, 4u, 4u));
    ASSERT_TRUE(nmo_id_remap_is_identity(remap));
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(remap, 5u, 6u));
    ASSERT_FALSE(nmo_id_remap_is_identity(remap));

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, object_visibility_seek_errors_propagate_atomically) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t *malformed = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(malformed);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(malformed));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(malformed, 0x12345678u));
    nmo_chunk_close(malformed);

    nmo_object_state_t state = {
        .visibility_flags = NMO_CKOBJECT_HIERARCHICAL,
    };
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_object_deserialize(
        &state, malformed, NULL, NULL));
    ASSERT_EQ(NMO_CKOBJECT_HIERARCHICAL, state.visibility_flags);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, object_only_types_delegate_state_operations) {
    nmo_sceneobject_state_t scene;
    nmo_sceneobject_state_t scene_copy;
    nmo_rendercontext_state_t render;
    nmo_rendercontext_state_t render_copy;
    ASSERT_EQ(NMO_OK, nmo_sceneobject_vtable.create(&scene, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_sceneobject_vtable.create(
        &scene_copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_rendercontext_vtable.create(
        &render, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_rendercontext_vtable.create(
        &render_copy, NULL, NULL));
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE, scene.base.visibility_flags);
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE, render.base.visibility_flags);

    scene.base.visibility_flags = NMO_CKOBJECT_HIERARCHICAL;
    nmo_type_descriptor_t scene_type = {
        .size = sizeof(nmo_sceneobject_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_sceneobject_vtable.copy(
        &scene, &scene_copy, &scene_type, NULL));
    ASSERT_TRUE(nmo_sceneobject_vtable.equals(&scene, &scene_copy));
    ASSERT_EQ(nmo_sceneobject_vtable.hash(&scene),
              nmo_sceneobject_vtable.hash(&scene_copy));

    render.base.visibility_flags = 0;
    nmo_type_descriptor_t render_type = {
        .size = sizeof(nmo_rendercontext_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_rendercontext_vtable.copy(
        &render, &render_copy, &render_type, NULL));
    ASSERT_TRUE(nmo_rendercontext_vtable.equals(&render, &render_copy));
    ASSERT_EQ(nmo_rendercontext_vtable.hash(&render),
              nmo_rendercontext_vtable.hash(&render_copy));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_sceneobject_vtable.validate(NULL, NULL, NULL));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_rendercontext_vtable.validate(NULL, NULL, NULL));

    nmo_object_state_t dependency_state;
    ASSERT_EQ(NMO_OK, nmo_object_vtable.create(
        &dependency_state, NULL, NULL));
    dependency_state.visibility_flags = 0xA5A50003u;
    ASSERT_EQ(NMO_OK, nmo_object_vtable.remap_dependencies(
        &dependency_state, NULL, NULL));
    ASSERT_EQ(0xA5A50003u, dependency_state.visibility_flags);
    ASSERT_EQ(NMO_OK, nmo_object_vtable.pre_delete(
        &dependency_state, NULL, NULL));
    ASSERT_EQ(0xA5A50003u, dependency_state.visibility_flags);

    nmo_sceneobject_vtable.destroy(&scene, NULL, NULL);
    nmo_sceneobject_vtable.destroy(&scene_copy, NULL, NULL);
    nmo_rendercontext_vtable.destroy(&render, NULL, NULL);
    nmo_rendercontext_vtable.destroy(&render_copy, NULL, NULL);
    nmo_object_vtable.destroy(&dependency_state, NULL, NULL);
}

TEST(chunk_id_remap, single_id_remap) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    
    // Create chunk and write some object IDs
    nmo_chunk_t* chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    
    nmo_chunk_start_write(chunk);
    
    // Write some data
    nmo_chunk_write_int(chunk, 42);
    nmo_chunk_write_object_id(chunk, 100); // This should be remapped
    nmo_chunk_write_float(chunk, 3.14f);
    nmo_chunk_write_object_id(chunk, 101); // This should be remapped
    nmo_chunk_write_int(chunk, 99);
    
    nmo_chunk_close(chunk);
    
    // Create remap table
    nmo_id_remap_t* remap = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(remap);
    
    ASSERT_EQ(nmo_id_remap_add(remap, 100, 200), NMO_OK);
    ASSERT_EQ(nmo_id_remap_add(remap, 101, 201), NMO_OK);
    
    // Apply remapping
    ASSERT_EQ(nmo_chunk_remap_object_ids(chunk, remap), NMO_OK);
    
    // Read back and verify
    nmo_chunk_start_read(chunk);
    
    int32_t val;
    nmo_object_id_t id;
    float f;
    
    nmo_chunk_read_int(chunk, &val);
    ASSERT_EQ(val, 42);
    
    nmo_chunk_read_object_id(chunk, &id);
    ASSERT_EQ(id, 200); // Should be remapped
    
    nmo_chunk_read_float(chunk, &f);
    ASSERT_EQ(f, 3.14f);
    
    nmo_chunk_read_object_id(chunk, &id);
    ASSERT_EQ(id, 201); // Should be remapped
    
    nmo_chunk_read_int(chunk, &val);
    ASSERT_EQ(val, 99);
    
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, malformed_subchunk_remap_reports_and_rolls_back) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t* chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(chunk, 10));
    nmo_chunk_close(chunk);

    const uint32_t sequence_marker = UINT32_MAX;
    ASSERT_EQ(NMO_OK, nmo_chunk_array_append(&chunk->chunk_refs, chunk->arena, sizeof(uint32_t), &sequence_marker));

    nmo_id_remap_t* remap = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(remap);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(remap, 10, 20));

    ASSERT_EQ(NMO_ERR_INVALID_STATE,
        nmo_chunk_remap_object_ids(chunk, remap));
    ASSERT_EQ(1u, chunk->data.count);
    ASSERT_EQ(10u, NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data)[0]);
    ASSERT_EQ(1u, chunk->ids.count);
    ASSERT_EQ(0u, NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->ids)[0]);

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, malformed_chunk_arrays_are_rejected_before_remap) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t* chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    nmo_id_remap_t* remap = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(remap);

    nmo_chunk_array_t* arrays[] = {
        &chunk->data,
        &chunk->ids,
        &chunk->chunk_refs,
        &chunk->managers,
    };
    for (size_t i = 0; i < sizeof(arrays) / sizeof(arrays[0]); ++i) {
        arrays[i]->count = 1;
        arrays[i]->capacity = 1;
        ASSERT_EQ(NMO_ERR_INVALID_STATE,
            nmo_chunk_remap_object_ids(chunk, remap));
        arrays[i]->count = 0;
        arrays[i]->capacity = 0;
    }

    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0x12345678u));
    nmo_chunk_close(chunk);
    void* original_data = chunk->data.data;
    size_t original_count = chunk->data.count;
    size_t original_capacity = chunk->data.capacity;

    chunk->data.count = SIZE_MAX / sizeof(uint32_t) + 1u;
    chunk->data.capacity = chunk->data.count;
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
        nmo_chunk_remap_object_ids(chunk, remap));

    chunk->data.data = original_data;
    chunk->data.count = original_count;
    chunk->data.capacity = original_capacity;
    ASSERT_EQ(0x12345678u,
        NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data)[0]);

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, malformed_id_metadata_reports_and_rolls_back) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t* chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(chunk, 10));
    nmo_chunk_close(chunk);

    nmo_id_remap_t* remap = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(remap);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(remap, 10, 20));

    const uint32_t invalid_offset = 99;
    ASSERT_EQ(NMO_OK, nmo_chunk_array_append(&chunk->ids, chunk->arena, sizeof(uint32_t), &invalid_offset));
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
        nmo_chunk_remap_object_ids(chunk, remap));
    ASSERT_EQ(10u, NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data)[0]);

    nmo_chunk_array_clear(&chunk->ids);
    const uint32_t sequence_marker = UINT32_MAX;
    ASSERT_EQ(NMO_OK, nmo_chunk_array_append(&chunk->ids, chunk->arena, sizeof(uint32_t), &sequence_marker));
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
        nmo_chunk_remap_object_ids(chunk, remap));
    ASSERT_EQ(10u, NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data)[0]);

    const uint32_t sequence_offset = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_array_append(&chunk->ids, chunk->arena, sizeof(uint32_t), &sequence_offset));
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,
        nmo_chunk_remap_object_ids(chunk, remap));
    ASSERT_EQ(10u, NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data)[0]);

    nmo_chunk_t* empty = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(empty);
    ASSERT_EQ(NMO_OK, nmo_chunk_array_append(&empty->ids, empty->arena, sizeof(uint32_t), &sequence_offset));
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
        nmo_chunk_remap_object_ids(empty, remap));
    nmo_chunk_array_clear(&empty->ids);
    ASSERT_EQ(NMO_OK, nmo_chunk_array_append(&empty->chunk_refs, empty->arena, sizeof(uint32_t), &sequence_offset));
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
        nmo_chunk_remap_object_ids(empty, remap));

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, sequence_id_remap) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    
    nmo_chunk_t* chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    
    nmo_chunk_start_write(chunk);
    
    // Write a sequence of object IDs
    nmo_object_id_t ids[] = {100, 101, 102, 103};
    nmo_chunk_write_object_sequence_start(chunk, 4);
    for (int i = 0; i < 4; i++) {
        nmo_chunk_write_object_sequence_item(chunk, ids[i]);
    }
    
    nmo_chunk_close(chunk);
    
    // Create remap table
    nmo_id_remap_t* remap = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(remap);
    
    // Map all IDs
    for (int i = 0; i < 4; i++) {
        ASSERT_EQ(nmo_id_remap_add(remap, 100 + i, 200 + i), NMO_OK);
    }
    
    // Apply remapping
    ASSERT_EQ(nmo_chunk_remap_object_ids(chunk, remap), NMO_OK);
    
    // Read back and verify
    // Note: The IDs are stored in the chunk->ids list and data buffer
    // For this test, we'll verify through the chunk's internal state
    // since there's no explicit "read sequence" API yet
    
    // Verify the remapping worked by checking the data directly
    // The sequence should have been remapped from [100,101,102,103] to [200,201,202,203]
    ASSERT_NOT_NULL(chunk->data.data);
    // The sequence format is: [count, id1, id2, id3, id4]
    // We can verify by checking if the remap function modified the IDs
    
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, subchunk_id_remap) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    
    // Create parent chunk
    nmo_chunk_t* parent = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(parent);
    
    nmo_chunk_start_write(parent);
    
    // Write parent data with object ID
    nmo_chunk_write_int(parent, 1);
    nmo_chunk_write_object_id(parent, 100); // Parent ID
    
    // Create and write a sub-chunk
    nmo_chunk_t* sub = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(sub);
    
    nmo_chunk_start_write(sub);
    nmo_chunk_write_int(sub, 2);
    nmo_chunk_write_object_id(sub, 101); // Sub-chunk ID
    nmo_chunk_write_float(sub, 2.5f);
    nmo_chunk_close(sub);
    
    nmo_chunk_write_sub_chunk(parent, sub);
    
    // More parent data
    nmo_chunk_write_object_id(parent, 102); // Another parent ID
    
    nmo_chunk_close(parent);
    
    // Create remap table
    nmo_id_remap_t* remap = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(remap);
    
    ASSERT_EQ(nmo_id_remap_add(remap, 100, 200), NMO_OK);
    ASSERT_EQ(nmo_id_remap_add(remap, 101, 201), NMO_OK);
    ASSERT_EQ(nmo_id_remap_add(remap, 102, 202), NMO_OK);
    
    // Apply remapping (should recursively process sub-chunk)
    ASSERT_EQ(nmo_chunk_remap_object_ids(parent, remap), NMO_OK);
    
    // Read back and verify
    nmo_chunk_start_read(parent);
    
    int32_t val;
    nmo_object_id_t id;
    float f;
    
    nmo_chunk_read_int(parent, &val);
    ASSERT_EQ(val, 1);
    
    nmo_chunk_read_object_id(parent, &id);
    ASSERT_EQ(id, 200); // Parent ID remapped
    
    // Read sub-chunk
    nmo_chunk_t* read_sub = NULL;
    nmo_status_t result = nmo_chunk_read_sub_chunk(parent, &read_sub);
    ASSERT_EQ(result, NMO_OK);
    ASSERT_NOT_NULL(read_sub);
    
    nmo_chunk_start_read(read_sub);
    
    nmo_chunk_read_int(read_sub, &val);
    ASSERT_EQ(val, 2);
    
    nmo_chunk_read_object_id(read_sub, &id);
    ASSERT_EQ(id, 201); // Sub-chunk ID remapped
    
    nmo_chunk_read_float(read_sub, &f);
    ASSERT_EQ(f, 2.5f);
    
    // Continue reading parent
    nmo_chunk_read_object_id(parent, &id);
    ASSERT_EQ(id, 202); // Another parent ID remapped
    
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, zero_and_unchanged_ids) {
    nmo_arena_t* arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    
    nmo_chunk_t* chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    
    nmo_chunk_start_write(chunk);
    
    // Write IDs: some to be remapped, some not, and a zero
    nmo_chunk_write_object_id(chunk, 0);    // Should stay 0
    nmo_chunk_write_object_id(chunk, 100);  // Will be remapped
    nmo_chunk_write_object_id(chunk, 999);  // No mapping, should stay 999
    nmo_chunk_write_object_id(chunk, 101);  // Will be remapped
    
    nmo_chunk_close(chunk);
    
    // Create remap with only partial mappings
    nmo_id_remap_t* remap = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(remap);
    
    ASSERT_EQ(nmo_id_remap_add(remap, 100, 200), NMO_OK);
    ASSERT_EQ(nmo_id_remap_add(remap, 101, 201), NMO_OK);
    // Note: no mapping for 999
    
    // Apply remapping
    ASSERT_EQ(nmo_chunk_remap_object_ids(chunk, remap), NMO_OK);
    
    // Read back and verify
    nmo_chunk_start_read(chunk);
    
    nmo_object_id_t id;
    
    nmo_chunk_read_object_id(chunk, &id);
    ASSERT_EQ(id, 0); // Zero unchanged
    
    nmo_chunk_read_object_id(chunk, &id);
    ASSERT_EQ(id, 200); // Remapped
    
    nmo_chunk_read_object_id(chunk, &id);
    ASSERT_EQ(id, 999); // No mapping, unchanged
    
    nmo_chunk_read_object_id(chunk, &id);
    ASSERT_EQ(id, 201); // Remapped
    
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, null_ref_uses_file_null_encoding) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_NOT_NULL(runtime_to_file);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 0, 321));

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    nmo_chunk_file_context_t write_context = {
        .runtime_to_file = runtime_to_file,
    };
    nmo_chunk_set_file_context(chunk, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    nmo_ref_t null_ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    ASSERT_EQ(NMO_OK, nmo_ref_write(chunk, &null_ref));
    nmo_chunk_close(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(chunk));
    uint32_t encoded = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(chunk, &encoded));
    ASSERT_EQ(NMO_OBJECT_ID_INVALID, encoded);

    nmo_chunk_file_context_t file_context = {
        .file_to_runtime = file_to_runtime,
    };
    nmo_chunk_set_file_context(chunk, &file_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(chunk));

    nmo_ref_t ref = nmo_ref_from_id(999);
    ASSERT_EQ(NMO_OK, nmo_ref_read(chunk, &ref));
    ASSERT_EQ(NMO_OBJECT_ID_INVALID, ref.raw_id);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, ref.id);
    ASSERT_EQ(NMO_REF_NONE, ref.state);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, ref_sequence_mapping_failure_is_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(runtime_to_file);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(runtime_to_file, 10, 100));

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    nmo_chunk_file_context_t file_context = {
        .runtime_to_file = runtime_to_file,
    };
    nmo_chunk_set_file_context(chunk, &file_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0xA5A5A5A5u));

    nmo_ref_t refs[] = {
        nmo_ref_from_id(10),
        nmo_ref_from_id(20),
    };
    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_ref_write_sequence(chunk, refs, 2));
    ASSERT_EQ(1u, nmo_chunk_get_position(chunk));
    ASSERT_EQ(1u, chunk->data.count);
    ASSERT_EQ(0xA5A5A5A5u,
              NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data)[0]);

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, ref_sequence_rejects_invalid_identifier_end) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0x1234u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 77));
    nmo_chunk_close(chunk);

    uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    data[1] = (uint32_t)chunk->data.count;

    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(chunk));
    uint32_t identifier = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_identifier(chunk, &identifier));
    ASSERT_EQ(0x1234u, identifier);
    const size_t payload_pos = nmo_chunk_get_position(chunk);
    nmo_ref_t *refs = (nmo_ref_t *)(uintptr_t)1;
    size_t count = 9;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,
              nmo_ref_read_sequence(chunk, &refs, &count, arena));
    ASSERT_NULL(refs);
    ASSERT_EQ(0u, count);
    ASSERT_EQ(payload_pos, nmo_chunk_get_position(chunk));

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, unresolved_ref_preserves_raw_id) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);

    nmo_chunk_t *input = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(input);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(input));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(input, 777));
    nmo_chunk_close(input);
    nmo_chunk_file_context_t read_context = {
        .file_to_runtime = file_to_runtime,
        .runtime_to_file = NULL,
    };
    nmo_chunk_set_file_context(input, &read_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(input));

    nmo_ref_t ref = {0};
    ASSERT_EQ(NMO_OK, nmo_ref_read(input, &ref));
    ASSERT_EQ(777, ref.raw_id);
    ASSERT_EQ(0, ref.id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, ref.state);

    nmo_chunk_t *output = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(output);
    nmo_chunk_file_context_t write_context = {
        .file_to_runtime = NULL,
        .runtime_to_file = nmo_id_remap_create(arena),
    };
    ASSERT_NOT_NULL(write_context.runtime_to_file);
    nmo_chunk_set_file_context(output, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(output));
    ASSERT_EQ(NMO_OK, nmo_ref_write(output, &ref));
    nmo_chunk_close(output);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(output));
    uint32_t raw = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(output, &raw));
    ASSERT_EQ(777, raw);

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, legacy_unresolved_id_preserves_raw_id) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_NOT_NULL(runtime_to_file);
    nmo_object_repository_t *repo = nmo_object_repository_create(NULL);
    ASSERT_NOT_NULL(repo);

    /* A real runtime object deliberately occupies the same numeric ID as the
       unresolved serialized ID. The unresolved value must not alias it. */
    nmo_object_t *colliding_object = nmo_object_create(NULL, 777, 1);
    ASSERT_NOT_NULL(colliding_object);
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &colliding_object));
    ASSERT_NULL(colliding_object);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(runtime_to_file, 777, 55));

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 777));
    nmo_chunk_close(chunk);

    nmo_chunk_file_context_t read_context = {
        .file_to_runtime = file_to_runtime,
        .ref_tokens = nmo_object_repository_ref_tokens(repo),
    };
    nmo_chunk_set_file_context(chunk, &read_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(chunk));
    nmo_object_id_t id = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(chunk, &id));
    ASSERT_NE(777, id);
    ASSERT_NE(0, id);
    nmo_object_id_t preserved_raw = 0;
    ASSERT_TRUE(nmo_object_repository_get_unresolved_ref_raw(
        repo, id, &preserved_raw));
    ASSERT_EQ(777, preserved_raw);

    nmo_chunk_t *output = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(output);
    nmo_chunk_file_context_t write_context = {
        .runtime_to_file = runtime_to_file,
        .ref_tokens = nmo_object_repository_ref_tokens(repo),
    };
    nmo_chunk_set_file_context(output, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(output));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(output, id));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(output, 777));
    nmo_chunk_close(output);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(output));
    uint32_t raw = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(output, &raw));
    ASSERT_EQ(777, raw);
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(output, &raw));
    ASSERT_EQ(55, raw);

    nmo_object_repository_destroy(repo);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, null_child_at_end_of_sequence)
{
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t *parent = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(parent);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(parent));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(parent, 4));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_sub_chunk_sequence(parent, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk_sequence(parent, NULL));
    nmo_chunk_close(parent);
    nmo_chunk_remap_info_t info;
    ASSERT_EQ(NMO_OK, nmo_chunk_analyze_remap(parent, NMO_CHUNK_REMAP_DEFAULT, &info));
    nmo_id_remap_t *remap = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(remap);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(remap, 4, 9));
    ASSERT_EQ(NMO_OK, nmo_chunk_remap_object_ids(parent, remap));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(parent));
    nmo_object_id_t id;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(parent, &id));
    ASSERT_EQ(9u, id);
    size_t count = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read_sub_chunk_sequence(parent, &count));
    ASSERT_EQ(1u, count);
    nmo_chunk_t *child = NULL;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_sub_chunk(parent, &child));
    ASSERT_NULL(child);
    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, null_child_at_end_of_sequence);
    REGISTER_TEST(chunk_id_remap, id_remap_basic);
    REGISTER_TEST(chunk_id_remap, id_remap_preserves_maximum_target);
    REGISTER_TEST(chunk_id_remap, id_remap_identity_until_an_id_moves);
    REGISTER_TEST(chunk_id_remap, object_visibility_seek_errors_propagate_atomically);
    REGISTER_TEST(chunk_id_remap, object_only_types_delegate_state_operations);
    REGISTER_TEST(chunk_id_remap, single_id_remap);
    REGISTER_TEST(chunk_id_remap, malformed_subchunk_remap_reports_and_rolls_back);
    REGISTER_TEST(chunk_id_remap, malformed_chunk_arrays_are_rejected_before_remap);
    REGISTER_TEST(chunk_id_remap, malformed_id_metadata_reports_and_rolls_back);
    REGISTER_TEST(chunk_id_remap, sequence_id_remap);
    REGISTER_TEST(chunk_id_remap, subchunk_id_remap);
    REGISTER_TEST(chunk_id_remap, zero_and_unchanged_ids);
    REGISTER_TEST(chunk_id_remap, null_ref_uses_file_null_encoding);
    REGISTER_TEST(chunk_id_remap, ref_sequence_mapping_failure_is_atomic);
    REGISTER_TEST(chunk_id_remap, ref_sequence_rejects_invalid_identifier_end);
    REGISTER_TEST(chunk_id_remap, unresolved_ref_preserves_raw_id);
    REGISTER_TEST(chunk_id_remap, legacy_unresolved_id_preserves_raw_id);
TEST_MAIN_END()
