#include "schema_test_helpers.h"

TEST(chunk_id_remap, level_refs_round_trip_and_failure_is_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_NOT_NULL(runtime_to_file);
    nmo_chunk_file_context_t read_context = {
        .file_to_runtime = file_to_runtime,
    };
    nmo_chunk_file_context_t write_context = {
        .runtime_to_file = runtime_to_file,
    };
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_level_state_t source;
    ASSERT_EQ(NMO_OK, nmo_level_vtable.create(&source, NULL, NULL));

    nmo_chunk_t *inactive_only = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(inactive_only);
    inactive_only->class_id = NMO_CID_LEVEL;
    inactive_only->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(inactive_only));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        inactive_only, CK_STATESAVE_LEVELINACTIVEMAN));
    nmo_chunk_close(inactive_only);
    nmo_level_state_t inactive_only_state;
    ASSERT_EQ(NMO_OK, nmo_level_vtable.create(
        &inactive_only_state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_level_deserialize(
        &inactive_only_state, inactive_only, NULL,
        &deserialize_context));
    ASSERT_EQ(1u, inactive_only_state.has_inactive_manager_section);
    ASSERT_EQ(0u, inactive_only_state.has_duplicate_manager_section);
    nmo_chunk_t *inactive_only_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(inactive_only_saved);
    inactive_only_saved->class_id = NMO_CID_LEVEL;
    inactive_only_saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_level_serialize(
        &inactive_only_state, inactive_only_saved, NULL,
        &serialize_context));
    nmo_chunk_close(inactive_only_saved);
    size_t inactive_dwords = 1u;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        inactive_only_saved, CK_STATESAVE_LEVELINACTIVEMAN,
        &inactive_dwords));
    ASSERT_EQ(0u, inactive_dwords);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        inactive_only_saved, CK_STATESAVE_LEVELDUPLICATEMAN));

    nmo_ref_t legacy_a = nmo_ref_from_raw(907);
    nmo_ref_t legacy_b = nmo_ref_from_raw(908);
    nmo_ref_t legacy_pointer = nmo_ref_from_raw(909);
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &source.legacy_object_ids, &legacy_a));
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &source.legacy_object_ids, &legacy_b));
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &source.legacy_pointer_ids, &legacy_pointer));
    nmo_ref_t scene_a = nmo_ref_from_raw(911);
    nmo_ref_t scene_b = nmo_ref_from_raw(912);
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.scene_ids, &scene_a));
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.scene_ids, &scene_b));
    source.current_scene = nmo_ref_from_raw(913);
    source.level_scene = nmo_ref_from_raw(914);

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_LEVEL;
    first->chunk_version = NMO_CHUNK_VERSION4;
    first->data_version = 7;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_level_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_level_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_level_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_level_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(2u, loaded.legacy_object_ids.count);
    ASSERT_EQ(1u, loaded.legacy_pointer_ids.count);
    const nmo_ref_t *loaded_legacy = NMO_ARRAY_DATA(
        nmo_ref_t, &loaded.legacy_object_ids);
    const nmo_ref_t *loaded_legacy_pointers = NMO_ARRAY_DATA(
        nmo_ref_t, &loaded.legacy_pointer_ids);
    ASSERT_EQ(907u, loaded_legacy[0].raw_id);
    ASSERT_EQ(908u, loaded_legacy[1].raw_id);
    ASSERT_EQ(909u, loaded_legacy_pointers[0].raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded_legacy[0].state);
    ASSERT_EQ(2u, loaded.scene_ids.count);
    const nmo_ref_t *loaded_scenes = NMO_ARRAY_DATA(
        nmo_ref_t, &loaded.scene_ids);
    ASSERT_EQ(911u, loaded_scenes[0].raw_id);
    ASSERT_EQ(912u, loaded_scenes[1].raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded_scenes[0].state);
    ASSERT_EQ(913u, loaded.current_scene.raw_id);
    ASSERT_EQ(914u, loaded.level_scene.raw_id);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_LEVEL;
    second->chunk_version = NMO_CHUNK_VERSION4;
    second->data_version = 7;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_level_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_level_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_level_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_level_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    const nmo_ref_t *reloaded_legacy = NMO_ARRAY_DATA(
        nmo_ref_t, &reloaded.legacy_object_ids);
    const nmo_ref_t *reloaded_legacy_pointers = NMO_ARRAY_DATA(
        nmo_ref_t, &reloaded.legacy_pointer_ids);
    ASSERT_EQ(907u, reloaded_legacy[0].raw_id);
    ASSERT_EQ(908u, reloaded_legacy[1].raw_id);
    ASSERT_EQ(909u, reloaded_legacy_pointers[0].raw_id);
    const nmo_ref_t *reloaded_scenes = NMO_ARRAY_DATA(
        nmo_ref_t, &reloaded.scene_ids);
    ASSERT_EQ(911u, reloaded_scenes[0].raw_id);
    ASSERT_EQ(912u, reloaded_scenes[1].raw_id);
    ASSERT_EQ(913u, reloaded.current_scene.raw_id);
    ASSERT_EQ(914u, reloaded.level_scene.raw_id);

    nmo_level_state_t copied;
    nmo_type_descriptor_t level_type = {
        .size = sizeof(nmo_level_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_level_vtable.create(&copied, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_level_vtable.copy(
        &reloaded, &copied, &level_type, arena));
    ASSERT_NE(reloaded.legacy_object_ids.data,
              copied.legacy_object_ids.data);
    ASSERT_NE(reloaded.legacy_pointer_ids.data,
              copied.legacy_pointer_ids.data);
    ASSERT_NE(reloaded.scene_ids.data, copied.scene_ids.data);
    ASSERT_TRUE(nmo_level_vtable.equals(&reloaded, &copied));
    ASSERT_EQ(nmo_level_vtable.hash(&reloaded),
              nmo_level_vtable.hash(&copied));

    nmo_level_state_t copy_failed;
    ASSERT_EQ(NMO_OK, nmo_level_vtable.create(
        &copy_failed, NULL, NULL));
    copy_failed.base.priority = 77;
    copy_failed.current_scene = nmo_ref_from_raw(921);
    nmo_ref_t copy_old_scene = nmo_ref_from_raw(922);
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &copy_failed.scene_ids, &copy_old_scene));
    void *copy_old_scenes = copy_failed.scene_ids.data;
    nmo_allocator_t source_allocator = reloaded.scene_ids.allocator;
    reloaded.scene_ids.allocator = nmo_allocator_custom(
        beobject_fail_alloc, beobject_fail_free, NULL);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_level_vtable.copy(
        &reloaded, &copy_failed, &level_type, arena));
    reloaded.scene_ids.allocator = source_allocator;
    ASSERT_EQ(77, copy_failed.base.priority);
    ASSERT_EQ(921u, copy_failed.current_scene.raw_id);
    ASSERT_EQ(copy_old_scenes, copy_failed.scene_ids.data);
    ASSERT_EQ(1u, copy_failed.scene_ids.count);
    ASSERT_EQ(922u, NMO_ARRAY_DATA(
        nmo_ref_t, &copy_failed.scene_ids)[0].raw_id);

    nmo_chunk_t *truncated_scenes = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated_scenes);
    truncated_scenes->class_id = NMO_CID_LEVEL;
    truncated_scenes->data_version = 7;
    truncated_scenes->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated_scenes));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated_scenes, CK_STATESAVE_LEVELDEFAULTDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        truncated_scenes, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        truncated_scenes, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated_scenes, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_item(
        truncated_scenes, 915));
    nmo_chunk_close(truncated_scenes);

    nmo_level_state_t failed_scenes;
    ASSERT_EQ(NMO_OK, nmo_level_vtable.create(&failed_scenes, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &failed_scenes.base.scripts, 899));
    nmo_ref_t old_scene = nmo_ref_from_raw(917);
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &failed_scenes.scene_ids, &old_scene));
    ASSERT_NE(NMO_OK, nmo_level_deserialize(
        &failed_scenes, truncated_scenes, NULL, &deserialize_context));
    ASSERT_EQ(1u, failed_scenes.scene_ids.count);
    ASSERT_EQ(917u, NMO_ARRAY_DATA(
        nmo_ref_t, &failed_scenes.scene_ids)[0].raw_id);
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &failed_scenes.base.scripts, 0));

    nmo_level_state_t failed_legacy_alloc;
    ASSERT_EQ(NMO_OK, nmo_level_vtable.create(
        &failed_legacy_alloc, NULL, NULL));
    failed_legacy_alloc.base.priority = 71;
    nmo_ref_t old_alloc_scene = nmo_ref_from_raw(923);
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &failed_legacy_alloc.scene_ids, &old_alloc_scene));
    failed_legacy_alloc.legacy_object_ids.allocator =
        nmo_allocator_custom(beobject_fail_alloc, beobject_fail_free, NULL);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_level_deserialize(
        &failed_legacy_alloc, first, NULL, &deserialize_context));
    ASSERT_EQ(71, failed_legacy_alloc.base.priority);
    ASSERT_EQ(0u, failed_legacy_alloc.legacy_object_ids.count);
    ASSERT_EQ(1u, failed_legacy_alloc.scene_ids.count);
    ASSERT_EQ(923u, NMO_ARRAY_DATA(
        nmo_ref_t, &failed_legacy_alloc.scene_ids)[0].raw_id);

    nmo_chunk_t *cross_section_scenes = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_scenes);
    cross_section_scenes->class_id = NMO_CID_LEVEL;
    cross_section_scenes->data_version = 7;
    cross_section_scenes->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_scenes));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_scenes, CK_STATESAVE_LEVELDEFAULTDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        cross_section_scenes, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        cross_section_scenes, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        cross_section_scenes, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_scenes, 0x7F123456u));
    nmo_chunk_close(cross_section_scenes);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_level_deserialize(
        &failed_scenes, cross_section_scenes, NULL, &deserialize_context));
    nmo_chunk_parser_state_t *parser =
        (nmo_chunk_parser_state_t *)cross_section_scenes->parser_state;
    ASSERT_NOT_NULL(parser);
    ASSERT_EQ(parser->prev_identifier_pos + 5u, parser->current_pos);
    ASSERT_EQ(1u, failed_scenes.scene_ids.count);
    ASSERT_EQ(917u, NMO_ARRAY_DATA(
        nmo_ref_t, &failed_scenes.scene_ids)[0].raw_id);
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &failed_scenes.base.scripts, 0));

    nmo_chunk_t *missing_scene_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_scene_count);
    missing_scene_count->class_id = NMO_CID_LEVEL;
    missing_scene_count->data_version = 7;
    missing_scene_count->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_scene_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_scene_count, CK_STATESAVE_LEVELDEFAULTDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        missing_scene_count, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        missing_scene_count, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_scene_count, 0));
    nmo_chunk_close(missing_scene_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_level_deserialize(
        &failed_scenes, missing_scene_count, NULL, &deserialize_context));
    ASSERT_EQ(1u, failed_scenes.scene_ids.count);
    ASSERT_EQ(917u, NMO_ARRAY_DATA(
        nmo_ref_t, &failed_scenes.scene_ids)[0].raw_id);
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &failed_scenes.base.scripts, 0));

    const nmo_guid_t old_inactive_guid = {
        0x12345678u, 0x90ABCDEFu,
    };
    const char *old_duplicate_name = "old-manager";
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &failed_scenes.inactive_manager_guids, &old_inactive_guid));
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &failed_scenes.duplicate_manager_names, &old_duplicate_name));
    void *old_inactive_guids = failed_scenes.inactive_manager_guids.data;
    void *old_duplicate_names = failed_scenes.duplicate_manager_names.data;

    nmo_chunk_t *unterminated_manager_names = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(unterminated_manager_names);
    unterminated_manager_names->class_id = NMO_CID_LEVEL;
    unterminated_manager_names->data_version = 7;
    unterminated_manager_names->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(unterminated_manager_names));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        unterminated_manager_names, CK_STATESAVE_LEVELINACTIVEMAN));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        unterminated_manager_names, CK_STATESAVE_LEVELDUPLICATEMAN));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(
        unterminated_manager_names, "duplicate-manager"));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        unterminated_manager_names, 0u));
    nmo_chunk_close(unterminated_manager_names);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_level_deserialize(
        &failed_scenes, unterminated_manager_names, NULL,
        &deserialize_context));
    ASSERT_EQ(old_inactive_guids, failed_scenes.inactive_manager_guids.data);
    ASSERT_EQ(old_duplicate_names, failed_scenes.duplicate_manager_names.data);
    ASSERT_EQ(1u, failed_scenes.inactive_manager_guids.count);
    ASSERT_EQ(1u, failed_scenes.duplicate_manager_names.count);
    ASSERT_STR_EQ("old-manager", NMO_ARRAY_DATA(
        const char *, &failed_scenes.duplicate_manager_names)[0]);

    nmo_chunk_t *trailing_manager_names = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_manager_names);
    trailing_manager_names->class_id = NMO_CID_LEVEL;
    trailing_manager_names->data_version = 7;
    trailing_manager_names->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing_manager_names));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_manager_names, CK_STATESAVE_LEVELINACTIVEMAN));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_manager_names, CK_STATESAVE_LEVELDUPLICATEMAN));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(
        trailing_manager_names, "duplicate-manager"));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(trailing_manager_names, NULL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        trailing_manager_names, 0x12345678u));
    nmo_chunk_close(trailing_manager_names);
    ASSERT_EQ(NMO_OK, nmo_level_deserialize(
        &failed_scenes, trailing_manager_names, NULL, &deserialize_context));
    ASSERT_EQ(1u, failed_scenes.has_inactive_manager_section);
    ASSERT_EQ(1u, failed_scenes.has_duplicate_manager_section);
    ASSERT_EQ(0u, failed_scenes.inactive_manager_guids.count);
    ASSERT_EQ(1u, failed_scenes.duplicate_manager_names.count);
    ASSERT_STR_EQ("duplicate-manager", NMO_ARRAY_DATA(
        const char *, &failed_scenes.duplicate_manager_names)[0]);
    ASSERT_EQ(sizeof(uint32_t), failed_scenes.duplicate_manager_tail_size);
    uint32_t manager_tail = 0;
    memcpy(&manager_tail, failed_scenes.duplicate_manager_tail,
           sizeof(manager_tail));
    ASSERT_EQ(0x12345678u, manager_tail);

    nmo_chunk_t *trailing_manager_names_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_manager_names_saved);
    trailing_manager_names_saved->class_id = NMO_CID_LEVEL;
    trailing_manager_names_saved->data_version = 7;
    trailing_manager_names_saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_level_serialize(
        &failed_scenes, trailing_manager_names_saved, NULL,
        &serialize_context));
    nmo_chunk_close(trailing_manager_names_saved);

    nmo_level_state_t trailing_manager_names_reloaded;
    ASSERT_EQ(NMO_OK, nmo_level_vtable.create(
        &trailing_manager_names_reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_level_deserialize(
        &trailing_manager_names_reloaded, trailing_manager_names_saved,
        NULL, &deserialize_context));
    ASSERT_EQ(1u,
              trailing_manager_names_reloaded.duplicate_manager_names.count);
    ASSERT_STR_EQ("duplicate-manager", NMO_ARRAY_DATA(
        const char *,
        &trailing_manager_names_reloaded.duplicate_manager_names)[0]);
    ASSERT_EQ(sizeof(uint32_t),
              trailing_manager_names_reloaded.duplicate_manager_tail_size);
    manager_tail = 0;
    memcpy(&manager_tail,
           trailing_manager_names_reloaded.duplicate_manager_tail,
           sizeof(manager_tail));
    ASSERT_EQ(0x12345678u, manager_tail);

    nmo_level_state_t trailing_manager_names_copy;
    ASSERT_EQ(NMO_OK, nmo_level_vtable.create(
        &trailing_manager_names_copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_level_vtable.copy(
        &trailing_manager_names_reloaded, &trailing_manager_names_copy,
        &level_type, arena));
    ASSERT_NE(trailing_manager_names_reloaded.duplicate_manager_tail,
              trailing_manager_names_copy.duplicate_manager_tail);
    ASSERT_EQ(sizeof(uint32_t),
              trailing_manager_names_copy.duplicate_manager_tail_size);
    manager_tail = 0;
    memcpy(&manager_tail, trailing_manager_names_copy.duplicate_manager_tail,
           sizeof(manager_tail));
    ASSERT_EQ(0x12345678u, manager_tail);
    ASSERT_TRUE(nmo_level_vtable.equals(
        &trailing_manager_names_reloaded, &trailing_manager_names_copy));
    ASSERT_EQ(nmo_level_vtable.hash(&trailing_manager_names_reloaded),
              nmo_level_vtable.hash(&trailing_manager_names_copy));

    nmo_chunk_t *truncated_scalars = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated_scalars);
    truncated_scalars->class_id = NMO_CID_LEVEL;
    truncated_scalars->data_version = 7;
    truncated_scalars->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated_scalars));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated_scalars, CK_STATESAVE_LEVELSCENE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(truncated_scalars, 916));
    nmo_chunk_close(truncated_scalars);

    nmo_level_state_t failed_scalars;
    ASSERT_EQ(NMO_OK, nmo_level_vtable.create(&failed_scalars, NULL, NULL));
    failed_scalars.current_scene = nmo_ref_from_raw(918);
    failed_scalars.level_scene = nmo_ref_from_raw(919);
    ASSERT_NE(NMO_OK, nmo_level_deserialize(
        &failed_scalars, truncated_scalars, NULL, &deserialize_context));
    ASSERT_EQ(918u, failed_scalars.current_scene.raw_id);
    ASSERT_EQ(919u, failed_scalars.level_scene.raw_id);
    ASSERT_NULL(failed_scalars.level_scene_chunk);

    nmo_chunk_t *missing_level_scene_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_level_scene_chunk);
    missing_level_scene_chunk->class_id = NMO_CID_LEVEL;
    missing_level_scene_chunk->data_version = 7;
    missing_level_scene_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_level_scene_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_level_scene_chunk, CK_STATESAVE_LEVELSCENE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(
        missing_level_scene_chunk, 916));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(
        missing_level_scene_chunk, 917));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_level_scene_chunk, 0));
    nmo_chunk_close(missing_level_scene_chunk);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_level_deserialize(
        &failed_scalars, missing_level_scene_chunk, NULL,
        &deserialize_context));
    ASSERT_EQ(918u, failed_scalars.current_scene.raw_id);
    ASSERT_EQ(919u, failed_scalars.level_scene.raw_id);
    ASSERT_NULL(failed_scalars.level_scene_chunk);

    nmo_chunk_t *trailing_level_scene = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_level_scene);
    trailing_level_scene->class_id = NMO_CID_LEVEL;
    trailing_level_scene->data_version = 7;
    trailing_level_scene->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing_level_scene));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_level_scene, CK_STATESAVE_LEVELSCENE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(trailing_level_scene, 916));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(trailing_level_scene, 917));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk(trailing_level_scene, NULL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        trailing_level_scene, 0x12345678u));
    nmo_chunk_close(trailing_level_scene);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_level_deserialize(
        &failed_scalars, trailing_level_scene, NULL, &deserialize_context));
    ASSERT_EQ(918u, failed_scalars.current_scene.raw_id);
    ASSERT_EQ(919u, failed_scalars.level_scene.raw_id);
    ASSERT_NULL(failed_scalars.level_scene_chunk);

    nmo_level_state_t invalid;
    ASSERT_EQ(NMO_OK, nmo_level_vtable.create(&invalid, NULL, NULL));
    nmo_ref_t valid_scene = nmo_ref_from_raw(920);
    nmo_ref_t invalid_scene = nmo_ref_from_id(999);
    ASSERT_EQ(NMO_OK, nmo_array_append(&invalid.scene_ids, &valid_scene));
    ASSERT_EQ(NMO_OK, nmo_array_append(&invalid.scene_ids, &invalid_scene));
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_LEVEL;
    target->data_version = 7;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_level_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_level_vtable.validate(
        NULL, NULL, NULL));
    const char *missing_manager_name = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &invalid.duplicate_manager_names, &missing_manager_name));
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_level_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));

    invalid.duplicate_manager_names.count = 0;
    size_t invalid_scene_count = invalid.scene_ids.count;
    invalid.scene_ids.count = (size_t)INT32_MAX + 1u;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_level_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    invalid.scene_ids.count = invalid_scene_count;

    nmo_ref_t valid_legacy = nmo_ref_from_raw(924);
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &invalid.legacy_object_ids, &valid_legacy));
    size_t invalid_legacy_count = invalid.legacy_object_ids.count;
    invalid.legacy_object_ids.count = (size_t)INT32_MAX + 1u;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_level_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    invalid.legacy_object_ids.count = invalid_legacy_count;

    nmo_level_state_t large;
    ASSERT_EQ(NMO_OK, nmo_level_vtable.create(&large, NULL, NULL));
    const size_t large_count = 10001u;
    ASSERT_EQ(NMO_OK, nmo_array_extend(
        &large.scene_ids, large_count, NULL));
    nmo_chunk_t *large_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(large_chunk);
    large_chunk->class_id = NMO_CID_LEVEL;
    large_chunk->data_version = 7;
    large_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(large_chunk, &write_context);
    ASSERT_EQ(NMO_OK, nmo_level_serialize(
        &large, large_chunk, NULL, &serialize_context));
    nmo_chunk_close(large_chunk);
    nmo_chunk_set_file_context(large_chunk, &read_context);
    nmo_level_state_t large_loaded;
    ASSERT_EQ(NMO_OK, nmo_level_vtable.create(
        &large_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_level_deserialize(
        &large_loaded, large_chunk, NULL, &deserialize_context));
    ASSERT_EQ(large_count, large_loaded.scene_ids.count);

    nmo_level_vtable.destroy(&source, NULL, NULL);
    nmo_level_vtable.destroy(&inactive_only_state, NULL, NULL);
    nmo_level_vtable.destroy(&loaded, NULL, NULL);
    nmo_level_vtable.destroy(&reloaded, NULL, NULL);
    nmo_level_vtable.destroy(&copied, NULL, NULL);
    nmo_level_vtable.destroy(&copy_failed, NULL, NULL);
    nmo_level_vtable.destroy(&failed_scenes, NULL, NULL);
    nmo_level_vtable.destroy(
        &trailing_manager_names_reloaded, NULL, NULL);
    nmo_level_vtable.destroy(&trailing_manager_names_copy, NULL, NULL);
    nmo_level_vtable.destroy(&failed_legacy_alloc, NULL, NULL);
    nmo_level_vtable.destroy(&failed_scalars, NULL, NULL);
    nmo_level_vtable.destroy(&invalid, NULL, NULL);
    nmo_level_vtable.destroy(&large, NULL, NULL);
    nmo_level_vtable.destroy(&large_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, scene_refs_round_trip_and_failure_is_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_NOT_NULL(runtime_to_file);
    nmo_chunk_file_context_t read_context = {
        .file_to_runtime = file_to_runtime,
    };
    nmo_chunk_file_context_t write_context = {
        .runtime_to_file = runtime_to_file,
    };
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_scene_state_t source;
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&source, NULL, NULL));
    source.level = nmo_ref_from_raw(941);
    source.background_texture = nmo_ref_from_raw(942);
    source.starting_camera = nmo_ref_from_raw(943);
    nmo_scene_object_desc_t source_desc = {
        .ref = {.raw_id = 944, .id = 0, .state = NMO_REF_UNRESOLVED},
        .flags = CK_SCENEOBJECT_ACTIVE,
    };
    source_desc.reserved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(source_desc.reserved);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(source_desc.reserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(source_desc.reserved, 0x12345678u));
    nmo_chunk_close(source_desc.reserved);
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.object_descs, &source_desc));

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_SCENE;
    first->data_version = 8;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_scene_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_scene_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_scene_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(941u, loaded.level.raw_id);
    ASSERT_EQ(942u, loaded.background_texture.raw_id);
    ASSERT_EQ(943u, loaded.starting_camera.raw_id);
    ASSERT_EQ(1u, loaded.object_descs.count);
    const nmo_scene_object_desc_t *loaded_descs = NMO_ARRAY_DATA(
        nmo_scene_object_desc_t, &loaded.object_descs);
    ASSERT_EQ(944u, loaded_descs[0].ref.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded_descs[0].ref.state);
    ASSERT_NOT_NULL(loaded_descs[0].reserved);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_SCENE;
    second->data_version = 8;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_scene_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_scene_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_scene_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    const nmo_scene_object_desc_t *reloaded_descs = NMO_ARRAY_DATA(
        nmo_scene_object_desc_t, &reloaded.object_descs);
    ASSERT_EQ(941u, reloaded.level.raw_id);
    ASSERT_EQ(942u, reloaded.background_texture.raw_id);
    ASSERT_EQ(943u, reloaded.starting_camera.raw_id);
    ASSERT_EQ(944u, reloaded_descs[0].ref.raw_id);
    ASSERT_NOT_NULL(reloaded_descs[0].reserved);

    nmo_scene_state_t copied;
    nmo_type_descriptor_t scene_type = {
        .size = sizeof(nmo_scene_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&copied, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.copy(
        &reloaded, &copied, &scene_type, arena));
    ASSERT_NE(reloaded.object_descs.data, copied.object_descs.data);
    ASSERT_TRUE(nmo_scene_vtable.equals(&reloaded, &copied));
    ASSERT_EQ(nmo_scene_vtable.hash(&reloaded),
              nmo_scene_vtable.hash(&copied));

    nmo_scene_state_t copy_failed;
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(
        &copy_failed, NULL, NULL));
    copy_failed.base.priority = 77;
    copy_failed.level = nmo_ref_from_raw(961);
    nmo_scene_object_desc_t copy_old_desc = {
        .ref = nmo_ref_from_raw(962),
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &copy_failed.object_descs, &copy_old_desc));
    void *copy_old_descs = copy_failed.object_descs.data;
    nmo_allocator_t source_allocator = reloaded.object_descs.allocator;
    reloaded.object_descs.allocator = nmo_allocator_custom(
        beobject_fail_alloc, beobject_fail_free, NULL);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_scene_vtable.copy(
        &reloaded, &copy_failed, &scene_type, arena));
    reloaded.object_descs.allocator = source_allocator;
    ASSERT_EQ(77, copy_failed.base.priority);
    ASSERT_EQ(961u, copy_failed.level.raw_id);
    ASSERT_EQ(copy_old_descs, copy_failed.object_descs.data);
    ASSERT_EQ(1u, copy_failed.object_descs.count);
    ASSERT_EQ(962u, NMO_ARRAY_DATA(
        nmo_scene_object_desc_t,
        &copy_failed.object_descs)[0].ref.raw_id);

    nmo_chunk_t *truncated_descs = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated_descs);
    truncated_descs->class_id = NMO_CID_SCENE;
    truncated_descs->data_version = 8;
    truncated_descs->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated_descs));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated_descs, CK_STATESAVE_SCENENEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(truncated_descs, 945));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated_descs, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        truncated_descs, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_item(
        truncated_descs, 946));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_sub_chunk_sequence(
        truncated_descs, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk_sequence(
        truncated_descs, NULL));
    nmo_chunk_close(truncated_descs);

    nmo_scene_state_t failed_descs;
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&failed_descs, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &failed_descs.base.scripts, 899));
    failed_descs.level = nmo_ref_from_raw(950);
    nmo_scene_object_desc_t old_desc = {
        .ref = {.raw_id = 951, .id = 0, .state = NMO_REF_UNRESOLVED},
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &failed_descs.object_descs, &old_desc));
    ASSERT_NE(NMO_OK, nmo_scene_deserialize(
        &failed_descs, truncated_descs, NULL, &deserialize_context));
    ASSERT_EQ(950u, failed_descs.level.raw_id);
    ASSERT_EQ(1u, failed_descs.object_descs.count);
    ASSERT_EQ(951u, NMO_ARRAY_DATA(
        nmo_scene_object_desc_t, &failed_descs.object_descs)[0].ref.raw_id);
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &failed_descs.base.scripts, 0));

    nmo_chunk_t *cross_section_descs = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_descs);
    cross_section_descs->class_id = NMO_CID_SCENE;
    cross_section_descs->data_version = 8;
    cross_section_descs->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_descs));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_descs, CK_STATESAVE_SCENENEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(cross_section_descs, 945));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_descs, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_descs, 0x7F123456u));
    nmo_chunk_close(cross_section_descs);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_scene_deserialize(
        &failed_descs, cross_section_descs, NULL, &deserialize_context));
    nmo_chunk_parser_state_t *parser =
        (nmo_chunk_parser_state_t *)cross_section_descs->parser_state;
    ASSERT_NOT_NULL(parser);
    ASSERT_EQ(parser->prev_identifier_pos + 4u, parser->current_pos);
    ASSERT_EQ(950u, failed_descs.level.raw_id);
    ASSERT_EQ(1u, failed_descs.object_descs.count);
    ASSERT_EQ(951u, NMO_ARRAY_DATA(
        nmo_scene_object_desc_t, &failed_descs.object_descs)[0].ref.raw_id);
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &failed_descs.base.scripts, 0));

    nmo_chunk_t *missing_desc_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_desc_count);
    missing_desc_count->class_id = NMO_CID_SCENE;
    missing_desc_count->data_version = 8;
    missing_desc_count->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_desc_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_desc_count, CK_STATESAVE_SCENENEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(missing_desc_count, 945));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(missing_desc_count, 0));
    nmo_chunk_close(missing_desc_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_scene_deserialize(
        &failed_descs, missing_desc_count, NULL, &deserialize_context));
    ASSERT_EQ(950u, failed_descs.level.raw_id);
    ASSERT_EQ(1u, failed_descs.object_descs.count);
    ASSERT_EQ(951u, NMO_ARRAY_DATA(
        nmo_scene_object_desc_t, &failed_descs.object_descs)[0].ref.raw_id);

    nmo_chunk_t *cross_section_subchunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_subchunk);
    cross_section_subchunk->class_id = NMO_CID_SCENE;
    cross_section_subchunk->data_version = 8;
    cross_section_subchunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_subchunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_subchunk, CK_STATESAVE_SCENENEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(
        cross_section_subchunk, 945));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_subchunk, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        cross_section_subchunk, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_item(
        cross_section_subchunk, 946));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_sub_chunk_sequence(
        cross_section_subchunk, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk_sequence(
        cross_section_subchunk, NULL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_subchunk, 7));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(cross_section_subchunk, 0));
    for (size_t i = 0; i < 6; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_subchunk, 0));
    }
    nmo_chunk_close(cross_section_subchunk);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_scene_deserialize(
        &failed_descs, cross_section_subchunk, NULL, &deserialize_context));
    ASSERT_EQ(950u, failed_descs.level.raw_id);
    ASSERT_EQ(1u, failed_descs.object_descs.count);
    ASSERT_EQ(951u, NMO_ARRAY_DATA(
        nmo_scene_object_desc_t, &failed_descs.object_descs)[0].ref.raw_id);

    nmo_chunk_t *trailing_descs = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_descs);
    trailing_descs->class_id = NMO_CID_SCENE;
    trailing_descs->data_version = 8;
    trailing_descs->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing_descs));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_descs, CK_STATESAVE_SCENENEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(trailing_descs, 945));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(trailing_descs, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing_descs, 0x12345678u));
    nmo_chunk_close(trailing_descs);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_scene_deserialize(
        &failed_descs, trailing_descs, NULL, &deserialize_context));
    ASSERT_EQ(950u, failed_descs.level.raw_id);
    ASSERT_EQ(1u, failed_descs.object_descs.count);
    ASSERT_EQ(951u, NMO_ARRAY_DATA(
        nmo_scene_object_desc_t, &failed_descs.object_descs)[0].ref.raw_id);

    nmo_chunk_t *truncated_render = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated_render);
    truncated_render->class_id = NMO_CID_SCENE;
    truncated_render->data_version = 8;
    truncated_render->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated_render));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated_render, CK_STATESAVE_SCENERENDERSETTINGS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated_render, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated_render, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated_render, 3));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated_render, 4));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(truncated_render, 5.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(truncated_render, 6.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(truncated_render, 7.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(truncated_render, 952));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated_render, 0x11223344u));
    nmo_chunk_close(truncated_render);

    nmo_scene_state_t failed_render;
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&failed_render, NULL, NULL));
    failed_render.background_color = 0xAABBCCDDu;
    failed_render.environment_settings = 0x11223344u;
    failed_render.background_texture = nmo_ref_from_raw(953);
    failed_render.starting_camera = nmo_ref_from_raw(954);
    ASSERT_NE(NMO_OK, nmo_scene_deserialize(
        &failed_render, truncated_render, NULL, &deserialize_context));
    ASSERT_EQ(0xAABBCCDDu, failed_render.background_color);
    ASSERT_EQ(953u, failed_render.background_texture.raw_id);
    ASSERT_EQ(954u, failed_render.starting_camera.raw_id);

    nmo_chunk_t *trailing_launched = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_launched);
    trailing_launched->class_id = NMO_CID_SCENE;
    trailing_launched->data_version = 8;
    trailing_launched->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing_launched));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_launched, CK_STATESAVE_SCENELAUNCHED));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing_launched, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        trailing_launched, 0x12345678u));
    nmo_chunk_close(trailing_launched);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_scene_deserialize(
        &failed_render, trailing_launched, NULL, &deserialize_context));
    ASSERT_EQ(0x11223344u, failed_render.environment_settings);

    nmo_chunk_t *trailing_render = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_render);
    trailing_render->class_id = NMO_CID_SCENE;
    trailing_render->data_version = 8;
    trailing_render->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing_render));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_render, CK_STATESAVE_SCENERENDERSETTINGS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing_render, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing_render, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing_render, 3));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing_render, 4));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(trailing_render, 5.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(trailing_render, 6.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(trailing_render, 7.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(trailing_render, 952));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(trailing_render, 953));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing_render, 0x12345678u));
    nmo_chunk_close(trailing_render);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_scene_deserialize(
        &failed_render, trailing_render, NULL, &deserialize_context));
    ASSERT_EQ(0xAABBCCDDu, failed_render.background_color);
    ASSERT_EQ(953u, failed_render.background_texture.raw_id);
    ASSERT_EQ(954u, failed_render.starting_camera.raw_id);

    nmo_scene_state_t invalid;
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&invalid, NULL, NULL));
    invalid.level = nmo_ref_from_raw(955);
    nmo_scene_object_desc_t valid_desc = {
        .ref = {.raw_id = 956, .id = 0, .state = NMO_REF_UNRESOLVED},
    };
    nmo_scene_object_desc_t invalid_desc = {
        .ref = {.raw_id = 999, .id = 999, .state = NMO_REF_RESOLVED},
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(&invalid.object_descs, &valid_desc));
    ASSERT_EQ(NMO_OK, nmo_array_append(&invalid.object_descs, &invalid_desc));
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_SCENE;
    target->data_version = 8;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_scene_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_scene_state_t large_valid;
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(
        &large_valid, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_array_extend(
        &large_valid.object_descs, 100001u, NULL));
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.validate(
        &large_valid, &scene_type, NULL));

    nmo_scene_state_t oversized;
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(
        &oversized, NULL, NULL));
    nmo_scene_object_desc_t oversized_desc = {0};
    oversized.object_descs.data = &oversized_desc;
    oversized.object_descs.count = (size_t)INT32_MAX / 2u + 1u;
    oversized.object_descs.capacity = oversized.object_descs.count;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_scene_serialize(
        &oversized, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    oversized.object_descs.data = NULL;
    oversized.object_descs.count = 0;
    oversized.object_descs.capacity = 0;

    nmo_scene_vtable.destroy(&source, NULL, NULL);
    nmo_scene_vtable.destroy(&loaded, NULL, NULL);
    nmo_scene_vtable.destroy(&reloaded, NULL, NULL);
    nmo_scene_vtable.destroy(&copied, NULL, NULL);
    nmo_scene_vtable.destroy(&copy_failed, NULL, NULL);
    nmo_scene_vtable.destroy(&failed_descs, NULL, NULL);
    nmo_scene_vtable.destroy(&failed_render, NULL, NULL);
    nmo_scene_vtable.destroy(&invalid, NULL, NULL);
    nmo_scene_vtable.destroy(&large_valid, NULL, NULL);
    nmo_scene_vtable.destroy(&oversized, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, scene_object_descs_require_sceneobject_class) {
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
        NULL, 1710u, NMO_CID_OBJECT);
    nmo_object_t *valid_derived = nmo_object_create(
        NULL, 1711u, NMO_CID_BEOBJECT);
    ASSERT_NOT_NULL(wrong);
    ASSERT_NOT_NULL(valid_derived);
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(wrong, CKPGUID_OBJECT));
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(
        valid_derived, CKPGUID_BEOBJECT));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repository, &wrong));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(
        repository, &valid_derived));

    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 701u, 1710u));
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 702u, 1711u));
    nmo_chunk_file_context_t file_context = {
        .file_to_runtime = file_to_runtime,
        .ref_tokens = nmo_object_repository_ref_tokens(repository),
    };
    nmo_type_runtime_t type_runtime = {.types = types, .ops = NULL};
    nmo_deserialize_context_t context = nmo_deserialize_context_create(
        arena, repository, &type_runtime, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_SCENE;
    chunk->data_version = 8;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        chunk, CK_STATESAVE_SCENENEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        chunk, NMO_OBJECT_ID_NONE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(chunk, 2u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
        chunk, 701u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
        chunk, 702u));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_sub_chunk_sequence(chunk, 4u));
    for (size_t i = 0; i < 4u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk_sequence(chunk, NULL));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0u));
    nmo_chunk_close(chunk);
    nmo_chunk_set_file_context(chunk, &file_context);

    nmo_scene_state_t scene;
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&scene, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_scene_deserialize(
        &scene, chunk, NULL, &context));
    ASSERT_EQ(2u, scene.object_descs.count);
    const nmo_scene_object_desc_t *descs = NMO_ARRAY_DATA(
        nmo_scene_object_desc_t, &scene.object_descs);
    ASSERT_EQ(NMO_REF_CLASS_MISMATCH, descs[0].ref.state);
    ASSERT_EQ(701u, descs[0].ref.raw_id);
    ASSERT_EQ(1710u, descs[0].ref.id);
    ASSERT_EQ(NMO_REF_RESOLVED, descs[1].ref.state);
    ASSERT_EQ(702u, descs[1].ref.raw_id);
    ASSERT_EQ(1711u, descs[1].ref.id);

    nmo_scene_vtable.destroy(&scene, NULL, NULL);
    nmo_object_repository_destroy(repository);
    nmo_type_registry_destroy(types);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, scene_legacy_flags_round_trip_without_reinterpretation) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_serialize_context_t serialize_context =
        nmo_serialize_context_create(
            arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    nmo_chunk_t *legacy = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy);
    legacy->class_id = NMO_CID_SCENE;
    legacy->data_version = 7;
    legacy->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy, CK_STATESAVE_SCENENEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(
        legacy, NMO_OBJECT_ID_NONE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(legacy, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(legacy, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_item(legacy, 123));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_sub_chunk_sequence(legacy, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk_sequence(legacy, NULL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk_sequence(legacy, NULL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy, 0xBu));
    nmo_chunk_close(legacy);

    nmo_scene_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_scene_deserialize(
        &loaded, legacy, NULL, &deserialize_context));
    ASSERT_EQ(1u, loaded.object_descs.count);
    nmo_scene_object_desc_t *loaded_descs = NMO_ARRAY_DATA(
        nmo_scene_object_desc_t, &loaded.object_descs);
    const uint32_t expected_flags = CK_SCENEOBJECT_ACTIVE |
        CK_SCENEOBJECT_START_RESET | CK_SCENEOBJECT_START_ACTIVATE;
    ASSERT_EQ(expected_flags, loaded_descs[0].flags);

    nmo_chunk_t *saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved);
    saved->class_id = NMO_CID_SCENE;
    saved->data_version = 7;
    saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_scene_serialize(
        &loaded, saved, NULL, &serialize_context));
    nmo_chunk_close(saved);

    nmo_scene_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_scene_deserialize(
        &reloaded, saved, NULL, &deserialize_context));
    const nmo_scene_object_desc_t *reloaded_descs = NMO_ARRAY_DATA(
        nmo_scene_object_desc_t, &reloaded.object_descs);
    ASSERT_EQ(expected_flags, reloaded_descs[0].flags);

    loaded_descs[0].flags |= CK_SCENEOBJECT_START_LEAVE;
    nmo_chunk_t *preserved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(preserved);
    preserved->class_id = NMO_CID_SCENE;
    preserved->data_version = 7;
    preserved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(preserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(preserved, 0x5CE7E123u));
    nmo_chunk_close(preserved);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_scene_serialize(
        &loaded, preserved, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(preserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(preserved));
    uint32_t marker = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(preserved, &marker));
    ASSERT_EQ(0x5CE7E123u, marker);

    nmo_chunk_t *modern = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(modern);
    modern->class_id = NMO_CID_SCENE;
    modern->data_version = 8;
    modern->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_scene_serialize(
        &loaded, modern, NULL, &serialize_context));
    nmo_chunk_close(modern);
    nmo_scene_state_t modern_loaded;
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&modern_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_scene_deserialize(
        &modern_loaded, modern, NULL, &deserialize_context));
    ASSERT_EQ(loaded_descs[0].flags, NMO_ARRAY_DATA(
        nmo_scene_object_desc_t, &modern_loaded.object_descs)[0].flags);

    nmo_chunk_t *default_version = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(default_version);
    default_version->class_id = NMO_CID_SCENE;
    default_version->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_scene_serialize(
        &loaded, default_version, NULL, &serialize_context));
    ASSERT_EQ(NMO_CHUNK_DATA_VERSION_CURRENT,
              nmo_chunk_get_data_version(default_version));
    nmo_chunk_close(default_version);

    nmo_scene_state_t default_loaded;
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(
        &default_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_scene_deserialize(
        &default_loaded, default_version, NULL, &deserialize_context));
    ASSERT_EQ(loaded_descs[0].flags, NMO_ARRAY_DATA(
        nmo_scene_object_desc_t, &default_loaded.object_descs)[0].flags);

    nmo_scene_vtable.destroy(&loaded, NULL, NULL);
    nmo_scene_vtable.destroy(&reloaded, NULL, NULL);
    nmo_scene_vtable.destroy(&modern_loaded, NULL, NULL);
    nmo_scene_vtable.destroy(&default_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, level_refs_round_trip_and_failure_is_atomic);
    REGISTER_TEST(chunk_id_remap, scene_refs_round_trip_and_failure_is_atomic);
    REGISTER_TEST(chunk_id_remap, scene_object_descs_require_sceneobject_class);
    REGISTER_TEST(chunk_id_remap, scene_legacy_flags_round_trip_without_reinterpretation);
TEST_MAIN_END()
