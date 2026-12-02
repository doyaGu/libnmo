#include "schema_test_helpers.h"

TEST(chunk_id_remap, bodypart_copy_preserves_inherited_and_own_state) {
    nmo_arena_t *source_arena = nmo_arena_create(NULL, 8192);
    nmo_arena_t *copy_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(source_arena);
    ASSERT_NOT_NULL(copy_arena);

    nmo_bodypart_state_t source;
    nmo_bodypart_state_t copy;
    ASSERT_EQ(NMO_OK, nmo_bodypart_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_bodypart_vtable.create(&copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &source.base.entity.base.base.scripts, 101));
    source.base.entity.mesh_count = 1;
    source.base.entity.mesh_ids = nmo_arena_alloc(
        source_arena, sizeof(*source.base.entity.mesh_ids),
        _Alignof(nmo_ref_t));
    ASSERT_NOT_NULL(source.base.entity.mesh_ids);
    source.base.entity.mesh_ids[0] = nmo_ref_from_raw(201);
    source.has_character = 1;
    source.character = nmo_ref_from_raw(301);
    source.has_rotation_joint = 1;
    source.rotation_joint.flags = 3;
    source.rotation_joint.min.x = -1.0f;
    source.rotation_joint.max.x = 1.0f;
    source.rotation_joint.damping.x = 0.5f;

    nmo_type_descriptor_t bodypart_type = {
        .size = sizeof(nmo_bodypart_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_bodypart_vtable.copy(
        &source, &copy, &bodypart_type, copy_arena));
    ASSERT_NE(source.base.entity.base.base.scripts.data,
              copy.base.entity.base.base.scripts.data);
    ASSERT_NE(source.base.entity.mesh_ids, copy.base.entity.mesh_ids);
    ASSERT_TRUE(nmo_bodypart_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_bodypart_vtable.hash(&source),
              nmo_bodypart_vtable.hash(&copy));

    copy.rotation_joint.damping.x = 0.75f;
    ASSERT_EQ(0.5f, source.rotation_joint.damping.x);
    ASSERT_FALSE(nmo_bodypart_vtable.equals(&source, &copy));

    nmo_bodypart_vtable.destroy(&copy, NULL, NULL);
    nmo_bodypart_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(copy_arena);
    nmo_arena_destroy(source_arena);
}

TEST(chunk_id_remap, character_rejects_cross_section_counts_before_allocation) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t file_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_deserialize_context_t runtime_context =
        nmo_deserialize_context_create(arena, NULL, NULL, 0);

    nmo_character_state_t state;
    ASSERT_EQ(NMO_OK, nmo_character_vtable.create(&state, NULL, NULL));
    nmo_allocator_t body_allocator = state.body_parts.allocator;
    nmo_allocator_t animation_allocator = state.animations.allocator;

    state.body_parts.allocator = nmo_allocator_custom(
        beobject_fail_alloc, beobject_fail_free, NULL);
    nmo_chunk_t *body_parts = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(body_parts);
    body_parts->class_id = NMO_CID_CHARACTER;
    body_parts->data_version = 5;
    body_parts->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(body_parts));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        body_parts, CK_STATESAVE_CHARACTERBODYPARTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(body_parts, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(body_parts, 0x7F123456u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(body_parts, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(body_parts, 0));
    nmo_chunk_close(body_parts);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_character_deserialize(
        &state, body_parts, NULL, &file_context));
    ASSERT_EQ(0u, state.body_parts.count);
    state.body_parts.allocator = body_allocator;

    state.animations.allocator = nmo_allocator_custom(
        beobject_fail_alloc, beobject_fail_free, NULL);
    nmo_chunk_t *animations = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(animations);
    animations->class_id = NMO_CID_CHARACTER;
    animations->data_version = 5;
    animations->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(animations));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        animations, CK_STATESAVE_CHARACTERONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(animations, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(animations, 0x7F123456u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(animations, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(animations, 0));
    nmo_chunk_close(animations);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_character_deserialize(
        &state, animations, NULL, &file_context));
    ASSERT_EQ(0u, state.animations.count);
    state.animations.allocator = animation_allocator;

    state.body_parts.allocator = nmo_allocator_custom(
        beobject_fail_alloc, beobject_fail_free, NULL);
    nmo_chunk_t *runtime_parts = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(runtime_parts);
    runtime_parts->class_id = NMO_CID_CHARACTER;
    runtime_parts->data_version = 4;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(runtime_parts));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        runtime_parts, CK_STATESAVE_CHARACTERSAVEPARTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(runtime_parts, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        runtime_parts, 0x7F123456u));
    for (size_t i = 0; i < 4; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(runtime_parts, 0));
    }
    nmo_chunk_close(runtime_parts);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_character_deserialize(
        &state, runtime_parts, NULL, &runtime_context));
    ASSERT_EQ(0u, state.body_parts.count);
    state.body_parts.allocator = body_allocator;

    state.active_animation = nmo_ref_from_raw(777);

    nmo_chunk_t *missing_body_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_body_count);
    missing_body_count->class_id = NMO_CID_CHARACTER;
    missing_body_count->data_version = 5;
    missing_body_count->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_body_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_body_count, CK_STATESAVE_CHARACTERBODYPARTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(missing_body_count, 0));
    nmo_chunk_close(missing_body_count);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_character_deserialize(
        &state, missing_body_count, NULL, &file_context));
    ASSERT_EQ(777u, state.active_animation.raw_id);

    nmo_chunk_t *short_character_only = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(short_character_only);
    short_character_only->class_id = NMO_CID_CHARACTER;
    short_character_only->data_version = 5;
    short_character_only->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(short_character_only));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        short_character_only, CK_STATESAVE_CHARACTERONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        short_character_only, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(short_character_only, 4));
    for (size_t i = 0; i < 3; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(short_character_only, 0));
    }
    nmo_chunk_close(short_character_only);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_character_deserialize(
        &state, short_character_only, NULL, &file_context));
    ASSERT_EQ(777u, state.active_animation.raw_id);

    nmo_chunk_t *short_legacy_animations = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(short_legacy_animations);
    short_legacy_animations->class_id = NMO_CID_CHARACTER;
    short_legacy_animations->data_version = 4;
    short_legacy_animations->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(short_legacy_animations));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        short_legacy_animations, CK_STATESAVE_CHARACTERANIMATIONS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        short_legacy_animations, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        short_legacy_animations, 0));
    nmo_chunk_close(short_legacy_animations);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_character_deserialize(
        &state, short_legacy_animations, NULL, &file_context));
    ASSERT_EQ(777u, state.active_animation.raw_id);

    nmo_chunk_t *missing_runtime_anim_fields = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_runtime_anim_fields);
    missing_runtime_anim_fields->class_id = NMO_CID_CHARACTER;
    missing_runtime_anim_fields->data_version = 4;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_runtime_anim_fields));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_runtime_anim_fields, CK_STATESAVE_CHARACTERSAVEANIMS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_runtime_anim_fields, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        missing_runtime_anim_fields, 0));
    nmo_chunk_close(missing_runtime_anim_fields);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_character_deserialize(
        &state, missing_runtime_anim_fields, NULL, &runtime_context));
    ASSERT_EQ(777u, state.active_animation.raw_id);

    nmo_chunk_t *missing_root_ref = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(missing_root_ref);
    missing_root_ref->class_id = NMO_CID_CHARACTER;
    missing_root_ref->data_version = 4;
    missing_root_ref->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(missing_root_ref));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        missing_root_ref, CK_STATESAVE_CHARACTERROOT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(missing_root_ref, 0));
    nmo_chunk_close(missing_root_ref);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_character_deserialize(
        &state, missing_root_ref, NULL, &file_context));
    ASSERT_EQ(777u, state.active_animation.raw_id);

    static const struct {
        uint32_t identifier;
        uint32_t data_version;
        bool file_mode;
        size_t payload_dwords;
        uint32_t payload[6];
    } trailing_cases[] = {
        {CK_STATESAVE_CHARACTERBODYPARTS, 4u, true, 1u, {0u}},
        {CK_STATESAVE_CHARACTERANIMATIONS, 4u, true, 3u, {0u, 0u, 0u}},
        {CK_STATESAVE_CHARACTERSAVEANIMS, 4u, false, 3u, {0u, 0u, 0u}},
        {CK_STATESAVE_CHARACTERSAVEPARTS, 4u, false, 1u, {0u}},
        {CK_STATESAVE_CHARACTERROOT, 4u, true, 1u, {0u}},
        {CK_STATESAVE_CHARACTERFLOORREF, 4u, true, 1u, {0u}},
        {CK_STATESAVE_CHARACTERBODYPARTS, 5u, true, 1u, {0u}},
        {CK_STATESAVE_CHARACTERSAVEPARTS, 5u, false, 1u, {0u}},
        {CK_STATESAVE_CHARACTERONLY, 5u, true, 6u,
         {0u, 4u, 0u, 0u, 0u, 0u}},
        {CK_STATESAVE_CHARACTERONLY, 5u, false, 5u,
         {4u, 0u, 0u, 0u, 0u}},
    };
    for (size_t i = 0;
         i < sizeof(trailing_cases) / sizeof(trailing_cases[0]); ++i) {
        nmo_chunk_t *trailing = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(trailing);
        trailing->class_id = NMO_CID_CHARACTER;
        trailing->data_version = trailing_cases[i].data_version;
        if (trailing_cases[i].file_mode) {
            trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            trailing, trailing_cases[i].identifier));
        for (size_t j = 0; j < trailing_cases[i].payload_dwords; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
                trailing, trailing_cases[i].payload[j]));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0x12345678u));
        nmo_chunk_close(trailing);

        nmo_deserialize_context_t *case_context = trailing_cases[i].file_mode
            ? &file_context : &runtime_context;
        {
            /* Load reads the fields of the section and ignores the rest. */
            nmo_character_state_t extra_20;
            ASSERT_EQ(NMO_OK, nmo_character_vtable.create(&extra_20, NULL, NULL));
            ASSERT_EQ(NMO_OK, nmo_character_deserialize(&extra_20, trailing, NULL, case_context));
            nmo_character_vtable.destroy(&extra_20, NULL, NULL);
        }
        ASSERT_EQ(777u, state.active_animation.raw_id);
        ASSERT_EQ(0u, state.body_parts.count);
        ASSERT_EQ(0u, state.animations.count);
    }

    nmo_chunk_t *large_runtime_parts = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(large_runtime_parts);
    large_runtime_parts->class_id = NMO_CID_CHARACTER;
    large_runtime_parts->data_version = 4;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(large_runtime_parts));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        large_runtime_parts, CK_STATESAVE_CHARACTERSAVEPARTS));
    const uint32_t large_count = 10001u;
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        large_runtime_parts, large_count));
    for (uint32_t i = 0; i < large_count; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(
            large_runtime_parts, (nmo_object_id_t)(i + 1u)));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk(
            large_runtime_parts, NULL));
    }
    nmo_chunk_close(large_runtime_parts);
    ASSERT_EQ(NMO_OK, nmo_character_deserialize(
        &state, large_runtime_parts, NULL, &runtime_context));
    ASSERT_EQ((size_t)large_count, state.body_parts.count);
    const nmo_character_part_t *large_parts = NMO_ARRAY_DATA(
        nmo_character_part_t, &state.body_parts);
    ASSERT_EQ(1u, large_parts[0].ref.raw_id);
    ASSERT_EQ(large_count, large_parts[large_count - 1u].ref.raw_id);
    ASSERT_NULL(large_parts[large_count - 1u].chunk);

    nmo_character_vtable.destroy(&state, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, character_refs_round_trip_and_failure_is_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t file_serialize_context =
        nmo_serialize_context_create(
            arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t file_deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_deserialize_context_t runtime_deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, 0);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    nmo_chunk_file_context_t read_context = {
        .file_to_runtime = file_to_runtime,
    };

    nmo_character_state_t source;
    ASSERT_EQ(NMO_OK, nmo_character_vtable.create(&source, NULL, NULL));
    nmo_chunk_t *part_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(part_chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(part_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(part_chunk, 0x12345678));
    nmo_chunk_close(part_chunk);
    nmo_character_part_t part = {
        .ref = nmo_ref_from_raw(501),
        .chunk = part_chunk,
    };
    nmo_ref_t animation = nmo_ref_from_raw(601);
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.body_parts, &part));
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.animations, &animation));
    source.active_animation = nmo_ref_from_raw(602);
    source.anim_dest = nmo_ref_from_raw(603);
    source.root_body_part = nmo_ref_from_raw(504);
    source.floor_ref = nmo_ref_from_raw(505);

    nmo_chunk_t *file_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(file_chunk);
    file_chunk->class_id = NMO_CID_CHARACTER;
    file_chunk->data_version = 5;
    file_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_character_serialize(
        &source, file_chunk, NULL, &file_serialize_context));
    nmo_chunk_close(file_chunk);
    nmo_chunk_set_file_context(file_chunk, &read_context);

    nmo_character_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_character_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_character_deserialize(
        &loaded, file_chunk, NULL, &file_deserialize_context));
    ASSERT_EQ(1u, loaded.body_parts.count);
    ASSERT_EQ(1u, loaded.animations.count);
    const nmo_character_part_t *loaded_parts = NMO_ARRAY_DATA(
        nmo_character_part_t, &loaded.body_parts);
    const nmo_ref_t *loaded_animations = NMO_ARRAY_DATA(
        nmo_ref_t, &loaded.animations);
    ASSERT_EQ(501u, loaded_parts[0].ref.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded_parts[0].ref.state);
    ASSERT_EQ(NULL, loaded_parts[0].chunk);
    ASSERT_EQ(601u, loaded_animations[0].raw_id);
    ASSERT_EQ(602u, loaded.active_animation.raw_id);
    ASSERT_EQ(603u, loaded.anim_dest.raw_id);
    ASSERT_EQ(504u, loaded.root_body_part.raw_id);
    ASSERT_EQ(505u, loaded.floor_ref.raw_id);

    nmo_chunk_t *file_roundtrip = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(file_roundtrip);
    file_roundtrip->class_id = NMO_CID_CHARACTER;
    file_roundtrip->data_version = 5;
    file_roundtrip->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_character_serialize(
        &loaded, file_roundtrip, NULL, &file_serialize_context));
    nmo_chunk_close(file_roundtrip);
    nmo_chunk_set_file_context(file_roundtrip, &read_context);
    nmo_character_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_character_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_character_deserialize(
        &reloaded, file_roundtrip, NULL, &file_deserialize_context));
    ASSERT_EQ(501u, NMO_ARRAY_DATA(
        nmo_character_part_t, &reloaded.body_parts)[0].ref.raw_id);
    ASSERT_EQ(601u, NMO_ARRAY_DATA(
        nmo_ref_t, &reloaded.animations)[0].raw_id);

    nmo_serialize_context_t runtime_context = nmo_serialize_context_create(
        arena, NULL, 0,
        CK_STATESAVE_3DENTITYONLY | CK_STATESAVE_CHARACTERONLY |
            CK_STATESAVE_CHARACTERSAVEPARTS);
    nmo_chunk_t *runtime_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(runtime_chunk);
    runtime_chunk->class_id = NMO_CID_CHARACTER;
    runtime_chunk->data_version = 5;
    ASSERT_EQ(NMO_OK, nmo_character_serialize(
        &source, runtime_chunk, NULL, &runtime_context));
    nmo_chunk_close(runtime_chunk);
    runtime_chunk->file_context = &read_context;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        runtime_chunk, CK_STATESAVE_CHARACTERBODYPARTS));
    size_t runtime_part_count = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_sequence_start(
        runtime_chunk, &runtime_part_count));
    ASSERT_EQ(1u, runtime_part_count);
    nmo_ref_t runtime_part_ref;
    ASSERT_EQ(NMO_OK, nmo_ref_read(runtime_chunk, &runtime_part_ref));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        runtime_chunk, CK_STATESAVE_CHARACTERSAVEPARTS));
    size_t runtime_chunk_count = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read_sub_chunk_sequence(
        runtime_chunk, &runtime_chunk_count));
    ASSERT_EQ(1u, runtime_chunk_count);
    nmo_chunk_t *runtime_part_chunk = NULL;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_sub_chunk(
        runtime_chunk, &runtime_part_chunk));
    ASSERT_NOT_NULL(runtime_part_chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        runtime_chunk, CK_STATESAVE_CHARACTERONLY));
    size_t runtime_scalar_count = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_sequence_start(
        runtime_chunk, &runtime_scalar_count));
    ASSERT_EQ(4u, runtime_scalar_count);
    for (size_t i = 0; i < runtime_scalar_count; ++i) {
        nmo_ref_t scalar_ref;
        ASSERT_EQ(NMO_OK, nmo_ref_read(runtime_chunk, &scalar_ref));
    }
    nmo_3dentity_state_t runtime_base = {0};
    ASSERT_EQ(NMO_OK, nmo_3dentity_deserialize(
        &runtime_base, runtime_chunk, NULL, &runtime_deserialize_context));
    nmo_character_state_t runtime_loaded;
    ASSERT_EQ(NMO_OK, nmo_character_vtable.create(
        &runtime_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_character_deserialize(
        &runtime_loaded, runtime_chunk, NULL,
        &runtime_deserialize_context));
    const nmo_character_part_t *runtime_parts = NMO_ARRAY_DATA(
        nmo_character_part_t, &runtime_loaded.body_parts);
    ASSERT_EQ(1u, runtime_loaded.body_parts.count);
    ASSERT_EQ(501u, runtime_parts[0].ref.raw_id);
    ASSERT_NOT_NULL(runtime_parts[0].chunk);

    nmo_character_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_character_vtable.create(&copied, NULL, NULL));
    const nmo_type_field_t character_copy_fields[] = {
        NMO_FIELD_ARRAY(nmo_character_state_t, body_parts, CKPGUID_NONE),
        NMO_FIELD_REF_RECORD_ARRAY(nmo_character_state_t, animations),
    };
    nmo_type_descriptor_t character_type = {
        .size = sizeof(nmo_character_state_t),
        .fields = character_copy_fields,
        .field_count = sizeof(character_copy_fields) /
            sizeof(character_copy_fields[0]),
    };
    ASSERT_EQ(NMO_OK, nmo_character_vtable.copy(
        &source, &copied, &character_type, arena));
    ASSERT_TRUE(nmo_character_vtable.equals(&source, &copied));
    ASSERT_EQ(nmo_character_vtable.hash(&source),
              nmo_character_vtable.hash(&copied));
    const nmo_character_part_t *copied_parts = NMO_ARRAY_DATA(
        nmo_character_part_t, &copied.body_parts);
    ASSERT_TRUE(copied_parts[0].chunk != part_chunk);
    ASSERT_EQ(4u, nmo_chunk_get_data_size(part_chunk));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(copied_parts[0].chunk));

    nmo_character_state_t copy_failed;
    ASSERT_EQ(NMO_OK, nmo_character_vtable.create(
        &copy_failed, NULL, NULL));
    copy_failed.base.entity_flags = 0x12345678u;
    nmo_character_part_t copy_previous = {
        .ref = nmo_ref_from_raw(902),
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &copy_failed.body_parts, &copy_previous));
    void *copy_previous_data = copy_failed.body_parts.data;
    nmo_allocator_t source_body_allocator = source.body_parts.allocator;
    source.body_parts.allocator = nmo_allocator_custom(
        beobject_fail_alloc, beobject_fail_free, NULL);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_character_vtable.copy(
        &source, &copy_failed, &character_type, arena));
    source.body_parts.allocator = source_body_allocator;
    ASSERT_EQ(0x12345678u, copy_failed.base.entity_flags);
    ASSERT_EQ(copy_previous_data, copy_failed.body_parts.data);
    ASSERT_EQ(1u, copy_failed.body_parts.count);
    ASSERT_EQ(902u, NMO_ARRAY_DATA(
        nmo_character_part_t, &copy_failed.body_parts)[0].ref.raw_id);

    nmo_character_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_character_vtable.create(&failed, NULL, NULL));
    nmo_character_part_t previous = {
        .ref = nmo_ref_from_raw(901),
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(&failed.body_parts, &previous));
    void *previous_data = failed.body_parts.data;
    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_CHARACTER;
    truncated->data_version = 5;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_CHARACTERBODYPARTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(truncated, 1));
    nmo_chunk_close(truncated);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_character_deserialize(
        &failed, truncated, NULL, &file_deserialize_context));
    ASSERT_EQ(previous_data, failed.body_parts.data);
    ASSERT_EQ(1u, failed.body_parts.count);
    ASSERT_EQ(901u, NMO_ARRAY_DATA(
        nmo_character_part_t, &failed.body_parts)[0].ref.raw_id);

    nmo_chunk_t *invalid_scalar_count = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(invalid_scalar_count);
    invalid_scalar_count->class_id = NMO_CID_CHARACTER;
    invalid_scalar_count->data_version = 5;
    invalid_scalar_count->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(invalid_scalar_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        invalid_scalar_count, CK_STATESAVE_CHARACTERONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        invalid_scalar_count, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(
        invalid_scalar_count, 5));
    for (size_t i = 0; i < 5; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
            invalid_scalar_count, NMO_OBJECT_ID_NONE));
    }
    nmo_chunk_close(invalid_scalar_count);
    nmo_chunk_set_file_context(invalid_scalar_count, &read_context);
    /* RCKCharacter::Load reads four references whatever the count says, and
     * ignores what is left of the section. */
    ASSERT_EQ(NMO_OK, nmo_character_deserialize(
        &failed, invalid_scalar_count, NULL, &file_deserialize_context));

    nmo_character_state_t allocation_failed;
    ASSERT_EQ(NMO_OK, nmo_character_vtable.create(
        &allocation_failed, NULL, NULL));
    nmo_allocator_t original_allocator =
        allocation_failed.body_parts.allocator;
    allocation_failed.body_parts.allocator = nmo_allocator_custom(
        beobject_fail_alloc, beobject_fail_free, NULL);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_character_deserialize(
        &allocation_failed, file_chunk, NULL,
        &file_deserialize_context));
    ASSERT_EQ(0u, allocation_failed.body_parts.count);
    ASSERT_EQ(NULL, allocation_failed.body_parts.data);
    allocation_failed.body_parts.allocator = original_allocator;

    nmo_character_state_t invalid = {0};
    invalid.body_parts.count = 1;
    invalid.body_parts.element_size = sizeof(nmo_character_part_t);
    nmo_chunk_t *partial = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(partial);
    partial->class_id = NMO_CID_CHARACTER;
    partial->data_version = 5;
    partial->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(partial));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(partial, 0x12345678u));
    nmo_chunk_close(partial);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_character_serialize(
        &invalid, partial, NULL, &file_serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(partial));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(partial));
    uint32_t preserved = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(partial, &preserved));
    ASSERT_EQ(0x12345678u, preserved);

    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_character_vtable.validate(
        NULL, NULL, NULL));
    invalid.body_parts.data = &part;
    invalid.body_parts.count = (size_t)INT32_MAX + 1u;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_character_serialize(
        &invalid, partial, NULL, &file_serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(partial));

    nmo_bodypart_state_t bodypart = {0};
    bodypart.has_character = 1;
    bodypart.character = nmo_ref_from_raw(701);
    nmo_chunk_t *bodypart_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(bodypart_chunk);
    bodypart_chunk->class_id = NMO_CID_BODYPART;
    bodypart_chunk->data_version = 5;
    bodypart_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_bodypart_serialize(
        &bodypart, bodypart_chunk, NULL, &file_serialize_context));
    nmo_chunk_close(bodypart_chunk);
    nmo_chunk_set_file_context(bodypart_chunk, &read_context);
    nmo_bodypart_state_t bodypart_loaded = {0};
    ASSERT_EQ(NMO_OK, nmo_bodypart_deserialize(
        &bodypart_loaded, bodypart_chunk, NULL,
        &file_deserialize_context));
    ASSERT_EQ(1, bodypart_loaded.has_character);
    ASSERT_EQ(701u, bodypart_loaded.character.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, bodypart_loaded.character.state);

    nmo_3dentity_vtable.destroy(&runtime_base, NULL, NULL);
    nmo_bodypart_vtable.destroy(&bodypart_loaded, NULL, NULL);
    nmo_character_vtable.destroy(&source, NULL, NULL);
    nmo_character_vtable.destroy(&loaded, NULL, NULL);
    nmo_character_vtable.destroy(&reloaded, NULL, NULL);
    nmo_character_vtable.destroy(&runtime_loaded, NULL, NULL);
    nmo_character_vtable.destroy(&copied, NULL, NULL);
    nmo_character_vtable.destroy(&copy_failed, NULL, NULL);
    nmo_character_vtable.destroy(&failed, NULL, NULL);
    nmo_character_vtable.destroy(&allocation_failed, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, character_refs_use_animation_hierarchy) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_type_registry_t *types = nmo_type_registry_create(arena);
    ASSERT_NOT_NULL(types);
    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(types));
    ASSERT_EQ(NMO_OK, nmo_register_object_types(types));
    nmo_object_repository_t *repository =
        nmo_object_repository_create(NULL);
    ASSERT_NOT_NULL(repository);

    nmo_object_t *animation = nmo_object_create(
        NULL, 1730u, NMO_CID_ANIMATION);
    nmo_object_t *keyed = nmo_object_create(
        NULL, 1731u, NMO_CID_KEYEDANIMATION);
    nmo_object_t *object_animation = nmo_object_create(
        NULL, 1732u, NMO_CID_OBJECTANIMATION);
    ASSERT_NOT_NULL(animation);
    ASSERT_NOT_NULL(keyed);
    ASSERT_NOT_NULL(object_animation);
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(
        animation, CKPGUID_ANIMATION));
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(
        keyed, CKPGUID_KEYEDANIMATION));
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(
        object_animation, CKPGUID_OBJECTANIMATION));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repository, &animation));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repository, &keyed));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(
        repository, &object_animation));

    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 721u, 1730u));
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 722u, 1731u));
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_to_runtime, 723u, 1732u));
    nmo_chunk_file_context_t file_context = {
        .file_to_runtime = file_to_runtime,
        .ref_tokens = nmo_object_repository_ref_tokens(repository),
    };
    nmo_type_runtime_t type_runtime = {.types = types, .ops = NULL};
    nmo_deserialize_context_t context = nmo_deserialize_context_create(
        arena, repository, &type_runtime, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_CHARACTER;
    chunk->data_version = 5;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        chunk, CK_STATESAVE_CHARACTERONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(chunk, 3u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
        chunk, 721u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
        chunk, 722u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
        chunk, 723u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(chunk, 4u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
        chunk, 722u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
        chunk, 721u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
        chunk, NMO_OBJECT_ID_NONE));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_raw_object_sequence_item(
        chunk, NMO_OBJECT_ID_NONE));
    nmo_chunk_close(chunk);
    nmo_chunk_set_file_context(chunk, &file_context);

    nmo_character_state_t character;
    ASSERT_EQ(NMO_OK, nmo_character_vtable.create(
        &character, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_character_deserialize(
        &character, chunk, NULL, &context));
    ASSERT_EQ(3u, character.animations.count);
    const nmo_ref_t *animations = NMO_ARRAY_DATA(
        nmo_ref_t, &character.animations);
    ASSERT_EQ(NMO_REF_RESOLVED, animations[0].state);
    ASSERT_EQ(1730u, animations[0].id);
    ASSERT_EQ(NMO_REF_RESOLVED, animations[1].state);
    ASSERT_EQ(1731u, animations[1].id);
    ASSERT_EQ(NMO_REF_CLASS_MISMATCH, animations[2].state);
    ASSERT_EQ(723u, animations[2].raw_id);
    ASSERT_EQ(1732u, animations[2].id);
    ASSERT_EQ(NMO_REF_RESOLVED, character.active_animation.state);
    ASSERT_EQ(1731u, character.active_animation.id);
    ASSERT_EQ(NMO_REF_RESOLVED, character.anim_dest.state);
    ASSERT_EQ(1730u, character.anim_dest.id);

    nmo_character_vtable.destroy(&character, NULL, NULL);
    nmo_object_repository_destroy(repository);
    nmo_type_registry_destroy(types);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, character_legacy_layouts_round_trip) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t file_serialize =
        nmo_serialize_context_create(
            arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t file_deserialize =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_serialize_context_t memory_serialize =
        nmo_serialize_context_create_nonfile(
            arena, NULL,
            CK_STATESAVE_CHARACTERONLY |
                CK_STATESAVE_CHARACTERSAVEPARTS);
    nmo_deserialize_context_t memory_deserialize =
        nmo_deserialize_context_create(arena, NULL, NULL, 0);

    nmo_character_state_t source;
    ASSERT_EQ(NMO_OK, nmo_character_vtable.create(&source, NULL, NULL));
    nmo_chunk_t *part_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(part_chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(part_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(part_chunk, 0x11223344u));
    nmo_chunk_close(part_chunk);
    nmo_character_part_t part = {
        .ref = nmo_ref_from_raw(801),
        .chunk = part_chunk,
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.body_parts, &part));
    nmo_ref_t animation = nmo_ref_from_raw(802);
    ASSERT_EQ(NMO_OK, nmo_array_append(&source.animations, &animation));
    source.active_animation = nmo_ref_from_raw(803);
    source.anim_dest = nmo_ref_from_raw(804);
    source.root_body_part = nmo_ref_from_raw(805);
    source.floor_ref = nmo_ref_from_raw(806);
    source.legacy_animation_prefix = 0x12345678u;

    nmo_chunk_t *file_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(file_chunk);
    file_chunk->class_id = NMO_CID_CHARACTER;
    file_chunk->data_version = 4;
    file_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_character_serialize(
        &source, file_chunk, NULL, &file_serialize));
    nmo_chunk_close(file_chunk);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        file_chunk, CK_STATESAVE_CHARACTERONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        file_chunk, CK_STATESAVE_CHARACTERANIMATIONS));

    nmo_character_state_t file_loaded;
    ASSERT_EQ(NMO_OK, nmo_character_vtable.create(
        &file_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_character_deserialize(
        &file_loaded, file_chunk, NULL, &file_deserialize));
    ASSERT_EQ(1u, file_loaded.body_parts.count);
    ASSERT_EQ(801u, NMO_ARRAY_DATA(
        nmo_character_part_t, &file_loaded.body_parts)[0].ref.raw_id);
    ASSERT_EQ(1u, file_loaded.animations.count);
    ASSERT_EQ(802u, NMO_ARRAY_DATA(
        nmo_ref_t, &file_loaded.animations)[0].raw_id);
    ASSERT_EQ(803u, file_loaded.active_animation.raw_id);
    ASSERT_EQ(804u, file_loaded.anim_dest.raw_id);
    ASSERT_EQ(805u, file_loaded.root_body_part.raw_id);
    ASSERT_EQ(806u, file_loaded.floor_ref.raw_id);

    nmo_chunk_t *file_roundtrip = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(file_roundtrip);
    file_roundtrip->class_id = NMO_CID_CHARACTER;
    file_roundtrip->data_version = 4;
    file_roundtrip->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_character_serialize(
        &file_loaded, file_roundtrip, NULL, &file_serialize));
    nmo_chunk_close(file_roundtrip);
    nmo_character_state_t file_reloaded;
    ASSERT_EQ(NMO_OK, nmo_character_vtable.create(
        &file_reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_character_deserialize(
        &file_reloaded, file_roundtrip, NULL, &file_deserialize));
    ASSERT_EQ(802u, NMO_ARRAY_DATA(
        nmo_ref_t, &file_reloaded.animations)[0].raw_id);
    ASSERT_EQ(805u, file_reloaded.root_body_part.raw_id);

    nmo_chunk_t *memory_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(memory_chunk);
    memory_chunk->class_id = NMO_CID_CHARACTER;
    memory_chunk->data_version = 4;
    ASSERT_EQ(NMO_OK, nmo_character_serialize(
        &source, memory_chunk, NULL, &memory_serialize));
    nmo_chunk_close(memory_chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        memory_chunk, CK_STATESAVE_CHARACTERSAVEANIMS));
    uint32_t animation_prefix = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(
        memory_chunk, &animation_prefix));
    ASSERT_EQ(0x12345678u, animation_prefix);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        memory_chunk, CK_STATESAVE_CHARACTERSAVEPARTS));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        memory_chunk, CK_STATESAVE_CHARACTERONLY));

    nmo_character_state_t memory_loaded;
    ASSERT_EQ(NMO_OK, nmo_character_vtable.create(
        &memory_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_character_deserialize(
        &memory_loaded, memory_chunk, NULL, &memory_deserialize));
    ASSERT_EQ(1u, memory_loaded.body_parts.count);
    const nmo_character_part_t *memory_part = NMO_ARRAY_DATA(
        nmo_character_part_t, &memory_loaded.body_parts);
    ASSERT_EQ(801u, memory_part[0].ref.raw_id);
    ASSERT_NOT_NULL(memory_part[0].chunk);
    ASSERT_EQ(4u, nmo_chunk_get_data_size(memory_part[0].chunk));
    ASSERT_EQ(803u, memory_loaded.active_animation.raw_id);
    ASSERT_EQ(804u, memory_loaded.anim_dest.raw_id);
    ASSERT_EQ(805u, memory_loaded.root_body_part.raw_id);
    ASSERT_EQ(806u, memory_loaded.floor_ref.raw_id);
    ASSERT_EQ(0x12345678u, memory_loaded.legacy_animation_prefix);

    nmo_chunk_t *memory_roundtrip = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(memory_roundtrip);
    memory_roundtrip->class_id = NMO_CID_CHARACTER;
    memory_roundtrip->data_version = 4;
    ASSERT_EQ(NMO_OK, nmo_character_serialize(
        &memory_loaded, memory_roundtrip, NULL, &memory_serialize));
    nmo_chunk_close(memory_roundtrip);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        memory_roundtrip, CK_STATESAVE_CHARACTERSAVEANIMS));
    animation_prefix = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(
        memory_roundtrip, &animation_prefix));
    ASSERT_EQ(0x12345678u, animation_prefix);

    nmo_character_state_t memory_copy;
    ASSERT_EQ(NMO_OK, nmo_character_vtable.create(
        &memory_copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_character_vtable.copy(
        &memory_loaded, &memory_copy, NULL, arena));
    ASSERT_EQ(0x12345678u, memory_copy.legacy_animation_prefix);
    ASSERT_TRUE(nmo_character_vtable.equals(
        &memory_loaded, &memory_copy));
    ASSERT_EQ(nmo_character_vtable.hash(&memory_loaded),
              nmo_character_vtable.hash(&memory_copy));
    memory_copy.legacy_animation_prefix ^= 1u;
    ASSERT_FALSE(nmo_character_vtable.equals(
        &memory_loaded, &memory_copy));

    nmo_character_vtable.destroy(&source, NULL, NULL);
    nmo_character_vtable.destroy(&file_loaded, NULL, NULL);
    nmo_character_vtable.destroy(&file_reloaded, NULL, NULL);
    nmo_character_vtable.destroy(&memory_loaded, NULL, NULL);
    nmo_character_vtable.destroy(&memory_copy, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, bodypart_rotation_joint_round_trips_with_size_prefix) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context =
        nmo_serialize_context_create(
            arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_bodypart_state_t source;
    nmo_bodypart_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_bodypart_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_bodypart_vtable.create(&loaded, NULL, NULL));
    source.base.entity.entity_flags |= CK_3DENTITY_IKJOINTVALID;
    source.has_character = 1;
    source.character = nmo_ref_from_raw(701);
    source.has_rotation_joint = 1;
    source.rotation_joint.flags = 0x12345678u;
    source.rotation_joint.min = (nmo_vector_t){-1.0f, -2.0f, -3.0f};
    source.rotation_joint.max = (nmo_vector_t){1.0f, 2.0f, 3.0f};
    source.rotation_joint.damping = (nmo_vector_t){0.25f, 0.5f, 0.75f};

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_BODYPART;
    chunk->data_version = 5;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_bodypart_serialize(
        &source, chunk, NULL, &serialize_context));
    nmo_chunk_close(chunk);
    ASSERT_EQ(NMO_OK, nmo_bodypart_deserialize(
        &loaded, chunk, NULL, &deserialize_context));

    ASSERT_EQ(1, loaded.has_character);
    ASSERT_EQ(701u, loaded.character.raw_id);
    ASSERT_EQ(1, loaded.has_rotation_joint);
    ASSERT_EQ(0x12345678u, loaded.rotation_joint.flags);
    ASSERT_FLOAT_EQ(-1.0f, loaded.rotation_joint.min.x, 0.0001f);
    ASSERT_FLOAT_EQ(2.0f, loaded.rotation_joint.max.y, 0.0001f);
    ASSERT_FLOAT_EQ(0.75f, loaded.rotation_joint.damping.z, 0.0001f);

    nmo_bodypart_state_t legacy;
    nmo_bodypart_state_t legacy_loaded;
    nmo_bodypart_state_t legacy_reloaded;
    ASSERT_EQ(NMO_OK, nmo_bodypart_vtable.create(&legacy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_bodypart_vtable.create(
        &legacy_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_bodypart_vtable.create(
        &legacy_reloaded, NULL, NULL));
    legacy.base.entity.entity_flags |= CK_3DENTITY_IKJOINTVALID;
    legacy.has_character = 1;
    legacy.character = nmo_ref_from_raw(702);
    legacy.has_rotation_joint = 1;
    legacy.rotation_joint.flags = 0x221u;
    legacy.rotation_joint.min = (nmo_vector_t){-4.0f, -5.0f, -6.0f};
    legacy.rotation_joint.max = (nmo_vector_t){4.0f, 5.0f, 6.0f};
    legacy.rotation_joint.damping =
        (nmo_vector_t){0.125f, 0.25f, 0.5f};

    nmo_chunk_t *legacy_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_chunk);
    legacy_chunk->class_id = NMO_CID_BODYPART;
    legacy_chunk->data_version = 4;
    legacy_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_bodypart_serialize(
        &legacy, legacy_chunk, NULL, &serialize_context));
    nmo_chunk_close(legacy_chunk);
    size_t section_dwords = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        legacy_chunk, CK_STATESAVE_BODYPARTROTJOINT,
        &section_dwords));
    /* The block is [72], nine integer booleans and three vectors. */
    ASSERT_EQ(19u, section_dwords);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        legacy_chunk, CK_STATESAVE_BODYPARTCHARACTER,
        &section_dwords));
    ASSERT_EQ(1u, section_dwords);
    ASSERT_EQ(NMO_OK, nmo_bodypart_deserialize(
        &legacy_loaded, legacy_chunk, NULL, &deserialize_context));
    ASSERT_TRUE(legacy_loaded.has_character);
    ASSERT_EQ(702u, legacy_loaded.character.raw_id);
    ASSERT_TRUE(legacy_loaded.has_rotation_joint);
    ASSERT_EQ(legacy.rotation_joint.flags,
              legacy_loaded.rotation_joint.flags);
    ASSERT_EQ(legacy.rotation_joint.min.x,
              legacy_loaded.rotation_joint.min.x);
    ASSERT_EQ(legacy.rotation_joint.max.y,
              legacy_loaded.rotation_joint.max.y);
    ASSERT_EQ(legacy.rotation_joint.damping.z,
              legacy_loaded.rotation_joint.damping.z);

    nmo_chunk_t *legacy_roundtrip = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_roundtrip);
    legacy_roundtrip->class_id = NMO_CID_BODYPART;
    legacy_roundtrip->data_version = 4;
    legacy_roundtrip->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_bodypart_serialize(
        &legacy_loaded, legacy_roundtrip, NULL, &serialize_context));
    nmo_chunk_close(legacy_roundtrip);
    ASSERT_EQ(NMO_OK, nmo_bodypart_deserialize(
        &legacy_reloaded, legacy_roundtrip, NULL,
        &deserialize_context));
    ASSERT_EQ(0x221u, legacy_reloaded.rotation_joint.flags);

    nmo_chunk_t *preserved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(preserved);
    preserved->class_id = NMO_CID_BODYPART;
    preserved->data_version = 4;
    preserved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(preserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(preserved, 0xAABBCCDDu));
    nmo_chunk_close(preserved);
    legacy.rotation_joint.flags = 0x800u;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_bodypart_serialize(
        &legacy, preserved, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(preserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(preserved));
    uint32_t marker = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(preserved, &marker));
    ASSERT_EQ(0xAABBCCDDu, marker);

    static const struct {
        uint32_t identifier;
        uint32_t data_version;
        size_t payload_dwords;
    } trailing_cases[] = {
        {CK_STATESAVE_BODYPARTCHARACTER, 5u, 1u},
        {CK_STATESAVE_BODYPARTROTJOINT, 4u, 19u},
        {CK_STATESAVE_BODYPARTCHARACTER, 4u, 1u},
    };
    for (size_t i = 0;
         i < sizeof(trailing_cases) / sizeof(trailing_cases[0]); ++i) {
        nmo_chunk_t *trailing = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(trailing);
        trailing->class_id = NMO_CID_BODYPART;
        trailing->data_version = trailing_cases[i].data_version;
        trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            trailing, trailing_cases[i].identifier));
        for (size_t j = 0; j < trailing_cases[i].payload_dwords; ++j) {
            /* The legacy joint block starts with its size, 72 bytes. */
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
                trailing,
                (trailing_cases[i].identifier == CK_STATESAVE_BODYPARTROTJOINT && j == 0)
                    ? 72u : 0u));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0x12345678u));
        nmo_chunk_close(trailing);
        {
            /* Load reads the fields of the section and ignores the rest. */
            nmo_bodypart_state_t extra_21;
            ASSERT_EQ(NMO_OK, nmo_bodypart_vtable.create(&extra_21, NULL, NULL));
            ASSERT_EQ(NMO_OK, nmo_bodypart_deserialize(&extra_21, trailing, NULL, &deserialize_context));
            nmo_bodypart_vtable.destroy(&extra_21, NULL, NULL);
        }
        ASSERT_EQ(701u, loaded.character.raw_id);
        ASSERT_EQ(0x12345678u, loaded.rotation_joint.flags);
    }

    nmo_chunk_t *joint_trailing = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(joint_trailing);
    joint_trailing->class_id = NMO_CID_BODYPART;
    joint_trailing->data_version = 5;
    joint_trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(joint_trailing));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        joint_trailing, CK_STATESAVE_3DENTITYFLAGS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        joint_trailing, CK_3DENTITY_IKJOINTVALID));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(joint_trailing, 0u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        joint_trailing, CK_STATESAVE_BODYPARTCHARACTER));
    for (size_t i = 0; i < 11u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(joint_trailing, 0u));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        joint_trailing, 0x12345678u));
    nmo_chunk_close(joint_trailing);
    {
        /* Load reads the fields of the section and ignores the rest. */
        nmo_bodypart_state_t extra_22;
        ASSERT_EQ(NMO_OK, nmo_bodypart_vtable.create(&extra_22, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_bodypart_deserialize(&extra_22, joint_trailing, NULL, &deserialize_context));
        nmo_bodypart_vtable.destroy(&extra_22, NULL, NULL);
    }
    ASSERT_EQ(701u, loaded.character.raw_id);
    ASSERT_EQ(0x12345678u, loaded.rotation_joint.flags);

    nmo_bodypart_vtable.destroy(&loaded, NULL, NULL);
    nmo_bodypart_vtable.destroy(&source, NULL, NULL);
    nmo_bodypart_vtable.destroy(&legacy, NULL, NULL);
    nmo_bodypart_vtable.destroy(&legacy_loaded, NULL, NULL);
    nmo_bodypart_vtable.destroy(&legacy_reloaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, legacy_bodypart_joint_flags_follow_sdk_axes) {
    /* The corrected engine maps all nine legacy booleans to the SDK's
     * X/Y/Z active, limit and ease flags. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_BODYPART;
    chunk->data_version = 4;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        chunk, CK_STATESAVE_BODYPARTROTJOINT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 72u));
    for (size_t i = 0; i < 9; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 1u));
    }
    const float limits[9] = {-1.0f, -2.0f, -3.0f, 1.0f, 2.0f, 3.0f, 0.5f, 0.25f, 0.125f};
    for (size_t i = 0; i < 9; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, limits[i]));
    }
    nmo_chunk_close(chunk);

    nmo_bodypart_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_bodypart_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_bodypart_deserialize(
        &loaded, chunk, NULL, &deserialize_context));
    ASSERT_TRUE(loaded.has_rotation_joint);
    ASSERT_EQ(0x777u, loaded.rotation_joint.flags);
    ASSERT_EQ(-1.0f, loaded.rotation_joint.min.x);
    ASSERT_EQ(3.0f, loaded.rotation_joint.max.z);
    ASSERT_EQ(0.125f, loaded.rotation_joint.damping.z);

    /* Flags the block cannot hold are refused instead of being read back
     * as something else. */
    loaded.base.entity.entity_flags |= CK_3DENTITY_IKJOINTVALID;
    loaded.rotation_joint.flags = 0x800u;
    nmo_chunk_t *saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved);
    saved->class_id = NMO_CID_BODYPART;
    saved->data_version = 4;
    saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_bodypart_serialize(
        &loaded, saved, NULL, &serialize_context));
    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, bodypart_copy_preserves_inherited_and_own_state);
    REGISTER_TEST(chunk_id_remap, character_rejects_cross_section_counts_before_allocation);
    REGISTER_TEST(chunk_id_remap, character_refs_round_trip_and_failure_is_atomic);
    REGISTER_TEST(chunk_id_remap, character_refs_use_animation_hierarchy);
    REGISTER_TEST(chunk_id_remap, character_legacy_layouts_round_trip);
    REGISTER_TEST(chunk_id_remap, bodypart_rotation_joint_round_trips_with_size_prefix);
    REGISTER_TEST(chunk_id_remap, legacy_bodypart_joint_flags_follow_sdk_axes);
TEST_MAIN_END()
