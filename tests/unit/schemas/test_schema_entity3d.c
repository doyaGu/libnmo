#include "schema_test_helpers.h"

TEST(chunk_id_remap, new_entity_and_body_part_start_with_the_engine_constructor_state) {
    /* RCK3dEntity: identity matrix, moveable flags 0x4000B. RCKBodyPart: joint flags 7. */
    nmo_3dentity_state_t entity;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&entity, NULL, NULL));
    for (int i = 0; i < 16; ++i) {
        ASSERT_EQ((i % 5 == 0) ? 1.0f : 0.0f, entity.world_matrix[i]);
    }
    ASSERT_EQ(0x0004000Bu, entity.moveable_flags);
    nmo_3dentity_vtable.destroy(&entity, NULL, NULL);

    nmo_bodypart_state_t part;
    ASSERT_EQ(NMO_OK, nmo_bodypart_vtable.create(&part, NULL, NULL));
    ASSERT_EQ(7u, part.rotation_joint.flags);
    ASSERT_EQ(0x0004000Bu, part.base.entity.moveable_flags);
    nmo_bodypart_vtable.destroy(&part, NULL, NULL);
}

TEST(chunk_id_remap, entity_legacy_sections_are_ignored_next_to_ndata) {
    /* RCK3dEntity::Load reads the parent, flags and matrix sections only in
     * the absence of the NDATA section. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_3dentity_state_t source;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&source, NULL, NULL));
    source.has_entityndata_chunk = 1;
    source.has_matrix_chunk = 1;
    source.has_flags_chunk = 1;
    source.world_matrix[12] = 5.0f;

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_3DENTITY;
    chunk->data_version = 7;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_3dentity_serialize(&source, chunk, NULL, &serialize_context));
    nmo_chunk_close(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(chunk, CK_STATESAVE_3DENTITYNDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(chunk, CK_STATESAVE_3DENTITYMATRIX));

    nmo_3dentity_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_3dentity_deserialize(&loaded, chunk, NULL, &deserialize_context));
    ASSERT_TRUE(loaded.has_entityndata_chunk);
    ASSERT_FALSE(loaded.has_matrix_chunk);
    ASSERT_FALSE(loaded.has_flags_chunk);
    ASSERT_EQ(5.0f, loaded.world_matrix[12]);
    nmo_3dentity_vtable.destroy(&source, NULL, NULL);
    nmo_3dentity_vtable.destroy(&loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, scalar_ref_sections_do_not_publish_truncated_state) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *curve_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(curve_chunk);
    curve_chunk->class_id = NMO_CID_CURVEPOINT;
    curve_chunk->data_version = 7;
    curve_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(curve_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        curve_chunk, CK_STATESAVE_CURVEPOINTDEFAULTDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(curve_chunk, 701));
    nmo_chunk_close(curve_chunk);

    nmo_curvepoint_state_t curve;
    ASSERT_EQ(NMO_OK, nmo_curvepoint_vtable.create(&curve, NULL, NULL));
    ASSERT_NE(NMO_OK, nmo_curvepoint_deserialize(
        &curve, curve_chunk, NULL, &deserialize_context));
    ASSERT_TRUE(curve.has_default_data);
    ASSERT_EQ(NMO_REF_NONE, curve.curve.state);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, curve.curve.raw_id);
    nmo_curvepoint_vtable.destroy(&curve, NULL, NULL);

    nmo_chunk_t *sprite_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(sprite_chunk);
    sprite_chunk->class_id = NMO_CID_SPRITE3D;
    sprite_chunk->data_version = 7;
    sprite_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(sprite_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        sprite_chunk, CK_STATESAVE_SPRITE3DDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(sprite_chunk, VXSPRITE3D_BILLBOARD));
    nmo_chunk_close(sprite_chunk);

    nmo_sprite3d_state_t sprite;
    ASSERT_EQ(NMO_OK, nmo_sprite3d_vtable.create(&sprite, NULL, NULL));
    ASSERT_NE(NMO_OK, nmo_sprite3d_deserialize(
        &sprite, sprite_chunk, NULL, &deserialize_context));
    ASSERT_TRUE(sprite.has_data);
    ASSERT_EQ(-1.0f, sprite.box_min.x);
    ASSERT_EQ(-1.0f, sprite.box_min.y);
    ASSERT_EQ(1.0f, sprite.box_max.x);
    ASSERT_EQ(1.0f, sprite.box_max.y);
    ASSERT_EQ(NMO_REF_NONE, sprite.material.state);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, sprite.material.raw_id);
    nmo_sprite3d_vtable.destroy(&sprite, NULL, NULL);

    nmo_chunk_t *sound_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(sound_chunk);
    sound_chunk->class_id = NMO_CID_WAVESOUND;
    sound_chunk->data_version = 7;
    sound_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(sound_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        sound_chunk, CK_STATESAVE_WAVSOUNDDATA2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(sound_chunk, 123));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(sound_chunk, 0.75f));
    nmo_chunk_close(sound_chunk);

    nmo_wavesound_state_t sound;
    ASSERT_EQ(NMO_OK, nmo_wavesound_vtable.create(&sound, NULL, NULL));
    ASSERT_NE(NMO_OK, nmo_wavesound_deserialize(
        &sound, sound_chunk, NULL, &deserialize_context));
    ASSERT_FALSE(sound.has_data2);
    ASSERT_FLOAT_EQ(0.5f, sound.priority, 0.0001f); /* CKWaveSound's constructor's */
    ASSERT_EQ(NMO_REF_NONE, sound.attached_object.state);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, sound.attached_object.raw_id);
    nmo_wavesound_vtable.destroy(&sound, NULL, NULL);

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, entity3d_legacy_matrix_prefix_round_trips) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_matrix_t matrix = {0};
    matrix.m[0][0] = 1.0f;
    matrix.m[1][1] = 2.0f;
    matrix.m[2][2] = 3.0f;
    matrix.m[3][3] = 1.0f;
    matrix.m[3][0] = 4.0f;

    nmo_chunk_t *legacy = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy);
    legacy->class_id = NMO_CID_3DENTITY;
    legacy->data_version = 4;
    legacy->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy, CK_STATESAVE_3DENTITYMATRIX));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy, 0x89ABCDEFu));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_matrix(legacy, &matrix));
    nmo_chunk_close(legacy);

    nmo_3dentity_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_3dentity_deserialize(
        &loaded, legacy, NULL, &deserialize_context));
    ASSERT_TRUE(loaded.has_matrix_chunk);
    ASSERT_EQ(0x89ABCDEFu, loaded.legacy_matrix_prefix);
    ASSERT_FLOAT_EQ(2.0f, loaded.world_matrix[5], 0.0001f);
    ASSERT_FLOAT_EQ(4.0f, loaded.world_matrix[12], 0.0001f);

    nmo_chunk_t *saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved);
    saved->class_id = NMO_CID_3DENTITY;
    saved->data_version = 4;
    saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_3dentity_serialize(
        &loaded, saved, NULL, &serialize_context));
    nmo_chunk_close(saved);
    size_t section_dwords = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        saved, CK_STATESAVE_3DENTITYMATRIX, &section_dwords));
    ASSERT_EQ(17u, section_dwords);
    uint32_t prefix = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(saved, &prefix));
    ASSERT_EQ(0x89ABCDEFu, prefix);

    nmo_3dentity_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_3dentity_deserialize(
        &reloaded, saved, NULL, &deserialize_context));
    ASSERT_EQ(0x89ABCDEFu, reloaded.legacy_matrix_prefix);

    nmo_3dentity_state_t copied;
    nmo_type_descriptor_t entity_type = {
        .size = sizeof(nmo_3dentity_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&copied, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.copy(
        &reloaded, &copied, &entity_type, arena));
    ASSERT_TRUE(nmo_3dentity_vtable.equals(&reloaded, &copied));
    ASSERT_EQ(nmo_3dentity_vtable.hash(&reloaded),
              nmo_3dentity_vtable.hash(&copied));
    copied.legacy_matrix_prefix ^= 1u;
    ASSERT_FALSE(nmo_3dentity_vtable.equals(&reloaded, &copied));

    nmo_3dentity_vtable.destroy(&loaded, NULL, NULL);
    nmo_3dentity_vtable.destroy(&reloaded, NULL, NULL);
    nmo_3dentity_vtable.destroy(&copied, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, entity3d_skin_layout_follows_data_version) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    uint32_t bone_index = 0u;
    float bone_weight = 0.75f;
    nmo_3dentity_skin_vertex_t vertex = {
        .bone_count = 1,
        .legacy_before_position = 0x33333333u,
        .initial_pos = {1.0f, 2.0f, 3.0f},
        .legacy_before_indices = 0x44444444u,
        .bone_indices = &bone_index,
        .legacy_before_weights = 0x55555555u,
        .bone_weights = &bone_weight,
    };
    nmo_3dentity_skin_bone_t bone = {
        .bone = nmo_ref_from_raw(801),
        .bone_flags = 3u,
        .legacy_before_matrix = 0x22222222u,
    };
    nmo_3dentity_skin_t skin = {
        .legacy_before_matrix = 0x11111111u,
        .bone_count = 1,
        .bones = &bone,
        .vertex_count = 1,
        .vertices = &vertex,
    };
    nmo_3dentity_state_t source;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&source, NULL, NULL));
    source.skin = &skin;

    nmo_chunk_t *legacy = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy);
    legacy->class_id = NMO_CID_3DENTITY;
    legacy->data_version = 5;
    legacy->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_3dentity_serialize(
        &source, legacy, NULL, &serialize_context));
    nmo_chunk_close(legacy);
    size_t section_dwords = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        legacy, CK_STATESAVE_3DENTITYSKINDATA, &section_dwords));
    ASSERT_EQ(47u, section_dwords);

    nmo_3dentity_state_t legacy_loaded;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(
        &legacy_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_3dentity_deserialize(
        &legacy_loaded, legacy, NULL, &deserialize_context));
    ASSERT_NOT_NULL(legacy_loaded.skin);
    ASSERT_EQ(0x11111111u, legacy_loaded.skin->legacy_before_matrix);
    ASSERT_EQ(1u, legacy_loaded.skin->bone_count);
    ASSERT_EQ(801u, legacy_loaded.skin->bones[0].bone.raw_id);
    ASSERT_EQ(0x22222222u,
              legacy_loaded.skin->bones[0].legacy_before_matrix);
    ASSERT_EQ(1u, legacy_loaded.skin->vertex_count);
    ASSERT_EQ(0x33333333u,
              legacy_loaded.skin->vertices[0].legacy_before_position);
    ASSERT_FLOAT_EQ(2.0f,
                    legacy_loaded.skin->vertices[0].initial_pos.y, 0.0001f);
    ASSERT_EQ(0x44444444u,
              legacy_loaded.skin->vertices[0].legacy_before_indices);
    ASSERT_EQ(0u, legacy_loaded.skin->vertices[0].bone_indices[0]);
    ASSERT_EQ(0x55555555u,
              legacy_loaded.skin->vertices[0].legacy_before_weights);
    ASSERT_FLOAT_EQ(0.75f,
                    legacy_loaded.skin->vertices[0].bone_weights[0], 0.0001f);

    nmo_chunk_t *legacy_second = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_second);
    legacy_second->class_id = NMO_CID_3DENTITY;
    legacy_second->data_version = 5;
    legacy_second->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_3dentity_serialize(
        &legacy_loaded, legacy_second, NULL, &serialize_context));
    nmo_chunk_close(legacy_second);
    nmo_3dentity_state_t legacy_reloaded;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(
        &legacy_reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_3dentity_deserialize(
        &legacy_reloaded, legacy_second, NULL, &deserialize_context));
    ASSERT_EQ(0x11111111u, legacy_reloaded.skin->legacy_before_matrix);
    ASSERT_EQ(0x22222222u,
              legacy_reloaded.skin->bones[0].legacy_before_matrix);
    ASSERT_EQ(0x33333333u,
              legacy_reloaded.skin->vertices[0].legacy_before_position);
    ASSERT_EQ(0x44444444u,
              legacy_reloaded.skin->vertices[0].legacy_before_indices);
    ASSERT_EQ(0x55555555u,
              legacy_reloaded.skin->vertices[0].legacy_before_weights);

    nmo_3dentity_state_t copied;
    nmo_type_descriptor_t entity_type = {
        .size = sizeof(nmo_3dentity_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&copied, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.copy(
        &legacy_reloaded, &copied, &entity_type, arena));
    ASSERT_NE(legacy_reloaded.skin, copied.skin);
    ASSERT_TRUE(nmo_3dentity_vtable.equals(&legacy_reloaded, &copied));
    ASSERT_EQ(nmo_3dentity_vtable.hash(&legacy_reloaded),
              nmo_3dentity_vtable.hash(&copied));
    copied.skin->vertices[0].legacy_before_weights ^= 1u;
    ASSERT_FALSE(nmo_3dentity_vtable.equals(&legacy_reloaded, &copied));
    copied.skin->vertices[0].legacy_before_weights ^= 1u;

    nmo_chunk_t *modern = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(modern);
    modern->class_id = NMO_CID_3DENTITY;
    modern->data_version = 6;
    modern->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(modern));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(modern, 0xABCD1234u));
    nmo_chunk_close(modern);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_3dentity_serialize(
        &legacy_reloaded, modern, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(modern));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(modern));
    uint32_t marker = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(modern, &marker));
    ASSERT_EQ(0xABCD1234u, marker);

    legacy_reloaded.skin->legacy_before_matrix = 0u;
    legacy_reloaded.skin->bones[0].legacy_before_matrix = 0u;
    legacy_reloaded.skin->vertices[0].legacy_before_position = 0u;
    legacy_reloaded.skin->vertices[0].legacy_before_indices = 0u;
    legacy_reloaded.skin->vertices[0].legacy_before_weights = 0u;
    ASSERT_EQ(NMO_OK, nmo_3dentity_serialize(
        &legacy_reloaded, modern, NULL, &serialize_context));
    nmo_chunk_close(modern);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        modern, CK_STATESAVE_3DENTITYSKINDATA, &section_dwords));
    ASSERT_EQ(42u, section_dwords);

    nmo_3dentity_state_t modern_loaded;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(
        &modern_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_3dentity_deserialize(
        &modern_loaded, modern, NULL, &deserialize_context));
    ASSERT_NOT_NULL(modern_loaded.skin);
    ASSERT_EQ(801u, modern_loaded.skin->bones[0].bone.raw_id);
    ASSERT_FLOAT_EQ(3.0f,
                    modern_loaded.skin->vertices[0].initial_pos.z, 0.0001f);
    ASSERT_FLOAT_EQ(0.75f,
                    modern_loaded.skin->vertices[0].bone_weights[0], 0.0001f);

    nmo_chunk_t *default_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(default_chunk);
    default_chunk->class_id = NMO_CID_3DENTITY;
    default_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_3dentity_serialize(
        &modern_loaded, default_chunk, NULL, &serialize_context));
    ASSERT_EQ(NMO_CHUNK_DATA_VERSION_CURRENT,
              nmo_chunk_get_data_version(default_chunk));

    source.skin = NULL;
    nmo_3dentity_vtable.destroy(&source, NULL, NULL);
    nmo_3dentity_vtable.destroy(&legacy_loaded, NULL, NULL);
    nmo_3dentity_vtable.destroy(&legacy_reloaded, NULL, NULL);
    nmo_3dentity_vtable.destroy(&copied, NULL, NULL);
    nmo_3dentity_vtable.destroy(&modern_loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, entity_scalar_refs_round_trip_unresolved_raw_ids) {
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
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_3dentity_state_t source3d;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&source3d, NULL, NULL));
    source3d.has_mesh_chunk = 1;
    source3d.current_mesh = nmo_ref_from_raw(711);
    nmo_ref_t source_meshes[] = {
        nmo_ref_from_raw(712), nmo_ref_from_raw(713),
    };
    source3d.mesh_count = 2;
    source3d.mesh_ids = source_meshes;
    source3d.has_animation_chunk = 1;
    nmo_ref_t source_animations[] = { nmo_ref_from_raw(714) };
    source3d.animation_count = 1;
    source3d.animation_ids = source_animations;
    source3d.has_entityndata_chunk = 1;
    source3d.place = nmo_ref_from_raw(722);
    source3d.parent = nmo_ref_from_raw(723);
    nmo_3dentity_skin_bone_t source_bone = {
        .bone = nmo_ref_from_raw(724),
        .bone_flags = 3,
    };
    nmo_3dentity_skin_t source_skin = {
        .bone_count = 1,
        .bones = &source_bone,
    };
    source3d.skin = &source_skin;

    nmo_chunk_t *first3d = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first3d);
    first3d->class_id = NMO_CID_3DENTITY;
    first3d->chunk_version = NMO_CHUNK_VERSION4;
    first3d->data_version = 7;
    first3d->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first3d, &write_context);
    ASSERT_EQ(NMO_OK, nmo_3dentity_serialize(
        &source3d, first3d, NULL, &serialize_context));
    nmo_chunk_close(first3d);
    nmo_chunk_set_file_context(first3d, &read_context);

    nmo_3dentity_state_t loaded3d;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&loaded3d, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_3dentity_deserialize(
        &loaded3d, first3d, NULL, &deserialize_context));
    ASSERT_EQ(711u, loaded3d.current_mesh.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded3d.current_mesh.state);
    ASSERT_EQ(2u, loaded3d.mesh_count);
    ASSERT_EQ(712u, loaded3d.mesh_ids[0].raw_id);
    ASSERT_EQ(713u, loaded3d.mesh_ids[1].raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded3d.mesh_ids[0].state);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded3d.mesh_ids[1].state);
    ASSERT_EQ(1u, loaded3d.animation_count);
    ASSERT_EQ(714u, loaded3d.animation_ids[0].raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded3d.animation_ids[0].state);
    ASSERT_EQ(722u, loaded3d.place.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded3d.place.state);
    ASSERT_EQ(723u, loaded3d.parent.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded3d.parent.state);
    ASSERT_NOT_NULL(loaded3d.skin);
    ASSERT_EQ(1u, loaded3d.skin->bone_count);
    ASSERT_EQ(724u, loaded3d.skin->bones[0].bone.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded3d.skin->bones[0].bone.state);

    nmo_chunk_t *second3d = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second3d);
    second3d->class_id = NMO_CID_3DENTITY;
    second3d->chunk_version = NMO_CHUNK_VERSION4;
    second3d->data_version = 7;
    second3d->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second3d, &write_context);
    ASSERT_EQ(NMO_OK, nmo_3dentity_serialize(
        &loaded3d, second3d, NULL, &serialize_context));
    nmo_chunk_close(second3d);
    nmo_chunk_set_file_context(second3d, &read_context);

    nmo_3dentity_state_t reloaded3d;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&reloaded3d, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_3dentity_deserialize(
        &reloaded3d, second3d, NULL, &deserialize_context));
    ASSERT_EQ(711u, reloaded3d.current_mesh.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded3d.current_mesh.state);
    ASSERT_EQ(2u, reloaded3d.mesh_count);
    ASSERT_EQ(712u, reloaded3d.mesh_ids[0].raw_id);
    ASSERT_EQ(713u, reloaded3d.mesh_ids[1].raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded3d.mesh_ids[0].state);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded3d.mesh_ids[1].state);
    ASSERT_EQ(1u, reloaded3d.animation_count);
    ASSERT_EQ(714u, reloaded3d.animation_ids[0].raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded3d.animation_ids[0].state);
    ASSERT_EQ(722u, reloaded3d.place.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded3d.place.state);
    ASSERT_EQ(723u, reloaded3d.parent.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded3d.parent.state);
    ASSERT_NOT_NULL(reloaded3d.skin);
    ASSERT_EQ(1u, reloaded3d.skin->bone_count);
    ASSERT_EQ(724u, reloaded3d.skin->bones[0].bone.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded3d.skin->bones[0].bone.state);

    nmo_3dentity_state_t copied3d;
    nmo_type_descriptor_t entity_type = {
        .size = sizeof(nmo_3dentity_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&copied3d, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.copy(
        &reloaded3d, &copied3d, &entity_type, arena));
    ASSERT_NE(reloaded3d.mesh_ids, copied3d.mesh_ids);
    ASSERT_NE(reloaded3d.animation_ids, copied3d.animation_ids);
    ASSERT_NE(reloaded3d.skin, copied3d.skin);
    ASSERT_NE(reloaded3d.skin->bones, copied3d.skin->bones);
    ASSERT_TRUE(nmo_3dentity_vtable.equals(&reloaded3d, &copied3d));
    ASSERT_EQ(nmo_3dentity_vtable.hash(&reloaded3d),
              nmo_3dentity_vtable.hash(&copied3d));

    nmo_2dentity_state_t source2d;
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(&source2d, NULL, NULL));
    source2d.has_material = true;
    source2d.material = nmo_ref_from_raw(733);
    source2d.has_parent = true;
    source2d.parent = nmo_ref_from_raw(734);

    nmo_chunk_t *first2d = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(first2d);
    first2d->class_id = NMO_CID_2DENTITY;
    first2d->chunk_version = NMO_CHUNK_VERSION4;
    first2d->data_version = 7;
    first2d->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(first2d, &write_context);
    ASSERT_EQ(NMO_OK, nmo_2dentity_serialize(
        &source2d, first2d, NULL, &serialize_context));
    nmo_chunk_close(first2d);
    nmo_chunk_set_file_context(first2d, &read_context);

    nmo_2dentity_state_t loaded2d;
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(&loaded2d, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_2dentity_deserialize(
        &loaded2d, first2d, NULL, &deserialize_context));
    ASSERT_TRUE(loaded2d.has_material);
    ASSERT_EQ(733u, loaded2d.material.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded2d.material.state);
    ASSERT_TRUE(loaded2d.has_parent);
    ASSERT_EQ(734u, loaded2d.parent.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, loaded2d.parent.state);

    nmo_chunk_t *second2d = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(second2d);
    second2d->class_id = NMO_CID_2DENTITY;
    second2d->chunk_version = NMO_CHUNK_VERSION4;
    second2d->data_version = 7;
    second2d->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(second2d, &write_context);
    ASSERT_EQ(NMO_OK, nmo_2dentity_serialize(
        &loaded2d, second2d, NULL, &serialize_context));
    nmo_chunk_close(second2d);
    nmo_chunk_set_file_context(second2d, &read_context);

    nmo_2dentity_state_t reloaded2d;
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(&reloaded2d, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_2dentity_deserialize(
        &reloaded2d, second2d, NULL, &deserialize_context));
    ASSERT_TRUE(reloaded2d.has_material);
    ASSERT_EQ(733u, reloaded2d.material.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded2d.material.state);
    ASSERT_TRUE(reloaded2d.has_parent);
    ASSERT_EQ(734u, reloaded2d.parent.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED, reloaded2d.parent.state);

    nmo_3dentity_vtable.destroy(&source3d, NULL, NULL);
    nmo_3dentity_vtable.destroy(&loaded3d, NULL, NULL);
    nmo_3dentity_vtable.destroy(&reloaded3d, NULL, NULL);
    nmo_3dentity_vtable.destroy(&copied3d, NULL, NULL);
    nmo_2dentity_vtable.destroy(&source2d, NULL, NULL);
    nmo_2dentity_vtable.destroy(&loaded2d, NULL, NULL);
    nmo_2dentity_vtable.destroy(&reloaded2d, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, entity_content_equality_ignores_storage_addresses) {
    nmo_arena_t *arenas[2] = {
        nmo_arena_create(NULL, 8192),
        nmo_arena_create(NULL, 8192),
    };
    ASSERT_NOT_NULL(arenas[0]);
    ASSERT_NOT_NULL(arenas[1]);

    nmo_3dentity_state_t states[2];
    for (size_t i = 0; i < 2; ++i) {
        ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(
            &states[i], NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
            &states[i].base.base.scripts, 101));

        states[i].current_mesh = nmo_ref_from_raw(201);
        states[i].mesh_count = 1;
        states[i].mesh_ids = nmo_arena_alloc(
            arenas[i], sizeof(*states[i].mesh_ids), _Alignof(nmo_ref_t));
        ASSERT_NOT_NULL(states[i].mesh_ids);
        states[i].mesh_ids[0] = nmo_ref_from_raw(202);
        states[i].has_mesh_chunk = 1;

        states[i].skin = nmo_arena_alloc(
            arenas[i], sizeof(*states[i].skin),
            _Alignof(nmo_3dentity_skin_t));
        ASSERT_NOT_NULL(states[i].skin);
        memset(states[i].skin, 0, sizeof(*states[i].skin));
        states[i].skin->object_init_matrix.m[0][0] = 1.0f;
        states[i].skin->bone_count = 1;
        states[i].skin->bones = nmo_arena_alloc(
            arenas[i], sizeof(*states[i].skin->bones),
            _Alignof(nmo_3dentity_skin_bone_t));
        ASSERT_NOT_NULL(states[i].skin->bones);
        memset(states[i].skin->bones, 0, sizeof(*states[i].skin->bones));
        states[i].skin->bones[0].bone = nmo_ref_from_raw(301);
        states[i].skin->bones[0].bone_flags = 3;
        states[i].skin->bones[0].inverse_bind_matrix.m[1][1] = 1.0f;

        states[i].skin->vertex_count = 1;
        states[i].skin->vertices = nmo_arena_alloc(
            arenas[i], sizeof(*states[i].skin->vertices),
            _Alignof(nmo_3dentity_skin_vertex_t));
        ASSERT_NOT_NULL(states[i].skin->vertices);
        memset(states[i].skin->vertices, 0,
               sizeof(*states[i].skin->vertices));
        states[i].skin->vertices[0].bone_count = 1;
        states[i].skin->vertices[0].initial_pos.x = 2.0f;
        states[i].skin->vertices[0].bone_indices = nmo_arena_alloc(
            arenas[i], sizeof(uint32_t), _Alignof(uint32_t));
        states[i].skin->vertices[0].bone_weights = nmo_arena_alloc(
            arenas[i], sizeof(float), _Alignof(float));
        ASSERT_NOT_NULL(states[i].skin->vertices[0].bone_indices);
        ASSERT_NOT_NULL(states[i].skin->vertices[0].bone_weights);
        states[i].skin->vertices[0].bone_indices[0] = 0;
        states[i].skin->vertices[0].bone_weights[0] = 0.5f;

        states[i].skin->normal_count = 1;
        states[i].skin->normals = nmo_arena_alloc(
            arenas[i], sizeof(*states[i].skin->normals),
            _Alignof(nmo_vector_t));
        ASSERT_NOT_NULL(states[i].skin->normals);
        states[i].skin->normals[0] = (nmo_vector_t){0.0f, 1.0f, 0.0f};
        states[i].skin->normals_present = 1;
    }

    ASSERT_NE(states[0].base.base.scripts.data,
              states[1].base.base.scripts.data);
    ASSERT_NE(states[0].mesh_ids, states[1].mesh_ids);
    ASSERT_NE(states[0].skin, states[1].skin);
    ASSERT_NE(states[0].skin->vertices[0].bone_weights,
              states[1].skin->vertices[0].bone_weights);
    ASSERT_TRUE(nmo_3dentity_vtable.equals(&states[0], &states[1]));
    ASSERT_EQ(nmo_3dentity_vtable.hash(&states[0]),
              nmo_3dentity_vtable.hash(&states[1]));

    states[1].skin->vertices[0].bone_weights[0] = 0.75f;
    ASSERT_FALSE(nmo_3dentity_vtable.equals(&states[0], &states[1]));

    for (size_t i = 0; i < 2; ++i) {
        nmo_3dentity_vtable.destroy(&states[i], NULL, NULL);
        nmo_arena_destroy(arenas[i]);
    }
}

TEST(chunk_id_remap, entity_copy_clones_inherited_and_skin_state) {
    nmo_arena_t *source_arena = nmo_arena_create(NULL, 8192);
    nmo_arena_t *copy_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(source_arena);
    ASSERT_NOT_NULL(copy_arena);

    nmo_3dentity_state_t source;
    nmo_3dentity_state_t copy;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &source.base.base.scripts, 101));

    source.skin = nmo_arena_alloc(
        source_arena, sizeof(*source.skin),
        _Alignof(nmo_3dentity_skin_t));
    ASSERT_NOT_NULL(source.skin);
    memset(source.skin, 0, sizeof(*source.skin));
    source.skin->vertex_count = 1;
    source.skin->vertices = nmo_arena_alloc(
        source_arena, sizeof(*source.skin->vertices),
        _Alignof(nmo_3dentity_skin_vertex_t));
    ASSERT_NOT_NULL(source.skin->vertices);
    memset(source.skin->vertices, 0, sizeof(*source.skin->vertices));
    source.skin->vertices[0].bone_count = 1;
    source.skin->vertices[0].bone_indices = nmo_arena_alloc(
        source_arena, sizeof(uint32_t), _Alignof(uint32_t));
    source.skin->vertices[0].bone_weights = nmo_arena_alloc(
        source_arena, sizeof(float), _Alignof(float));
    ASSERT_NOT_NULL(source.skin->vertices[0].bone_indices);
    ASSERT_NOT_NULL(source.skin->vertices[0].bone_weights);
    source.skin->vertices[0].bone_indices[0] = 0;
    source.skin->vertices[0].bone_weights[0] = 0.5f;

    nmo_type_descriptor_t entity_type = {
        .size = sizeof(nmo_3dentity_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.copy(
        &source, &copy, &entity_type, copy_arena));
    ASSERT_NE(source.base.base.scripts.data,
              copy.base.base.scripts.data);
    ASSERT_NE(source.skin, copy.skin);
    ASSERT_NE(source.skin->vertices, copy.skin->vertices);
    ASSERT_NE(source.skin->vertices[0].bone_indices,
              copy.skin->vertices[0].bone_indices);
    ASSERT_NE(source.skin->vertices[0].bone_weights,
              copy.skin->vertices[0].bone_weights);
    ASSERT_TRUE(nmo_3dentity_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_3dentity_vtable.hash(&source),
              nmo_3dentity_vtable.hash(&copy));

    fail_after_allocator_state_t allocator_state = {
        .allowed_allocations = 2,
    };
    nmo_allocator_t failing_allocator = nmo_allocator_custom(
        fail_after_alloc, fail_after_free, &allocator_state);
    nmo_arena_t *failing_arena = nmo_arena_create(
        &failing_allocator, 1);
    ASSERT_NOT_NULL(failing_arena);
    allocator_state.allowed_allocations = allocator_state.allocation_count;
    nmo_ref_t previous_mesh = nmo_ref_from_raw(909);
    nmo_3dentity_state_t preserved;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(
        &preserved, NULL, NULL));
    preserved.entity_flags = 0x12345678u;
    preserved.mesh_count = 1;
    preserved.mesh_ids = &previous_mesh;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_3dentity_vtable.copy(
        &source, &preserved, &entity_type, failing_arena));
    ASSERT_EQ(0x12345678u, preserved.entity_flags);
    ASSERT_EQ(1u, preserved.mesh_count);
    ASSERT_EQ(&previous_mesh, preserved.mesh_ids);
    ASSERT_EQ(909u, preserved.mesh_ids[0].raw_id);

    copy.skin->vertices[0].bone_weights[0] = 0.75f;
    ASSERT_EQ(0.5f, source.skin->vertices[0].bone_weights[0]);
    ASSERT_FALSE(nmo_3dentity_vtable.equals(&source, &copy));

    nmo_3dentity_vtable.destroy(&preserved, NULL, NULL);
    nmo_3dentity_vtable.destroy(&copy, NULL, NULL);
    nmo_3dentity_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(failing_arena);
    nmo_arena_destroy(copy_arena);
    nmo_arena_destroy(source_arena);
}

TEST(chunk_id_remap, object3d_delegates_state_operations) {
    nmo_arena_t *source_arena = nmo_arena_create(NULL, 8192);
    nmo_arena_t *copy_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(source_arena);
    ASSERT_NOT_NULL(copy_arena);

    nmo_3dobject_state_t source;
    nmo_3dobject_state_t copy;
    ASSERT_EQ(NMO_OK, nmo_3dobject_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_3dobject_vtable.create(&copy, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &source.entity.base.base.scripts, 101));
    source.entity.mesh_count = 1;
    source.entity.mesh_ids = nmo_arena_alloc(
        source_arena, sizeof(*source.entity.mesh_ids),
        _Alignof(nmo_ref_t));
    ASSERT_NOT_NULL(source.entity.mesh_ids);
    source.entity.mesh_ids[0] = nmo_ref_from_raw(201);

    nmo_type_descriptor_t object_type = {
        .size = sizeof(nmo_3dobject_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_3dobject_vtable.copy(
        &source, &copy, &object_type, copy_arena));
    ASSERT_NE(source.entity.base.base.scripts.data,
              copy.entity.base.base.scripts.data);
    ASSERT_NE(source.entity.mesh_ids, copy.entity.mesh_ids);
    ASSERT_TRUE(nmo_3dobject_vtable.equals(&source, &copy));
    ASSERT_EQ(nmo_3dobject_vtable.hash(&source),
              nmo_3dobject_vtable.hash(&copy));

    copy.entity.mesh_ids[0] = nmo_ref_from_raw(202);
    ASSERT_EQ(201u, source.entity.mesh_ids[0].raw_id);
    ASSERT_FALSE(nmo_3dobject_vtable.equals(&source, &copy));

    nmo_3dobject_vtable.destroy(&copy, NULL, NULL);
    nmo_3dobject_vtable.destroy(&source, NULL, NULL);
    nmo_arena_destroy(copy_arena);
    nmo_arena_destroy(source_arena);
}

TEST(chunk_id_remap, entity_scalar_ref_sections_reject_truncation_atomically) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *chunk3d = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk3d);
    chunk3d->class_id = NMO_CID_3DENTITY;
    chunk3d->data_version = 7;
    chunk3d->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk3d));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk3d, CK_STATESAVE_MESHS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(chunk3d, 744));
    nmo_chunk_close(chunk3d);

    nmo_3dentity_state_t state3d;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&state3d, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &state3d.base.base, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &state3d.base.base.scripts, 901));
    nmo_ref_t old_mesh = nmo_ref_from_raw(902);
    state3d.entity_flags = 0x12345678u;
    state3d.has_mesh_chunk = 1;
    state3d.current_mesh = nmo_ref_from_raw(903);
    state3d.mesh_count = 1;
    state3d.mesh_ids = &old_mesh;
    ASSERT_NE(NMO_OK, nmo_3dentity_deserialize(
        &state3d, chunk3d, NULL, &deserialize_context));
    ASSERT_EQ(0x12345678u, state3d.entity_flags);
    ASSERT_TRUE(state3d.has_mesh_chunk);
    ASSERT_EQ(903u, state3d.current_mesh.raw_id);
    ASSERT_EQ(1u, state3d.mesh_count);
    ASSERT_EQ(&old_mesh, state3d.mesh_ids);
    ASSERT_EQ(902u, state3d.mesh_ids[0].raw_id);
    ASSERT_EQ(1u, state3d.base.base.scripts.count);
    ASSERT_EQ(901u, nmo_beobject_script_array_get_id(
        &state3d.base.base.scripts, 0));
    nmo_array_dispose(&state3d.base.base.scripts);
    nmo_array_dispose(&state3d.base.base.attributes);
    nmo_array_dispose(&state3d.base.base.legacy_attributes);
    nmo_3dentity_vtable.destroy(&state3d, NULL, NULL);

    nmo_chunk_t *animation_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(animation_chunk);
    animation_chunk->class_id = NMO_CID_3DENTITY;
    animation_chunk->data_version = 7;
    animation_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(animation_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        animation_chunk, CK_STATESAVE_ANIMATION));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(animation_chunk, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_item(animation_chunk, 745));
    nmo_chunk_close(animation_chunk);

    nmo_3dentity_state_t animation_state;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(
        &animation_state, NULL, NULL));
    ASSERT_NE(NMO_OK, nmo_3dentity_deserialize(
        &animation_state, animation_chunk, NULL, &deserialize_context));
    ASSERT_FALSE(animation_state.has_animation_chunk);
    ASSERT_EQ(0u, animation_state.animation_count);
    ASSERT_NULL(animation_state.animation_ids);
    nmo_3dentity_vtable.destroy(&animation_state, NULL, NULL);

    nmo_chunk_t *parent3d_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(parent3d_chunk);
    parent3d_chunk->class_id = NMO_CID_3DENTITY;
    parent3d_chunk->data_version = 7;
    parent3d_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(parent3d_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        parent3d_chunk, CK_STATESAVE_PARENT));
    nmo_chunk_close(parent3d_chunk);

    nmo_3dentity_state_t parent3d_state;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&parent3d_state, NULL, NULL));
    ASSERT_NE(NMO_OK, nmo_3dentity_deserialize(
        &parent3d_state, parent3d_chunk, NULL, &deserialize_context));
    ASSERT_FALSE(parent3d_state.has_parent_chunk);
    ASSERT_EQ(NMO_REF_NONE, parent3d_state.parent.state);
    nmo_3dentity_vtable.destroy(&parent3d_state, NULL, NULL);

    nmo_chunk_t *chunk2d = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk2d);
    chunk2d->class_id = NMO_CID_2DENTITY;
    chunk2d->data_version = 7;
    chunk2d->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk2d));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        chunk2d, CK_STATESAVE_2DENTITYONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk2d, 0));
    for (size_t i = 0; i < 4; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk2d, 0.0f));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        chunk2d, CK_STATESAVE_2DENTITYMATERIAL));
    nmo_chunk_close(chunk2d);

    nmo_2dentity_state_t state2d;
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(&state2d, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(
        &state2d.base.base, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &state2d.base.base.scripts, 911));
    state2d.flags = 0xCAFEBABEu;
    state2d.rect.left = 12.5f;
    state2d.has_material = true;
    state2d.material = nmo_ref_from_raw(912);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_2dentity_deserialize(
        &state2d, chunk2d, NULL, &deserialize_context));
    ASSERT_EQ(0xCAFEBABEu, state2d.flags);
    ASSERT_EQ(12.5f, state2d.rect.left);
    ASSERT_TRUE(state2d.has_material);
    ASSERT_EQ(912u, state2d.material.raw_id);
    ASSERT_EQ(1u, state2d.base.base.scripts.count);
    ASSERT_EQ(911u, nmo_beobject_script_array_get_id(
        &state2d.base.base.scripts, 0));
    nmo_array_dispose(&state2d.base.base.scripts);
    nmo_array_dispose(&state2d.base.base.attributes);
    nmo_array_dispose(&state2d.base.base.legacy_attributes);
    nmo_2dentity_vtable.destroy(&state2d, NULL, NULL);

    nmo_chunk_t *parent2d_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(parent2d_chunk);
    parent2d_chunk->class_id = NMO_CID_2DENTITY;
    parent2d_chunk->data_version = 7;
    parent2d_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(parent2d_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        parent2d_chunk, CK_STATESAVE_2DENTITYONLY));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
        parent2d_chunk, NMO_CK2DENTITY_FLAG_PARENT));
    for (size_t i = 0; i < 4; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_float(parent2d_chunk, 0.0f));
    }
    nmo_chunk_close(parent2d_chunk);

    nmo_2dentity_state_t parent2d_state;
    ASSERT_EQ(NMO_OK, nmo_2dentity_vtable.create(&parent2d_state, NULL, NULL));
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_2dentity_deserialize(
        &parent2d_state, parent2d_chunk, NULL, &deserialize_context));
    ASSERT_FALSE(parent2d_state.has_parent);
    ASSERT_EQ(NMO_REF_NONE, parent2d_state.parent.state);
    nmo_2dentity_vtable.destroy(&parent2d_state, NULL, NULL);

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, entity_sections_do_not_borrow_following_identifiers) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_3dentity_state_t state;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&state, NULL, NULL));
    state.entity_flags = 0xCAFEBABEu;

    nmo_chunk_t *animation = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(animation);
    animation->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(animation));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        animation, CK_STATESAVE_ANIMATION));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(animation, 0));
    nmo_chunk_close(animation);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_3dentity_deserialize(
        &state, animation, NULL, &deserialize_context));
    ASSERT_EQ(0xCAFEBABEu, state.entity_flags);

    nmo_chunk_t *meshes = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(meshes);
    meshes->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(meshes));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        meshes, CK_STATESAVE_MESHS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(meshes, 744));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(meshes, 0));
    nmo_chunk_close(meshes);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_3dentity_deserialize(
        &state, meshes, NULL, &deserialize_context));
    ASSERT_EQ(0xCAFEBABEu, state.entity_flags);

    nmo_chunk_t *entity_data = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(entity_data);
    entity_data->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(entity_data));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        entity_data, CK_STATESAVE_3DENTITYNDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(entity_data, 0));
    for (size_t i = 0; i < 12; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(entity_data, 0));
    }
    nmo_chunk_close(entity_data);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_3dentity_deserialize(
        &state, entity_data, NULL, &deserialize_context));
    ASSERT_EQ(0xCAFEBABEu, state.entity_flags);

    nmo_chunk_t *parent = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(parent);
    parent->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(parent));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        parent, CK_STATESAVE_PARENT));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(parent, 0));
    nmo_chunk_close(parent);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_3dentity_deserialize(
        &state, parent, NULL, &deserialize_context));
    ASSERT_EQ(0xCAFEBABEu, state.entity_flags);

    nmo_chunk_t *flags = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(flags);
    flags->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(flags));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        flags, CK_STATESAVE_3DENTITYFLAGS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(flags, 0));
    nmo_chunk_close(flags);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_3dentity_deserialize(
        &state, flags, NULL, &deserialize_context));
    ASSERT_EQ(0xCAFEBABEu, state.entity_flags);

    nmo_chunk_t *matrix = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(matrix);
    matrix->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(matrix));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        matrix, CK_STATESAVE_3DENTITYMATRIX));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(matrix, 0));
    for (size_t i = 0; i < 15; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(matrix, 0));
    }
    nmo_chunk_close(matrix);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_3dentity_deserialize(
        &state, matrix, NULL, &deserialize_context));
    ASSERT_EQ(0xCAFEBABEu, state.entity_flags);

    nmo_chunk_t *skin = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(skin);
    skin->data_version = 7;
    skin->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(skin));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        skin, CK_STATESAVE_3DENTITYSKINDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(skin, 0));
    for (size_t i = 0; i < 16; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(skin, 0));
    }
    nmo_chunk_close(skin);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_3dentity_deserialize(
        &state, skin, NULL, &deserialize_context));
    ASSERT_EQ(0xCAFEBABEu, state.entity_flags);
    ASSERT_NULL(state.skin);

    const struct {
        uint32_t identifier;
        size_t payload_dwords;
    } trailing_sections[] = {
        {CK_STATESAVE_ANIMATION, 1u},
        {CK_STATESAVE_MESHS, 2u},
        {CK_STATESAVE_3DENTITYNDATA, 14u},
        {CK_STATESAVE_PARENT, 1u},
        {CK_STATESAVE_3DENTITYFLAGS, 2u},
        {CK_STATESAVE_3DENTITYMATRIX, 17u},
        {CK_STATESAVE_3DENTITYSKINDATA, 18u},
    };
    for (size_t i = 0;
         i < sizeof(trailing_sections) / sizeof(trailing_sections[0]);
         ++i) {
        nmo_chunk_t *trailing = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(trailing);
        trailing->data_version = 7;
        trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            trailing, trailing_sections[i].identifier));
        for (size_t j = 0; j < trailing_sections[i].payload_dwords; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0x12345678u));
        nmo_chunk_close(trailing);

        {
            /* Load reads the fields of the section and ignores the rest. */
            nmo_3dentity_state_t extra_16;
            ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&extra_16, NULL, NULL));
            ASSERT_EQ(NMO_OK, nmo_3dentity_deserialize(&extra_16, trailing, NULL, &deserialize_context));
            nmo_3dentity_vtable.destroy(&extra_16, NULL, NULL);
        }
        ASSERT_EQ(0xCAFEBABEu, state.entity_flags);
        ASSERT_NULL(state.skin);
    }

    nmo_3dentity_vtable.destroy(&state, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, entity_skin_rejects_negative_vertex_bone_count_atomically) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_3DENTITY;
    chunk->data_version = 7;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        chunk, CK_STATESAVE_3DENTITYSKINDATA));
    nmo_matrix_t identity = {
        {{1, 0, 0, 0},
         {0, 1, 0, 0},
         {0, 0, 1, 0},
         {0, 0, 0, 1}}
    };
    ASSERT_EQ(NMO_OK, nmo_chunk_write_matrix(chunk, &identity));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(chunk, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, -1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, 0.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, 0.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, 0.0f));
    nmo_chunk_close(chunk);

    nmo_3dentity_state_t state;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&state, NULL, NULL));
    state.entity_flags = 0x12345678u;
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_3dentity_deserialize(
        &state, chunk, NULL, &deserialize_context));
    ASSERT_EQ(0x12345678u, state.entity_flags);
    ASSERT_NULL(state.skin);
    nmo_3dentity_vtable.destroy(&state, NULL, NULL);

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, entity_skin_rejects_oversized_counts_before_allocation) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_matrix_t identity = {
        {{1, 0, 0, 0},
         {0, 1, 0, 0},
         {0, 0, 1, 0},
         {0, 0, 0, 1}}
    };

    nmo_chunk_t *bones = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(bones);
    bones->class_id = NMO_CID_3DENTITY;
    bones->data_version = 7;
    bones->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(bones));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        bones, CK_STATESAVE_3DENTITYSKINDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_matrix(bones, &identity));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(bones, 100000));
    nmo_chunk_close(bones);

    nmo_3dentity_state_t state;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&state, NULL, NULL));
    state.entity_flags = 0x12345678u;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_3dentity_deserialize(
        &state, bones, NULL, &deserialize_context));
    ASSERT_EQ(0x12345678u, state.entity_flags);
    ASSERT_NULL(state.skin);

    nmo_chunk_t *vertices = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(vertices);
    vertices->class_id = NMO_CID_3DENTITY;
    vertices->data_version = 7;
    vertices->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(vertices));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        vertices, CK_STATESAVE_3DENTITYSKINDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_matrix(vertices, &identity));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(vertices, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(vertices, 100000));
    nmo_chunk_close(vertices);

    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_3dentity_deserialize(
        &state, vertices, NULL, &deserialize_context));
    ASSERT_EQ(0x12345678u, state.entity_flags);
    ASSERT_NULL(state.skin);

    nmo_chunk_t *vertex_bones = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(vertex_bones);
    vertex_bones->class_id = NMO_CID_3DENTITY;
    vertex_bones->data_version = 7;
    vertex_bones->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(vertex_bones));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        vertex_bones, CK_STATESAVE_3DENTITYSKINDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_matrix(vertex_bones, &identity));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(vertex_bones, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(vertex_bones, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(vertex_bones, INT32_MAX));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(vertex_bones, 0.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(vertex_bones, 0.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(vertex_bones, 0.0f));
    nmo_chunk_close(vertex_bones);

    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_3dentity_deserialize(
        &state, vertex_bones, NULL, &deserialize_context));
    ASSERT_EQ(0x12345678u, state.entity_flags);
    ASSERT_NULL(state.skin);

    nmo_3dentity_vtable.destroy(&state, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, entity_skin_propagates_truncated_bone_indices_atomically) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_3DENTITY;
    chunk->data_version = 7;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        chunk, CK_STATESAVE_3DENTITYSKINDATA));
    nmo_matrix_t identity = {
        {{1, 0, 0, 0},
         {0, 1, 0, 0},
         {0, 0, 1, 0},
         {0, 0, 0, 1}}
    };
    ASSERT_EQ(NMO_OK, nmo_chunk_write_matrix(chunk, &identity));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(chunk, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    nmo_vector_t initial_pos = {0};
    ASSERT_EQ(NMO_OK, nmo_chunk_write_vector3(chunk, &initial_pos));
    nmo_chunk_close(chunk);

    nmo_3dentity_state_t state;
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&state, NULL, NULL));
    state.entity_flags = 0x12345678u;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_3dentity_deserialize(
        &state, chunk, NULL, &deserialize_context));
    ASSERT_EQ(0x12345678u, state.entity_flags);
    ASSERT_NULL(state.skin);
    nmo_3dentity_vtable.destroy(&state, NULL, NULL);

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, entity_serializer_does_not_publish_partial_chunk) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(arena);
    nmo_id_remap_t *runtime_to_file = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(runtime_to_file);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_chunk_file_context_t file_context = {
        .runtime_to_file = runtime_to_file,
    };

    nmo_3dentity_state_t state = {0};
    state.has_mesh_chunk = 1;
    state.current_mesh = nmo_ref_from_id(123);

    nmo_chunk_t *target = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(target);
    target->class_id = NMO_CID_3DENTITY;
    target->data_version = 7;
    nmo_chunk_set_file_context(target, &file_context);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(target, 0x12345678u));
    nmo_chunk_close(target);

    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_3dentity_serialize(
        &state, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(target));
    uint32_t preserved = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(target, &preserved));
    ASSERT_EQ(0x12345678u, preserved);

    state.has_mesh_chunk = 0;
    state.current_mesh = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    nmo_3dentity_skin_t invalid_skin = {0};
    state.skin = &invalid_skin;

    invalid_skin.bone_count = 1;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_3dentity_vtable.validate(
        &state, NULL, NULL));
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_3dentity_serialize(
        &state, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));

    invalid_skin.bone_count = 0;
    invalid_skin.vertex_count = 1;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_3dentity_serialize(
        &state, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));

    nmo_3dentity_skin_vertex_t invalid_vertex = {0};
    invalid_vertex.bone_count = 1;
    invalid_skin.vertices = &invalid_vertex;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_3dentity_serialize(
        &state, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));

    nmo_3dentity_skin_bone_t unmapped_bone = {
        .bone = nmo_ref_from_id(124),
    };
    invalid_skin.bone_count = 1;
    invalid_skin.bones = &unmapped_bone;
    invalid_skin.vertex_count = 0;
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_3dentity_serialize(
        &state, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));

    state.skin = NULL;
    nmo_ref_t mesh = nmo_ref_from_raw(456);
    state.mesh_ids = &mesh;
    state.mesh_count = (uint32_t)INT32_MAX + 1u;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_3dentity_serialize(
        &state, target, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(target));

    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, new_entity_and_body_part_start_with_the_engine_constructor_state);
    REGISTER_TEST(chunk_id_remap, entity_legacy_sections_are_ignored_next_to_ndata);
    REGISTER_TEST(chunk_id_remap, scalar_ref_sections_do_not_publish_truncated_state);
    REGISTER_TEST(chunk_id_remap, entity3d_legacy_matrix_prefix_round_trips);
    REGISTER_TEST(chunk_id_remap, entity3d_skin_layout_follows_data_version);
    REGISTER_TEST(chunk_id_remap, entity_scalar_refs_round_trip_unresolved_raw_ids);
    REGISTER_TEST(chunk_id_remap, entity_content_equality_ignores_storage_addresses);
    REGISTER_TEST(chunk_id_remap, entity_copy_clones_inherited_and_skin_state);
    REGISTER_TEST(chunk_id_remap, object3d_delegates_state_operations);
    REGISTER_TEST(chunk_id_remap, entity_scalar_ref_sections_reject_truncation_atomically);
    REGISTER_TEST(chunk_id_remap, entity_sections_do_not_borrow_following_identifiers);
    REGISTER_TEST(chunk_id_remap, entity_skin_rejects_negative_vertex_bone_count_atomically);
    REGISTER_TEST(chunk_id_remap, entity_skin_rejects_oversized_counts_before_allocation);
    REGISTER_TEST(chunk_id_remap, entity_skin_propagates_truncated_bone_indices_atomically);
    REGISTER_TEST(chunk_id_remap, entity_serializer_does_not_publish_partial_chunk);
TEST_MAIN_END()
