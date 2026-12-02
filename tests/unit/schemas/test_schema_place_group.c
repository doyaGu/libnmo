#include "schema_test_helpers.h"

TEST(chunk_id_remap, place_refs_round_trip_and_truncation_is_atomic) {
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

    nmo_place_state_t source;
    ASSERT_EQ(NMO_OK, nmo_place_vtable.create(&source, NULL, NULL));

    nmo_chunk_t *no_context_refs = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(no_context_refs);
    no_context_refs->class_id = NMO_CID_PLACE;
    no_context_refs->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(no_context_refs));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        no_context_refs, CK_STATESAVE_PLACEREFERENCES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        no_context_refs, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
        no_context_refs, 800));
    nmo_chunk_close(no_context_refs);
    nmo_place_state_t no_context_state;
    ASSERT_EQ(NMO_OK, nmo_place_vtable.create(
        &no_context_state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_place_deserialize(
        &no_context_state, no_context_refs, NULL, NULL));
    ASSERT_EQ(1u, no_context_state.references.count);
    ASSERT_EQ(800u, NMO_ARRAY_DATA(
        nmo_ref_t, &no_context_state.references)[0].raw_id);

    nmo_chunk_t *empty_array_sections = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(empty_array_sections);
    empty_array_sections->class_id = NMO_CID_PLACE;
    empty_array_sections->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(empty_array_sections));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        empty_array_sections, CK_STATESAVE_PLACEPORTALS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(empty_array_sections, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        empty_array_sections, CK_STATESAVE_PLACEREFERENCES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        empty_array_sections, 0));
    nmo_chunk_close(empty_array_sections);
    nmo_place_state_t empty_array_state;
    ASSERT_EQ(NMO_OK, nmo_place_vtable.create(
        &empty_array_state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_place_deserialize(
        &empty_array_state, empty_array_sections, NULL,
        &deserialize_context));
    ASSERT_EQ(1u, empty_array_state.has_portals);
    ASSERT_EQ(1u, empty_array_state.has_references);
    nmo_chunk_t *empty_array_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(empty_array_saved);
    empty_array_saved->class_id = NMO_CID_PLACE;
    empty_array_saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_place_serialize(
        &empty_array_state, empty_array_saved, NULL,
        &serialize_context));
    nmo_chunk_close(empty_array_saved);
    size_t empty_section_dwords = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        empty_array_saved, CK_STATESAVE_PLACEPORTALS,
        &empty_section_dwords));
    ASSERT_EQ(1u, empty_section_dwords);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        empty_array_saved, CK_STATESAVE_PLACEREFERENCES,
        &empty_section_dwords));
    ASSERT_EQ(1u, empty_section_dwords);

    source.has_camera = 1;
    source.camera = nmo_ref_from_raw(801);
    source.has_level = 1;
    source.level = nmo_ref_from_raw(802);
    nmo_ref_t ref_a = nmo_ref_from_raw(803);
    nmo_ref_t ref_b = nmo_ref_from_raw(804);
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.references, &ref_a));
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.references, &ref_b));
    nmo_place_portal_entry_t source_portal = {
        .place = nmo_ref_from_raw(817),
        .portal = nmo_ref_from_raw(818),
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.portals, &source_portal));
    source.base.base.base.base.base.visibility_flags = NMO_CKOBJECT_VISIBLE;
    source.base.moveable_flags = VX_MOVEABLE_HIERARCHICALHIDE;
    ASSERT_EQ(NMO_OK, nmo_place_remap_dependencies(&source, NULL, NULL));
    ASSERT_EQ(NMO_CKOBJECT_VISIBLE,
              source.base.base.base.base.base.visibility_flags);
    ASSERT_EQ(VX_MOVEABLE_HIERARCHICALHIDE, source.base.moveable_flags);

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_PLACE;
    first->chunk_version = NMO_CHUNK_VERSION4;
    first->data_version = 7;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_place_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    first->chunk_options &= ~NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &read_context);

    nmo_place_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_place_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_place_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_TRUE(loaded.has_camera);
    ASSERT_EQ(801u, loaded.camera.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.camera.state);
    ASSERT_TRUE(loaded.has_level);
    ASSERT_EQ(802u, loaded.level.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.level.state);
    ASSERT_EQ(2u, loaded.references.count);
    const nmo_ref_t *loaded_refs = NMO_ARRAY_DATA(
        nmo_ref_t, &loaded.references);
    ASSERT_EQ(803u, loaded_refs[0].raw_id);
    ASSERT_EQ(804u, loaded_refs[1].raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded_refs[0].state);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded_refs[1].state);
    ASSERT_EQ(1u, loaded.portals.count);
    const nmo_place_portal_entry_t *loaded_portals = NMO_ARRAY_DATA(
        nmo_place_portal_entry_t, &loaded.portals);
    ASSERT_EQ(817u, loaded_portals[0].place.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded_portals[0].place.state);
    ASSERT_EQ(818u, loaded_portals[0].portal.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded_portals[0].portal.state);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_PLACE;
    second->chunk_version = NMO_CHUNK_VERSION4;
    second->data_version = 7;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_place_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_place_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_place_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_place_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    const nmo_ref_t *reloaded_refs = NMO_ARRAY_DATA(
        nmo_ref_t, &reloaded.references);
    ASSERT_EQ(801u, reloaded.camera.raw_id);
    ASSERT_EQ(802u, reloaded.level.raw_id);
    ASSERT_EQ(2u, reloaded.references.count);
    ASSERT_EQ(803u, reloaded_refs[0].raw_id);
    ASSERT_EQ(804u, reloaded_refs[1].raw_id);
    ASSERT_EQ(1u, reloaded.portals.count);
    const nmo_place_portal_entry_t *reloaded_portals = NMO_ARRAY_DATA(
        nmo_place_portal_entry_t, &reloaded.portals);
    ASSERT_EQ(817u, reloaded_portals[0].place.raw_id);
    ASSERT_EQ(818u, reloaded_portals[0].portal.raw_id);
    nmo_ref_t inherited_script = nmo_ref_from_raw(814);
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &reloaded.base.base.base.scripts, &inherited_script));

    nmo_place_state_t copied;
    nmo_type_descriptor_t place_type = {
        .size = sizeof(nmo_place_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_place_vtable.create(&copied, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_place_vtable.copy(
        &reloaded, &copied, &place_type, arena));
    ASSERT_NE(reloaded.references.data, copied.references.data);
    ASSERT_NE(reloaded.portals.data, copied.portals.data);
    ASSERT_NE(reloaded.base.base.base.scripts.data,
              copied.base.base.base.scripts.data);
    ASSERT_TRUE(nmo_place_vtable.equals(&reloaded, &copied));
    ASSERT_EQ(nmo_place_vtable.hash(&reloaded),
              nmo_place_vtable.hash(&copied));
    NMO_ARRAY_DATA(
        nmo_ref_t, &copied.base.base.base.scripts)[0].raw_id = 815;
    ASSERT_FALSE(nmo_place_vtable.equals(&reloaded, &copied));
    NMO_ARRAY_DATA(
        nmo_ref_t, &copied.base.base.base.scripts)[0].raw_id = 814;
    NMO_ARRAY_DATA(
        nmo_place_portal_entry_t, &copied.portals)[0].portal.raw_id = 819;
    ASSERT_FALSE(nmo_place_vtable.equals(&reloaded, &copied));
    NMO_ARRAY_DATA(
        nmo_place_portal_entry_t, &copied.portals)[0].portal.raw_id = 818;

    nmo_place_state_t copy_failed;
    ASSERT_EQ(NMO_OK, nmo_place_vtable.create(
        &copy_failed, NULL, NULL));
    copy_failed.base.entity_flags = 0x12345678u;
    copy_failed.has_camera = 1;
    copy_failed.camera = nmo_ref_from_raw(812);
    nmo_ref_t previous_reference = nmo_ref_from_raw(813);
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &copy_failed.references, &previous_reference));
    void *previous_references = copy_failed.references.data;
    nmo_allocator_t reference_allocator = reloaded.references.allocator;
    reloaded.references.allocator = nmo_allocator_custom(
        beobject_fail_alloc, beobject_fail_free, NULL);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_place_vtable.copy(
        &reloaded, &copy_failed, &place_type, arena));
    reloaded.references.allocator = reference_allocator;
    ASSERT_EQ(0x12345678u, copy_failed.base.entity_flags);
    ASSERT_TRUE(copy_failed.has_camera);
    ASSERT_EQ(812u, copy_failed.camera.raw_id);
    ASSERT_EQ(previous_references, copy_failed.references.data);
    ASSERT_EQ(1u, copy_failed.references.count);
    ASSERT_EQ(813u, NMO_ARRAY_DATA(
        nmo_ref_t, &copy_failed.references)[0].raw_id);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_PLACE;
    truncated->data_version = 7;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_PLACEREFERENCES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(truncated, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_item(truncated, 805));
    nmo_chunk_close(truncated);

    nmo_place_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_place_vtable.create(&failed, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &failed.base.base.base.scripts, 899));
    nmo_ref_t old_reference = nmo_ref_from_raw(807);
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &failed.references, &old_reference));
    ASSERT_NE(NMO_OK, nmo_place_deserialize(
        &failed, truncated, NULL, &deserialize_context));
    ASSERT_EQ(1u, failed.references.count);
    ASSERT_EQ(807u, NMO_ARRAY_DATA(
        nmo_ref_t, &failed.references)[0].raw_id);
    ASSERT_EQ(NMO_REF_NONE, failed.camera.state);
    ASSERT_EQ(NMO_REF_NONE, failed.level.state);
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &failed.base.base.base.scripts, 0));

    nmo_chunk_t *cross_section_references = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_references);
    cross_section_references->class_id = NMO_CID_PLACE;
    cross_section_references->data_version = 7;
    cross_section_references->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_references));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_references, CK_STATESAVE_PLACEREFERENCES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        cross_section_references, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_references, 0x7F123456u));
    nmo_chunk_close(cross_section_references);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_place_deserialize(
        &failed, cross_section_references, NULL, &deserialize_context));
    nmo_chunk_parser_state_t *parser =
        (nmo_chunk_parser_state_t *)cross_section_references->parser_state;
    ASSERT_NOT_NULL(parser);
    ASSERT_EQ(parser->prev_identifier_pos + 2u, parser->current_pos);
    ASSERT_EQ(1u, failed.references.count);
    ASSERT_EQ(807u, NMO_ARRAY_DATA(
        nmo_ref_t, &failed.references)[0].raw_id);
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &failed.base.base.base.scripts, 0));

    nmo_chunk_t *missing_reference_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_reference_count);
    missing_reference_count->class_id = NMO_CID_PLACE;
    missing_reference_count->data_version = 7;
    missing_reference_count->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_reference_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_reference_count, CK_STATESAVE_PLACEREFERENCES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_reference_count, 0));
    nmo_chunk_close(missing_reference_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_place_deserialize(
        &failed, missing_reference_count, NULL, &deserialize_context));
    ASSERT_EQ(1u, failed.references.count);
    ASSERT_EQ(807u, NMO_ARRAY_DATA(
        nmo_ref_t, &failed.references)[0].raw_id);
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &failed.base.base.base.scripts, 0));

    nmo_chunk_t *references_trailing_payload = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(references_trailing_payload);
    references_trailing_payload->class_id = NMO_CID_PLACE;
    references_trailing_payload->data_version = 7;
    references_trailing_payload->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(
        references_trailing_payload));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        references_trailing_payload, CK_STATESAVE_PLACEREFERENCES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        references_trailing_payload, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        references_trailing_payload, 0x12345678u));
    nmo_chunk_close(references_trailing_payload);
    {
        /* Load reads the fields of the section and ignores the rest. */
        nmo_place_state_t extra_17;
        ASSERT_EQ(NMO_OK, nmo_place_vtable.create(&extra_17, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_place_deserialize(&extra_17, references_trailing_payload, NULL, &deserialize_context));
        nmo_place_vtable.destroy(&extra_17, NULL, NULL);
    }
    ASSERT_EQ(1u, failed.references.count);
    ASSERT_EQ(807u, NMO_ARRAY_DATA(
        nmo_ref_t, &failed.references)[0].raw_id);

    nmo_chunk_t *truncated_camera = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated_camera);
    truncated_camera->class_id = NMO_CID_PLACE;
    truncated_camera->data_version = 7;
    truncated_camera->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated_camera));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated_camera, CK_STATESAVE_PLACECAMERA));
    nmo_chunk_close(truncated_camera);

    nmo_place_state_t failed_camera;
    ASSERT_EQ(NMO_OK, nmo_place_vtable.create(&failed_camera, NULL, NULL));
    failed_camera.has_camera = 1;
    failed_camera.camera = nmo_ref_from_raw(808);
    ASSERT_NE(NMO_OK, nmo_place_deserialize(
        &failed_camera, truncated_camera, NULL, &deserialize_context));
    ASSERT_TRUE(failed_camera.has_camera);
    ASSERT_EQ(808u, failed_camera.camera.raw_id);

    nmo_chunk_t *cross_section_camera = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_camera);
    cross_section_camera->class_id = NMO_CID_PLACE;
    cross_section_camera->data_version = 7;
    cross_section_camera->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_camera));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_camera, CK_STATESAVE_PLACECAMERA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_camera, 0x11223344u));
    nmo_chunk_close(cross_section_camera);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_place_deserialize(
        &failed_camera, cross_section_camera, NULL, &deserialize_context));
    ASSERT_TRUE(failed_camera.has_camera);
    ASSERT_EQ(808u, failed_camera.camera.raw_id);

    nmo_chunk_t *camera_trailing_payload = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(camera_trailing_payload);
    camera_trailing_payload->class_id = NMO_CID_PLACE;
    camera_trailing_payload->data_version = 7;
    camera_trailing_payload->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(camera_trailing_payload));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        camera_trailing_payload, CK_STATESAVE_PLACECAMERA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_id(
        camera_trailing_payload, 801));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        camera_trailing_payload, 0x12345678u));
    nmo_chunk_close(camera_trailing_payload);
    {
        /* Load reads the fields of the section and ignores the rest. */
        nmo_place_state_t extra_18;
        ASSERT_EQ(NMO_OK, nmo_place_vtable.create(&extra_18, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_place_deserialize(&extra_18, camera_trailing_payload, NULL,
        &deserialize_context));
        nmo_place_vtable.destroy(&extra_18, NULL, NULL);
    }
    ASSERT_TRUE(failed_camera.has_camera);
    ASSERT_EQ(808u, failed_camera.camera.raw_id);

    nmo_chunk_t *truncated_portal = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated_portal);
    truncated_portal->class_id = NMO_CID_PLACE;
    truncated_portal->data_version = 7;
    truncated_portal->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated_portal));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated_portal, CK_STATESAVE_PLACEPORTALS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated_portal, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(truncated_portal, 806));
    nmo_chunk_close(truncated_portal);

    nmo_place_state_t failed_portal;
    ASSERT_EQ(NMO_OK, nmo_place_vtable.create(&failed_portal, NULL, NULL));
    nmo_place_portal_entry_t old_portal = {
        .place = nmo_ref_from_raw(809),
        .portal = nmo_ref_from_raw(810),
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &failed_portal.portals, &old_portal));
    ASSERT_NE(NMO_OK, nmo_place_deserialize(
        &failed_portal, truncated_portal, NULL, &deserialize_context));
    ASSERT_EQ(1u, failed_portal.portals.count);
    ASSERT_EQ(809u, NMO_ARRAY_DATA(
        nmo_place_portal_entry_t, &failed_portal.portals)[0].place.raw_id);

    nmo_chunk_t *missing_portal_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_portal_count);
    missing_portal_count->class_id = NMO_CID_PLACE;
    missing_portal_count->data_version = 7;
    missing_portal_count->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_portal_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_portal_count, CK_STATESAVE_PLACEPORTALS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(missing_portal_count, 0));
    nmo_chunk_close(missing_portal_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_place_deserialize(
        &failed_portal, missing_portal_count, NULL, &deserialize_context));
    ASSERT_EQ(1u, failed_portal.portals.count);
    ASSERT_EQ(809u, NMO_ARRAY_DATA(
        nmo_place_portal_entry_t, &failed_portal.portals)[0].place.raw_id);
    ASSERT_EQ(810u, NMO_ARRAY_DATA(
        nmo_place_portal_entry_t, &failed_portal.portals)[0].portal.raw_id);

    nmo_chunk_t *portal_trailing_payload = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(portal_trailing_payload);
    portal_trailing_payload->class_id = NMO_CID_PLACE;
    portal_trailing_payload->data_version = 7;
    portal_trailing_payload->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(portal_trailing_payload));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        portal_trailing_payload, CK_STATESAVE_PLACEPORTALS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(portal_trailing_payload, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        portal_trailing_payload, 0x12345678u));
    nmo_chunk_close(portal_trailing_payload);
    {
        /* Load reads the fields of the section and ignores the rest. */
        nmo_place_state_t extra_19;
        ASSERT_EQ(NMO_OK, nmo_place_vtable.create(&extra_19, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_place_deserialize(&extra_19, portal_trailing_payload, NULL,
        &deserialize_context));
        nmo_place_vtable.destroy(&extra_19, NULL, NULL);
    }
    ASSERT_EQ(1u, failed_portal.portals.count);
    ASSERT_EQ(809u, NMO_ARRAY_DATA(
        nmo_place_portal_entry_t,
        &failed_portal.portals)[0].place.raw_id);

    nmo_chunk_t *cross_section_portal = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_portal);
    cross_section_portal->class_id = NMO_CID_PLACE;
    cross_section_portal->data_version = 7;
    cross_section_portal->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_portal));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_portal, CK_STATESAVE_PLACEPORTALS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_portal, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_portal, 0x7F123456u));
    nmo_chunk_close(cross_section_portal);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_place_deserialize(
        &failed_portal, cross_section_portal, NULL, &deserialize_context));
    nmo_chunk_parser_state_t *portal_parser =
        (nmo_chunk_parser_state_t *)cross_section_portal->parser_state;
    ASSERT_NOT_NULL(portal_parser);
    ASSERT_EQ(portal_parser->prev_identifier_pos + 3u,
              portal_parser->current_pos);
    ASSERT_EQ(1u, failed_portal.portals.count);
    ASSERT_EQ(809u, NMO_ARRAY_DATA(
        nmo_place_portal_entry_t, &failed_portal.portals)[0].place.raw_id);
    ASSERT_EQ(810u, NMO_ARRAY_DATA(
        nmo_place_portal_entry_t, &failed_portal.portals)[0].portal.raw_id);

    nmo_place_state_t failed_portal_alloc;
    ASSERT_EQ(NMO_OK, nmo_place_vtable.create(
        &failed_portal_alloc, NULL, NULL));
    failed_portal_alloc.base.entity_flags = 0x87654321u;
    failed_portal_alloc.portals.allocator = nmo_allocator_custom(
        beobject_fail_alloc, beobject_fail_free, NULL);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_place_deserialize(
        &failed_portal_alloc, first, NULL, &deserialize_context));
    ASSERT_EQ(0x87654321u, failed_portal_alloc.base.entity_flags);
    ASSERT_EQ(0u, failed_portal_alloc.portals.count);
    ASSERT_NULL(failed_portal_alloc.portals.data);

    nmo_place_state_t invalid;
    ASSERT_EQ(NMO_OK, nmo_place_vtable.create(&invalid, NULL, NULL));
    nmo_ref_t valid_reference = nmo_ref_from_raw(811);
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &invalid.references, &valid_reference));
    nmo_place_portal_entry_t invalid_portal = {
        .place = nmo_ref_from_raw(812),
        .portal = nmo_ref_from_id(999),
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &invalid.portals, &invalid_portal));
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_PLACE;
    target->data_version = 7;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_place_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_place_state_t oversized;
    ASSERT_EQ(NMO_OK, nmo_place_vtable.create(
        &oversized, NULL, NULL));
    nmo_place_portal_entry_t oversized_portal = {0};
    oversized.portals.data = &oversized_portal;
    oversized.portals.count = (size_t)INT32_MAX + 1u;
    oversized.portals.capacity = oversized.portals.count;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_place_serialize(
        &oversized, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    oversized.portals.data = NULL;
    oversized.portals.count = 0;
    oversized.portals.capacity = 0;

    nmo_ref_t oversized_reference = nmo_ref_from_raw(816);
    oversized.references.data = &oversized_reference;
    oversized.references.count = (size_t)INT32_MAX + 1u;
    oversized.references.capacity = oversized.references.count;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_place_vtable.copy(
        &oversized, &copy_failed, &place_type, arena));
    ASSERT_EQ(0x12345678u, copy_failed.base.entity_flags);
    ASSERT_EQ(previous_references, copy_failed.references.data);
    oversized.references.data = NULL;
    oversized.references.count = 0;
    oversized.references.capacity = 0;

    nmo_place_vtable.destroy(&source, NULL, NULL);
    nmo_place_vtable.destroy(&no_context_state, NULL, NULL);
    nmo_place_vtable.destroy(&empty_array_state, NULL, NULL);
    nmo_place_vtable.destroy(&loaded, NULL, NULL);
    nmo_place_vtable.destroy(&reloaded, NULL, NULL);
    nmo_place_vtable.destroy(&copied, NULL, NULL);
    nmo_place_vtable.destroy(&copy_failed, NULL, NULL);
    nmo_place_vtable.destroy(&failed, NULL, NULL);
    nmo_place_vtable.destroy(&failed_camera, NULL, NULL);
    nmo_place_vtable.destroy(&failed_portal, NULL, NULL);
    nmo_place_vtable.destroy(&failed_portal_alloc, NULL, NULL);
    nmo_place_vtable.destroy(&invalid, NULL, NULL);
    nmo_place_vtable.destroy(&oversized, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, place_child_refs_require_3dentity_class) {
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
        NULL, 1720u, NMO_CID_OBJECT);
    nmo_object_t *valid_derived = nmo_object_create(
        NULL, 1721u, NMO_CID_PLACE);
    ASSERT_NOT_NULL(wrong);
    ASSERT_NOT_NULL(valid_derived);
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(wrong, CKPGUID_OBJECT));
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(
        valid_derived, CKPGUID_PLACE));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repository, &wrong));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(
        repository, &valid_derived));

    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 711u, 1720u));
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 712u, 1721u));
    nmo_chunk_file_context_t file_context = {
        .file_to_runtime = file_to_runtime,
        .ref_tokens = nmo_object_repository_ref_tokens(repository),
    };
    nmo_type_runtime_t type_runtime = {.types = types, .ops = NULL};
    nmo_deserialize_context_t context = nmo_deserialize_context_create(
        arena, repository, &type_runtime, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_PLACE;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        chunk, CK_STATESAVE_PLACEREFERENCES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(chunk, 2u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
        chunk, 711u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
        chunk, 712u));
    nmo_chunk_close(chunk);
    nmo_chunk_set_file_context(chunk, &file_context);

    nmo_place_state_t place;
    ASSERT_EQ(NMO_OK, nmo_place_vtable.create(&place, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_place_deserialize(
        &place, chunk, NULL, &context));
    ASSERT_EQ(2u, place.references.count);
    const nmo_ref_t *refs = NMO_ARRAY_DATA(
        nmo_ref_t, &place.references);
    ASSERT_EQ(NMO_REF_CLASS_MISMATCH, refs[0].state);
    ASSERT_EQ(711u, refs[0].raw_id);
    ASSERT_EQ(1720u, refs[0].id);
    ASSERT_EQ(NMO_REF_RESOLVED, refs[1].state);
    ASSERT_EQ(712u, refs[1].raw_id);
    ASSERT_EQ(1721u, refs[1].id);

    nmo_place_vtable.destroy(&place, NULL, NULL);
    nmo_object_repository_destroy(repository);
    nmo_type_registry_destroy(types);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, group_refs_round_trip_and_failure_is_atomic) {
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

    nmo_group_state_t source;
    ASSERT_EQ(NMO_OK, nmo_group_vtable.create(&source, NULL, NULL));

    nmo_chunk_t *absent_empty = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(absent_empty);
    absent_empty->class_id = NMO_CID_GROUP;
    absent_empty->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_group_serialize(
        &source, absent_empty, NULL, &serialize_context));
    nmo_chunk_close(absent_empty);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        absent_empty, CK_STATESAVE_GROUPALL));

    nmo_chunk_t *explicit_empty = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(explicit_empty);
    explicit_empty->class_id = NMO_CID_GROUP;
    explicit_empty->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(explicit_empty));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        explicit_empty, CK_STATESAVE_GROUPALL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(explicit_empty, 0));
    nmo_chunk_close(explicit_empty);
    nmo_group_state_t explicit_empty_state;
    ASSERT_EQ(NMO_OK, nmo_group_vtable.create(
        &explicit_empty_state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_group_deserialize(
        &explicit_empty_state, explicit_empty, NULL, &deserialize_context));
    ASSERT_EQ(1u, explicit_empty_state.has_group_data);
    nmo_chunk_t *explicit_empty_saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(explicit_empty_saved);
    explicit_empty_saved->class_id = NMO_CID_GROUP;
    explicit_empty_saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_group_serialize(
        &explicit_empty_state, explicit_empty_saved, NULL,
        &serialize_context));
    nmo_chunk_close(explicit_empty_saved);
    size_t explicit_empty_dwords = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        explicit_empty_saved, CK_STATESAVE_GROUPALL,
        &explicit_empty_dwords));
    ASSERT_EQ(1u, explicit_empty_dwords);

    nmo_ref_t ref_a = nmo_ref_from_raw(901);
    nmo_ref_t ref_b = nmo_ref_from_raw(902);
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.object_ids, &ref_a));
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.object_ids, &ref_b));

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_GROUP;
    first->chunk_version = NMO_CHUNK_VERSION4;
    first->data_version = 7;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_group_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_group_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_group_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_group_deserialize(
        &loaded, first, NULL, &deserialize_context));
    ASSERT_EQ(2u, loaded.object_ids.count);
    const nmo_ref_t *loaded_refs = NMO_ARRAY_DATA(
        nmo_ref_t, &loaded.object_ids);
    ASSERT_EQ(901u, loaded_refs[0].raw_id);
    ASSERT_EQ(902u, loaded_refs[1].raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded_refs[0].state);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded_refs[1].state);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_GROUP;
    second->chunk_version = NMO_CHUNK_VERSION4;
    second->data_version = 7;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_group_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_group_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_group_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_group_deserialize(
        &reloaded, second, NULL, &deserialize_context));
    const nmo_ref_t *reloaded_refs = NMO_ARRAY_DATA(
        nmo_ref_t, &reloaded.object_ids);
    ASSERT_EQ(901u, reloaded_refs[0].raw_id);
    ASSERT_EQ(902u, reloaded_refs[1].raw_id);

    nmo_group_state_t copied;
    nmo_type_descriptor_t group_type = {
        .size = sizeof(nmo_group_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_group_vtable.create(&copied, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_group_vtable.copy(
        &reloaded, &copied, &group_type, arena));
    ASSERT_NE(reloaded.object_ids.data, copied.object_ids.data);
    ASSERT_TRUE(nmo_group_vtable.equals(&reloaded, &copied));
    ASSERT_EQ(nmo_group_vtable.hash(&reloaded),
              nmo_group_vtable.hash(&copied));

    nmo_group_state_t copy_failed;
    ASSERT_EQ(NMO_OK, nmo_group_vtable.create(
        &copy_failed, NULL, NULL));
    copy_failed.base.priority = 77;
    nmo_ref_t copy_old_ref = nmo_ref_from_raw(906);
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &copy_failed.object_ids, &copy_old_ref));
    void *copy_old_data = copy_failed.object_ids.data;
    nmo_allocator_t source_allocator = reloaded.object_ids.allocator;
    reloaded.object_ids.allocator = nmo_allocator_custom(
        beobject_fail_alloc, beobject_fail_free, NULL);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_group_vtable.copy(
        &reloaded, &copy_failed, &group_type, arena));
    reloaded.object_ids.allocator = source_allocator;
    ASSERT_EQ(77, copy_failed.base.priority);
    ASSERT_EQ(copy_old_data, copy_failed.object_ids.data);
    ASSERT_EQ(1u, copy_failed.object_ids.count);
    ASSERT_EQ(906u, NMO_ARRAY_DATA(
        nmo_ref_t, &copy_failed.object_ids)[0].raw_id);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_GROUP;
    truncated->data_version = 7;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_GROUPALL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(truncated, 903));
    nmo_chunk_close(truncated);

    nmo_group_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_group_vtable.create(&failed, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &failed.base.scripts, 899));
    nmo_ref_t old_ref = nmo_ref_from_raw(904);
    ASSERT_EQ(NMO_OK, nmo_array_append(&failed.object_ids, &old_ref));
    ASSERT_NE(NMO_OK, nmo_group_deserialize(
        &failed, truncated, NULL, &deserialize_context));
    ASSERT_EQ(1u, failed.object_ids.count);
    ASSERT_EQ(904u, NMO_ARRAY_DATA(
        nmo_ref_t, &failed.object_ids)[0].raw_id);
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &failed.base.scripts, 0));

    nmo_chunk_t *missing_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_count);
    missing_count->class_id = NMO_CID_GROUP;
    missing_count->data_version = 7;
    missing_count->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_count, CK_STATESAVE_GROUPALL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(missing_count, 0));
    nmo_chunk_close(missing_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_group_deserialize(
        &failed, missing_count, NULL, &deserialize_context));
    ASSERT_EQ(1u, failed.object_ids.count);
    ASSERT_EQ(904u, NMO_ARRAY_DATA(
        nmo_ref_t, &failed.object_ids)[0].raw_id);
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &failed.base.scripts, 0));

    nmo_chunk_t *trailing_payload = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(trailing_payload);
    trailing_payload->class_id = NMO_CID_GROUP;
    trailing_payload->data_version = 7;
    trailing_payload->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing_payload));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        trailing_payload, CK_STATESAVE_GROUPALL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(trailing_payload, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        trailing_payload, 0x12345678u));
    nmo_chunk_close(trailing_payload);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_group_deserialize(
        &failed, trailing_payload, NULL, &deserialize_context));
    ASSERT_EQ(1u, failed.object_ids.count);
    ASSERT_EQ(904u, NMO_ARRAY_DATA(
        nmo_ref_t, &failed.object_ids)[0].raw_id);
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &failed.base.scripts, 0));

    nmo_chunk_t *cross_section_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_count);
    cross_section_count->class_id = NMO_CID_GROUP;
    cross_section_count->data_version = 7;
    cross_section_count->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_count, CK_STATESAVE_GROUPALL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_count, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_count, 0x7F123456u));
    nmo_chunk_close(cross_section_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_group_deserialize(
        &failed, cross_section_count, NULL, &deserialize_context));
    nmo_chunk_parser_state_t *parser =
        (nmo_chunk_parser_state_t *)cross_section_count->parser_state;
    ASSERT_NOT_NULL(parser);
    ASSERT_EQ(parser->prev_identifier_pos + 3u, parser->current_pos);
    ASSERT_EQ(1u, failed.object_ids.count);
    ASSERT_EQ(904u, NMO_ARRAY_DATA(
        nmo_ref_t, &failed.object_ids)[0].raw_id);
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &failed.base.scripts, 0));

    nmo_chunk_t *negative = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(negative);
    negative->class_id = NMO_CID_GROUP;
    negative->data_version = 7;
    negative->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(negative));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        negative, CK_STATESAVE_GROUPALL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(negative, -1));
    nmo_chunk_close(negative);

    nmo_group_state_t failed_negative;
    ASSERT_EQ(NMO_OK, nmo_group_vtable.create(&failed_negative, NULL, NULL));
    ASSERT_NE(NMO_OK, nmo_group_deserialize(
        &failed_negative, negative, NULL, &deserialize_context));
    ASSERT_EQ(0u, failed_negative.object_ids.count);

    nmo_group_state_t invalid;
    ASSERT_EQ(NMO_OK, nmo_group_vtable.create(&invalid, NULL, NULL));
    nmo_ref_t valid_ref = nmo_ref_from_raw(905);
    nmo_ref_t invalid_ref = nmo_ref_from_id(999);
    ASSERT_EQ(NMO_OK, nmo_array_append(&invalid.object_ids, &valid_ref));
    ASSERT_EQ(NMO_OK, nmo_array_append(&invalid.object_ids, &invalid_ref));
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_GROUP;
    target->data_version = 7;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_group_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_group_vtable.validate(
        NULL, NULL, NULL));
    size_t valid_count = invalid.object_ids.count;
    invalid.object_ids.count = (size_t)INT32_MAX + 1u;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_group_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    invalid.object_ids.count = valid_count;

    nmo_group_state_t large;
    ASSERT_EQ(NMO_OK, nmo_group_vtable.create(&large, NULL, NULL));
    const size_t large_count = 100001u;
    ASSERT_EQ(NMO_OK, nmo_array_extend(
        &large.object_ids, large_count, NULL));
    nmo_chunk_t *large_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(large_chunk);
    large_chunk->class_id = NMO_CID_GROUP;
    large_chunk->data_version = 7;
    large_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(large_chunk, &write_context);
    ASSERT_EQ(NMO_OK, nmo_group_serialize(
        &large, large_chunk, NULL, &serialize_context));
    nmo_chunk_close(large_chunk);
    nmo_chunk_set_file_context(large_chunk, &read_context);
    nmo_group_state_t large_loaded;
    ASSERT_EQ(NMO_OK, nmo_group_vtable.create(
        &large_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_group_deserialize(
        &large_loaded, large_chunk, NULL, &deserialize_context));
    ASSERT_EQ(large_count, large_loaded.object_ids.count);

    nmo_group_vtable.destroy(&source, NULL, NULL);
    nmo_group_vtable.destroy(&explicit_empty_state, NULL, NULL);
    nmo_group_vtable.destroy(&loaded, NULL, NULL);
    nmo_group_vtable.destroy(&reloaded, NULL, NULL);
    nmo_group_vtable.destroy(&copied, NULL, NULL);
    nmo_group_vtable.destroy(&copy_failed, NULL, NULL);
    nmo_group_vtable.destroy(&failed, NULL, NULL);
    nmo_group_vtable.destroy(&failed_negative, NULL, NULL);
    nmo_group_vtable.destroy(&invalid, NULL, NULL);
    nmo_group_vtable.destroy(&large, NULL, NULL);
    nmo_group_vtable.destroy(&large_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, place_refs_round_trip_and_truncation_is_atomic);
    REGISTER_TEST(chunk_id_remap, place_child_refs_require_3dentity_class);
    REGISTER_TEST(chunk_id_remap, group_refs_round_trip_and_failure_is_atomic);
TEST_MAIN_END()
