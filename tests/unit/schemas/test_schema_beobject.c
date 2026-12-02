#include "schema_test_helpers.h"

TEST(chunk_id_remap, beobject_attribute_unresolved_ref_round_trips_raw_id) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_NOT_NULL(runtime_to_file);

    nmo_beobject_state_t source;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&source, NULL, NULL));
    nmo_beobject_attribute_t unresolved = {
        .parameter = nmo_ref_from_raw(777),
        .type_id = 42,
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.attributes, &unresolved));
    nmo_ref_t unresolved_script = nmo_ref_from_raw(888);
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.scripts, &unresolved_script));

    nmo_chunk_file_context_t write_context = {
        .runtime_to_file = runtime_to_file,
    };
    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_BEOBJECT;
    first->data_version = 7;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_beobject_serialize(&source, first, NULL, NULL));
    nmo_chunk_close(first);

    nmo_chunk_file_context_t read_context = {
        .file_to_runtime = file_to_runtime,
    };
    nmo_chunk_set_file_context(first, &read_context);
    nmo_beobject_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_deserialize(&loaded, first, NULL, NULL));
    ASSERT_EQ(1u, loaded.scripts.count);
    const nmo_ref_t *loaded_scripts = NMO_ARRAY_DATA(
        nmo_ref_t, &loaded.scripts);
    ASSERT_EQ(888u, loaded_scripts[0].raw_id);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, loaded_scripts[0].id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded_scripts[0].state);
    ASSERT_EQ(1u, loaded.attributes.count);
    const nmo_beobject_attribute_t *loaded_attributes = NMO_ARRAY_DATA(
        nmo_beobject_attribute_t, &loaded.attributes);
    ASSERT_EQ(777u, loaded_attributes[0].parameter.raw_id);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, loaded_attributes[0].parameter.id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded_attributes[0].parameter.state);
    ASSERT_EQ(42u, loaded_attributes[0].type_id);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_BEOBJECT;
    second->data_version = 7;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_beobject_serialize(&loaded, second, NULL, NULL));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_beobject_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_deserialize(&reloaded, second, NULL, NULL));
    ASSERT_EQ(1u, reloaded.scripts.count);
    const nmo_ref_t *reloaded_scripts = NMO_ARRAY_DATA(
        nmo_ref_t, &reloaded.scripts);
    ASSERT_EQ(888u, reloaded_scripts[0].raw_id);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, reloaded_scripts[0].id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded_scripts[0].state);
    ASSERT_EQ(1u, reloaded.attributes.count);
    const nmo_beobject_attribute_t *reloaded_attributes = NMO_ARRAY_DATA(
        nmo_beobject_attribute_t, &reloaded.attributes);
    ASSERT_EQ(777u, reloaded_attributes[0].parameter.raw_id);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, reloaded_attributes[0].parameter.id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded_attributes[0].parameter.state);
    ASSERT_EQ(42u, reloaded_attributes[0].type_id);

    nmo_beobject_state_t large;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&large, NULL, NULL));
    const size_t large_count = 100001u;
    ASSERT_EQ(NMO_OK, nmo_array_extend(
        &large.attributes, large_count, NULL));
    nmo_chunk_t *large_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(large_chunk);
    large_chunk->class_id = NMO_CID_BEOBJECT;
    large_chunk->data_version = 7;
    large_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(large_chunk, &write_context);
    ASSERT_EQ(NMO_OK, nmo_beobject_serialize(
        &large, large_chunk, NULL, NULL));
    nmo_chunk_close(large_chunk);
    nmo_chunk_set_file_context(large_chunk, &read_context);
    nmo_beobject_state_t large_loaded;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &large_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_deserialize(
        &large_loaded, large_chunk, NULL, NULL));
    ASSERT_EQ(large_count, large_loaded.attributes.count);

    nmo_array_dispose(&source.scripts);
    nmo_array_dispose(&source.attributes);
    nmo_array_dispose(&loaded.scripts);
    nmo_array_dispose(&loaded.attributes);
    nmo_array_dispose(&reloaded.scripts);
    nmo_array_dispose(&reloaded.attributes);
    nmo_beobject_vtable.destroy(&large, NULL, NULL);
    nmo_beobject_vtable.destroy(&large_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, beobject_attributes_require_parameterout_class) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_type_registry_t *types = nmo_type_registry_create(arena);
    ASSERT_NOT_NULL(types);
    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(types));
    ASSERT_EQ(NMO_OK, nmo_register_object_types(types));
    nmo_object_repository_t *repository =
        nmo_object_repository_create(NULL);
    ASSERT_NOT_NULL(repository);

    nmo_object_t *wrong = nmo_object_create(
        NULL, 1740u, NMO_CID_PARAMETER);
    nmo_object_t *valid = nmo_object_create(
        NULL, 1741u, NMO_CID_PARAMETEROUT);
    ASSERT_NOT_NULL(wrong);
    ASSERT_NOT_NULL(valid);
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(
        wrong, CKPGUID_PARAMETER));
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(
        valid, CKPGUID_PARAMETEROUT));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repository, &wrong));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repository, &valid));

    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 731u, 1740u));
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 732u, 1741u));
    nmo_chunk_file_context_t file_context = {
        .file_to_runtime = file_to_runtime,
        .ref_tokens = nmo_object_repository_ref_tokens(repository),
    };
    nmo_type_runtime_t type_runtime = {.types = types, .ops = NULL};
    nmo_deserialize_context_t context = nmo_deserialize_context_create(
        arena, repository, &type_runtime, NMO_DESER_FLAG_FILE_MODE);

    nmo_beobject_state_t source;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_attribute_array_append(
        &source.attributes, 731u, 1u, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_attribute_array_append(
        &source.attributes, 732u, 2u, NULL));
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_BEOBJECT;
    chunk->data_version = 7;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_beobject_serialize(&source, chunk, NULL, NULL));
    nmo_chunk_close(chunk);
    nmo_chunk_set_file_context(chunk, &file_context);

    nmo_beobject_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_deserialize(
        &loaded, chunk, NULL, &context));
    ASSERT_EQ(2u, loaded.attributes.count);
    const nmo_beobject_attribute_t *attributes = NMO_ARRAY_DATA(
        nmo_beobject_attribute_t, &loaded.attributes);
    ASSERT_EQ(NMO_REF_CLASS_MISMATCH, attributes[0].parameter.state);
    ASSERT_EQ(731u, attributes[0].parameter.raw_id);
    ASSERT_EQ(1740u, attributes[0].parameter.id);
    ASSERT_EQ(NMO_REF_RESOLVED, attributes[1].parameter.state);
    ASSERT_EQ(732u, attributes[1].parameter.raw_id);
    ASSERT_EQ(1741u, attributes[1].parameter.id);

    nmo_beobject_vtable.destroy(&source, NULL, NULL);
    nmo_beobject_vtable.destroy(&loaded, NULL, NULL);
    nmo_object_repository_destroy(repository);
    nmo_type_registry_destroy(types);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, beobject_attribute_failure_keeps_previous_atomic_state) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    nmo_beobject_state_t state;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&state, NULL, NULL));
    state.base.base.visibility_flags = NMO_CKOBJECT_VISIBLE;
    state.priority = 55;
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &state.scripts, 456));
    ASSERT_EQ(NMO_OK, nmo_beobject_attribute_array_append(
        &state.attributes, 123, 7, NULL));

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_BEOBJECT;
    truncated->data_version = 7;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_OBJECTHIDDEN));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_SCRIPTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(truncated, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
        truncated, 888));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_DATAS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated, 0x10000000u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 99));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_NEWATTRIBUTES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(truncated, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(truncated, 777));
    nmo_chunk_close(truncated);

    nmo_allocator_t original_attributes_allocator =
        state.attributes.allocator;
    state.attributes.allocator = nmo_allocator_custom(
        beobject_fail_alloc, beobject_fail_free, NULL);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_beobject_deserialize(
        &state, truncated, NULL, NULL));
    state.attributes.allocator = original_attributes_allocator;
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE, state.base.base.visibility_flags);
    ASSERT_EQ(55, state.priority);
    ASSERT_EQ(1u, state.scripts.count);
    ASSERT_EQ(456u, nmo_beobject_script_array_get_id(&state.scripts, 0));
    ASSERT_EQ(1u, state.attributes.count);
    const nmo_beobject_attribute_t *attributes = NMO_ARRAY_DATA(
        nmo_beobject_attribute_t, &state.attributes);
    ASSERT_EQ(123u, nmo_ref_runtime_id(&attributes[0].parameter));
    ASSERT_EQ(7u, attributes[0].type_id);

    nmo_chunk_t *empty_scripts = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(empty_scripts);
    empty_scripts->class_id = NMO_CID_BEOBJECT;
    empty_scripts->data_version = 7;
    empty_scripts->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(empty_scripts));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        empty_scripts, CK_STATESAVE_SCRIPTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(empty_scripts, 0));
    nmo_chunk_close(empty_scripts);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_beobject_deserialize(
        &state, empty_scripts, NULL, NULL));
    ASSERT_EQ(55, state.priority);

    nmo_chunk_t *empty_modern_attributes = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(empty_modern_attributes);
    empty_modern_attributes->class_id = NMO_CID_BEOBJECT;
    empty_modern_attributes->data_version = 7;
    empty_modern_attributes->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(empty_modern_attributes));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        empty_modern_attributes, CK_STATESAVE_NEWATTRIBUTES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        empty_modern_attributes, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        empty_modern_attributes, NMO_MANAGER_GUID_ATTRIBUTE));
    nmo_chunk_close(empty_modern_attributes);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_beobject_deserialize(
        &state, empty_modern_attributes, NULL, NULL));
    ASSERT_EQ(55, state.priority);

    nmo_chunk_t *empty_legacy_attributes = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(empty_legacy_attributes);
    empty_legacy_attributes->class_id = NMO_CID_BEOBJECT;
    empty_legacy_attributes->data_version = 7;
    empty_legacy_attributes->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(empty_legacy_attributes));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        empty_legacy_attributes, CK_STATESAVE_ATTRIBUTES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        empty_legacy_attributes, 0));
    nmo_chunk_close(empty_legacy_attributes);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_beobject_deserialize(
        &state, empty_legacy_attributes, NULL, NULL));
    ASSERT_EQ(55, state.priority);

    nmo_array_dispose(&state.scripts);
    nmo_array_dispose(&state.attributes);
    nmo_array_dispose(&state.legacy_attributes);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, beobject_serializer_does_not_publish_partial_chunk) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(runtime_to_file);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_chunk_file_context_t file_context = {
        .runtime_to_file = runtime_to_file,
    };

    nmo_beobject_state_t state;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &state.scripts, 123));

    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_BEOBJECT;
    target->data_version = 7;
    nmo_chunk_set_file_context(target, &file_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);

    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_beobject_serialize(
        &state, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t preserved = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &preserved));
    ASSERT_EQ(0x12345678u, preserved);

    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_beobject_vtable.validate(
        NULL, NULL, NULL));
    size_t valid_element_size = state.scripts.element_size;
    state.scripts.element_size = sizeof(nmo_object_id_t);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_beobject_serialize(
        &state, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    state.scripts.element_size = valid_element_size;

    size_t valid_count = state.scripts.count;
    state.scripts.count = (size_t)INT32_MAX + 1u;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_beobject_serialize(
        &state, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    state.scripts.count = valid_count;

    nmo_array_dispose(&state.scripts);
    nmo_array_dispose(&state.attributes);
    nmo_array_dispose(&state.legacy_attributes);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, beobject_preserves_script_and_priority_layouts) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t file_serialize_context =
        nmo_serialize_context_create(
            arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t file_deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *legacy = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy);
    legacy->class_id = NMO_CID_BEOBJECT;
    legacy->data_version = 4;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy, CK_STATESAVE_BEHAVIORS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(legacy, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(legacy, 321));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy, CK_STATESAVE_DATAS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy, 0xA0000001u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy, 0x11111111u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy, 0x22222222u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy, 0x33333333u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(legacy, -7));
    nmo_chunk_close(legacy);

    nmo_beobject_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_deserialize(
        &loaded, legacy, NULL, &file_deserialize_context));
    ASSERT_EQ(1, loaded.has_scripts_section);
    ASSERT_EQ(1, loaded.scripts_use_legacy_identifier);
    ASSERT_EQ(1u, loaded.scripts.count);
    ASSERT_EQ(321u, NMO_ARRAY_DATA(nmo_ref_t, &loaded.scripts)[0].raw_id);
    ASSERT_EQ(1, loaded.has_data_section);
    ASSERT_EQ(1, loaded.data_is_legacy);
    ASSERT_EQ(0xA0000001u, loaded.data_flags);
    ASSERT_EQ(0x11111111u, loaded.legacy_data_words[0]);
    ASSERT_EQ(0x22222222u, loaded.legacy_data_words[1]);
    ASSERT_EQ(0x33333333u, loaded.legacy_data_words[2]);
    ASSERT_EQ(-7, loaded.priority);

    nmo_beobject_state_t legacy_copy;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &legacy_copy, NULL, NULL));
    nmo_type_descriptor_t beobject_type = {
        .size = sizeof(nmo_beobject_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.copy(
        &loaded, &legacy_copy, &beobject_type, arena));
    ASSERT_TRUE(nmo_beobject_vtable.equals(&loaded, &legacy_copy));
    ASSERT_EQ(nmo_beobject_vtable.hash(&loaded),
              nmo_beobject_vtable.hash(&legacy_copy));

    nmo_chunk_t *legacy_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_saved);
    legacy_saved->class_id = NMO_CID_BEOBJECT;
    legacy_saved->data_version = 4;
    ASSERT_EQ(NMO_OK, nmo_beobject_serialize(
        &loaded, legacy_saved, NULL, &file_serialize_context));
    nmo_chunk_close(legacy_saved);

    size_t payload_dwords = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        legacy_saved, CK_STATESAVE_BEHAVIORS, &payload_dwords));
    ASSERT_EQ(2u, payload_dwords);
    size_t count = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_sequence_start(
        legacy_saved, &count));
    ASSERT_EQ(1u, count);
    int32_t raw_script = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(legacy_saved, &raw_script));
    ASSERT_EQ(321, raw_script);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        legacy_saved, CK_STATESAVE_SCRIPTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        legacy_saved, CK_STATESAVE_DATAS, &payload_dwords));
    ASSERT_EQ(5u, payload_dwords);
    uint32_t word = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(legacy_saved, &word));
    ASSERT_EQ(0xA0000001u, word);
    for (size_t i = 0; i < 3u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(legacy_saved, &word));
        ASSERT_EQ(loaded.legacy_data_words[i], word);
    }
    int32_t priority = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(legacy_saved, &priority));
    ASSERT_EQ(-7, priority);

    nmo_beobject_state_t legacy_reloaded;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &legacy_reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_deserialize(
        &legacy_reloaded, legacy_saved, NULL,
        &file_deserialize_context));
    ASSERT_EQ(1, legacy_reloaded.scripts_use_legacy_identifier);
    ASSERT_EQ(0xA0000001u, legacy_reloaded.data_flags);
    ASSERT_EQ(0x33333333u, legacy_reloaded.legacy_data_words[2]);
    ASSERT_EQ(-7, legacy_reloaded.priority);

    nmo_chunk_t *modern = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(modern);
    modern->class_id = NMO_CID_BEOBJECT;
    modern->data_version = 7;
    modern->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(modern));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        modern, CK_STATESAVE_SCRIPTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(modern, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        modern, CK_STATESAVE_DATAS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(modern, 0x20000000u));
    nmo_chunk_close(modern);

    nmo_beobject_state_t modern_loaded;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &modern_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_deserialize(
        &modern_loaded, modern, NULL, NULL));
    ASSERT_EQ(1, modern_loaded.has_scripts_section);
    ASSERT_EQ(0u, modern_loaded.scripts.count);
    ASSERT_EQ(1, modern_loaded.has_data_section);
    ASSERT_EQ(0, modern_loaded.data_is_legacy);
    ASSERT_EQ(0x20000000u, modern_loaded.data_flags);
    ASSERT_EQ(0, modern_loaded.priority);

    nmo_chunk_t *modern_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(modern_saved);
    modern_saved->class_id = NMO_CID_BEOBJECT;
    modern_saved->data_version = 7;
    modern_saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_beobject_serialize(
        &modern_loaded, modern_saved, NULL, NULL));
    nmo_chunk_close(modern_saved);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        modern_saved, CK_STATESAVE_SCRIPTS, &payload_dwords));
    ASSERT_EQ(1u, payload_dwords);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        modern_saved, CK_STATESAVE_DATAS, &payload_dwords));
    ASSERT_EQ(1u, payload_dwords);
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(modern_saved, &word));
    ASSERT_EQ(0x20000000u, word);

    nmo_beobject_state_t authored;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&authored, NULL, NULL));
    authored.priority = 9;
    nmo_chunk_t *authored_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(authored_chunk);
    authored_chunk->class_id = NMO_CID_BEOBJECT;
    authored_chunk->data_version = 0;
    authored_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_beobject_serialize(
        &authored, authored_chunk, NULL, NULL));
    ASSERT_EQ(NMO_CHUNK_DATA_VERSION_CURRENT, authored_chunk->data_version);
    nmo_chunk_close(authored_chunk);
    nmo_beobject_state_t authored_loaded;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &authored_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_deserialize(
        &authored_loaded, authored_chunk, NULL, NULL));
    ASSERT_EQ(9, authored_loaded.priority);
    ASSERT_EQ(1, authored_loaded.has_data_section);
    ASSERT_EQ(0, authored_loaded.data_is_legacy);

    nmo_chunk_t *runtime = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(runtime);
    runtime->class_id = NMO_CID_BEOBJECT;
    runtime->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(runtime));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        runtime, CK_STATESAVE_DATAS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(runtime, 0x12345678));
    nmo_chunk_close(runtime);
    nmo_beobject_state_t runtime_loaded;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &runtime_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_deserialize(
        &runtime_loaded, runtime, NULL, NULL));
    ASSERT_EQ(1, runtime_loaded.has_runtime_data_section);
    ASSERT_EQ(0x12345678, runtime_loaded.runtime_data_value);
    ASSERT_EQ(0, runtime_loaded.has_data_section);

    /* An older CK saved the file's data section in initial values too: CKBeObject::Load without
       a file reads its first int and leaves the rest */
    nmo_chunk_t *older = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(older);
    older->class_id = NMO_CID_BEOBJECT;
    older->data_version = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(older));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(older, CK_STATESAVE_DATAS));
    for (int32_t i = 0; i < 5; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(older, 0x10000000 + i));
    }
    nmo_chunk_close(older);
    nmo_beobject_state_t older_loaded;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&older_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_deserialize(&older_loaded, older, NULL, NULL));
    ASSERT_EQ(1, older_loaded.has_runtime_data_section);
    ASSERT_EQ(0x10000000, older_loaded.runtime_data_value);
    nmo_beobject_vtable.destroy(&older_loaded, NULL, NULL);

    nmo_chunk_t *runtime_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(runtime_saved);
    runtime_saved->class_id = NMO_CID_BEOBJECT;
    runtime_saved->data_version = 7;
    nmo_serialize_context_t runtime_context =
        nmo_serialize_context_create_nonfile(
            arena, NULL, CK_STATESAVE_BEOBJECTONLY);
    ASSERT_EQ(NMO_OK, nmo_beobject_serialize(
        &runtime_loaded, runtime_saved, NULL, &runtime_context));
    nmo_chunk_close(runtime_saved);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        runtime_saved, CK_STATESAVE_DATAS, &payload_dwords));
    ASSERT_EQ(1u, payload_dwords);
    int32_t runtime_value = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(
        runtime_saved, &runtime_value));
    ASSERT_EQ(0x12345678, runtime_value);

    nmo_beobject_state_t runtime_copy;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &runtime_copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.copy(
        &runtime_loaded, &runtime_copy, &beobject_type, arena));
    ASSERT_TRUE(nmo_beobject_vtable.equals(
        &runtime_loaded, &runtime_copy));
    ASSERT_EQ(nmo_beobject_vtable.hash(&runtime_loaded),
              nmo_beobject_vtable.hash(&runtime_copy));
    runtime_copy.runtime_data_value ^= 1;
    ASSERT_FALSE(nmo_beobject_vtable.equals(
        &runtime_loaded, &runtime_copy));

    nmo_beobject_state_t atomic;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&atomic, NULL, NULL));
    atomic.priority = 42;
    nmo_chunk_t *dual_scripts = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(dual_scripts);
    dual_scripts->class_id = NMO_CID_BEOBJECT;
    dual_scripts->data_version = 4;
    dual_scripts->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(dual_scripts));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        dual_scripts, CK_STATESAVE_BEHAVIORS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        dual_scripts, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        dual_scripts, CK_STATESAVE_SCRIPTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        dual_scripts, 0));
    nmo_chunk_close(dual_scripts);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_beobject_deserialize(
        &atomic, dual_scripts, NULL, NULL));
    ASSERT_EQ(42, atomic.priority);

    nmo_chunk_t *truncated_data = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated_data);
    truncated_data->class_id = NMO_CID_BEOBJECT;
    truncated_data->data_version = 4;
    truncated_data->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated_data));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated_data, CK_STATESAVE_DATAS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated_data, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated_data, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated_data, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated_data, 3));
    nmo_chunk_close(truncated_data);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_beobject_deserialize(
        &atomic, truncated_data, NULL, NULL));
    ASSERT_EQ(42, atomic.priority);

    nmo_beobject_vtable.destroy(&atomic, NULL, NULL);
    nmo_beobject_vtable.destroy(&runtime_copy, NULL, NULL);
    nmo_beobject_vtable.destroy(&runtime_loaded, NULL, NULL);
    nmo_beobject_vtable.destroy(&authored_loaded, NULL, NULL);
    nmo_beobject_vtable.destroy(&authored, NULL, NULL);
    nmo_beobject_vtable.destroy(&modern_loaded, NULL, NULL);
    nmo_beobject_vtable.destroy(&legacy_copy, NULL, NULL);
    nmo_beobject_vtable.destroy(&legacy_reloaded, NULL, NULL);
    nmo_beobject_vtable.destroy(&loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, beobject_preserves_empty_modern_attributes) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);

    nmo_chunk_t *empty = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(empty);
    empty->class_id = NMO_CID_BEOBJECT;
    empty->data_version = 7;
    empty->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(empty));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        empty, CK_STATESAVE_NEWATTRIBUTES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(empty, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_manager_sequence(
        empty, NMO_MANAGER_GUID_ATTRIBUTE, 0));
    nmo_chunk_close(empty);

    nmo_beobject_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_deserialize(
        &loaded, empty, NULL, NULL));
    ASSERT_EQ(1, loaded.has_attributes_section);
    ASSERT_EQ(0u, loaded.attributes.count);

    nmo_beobject_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&copied, NULL, NULL));
    nmo_type_descriptor_t beobject_type = {
        .size = sizeof(nmo_beobject_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.copy(
        &loaded, &copied, &beobject_type, arena));
    ASSERT_TRUE(nmo_beobject_vtable.equals(&loaded, &copied));
    ASSERT_EQ(nmo_beobject_vtable.hash(&loaded),
              nmo_beobject_vtable.hash(&copied));

    nmo_chunk_t *saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved);
    saved->class_id = NMO_CID_BEOBJECT;
    saved->data_version = 7;
    saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_beobject_serialize(
        &loaded, saved, NULL, NULL));
    nmo_chunk_close(saved);

    size_t payload_dwords = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        saved, CK_STATESAVE_NEWATTRIBUTES, &payload_dwords));
    ASSERT_EQ(4u, payload_dwords);
    size_t count = 1;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_sequence_start(saved, &count));
    ASSERT_EQ(0u, count);
    nmo_guid_t manager_guid = {0, 0};
    ASSERT_EQ(NMO_OK, nmo_chunk_start_manager_read_sequence(
        saved, &manager_guid, &count));
    ASSERT_TRUE(nmo_guid_equals(
        NMO_MANAGER_GUID_ATTRIBUTE, manager_guid));
    ASSERT_EQ(0u, count);

    nmo_beobject_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_deserialize(
        &reloaded, saved, NULL, NULL));
    ASSERT_EQ(1, reloaded.has_attributes_section);
    ASSERT_EQ(0u, reloaded.attributes.count);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_BEOBJECT;
    truncated->data_version = 7;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_NEWATTRIBUTES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(truncated, 0));
    nmo_chunk_close(truncated);
    loaded.priority = 42;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_beobject_deserialize(
        &loaded, truncated, NULL, NULL));
    ASSERT_EQ(42, loaded.priority);
    ASSERT_EQ(1, loaded.has_attributes_section);

    nmo_chunk_t *extra = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(extra);
    extra->class_id = NMO_CID_BEOBJECT;
    extra->data_version = 7;
    extra->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(extra));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        extra, CK_STATESAVE_NEWATTRIBUTES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(extra, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_manager_sequence(
        extra, NMO_MANAGER_GUID_ATTRIBUTE, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(extra, 0x12345678u));
    nmo_chunk_close(extra);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_beobject_deserialize(
        &loaded, extra, NULL, NULL));
    ASSERT_EQ(42, loaded.priority);

    nmo_chunk_t *dual = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(dual);
    dual->class_id = NMO_CID_BEOBJECT;
    dual->data_version = 7;
    dual->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(dual));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        dual, CK_STATESAVE_NEWATTRIBUTES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(dual, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_manager_sequence(
        dual, NMO_MANAGER_GUID_ATTRIBUTE, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        dual, CK_STATESAVE_ATTRIBUTES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(dual, 0));
    nmo_chunk_close(dual);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_beobject_deserialize(
        &loaded, dual, NULL, NULL));
    ASSERT_EQ(42, loaded.priority);

    loaded.has_legacy_attributes = 1;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_beobject_vtable.validate(
        &loaded, NULL, NULL));
    loaded.has_legacy_attributes = 0;

    nmo_beobject_vtable.destroy(&reloaded, NULL, NULL);
    nmo_beobject_vtable.destroy(&copied, NULL, NULL);
    nmo_beobject_vtable.destroy(&loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, beobject_bounds_single_activity_section) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    nmo_beobject_state_t state;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&state, NULL, NULL));
    state.priority = 42;

    nmo_chunk_t *valid = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(valid);
    valid->class_id = NMO_CID_BEOBJECT;
    valid->data_version = 7;
    valid->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(valid));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        valid, CK_STATESAVE_SINGLEACTIVITY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(valid, 0x12345678u));
    nmo_chunk_close(valid);
    ASSERT_EQ(NMO_OK, nmo_beobject_deserialize(
        &state, valid, NULL, NULL));
    ASSERT_EQ(1, state.has_single_activity);
    ASSERT_EQ(0x12345678u, state.single_activity_flags);

    nmo_chunk_t *empty = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(empty);
    empty->class_id = NMO_CID_BEOBJECT;
    empty->data_version = 7;
    empty->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(empty));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        empty, CK_STATESAVE_SINGLEACTIVITY));
    nmo_chunk_close(empty);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_beobject_deserialize(
        &state, empty, NULL, NULL));
    ASSERT_EQ(1, state.has_single_activity);
    ASSERT_EQ(0x12345678u, state.single_activity_flags);

    nmo_chunk_t *extra = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(extra);
    extra->class_id = NMO_CID_BEOBJECT;
    extra->data_version = 7;
    extra->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(extra));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        extra, CK_STATESAVE_SINGLEACTIVITY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(extra, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(extra, 2));
    nmo_chunk_close(extra);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_beobject_deserialize(
        &state, extra, NULL, NULL));
    ASSERT_EQ(1, state.has_single_activity);
    ASSERT_EQ(0x12345678u, state.single_activity_flags);

    nmo_beobject_vtable.destroy(&state, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, beobject_legacy_attributes_are_lossless_and_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_NOT_NULL(runtime_to_file);
    nmo_chunk_file_context_t write_context = {
        .runtime_to_file = runtime_to_file,
    };
    nmo_chunk_file_context_t read_context = {
        .file_to_runtime = file_to_runtime,
    };

    nmo_beobject_state_t source;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&source, NULL, NULL));
    source.has_legacy_attributes = 1;
    nmo_beobject_legacy_attribute_t source_attribute = {
        .compatible_class_id = 12,
        .name = "LegacyName",
        .category = "LegacyCategory",
        .parameter_guid = {0x12345678u, 0x9ABCDEF0u},
        .parameter = nmo_ref_from_raw(777),
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &source.legacy_attributes, &source_attribute));

    nmo_beobject_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&copied, NULL, NULL));
    nmo_type_descriptor_t beobject_type = {
        .size = sizeof(nmo_beobject_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.copy(
        &source, &copied, &beobject_type, arena));
    ASSERT_TRUE(nmo_beobject_vtable.equals(&source, &copied));
    ASSERT_EQ(nmo_beobject_vtable.hash(&source),
              nmo_beobject_vtable.hash(&copied));
    const nmo_beobject_legacy_attribute_t *copied_attributes =
        NMO_ARRAY_DATA(
            nmo_beobject_legacy_attribute_t,
            &copied.legacy_attributes);
    ASSERT_TRUE(copied_attributes[0].name != source_attribute.name);
    ASSERT_TRUE(copied_attributes[0].category != source_attribute.category);
    ASSERT_STR_EQ("LegacyName", copied_attributes[0].name);
    ASSERT_STR_EQ("LegacyCategory", copied_attributes[0].category);

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_BEOBJECT;
    first->data_version = 7;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_beobject_serialize(
        &source, first, NULL, NULL));
    nmo_chunk_close(first);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_beobject_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_deserialize(
        &loaded, first, NULL, NULL));
    ASSERT_EQ(1, loaded.has_legacy_attributes);
    ASSERT_EQ(1u, loaded.legacy_attributes.count);
    const nmo_beobject_legacy_attribute_t *loaded_attributes =
        NMO_ARRAY_DATA(
            nmo_beobject_legacy_attribute_t,
            &loaded.legacy_attributes);
    ASSERT_EQ(12, loaded_attributes[0].compatible_class_id);
    ASSERT_STR_EQ("LegacyName", loaded_attributes[0].name);
    ASSERT_STR_EQ("LegacyCategory", loaded_attributes[0].category);
    ASSERT_TRUE(nmo_guid_equals(
        source_attribute.parameter_guid,
        loaded_attributes[0].parameter_guid));
    ASSERT_EQ(777u, loaded_attributes[0].parameter.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded_attributes[0].parameter.state);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_BEOBJECT;
    second->data_version = 7;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_beobject_serialize(
        &loaded, second, NULL, NULL));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_beobject_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_deserialize(
        &reloaded, second, NULL, NULL));
    const nmo_beobject_legacy_attribute_t *reloaded_attributes =
        NMO_ARRAY_DATA(
            nmo_beobject_legacy_attribute_t,
            &reloaded.legacy_attributes);
    ASSERT_EQ(1u, reloaded.legacy_attributes.count);
    ASSERT_EQ(777u, reloaded_attributes[0].parameter.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded_attributes[0].parameter.state);

    nmo_beobject_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&failed, NULL, NULL));
    nmo_beobject_legacy_attribute_t previous_attribute = {
        .compatible_class_id = 7,
        .name = "Previous",
        .category = "State",
        .parameter = nmo_ref_from_raw(901),
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &failed.legacy_attributes, &previous_attribute));
    failed.has_legacy_attributes = 1;
    void *previous_data = failed.legacy_attributes.data;

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_BEOBJECT;
    truncated->data_version = 7;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_ATTRIBUTES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 8));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(truncated, "Truncated"));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(truncated, "Attribute"));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        truncated, (nmo_guid_t){1u, 2u}));
    nmo_chunk_close(truncated);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_beobject_deserialize(
        &failed, truncated, NULL, NULL));
    ASSERT_EQ(previous_data, failed.legacy_attributes.data);
    ASSERT_EQ(1u, failed.legacy_attributes.count);
    ASSERT_EQ(901u, NMO_ARRAY_DATA(
        nmo_beobject_legacy_attribute_t,
        &failed.legacy_attributes)[0].parameter.raw_id);

    nmo_chunk_t *negative_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(negative_count);
    negative_count->class_id = NMO_CID_BEOBJECT;
    negative_count->data_version = 7;
    negative_count->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(negative_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        negative_count, CK_STATESAVE_ATTRIBUTES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(negative_count, -1));
    nmo_chunk_close(negative_count);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_beobject_deserialize(
        &failed, negative_count, NULL, NULL));
    ASSERT_EQ(previous_data, failed.legacy_attributes.data);

    nmo_beobject_state_t allocation_failed;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &allocation_failed, NULL, NULL));
    nmo_allocator_t original_allocator =
        allocation_failed.legacy_attributes.allocator;
    allocation_failed.legacy_attributes.allocator = nmo_allocator_custom(
        beobject_fail_alloc, beobject_fail_free, NULL);

    nmo_chunk_t *impossible_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(impossible_count);
    impossible_count->class_id = NMO_CID_BEOBJECT;
    impossible_count->data_version = 7;
    impossible_count->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(impossible_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        impossible_count, CK_STATESAVE_ATTRIBUTES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(impossible_count, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(impossible_count, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(impossible_count, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        impossible_count, 0x7F123456u));
    for (size_t i = 0; i < 12; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(impossible_count, 0));
    }
    nmo_chunk_close(impossible_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_beobject_deserialize(
        &allocation_failed, impossible_count, NULL, NULL));
    ASSERT_EQ(0u, allocation_failed.legacy_attributes.count);
    ASSERT_EQ(NULL, allocation_failed.legacy_attributes.data);
    ASSERT_EQ(0, allocation_failed.has_legacy_attributes);

    nmo_allocator_t original_script_allocator =
        allocation_failed.scripts.allocator;
    allocation_failed.scripts.allocator = nmo_allocator_custom(
        beobject_fail_alloc, beobject_fail_free, NULL);
    nmo_chunk_t *cross_section_scripts = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_scripts);
    cross_section_scripts->class_id = NMO_CID_BEOBJECT;
    cross_section_scripts->data_version = 7;
    cross_section_scripts->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_scripts));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_scripts, CK_STATESAVE_SCRIPTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        cross_section_scripts, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_scripts, 0x7F123456u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_scripts, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_scripts, 0));
    nmo_chunk_close(cross_section_scripts);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_beobject_deserialize(
        &allocation_failed, cross_section_scripts, NULL, NULL));
    ASSERT_EQ(0u, allocation_failed.scripts.count);
    allocation_failed.scripts.allocator = original_script_allocator;

    nmo_allocator_t original_attribute_allocator =
        allocation_failed.attributes.allocator;
    allocation_failed.attributes.allocator = nmo_allocator_custom(
        beobject_fail_alloc, beobject_fail_free, NULL);
    nmo_chunk_t *cross_section_attributes = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_attributes);
    cross_section_attributes->class_id = NMO_CID_BEOBJECT;
    cross_section_attributes->data_version = 7;
    cross_section_attributes->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_attributes));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_attributes, CK_STATESAVE_NEWATTRIBUTES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        cross_section_attributes, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_attributes, 0x7F123456u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_attributes, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_attributes, 0));
    nmo_chunk_close(cross_section_attributes);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_beobject_deserialize(
        &allocation_failed, cross_section_attributes, NULL, NULL));
    ASSERT_EQ(0u, allocation_failed.attributes.count);
    allocation_failed.attributes.allocator = original_attribute_allocator;

    ASSERT_EQ(NMO_ERR_NOMEM, nmo_beobject_deserialize(
        &allocation_failed, first, NULL, NULL));
    ASSERT_EQ(0u, allocation_failed.legacy_attributes.count);
    ASSERT_EQ(NULL, allocation_failed.legacy_attributes.data);
    ASSERT_EQ(0, allocation_failed.has_legacy_attributes);
    allocation_failed.legacy_attributes.allocator = original_allocator;

    nmo_beobject_state_t empty;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&empty, NULL, NULL));
    empty.has_legacy_attributes = 1;
    nmo_chunk_t *empty_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(empty_chunk);
    empty_chunk->class_id = NMO_CID_BEOBJECT;
    empty_chunk->data_version = 7;
    empty_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_beobject_serialize(
        &empty, empty_chunk, NULL, NULL));
    nmo_chunk_close(empty_chunk);
    nmo_beobject_state_t empty_loaded;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &empty_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_deserialize(
        &empty_loaded, empty_chunk, NULL, NULL));
    ASSERT_EQ(1, empty_loaded.has_legacy_attributes);
    ASSERT_EQ(0u, empty_loaded.legacy_attributes.count);

    nmo_beobject_state_t old_source;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &old_source, NULL, NULL));
    old_source.has_legacy_attributes = 1;
    old_source.legacy_attr_old_version = 1;
    nmo_beobject_legacy_attribute_t old_attribute = {
        .name = "OldName",
        .category = "OldCategory",
        .parameter_guid = {3u, 4u},
        .parameter = nmo_ref_from_raw(778),
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &old_source.legacy_attributes, &old_attribute));
    nmo_chunk_t *old_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(old_chunk);
    old_chunk->class_id = NMO_CID_BEOBJECT;
    old_chunk->data_version = 4;
    old_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(old_chunk, &write_context);
    ASSERT_EQ(NMO_OK, nmo_beobject_serialize(
        &old_source, old_chunk, NULL, NULL));
    nmo_chunk_close(old_chunk);
    nmo_chunk_set_file_context(old_chunk, &read_context);
    nmo_beobject_state_t old_loaded;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &old_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_deserialize(
        &old_loaded, old_chunk, NULL, NULL));
    ASSERT_EQ(1, old_loaded.legacy_attr_old_version);
    ASSERT_EQ(1u, old_loaded.legacy_attributes.count);
    const nmo_beobject_legacy_attribute_t *old_loaded_attributes =
        NMO_ARRAY_DATA(
            nmo_beobject_legacy_attribute_t,
            &old_loaded.legacy_attributes);
    ASSERT_STR_EQ("OldName", old_loaded_attributes[0].name);
    ASSERT_EQ(778u, old_loaded_attributes[0].parameter.raw_id);

    nmo_beobject_state_t invalid = {0};
    invalid.has_legacy_attributes = 1;
    nmo_chunk_t *partial = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(partial);
    partial->class_id = NMO_CID_BEOBJECT;
    partial->data_version = 7;
    partial->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_beobject_serialize(
        &invalid, partial, NULL, NULL));
    ASSERT_EQ(0u, nmo_chunk_get_data_size(partial));

    nmo_beobject_state_t large;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&large, NULL, NULL));
    large.has_legacy_attributes = 1;
    const size_t large_count = 100001u;
    nmo_beobject_legacy_attribute_t *large_attributes = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(
        &large.legacy_attributes, large_count,
        (void **)&large_attributes));
    large_attributes[0].compatible_class_id = 1;
    large_attributes[0].name = "A";
    nmo_chunk_t *large_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(large_chunk);
    large_chunk->class_id = NMO_CID_BEOBJECT;
    large_chunk->data_version = 7;
    large_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(large_chunk, &write_context);
    ASSERT_EQ(NMO_OK, nmo_beobject_serialize(
        &large, large_chunk, NULL, NULL));
    nmo_chunk_close(large_chunk);
    nmo_chunk_set_file_context(large_chunk, &read_context);
    nmo_beobject_state_t large_loaded;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &large_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_deserialize(
        &large_loaded, large_chunk, NULL, NULL));
    ASSERT_EQ(large_count, large_loaded.legacy_attributes.count);
    ASSERT_EQ(1, large_loaded.has_legacy_attributes);

    nmo_array_dispose(&source.scripts);
    nmo_array_dispose(&source.attributes);
    nmo_array_dispose(&source.legacy_attributes);
    nmo_array_dispose(&copied.scripts);
    nmo_array_dispose(&copied.attributes);
    nmo_array_dispose(&copied.legacy_attributes);
    nmo_array_dispose(&loaded.scripts);
    nmo_array_dispose(&loaded.attributes);
    nmo_array_dispose(&loaded.legacy_attributes);
    nmo_array_dispose(&reloaded.scripts);
    nmo_array_dispose(&reloaded.attributes);
    nmo_array_dispose(&reloaded.legacy_attributes);
    nmo_array_dispose(&failed.scripts);
    nmo_array_dispose(&failed.attributes);
    nmo_array_dispose(&failed.legacy_attributes);
    nmo_array_dispose(&allocation_failed.scripts);
    nmo_array_dispose(&allocation_failed.attributes);
    nmo_array_dispose(&allocation_failed.legacy_attributes);
    nmo_array_dispose(&empty.scripts);
    nmo_array_dispose(&empty.attributes);
    nmo_array_dispose(&empty.legacy_attributes);
    nmo_array_dispose(&empty_loaded.scripts);
    nmo_array_dispose(&empty_loaded.attributes);
    nmo_array_dispose(&empty_loaded.legacy_attributes);
    nmo_array_dispose(&old_source.scripts);
    nmo_array_dispose(&old_source.attributes);
    nmo_array_dispose(&old_source.legacy_attributes);
    nmo_array_dispose(&old_loaded.scripts);
    nmo_array_dispose(&old_loaded.attributes);
    nmo_array_dispose(&old_loaded.legacy_attributes);
    nmo_beobject_vtable.destroy(&large, NULL, NULL);
    nmo_beobject_vtable.destroy(&large_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, derived_beobject_copy_clones_legacy_attributes) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);

    nmo_group_state_t source;
    ASSERT_EQ(NMO_OK, nmo_group_vtable.create(&source, NULL, NULL));
    source.base.has_legacy_attributes = 1;
    nmo_beobject_legacy_attribute_t attribute = {
        .compatible_class_id = 12,
        .name = "LegacyName",
        .category = "LegacyCategory",
        .parameter_guid = {0x12345678u, 0x9abcdef0u},
        .parameter = nmo_ref_from_raw(777),
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &source.base.legacy_attributes, &attribute));

    nmo_group_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_group_vtable.create(&copied, NULL, NULL));
    nmo_type_descriptor_t group_type = {
        .size = sizeof(nmo_group_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_group_vtable.copy(
        &source, &copied, &group_type, arena));

    ASSERT_NE(source.base.legacy_attributes.data,
              copied.base.legacy_attributes.data);
    const nmo_beobject_legacy_attribute_t *copied_attributes =
        NMO_ARRAY_DATA(
            nmo_beobject_legacy_attribute_t,
            &copied.base.legacy_attributes);
    ASSERT_NE(attribute.name, copied_attributes[0].name);
    ASSERT_NE(attribute.category, copied_attributes[0].category);
    ASSERT_STR_EQ(attribute.name, copied_attributes[0].name);
    ASSERT_STR_EQ(attribute.category, copied_attributes[0].category);
    ASSERT_EQ(attribute.parameter.raw_id,
              copied_attributes[0].parameter.raw_id);

    nmo_group_vtable.destroy(&copied, NULL, NULL);
    nmo_group_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, beobject_copy_preserves_content_equality) {
    nmo_arena_t *source_arena = nmo_arena_create(NULL, 8192);
    nmo_arena_t *copy_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(source_arena);
    ASSERT_NOT_NULL(copy_arena);

    nmo_beobject_state_t source;
    nmo_beobject_state_t copy;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&copy, NULL, NULL));
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE, source.base.base.visibility_flags);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(&source.scripts, 101));
    nmo_chunk_t *attribute_chunk = nmo_chunk_create(source_arena);
    ASSERT_NOT_NULL(attribute_chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(attribute_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(attribute_chunk, 0xAABBCCDDu));
    nmo_chunk_close(attribute_chunk);
    ASSERT_EQ(NMO_OK, nmo_beobject_attribute_array_append(
        &source.attributes, 202, 303, attribute_chunk));

    nmo_type_descriptor_t type = {0};
    type.size = sizeof(nmo_beobject_state_t);
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.copy(
        &source, &copy, &type, copy_arena));
    ASSERT_TRUE(nmo_beobject_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_beobject_vtable.hash(&source),
              nmo_beobject_vtable.hash(&copy));
    const nmo_beobject_attribute_t *source_attributes = NMO_ARRAY_DATA(
        nmo_beobject_attribute_t, &source.attributes);
    nmo_beobject_attribute_t *copy_attributes = NMO_ARRAY_DATA(
        nmo_beobject_attribute_t, &copy.attributes);
    ASSERT_TRUE(source_attributes[0].chunk != copy_attributes[0].chunk);

    copy_attributes[0].type_id = 304;
    ASSERT_FALSE(nmo_beobject_vtable.equals(&source, &copy));

    nmo_beobject_state_t preserved;
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &preserved, NULL, NULL));
    preserved.priority = 77;
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &preserved.scripts, 909));
    void *preserved_scripts = preserved.scripts.data;
    nmo_allocator_t source_allocator = source.scripts.allocator;
    source.scripts.allocator = nmo_allocator_custom(
        beobject_fail_alloc, beobject_fail_free, NULL);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_beobject_vtable.copy(
        &source, &preserved, &type, copy_arena));
    source.scripts.allocator = source_allocator;
    ASSERT_EQ(77, preserved.priority);
    ASSERT_EQ(preserved_scripts, preserved.scripts.data);
    ASSERT_EQ(1u, preserved.scripts.count);
    ASSERT_EQ(909u, nmo_beobject_script_array_get_id(
        &preserved.scripts, 0));

    nmo_beobject_vtable.destroy(&preserved, NULL, NULL);
    nmo_beobject_vtable.destroy(&source, NULL, NULL);
    nmo_beobject_vtable.destroy(&copy, NULL, NULL);
    nmo_arena_destroy(copy_arena);
    nmo_arena_destroy(source_arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, beobject_attribute_unresolved_ref_round_trips_raw_id);
    REGISTER_TEST(chunk_id_remap, beobject_attributes_require_parameterout_class);
    REGISTER_TEST(chunk_id_remap, beobject_attribute_failure_keeps_previous_atomic_state);
    REGISTER_TEST(chunk_id_remap, beobject_serializer_does_not_publish_partial_chunk);
    REGISTER_TEST(chunk_id_remap, beobject_preserves_script_and_priority_layouts);
    REGISTER_TEST(chunk_id_remap, beobject_preserves_empty_modern_attributes);
    REGISTER_TEST(chunk_id_remap, beobject_bounds_single_activity_section);
    REGISTER_TEST(chunk_id_remap, beobject_legacy_attributes_are_lossless_and_atomic);
    REGISTER_TEST(chunk_id_remap, derived_beobject_copy_clones_legacy_attributes);
    REGISTER_TEST(chunk_id_remap, beobject_copy_preserves_content_equality);
TEST_MAIN_END()
