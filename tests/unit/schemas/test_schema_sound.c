#include "schema_test_helpers.h"

TEST(chunk_id_remap, wavesound_unresolved_attachment_round_trips_raw_id) {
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
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_wavesound_state_t source;
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(&source, NULL, NULL));
    source.has_data2 = 1;
    source.attached_object = nmo_ref_from_raw(633);

    nmo_chunk_t *first = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first);
    first->class_id = NMO_CID_WAVESOUND;
    first->chunk_version = NMO_CHUNK_VERSION4;
    first->data_version = 7;
    first->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first, &write_context);
    ASSERT_EQ(NMO_OK, nmo_wavesound_serialize(
        &source, first, NULL, &serialize_context));
    nmo_chunk_close(first);
    nmo_chunk_set_file_context(first, &read_context);

    nmo_wavesound_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_wavesound_deserialize(&loaded, first, NULL, NULL));
    ASSERT_EQ(633u, loaded.attached_object.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded.attached_object.state);

    nmo_chunk_t *second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second);
    second->class_id = NMO_CID_WAVESOUND;
    second->chunk_version = NMO_CHUNK_VERSION4;
    second->data_version = 7;
    second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second, &write_context);
    ASSERT_EQ(NMO_OK, nmo_wavesound_serialize(
        &loaded, second, NULL, &serialize_context));
    nmo_chunk_close(second);
    nmo_chunk_set_file_context(second, &read_context);

    nmo_wavesound_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_wavesound_deserialize(&reloaded, second, NULL, NULL));
    ASSERT_EQ(633u, reloaded.attached_object.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded.attached_object.state);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_WAVESOUND;
    truncated->chunk_version = NMO_CHUNK_VERSION4;
    truncated->data_version = 7;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_WAVSOUNDDATA2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated, 0x55u));
    nmo_chunk_close(truncated);
    nmo_chunk_set_file_context(truncated, &read_context);

    nmo_wavesound_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(&failed, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &failed.base.base, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &failed.base.base.scripts, 899));
    failed.has_data2 = 1;
    failed.priority = 9.0f;
    failed.attached_object = nmo_ref_from_raw(634);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_wavesound_deserialize(
        &failed, truncated, NULL, &deserialize_context));
    ASSERT_TRUE(failed.has_data2);
    ASSERT_EQ(9.0f, failed.priority);
    ASSERT_EQ(634u, failed.attached_object.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, failed.attached_object.state);
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &failed.base.base.scripts, 0));

    nmo_wavesound_state_t invalid;
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(&invalid, NULL, NULL));
    invalid.has_data2 = 1;
    invalid.attached_object = nmo_ref_from_id(999);
    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_WAVESOUND;
    target->chunk_version = NMO_CHUNK_VERSION4;
    target->data_version = 7;
    target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(target, &write_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_wavesound_serialize(
        &invalid, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_wavesound_vtable.destroy(&source, NULL, NULL);
    nmo_wavesound_vtable.destroy(&loaded, NULL, NULL);
    nmo_wavesound_vtable.destroy(&reloaded, NULL, NULL);
    nmo_array_dispose(&failed.base.base.scripts);
    nmo_array_dispose(&failed.base.base.attributes);
    nmo_array_dispose(&failed.base.base.legacy_attributes);
    nmo_wavesound_vtable.destroy(&failed, NULL, NULL);
    nmo_wavesound_vtable.destroy(&invalid, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, wavesound_data_stays_in_identifier_section) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    const nmo_vector_t position = {1.0f, 2.0f, 3.0f};
    const nmo_vector_t direction = {0.0f, 1.0f, 0.0f};

    nmo_chunk_t *background = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(background);
    background->class_id = NMO_CID_WAVESOUND;
    background->data_version = 2;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(background));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        background, CK_STATESAVE_WAVSOUNDDATA2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        background, CK_WAVESOUND_BACKGROUND));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(background, 0.5f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(background, 0u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(background, 0u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(background, 0.75f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(background, 0.25f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(background, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(background, 0.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(background, 0x7F123456u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(background, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(background, 2.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(background, 3.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(background, 4.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(background, 5.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(background, 6u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(background, 700));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_buffer(
        background, &position, sizeof(position)));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_buffer(
        background, &direction, sizeof(direction)));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(background, 0));
    nmo_chunk_close(background);

    nmo_wavesound_state_t background_state;
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(
        &background_state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_wavesound_deserialize(
        &background_state, background, NULL, NULL));
    ASSERT_EQ(CK_WAVESOUND_BACKGROUND,
              background_state.state_flags & CK_WAVESOUND_ALLTYPE);
    ASSERT_EQ(360.0f, background_state.cone_in_angle); /* no 3D block: the constructor's */
    ASSERT_EQ(NMO_OBJECT_ID_NONE, background_state.attached_object.raw_id);

    nmo_chunk_t *point = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(point);
    point->class_id = NMO_CID_WAVESOUND;
    point->data_version = 2;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(point));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        point, CK_STATESAVE_WAVSOUNDDATA2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(point, CK_WAVESOUND_POINT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(point, 0.5f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(point, 0u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(point, 0u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(point, 0.75f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(point, 0.25f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(point, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(point, 0.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(point, 0x7F123456u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(point, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(point, 2.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(point, 3.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(point, 4.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(point, 5.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(point, 6u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(point, 701));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_buffer(
        point, &position, sizeof(position)));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_buffer(
        point, &direction, sizeof(direction)));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(point, 0));
    nmo_chunk_close(point);

    nmo_wavesound_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(&failed, NULL, NULL));
    failed.has_data2 = 1;
    failed.priority = 9.0f;
    failed.attached_object = nmo_ref_from_raw(702);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_wavesound_deserialize(
        &failed, point, NULL, NULL));
    ASSERT_EQ(9.0f, failed.priority);
    ASSERT_EQ(702u, failed.attached_object.raw_id);

    nmo_chunk_t *modern = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(modern);
    modern->class_id = NMO_CID_WAVESOUND;
    modern->data_version = 3;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(modern));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        modern, CK_STATESAVE_WAVSOUNDDATA2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(modern, CK_WAVESOUND_POINT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(modern, 0.5f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(modern, 0.75f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(modern, 0.25f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(modern, 1.0f));
    for (int i = 0; i < 3; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(modern, 0.0f));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(modern, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(modern, 2.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(modern, 3.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(modern, 4.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(modern, 5.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(modern, 6u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(modern, 703));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_buffer(
        modern, &position, sizeof(position)));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_buffer(
        modern, &direction, sizeof(direction)));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(modern, 0x7F654321u));
    nmo_chunk_close(modern);

    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_wavesound_deserialize(
        &failed, modern, NULL, NULL));
    ASSERT_EQ(9.0f, failed.priority);
    ASSERT_EQ(702u, failed.attached_object.raw_id);

    nmo_wavesound_vtable.destroy(&background_state, NULL, NULL);
    nmo_wavesound_vtable.destroy(&failed, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, wavesound_legacy_data2_round_trips_unknown_words) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);

    uint32_t words[20];
    for (size_t i = 0; i < 20u; ++i) {
        words[i] = 0x10000000u + (uint32_t)i;
    }
    words[8] = 7u;

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_WAVESOUND;
    truncated->data_version = 1;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_WAVSOUNDDATA2));
    for (size_t i = 0; i < 19u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated, words[i]));
    }
    nmo_chunk_close(truncated);

    nmo_wavesound_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(&failed, NULL, NULL));
    failed.state_flags = 0x12345678u;
    failed.legacy_data2_words[0] = 0x87654321u;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_wavesound_deserialize(
        &failed, truncated, NULL, NULL));
    ASSERT_EQ(0x12345678u, failed.state_flags);
    ASSERT_EQ(0x87654321u, failed.legacy_data2_words[0]);

    nmo_chunk_t *legacy = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy);
    legacy->class_id = NMO_CID_WAVESOUND;
    legacy->data_version = 1;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy, CK_STATESAVE_WAVSOUNDDATA2));
    for (size_t i = 0; i < 20u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy, words[i]));
    }
    nmo_chunk_close(legacy);

    nmo_wavesound_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_wavesound_deserialize(
        &loaded, legacy, NULL, NULL));
    ASSERT_TRUE(loaded.has_data2);
    ASSERT_TRUE((loaded.state_flags & CK_WAVESOUND_LOOPED) != 0u);
    ASSERT_EQ(0, memcmp(words, loaded.legacy_data2_words, sizeof(words)));

    nmo_chunk_t *saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved);
    saved->class_id = NMO_CID_WAVESOUND;
    saved->data_version = 1;
    saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_wavesound_serialize(
        &loaded, saved, NULL, NULL));
    nmo_chunk_close(saved);

    size_t section_dwords = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        saved, CK_STATESAVE_WAVSOUNDDATA2, &section_dwords));
    ASSERT_EQ(20u, section_dwords);
    for (size_t i = 0; i < 20u; ++i) {
        uint32_t word = 0u;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(saved, &word));
        ASSERT_EQ(i == 8u ? 1u : words[i], word);
    }

    loaded.state_flags &= ~CK_WAVESOUND_LOOPED;
    nmo_chunk_t *normalized = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(normalized);
    normalized->class_id = NMO_CID_WAVESOUND;
    normalized->data_version = 1;
    normalized->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_wavesound_serialize(
        &loaded, normalized, NULL, NULL));
    nmo_chunk_close(normalized);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        normalized, CK_STATESAVE_WAVSOUNDDATA2, &section_dwords));
    ASSERT_EQ(20u, section_dwords);
    for (size_t i = 0; i < 20u; ++i) {
        uint32_t word = 0u;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(normalized, &word));
        ASSERT_EQ(i == 8u ? 0u : words[i], word);
    }

    nmo_wavesound_vtable.destroy(&failed, NULL, NULL);
    nmo_wavesound_vtable.destroy(&loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, wavesound_serializer_matches_version_two_layouts) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(runtime_to_file);
    nmo_chunk_file_context_t write_context = {
        .runtime_to_file = runtime_to_file,
    };

    nmo_wavesound_state_t source;
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(&source, NULL, NULL));
    source.has_data2 = 1;
    source.state_flags = CK_WAVESOUND_BACKGROUND;
    source.priority = 0.25f;
    source.gain = 0.5f;
    source.pan = -0.75f;
    source.pitch = 1.25f;
    source.attached_object = nmo_ref_from_id(999u);
    source.version2_reserved_words[0] = 0x11111111u;
    source.version2_reserved_words[1] = 0x22222222u;
    source.version2_reserved_words[2] = 0x33333333u;

    nmo_chunk_t *background = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(background);
    background->class_id = NMO_CID_WAVESOUND;
    background->data_version = 2;
    background->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(background, &write_context);
    ASSERT_EQ(NMO_OK, nmo_wavesound_serialize(
        &source, background, NULL, NULL));
    nmo_chunk_close(background);

    size_t section_dwords = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        background, CK_STATESAVE_WAVSOUNDDATA2, &section_dwords));
    ASSERT_EQ(8u, section_dwords);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(background));
    nmo_wavesound_state_t background_loaded;
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(
        &background_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_wavesound_deserialize(
        &background_loaded, background, NULL, NULL));
    ASSERT_EQ(CK_WAVESOUND_BACKGROUND,
              background_loaded.state_flags & CK_WAVESOUND_ALLTYPE);
    ASSERT_EQ(0.25f, background_loaded.priority);
    ASSERT_EQ(0.5f, background_loaded.gain);
    ASSERT_EQ(-0.75f, background_loaded.pan);
    ASSERT_EQ(1.25f, background_loaded.pitch);
    ASSERT_EQ(0x11111111u,
              background_loaded.version2_reserved_words[0]);
    ASSERT_EQ(0x22222222u,
              background_loaded.version2_reserved_words[1]);
    ASSERT_EQ(0x33333333u,
              background_loaded.version2_reserved_words[2]);
    ASSERT_EQ(NMO_OBJECT_ID_NONE,
              background_loaded.attached_object.raw_id);

    source.state_flags = CK_WAVESOUND_POINT;
    source.cone_in_angle = 0.1f;
    source.cone_out_angle = 0.2f;
    source.cone_out_gain = 0.3f;
    source.min_distance = 2.0f;
    source.max_distance = 20.0f;
    source.distance_behavior = 3u;
    source.attached_object = nmo_ref_from_raw(701u);
    source.position = (nmo_vector_t){1.0f, 2.0f, 3.0f};
    source.direction = (nmo_vector_t){0.0f, 1.0f, 0.0f};
    source.version2_reserved_words[3] = 0x44444444u;
    source.version2_reserved_words[4] = 0x55555555u;
    source.version2_reserved_words[5] = 0x66666666u;

    nmo_chunk_t *point = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(point);
    point->class_id = NMO_CID_WAVESOUND;
    point->data_version = 2;
    point->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(point, &write_context);
    ASSERT_EQ(NMO_OK, nmo_wavesound_serialize(
        &source, point, NULL, NULL));
    nmo_chunk_close(point);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        point, CK_STATESAVE_WAVSOUNDDATA2, &section_dwords));
    ASSERT_EQ(26u, section_dwords);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(point));

    nmo_wavesound_state_t point_loaded;
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(
        &point_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_wavesound_deserialize(
        &point_loaded, point, NULL, NULL));
    ASSERT_EQ(CK_WAVESOUND_POINT,
              point_loaded.state_flags & CK_WAVESOUND_ALLTYPE);
    ASSERT_EQ(0.1f, point_loaded.cone_in_angle);
    ASSERT_EQ(0.2f, point_loaded.cone_out_angle);
    ASSERT_EQ(0.3f, point_loaded.cone_out_gain);
    ASSERT_EQ(2.0f, point_loaded.min_distance);
    ASSERT_EQ(20.0f, point_loaded.max_distance);
    ASSERT_EQ(3u, point_loaded.distance_behavior);
    ASSERT_EQ(701u, point_loaded.attached_object.raw_id);
    ASSERT_EQ(1.0f, point_loaded.position.x);
    ASSERT_EQ(2.0f, point_loaded.position.y);
    ASSERT_EQ(3.0f, point_loaded.position.z);
    ASSERT_EQ(0.0f, point_loaded.direction.x);
    ASSERT_EQ(1.0f, point_loaded.direction.y);
    ASSERT_EQ(0.0f, point_loaded.direction.z);
    ASSERT_EQ(0, memcmp(source.version2_reserved_words,
                        point_loaded.version2_reserved_words,
                        sizeof(source.version2_reserved_words)));

    nmo_chunk_t *point_roundtrip = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(point_roundtrip);
    point_roundtrip->class_id = NMO_CID_WAVESOUND;
    point_roundtrip->data_version = 2;
    point_roundtrip->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_wavesound_serialize(
        &point_loaded, point_roundtrip, NULL, NULL));
    nmo_chunk_close(point_roundtrip);
    nmo_wavesound_state_t point_reloaded;
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(
        &point_reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_wavesound_deserialize(
        &point_reloaded, point_roundtrip, NULL, NULL));
    ASSERT_EQ(0, memcmp(point_loaded.version2_reserved_words,
                        point_reloaded.version2_reserved_words,
                        sizeof(point_loaded.version2_reserved_words)));

    nmo_wavesound_state_t point_copy;
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(
        &point_copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.copy(
        &point_loaded, &point_copy, NULL, arena));
    ASSERT_TRUE(nmo_wavesound_vtable.equals(
        &point_loaded, &point_copy));
    ASSERT_EQ(nmo_wavesound_vtable.hash(&point_loaded),
              nmo_wavesound_vtable.hash(&point_copy));
    point_copy.version2_reserved_words[5] ^= 1u;
    ASSERT_FALSE(nmo_wavesound_vtable.equals(
        &point_loaded, &point_copy));

    nmo_chunk_t *modern_target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(modern_target);
    modern_target->class_id = NMO_CID_WAVESOUND;
    modern_target->data_version = 3;
    modern_target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(modern_target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        modern_target, 0xABCD1234u));
    nmo_chunk_close(modern_target);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_wavesound_serialize(
        &point_loaded, modern_target, NULL, NULL));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(modern_target));

    memset(source.version2_reserved_words, 0,
           sizeof(source.version2_reserved_words));
    source.modern_reserved_words[0] = 0x77777777u;
    source.modern_reserved_words[1] = 0x88888888u;
    source.modern_reserved_words[2] = 0x99999999u;
    source.modern_reserved_words[3] = 0xAAAAAAAAu;
    ASSERT_EQ(NMO_OK, nmo_wavesound_serialize(
        &source, modern_target, NULL, NULL));
    nmo_chunk_close(modern_target);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        modern_target, CK_STATESAVE_WAVSOUNDDATA2, &section_dwords));
    ASSERT_EQ(24u, section_dwords);
    nmo_wavesound_state_t modern_loaded;
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(
        &modern_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_wavesound_deserialize(
        &modern_loaded, modern_target, NULL, NULL));
    ASSERT_EQ(0, memcmp(source.modern_reserved_words,
                        modern_loaded.modern_reserved_words,
                        sizeof(source.modern_reserved_words)));

    nmo_chunk_t *legacy_target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_target);
    legacy_target->class_id = NMO_CID_WAVESOUND;
    legacy_target->data_version = 2;
    legacy_target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy_target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        legacy_target, 0x1234ABCDu));
    nmo_chunk_close(legacy_target);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_wavesound_serialize(
        &modern_loaded, legacy_target, NULL, NULL));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(legacy_target));

    nmo_chunk_t *default_target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(default_target);
    default_target->class_id = NMO_CID_WAVESOUND;
    default_target->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_wavesound_serialize(
        &modern_loaded, default_target, NULL, NULL));
    ASSERT_EQ(NMO_CHUNK_DATA_VERSION_CURRENT,
              nmo_chunk_get_data_version(default_target));

    nmo_wavesound_vtable.destroy(&source, NULL, NULL);
    nmo_wavesound_vtable.destroy(&background_loaded, NULL, NULL);
    nmo_wavesound_vtable.destroy(&point_loaded, NULL, NULL);
    nmo_wavesound_vtable.destroy(&point_reloaded, NULL, NULL);
    nmo_wavesound_vtable.destroy(&point_copy, NULL, NULL);
    nmo_wavesound_vtable.destroy(&modern_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, sound_family_failures_keep_state_and_target_chunk_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, 0);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_SOUND;
    truncated->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_SOUNDFILENAME));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(truncated, CKSOUND_EXTERNAL));
    nmo_chunk_close(truncated);

    nmo_sound_state_t sound;
    ASSERT_EQ(NMO_OK, nmo_sound_vtable.create(&sound, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&sound.base, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &sound.base.scripts, 899));
    sound.save_options = CKSOUND_INCLUDEORIGINALFILE;
    sound.file_name = "old.wav";
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_sound_deserialize(
        &sound, truncated, NULL, &deserialize_context));
    ASSERT_EQ(CKSOUND_INCLUDEORIGINALFILE, sound.save_options);
    ASSERT_STR_EQ("old.wav", sound.file_name);
    ASSERT_EQ(899u, nmo_beobject_script_array_get_id(
        &sound.base.scripts, 0));

    nmo_chunk_t *sound_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(sound_cross_section);
    sound_cross_section->class_id = NMO_CID_SOUND;
    sound_cross_section->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(sound_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        sound_cross_section, CK_STATESAVE_SOUNDFILENAME));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        sound_cross_section, CKSOUND_EXTERNAL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(sound_cross_section, 8u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        sound_cross_section, 0x44434241u));
    nmo_chunk_close(sound_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_sound_deserialize(
        &sound, sound_cross_section, NULL, &deserialize_context));
    ASSERT_EQ(CKSOUND_INCLUDEORIGINALFILE, sound.save_options);
    ASSERT_STR_EQ("old.wav", sound.file_name);

    nmo_chunk_t *midi_truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(midi_truncated);
    midi_truncated->class_id = NMO_CID_MIDISOUND;
    midi_truncated->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(midi_truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        midi_truncated, CK_STATESAVE_MIDISOUNDFILE));
    nmo_chunk_close(midi_truncated);

    nmo_midisound_state_t midi;
    ASSERT_EQ(NMO_OK, nmo_midisound_vtable.create(&midi, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &midi.base.base, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &midi.base.base.scripts, 898));
    midi.base.file_name = "old.mid";
    midi.has_midi_file_name = 1;
    midi.midi_file_name = "derived.mid";
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_midisound_deserialize(
        &midi, midi_truncated, NULL, &deserialize_context));
    ASSERT_STR_EQ("old.mid", midi.base.file_name);
    ASSERT_TRUE(midi.has_midi_file_name);
    ASSERT_STR_EQ("derived.mid", midi.midi_file_name);
    ASSERT_EQ(898u, nmo_beobject_script_array_get_id(
        &midi.base.base.scripts, 0));

    nmo_chunk_t *midi_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(midi_cross_section);
    midi_cross_section->class_id = NMO_CID_MIDISOUND;
    midi_cross_section->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(midi_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        midi_cross_section, CK_STATESAVE_MIDISOUNDFILE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(midi_cross_section, 8u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        midi_cross_section, 0x44434241u));
    nmo_chunk_close(midi_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_midisound_deserialize(
        &midi, midi_cross_section, NULL, &deserialize_context));
    ASSERT_STR_EQ("old.mid", midi.base.file_name);
    ASSERT_TRUE(midi.has_midi_file_name);
    ASSERT_STR_EQ("derived.mid", midi.midi_file_name);

    nmo_wavesound_state_t wave;
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(&wave, NULL, NULL));
    wave.has_wave_file_name = 1;
    wave.wave_file_name = "old-wave.wav";
    wave.has_duration = 1;
    wave.duration = 2468;

    nmo_chunk_t *wave_file_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(wave_file_cross_section);
    wave_file_cross_section->class_id = NMO_CID_WAVESOUND;
    wave_file_cross_section->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(wave_file_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        wave_file_cross_section, CK_STATESAVE_WAVSOUNDFILE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(wave_file_cross_section, 8u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        wave_file_cross_section, 0x44434241u));
    nmo_chunk_close(wave_file_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_wavesound_deserialize(
        &wave, wave_file_cross_section, NULL, &deserialize_context));
    ASSERT_STR_EQ("old-wave.wav", wave.wave_file_name);
    ASSERT_EQ(2468, wave.duration);

    nmo_chunk_t *wave_duration_cross_section = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(wave_duration_cross_section);
    wave_duration_cross_section->class_id = NMO_CID_WAVESOUND;
    wave_duration_cross_section->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(wave_duration_cross_section));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        wave_duration_cross_section, CK_STATESAVE_WAVSOUNDDURATION));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        wave_duration_cross_section, 2469u));
    nmo_chunk_close(wave_duration_cross_section);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_wavesound_deserialize(
        &wave, wave_duration_cross_section, NULL, &deserialize_context));
    ASSERT_STR_EQ("old-wave.wav", wave.wave_file_name);
    ASSERT_EQ(2468, wave.duration);

    nmo_chunk_t *sound_trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(sound_trailing);
    sound_trailing->class_id = NMO_CID_SOUND;
    sound_trailing->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(sound_trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        sound_trailing, CK_STATESAVE_SOUNDFILENAME));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        sound_trailing, CKSOUND_EXTERNAL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(sound_trailing, "new.wav"));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(sound_trailing, 0x12345678u));
    nmo_chunk_close(sound_trailing);
    /* The engine ignores what follows the name, so the section loads. */
    ASSERT_EQ(NMO_OK, nmo_sound_deserialize(
        &sound, sound_trailing, NULL, &deserialize_context));
    ASSERT_EQ(CKSOUND_EXTERNAL, sound.save_options);
    ASSERT_STR_EQ("new.wav", sound.file_name);

    nmo_chunk_t *midi_trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(midi_trailing);
    midi_trailing->class_id = NMO_CID_MIDISOUND;
    midi_trailing->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(midi_trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        midi_trailing, CK_STATESAVE_MIDISOUNDFILE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(midi_trailing, "new.mid"));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(midi_trailing, 0x12345678u));
    nmo_chunk_close(midi_trailing);
    ASSERT_EQ(NMO_OK, nmo_midisound_deserialize(
        &midi, midi_trailing, NULL, &deserialize_context));
    ASSERT_TRUE(midi.has_midi_file_name);
    ASSERT_STR_EQ("new.mid", midi.midi_file_name);

    nmo_chunk_t *wave_file_trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(wave_file_trailing);
    wave_file_trailing->class_id = NMO_CID_WAVESOUND;
    wave_file_trailing->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(wave_file_trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        wave_file_trailing, CK_STATESAVE_WAVSOUNDFILE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(
        wave_file_trailing, "new-wave.wav"));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        wave_file_trailing, 0x12345678u));
    nmo_chunk_close(wave_file_trailing);
    ASSERT_EQ(NMO_OK, nmo_wavesound_deserialize(
        &wave, wave_file_trailing, NULL, &deserialize_context));
    ASSERT_STR_EQ("new-wave.wav", wave.wave_file_name);

    nmo_chunk_t *wave_duration_trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(wave_duration_trailing);
    wave_duration_trailing->class_id = NMO_CID_WAVESOUND;
    wave_duration_trailing->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(wave_duration_trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        wave_duration_trailing, CK_STATESAVE_WAVSOUNDDURATION));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(wave_duration_trailing, 2469));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        wave_duration_trailing, 0x12345678u));
    nmo_chunk_close(wave_duration_trailing);
    ASSERT_EQ(NMO_OK, nmo_wavesound_deserialize(
        &wave, wave_duration_trailing, NULL, &deserialize_context));
    ASSERT_EQ(2469, wave.duration);

    static const struct {
        uint32_t data_version;
        uint32_t state_flags;
        size_t payload_dwords;
        size_t first_buffer_size_index;
        size_t second_buffer_size_index;
    } data2_cases[] = {
        {3u, CK_WAVESOUND_POINT, 24u, 15u, 19u},
        {2u, CK_WAVESOUND_BACKGROUND, 8u, SIZE_MAX, SIZE_MAX},
        {2u, CK_WAVESOUND_POINT, 26u, 17u, 21u},
        {1u, 0u, 20u, SIZE_MAX, SIZE_MAX},
    };
    for (size_t i = 0; i < sizeof(data2_cases) / sizeof(data2_cases[0]);
         ++i) {
        uint32_t payload[26] = {0};
        payload[0] = data2_cases[i].state_flags;
        if (data2_cases[i].first_buffer_size_index != SIZE_MAX) {
            payload[data2_cases[i].first_buffer_size_index] = 12u;
            payload[data2_cases[i].second_buffer_size_index] = 12u;
        }

        nmo_chunk_t *data2_trailing = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(data2_trailing);
        data2_trailing->class_id = NMO_CID_WAVESOUND;
        data2_trailing->data_version = data2_cases[i].data_version;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(data2_trailing));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            data2_trailing, CK_STATESAVE_WAVSOUNDDATA2));
        for (size_t j = 0; j < data2_cases[i].payload_dwords; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
                data2_trailing, payload[j]));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
            data2_trailing, 0x12345678u));
        nmo_chunk_close(data2_trailing);
        /* Dwords after the DATA2 block are ignored, as the engine does. */
        ASSERT_EQ(NMO_OK, nmo_wavesound_deserialize(
            &wave, data2_trailing, NULL, &deserialize_context));
    }

    fail_after_allocator_state_t allocator_state = {
        .allocation_count = 0,
        .allowed_allocations = 2,
    };
    nmo_allocator_t failing_allocator = nmo_allocator_custom(
        fail_after_alloc, fail_after_free, &allocator_state);
    nmo_arena_t *failing_arena = nmo_arena_create(
        &failing_allocator, 4096);
    ASSERT_NOT_NULL(failing_arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        failing_arena, NULL, 0, 0);
    char large_name[16385];
    memset(large_name, 'A', sizeof(large_name) - 1);
    large_name[sizeof(large_name) - 1] = '\0';
    nmo_sound_state_t source;
    ASSERT_EQ(NMO_OK, nmo_sound_vtable.create(&source, NULL, NULL));
    source.file_name = large_name;

    nmo_chunk_t *target = nmo_chunk_create(failing_arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_SOUND;
    target->data_version = 7;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_sound_serialize(
        &source, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t marker = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &marker));
    ASSERT_EQ(0x12345678u, marker);

    nmo_array_dispose(&sound.base.scripts);
    nmo_array_dispose(&sound.base.attributes);
    nmo_array_dispose(&sound.base.legacy_attributes);
    nmo_array_dispose(&midi.base.base.scripts);
    nmo_array_dispose(&midi.base.base.attributes);
    nmo_array_dispose(&midi.base.base.legacy_attributes);
    nmo_sound_vtable.destroy(&sound, NULL, NULL);
    nmo_midisound_vtable.destroy(&midi, NULL, NULL);
    nmo_wavesound_vtable.destroy(&wave, NULL, NULL);
    nmo_sound_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(failing_arena);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, sound_family_copy_preserves_inherited_and_string_state) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);

    nmo_wavesound_state_t wave;
    nmo_wavesound_state_t wave_copy;
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(&wave, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(
        &wave_copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &wave.base.base.scripts, 101));
    wave.base.save_options = CKSOUND_EXTERNAL;
    wave.base.file_name = "audio/base.wav";
    wave.has_wave_file_name = 1;
    wave.wave_file_name = "audio/wave.wav";
    wave.has_duration = 1;
    wave.duration = 1200;
    wave.has_data2 = 1;
    wave.state_flags = 7;
    wave.priority = 0.75f;
    wave.gain = 0.5f;
    wave.pan = -0.25f;
    wave.pitch = 1.25f;
    wave.cone_in_angle = 0.1f;
    wave.cone_out_angle = 0.2f;
    wave.cone_out_gain = 0.3f;
    wave.min_distance = 2.0f;
    wave.max_distance = 20.0f;
    wave.distance_behavior = 3;
    wave.attached_object = nmo_ref_from_raw(301);
    wave.position = (nmo_vector_t){1.0f, 2.0f, 3.0f};
    wave.direction = (nmo_vector_t){0.0f, 1.0f, 0.0f};
    wave.legacy_data2_words[0] = 0x12345678u;
    wave.legacy_data2_words[8] = 7u;
    wave.legacy_data2_words[19] = 0x87654321u;
    nmo_type_descriptor_t wave_type = {
        .size = sizeof(nmo_wavesound_state_t),
    };

    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.copy(
        &wave, &wave_copy, &wave_type, arena));
    ASSERT_NE(wave.base.base.scripts.data,
              wave_copy.base.base.scripts.data);
    ASSERT_NE(wave.base.file_name, wave_copy.base.file_name);
    ASSERT_NE(wave.wave_file_name, wave_copy.wave_file_name);
    ASSERT_TRUE(nmo_wavesound_vtable.equals(&wave, &wave_copy));
    ASSERT_EQ(nmo_wavesound_vtable.hash(&wave),
              nmo_wavesound_vtable.hash(&wave_copy));
    ASSERT_EQ(0x12345678u, wave_copy.legacy_data2_words[0]);
    ASSERT_EQ(7u, wave_copy.legacy_data2_words[8]);
    ASSERT_EQ(0x87654321u, wave_copy.legacy_data2_words[19]);
    wave_copy.legacy_data2_words[19] ^= 1u;
    ASSERT_FALSE(nmo_wavesound_vtable.equals(&wave, &wave_copy));
    wave_copy.legacy_data2_words[19] ^= 1u;
    ((char *)wave_copy.wave_file_name)[0] = 'X';
    ASSERT_STR_EQ("audio/wave.wav", wave.wave_file_name);
    ASSERT_FALSE(nmo_wavesound_vtable.equals(&wave, &wave_copy));

    nmo_midisound_state_t midi;
    nmo_midisound_state_t midi_copy;
    ASSERT_EQ(NMO_OK, nmo_midisound_vtable.create(&midi, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_midisound_vtable.create(
        &midi_copy, NULL, NULL));
    midi.base.file_name = "music/base.mid";
    midi.has_midi_file_name = 1;
    midi.midi_file_name = "music/derived.mid";
    nmo_type_descriptor_t midi_type = {
        .size = sizeof(nmo_midisound_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_midisound_vtable.copy(
        &midi, &midi_copy, &midi_type, arena));
    ASSERT_NE(midi.base.file_name, midi_copy.base.file_name);
    ASSERT_NE(midi.midi_file_name, midi_copy.midi_file_name);
    ASSERT_TRUE(nmo_midisound_vtable.equals(&midi, &midi_copy));
    ASSERT_EQ(nmo_midisound_vtable.hash(&midi),
              nmo_midisound_vtable.hash(&midi_copy));

    fail_after_allocator_state_t allocator_state = {
        .allowed_allocations = 1,
    };
    nmo_allocator_t failing_allocator = {
        .alloc = fail_after_alloc,
        .free = fail_after_free,
        .user_data = &allocator_state,
    };
    nmo_sound_state_t failing_source;
    nmo_sound_state_t preserved;
    ASSERT_EQ(NMO_OK, nmo_sound_vtable.create(
        &failing_source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_sound_vtable.create(&preserved, NULL, NULL));
    nmo_array_dispose(&failing_source.base.scripts);
    ASSERT_EQ(NMO_OK, nmo_array_init(
        &failing_source.base.scripts, sizeof(nmo_ref_t), 1,
        &failing_allocator));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &failing_source.base.scripts, 401));
    ASSERT_EQ(NMO_OK, nmo_beobject_attribute_array_append(
        &failing_source.base.attributes, 402, 9, NULL));
    failing_source.file_name = "failure.wav";
    allocator_state.allowed_allocations = allocator_state.allocation_count;
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &preserved.base.scripts, 499));
    preserved.save_options = CKSOUND_INCLUDEORIGINALFILE;
    preserved.file_name = "preserved.wav";
    nmo_ref_t *preserved_scripts =
        NMO_ARRAY_DATA(nmo_ref_t, &preserved.base.scripts);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_sound_vtable.copy(
        &failing_source, &preserved, NULL, arena));
    ASSERT_EQ(preserved_scripts, preserved.base.scripts.data);
    ASSERT_EQ(CKSOUND_INCLUDEORIGINALFILE, preserved.save_options);
    ASSERT_STR_EQ("preserved.wav", preserved.file_name);
    ASSERT_EQ(1u, failing_source.base.attributes.count);
    ASSERT_NOT_NULL(failing_source.base.attributes.data);

    nmo_sound_vtable.destroy(&failing_source, NULL, NULL);
    nmo_sound_vtable.destroy(&preserved, NULL, NULL);
    nmo_midisound_vtable.destroy(&midi, NULL, NULL);
    nmo_midisound_vtable.destroy(&midi_copy, NULL, NULL);
    nmo_wavesound_vtable.destroy(&wave, NULL, NULL);
    nmo_wavesound_vtable.destroy(&wave_copy, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, wavesound_unresolved_attachment_round_trips_raw_id);
    REGISTER_TEST(chunk_id_remap, wavesound_data_stays_in_identifier_section);
    REGISTER_TEST(chunk_id_remap, wavesound_legacy_data2_round_trips_unknown_words);
    REGISTER_TEST(chunk_id_remap, wavesound_serializer_matches_version_two_layouts);
    REGISTER_TEST(chunk_id_remap, sound_family_failures_keep_state_and_target_chunk_atomic);
    REGISTER_TEST(chunk_id_remap, sound_family_copy_preserves_inherited_and_string_state);
TEST_MAIN_END()
