#include "schema_test_helpers.h"

TEST(chunk_id_remap, behavior_unresolved_ref_round_trips_raw_id) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);

    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_NOT_NULL(runtime_to_file);

    nmo_behavior_state_t source;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE, source.base.base.visibility_flags);
    source.flags |= CKBEHAVIOR_TARGETABLE;
    source.target_parameter = nmo_ref_from_raw(778);
    nmo_chunk_t *input_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(input_chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(input_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(input_chunk, 0x1234ABCDu));
    nmo_chunk_close(input_chunk);
    nmo_behavior_ref_t unresolved = {
        .ref = {
            .raw_id = 777,
            .id = NMO_OBJECT_ID_NONE,
            .state = NMO_REF_UNRESOLVED,
        },
        .chunk = input_chunk,
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.inputs, &unresolved));

    nmo_behavior_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(&copied, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.copy(
        &source, &copied, NULL, arena));
    ASSERT_NE(source.inputs.data, copied.inputs.data);
    ASSERT_NE(NMO_ARRAY_DATA(
                  nmo_behavior_ref_t, &source.inputs)[0].chunk,
              NMO_ARRAY_DATA(
                  nmo_behavior_ref_t, &copied.inputs)[0].chunk);
    ASSERT_TRUE(nmo_behavior_vtable.equals(&source, &copied));
    ASSERT_EQ(nmo_behavior_vtable.hash(&source),
              nmo_behavior_vtable.hash(&copied));

    fail_after_allocator_state_t copy_allocator_state = {
        .allocation_count = 0,
        .allowed_allocations = 1,
    };
    nmo_allocator_t copy_allocator = nmo_allocator_custom(
        fail_after_alloc, fail_after_free, &copy_allocator_state);
    nmo_arena_t *copy_arena = nmo_arena_create(&copy_allocator, 1);
    ASSERT_NOT_NULL(copy_arena);
    nmo_behavior_state_t failed_copy;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(
        &failed_copy, NULL, NULL));
    failed_copy.flags = 0x87654321u;
    nmo_behavior_ref_t preserved_ref = {
        .ref = nmo_ref_from_raw(904),
        .chunk = NULL,
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &failed_copy.inputs, &preserved_ref));
    void *preserved_inputs = failed_copy.inputs.data;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_behavior_vtable.copy(
        &source, &failed_copy, NULL, copy_arena));
    ASSERT_EQ(0x87654321u, failed_copy.flags);
    ASSERT_EQ(preserved_inputs, failed_copy.inputs.data);
    ASSERT_EQ(1u, failed_copy.inputs.count);
    ASSERT_EQ(904u, NMO_ARRAY_DATA(
        nmo_behavior_ref_t, &failed_copy.inputs)[0].ref.raw_id);

    nmo_chunk_file_context_t write_context = {
        .runtime_to_file = runtime_to_file,
    };
    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_BEHAVIOR;
    first->chunk_version = NMO_CHUNK_VERSION4;
    first->data_version = 7;
    nmo_chunk_set_file_context(first, &write_context);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    ASSERT_EQ(NMO_OK, nmo_behavior_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);

    nmo_chunk_file_context_t read_context = {
        .file_to_runtime = file_to_runtime,
    };
    nmo_chunk_set_file_context(first, &read_context);
    nmo_behavior_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(1u, loaded.inputs.count);
    const nmo_behavior_ref_t *loaded_refs = NMO_ARRAY_DATA(
        nmo_behavior_ref_t, &loaded.inputs);
    ASSERT_EQ(777u, loaded_refs[0].ref.raw_id);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, loaded_refs[0].ref.id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded_refs[0].ref.state);
    ASSERT_EQ(778u, loaded.target_parameter.raw_id);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, loaded.target_parameter.id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.target_parameter.state);
    ASSERT_EQ(NMO_OBJECT_ID_NONE,
              nmo_behavior_target_parameter_id(&loaded));

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_BEHAVIOR;
    second->chunk_version = NMO_CHUNK_VERSION4;
    second->data_version = 7;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_behavior_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_behavior_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    ASSERT_EQ(1u, reloaded.inputs.count);
    const nmo_behavior_ref_t *reloaded_refs = NMO_ARRAY_DATA(
        nmo_behavior_ref_t, &reloaded.inputs);
    ASSERT_EQ(777u, reloaded_refs[0].ref.raw_id);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, reloaded_refs[0].ref.id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded_refs[0].ref.state);
    ASSERT_EQ(778u, reloaded.target_parameter.raw_id);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, reloaded.target_parameter.id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded.target_parameter.state);
    ASSERT_EQ(NMO_OBJECT_ID_NONE,
              nmo_behavior_target_parameter_id(&reloaded));

    nmo_behavior_state_t large;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(&large, NULL, NULL));
    const size_t large_count = 100001u;
    ASSERT_EQ(NMO_OK, nmo_array_extend(
        &large.inputs, large_count, NULL));
    nmo_chunk_t *large_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(large_chunk);
    large_chunk->class_id = NMO_CID_BEHAVIOR;
    large_chunk->data_version = 7;
    large_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(large_chunk, &write_context);
    ASSERT_EQ(NMO_OK, nmo_behavior_serialize(
        &large, large_chunk, NULL, &serialize_context));
    nmo_chunk_close(large_chunk);
    nmo_chunk_set_file_context(large_chunk, &read_context);
    nmo_behavior_state_t large_loaded;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(
        &large_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_deserialize(
        &large_loaded, large_chunk, NULL, NULL));
    ASSERT_EQ(large_count, large_loaded.inputs.count);

    nmo_behavior_state_t large_subchunks;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(
        &large_subchunks, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_array_extend(
        &large_subchunks.sub_behaviors, large_count, NULL));
    nmo_serialize_context_t subchunk_serialize_context =
        nmo_serialize_context_create(
            arena, NULL, 0, CK_STATESAVE_BEHAVIORSUBBEHAV);
    nmo_chunk_t *large_subchunk_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(large_subchunk_chunk);
    large_subchunk_chunk->class_id = NMO_CID_BEHAVIOR;
    large_subchunk_chunk->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_behavior_serialize(
        &large_subchunks, large_subchunk_chunk, NULL,
        &subchunk_serialize_context));
    nmo_chunk_close(large_subchunk_chunk);
    nmo_behavior_state_t large_subchunks_loaded;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(
        &large_subchunks_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_deserialize(
        &large_subchunks_loaded, large_subchunk_chunk, NULL, NULL));
    ASSERT_EQ(large_count,
              large_subchunks_loaded.sub_behaviors.count);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_BEHAVIOR;
    truncated->chunk_version = NMO_CHUNK_VERSION4;
    truncated->data_version = 7;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_BEHAVIORNEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        truncated, CKBEHAVIOR_TARGETABLE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(truncated, 801));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        truncated, CK_STATESAVE_BEHAVIORINPUTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(truncated, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(truncated, 802));
    nmo_chunk_close(truncated);
    nmo_chunk_set_file_context(truncated, &read_context);

    nmo_behavior_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(&failed, NULL, NULL));
    failed.flags = 0x12345678u;
    failed.owner = nmo_ref_from_raw(901);
    failed.target_parameter = nmo_ref_from_raw(902);
    nmo_behavior_ref_t previous = {
        .ref = nmo_ref_from_raw(903),
        .chunk = NULL,
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(&failed.inputs, &previous));
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_behavior_deserialize(
        &failed, truncated, NULL, NULL));
    ASSERT_EQ(0x12345678u, failed.flags);
    ASSERT_EQ(901u, failed.owner.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, failed.owner.state);
    ASSERT_EQ(902u, failed.target_parameter.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, failed.target_parameter.state);
    ASSERT_EQ(1u, failed.inputs.count);
    ASSERT_EQ(903u, NMO_ARRAY_DATA(
        nmo_behavior_ref_t, &failed.inputs)[0].ref.raw_id);

    nmo_chunk_t *oversized_subchunks = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(oversized_subchunks);
    oversized_subchunks->class_id = NMO_CID_BEHAVIOR;
    oversized_subchunks->chunk_version = NMO_CHUNK_VERSION4;
    oversized_subchunks->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(oversized_subchunks));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        oversized_subchunks, CK_STATESAVE_BEHAVIORSUBBEHAV));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(oversized_subchunks, 100000));
    nmo_chunk_close(oversized_subchunks);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_behavior_deserialize(
        &failed, oversized_subchunks, NULL, NULL));
    ASSERT_EQ(0x12345678u, failed.flags);
    ASSERT_EQ(1u, failed.inputs.count);
    ASSERT_EQ(903u, NMO_ARRAY_DATA(
        nmo_behavior_ref_t, &failed.inputs)[0].ref.raw_id);

    nmo_chunk_t *cross_section_subchunks = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_subchunks);
    cross_section_subchunks->class_id = NMO_CID_BEHAVIOR;
    cross_section_subchunks->chunk_version = NMO_CHUNK_VERSION4;
    cross_section_subchunks->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_subchunks));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_subchunks, CK_STATESAVE_BEHAVIORSUBBEHAV));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_subchunks, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_subchunks, 0x7F123456u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_subchunks, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_subchunks, 0));
    nmo_chunk_close(cross_section_subchunks);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_behavior_deserialize(
        &failed, cross_section_subchunks, NULL, NULL));
    nmo_chunk_parser_state_t *parser =
        (nmo_chunk_parser_state_t *)cross_section_subchunks->parser_state;
    ASSERT_NOT_NULL(parser);
    ASSERT_EQ(parser->prev_identifier_pos + 3u, parser->current_pos);
    ASSERT_EQ(0x12345678u, failed.flags);
    ASSERT_EQ(1u, failed.inputs.count);

    nmo_behavior_vtable.destroy(&failed_copy, NULL, NULL);
    nmo_arena_destroy(copy_arena);
    nmo_behavior_vtable.destroy(&copied, NULL, NULL);
    nmo_behavior_vtable.destroy(&source, NULL, NULL);
    nmo_behavior_vtable.destroy(&loaded, NULL, NULL);
    nmo_behavior_vtable.destroy(&reloaded, NULL, NULL);
    nmo_behavior_vtable.destroy(&failed, NULL, NULL);
    nmo_behavior_vtable.destroy(&large, NULL, NULL);
    nmo_behavior_vtable.destroy(&large_loaded, NULL, NULL);
    nmo_behavior_vtable.destroy(&large_subchunks, NULL, NULL);
    nmo_behavior_vtable.destroy(
        &large_subchunks_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, behavior_owner_requires_beobject_class) {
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
        NULL, 1750u, NMO_CID_SCENEOBJECT);
    nmo_object_t *valid = nmo_object_create(
        NULL, 1751u, NMO_CID_BEOBJECT);
    ASSERT_NOT_NULL(wrong);
    ASSERT_NOT_NULL(valid);
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(
        wrong, CKPGUID_SCENEOBJECT));
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(
        valid, CKPGUID_BEOBJECT));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repository, &wrong));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repository, &valid));

    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 741u, 1750u));
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 742u, 1751u));
    nmo_chunk_file_context_t file_context = {
        .file_to_runtime = file_to_runtime,
        .ref_tokens = nmo_object_repository_ref_tokens(repository),
    };
    nmo_type_runtime_t type_runtime = {.types = types, .ops = NULL};
    nmo_deserialize_context_t context = nmo_deserialize_context_create(
        arena, repository, &type_runtime, NMO_DESER_FLAG_FILE_MODE);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, repository, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    nmo_behavior_state_t source;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(&source, NULL, NULL));
    source.owner = nmo_ref_from_raw(741u);

    nmo_chunk_t *wrong_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(wrong_chunk);
    wrong_chunk->class_id = NMO_CID_BEHAVIOR;
    wrong_chunk->chunk_version = NMO_CHUNK_VERSION4;
    wrong_chunk->data_version = 4;
    wrong_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_behavior_serialize(
        &source, wrong_chunk, NULL, &serialize_context));
    nmo_chunk_close(wrong_chunk);
    nmo_chunk_set_file_context(wrong_chunk, &file_context);

    nmo_behavior_state_t wrong_owner;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(
        &wrong_owner, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_deserialize(
        &wrong_owner, wrong_chunk, NULL, &context));
    ASSERT_EQ(NMO_REF_CLASS_MISMATCH, wrong_owner.owner.state);
    ASSERT_EQ(741u, wrong_owner.owner.raw_id);
    ASSERT_EQ(1750u, wrong_owner.owner.id);

    source.owner = nmo_ref_from_raw(742u);
    nmo_chunk_t *valid_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(valid_chunk);
    valid_chunk->class_id = NMO_CID_BEHAVIOR;
    valid_chunk->chunk_version = NMO_CHUNK_VERSION4;
    valid_chunk->data_version = 4;
    valid_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_behavior_serialize(
        &source, valid_chunk, NULL, &serialize_context));
    nmo_chunk_close(valid_chunk);
    nmo_chunk_set_file_context(valid_chunk, &file_context);

    nmo_behavior_state_t valid_owner;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(
        &valid_owner, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_deserialize(
        &valid_owner, valid_chunk, NULL, &context));
    ASSERT_EQ(NMO_REF_RESOLVED, valid_owner.owner.state);
    ASSERT_EQ(742u, valid_owner.owner.raw_id);
    ASSERT_EQ(1751u, valid_owner.owner.id);

    nmo_behavior_vtable.destroy(&source, NULL, NULL);
    nmo_behavior_vtable.destroy(&wrong_owner, NULL, NULL);
    nmo_behavior_vtable.destroy(&valid_owner, NULL, NULL);
    nmo_object_repository_destroy(repository);
    nmo_type_registry_destroy(types);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, behavior_legacy_file_layout_round_trips) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    nmo_behavior_state_t source;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(&source, NULL, NULL));
    source.flags = CKBEHAVIOR_SCRIPT;
    source.behavior_type = CKBEHAVIORTYPE_SCRIPT;
    source.priority = 17;
    source.compatible_class_id = NMO_CID_3DENTITY;
    source.owner = nmo_ref_from_raw(710);
    source.has_single_activity = true;
    source.single_activity_flags = 0x12345678u;
    nmo_behavior_ref_t sub_behavior = {
        .ref = nmo_ref_from_raw(711),
        .chunk = NULL,
    };
    nmo_behavior_ref_t input = {
        .ref = nmo_ref_from_raw(712),
        .chunk = NULL,
    };
    nmo_behavior_ref_t output = {
        .ref = nmo_ref_from_raw(713),
        .chunk = NULL,
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &source.sub_behaviors, &sub_behavior));
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.inputs, &input));
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.outputs, &output));

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_BEHAVIOR;
    first->data_version = 4;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_behavior_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    size_t newdata_dwords = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        first, CK_STATESAVE_BEHAVIORNEWDATA, &newdata_dwords));
    ASSERT_EQ(8u, newdata_dwords);

    nmo_behavior_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_deserialize(
        &loaded, first, NULL, NULL));
    ASSERT_EQ(source.flags, loaded.flags);
    ASSERT_EQ(source.behavior_type, loaded.behavior_type);
    ASSERT_EQ(source.priority, loaded.priority);
    ASSERT_EQ(source.compatible_class_id, loaded.compatible_class_id);
    ASSERT_EQ(710u, loaded.owner.raw_id);
    ASSERT_EQ(1u, loaded.sub_behaviors.count);
    ASSERT_EQ(711u, NMO_ARRAY_DATA(
        nmo_behavior_ref_t, &loaded.sub_behaviors)[0].ref.raw_id);
    ASSERT_EQ(712u, NMO_ARRAY_DATA(
        nmo_behavior_ref_t, &loaded.inputs)[0].ref.raw_id);
    ASSERT_EQ(713u, NMO_ARRAY_DATA(
        nmo_behavior_ref_t, &loaded.outputs)[0].ref.raw_id);
    ASSERT_TRUE(loaded.has_single_activity);
    ASSERT_EQ(source.single_activity_flags,
              loaded.single_activity_flags);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_BEHAVIOR;
    second->data_version = 4;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_behavior_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_behavior_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_deserialize(
        &reloaded, second, NULL, NULL));
    ASSERT_EQ(710u, reloaded.owner.raw_id);
    ASSERT_EQ(711u, NMO_ARRAY_DATA(
        nmo_behavior_ref_t, &reloaded.sub_behaviors)[0].ref.raw_id);
    ASSERT_EQ(712u, NMO_ARRAY_DATA(
        nmo_behavior_ref_t, &reloaded.inputs)[0].ref.raw_id);
    ASSERT_EQ(713u, NMO_ARRAY_DATA(
        nmo_behavior_ref_t, &reloaded.outputs)[0].ref.raw_id);

    nmo_chunk_t *preserved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(preserved);
    preserved->class_id = NMO_CID_BEHAVIOR;
    preserved->data_version = 4;
    preserved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(preserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(preserved, 0xBEEFBEEFu));
    nmo_chunk_close(preserved);
    loaded.target_parameter = nmo_ref_from_raw(714);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_behavior_serialize(
        &loaded, preserved, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(preserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(preserved));
    uint32_t marker = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(preserved, &marker));
    ASSERT_EQ(0xBEEFBEEFu, marker);
    loaded.target_parameter = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    loaded.has_save_flags = true;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_behavior_serialize(
        &loaded, preserved, NULL, &serialize_context));

    nmo_behavior_state_t block;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(&block, NULL, NULL));
    block.flags = CKBEHAVIOR_BUILDINGBLOCK;
    block.block_guid = (nmo_guid_t){0x12345678u, 0x9ABCDEF0u};
    block.block_version = 0x00010203u;
    block.owner = nmo_ref_from_raw(715);
    nmo_chunk_t *block_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(block_chunk);
    block_chunk->class_id = NMO_CID_BEHAVIOR;
    block_chunk->data_version = 4;
    block_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_behavior_serialize(
        &block, block_chunk, NULL, &serialize_context));
    nmo_chunk_close(block_chunk);
    nmo_behavior_state_t block_loaded;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(
        &block_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_deserialize(
        &block_loaded, block_chunk, NULL, NULL));
    ASSERT_EQ(block.flags, block_loaded.flags);
    ASSERT_TRUE(nmo_guid_equals(block.block_guid, block_loaded.block_guid));
    ASSERT_EQ(block.block_version, block_loaded.block_version);
    ASSERT_EQ(715u, block_loaded.owner.raw_id);

    nmo_behavior_vtable.destroy(&source, NULL, NULL);
    nmo_behavior_vtable.destroy(&loaded, NULL, NULL);
    nmo_behavior_vtable.destroy(&reloaded, NULL, NULL);
    nmo_behavior_vtable.destroy(&block, NULL, NULL);
    nmo_behavior_vtable.destroy(&block_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, behavior_sections_do_not_borrow_following_identifiers) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);

    nmo_chunk_t *modern_header = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(modern_header);
    modern_header->class_id = NMO_CID_BEHAVIOR;
    modern_header->data_version = 7;
    modern_header->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(modern_header));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        modern_header, CK_STATESAVE_BEHAVIORNEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(modern_header, 0u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(modern_header, 0));
    nmo_chunk_close(modern_header);

    nmo_behavior_state_t state;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(&state, NULL, NULL));
    state.priority = 42;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_behavior_deserialize(
        &state, modern_header, NULL, NULL));
    ASSERT_EQ(42, state.priority);

    nmo_chunk_t *modern_sequences = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(modern_sequences);
    modern_sequences->class_id = NMO_CID_BEHAVIOR;
    modern_sequences->data_version = 7;
    modern_sequences->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(modern_sequences));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        modern_sequences, CK_STATESAVE_BEHAVIORNEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(modern_sequences, 0u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        modern_sequences,
        CK_STATESAVE_BEHAVIORINPUTS | CK_STATESAVE_BEHAVIOROUTPUTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        modern_sequences, 1u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        modern_sequences, 701u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(modern_sequences, 0));
    nmo_chunk_close(modern_sequences);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_behavior_deserialize(
        &state, modern_sequences, NULL, NULL));
    ASSERT_EQ(42, state.priority);

    nmo_chunk_t *legacy_header = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_header);
    legacy_header->class_id = NMO_CID_BEHAVIOR;
    legacy_header->data_version = 4;
    legacy_header->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy_header));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_header, CK_STATESAVE_BEHAVIORNEWDATA));
    for (size_t i = 0; i < 7u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy_header, 0u));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(legacy_header, 0));
    nmo_chunk_close(legacy_header);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_behavior_deserialize(
        &state, legacy_header, NULL, NULL));
    ASSERT_EQ(42, state.priority);

    nmo_chunk_t *legacy_scalar = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_scalar);
    legacy_scalar->class_id = NMO_CID_BEHAVIOR;
    legacy_scalar->data_version = 4;
    legacy_scalar->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy_scalar));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_scalar, CK_STATESAVE_BEHAVIORFLAGS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(legacy_scalar, 0));
    nmo_chunk_close(legacy_scalar);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_behavior_deserialize(
        &state, legacy_scalar, NULL, NULL));
    ASSERT_EQ(42, state.priority);

    const uint32_t optional_ids[] = {
        CK_STATESAVE_BEHAVIORINTERFACE,
        CK_STATESAVE_BEHAVIORSINGLEACTIVITY,
    };
    for (size_t case_index = 0;
         case_index < sizeof(optional_ids) / sizeof(optional_ids[0]);
         ++case_index) {
        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_BEHAVIOR;
        chunk->data_version = 7;
        chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            chunk, CK_STATESAVE_BEHAVIORNEWDATA));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0u));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0u));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            chunk, optional_ids[case_index]));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0));
        nmo_chunk_close(chunk);
        ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_behavior_deserialize(
            &state, chunk, NULL, NULL));
        ASSERT_EQ(42, state.priority);
    }

    nmo_chunk_t *null_interface = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(null_interface);
    null_interface->class_id = NMO_CID_BEHAVIOR;
    null_interface->data_version = 7;
    null_interface->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(null_interface));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        null_interface, CK_STATESAVE_BEHAVIORNEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(null_interface, 0u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(null_interface, 0u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        null_interface, CK_STATESAVE_BEHAVIORINTERFACE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(null_interface, 0u));
    nmo_chunk_close(null_interface);
    ASSERT_EQ(NMO_OK, nmo_behavior_deserialize(
        &state, null_interface, NULL, NULL));
    ASSERT_TRUE(state.has_interface);
    ASSERT_NULL(state.interface_chunk);

    nmo_behavior_vtable.destroy(&state, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, behavior_non_file_reads_single_activity) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);

    const uint32_t activity_ids[] = {
        CK_STATESAVE_BEHAVIORSINGLEACTIVITY,
        0x00000004u,
    };
    for (size_t i = 0; i < sizeof(activity_ids) / sizeof(activity_ids[0]); ++i) {
        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_BEHAVIOR;
        chunk->data_version = 7;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            chunk, CK_STATESAVE_BEHAVIORSUBBEHAV));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            chunk, CK_STATESAVE_BEHAVIORLOCALPARAMS));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            chunk, activity_ids[i]));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
            chunk, 0x12345678u + (uint32_t)i));
        nmo_chunk_close(chunk);

        nmo_behavior_state_t state;
        ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(&state, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_behavior_deserialize(
            &state, chunk, NULL, NULL));
        ASSERT_TRUE(state.has_single_activity);
        ASSERT_EQ(0x12345678u + (uint32_t)i,
                  state.single_activity_flags);
        ASSERT_EQ(i == 1u, state.use_legacy_identifiers);
        nmo_behavior_vtable.destroy(&state, NULL, NULL);
    }

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, behavior_serializer_does_not_publish_partial_chunk) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    nmo_behavior_state_t invalid = {0};
    invalid.compatible_class_id = NMO_CID_BEOBJECT;
    invalid.has_save_flags = true;
    invalid.save_flags = CK_STATESAVE_BEHAVIORINPUTS;
    invalid.inputs.count = 1;
    invalid.inputs.element_size = sizeof(nmo_behavior_ref_t);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_BEHAVIOR;
    chunk->chunk_version = NMO_CHUNK_VERSION4;
    chunk->data_version = 7;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0x12345678u));
    nmo_chunk_close(chunk);

    ASSERT_NE(NMO_OK, nmo_behavior_serialize(
        &invalid, chunk, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(chunk));
    uint32_t preserved = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(chunk, &preserved));
    ASSERT_EQ(0x12345678u, preserved);

    uint8_t malformed_entry = 0;
    invalid.inputs.data = &malformed_entry;
    invalid.inputs.element_size = sizeof(malformed_entry);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_behavior_serialize(
        &invalid, chunk, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(chunk));

    invalid.inputs.data = &invalid;
    invalid.inputs.element_size = sizeof(nmo_behavior_ref_t);
    invalid.inputs.count = (size_t)INT32_MAX + 1u;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_behavior_serialize(
        &invalid, chunk, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(chunk));

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, behaviorio_truncation_keeps_previous_state) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_BEHAVIORIO;
    chunk->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        chunk, CK_STATESAVE_BEHAV_IOFLAGS));
    nmo_chunk_close(chunk);

    nmo_behaviorio_state_t state;
    ASSERT_EQ(NMO_OK, nmo_behaviorio_vtable.create(&state, NULL, NULL));
    ASSERT_TRUE(state.has_flags);
    state.base.visibility_flags = 0x12345678u;
    state.old_flags = 0xA5A5A5A5u;
    state.has_flags = true;
    ASSERT_NE(NMO_OK, nmo_behaviorio_deserialize(
        &state, chunk, NULL, NULL));
    ASSERT_EQ(0x12345678u, state.base.visibility_flags);
    ASSERT_EQ(0xA5A5A5A5u, state.old_flags);
    ASSERT_TRUE(state.has_flags);

    nmo_chunk_t *cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section);
    cross_section->class_id = NMO_CID_BEHAVIORIO;
    cross_section->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section, CK_STATESAVE_BEHAV_IOFLAGS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section, 0x11223344u));
    nmo_chunk_close(cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_behaviorio_deserialize(
        &state, cross_section, NULL, NULL));
    ASSERT_EQ(0x12345678u, state.base.visibility_flags);
    ASSERT_EQ(0xA5A5A5A5u, state.old_flags);
    ASSERT_TRUE(state.has_flags);

    nmo_chunk_t *trailing_payload = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_payload);
    trailing_payload->class_id = NMO_CID_BEHAVIORIO;
    trailing_payload->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing_payload));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_payload, CK_STATESAVE_BEHAV_IOFLAGS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        trailing_payload, 0x01020304u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        trailing_payload, 0x05060708u));
    nmo_chunk_close(trailing_payload);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_behaviorio_deserialize(
        &state, trailing_payload, NULL, NULL));
    ASSERT_EQ(0x12345678u, state.base.visibility_flags);
    ASSERT_EQ(0xA5A5A5A5u, state.old_flags);
    ASSERT_TRUE(state.has_flags);

    nmo_behaviorio_vtable.destroy(&state, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, behavior_layout_defaults_preserve_legacy_absence) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);

    nmo_chunk_t *legacy_io = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_io);
    legacy_io->class_id = NMO_CID_BEHAVIORIO;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy_io));
    nmo_chunk_close(legacy_io);

    nmo_behaviorio_state_t io;
    ASSERT_EQ(NMO_OK, nmo_behaviorio_vtable.create(&io, NULL, NULL));
    ASSERT_TRUE(io.has_flags);
    io.old_flags = 0x12345678u;
    ASSERT_EQ(NMO_OK, nmo_behaviorio_deserialize(
        &io, legacy_io, NULL, NULL));
    ASSERT_FALSE(io.has_flags);
    ASSERT_EQ(0u, io.old_flags);
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE, io.base.visibility_flags);

    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_chunk_t *saved_io = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved_io);
    saved_io->class_id = NMO_CID_BEHAVIORIO;
    saved_io->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_behaviorio_serialize(
        &io, saved_io, NULL, &serialize_context));
    nmo_chunk_close(saved_io);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        saved_io, CK_STATESAVE_BEHAV_IOFLAGS));

    nmo_chunk_t *legacy_link = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_link);
    legacy_link->class_id = NMO_CID_BEHAVIORLINK;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy_link));
    nmo_chunk_close(legacy_link);

    nmo_behaviorlink_state_t link;
    ASSERT_EQ(NMO_OK, nmo_behaviorlink_vtable.create(&link, NULL, NULL));
    ASSERT_TRUE(link.has_format);
    ASSERT_TRUE(link.use_new_format);
    link.activation_delay = 7;
    link.initial_activation_delay = 8;
    link.in_io = nmo_ref_from_raw(501);
    link.out_io = nmo_ref_from_raw(502);
    ASSERT_EQ(NMO_OK, nmo_behaviorlink_deserialize(
        &link, legacy_link, NULL, NULL));
    ASSERT_FALSE(link.has_format);
    ASSERT_FALSE(link.use_new_format);
    ASSERT_EQ(1, link.activation_delay);
    ASSERT_EQ(1, link.initial_activation_delay);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_ref_serialized_id(&link.in_io));
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_ref_serialized_id(&link.out_io));
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE, link.base.visibility_flags);

    nmo_chunk_t *saved_empty_link = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved_empty_link);
    saved_empty_link->class_id = NMO_CID_BEHAVIORLINK;
    saved_empty_link->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_behaviorlink_serialize(
        &link, saved_empty_link, NULL, &serialize_context));
    nmo_chunk_close(saved_empty_link);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        saved_empty_link, CK_STATESAVE_BEHAV_LINK_NEWDATA));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        saved_empty_link, CK_STATESAVE_BEHAV_LINK_CURDELAY));

    io.old_flags = 1u;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_behaviorio_serialize(
        &io, saved_io, NULL, &serialize_context));
    io.old_flags = 0u;
    link.activation_delay = 2;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_behaviorlink_serialize(
        &link, saved_empty_link, NULL, &serialize_context));
    link.activation_delay = 1;
    link.has_format = true;
    link.use_new_format = false;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_behaviorlink_serialize(
        &link, saved_empty_link, NULL, &serialize_context));
    link.has_format = false;

    nmo_chunk_t *legacy_sections = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_sections);
    legacy_sections->class_id = NMO_CID_BEHAVIORLINK;
    legacy_sections->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy_sections));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_sections, CK_STATESAVE_BEHAV_LINK_CURDELAY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(legacy_sections, 4));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_sections, CK_STATESAVE_BEHAV_LINK_IOS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        legacy_sections, 501));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        legacy_sections, 502));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_sections, CK_STATESAVE_BEHAV_LINK_DELAY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(legacy_sections, 9));
    nmo_chunk_close(legacy_sections);

    nmo_behaviorlink_state_t legacy_state;
    ASSERT_EQ(NMO_OK, nmo_behaviorlink_vtable.create(
        &legacy_state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_behaviorlink_deserialize(
        &legacy_state, legacy_sections, NULL, NULL));
    ASSERT_TRUE(legacy_state.has_format);
    ASSERT_FALSE(legacy_state.use_new_format);
    ASSERT_TRUE(legacy_state.has_legacy_curdelay);
    ASSERT_TRUE(legacy_state.has_legacy_ios);
    ASSERT_TRUE(legacy_state.has_legacy_delay);

    nmo_chunk_t *saved_legacy_link = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved_legacy_link);
    saved_legacy_link->class_id = NMO_CID_BEHAVIORLINK;
    saved_legacy_link->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_behaviorlink_serialize(
        &legacy_state, saved_legacy_link, NULL, &serialize_context));
    nmo_chunk_close(saved_legacy_link);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        saved_legacy_link, CK_STATESAVE_BEHAV_LINK_NEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        saved_legacy_link, CK_STATESAVE_BEHAV_LINK_CURDELAY));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        saved_legacy_link, CK_STATESAVE_BEHAV_LINK_IOS));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        saved_legacy_link, CK_STATESAVE_BEHAV_LINK_DELAY));

    nmo_behaviorio_state_t io_copy;
    nmo_behaviorlink_state_t link_copy;
    ASSERT_EQ(NMO_OK, nmo_behaviorio_vtable.create(
        &io_copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_behaviorlink_vtable.create(
        &link_copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_behaviorio_vtable.copy(
        &io, &io_copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_behaviorlink_vtable.copy(
        &legacy_state, &link_copy, NULL, NULL));
    ASSERT_TRUE(nmo_behaviorio_vtable.equals(&io, &io_copy));
    ASSERT_TRUE(nmo_behaviorlink_vtable.equals(&legacy_state, &link_copy));
    ASSERT_EQ(nmo_behaviorio_vtable.hash(&io),
              nmo_behaviorio_vtable.hash(&io_copy));
    ASSERT_EQ(nmo_behaviorlink_vtable.hash(&legacy_state),
              nmo_behaviorlink_vtable.hash(&link_copy));

    nmo_behaviorlink_vtable.destroy(&link_copy, NULL, NULL);
    nmo_behaviorio_vtable.destroy(&io_copy, NULL, NULL);
    nmo_behaviorlink_vtable.destroy(&legacy_state, NULL, NULL);
    nmo_behaviorlink_vtable.destroy(&link, NULL, NULL);
    nmo_behaviorio_vtable.destroy(&io, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, behaviorlink_refs_round_trip_and_failure_is_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_NOT_NULL(runtime_to_file);

    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_chunk_file_context_t write_context = {
        .runtime_to_file = runtime_to_file,
    };
    nmo_chunk_file_context_t read_context = {
        .file_to_runtime = file_to_runtime,
    };

    nmo_behaviorlink_state_t source;
    ASSERT_EQ(NMO_OK, nmo_behaviorlink_vtable.create(&source, NULL, NULL));
    source.activation_delay = 3;
    source.initial_activation_delay = 7;
    source.in_io = nmo_ref_from_raw(777);
    source.out_io = nmo_ref_from_raw(778);

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_BEHAVIORLINK;
    first->data_version = 8;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_behaviorlink_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_behaviorlink_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_behaviorlink_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_behaviorlink_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(3, loaded.activation_delay);
    ASSERT_EQ(7, loaded.initial_activation_delay);
    ASSERT_EQ(777u, loaded.in_io.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.in_io.state);
    ASSERT_EQ(778u, loaded.out_io.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.out_io.state);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_BEHAVIORLINK;
    second->data_version = 8;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_behaviorlink_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_behaviorlink_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_behaviorlink_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_behaviorlink_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    ASSERT_EQ(777u, reloaded.in_io.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded.in_io.state);
    ASSERT_EQ(778u, reloaded.out_io.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded.out_io.state);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_BEHAVIORLINK;
    truncated->data_version = 8;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_BEHAV_LINK_NEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated, 0x00090005u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(truncated, 900));
    nmo_chunk_close(truncated);
    nmo_chunk_set_file_context(truncated, &read_context);

    nmo_behaviorlink_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_behaviorlink_vtable.create(&failed, NULL, NULL));
    failed.base.visibility_flags = NMO_CKOBJECT_HIERARCHICAL;
    failed.activation_delay = 11;
    failed.initial_activation_delay = 12;
    failed.in_io = nmo_ref_from_raw(901);
    failed.out_io = nmo_ref_from_raw(902);
    ASSERT_NE(NMO_OK, nmo_behaviorlink_deserialize(
        &failed, truncated, NULL, &deserialize_context));
    ASSERT_EQ(11, failed.activation_delay);
    ASSERT_EQ(12, failed.initial_activation_delay);
    ASSERT_EQ(901u, failed.in_io.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, failed.in_io.state);
    ASSERT_EQ(902u, failed.out_io.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, failed.out_io.state);
    ASSERT_EQ(NMO_CKOBJECT_HIERARCHICAL, failed.base.visibility_flags);

    nmo_chunk_t *new_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(new_cross_section);
    new_cross_section->class_id = NMO_CID_BEHAVIORLINK;
    new_cross_section->data_version = 8;
    new_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(new_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        new_cross_section, CK_STATESAVE_BEHAV_LINK_NEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        new_cross_section, 0x00090005u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        new_cross_section, 900));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        new_cross_section, 0x11223344u));
    nmo_chunk_close(new_cross_section);
    nmo_chunk_set_file_context(new_cross_section, &read_context);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_behaviorlink_deserialize(
        &failed, new_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(11, failed.activation_delay);
    ASSERT_EQ(12, failed.initial_activation_delay);
    ASSERT_EQ(901u, failed.in_io.raw_id);
    ASSERT_EQ(902u, failed.out_io.raw_id);

    nmo_chunk_t *legacy_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_cross_section);
    legacy_cross_section->class_id = NMO_CID_BEHAVIORLINK;
    legacy_cross_section->data_version = 8;
    legacy_cross_section->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_cross_section, CK_STATESAVE_BEHAV_LINK_IOS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        legacy_cross_section, 900));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_cross_section, 0x11223344u));
    nmo_chunk_close(legacy_cross_section);
    nmo_chunk_set_file_context(legacy_cross_section, &read_context);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_behaviorlink_deserialize(
        &failed, legacy_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(11, failed.activation_delay);
    ASSERT_EQ(12, failed.initial_activation_delay);
    ASSERT_EQ(901u, failed.in_io.raw_id);
    ASSERT_EQ(902u, failed.out_io.raw_id);

    nmo_chunk_t *new_trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(new_trailing);
    new_trailing->class_id = NMO_CID_BEHAVIORLINK;
    new_trailing->data_version = 8;
    new_trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(new_trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        new_trailing, CK_STATESAVE_BEHAV_LINK_NEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(new_trailing, 0x00090005u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(new_trailing, 900));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(new_trailing, 901));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(new_trailing, 0x12345678u));
    nmo_chunk_close(new_trailing);
    nmo_chunk_set_file_context(new_trailing, &read_context);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_behaviorlink_deserialize(
        &failed, new_trailing, NULL, &deserialize_context));

    nmo_chunk_t *curdelay_trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(curdelay_trailing);
    curdelay_trailing->class_id = NMO_CID_BEHAVIORLINK;
    curdelay_trailing->data_version = 8;
    curdelay_trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(curdelay_trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        curdelay_trailing, CK_STATESAVE_BEHAV_LINK_CURDELAY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(curdelay_trailing, 5));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(curdelay_trailing, 0x12345678u));
    nmo_chunk_close(curdelay_trailing);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_behaviorlink_deserialize(
        &failed, curdelay_trailing, NULL, &deserialize_context));

    nmo_chunk_t *ios_trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(ios_trailing);
    ios_trailing->class_id = NMO_CID_BEHAVIORLINK;
    ios_trailing->data_version = 8;
    ios_trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(ios_trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        ios_trailing, CK_STATESAVE_BEHAV_LINK_IOS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(ios_trailing, 900));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(ios_trailing, 901));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(ios_trailing, 0x12345678u));
    nmo_chunk_close(ios_trailing);
    nmo_chunk_set_file_context(ios_trailing, &read_context);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_behaviorlink_deserialize(
        &failed, ios_trailing, NULL, &deserialize_context));

    nmo_chunk_t *delay_trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(delay_trailing);
    delay_trailing->class_id = NMO_CID_BEHAVIORLINK;
    delay_trailing->data_version = 8;
    delay_trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(delay_trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        delay_trailing, CK_STATESAVE_BEHAV_LINK_DELAY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(delay_trailing, 9));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(delay_trailing, 0x12345678u));
    nmo_chunk_close(delay_trailing);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_behaviorlink_deserialize(
        &failed, delay_trailing, NULL, &deserialize_context));
    ASSERT_EQ(11, failed.activation_delay);
    ASSERT_EQ(12, failed.initial_activation_delay);
    ASSERT_EQ(901u, failed.in_io.raw_id);
    ASSERT_EQ(902u, failed.out_io.raw_id);

    nmo_behaviorlink_state_t invalid;
    ASSERT_EQ(NMO_OK, nmo_behaviorlink_vtable.create(&invalid, NULL, NULL));
    invalid.in_io = nmo_ref_from_raw(903);
    invalid.out_io = nmo_ref_from_id(999);
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_BEHAVIORLINK;
    target->data_version = 8;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_behaviorlink_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_behaviorlink_vtable.destroy(&source, NULL, NULL);
    nmo_behaviorlink_vtable.destroy(&loaded, NULL, NULL);
    nmo_behaviorlink_vtable.destroy(&reloaded, NULL, NULL);
    nmo_behaviorlink_vtable.destroy(&failed, NULL, NULL);
    nmo_behaviorlink_vtable.destroy(&invalid, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, serialized_behavior_owns_its_remapped_interface)
{
    nmo_arena_t *output = nmo_arena_create(NULL, 4096);
    nmo_arena_t *scratch = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(output);
    ASSERT_NOT_NULL(scratch);
    nmo_id_remap_t *map = nmo_id_remap_create(output);
    ASSERT_NOT_NULL(map);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(map, 19u, 0u));
    const nmo_chunk_file_context_t file = {.runtime_to_file = map};
    nmo_behavior_state_t state;
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(&state, NULL, NULL));
    state.interface_chunk = nmo_chunk_create(output);
    ASSERT_NOT_NULL(state.interface_chunk);
    state.interface_ids_are_runtime = true;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(state.interface_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(state.interface_chunk, 19u));
    nmo_chunk_close(state.interface_chunk);
    nmo_chunk_t *chunk = nmo_chunk_create(output);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_BEHAVIOR;
    chunk->data_version = 7;
    nmo_chunk_set_file_context(chunk, &file);
    nmo_serialize_context_t ctx = nmo_serialize_context_create_with_scratch(
        output, scratch, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    ASSERT_EQ(NMO_OK, nmo_behavior_serialize(&state, chunk, NULL, &ctx));
    nmo_chunk_t *child = nmo_chunk_get_sub_chunk(chunk, 0);
    ASSERT_NOT_NULL(child);
    ASSERT_EQ(output, child->arena);
    ASSERT_NE(state.interface_chunk, child);
    ASSERT_EQ(1u, state.interface_chunk->ids.count);
    ASSERT_EQ(0u, child->ids.count);
    ASSERT_EQ(&file, child->file_context);
    ASSERT_EQ(1u, child->data.count);
    ASSERT_EQ(0u, NMO_ARENA_ARRAY_DATA(uint32_t, &child->data)[0]);
    nmo_behavior_vtable.destroy(&state, NULL, NULL);
    nmo_arena_destroy(scratch);
    nmo_arena_destroy(output);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, serialized_behavior_owns_its_remapped_interface);
    REGISTER_TEST(chunk_id_remap, behavior_unresolved_ref_round_trips_raw_id);
    REGISTER_TEST(chunk_id_remap, behavior_owner_requires_beobject_class);
    REGISTER_TEST(chunk_id_remap, behavior_legacy_file_layout_round_trips);
    REGISTER_TEST(chunk_id_remap, behavior_sections_do_not_borrow_following_identifiers);
    REGISTER_TEST(chunk_id_remap, behavior_non_file_reads_single_activity);
    REGISTER_TEST(chunk_id_remap, behavior_serializer_does_not_publish_partial_chunk);
    REGISTER_TEST(chunk_id_remap, behaviorio_truncation_keeps_previous_state);
    REGISTER_TEST(chunk_id_remap, behavior_layout_defaults_preserve_legacy_absence);
    REGISTER_TEST(chunk_id_remap, behaviorlink_refs_round_trip_and_failure_is_atomic);
TEST_MAIN_END()
