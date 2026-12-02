#include "schema_test_helpers.h"

TEST(chunk_id_remap, synchro_refs_round_trip_and_failure_is_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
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

    nmo_synchro_state_t source;
    ASSERT_EQ(NMO_OK, nmo_synchro_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE, source.base.visibility_flags);
    source.max_waiters = 4;
    nmo_ref_t arrived = nmo_ref_from_raw(921);
    nmo_ref_t passed = nmo_ref_from_raw(922);
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.arrived_ids, &arrived));
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.passed_ids, &passed));

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_SYNCHRO;
    first->data_version = 7;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_synchro_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_synchro_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_synchro_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_synchro_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(4, loaded.max_waiters);
    ASSERT_EQ(1u, loaded.arrived_ids.count);
    ASSERT_EQ(1u, loaded.passed_ids.count);
    ASSERT_EQ(921u, NMO_ARRAY_DATA(
                        nmo_ref_t, &loaded.arrived_ids)[0].raw_id);
    ASSERT_EQ(922u, NMO_ARRAY_DATA(
                        nmo_ref_t, &loaded.passed_ids)[0].raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, NMO_ARRAY_DATA(
                        nmo_ref_t, &loaded.arrived_ids)[0].state);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_SYNCHRO;
    second->data_version = 7;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_synchro_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_synchro_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_synchro_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_synchro_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    ASSERT_EQ(921u, NMO_ARRAY_DATA(
                        nmo_ref_t, &reloaded.arrived_ids)[0].raw_id);
    ASSERT_EQ(922u, NMO_ARRAY_DATA(
                        nmo_ref_t, &reloaded.passed_ids)[0].raw_id);

    nmo_synchro_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_synchro_vtable.create(&copied, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_synchro_vtable.copy(
        &reloaded, &copied, NULL, arena));
    ASSERT_NE(reloaded.arrived_ids.data, copied.arrived_ids.data);
    ASSERT_NE(reloaded.passed_ids.data, copied.passed_ids.data);
    ASSERT_TRUE(nmo_synchro_vtable.equals(&reloaded, &copied));
    ASSERT_EQ(nmo_synchro_vtable.hash(&reloaded),
              nmo_synchro_vtable.hash(&copied));

    nmo_synchro_state_t aliased_copy = reloaded;
    ASSERT_EQ(NMO_OK, nmo_synchro_vtable.copy(
        &reloaded, &aliased_copy, NULL, arena));
    ASSERT_NE(reloaded.arrived_ids.data, aliased_copy.arrived_ids.data);
    ASSERT_NE(reloaded.passed_ids.data, aliased_copy.passed_ids.data);
    ASSERT_EQ(921u, NMO_ARRAY_DATA(
        nmo_ref_t, &reloaded.arrived_ids)[0].raw_id);
    ASSERT_EQ(922u, NMO_ARRAY_DATA(
        nmo_ref_t, &reloaded.passed_ids)[0].raw_id);
    ASSERT_TRUE(nmo_synchro_vtable.equals(&reloaded, &aliased_copy));

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_SYNCHRO;
    truncated->data_version = 7;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_SYNCHRODATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 8));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(truncated, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_item(truncated, 923));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_item(truncated, 924));
    nmo_chunk_close(truncated);

    nmo_synchro_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_synchro_vtable.create(&failed, NULL, NULL));
    failed.base.visibility_flags = NMO_CKOBJECT_HIERARCHICAL;
    failed.max_waiters = 99;
    nmo_ref_t old_arrived = nmo_ref_from_raw(930);
    nmo_ref_t old_passed = nmo_ref_from_raw(931);
    ASSERT_EQ(NMO_OK, nmo_array_append(&failed.arrived_ids, &old_arrived));
    ASSERT_EQ(NMO_OK, nmo_array_append(&failed.passed_ids, &old_passed));
    ASSERT_NE(NMO_OK, nmo_synchro_deserialize(
        &failed, truncated, NULL, &deserialize_context));
    ASSERT_EQ(99, failed.max_waiters);
    ASSERT_EQ(1u, failed.arrived_ids.count);
    ASSERT_EQ(1u, failed.passed_ids.count);
    ASSERT_EQ(930u, NMO_ARRAY_DATA(
                        nmo_ref_t, &failed.arrived_ids)[0].raw_id);
    ASSERT_EQ(931u, NMO_ARRAY_DATA(
                        nmo_ref_t, &failed.passed_ids)[0].raw_id);
    ASSERT_EQ(NMO_CKOBJECT_HIERARCHICAL, failed.base.visibility_flags);

    nmo_chunk_t *missing_waiter_counts = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_waiter_counts);
    missing_waiter_counts->class_id = NMO_CID_SYNCHRO;
    missing_waiter_counts->data_version = 7;
    missing_waiter_counts->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_waiter_counts));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_waiter_counts, CK_STATESAVE_SYNCHRODATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(missing_waiter_counts, 8));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_waiter_counts, 0));
    nmo_chunk_close(missing_waiter_counts);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_synchro_deserialize(
        &failed, missing_waiter_counts, NULL, &deserialize_context));
    ASSERT_EQ(99, failed.max_waiters);
    ASSERT_EQ(1u, failed.arrived_ids.count);
    ASSERT_EQ(1u, failed.passed_ids.count);
    ASSERT_EQ(930u, NMO_ARRAY_DATA(
                        nmo_ref_t, &failed.arrived_ids)[0].raw_id);
    ASSERT_EQ(931u, NMO_ARRAY_DATA(
                        nmo_ref_t, &failed.passed_ids)[0].raw_id);

    nmo_chunk_t *cross_section_waiters = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_waiters);
    cross_section_waiters->class_id = NMO_CID_SYNCHRO;
    cross_section_waiters->data_version = 7;
    cross_section_waiters->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_waiters));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_waiters, CK_STATESAVE_SYNCHRODATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_waiters, 8));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        cross_section_waiters, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_waiters, 0x7F123456u));
    nmo_chunk_close(cross_section_waiters);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_synchro_deserialize(
        &failed, cross_section_waiters, NULL, &deserialize_context));
    nmo_chunk_parser_state_t *parser =
        (nmo_chunk_parser_state_t *)cross_section_waiters->parser_state;
    ASSERT_NOT_NULL(parser);
    ASSERT_EQ(parser->prev_identifier_pos + 2u, parser->current_pos);
    ASSERT_EQ(99, failed.max_waiters);
    ASSERT_EQ(1u, failed.arrived_ids.count);
    ASSERT_EQ(1u, failed.passed_ids.count);
    ASSERT_EQ(930u, NMO_ARRAY_DATA(
        nmo_ref_t, &failed.arrived_ids)[0].raw_id);
    ASSERT_EQ(931u, NMO_ARRAY_DATA(
        nmo_ref_t, &failed.passed_ids)[0].raw_id);

    nmo_chunk_t *trailing_waiters = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_waiters);
    trailing_waiters->class_id = NMO_CID_SYNCHRO;
    trailing_waiters->data_version = 7;
    trailing_waiters->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing_waiters));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_waiters, CK_STATESAVE_SYNCHRODATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(trailing_waiters, 8));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        trailing_waiters, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        trailing_waiters, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        trailing_waiters, 0x12345678u));
    nmo_chunk_close(trailing_waiters);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_synchro_deserialize(
        &failed, trailing_waiters, NULL, &deserialize_context));
    ASSERT_EQ(99, failed.max_waiters);
    ASSERT_EQ(1u, failed.arrived_ids.count);
    ASSERT_EQ(1u, failed.passed_ids.count);
    ASSERT_EQ(930u, NMO_ARRAY_DATA(
        nmo_ref_t, &failed.arrived_ids)[0].raw_id);
    ASSERT_EQ(931u, NMO_ARRAY_DATA(
        nmo_ref_t, &failed.passed_ids)[0].raw_id);

    nmo_synchro_state_t invalid;
    ASSERT_EQ(NMO_OK, nmo_synchro_vtable.create(&invalid, NULL, NULL));
    nmo_ref_t valid_waiter = nmo_ref_from_raw(932);
    nmo_ref_t invalid_waiter = nmo_ref_from_id(999);
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &invalid.arrived_ids, &valid_waiter));
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &invalid.passed_ids, &invalid_waiter));
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_SYNCHRO;
    target->data_version = 7;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_synchro_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_synchro_vtable.destroy(&source, NULL, NULL);
    nmo_synchro_vtable.destroy(&loaded, NULL, NULL);
    nmo_synchro_vtable.destroy(&reloaded, NULL, NULL);
    nmo_synchro_vtable.destroy(&copied, NULL, NULL);
    nmo_synchro_vtable.destroy(&aliased_copy, NULL, NULL);
    nmo_synchro_vtable.destroy(&failed, NULL, NULL);
    nmo_synchro_vtable.destroy(&invalid, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, synchro_scalar_failures_keep_state_and_target_chunk_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, 0);

    nmo_chunk_t *state_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(state_chunk);
    state_chunk->class_id = NMO_CID_STATE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(state_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        state_chunk, CK_STATESAVE_SYNCHRODATA));
    nmo_chunk_close(state_chunk);
    nmo_state_state_t state;
    ASSERT_EQ(NMO_OK, nmo_state_vtable.create(&state, NULL, NULL));
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE, state.base.visibility_flags);
    nmo_state_state_t state_copy;
    ASSERT_EQ(NMO_OK, nmo_state_vtable.create(&state_copy, NULL, NULL));
    state.event_flag = 42;
    ASSERT_EQ(NMO_OK, nmo_state_vtable.copy(
        &state, &state_copy, NULL, NULL));
    ASSERT_TRUE(nmo_state_vtable.equals(&state, &state_copy));
    ASSERT_EQ(nmo_state_vtable.hash(&state),
              nmo_state_vtable.hash(&state_copy));
    state_copy.event_flag++;
    ASSERT_FALSE(nmo_state_vtable.equals(&state, &state_copy));
    state.base.visibility_flags = NMO_CKOBJECT_HIERARCHICAL;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_state_deserialize(
        &state, state_chunk, NULL, &deserialize_context));
    ASSERT_EQ(NMO_CKOBJECT_HIERARCHICAL, state.base.visibility_flags);
    ASSERT_EQ(42, state.event_flag);

    nmo_chunk_t *trailing_state = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_state);
    trailing_state->class_id = NMO_CID_STATE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing_state));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_state, CK_STATESAVE_SYNCHRODATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(trailing_state, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing_state, 0x12345678u));
    nmo_chunk_close(trailing_state);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_state_deserialize(
        &state, trailing_state, NULL, &deserialize_context));
    ASSERT_EQ(NMO_CKOBJECT_HIERARCHICAL, state.base.visibility_flags);
    ASSERT_EQ(42, state.event_flag);

    nmo_chunk_t *cross_section_state = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_state);
    cross_section_state->class_id = NMO_CID_STATE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_state));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_state, CK_STATESAVE_SYNCHRODATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_state, 0x11223344u));
    nmo_chunk_close(cross_section_state);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_state_deserialize(
        &state, cross_section_state, NULL, &deserialize_context));
    ASSERT_EQ(NMO_CKOBJECT_HIERARCHICAL, state.base.visibility_flags);
    ASSERT_EQ(42, state.event_flag);

    nmo_chunk_t *critical_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(critical_chunk);
    critical_chunk->class_id = NMO_CID_CRITICALSECTION;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(critical_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        critical_chunk, CK_STATESAVE_SYNCHRODATA));
    nmo_chunk_close(critical_chunk);
    nmo_criticalsection_state_t critical;
    ASSERT_EQ(NMO_OK, nmo_criticalsection_vtable.create(
        &critical, NULL, NULL));
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE, critical.base.visibility_flags);
    critical.base.visibility_flags = NMO_CKOBJECT_HIERARCHICAL;
    critical.object_in_section = nmo_ref_from_raw(933);
    nmo_criticalsection_state_t critical_copy;
    ASSERT_EQ(NMO_OK, nmo_criticalsection_vtable.create(
        &critical_copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_criticalsection_vtable.copy(
        &critical, &critical_copy, NULL, NULL));
    ASSERT_TRUE(nmo_criticalsection_vtable.equals(
        &critical, &critical_copy));
    ASSERT_EQ(nmo_criticalsection_vtable.hash(&critical),
              nmo_criticalsection_vtable.hash(&critical_copy));
    critical_copy.object_in_section.raw_id++;
    ASSERT_FALSE(nmo_criticalsection_vtable.equals(
        &critical, &critical_copy));
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_criticalsection_deserialize(
        &critical, critical_chunk, NULL, &deserialize_context));
    ASSERT_EQ(NMO_CKOBJECT_HIERARCHICAL, critical.base.visibility_flags);
    ASSERT_EQ(933u, critical.object_in_section.raw_id);

    nmo_chunk_t *cross_section_critical = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_critical);
    cross_section_critical->class_id = NMO_CID_CRITICALSECTION;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_critical));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_critical, CK_STATESAVE_SYNCHRODATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_critical, 0x55667788u));
    nmo_chunk_close(cross_section_critical);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_criticalsection_deserialize(
        &critical, cross_section_critical, NULL, &deserialize_context));
    ASSERT_EQ(NMO_CKOBJECT_HIERARCHICAL, critical.base.visibility_flags);
    ASSERT_EQ(933u, critical.object_in_section.raw_id);

    nmo_chunk_t *trailing_critical = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_critical);
    trailing_critical->class_id = NMO_CID_CRITICALSECTION;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing_critical));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_critical, CK_STATESAVE_SYNCHRODATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(trailing_critical, 934));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        trailing_critical, 0x12345678u));
    nmo_chunk_close(trailing_critical);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_criticalsection_deserialize(
        &critical, trailing_critical, NULL, &deserialize_context));
    ASSERT_EQ(NMO_CKOBJECT_HIERARCHICAL, critical.base.visibility_flags);
    ASSERT_EQ(933u, critical.object_in_section.raw_id);

    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(runtime_to_file);
    nmo_chunk_file_context_t write_context = {
        .runtime_to_file = runtime_to_file,
    };
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_criticalsection_state_t invalid;
    ASSERT_EQ(NMO_OK, nmo_criticalsection_vtable.create(
        &invalid, NULL, NULL));
    invalid.object_in_section = nmo_ref_from_id(999);
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_CRITICALSECTION;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_criticalsection_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_state_vtable.destroy(&state, NULL, NULL);
    nmo_state_vtable.destroy(&state_copy, NULL, NULL);
    nmo_criticalsection_vtable.destroy(&critical, NULL, NULL);
    nmo_criticalsection_vtable.destroy(&critical_copy, NULL, NULL);
    nmo_criticalsection_vtable.destroy(&invalid, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, synchro_refs_require_beobject_class) {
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
    nmo_object_t *valid = nmo_object_create(
        NULL, 1711u, NMO_CID_BEOBJECT);
    ASSERT_NOT_NULL(wrong);
    ASSERT_NOT_NULL(valid);
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(wrong, CKPGUID_OBJECT));
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(valid, CKPGUID_BEOBJECT));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repository, &wrong));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repository, &valid));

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

    nmo_chunk_t *synchro_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(synchro_chunk);
    synchro_chunk->class_id = NMO_CID_SYNCHRO;
    synchro_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(synchro_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        synchro_chunk, CK_STATESAVE_SYNCHRODATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(synchro_chunk, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        synchro_chunk, 2u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
        synchro_chunk, 701u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
        synchro_chunk, 702u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        synchro_chunk, 0u));
    nmo_chunk_close(synchro_chunk);
    nmo_chunk_set_file_context(synchro_chunk, &file_context);

    nmo_synchro_state_t synchro;
    ASSERT_EQ(NMO_OK, nmo_synchro_vtable.create(&synchro, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_synchro_deserialize(
        &synchro, synchro_chunk, NULL, &context));
    const nmo_ref_t *arrived = NMO_ARRAY_DATA(
        nmo_ref_t, &synchro.arrived_ids);
    ASSERT_EQ(2u, synchro.arrived_ids.count);
    ASSERT_EQ(NMO_REF_CLASS_MISMATCH, arrived[0].state);
    ASSERT_EQ(701u, arrived[0].raw_id);
    ASSERT_EQ(1710u, arrived[0].id);
    ASSERT_EQ(NMO_REF_RESOLVED, arrived[1].state);
    ASSERT_EQ(1711u, arrived[1].id);

    nmo_chunk_t *critical_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(critical_chunk);
    critical_chunk->class_id = NMO_CID_CRITICALSECTION;
    critical_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(critical_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        critical_chunk, CK_STATESAVE_SYNCHRODATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        critical_chunk, 701u));
    nmo_chunk_close(critical_chunk);
    nmo_chunk_set_file_context(critical_chunk, &file_context);

    nmo_criticalsection_state_t critical;
    ASSERT_EQ(NMO_OK, nmo_criticalsection_vtable.create(
        &critical, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_criticalsection_deserialize(
        &critical, critical_chunk, NULL, &context));
    ASSERT_EQ(NMO_REF_CLASS_MISMATCH, critical.object_in_section.state);
    ASSERT_EQ(701u, critical.object_in_section.raw_id);
    ASSERT_EQ(1710u, critical.object_in_section.id);

    nmo_synchro_vtable.destroy(&synchro, NULL, NULL);
    nmo_criticalsection_vtable.destroy(&critical, NULL, NULL);
    nmo_object_repository_destroy(repository);
    nmo_type_registry_destroy(types);
    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, synchro_refs_round_trip_and_failure_is_atomic);
    REGISTER_TEST(chunk_id_remap, synchro_scalar_failures_keep_state_and_target_chunk_atomic);
    REGISTER_TEST(chunk_id_remap, synchro_refs_require_beobject_class);
TEST_MAIN_END()
