#include "schema_test_helpers.h"

TEST(chunk_id_remap, parameterout_refs_round_trip_and_failure_is_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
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
    nmo_serialize_context_t serialize_context =
        nmo_serialize_context_create(
            arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_ref_t source_destinations[] = {
        nmo_ref_from_raw(731),
        nmo_ref_from_raw(732),
        nmo_ref_from_raw(733),
    };
    nmo_parameterout_state_t source;
    ASSERT_EQ(NMO_OK, nmo_parameterout_vtable.create(
        &source, NULL, NULL));
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE, source.base.base.visibility_flags);
    source.base.type_guid = CKPGUID_INT;
    source.base.mode = CKPARAM_MODE_BUFFER;
    source.base.has_state = true;
    uint8_t source_bytes[] = {0x11u, 0x22u};
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &source.base.buffer_data, &source_bytes[0]));
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &source.base.buffer_data, &source_bytes[1]));
    source.base.subchunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(source.base.subchunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(source.base.subchunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        source.base.subchunk, 0xaabbccddu));
    nmo_chunk_close(source.base.subchunk);
    source.owner = nmo_ref_from_raw(730);
    source.destination_ids = source_destinations;
    source.destination_count = 3;

    nmo_parameterout_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_parameterout_vtable.create(
        &copied, NULL, NULL));
    nmo_type_descriptor_t parameterout_type = {
        .size = sizeof(nmo_parameterout_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_parameterout_vtable.copy(
        &source, &copied, &parameterout_type, arena));
    ASSERT_NE(source.base.buffer_data.data, copied.base.buffer_data.data);
    ASSERT_NE(source.base.subchunk, copied.base.subchunk);
    ASSERT_TRUE(copied.destination_ids != source.destination_ids);
    ASSERT_TRUE(nmo_parameterout_vtable.equals(&source, &copied));
    ASSERT_EQ(nmo_parameterout_vtable.hash(&source),
              nmo_parameterout_vtable.hash(&copied));

    nmo_parameterout_state_t aliased_copy = source;
    ASSERT_EQ(NMO_OK, nmo_parameterout_vtable.copy(
        &source, &aliased_copy, &parameterout_type, arena));
    ASSERT_NE(source.base.buffer_data.data,
              aliased_copy.base.buffer_data.data);
    ASSERT_EQ(0x11u, NMO_ARRAY_DATA(
        uint8_t, &source.base.buffer_data)[0]);
    ASSERT_TRUE(nmo_parameterout_vtable.equals(
        &source, &aliased_copy));

    fail_after_allocator_state_t copy_allocator_state = {
        .allowed_allocations = 1,
    };
    nmo_allocator_t copy_allocator = {
        .alloc = fail_after_alloc,
        .free = fail_after_free,
        .user_data = &copy_allocator_state,
    };
    nmo_parameterout_state_t failing_copy_source;
    ASSERT_EQ(NMO_OK, nmo_parameterout_vtable.create(
        &failing_copy_source, NULL, NULL));
    nmo_array_dispose(&failing_copy_source.base.buffer_data);
    ASSERT_EQ(NMO_OK, nmo_array_init(
        &failing_copy_source.base.buffer_data, sizeof(uint8_t), 2,
        &copy_allocator));
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &failing_copy_source.base.buffer_data, &source_bytes[0]));
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &failing_copy_source.base.buffer_data, &source_bytes[1]));
    copy_allocator_state.allowed_allocations =
        copy_allocator_state.allocation_count;
    nmo_parameterout_state_t preserved_copy;
    ASSERT_EQ(NMO_OK, nmo_parameterout_vtable.create(
        &preserved_copy, NULL, NULL));
    uint8_t preserved_copy_byte = 0xddu;
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &preserved_copy.base.buffer_data, &preserved_copy_byte));
    preserved_copy.owner = nmo_ref_from_raw(799);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_parameterout_vtable.copy(
        &failing_copy_source, &preserved_copy,
        &parameterout_type, arena));
    ASSERT_EQ(1u, preserved_copy.base.buffer_data.count);
    ASSERT_EQ(0xddu, NMO_ARRAY_DATA(
        uint8_t, &preserved_copy.base.buffer_data)[0]);
    ASSERT_EQ(799u, preserved_copy.owner.raw_id);

    nmo_serialize_context_t owner_serialize_context =
        nmo_serialize_context_create(
            arena, NULL, 0, CK_STATESAVE_PARAMETEROUT_OWNER);
    nmo_chunk_t *owner_only = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(owner_only);
    owner_only->class_id = NMO_CID_PARAMETEROUT;
    owner_only->data_version = 8;
    ASSERT_EQ(NMO_OK, nmo_parameterout_serialize(
        &source, owner_only, NULL, &owner_serialize_context));
    nmo_chunk_close(owner_only);
    size_t owner_only_dwords = 0u;
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier_with_size(
        owner_only, CK_STATESAVE_PARAMETEROUT_OWNER,
        &owner_only_dwords));

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_PARAMETEROUT;
    first->data_version = 8;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_parameterout_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_parameterout_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_parameterout_vtable.create(
        &loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterout_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(NMO_OBJECT_ID_NONE, loaded.owner.raw_id);
    ASSERT_EQ(NMO_REF_NONE, loaded.owner.state);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_parameterout_owner_id(&loaded));
    ASSERT_EQ(3u, loaded.destination_count);
    for (uint32_t i = 0; i < loaded.destination_count; ++i) {
        ASSERT_EQ((nmo_object_id_t)(731 + i),
                  loaded.destination_ids[i].raw_id);
        ASSERT_EQ(NMO_REF_UNRESOLVED,
                  loaded.destination_ids[i].state);
        ASSERT_EQ(NMO_OBJECT_ID_NONE,
                  nmo_parameterout_destination_id(&loaded, i));
    }
    ASSERT_EQ(0u, nmo_parameterout_valid_destination_count(&loaded));

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_PARAMETEROUT;
    second->data_version = 8;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_parameterout_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_parameterout_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_parameterout_vtable.create(
        &reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterout_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    ASSERT_EQ(NMO_OBJECT_ID_NONE, reloaded.owner.raw_id);
    ASSERT_EQ(3u, reloaded.destination_count);
    for (uint32_t i = 0; i < reloaded.destination_count; ++i) {
        ASSERT_EQ((nmo_object_id_t)(731 + i),
                  reloaded.destination_ids[i].raw_id);
        ASSERT_EQ(NMO_REF_UNRESOLVED,
                  reloaded.destination_ids[i].state);
    }

    nmo_chunk_t *empty_sections = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(empty_sections);
    empty_sections->class_id = NMO_CID_PARAMETEROUT;
    empty_sections->data_version = 8;
    empty_sections->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(empty_sections));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        empty_sections, CK_STATESAVE_PARAMETEROUT_OWNER));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        empty_sections, 735));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        empty_sections, CK_STATESAVE_PARAMETEROUT_DESTINATIONS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(empty_sections, 0));
    nmo_chunk_close(empty_sections);

    nmo_parameterout_state_t empty_sections_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameterout_vtable.create(
        &empty_sections_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterout_deserialize(
        &empty_sections_loaded, empty_sections, NULL,
        &deserialize_context));
    ASSERT_TRUE(empty_sections_loaded.has_destinations);
    ASSERT_EQ(NMO_OBJECT_ID_NONE,
              empty_sections_loaded.owner.raw_id);
    ASSERT_EQ(0u, empty_sections_loaded.destination_count);

    nmo_chunk_t *empty_sections_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(empty_sections_saved);
    empty_sections_saved->class_id = NMO_CID_PARAMETEROUT;
    empty_sections_saved->data_version = 8;
    empty_sections_saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_parameterout_serialize(
        &empty_sections_loaded, empty_sections_saved, NULL,
        &serialize_context));
    nmo_chunk_close(empty_sections_saved);
    size_t owner_dwords = 0;
    size_t destination_dwords = 0;
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier_with_size(
        empty_sections_saved, CK_STATESAVE_PARAMETEROUT_OWNER,
        &owner_dwords));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier_with_size(
        empty_sections_saved, CK_STATESAVE_PARAMETEROUT_DESTINATIONS,
        &destination_dwords));

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_PARAMETEROUT;
    truncated->data_version = 8;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_PARAMETEROUT_OWNER));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(truncated, 801));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_PARAMETEROUT_DESTINATIONS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(truncated, 802));
    nmo_chunk_close(truncated);
    nmo_chunk_set_file_context(truncated, &read_context);

    nmo_ref_t previous_destinations[] = {nmo_ref_from_raw(902)};
    nmo_parameterout_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_parameterout_vtable.create(
        &failed, NULL, NULL));
    failed.base.type_guid = CKPGUID_INT;
    failed.base.mode = CKPARAM_MODE_BUFFER;
    failed.base.has_state = true;
    uint8_t old_byte = 0xabu;
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &failed.base.buffer_data, &old_byte));
    failed.owner = nmo_ref_from_raw(901);
    failed.destination_ids = previous_destinations;
    failed.destination_count = 1;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_parameterout_deserialize(
        &failed, truncated, NULL, &deserialize_context));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_INT, failed.base.type_guid));
    ASSERT_EQ(CKPARAM_MODE_BUFFER, failed.base.mode);
    ASSERT_EQ(1u, failed.base.buffer_data.count);
    ASSERT_EQ(0xabu, NMO_ARRAY_DATA(
        uint8_t, &failed.base.buffer_data)[0]);
    ASSERT_EQ(901u, failed.owner.raw_id);
    ASSERT_EQ(previous_destinations, failed.destination_ids);
    ASSERT_EQ(1u, failed.destination_count);
    ASSERT_EQ(902u, failed.destination_ids[0].raw_id);

    nmo_chunk_t *invalid_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(invalid_count);
    invalid_count->class_id = NMO_CID_PARAMETEROUT;
    invalid_count->data_version = 8;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(invalid_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        invalid_count, CK_STATESAVE_PARAMETEROUT_DESTINATIONS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(invalid_count, -1));
    nmo_chunk_close(invalid_count);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_parameterout_deserialize(
        &failed, invalid_count, NULL, &deserialize_context));
    ASSERT_EQ(901u, failed.owner.raw_id);
    ASSERT_EQ(previous_destinations, failed.destination_ids);
    ASSERT_EQ(1u, failed.destination_count);

    nmo_chunk_t *count_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(count_cross_section);
    count_cross_section->class_id = NMO_CID_PARAMETEROUT;
    count_cross_section->data_version = 8;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(count_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        count_cross_section, CK_STATESAVE_PARAMETEROUT_DESTINATIONS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(count_cross_section, 0));
    nmo_chunk_close(count_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_parameterout_deserialize(
        &failed, count_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(901u, failed.owner.raw_id);
    ASSERT_EQ(previous_destinations, failed.destination_ids);
    ASSERT_EQ(1u, failed.destination_count);

    nmo_chunk_t *destinations_trailing_payload = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(destinations_trailing_payload);
    destinations_trailing_payload->class_id = NMO_CID_PARAMETEROUT;
    destinations_trailing_payload->data_version = 8;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(
        destinations_trailing_payload));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        destinations_trailing_payload,
        CK_STATESAVE_PARAMETEROUT_DESTINATIONS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(
        destinations_trailing_payload, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        destinations_trailing_payload, 0x12345678u));
    nmo_chunk_close(destinations_trailing_payload);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_parameterout_deserialize(
        &failed, destinations_trailing_payload, NULL,
        &deserialize_context));
    ASSERT_EQ(901u, failed.owner.raw_id);
    ASSERT_EQ(previous_destinations, failed.destination_ids);
    ASSERT_EQ(1u, failed.destination_count);

    nmo_chunk_t *cross_section_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_count);
    cross_section_count->class_id = NMO_CID_PARAMETEROUT;
    cross_section_count->data_version = 8;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_count, CK_STATESAVE_PARAMETEROUT_DESTINATIONS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_count, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_count, 0x7F123456u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_count, 0));
    nmo_chunk_close(cross_section_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_parameterout_deserialize(
        &failed, cross_section_count, NULL, &deserialize_context));
    nmo_chunk_parser_state_t *parser =
        (nmo_chunk_parser_state_t *)cross_section_count->parser_state;
    ASSERT_NOT_NULL(parser);
    ASSERT_EQ(parser->prev_identifier_pos + 3u, parser->current_pos);
    ASSERT_EQ(901u, failed.owner.raw_id);
    ASSERT_EQ(previous_destinations, failed.destination_ids);
    ASSERT_EQ(1u, failed.destination_count);

    nmo_parameterout_state_t invalid = {0};
    invalid.destination_count = 1;
    nmo_chunk_t *partial = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(partial);
    partial->class_id = NMO_CID_PARAMETEROUT;
    partial->data_version = 8;
    partial->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_parameterout_serialize(
        &invalid, partial, NULL, &serialize_context));
    ASSERT_EQ(0u, nmo_chunk_get_data_size(partial));

    nmo_parameterout_state_t oversized;
    ASSERT_EQ(NMO_OK, nmo_parameterout_vtable.create(
        &oversized, NULL, NULL));
    nmo_ref_t oversized_destination = nmo_ref_from_raw(805);
    oversized.destination_ids = &oversized_destination;
    oversized.destination_count = (uint32_t)INT32_MAX + 1u;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED,
              nmo_parameterout_vtable.validate(
                  &oversized, &parameterout_type, NULL));
    nmo_chunk_t *oversized_target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(oversized_target);
    oversized_target->class_id = NMO_CID_PARAMETEROUT;
    oversized_target->data_version = 8;
    oversized_target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(oversized_target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        oversized_target, 0x87654321u));
    nmo_chunk_close(oversized_target);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_parameterout_serialize(
        &oversized, oversized_target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(oversized_target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(oversized_target));
    uint32_t oversized_marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(
        oversized_target, &oversized_marker));
    ASSERT_EQ(0x87654321u, oversized_marker);
    oversized.destination_ids = NULL;
    oversized.destination_count = 0;
    nmo_parameterout_vtable.destroy(&oversized, NULL, NULL);

    nmo_ref_t invalid_destinations[] = {
        nmo_ref_from_raw(803),
        nmo_ref_from_id(999),
    };
    nmo_parameterout_state_t invalid_ref;
    ASSERT_EQ(NMO_OK, nmo_parameterout_vtable.create(
        &invalid_ref, NULL, NULL));
    invalid_ref.owner = nmo_ref_from_raw(804);
    invalid_ref.destination_ids = invalid_destinations;
    invalid_ref.destination_count = 2;
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_PARAMETEROUT;
    target->data_version = 8;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_parameterout_serialize(
        &invalid_ref, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_parameterout_vtable.destroy(&source, NULL, NULL);
    nmo_parameterout_vtable.destroy(&copied, NULL, NULL);
    nmo_parameterout_vtable.destroy(&aliased_copy, NULL, NULL);
    nmo_parameterout_vtable.destroy(&loaded, NULL, NULL);
    nmo_parameterout_vtable.destroy(&reloaded, NULL, NULL);
    nmo_parameterout_vtable.destroy(
        &empty_sections_loaded, NULL, NULL);
    nmo_parameterout_vtable.destroy(&failed, NULL, NULL);
    nmo_parameterout_vtable.destroy(&invalid_ref, NULL, NULL);
    nmo_parameterout_vtable.destroy(&failing_copy_source, NULL, NULL);
    nmo_parameterout_vtable.destroy(&preserved_copy, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, parameteroperation_refs_round_trip_and_failure_is_atomic) {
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

    nmo_parameteroperation_state_t source;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_vtable.create(
        &source, NULL, NULL));
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE, source.base.visibility_flags);
    ASSERT_TRUE(source.has_in1);
    ASSERT_TRUE(source.has_in2);
    ASSERT_TRUE(source.has_out);
    source.operation_guid = (nmo_guid_t){0x12345678u, 0x9ABCDEF0u};
    source.in1.ref = nmo_ref_from_raw(710);
    source.in2.ref = nmo_ref_from_raw(711);
    source.out.ref = nmo_ref_from_raw(712);
    source.has_in1 = 1;
    source.has_in2 = 1;
    source.has_out = 1;
    source.in1.chunk = nmo_chunk_create(arena);
    source.in2.chunk = nmo_chunk_create(arena);
    source.out.chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(source.in1.chunk);
    ASSERT_NOT_NULL(source.in2.chunk);
    ASSERT_NOT_NULL(source.out.chunk);
    nmo_chunk_t *operation_chunks[] = {
        source.in1.chunk, source.in2.chunk, source.out.chunk,
    };
    for (uint32_t i = 0; i < 3; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(operation_chunks[i]));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
            operation_chunks[i], 0x100u + i));
        nmo_chunk_close(operation_chunks[i]);
    }

    nmo_parameteroperation_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_vtable.create(
        &copied, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_vtable.copy(
        &source, &copied, NULL, arena));
    ASSERT_NE(source.in1.chunk, copied.in1.chunk);
    ASSERT_NE(source.in2.chunk, copied.in2.chunk);
    ASSERT_NE(source.out.chunk, copied.out.chunk);
    ASSERT_TRUE(nmo_parameteroperation_vtable.equals(&source, &copied));
    ASSERT_EQ(nmo_parameteroperation_vtable.hash(&source),
              nmo_parameteroperation_vtable.hash(&copied));

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_PARAMETEROPERATION;
    first->data_version = 8;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        first, CK_STATESAVE_OPERATIONNEWDATA));
    nmo_chunk_set_file_context(first, &read_context);

    nmo_parameteroperation_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_vtable.create(
        &loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(710u, loaded.in1.ref.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.in1.ref.state);
    ASSERT_EQ(711u, loaded.in2.ref.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.in2.ref.state);
    ASSERT_EQ(712u, loaded.out.ref.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.out.ref.state);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_PARAMETEROPERATION;
    second->data_version = 8;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_parameteroperation_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_vtable.create(
        &reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    ASSERT_EQ(710u, reloaded.in1.ref.raw_id);
    ASSERT_EQ(711u, reloaded.in2.ref.raw_id);
    ASSERT_EQ(712u, reloaded.out.ref.raw_id);

    nmo_chunk_t *legacy_version = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_version);
    source.legacy_prefix_ref = nmo_ref_from_raw(709);
    legacy_version->class_id = NMO_CID_PARAMETEROPERATION;
    legacy_version->data_version = 4;
    legacy_version->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(legacy_version, &write_context);
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_serialize(
        &source, legacy_version, NULL, &serialize_context));
    nmo_chunk_close(legacy_version);
    nmo_chunk_set_file_context(legacy_version, &read_context);
    nmo_parameteroperation_state_t legacy_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_vtable.create(
        &legacy_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_deserialize(
        &legacy_loaded, legacy_version, NULL, &deserialize_context));
    ASSERT_EQ(709u, legacy_loaded.legacy_prefix_ref.raw_id);
    ASSERT_TRUE(legacy_loaded.has_legacy_prefix);
    ASSERT_EQ(NMO_REF_UNRESOLVED,
              legacy_loaded.legacy_prefix_ref.state);
    ASSERT_EQ(710u, legacy_loaded.in1.ref.raw_id);
    ASSERT_EQ(711u, legacy_loaded.in2.ref.raw_id);
    ASSERT_EQ(712u, legacy_loaded.out.ref.raw_id);

    nmo_chunk_t *legacy_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_saved);
    legacy_saved->class_id = NMO_CID_PARAMETEROPERATION;
    legacy_saved->data_version = 4;
    legacy_saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(legacy_saved, &write_context);
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_serialize(
        &legacy_loaded, legacy_saved, NULL, &serialize_context));
    nmo_chunk_close(legacy_saved);
    nmo_chunk_set_file_context(legacy_saved, &read_context);
    nmo_parameteroperation_state_t legacy_reloaded;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_vtable.create(
        &legacy_reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_deserialize(
        &legacy_reloaded, legacy_saved, NULL, &deserialize_context));
    ASSERT_EQ(709u, legacy_reloaded.legacy_prefix_ref.raw_id);
    ASSERT_EQ(710u, legacy_reloaded.in1.ref.raw_id);
    ASSERT_EQ(711u, legacy_reloaded.in2.ref.raw_id);
    ASSERT_EQ(712u, legacy_reloaded.out.ref.raw_id);

    nmo_chunk_t *lossy_legacy_target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(lossy_legacy_target);
    lossy_legacy_target->class_id = NMO_CID_PARAMETEROPERATION;
    lossy_legacy_target->data_version = 8;
    lossy_legacy_target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(lossy_legacy_target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        lossy_legacy_target, 0x12345678u));
    nmo_chunk_close(lossy_legacy_target);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED,
              nmo_parameteroperation_serialize(
                  &legacy_loaded, lossy_legacy_target, NULL,
                  &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(lossy_legacy_target));
    source.legacy_prefix_ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);

    nmo_parameteroperation_state_t default_source;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_vtable.create(
        &default_source, NULL, NULL));
    nmo_chunk_t *default_version = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(default_version);
    default_version->class_id = NMO_CID_PARAMETEROPERATION;
    default_version->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_serialize(
        &default_source, default_version, NULL, &serialize_context));
    ASSERT_EQ(NMO_CHUNK_DATA_VERSION_CURRENT,
              nmo_chunk_get_data_version(default_version));
    nmo_chunk_close(default_version);
    size_t default_section_dwords = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        default_version, CK_STATESAVE_OPERATIONNEWDATA,
        &default_section_dwords));
    ASSERT_EQ(6u, default_section_dwords);
    nmo_parameteroperation_state_t default_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_vtable.create(
        &default_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_deserialize(
        &default_loaded, default_version, NULL, &deserialize_context));
    ASSERT_TRUE(default_loaded.has_in1);
    ASSERT_TRUE(default_loaded.has_in2);
    ASSERT_TRUE(default_loaded.has_out);
    ASSERT_FALSE(default_loaded.has_legacy_prefix);

    nmo_chunk_t *legacy_null_prefix = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_null_prefix);
    legacy_null_prefix->class_id = NMO_CID_PARAMETEROPERATION;
    legacy_null_prefix->data_version = 0;
    legacy_null_prefix->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy_null_prefix));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_null_prefix, CK_STATESAVE_OPERATIONNEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        legacy_null_prefix, (nmo_guid_t){21u, 22u}));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        legacy_null_prefix, 4u));
    for (size_t i = 0; i < 4u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
            legacy_null_prefix, NMO_OBJECT_ID_NONE));
    }
    nmo_chunk_close(legacy_null_prefix);
    nmo_parameteroperation_state_t legacy_null_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_vtable.create(
        &legacy_null_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_deserialize(
        &legacy_null_loaded, legacy_null_prefix, NULL,
        &deserialize_context));
    ASSERT_TRUE(legacy_null_loaded.has_legacy_prefix);

    nmo_chunk_t *legacy_null_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_null_saved);
    legacy_null_saved->class_id = NMO_CID_PARAMETEROPERATION;
    legacy_null_saved->data_version = 0;
    legacy_null_saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_serialize(
        &legacy_null_loaded, legacy_null_saved, NULL,
        &serialize_context));
    ASSERT_EQ(0u, nmo_chunk_get_data_version(legacy_null_saved));
    nmo_chunk_close(legacy_null_saved);
    size_t legacy_null_dwords = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        legacy_null_saved, CK_STATESAVE_OPERATIONNEWDATA,
        &legacy_null_dwords));
    ASSERT_EQ(7u, legacy_null_dwords);

    nmo_parameteroperation_state_t short_source = source;
    short_source.has_in2 = 0;
    short_source.has_out = 0;
    nmo_chunk_t *short_sequence = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(short_sequence);
    short_sequence->class_id = NMO_CID_PARAMETEROPERATION;
    short_sequence->data_version = 8;
    short_sequence->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(short_sequence, &write_context);
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_serialize(
        &short_source, short_sequence, NULL, &serialize_context));
    nmo_chunk_close(short_sequence);
    nmo_chunk_set_file_context(short_sequence, &read_context);
    nmo_parameteroperation_state_t short_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_vtable.create(
        &short_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_deserialize(
        &short_loaded, short_sequence, NULL, &deserialize_context));
    ASSERT_EQ(1u, short_loaded.has_in1);
    ASSERT_EQ(0u, short_loaded.has_in2);
    ASSERT_EQ(0u, short_loaded.has_out);
    ASSERT_EQ(710u, short_loaded.in1.ref.raw_id);

    nmo_chunk_t *invalid_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(invalid_count);
    invalid_count->class_id = NMO_CID_PARAMETEROPERATION;
    invalid_count->data_version = 8;
    invalid_count->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(invalid_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        invalid_count, CK_STATESAVE_OPERATIONNEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        invalid_count, (nmo_guid_t){1u, 2u}));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(invalid_count, 4));
    for (nmo_object_id_t id = 800; id < 804; ++id) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
            invalid_count, id));
    }
    nmo_chunk_close(invalid_count);
    nmo_chunk_set_file_context(invalid_count, &read_context);

    nmo_parameteroperation_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_vtable.create(
        &failed, NULL, NULL));
    failed.base.visibility_flags = NMO_CKOBJECT_HIERARCHICAL;
    failed.operation_guid = (nmo_guid_t){3u, 4u};
    failed.in1.ref = nmo_ref_from_raw(901);
    failed.in2.ref = nmo_ref_from_raw(902);
    failed.out.ref = nmo_ref_from_raw(903);
    failed.has_in1 = 1;
    failed.has_in2 = 1;
    failed.has_out = 1;
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_parameteroperation_deserialize(
        &failed, invalid_count, NULL, &deserialize_context));
    ASSERT_EQ(NMO_CKOBJECT_HIERARCHICAL, failed.base.visibility_flags);
    ASSERT_EQ(3u, failed.operation_guid.d1);
    ASSERT_EQ(4u, failed.operation_guid.d2);
    ASSERT_EQ(901u, failed.in1.ref.raw_id);
    ASSERT_EQ(902u, failed.in2.ref.raw_id);
    ASSERT_EQ(903u, failed.out.ref.raw_id);

    nmo_chunk_t *cross_section_refs = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_refs);
    cross_section_refs->class_id = NMO_CID_PARAMETEROPERATION;
    cross_section_refs->data_version = 8;
    cross_section_refs->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_refs));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_refs, CK_STATESAVE_OPERATIONNEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        cross_section_refs, (nmo_guid_t){1u, 2u}));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        cross_section_refs, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_refs, 0x7F123456u));
    nmo_chunk_close(cross_section_refs);
    nmo_chunk_set_file_context(cross_section_refs, &read_context);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_parameteroperation_deserialize(
        &failed, cross_section_refs, NULL, &deserialize_context));
    nmo_chunk_parser_state_t *parser =
        (nmo_chunk_parser_state_t *)cross_section_refs->parser_state;
    ASSERT_NOT_NULL(parser);
    ASSERT_EQ(parser->prev_identifier_pos + 5u, parser->current_pos);
    ASSERT_EQ(3u, failed.operation_guid.d1);
    ASSERT_EQ(4u, failed.operation_guid.d2);
    ASSERT_EQ(901u, failed.in1.ref.raw_id);
    ASSERT_EQ(902u, failed.in2.ref.raw_id);
    ASSERT_EQ(903u, failed.out.ref.raw_id);

    nmo_chunk_t *missing_sequence_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_sequence_count);
    missing_sequence_count->class_id = NMO_CID_PARAMETEROPERATION;
    missing_sequence_count->data_version = 8;
    missing_sequence_count->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_sequence_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_sequence_count, CK_STATESAVE_OPERATIONNEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        missing_sequence_count, (nmo_guid_t){1u, 2u}));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_sequence_count, 0));
    nmo_chunk_close(missing_sequence_count);
    nmo_chunk_set_file_context(missing_sequence_count, &read_context);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_parameteroperation_deserialize(
        &failed, missing_sequence_count, NULL, &deserialize_context));
    ASSERT_EQ(3u, failed.operation_guid.d1);
    ASSERT_EQ(4u, failed.operation_guid.d2);
    ASSERT_EQ(901u, failed.in1.ref.raw_id);
    ASSERT_EQ(902u, failed.in2.ref.raw_id);
    ASSERT_EQ(903u, failed.out.ref.raw_id);

    nmo_chunk_t *trailing_sequence = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_sequence);
    trailing_sequence->class_id = NMO_CID_PARAMETEROPERATION;
    trailing_sequence->data_version = 8;
    trailing_sequence->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing_sequence));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_sequence, CK_STATESAVE_OPERATIONNEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        trailing_sequence, (nmo_guid_t){1u, 2u}));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        trailing_sequence, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        trailing_sequence, 0x12345678u));
    nmo_chunk_close(trailing_sequence);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_parameteroperation_deserialize(
        &failed, trailing_sequence, NULL, &deserialize_context));
    ASSERT_EQ(NMO_CKOBJECT_HIERARCHICAL, failed.base.visibility_flags);
    ASSERT_EQ(3u, failed.operation_guid.d1);
    ASSERT_EQ(4u, failed.operation_guid.d2);
    ASSERT_EQ(901u, failed.in1.ref.raw_id);
    ASSERT_EQ(902u, failed.in2.ref.raw_id);
    ASSERT_EQ(903u, failed.out.ref.raw_id);

    nmo_parameteroperation_state_t invalid = source;
    invalid.out.ref = nmo_ref_from_id(999);
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_PARAMETEROPERATION;
    target->data_version = 8;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_parameteroperation_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_parameteroperation_vtable.destroy(&source, NULL, NULL);
    nmo_parameteroperation_vtable.destroy(&copied, NULL, NULL);
    nmo_parameteroperation_vtable.destroy(&loaded, NULL, NULL);
    nmo_parameteroperation_vtable.destroy(&reloaded, NULL, NULL);
    nmo_parameteroperation_vtable.destroy(&legacy_loaded, NULL, NULL);
    nmo_parameteroperation_vtable.destroy(&legacy_reloaded, NULL, NULL);
    nmo_parameteroperation_vtable.destroy(&short_loaded, NULL, NULL);
    nmo_parameteroperation_vtable.destroy(&failed, NULL, NULL);
    nmo_parameteroperation_vtable.destroy(&invalid, NULL, NULL);
    nmo_parameteroperation_vtable.destroy(&default_source, NULL, NULL);
    nmo_parameteroperation_vtable.destroy(&default_loaded, NULL, NULL);
    nmo_parameteroperation_vtable.destroy(&legacy_null_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, parameter_refs_require_layout_classes) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NOT_NULL(arena);
    nmo_type_registry_t *types = nmo_type_registry_create(arena);
    ASSERT_NOT_NULL(types);
    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(types));
    ASSERT_EQ(NMO_OK, nmo_register_object_types(types));
    nmo_object_repository_t *repository =
        nmo_object_repository_create(NULL);
    ASSERT_NOT_NULL(repository);

    nmo_object_t *wrong_input = nmo_object_create(
        NULL, 1701u, NMO_CID_PARAMETEROUT);
    nmo_object_t *valid_input = nmo_object_create(
        NULL, 1702u, NMO_CID_PARAMETERIN);
    nmo_object_t *wrong_output = nmo_object_create(
        NULL, 1703u, NMO_CID_PARAMETERLOCAL);
    nmo_object_t *operation_owner = nmo_object_create(
        NULL, 1704u, NMO_CID_PARAMETEROPERATION);
    nmo_object_t *wrong_parameter_value = nmo_object_create(
        NULL, 1705u, NMO_CID_PARAMETEROUT);
    nmo_object_t *valid_parameter_value = nmo_object_create(
        NULL, 1706u, NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(wrong_input);
    ASSERT_NOT_NULL(valid_input);
    ASSERT_NOT_NULL(wrong_output);
    ASSERT_NOT_NULL(operation_owner);
    ASSERT_NOT_NULL(wrong_parameter_value);
    ASSERT_NOT_NULL(valid_parameter_value);
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(
        wrong_input, CKPGUID_PARAMETEROUT));
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(
        valid_input, CKPGUID_PARAMETERIN));
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(
        wrong_output, CKPGUID_PARAMETERLOCAL));
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(
        operation_owner, CKPGUID_PARAMETEROPERATION));
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(
        wrong_parameter_value, CKPGUID_PARAMETEROUT));
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(
        valid_parameter_value, CKPGUID_3DENTITY));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(
        repository, &wrong_input));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(
        repository, &valid_input));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(
        repository, &wrong_output));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(
        repository, &operation_owner));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(
        repository, &wrong_parameter_value));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(
        repository, &valid_parameter_value));

    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 701u, 1701u));
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 702u, 1702u));
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 703u, 1703u));
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 704u, 1704u));
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 705u, 1705u));
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 706u, 1706u));

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_PARAMETEROPERATION;
    chunk->data_version = 8;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        chunk, CK_STATESAVE_OPERATIONNEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        chunk, (nmo_guid_t){1u, 2u}));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(chunk, 3u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(chunk, 701u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(chunk, 702u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(chunk, 703u));
    nmo_chunk_close(chunk);
    nmo_chunk_file_context_t file_context = {
        .file_to_runtime = file_to_runtime,
        .ref_tokens = nmo_object_repository_ref_tokens(repository),
    };
    nmo_chunk_set_file_context(chunk, &file_context);
    nmo_type_runtime_t type_runtime = {.types = types, .ops = NULL};
    nmo_deserialize_context_t context = nmo_deserialize_context_create(
        arena, repository, &type_runtime, NMO_DESER_FLAG_FILE_MODE);

    nmo_parameteroperation_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_vtable.create(
        &loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_deserialize(
        &loaded, chunk, NULL, &context));
    ASSERT_EQ(NMO_REF_CLASS_MISMATCH, loaded.in1.ref.state);
    ASSERT_EQ(1701u, loaded.in1.ref.id);
    ASSERT_EQ(NMO_REF_RESOLVED, loaded.in2.ref.state);
    ASSERT_EQ(1702u, loaded.in2.ref.id);
    ASSERT_EQ(NMO_REF_CLASS_MISMATCH, loaded.out.ref.state);
    ASSERT_EQ(1703u, loaded.out.ref.id);

    nmo_chunk_t *owned_input = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(owned_input);
    owned_input->class_id = NMO_CID_PARAMETERIN;
    owned_input->data_version = 8;
    owned_input->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(owned_input));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        owned_input, CK_STATESAVE_PARAMETERIN_DEFAULTDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        owned_input, (nmo_guid_t){3u, 4u}));
    /* CKParameterIn::Load: the second reference is the shared source, the
     * third the direct out source. */
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(owned_input, 704u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        owned_input, NMO_OBJECT_ID_NONE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(owned_input, 701u));
    nmo_chunk_close(owned_input);
    nmo_chunk_set_file_context(owned_input, &file_context);

    nmo_parameterin_state_t owned_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(
        &owned_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterin_deserialize(
        &owned_loaded, owned_input, NULL, &context));
    ASSERT_EQ(NMO_REF_RESOLVED, owned_loaded.owner.state);
    ASSERT_EQ(1704u, owned_loaded.owner.id);
    ASSERT_EQ(NMO_REF_RESOLVED, owned_loaded.source.state);
    ASSERT_EQ(1701u, owned_loaded.source.id);
    ASSERT_FALSE(owned_loaded.is_shared);

    nmo_chunk_t *shared_input = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(shared_input);
    shared_input->class_id = NMO_CID_PARAMETERIN;
    shared_input->data_version = 8;
    shared_input->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(shared_input));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        shared_input, CK_STATESAVE_PARAMETERIN_DATASHARED));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        shared_input, (nmo_guid_t){5u, 6u}));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(shared_input, 701u));
    nmo_chunk_close(shared_input);
    nmo_chunk_set_file_context(shared_input, &file_context);

    nmo_parameterin_state_t shared_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(
        &shared_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterin_deserialize(
        &shared_loaded, shared_input, NULL, &context));
    ASSERT_TRUE(shared_loaded.is_shared);
    ASSERT_EQ(NMO_REF_CLASS_MISMATCH, shared_loaded.source.state);
    ASSERT_EQ(1701u, shared_loaded.source.id);

    nmo_chunk_t *direct_input = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(direct_input);
    direct_input->class_id = NMO_CID_PARAMETERIN;
    direct_input->data_version = 8;
    direct_input->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(direct_input));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        direct_input, CK_STATESAVE_PARAMETERIN_DATASOURCE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        direct_input, (nmo_guid_t){7u, 8u}));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(direct_input, 702u));
    nmo_chunk_close(direct_input);
    nmo_chunk_set_file_context(direct_input, &file_context);

    nmo_parameterin_state_t direct_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameterin_vtable.create(
        &direct_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterin_deserialize(
        &direct_loaded, direct_input, NULL, &context));
    ASSERT_FALSE(direct_loaded.is_shared);
    ASSERT_EQ(NMO_REF_CLASS_MISMATCH, direct_loaded.source.state);
    ASSERT_EQ(1702u, direct_loaded.source.id);

    nmo_chunk_t *parameter_out = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(parameter_out);
    parameter_out->class_id = NMO_CID_PARAMETEROUT;
    parameter_out->data_version = 8;
    parameter_out->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(parameter_out));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        parameter_out, CK_STATESAVE_PARAMETEROUT_OWNER));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(parameter_out, 704u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        parameter_out, CK_STATESAVE_PARAMETEROUT_DESTINATIONS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(parameter_out, 3));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(parameter_out, 701u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(parameter_out, 702u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(parameter_out, 703u));
    nmo_chunk_close(parameter_out);
    nmo_chunk_set_file_context(parameter_out, &file_context);

    nmo_parameterout_state_t output_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameterout_vtable.create(
        &output_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterout_deserialize(
        &output_loaded, parameter_out, NULL, &context));
    ASSERT_EQ(NMO_REF_NONE, output_loaded.owner.state);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, output_loaded.owner.id);
    ASSERT_EQ(3u, output_loaded.destination_count);
    ASSERT_EQ(NMO_REF_RESOLVED, output_loaded.destination_ids[0].state);
    ASSERT_EQ(1701u, output_loaded.destination_ids[0].id);
    ASSERT_EQ(NMO_REF_CLASS_MISMATCH,
              output_loaded.destination_ids[1].state);
    ASSERT_EQ(1702u, output_loaded.destination_ids[1].id);
    ASSERT_EQ(NMO_REF_RESOLVED, output_loaded.destination_ids[2].state);
    ASSERT_EQ(1703u, output_loaded.destination_ids[2].id);

    nmo_chunk_t *wrong_parameter = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(wrong_parameter);
    wrong_parameter->class_id = NMO_CID_PARAMETER;
    wrong_parameter->data_version = 8;
    wrong_parameter->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(wrong_parameter));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(wrong_parameter, 0x40u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        wrong_parameter, CKPGUID_3DENTITY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(wrong_parameter, 2u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        wrong_parameter, 705u));
    nmo_chunk_close(wrong_parameter);
    nmo_chunk_set_file_context(wrong_parameter, &file_context);

    nmo_parameter_state_t wrong_parameter_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameter_vtable.create(
        &wrong_parameter_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameter_deserialize(
        &wrong_parameter_loaded, wrong_parameter, NULL, &context));
    ASSERT_EQ(NMO_REF_CLASS_MISMATCH,
              wrong_parameter_loaded.object_ref.state);
    ASSERT_EQ(1705u, wrong_parameter_loaded.object_ref.id);
    ASSERT_EQ(705u, wrong_parameter_loaded.object_ref.raw_id);

    nmo_chunk_t *valid_parameter = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(valid_parameter);
    valid_parameter->class_id = NMO_CID_PARAMETER;
    valid_parameter->data_version = 8;
    valid_parameter->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(valid_parameter));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(valid_parameter, 0x40u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        valid_parameter, CKPGUID_3DENTITY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(valid_parameter, 2u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        valid_parameter, 706u));
    nmo_chunk_close(valid_parameter);
    nmo_chunk_set_file_context(valid_parameter, &file_context);

    nmo_parameter_state_t valid_parameter_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameter_vtable.create(
        &valid_parameter_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameter_deserialize(
        &valid_parameter_loaded, valid_parameter, NULL, &context));
    ASSERT_EQ(NMO_REF_RESOLVED, valid_parameter_loaded.object_ref.state);
    ASSERT_EQ(1706u, valid_parameter_loaded.object_ref.id);

    nmo_parameteroperation_vtable.destroy(&loaded, NULL, NULL);
    nmo_parameterin_vtable.destroy(&owned_loaded, NULL, NULL);
    nmo_parameterin_vtable.destroy(&shared_loaded, NULL, NULL);
    nmo_parameterin_vtable.destroy(&direct_loaded, NULL, NULL);
    nmo_parameterout_vtable.destroy(&output_loaded, NULL, NULL);
    nmo_parameter_vtable.destroy(&wrong_parameter_loaded, NULL, NULL);
    nmo_parameter_vtable.destroy(&valid_parameter_loaded, NULL, NULL);
    nmo_object_repository_destroy(repository);
    nmo_type_registry_destroy(types);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, parameteroperation_legacy_sections_are_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_NONE,
        CK_STATESAVE_OPERATIONDEFAULTDATA |
        CK_STATESAVE_OPERATIONINPUTS |
        CK_STATESAVE_OPERATIONOUTPUT);

    nmo_parameteroperation_state_t source;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_vtable.create(
        &source, NULL, NULL));
    source.owner = nmo_ref_from_raw(720);
    source.in1.ref = nmo_ref_from_raw(721);
    source.in2.ref = nmo_ref_from_raw(722);
    source.out.ref = nmo_ref_from_raw(723);
    source.has_owner = 1;
    source.has_in1 = 1;
    source.has_in2 = 1;
    source.has_out = 1;

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_PARAMETEROPERATION;
    chunk->data_version = 8;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_serialize(
        &source, chunk, NULL, &serialize_context));
    nmo_chunk_close(chunk);

    nmo_parameteroperation_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_vtable.create(
        &loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_deserialize(
        &loaded, chunk, NULL, NULL));
    ASSERT_EQ(720u, loaded.owner.raw_id);
    ASSERT_EQ(721u, loaded.in1.ref.raw_id);
    ASSERT_EQ(722u, loaded.in2.ref.raw_id);
    ASSERT_EQ(723u, loaded.out.ref.raw_id);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_PARAMETEROPERATION;
    truncated->data_version = 8;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_OPERATIONINPUTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(truncated, 801));
    nmo_chunk_close(truncated);

    loaded.in1.ref = nmo_ref_from_raw(911);
    loaded.in2.ref = nmo_ref_from_raw(912);
    loaded.has_in1 = 1;
    loaded.has_in2 = 1;
    ASSERT_NE(NMO_OK, nmo_parameteroperation_deserialize(
        &loaded, truncated, NULL, NULL));
    ASSERT_EQ(911u, loaded.in1.ref.raw_id);
    ASSERT_EQ(912u, loaded.in2.ref.raw_id);
    ASSERT_EQ(1u, loaded.has_in1);
    ASSERT_EQ(1u, loaded.has_in2);

    nmo_chunk_t *output_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(output_cross_section);
    output_cross_section->class_id = NMO_CID_PARAMETEROPERATION;
    output_cross_section->data_version = 8;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(output_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        output_cross_section, CK_STATESAVE_OPERATIONOUTPUT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        output_cross_section, 823));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(output_cross_section, 0));
    nmo_chunk_close(output_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_parameteroperation_deserialize(
        &loaded, output_cross_section, NULL, NULL));
    ASSERT_EQ(911u, loaded.in1.ref.raw_id);
    ASSERT_EQ(912u, loaded.in2.ref.raw_id);
    ASSERT_EQ(1u, loaded.has_in1);
    ASSERT_EQ(1u, loaded.has_in2);

    nmo_chunk_t *inputs_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(inputs_cross_section);
    inputs_cross_section->class_id = NMO_CID_PARAMETEROPERATION;
    inputs_cross_section->data_version = 8;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(inputs_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        inputs_cross_section, CK_STATESAVE_OPERATIONINPUTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        inputs_cross_section, 821));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk(inputs_cross_section, NULL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        inputs_cross_section, 822));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(inputs_cross_section, 0));
    nmo_chunk_close(inputs_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_parameteroperation_deserialize(
        &loaded, inputs_cross_section, NULL, NULL));
    ASSERT_EQ(911u, loaded.in1.ref.raw_id);
    ASSERT_EQ(912u, loaded.in2.ref.raw_id);
    ASSERT_EQ(1u, loaded.has_in1);
    ASSERT_EQ(1u, loaded.has_in2);

    nmo_chunk_t *legacy_file = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_file);
    legacy_file->class_id = NMO_CID_PARAMETEROPERATION;
    legacy_file->data_version = 8;
    legacy_file->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy_file));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_file, CK_STATESAVE_OPERATIONOP));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(
        legacy_file, (nmo_guid_t){31u, 32u}));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_file, CK_STATESAVE_OPERATIONDEFAULTDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(legacy_file, 820));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_file, CK_STATESAVE_OPERATIONOUTPUT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(legacy_file, 823));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_file, CK_STATESAVE_OPERATIONINPUTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(legacy_file, 821));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(legacy_file, 822));
    nmo_chunk_close(legacy_file);

    nmo_parameteroperation_state_t legacy_file_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_vtable.create(
        &legacy_file_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_deserialize(
        &legacy_file_loaded, legacy_file, NULL, NULL));
    ASSERT_FALSE(legacy_file_loaded.has_new_data);
    ASSERT_TRUE(legacy_file_loaded.has_operation);
    ASSERT_TRUE(legacy_file_loaded.has_owner);
    ASSERT_TRUE(legacy_file_loaded.has_out);
    ASSERT_TRUE(legacy_file_loaded.has_in1);
    ASSERT_TRUE(legacy_file_loaded.has_in2);
    ASSERT_EQ(820u, legacy_file_loaded.owner.raw_id);
    ASSERT_EQ(821u, legacy_file_loaded.in1.ref.raw_id);
    ASSERT_EQ(822u, legacy_file_loaded.in2.ref.raw_id);
    ASSERT_EQ(823u, legacy_file_loaded.out.ref.raw_id);

    nmo_chunk_t *legacy_file_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_file_saved);
    legacy_file_saved->class_id = NMO_CID_PARAMETEROPERATION;
    legacy_file_saved->data_version = 8;
    legacy_file_saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_serialize(
        &legacy_file_loaded, legacy_file_saved, NULL, NULL));
    nmo_chunk_close(legacy_file_saved);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        legacy_file_saved, CK_STATESAVE_OPERATIONNEWDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        legacy_file_saved, CK_STATESAVE_OPERATIONOP));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        legacy_file_saved, CK_STATESAVE_OPERATIONDEFAULTDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        legacy_file_saved, CK_STATESAVE_OPERATIONOUTPUT));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        legacy_file_saved, CK_STATESAVE_OPERATIONINPUTS));

    nmo_parameteroperation_state_t legacy_file_reloaded;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_vtable.create(
        &legacy_file_reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_deserialize(
        &legacy_file_reloaded, legacy_file_saved, NULL, NULL));
    ASSERT_TRUE(nmo_parameteroperation_vtable.equals(
        &legacy_file_loaded, &legacy_file_reloaded));

    const struct {
        uint32_t identifier;
        size_t payload_dwords;
    } file_trailing_cases[] = {
        {CK_STATESAVE_OPERATIONOP, 2u},
        {CK_STATESAVE_OPERATIONDEFAULTDATA, 1u},
        {CK_STATESAVE_OPERATIONOUTPUT, 1u},
        {CK_STATESAVE_OPERATIONINPUTS, 2u},
    };
    for (size_t i = 0;
         i < sizeof(file_trailing_cases) / sizeof(file_trailing_cases[0]);
         ++i) {
        nmo_chunk_t *trailing = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(trailing);
        trailing->class_id = NMO_CID_PARAMETEROPERATION;
        trailing->data_version = 8;
        trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            trailing, file_trailing_cases[i].identifier));
        for (size_t j = 0; j < file_trailing_cases[i].payload_dwords; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0x12345678u));
        nmo_chunk_close(trailing);
        ASSERT_EQ(NMO_ERR_INVALID_FORMAT,
                  nmo_parameteroperation_deserialize(
                      &legacy_file_loaded, trailing, NULL, NULL));
        ASSERT_EQ(820u, legacy_file_loaded.owner.raw_id);
        ASSERT_EQ(821u, legacy_file_loaded.in1.ref.raw_id);
        ASSERT_EQ(822u, legacy_file_loaded.in2.ref.raw_id);
        ASSERT_EQ(823u, legacy_file_loaded.out.ref.raw_id);
    }

    const struct {
        uint32_t identifier;
        size_t payload_dwords;
    } nonfile_trailing_cases[] = {
        {CK_STATESAVE_OPERATIONOP, 2u},
        {CK_STATESAVE_OPERATIONDEFAULTDATA, 1u},
        {CK_STATESAVE_OPERATIONOUTPUT, 2u},
        {CK_STATESAVE_OPERATIONINPUTS, 4u},
    };
    for (size_t i = 0;
         i < sizeof(nonfile_trailing_cases) /
             sizeof(nonfile_trailing_cases[0]);
         ++i) {
        nmo_chunk_t *trailing = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(trailing);
        trailing->class_id = NMO_CID_PARAMETEROPERATION;
        trailing->data_version = 8;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            trailing, nonfile_trailing_cases[i].identifier));
        for (size_t j = 0; j < nonfile_trailing_cases[i].payload_dwords; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0x12345678u));
        nmo_chunk_close(trailing);
        ASSERT_EQ(NMO_ERR_INVALID_FORMAT,
                  nmo_parameteroperation_deserialize(
                      &loaded, trailing, NULL, NULL));
        ASSERT_EQ(720u, loaded.owner.raw_id);
        ASSERT_EQ(911u, loaded.in1.ref.raw_id);
        ASSERT_EQ(912u, loaded.in2.ref.raw_id);
        ASSERT_EQ(723u, loaded.out.ref.raw_id);
    }

    nmo_chunk_t *empty_file = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(empty_file);
    empty_file->class_id = NMO_CID_PARAMETEROPERATION;
    empty_file->data_version = 8;
    empty_file->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(empty_file));
    nmo_chunk_close(empty_file);
    nmo_parameteroperation_state_t empty_file_loaded;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_vtable.create(
        &empty_file_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_deserialize(
        &empty_file_loaded, empty_file, NULL, NULL));
    ASSERT_FALSE(empty_file_loaded.has_new_data);
    ASSERT_FALSE(empty_file_loaded.has_operation);
    nmo_chunk_t *empty_file_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(empty_file_saved);
    empty_file_saved->class_id = NMO_CID_PARAMETEROPERATION;
    empty_file_saved->data_version = 8;
    empty_file_saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_parameteroperation_serialize(
        &empty_file_loaded, empty_file_saved, NULL, NULL));
    nmo_chunk_close(empty_file_saved);
    ASSERT_EQ(0u, nmo_chunk_get_data_size(empty_file_saved));

    nmo_parameteroperation_vtable.destroy(&source, NULL, NULL);
    nmo_parameteroperation_vtable.destroy(&loaded, NULL, NULL);
    nmo_parameteroperation_vtable.destroy(
        &legacy_file_loaded, NULL, NULL);
    nmo_parameteroperation_vtable.destroy(
        &legacy_file_reloaded, NULL, NULL);
    nmo_parameteroperation_vtable.destroy(
        &empty_file_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, parameterout_refs_round_trip_and_failure_is_atomic);
    REGISTER_TEST(chunk_id_remap, parameteroperation_refs_round_trip_and_failure_is_atomic);
    REGISTER_TEST(chunk_id_remap, parameter_refs_require_layout_classes);
    REGISTER_TEST(chunk_id_remap, parameteroperation_legacy_sections_are_atomic);
TEST_MAIN_END()
