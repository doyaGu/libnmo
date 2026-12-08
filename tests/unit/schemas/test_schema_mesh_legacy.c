#include "schema_test_helpers.h"

TEST(chunk_id_remap, mesh_material_refs_round_trip_without_compaction) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, 0, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_id_remap_t *file_to_runtime = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_to_runtime);
    nmo_chunk_file_context_t read_context = {
        .file_to_runtime = file_to_runtime,
    };

    nmo_mesh_state_t source;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&source, NULL, NULL));
    source.flags = 0xF1234567u;
    source.has_material_groups = 1;
    nmo_material_group_t groups[] = {
        {.material = nmo_ref_from_raw(701), .padding = 11},
        {.material = nmo_ref_from_raw(NMO_OBJECT_ID_NONE), .padding = -12},
        {.material = nmo_ref_from_raw(703), .padding = 13},
    };
    source.material_group_count = 3;
    source.material_groups = groups;

    nmo_vertex_t vertices[3] = {0};
    vertices[1].position.x = 1.0f;
    vertices[2].position.y = 1.0f;
    uint32_t colors[] = {1, 2, 3};
    uint32_t specular[] = {4, 5, 6};
    source.vertex_count = 3;
    source.vertices = vertices;
    source.vertex_colors = colors;
    source.vertex_specular = specular;
    nmo_face_t face = {.material_group_idx = 2, .channel_mask = 0xFFFFu};
    uint16_t face_indices[] = {0, 1, 2};
    source.face_count = 1;
    source.faces = &face;
    source.face_vertex_indices = face_indices;

    nmo_vector2_t channel_uv = {.x = 0.25f, .y = 0.75f};
    nmo_material_channel_t channel = {
        .material = nmo_ref_from_raw(704),
        .flags = 0xAABBCCDDu,
        .source_blend = 3,
        .dest_blend = 5,
        .uv_count = 1,
        .uv_coords = &channel_uv,
    };
    source.has_material_channels = 1;
    source.material_channel_count = 1;
    source.material_channels = &channel;

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_MESH;
    chunk->chunk_version = NMO_CHUNK_VERSION4;
    chunk->data_version = 9;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_mesh_serialize(
        &source, chunk, NULL, &serialize_context));
    nmo_chunk_close(chunk);
    nmo_chunk_set_file_context(chunk, &read_context);

    nmo_mesh_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(
        &loaded, chunk, NULL, &deserialize_context));
    ASSERT_EQ(0xF1234567u, loaded.flags);
    ASSERT_TRUE(loaded.has_material_groups);
    ASSERT_EQ(3u, loaded.material_group_count);
    ASSERT_EQ(701u, loaded.material_groups[0].material.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED,
              loaded.material_groups[0].material.state);
    ASSERT_EQ(11, loaded.material_groups[0].padding);
    ASSERT_EQ(NMO_REF_NONE, loaded.material_groups[1].material.state);
    ASSERT_EQ(-12, loaded.material_groups[1].padding);
    ASSERT_EQ(703u, loaded.material_groups[2].material.raw_id);
    ASSERT_EQ(13, loaded.material_groups[2].padding);
    ASSERT_EQ(2u, loaded.faces[0].material_group_idx);
    ASSERT_TRUE(loaded.has_material_channels);
    ASSERT_EQ(704u, loaded.material_channels[0].material.raw_id);
    ASSERT_EQ(NMO_REF_UNRESOLVED,
              loaded.material_channels[0].material.state);
    ASSERT_EQ(1u, loaded.material_channels[0].uv_count);
    ASSERT_EQ(0.25f, loaded.material_channels[0].uv_coords[0].x);
    ASSERT_EQ(0.75f, loaded.material_channels[0].uv_coords[0].y);

    nmo_chunk_t *roundtrip = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(roundtrip);
    roundtrip->class_id = NMO_CID_MESH;
    roundtrip->chunk_version = NMO_CHUNK_VERSION4;
    roundtrip->data_version = 9;
    roundtrip->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_mesh_serialize(
        &loaded, roundtrip, NULL, &serialize_context));
    nmo_chunk_close(roundtrip);
    nmo_chunk_set_file_context(roundtrip, &read_context);

    nmo_mesh_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(
        &reloaded, roundtrip, NULL, &deserialize_context));
    ASSERT_EQ(3u, reloaded.material_group_count);
    ASSERT_EQ(701u, reloaded.material_groups[0].material.raw_id);
    ASSERT_EQ(NMO_REF_NONE, reloaded.material_groups[1].material.state);
    ASSERT_EQ(-12, reloaded.material_groups[1].padding);
    ASSERT_EQ(703u, reloaded.material_groups[2].material.raw_id);
    ASSERT_EQ(2u, reloaded.faces[0].material_group_idx);
    ASSERT_EQ(704u, reloaded.material_channels[0].material.raw_id);
    ASSERT_EQ(1u, reloaded.material_channels[0].uv_count);

    nmo_mesh_vtable.destroy(&source, NULL, NULL);
    nmo_mesh_vtable.destroy(&loaded, NULL, NULL);
    nmo_mesh_vtable.destroy(&reloaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, mesh_writes_the_current_layout) {
    /* RCKMesh::Save always writes the current layout. A mesh read from an
     * older version is written as the current one. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_mesh_state_t source;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&source, NULL, NULL));
    source.flags = VXMESH_VISIBLE | VXMESH_RENDERCHANNELS | VXMESH_PROCEDURALUV;
    nmo_vertex_t vertices[3] = {0};
    vertices[0].normal.z = 1.0f;
    vertices[1].position.x = 1.0f;
    vertices[1].uv.x = 0.25f;
    vertices[2].position.y = 1.0f;
    uint32_t colors[3] = {0x11u, 0x22u, 0x33u};
    uint32_t specular[3] = {0u, 0u, 0u};
    source.vertex_count = 3u;
    source.vertices = vertices;
    source.vertex_colors = colors;
    source.vertex_specular = specular;

    nmo_face_t faces[2] = {
        {.material_group_idx = 5u, .channel_mask = 0x1234u},
        {.material_group_idx = 6u, .channel_mask = 0xABCDu},
    };
    uint16_t face_indices[6] = {0u, 1u, 2u, 2u, 1u, 0u};
    source.face_count = 2u;
    source.faces = faces;
    source.face_vertex_indices = face_indices;
    nmo_material_group_t groups[7] = {0};
    source.has_material_groups = 1u;
    source.material_group_count = 7u;
    source.material_groups = groups;
    uint16_t line_indices[2] = {0x12u, 0x234u};
    source.line_count = 1u;
    source.line_indices = line_indices;
    nmo_material_channel_t channel = {
        .material = nmo_ref_from_raw(NMO_OBJECT_ID_NONE),
    };
    source.has_material_channels = 1u;
    source.material_channel_count = 1u;
    source.material_channels = &channel;

    /* A chunk that says data_version 8 is written as the current version. */
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_MESH;
    chunk->data_version = 8u;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_mesh_serialize(
        &source, chunk, NULL, &serialize_context));
    nmo_chunk_close(chunk);
    ASSERT_EQ(NMO_CHUNK_DATA_VERSION_CURRENT, nmo_chunk_get_data_version(chunk));

    size_t section_dwords = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        chunk, CK_STATESAVE_MESHVERTICES, &section_dwords));
    ASSERT_EQ(31u, section_dwords);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        chunk, CK_STATESAVE_MESHFACES, &section_dwords));
    ASSERT_EQ(5u, section_dwords);
    int32_t serialized_count = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(chunk, &serialized_count));
    ASSERT_EQ(2, serialized_count);
    uint32_t packed_face_word = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(chunk, &packed_face_word));
    ASSERT_EQ(0x00010000u, packed_face_word);
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(chunk, &packed_face_word));
    ASSERT_EQ(0x00050002u, packed_face_word);
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(chunk, &packed_face_word));
    ASSERT_EQ(0x00010002u, packed_face_word);
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(chunk, &packed_face_word));
    ASSERT_EQ(0x00060000u, packed_face_word);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        chunk, CK_STATESAVE_MESHLINES, &section_dwords));
    ASSERT_EQ(3u, section_dwords);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(
        chunk, CK_STATESAVE_MESHFACECHANMASK, &section_dwords));
    ASSERT_EQ(2u, section_dwords);

    nmo_mesh_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(
        &loaded, chunk, NULL, &deserialize_context));
    ASSERT_EQ(5u, loaded.faces[0].material_group_idx);
    ASSERT_EQ(0x1234u, loaded.faces[0].channel_mask);
    ASSERT_EQ(0xABCDu, loaded.faces[1].channel_mask);
    ASSERT_EQ(0x234u, loaded.line_indices[1]);
    ASSERT_FLOAT_EQ(1.0f, loaded.vertices[1].position.x, 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, loaded.vertices[0].normal.z, 0.0001f);
    ASSERT_FLOAT_EQ(0.25f, loaded.vertices[1].uv.x, 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, loaded.faces[0].normal.z, 0.0001f);
    ASSERT_FLOAT_EQ(-1.0f, loaded.faces[1].normal.z, 0.0001f);

    /* Face material indices are 16 bits wide. */
    faces[0].material_group_idx = 70000u;
    nmo_chunk_t *rejected = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(rejected);
    rejected->class_id = NMO_CID_MESH;
    rejected->data_version = 9u;
    rejected->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(rejected));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(rejected, 0xABCD1234u));
    nmo_chunk_close(rejected);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_mesh_serialize(
        &source, rejected, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(rejected));

    nmo_mesh_vtable.destroy(&source, NULL, NULL);
    nmo_mesh_vtable.destroy(&loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, legacy_mesh_vertices_version_5_follow_the_lit_mode) {
    /* From data version 5: [n][save flags] and an unframed block. A lit mesh
     * stores positions, normals (unless flag 4) and the UVs; a mesh with
     * VXMESH_PRELITMODE stores positions, diffuse, specular and the UVs. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *lit = begin_legacy_mesh_chunk(arena, 5, 0u);
    ASSERT_NOT_NULL(lit);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(lit, CK_STATESAVE_MESHVERTICES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(lit, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(lit, 0x08u));    /* uniform UV */
    const float lit_block[] = {1, 2, 3, 4, 5, 6,              /* positions */
                               0, 0, 1, 0, 1, 0,              /* normals */
                               0.25f, 0.75f};                 /* the one UV */
    write_floats(lit, lit_block, sizeof(lit_block) / sizeof(lit_block[0]));
    nmo_chunk_close(lit);

    nmo_mesh_state_t state;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(&state, lit, NULL, &deserialize_context));
    ASSERT_EQ(2u, state.vertex_count);
    ASSERT_FLOAT_EQ(5.0f, state.vertices[1].position.y, 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, state.vertices[0].normal.z, 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, state.vertices[1].normal.y, 0.0001f);
    ASSERT_FLOAT_EQ(0.25f, state.vertices[1].uv.x, 0.0001f);
    ASSERT_FLOAT_EQ(0.75f, state.vertices[0].uv.y, 0.0001f);
    /* A lit mesh stores no colors: they keep the defaults. */
    ASSERT_EQ(0xFFFFFFFFu, state.vertex_colors[0]);
    ASSERT_EQ(0u, state.vertex_specular[1]);

    nmo_chunk_t *prelit = begin_legacy_mesh_chunk(arena, 6, VXMESH_PRELITMODE);
    ASSERT_NOT_NULL(prelit);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(prelit, CK_STATESAVE_MESHVERTICES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(prelit, 2));
    /* uniform diffuse, specular per vertex, positions external */
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(prelit, 0x01u | 0x10u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(prelit, 0xFF112233u));     /* diffuse */
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(prelit, 0x00000001u));     /* specular 0 */
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(prelit, 0x00000002u));     /* specular 1 */
    const float prelit_uv[] = {0, 0, 1, 1};
    write_floats(prelit, prelit_uv, 4);
    nmo_chunk_close(prelit);

    nmo_mesh_state_t prelit_state;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&prelit_state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(
        &prelit_state, prelit, NULL, &deserialize_context));
    ASSERT_EQ(0xFF112233u, prelit_state.vertex_colors[0]);
    ASSERT_EQ(0xFF112233u, prelit_state.vertex_colors[1]);
    ASSERT_EQ(1u, prelit_state.vertex_specular[0]);
    ASSERT_EQ(2u, prelit_state.vertex_specular[1]);
    ASSERT_FLOAT_EQ(0.0f, prelit_state.vertices[1].position.x, 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, prelit_state.vertices[1].uv.y, 0.0001f);

    /* A payload longer than the vertices need is read as far as it goes. */
    nmo_chunk_t *long_block = begin_legacy_mesh_chunk(arena, 5, 0u);
    ASSERT_NOT_NULL(long_block);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(long_block, CK_STATESAVE_MESHVERTICES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(long_block, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(long_block, 0x04u | 0x08u | 0x10u));
    const float too_many[] = {0, 0, 0};
    write_floats(long_block, too_many, 3);
    nmo_chunk_close(long_block);
    nmo_mesh_state_t rejected;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&rejected, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(
        &rejected, long_block, NULL, &deserialize_context));
    ASSERT_EQ(1u, rejected.vertex_count);

    nmo_mesh_vtable.destroy(&state, NULL, NULL);
    nmo_mesh_vtable.destroy(&prelit_state, NULL, NULL);
    nmo_mesh_vtable.destroy(&rejected, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, legacy_mesh_vertices_before_version_5_are_records) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    /* Versions 1 to 4: one record per vertex, 8 dwords for a lit mesh
     * (position, normal, UV) and 7 for a prelit one (position, diffuse,
     * specular, UV). */
    nmo_chunk_t *lit = begin_legacy_mesh_chunk(arena, 3, 0u);
    ASSERT_NOT_NULL(lit);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(lit, CK_STATESAVE_MESHVERTICES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(lit, 1));
    const float lit_record[] = {1, 2, 3, 0, 1, 0, 0.5f, 0.25f};
    write_floats(lit, lit_record, 8);
    nmo_chunk_close(lit);
    nmo_mesh_state_t state;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(&state, lit, NULL, &deserialize_context));
    ASSERT_FLOAT_EQ(3.0f, state.vertices[0].position.z, 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, state.vertices[0].normal.y, 0.0001f);
    ASSERT_FLOAT_EQ(0.5f, state.vertices[0].uv.x, 0.0001f);
    ASSERT_FLOAT_EQ(0.25f, state.vertices[0].uv.y, 0.0001f);

    nmo_chunk_t *prelit = begin_legacy_mesh_chunk(arena, 4, VXMESH_PRELITMODE);
    ASSERT_NOT_NULL(prelit);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(prelit, CK_STATESAVE_MESHVERTICES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(prelit, 1));
    const float prelit_position[] = {7, 8, 9};
    write_floats(prelit, prelit_position, 3);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(prelit, 0xAA010203u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(prelit, 0x00040506u));
    const float prelit_uv[] = {0.125f, 0.875f};
    write_floats(prelit, prelit_uv, 2);
    nmo_chunk_close(prelit);
    nmo_mesh_state_t prelit_state;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&prelit_state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(
        &prelit_state, prelit, NULL, &deserialize_context));
    ASSERT_FLOAT_EQ(8.0f, prelit_state.vertices[0].position.y, 0.0001f);
    ASSERT_EQ(0xAA010203u, prelit_state.vertex_colors[0]);
    ASSERT_EQ(0x00040506u, prelit_state.vertex_specular[0]);
    ASSERT_FLOAT_EQ(0.875f, prelit_state.vertices[0].uv.y, 0.0001f);

    /* Version 0: each vertex is a framed position, a framed normal, diffuse,
     * specular and the UV. */
    nmo_chunk_t *oldest = begin_legacy_mesh_chunk(arena, 0, 0u);
    ASSERT_NOT_NULL(oldest);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(oldest, CK_STATESAVE_MESHVERTICES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(oldest, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(oldest, 12u));
    const float position[] = {1, 2, 3};
    write_floats(oldest, position, 3);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(oldest, 12u));
    const float normal[] = {0, 0, 1};
    write_floats(oldest, normal, 3);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(oldest, 0x80112233u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(oldest, 0x00AABBCCu));
    const float uv[] = {0.5f, 1.0f};
    write_floats(oldest, uv, 2);
    nmo_chunk_close(oldest);
    nmo_mesh_state_t oldest_state;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&oldest_state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(
        &oldest_state, oldest, NULL, &deserialize_context));
    ASSERT_FLOAT_EQ(2.0f, oldest_state.vertices[0].position.y, 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, oldest_state.vertices[0].normal.z, 0.0001f);
    ASSERT_EQ(0x80112233u, oldest_state.vertex_colors[0]);
    ASSERT_EQ(0x00AABBCCu, oldest_state.vertex_specular[0]);
    ASSERT_FLOAT_EQ(0.5f, oldest_state.vertices[0].uv.x, 0.0001f);

    nmo_mesh_vtable.destroy(&state, NULL, NULL);
    nmo_mesh_vtable.destroy(&prelit_state, NULL, NULL);
    nmo_mesh_vtable.destroy(&oldest_state, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, legacy_mesh_faces_bring_their_material_groups) {
    /* The material groups of these files come from the faces: each record of
     * a group names a material, and RCKMesh::SetFaceMaterial reuses the group
     * of a material it has seen. Group 0, without a material, exists from
     * the start. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    nmo_chunk_t *chunk = begin_legacy_mesh_chunk(arena, 2, 0u);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, CK_STATESAVE_MESHFACES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 3));      /* faces */
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 3));      /* group records */
    const nmo_ref_t material = nmo_ref_from_raw(701);
    const nmo_ref_t none = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    ASSERT_EQ(NMO_OK, nmo_ref_write(chunk, &material));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword_as_words(chunk, 0x00010000u));   /* 0, 1 */
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword_as_words(chunk, 0x00000002u));   /* 2 */
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword_as_words(chunk, 0x00010002u));   /* 2, 1 */
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword_as_words(chunk, 0x00000000u));   /* 0 */
    ASSERT_EQ(NMO_OK, nmo_ref_write(chunk, &none));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword_as_words(chunk, 0x00020001u));   /* 1, 2 */
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword_as_words(chunk, 0x00000000u));   /* 0 */
    ASSERT_EQ(NMO_OK, nmo_ref_write(chunk, &material));                     /* seen again */
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
    nmo_chunk_close(chunk);

    nmo_mesh_state_t state;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(&state, chunk, NULL, &deserialize_context));
    ASSERT_EQ(3u, state.face_count);
    ASSERT_EQ(2u, state.material_group_count);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_ref_serialized_id(&state.material_groups[0].material));
    ASSERT_EQ(701u, nmo_ref_serialized_id(&state.material_groups[1].material));
    ASSERT_EQ(1u, state.faces[0].material_group_idx);
    ASSERT_EQ(1u, state.faces[1].material_group_idx);
    ASSERT_EQ(0u, state.faces[2].material_group_idx);
    ASSERT_EQ(0u, state.face_vertex_indices[0]);
    ASSERT_EQ(1u, state.face_vertex_indices[1]);
    ASSERT_EQ(2u, state.face_vertex_indices[2]);
    ASSERT_EQ(2u, state.face_vertex_indices[3]);
    ASSERT_EQ(1u, state.face_vertex_indices[4]);
    ASSERT_EQ(0u, state.face_vertex_indices[5]);
    ASSERT_EQ(1u, state.face_vertex_indices[6]);
    ASSERT_EQ(2u, state.face_vertex_indices[7]);
    ASSERT_EQ(0u, state.face_vertex_indices[8]);
    ASSERT_EQ(0xFFFFu, state.faces[2].channel_mask);

    /* Saving writes the current layout and a section with the groups. The
     * faces name vertices 0 to 2, which the file did not bring. */
    state.vertex_count = 3u;
    state.vertices = nmo_arena_alloc(arena, 3u * sizeof(*state.vertices), _Alignof(nmo_vertex_t));
    state.vertex_colors = nmo_arena_alloc(arena, 3u * sizeof(uint32_t), _Alignof(uint32_t));
    state.vertex_specular = nmo_arena_alloc(arena, 3u * sizeof(uint32_t), _Alignof(uint32_t));
    ASSERT_NOT_NULL(state.vertices);
    memset(state.vertices, 0, 3u * sizeof(*state.vertices));
    memset(state.vertex_colors, 0, 3u * sizeof(uint32_t));
    memset(state.vertex_specular, 0, 3u * sizeof(uint32_t));
    nmo_chunk_t *saved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(saved);
    saved->class_id = NMO_CID_MESH;
    saved->data_version = 2u;
    saved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_mesh_serialize(&state, saved, NULL, &serialize_context));
    nmo_chunk_close(saved);
    ASSERT_EQ(NMO_CHUNK_DATA_VERSION_CURRENT, nmo_chunk_get_data_version(saved));
    nmo_mesh_state_t reloaded;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&reloaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(&reloaded, saved, NULL, &deserialize_context));
    ASSERT_EQ(2u, reloaded.material_group_count);
    ASSERT_EQ(701u, nmo_ref_serialized_id(&reloaded.material_groups[1].material));
    ASSERT_EQ(1u, reloaded.faces[1].material_group_idx);
    ASSERT_EQ(0u, reloaded.faces[2].material_group_idx);

    /* Version 0: a record per face (three indices, an ignored dword and the
     * material). */
    nmo_chunk_t *oldest = begin_legacy_mesh_chunk(arena, 0, 0u);
    ASSERT_NOT_NULL(oldest);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(oldest, CK_STATESAVE_MESHFACES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(oldest, 2));
    for (int face = 0; face < 2; ++face) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(oldest, face == 0 ? 0 : 2));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(oldest, 1));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(oldest, face == 0 ? 2 : 0));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(oldest, 0xDEADBEEFu));
        ASSERT_EQ(NMO_OK, nmo_ref_write(oldest, face == 0 ? &material : &none));
    }
    nmo_chunk_close(oldest);
    nmo_mesh_state_t oldest_state;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&oldest_state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(
        &oldest_state, oldest, NULL, &deserialize_context));
    ASSERT_EQ(2u, oldest_state.material_group_count);
    ASSERT_EQ(1u, oldest_state.faces[0].material_group_idx);
    ASSERT_EQ(0u, oldest_state.faces[1].material_group_idx);
    ASSERT_EQ(2u, oldest_state.face_vertex_indices[3]);
    ASSERT_EQ(0u, oldest_state.face_vertex_indices[5]);

    nmo_mesh_vtable.destroy(&state, NULL, NULL);
    nmo_mesh_vtable.destroy(&reloaded, NULL, NULL);
    nmo_mesh_vtable.destroy(&oldest_state, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, legacy_mesh_lines_are_framed_from_version_1) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    /* Version 1 and later: the modern framing, a byte count and 16-bit words. */
    nmo_chunk_t *framed = begin_legacy_mesh_chunk(arena, 3, 0u);
    ASSERT_NOT_NULL(framed);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(framed, CK_STATESAVE_MESHLINES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(framed, 1));
    const uint16_t words[2] = {7u, 9u};
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(framed, sizeof(words)));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_buffer_lendian16(framed, words, sizeof(words)));
    nmo_chunk_close(framed);
    nmo_mesh_state_t state;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(&state, framed, NULL, &deserialize_context));
    ASSERT_EQ(1u, state.line_count);
    ASSERT_EQ(7u, state.line_indices[0]);
    ASSERT_EQ(9u, state.line_indices[1]);

    /* Version 0: two integers per line. */
    nmo_chunk_t *oldest = begin_legacy_mesh_chunk(arena, 0, 0u);
    ASSERT_NOT_NULL(oldest);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(oldest, CK_STATESAVE_MESHLINES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(oldest, 2));
    for (int value = 0; value < 4; ++value) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(oldest, value + 10));
    }
    nmo_chunk_close(oldest);
    nmo_mesh_state_t oldest_state;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&oldest_state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(
        &oldest_state, oldest, NULL, &deserialize_context));
    ASSERT_EQ(2u, oldest_state.line_count);
    ASSERT_EQ(10u, oldest_state.line_indices[0]);
    ASSERT_EQ(13u, oldest_state.line_indices[3]);

    nmo_mesh_vtable.destroy(&state, NULL, NULL);
    nmo_mesh_vtable.destroy(&oldest_state, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, mesh_material_sections_and_failures_are_atomic) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_mesh_state_t empty;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&empty, NULL, NULL));
    empty.has_material_groups = 1;
    empty.has_material_channels = 1;
    nmo_chunk_t *empty_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(empty_chunk);
    empty_chunk->class_id = NMO_CID_MESH;
    empty_chunk->chunk_version = NMO_CHUNK_VERSION4;
    empty_chunk->data_version = 7;
    empty_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_mesh_serialize(
        &empty, empty_chunk, NULL, &serialize_context));
    nmo_chunk_close(empty_chunk);
    /* The engine never writes an empty material list. */
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier(
        empty_chunk, CK_STATESAVE_MESHMATERIALS));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(
        empty_chunk, CK_STATESAVE_MESHCHANNELS));

    nmo_mesh_state_t empty_loaded;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&empty_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(
        &empty_loaded, empty_chunk, NULL, &deserialize_context));
    ASSERT_FALSE(empty_loaded.has_material_groups);
    ASSERT_TRUE(empty_loaded.has_material_channels);
    ASSERT_EQ(0u, empty_loaded.material_group_count);
    ASSERT_EQ(0u, empty_loaded.material_channel_count);

    nmo_chunk_t *truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated);
    truncated->class_id = NMO_CID_MESH;
    truncated->chunk_version = NMO_CHUNK_VERSION4;
    truncated->data_version = 9;
    truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated, CK_STATESAVE_MESHMATERIALS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(truncated, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(truncated, 801));
    nmo_chunk_close(truncated);

    nmo_material_group_t previous_group = {
        .material = nmo_ref_from_raw(901),
        .padding = 91,
    };
    nmo_mesh_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&failed, NULL, NULL));
    failed.flags = 0xCAFEBABEu;
    failed.has_material_groups = 1;
    failed.material_group_count = 1;
    failed.material_groups = &previous_group;
    ASSERT_NE(NMO_OK, nmo_mesh_deserialize(
        &failed, truncated, NULL, &deserialize_context));
    ASSERT_EQ(0xCAFEBABEu, failed.flags);
    ASSERT_EQ(&previous_group, failed.material_groups);
    ASSERT_EQ(1u, failed.material_group_count);
    ASSERT_EQ(901u, failed.material_groups[0].material.raw_id);
    ASSERT_EQ(91, failed.material_groups[0].padding);

    nmo_chunk_t *cross_section_groups = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(cross_section_groups);
    cross_section_groups->class_id = NMO_CID_MESH;
    cross_section_groups->chunk_version = NMO_CHUNK_VERSION4;
    cross_section_groups->data_version = 9;
    cross_section_groups->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(cross_section_groups));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_groups, CK_STATESAVE_MESHMATERIALS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(cross_section_groups, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        cross_section_groups, 0x7F123456u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(cross_section_groups, 0));
    nmo_chunk_close(cross_section_groups);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_mesh_deserialize(
        &failed, cross_section_groups, NULL, &deserialize_context));
    nmo_chunk_parser_state_t *parser =
        (nmo_chunk_parser_state_t *)cross_section_groups->parser_state;
    ASSERT_NOT_NULL(parser);
    ASSERT_EQ(parser->prev_identifier_pos + 3u, parser->current_pos);
    ASSERT_EQ(0xCAFEBABEu, failed.flags);
    ASSERT_EQ(&previous_group, failed.material_groups);
    ASSERT_EQ(1u, failed.material_group_count);

    nmo_chunk_t *truncated_flags = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(truncated_flags);
    truncated_flags->class_id = NMO_CID_MESH;
    truncated_flags->chunk_version = NMO_CHUNK_VERSION4;
    truncated_flags->data_version = 9;
    truncated_flags->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(truncated_flags));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        truncated_flags, CK_STATESAVE_MESHFLAGS));
    nmo_chunk_close(truncated_flags);

    nmo_mesh_state_t failed_flags;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&failed_flags, NULL, NULL));
    failed_flags.flags = 0x12345678u;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_mesh_deserialize(
        &failed_flags, truncated_flags, NULL, &deserialize_context));
    ASSERT_EQ(0x12345678u, failed_flags.flags);

    nmo_mesh_state_t invalid;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&invalid, NULL, NULL));
    invalid.material_group_count = 1;
    nmo_chunk_t *preserved = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(preserved);
    preserved->class_id = NMO_CID_MESH;
    preserved->chunk_version = NMO_CHUNK_VERSION4;
    preserved->data_version = 9;
    preserved->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(preserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(preserved, 0x12345678u));
    nmo_chunk_close(preserved);
    ASSERT_NE(NMO_OK, nmo_mesh_serialize(
        &invalid, preserved, NULL, &serialize_context));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(preserved));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(preserved));
    uint32_t value = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(preserved, &value));
    ASSERT_EQ(0x12345678u, value);

    nmo_mesh_vtable.destroy(&empty, NULL, NULL);
    nmo_mesh_vtable.destroy(&empty_loaded, NULL, NULL);
    nmo_mesh_vtable.destroy(&failed_flags, NULL, NULL);
    nmo_mesh_vtable.destroy(&failed, NULL, NULL);
    nmo_mesh_vtable.destroy(&invalid, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, mesh_serializer_refuses_indices_the_engine_would_not_check) {
    /* RCKMesh::Load uses face vertex indices, face material groups and channel
     * texture coordinates without checking them against the arrays. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);

    nmo_mesh_state_t mesh;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&mesh, NULL, NULL));
    nmo_vertex_t vertices[3] = {0};
    uint32_t colors[3] = {0};
    uint32_t specular[3] = {0};
    mesh.vertex_count = 3u;
    mesh.vertices = vertices;
    mesh.vertex_colors = colors;
    mesh.vertex_specular = specular;
    nmo_material_group_t groups[2] = {0};
    mesh.has_material_groups = 1u;
    mesh.material_group_count = 2u;
    mesh.material_groups = groups;
    nmo_face_t face = {.material_group_idx = 1u, .channel_mask = 0xFFFFu};
    uint16_t indices[3] = {0u, 1u, 2u};
    mesh.face_count = 1u;
    mesh.faces = &face;
    mesh.face_vertex_indices = indices;

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_MESH;
    chunk->data_version = 9;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_mesh_serialize(&mesh, chunk, NULL, &serialize_context));

    indices[2] = 3u;   /* one past the last vertex */
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_mesh_serialize(&mesh, chunk, NULL, &serialize_context));
    indices[2] = 2u;

    face.material_group_idx = 2u;   /* one past the last group */
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_mesh_serialize(&mesh, chunk, NULL, &serialize_context));
    face.material_group_idx = 1u;

    mesh.material_group_count = 0u;   /* faces without any group */
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_mesh_serialize(&mesh, chunk, NULL, &serialize_context));
    mesh.material_group_count = 2u;

    nmo_vector2_t uvs[4] = {{0}};
    nmo_material_channel_t channel = {.uv_count = 4u, .uv_coords = uvs};
    mesh.has_material_channels = 1u;
    mesh.material_channel_count = 1u;
    mesh.material_channels = &channel;   /* 4 coordinates for 3 vertices */
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_mesh_serialize(&mesh, chunk, NULL, &serialize_context));
    channel.uv_count = 3u;
    ASSERT_EQ(NMO_OK, nmo_mesh_serialize(&mesh, chunk, NULL, &serialize_context));

    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, legacy_mesh_tracks_stored_zero_normals_and_builds_face_normals) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t ser = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deser =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    /* Version 5..8 lit with explicit all-zero normals -> zero_normals_stored = true. */
    nmo_chunk_t *v6_zero = begin_legacy_mesh_chunk(arena, 6, 0u);
    ASSERT_NOT_NULL(v6_zero);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(v6_zero, CK_STATESAVE_MESHVERTICES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(v6_zero, 3));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(v6_zero, NMO_VERTEX_UV_UNIFORM));
    const float v6_block[] = {
        0, 0, 0,  1, 0, 0,  0, 1, 0, /* positions */
        0, 0, 0,  0, 0, 0,  0, 0, 0, /* explicit zero normals */
        0, 0                          /* uniform UV */
    };
    write_floats(v6_zero, v6_block, sizeof(v6_block) / sizeof(v6_block[0]));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(v6_zero, CK_STATESAVE_MESHFACES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(v6_zero, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(v6_zero, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(v6_zero, 0u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(v6_zero, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword_as_words(v6_zero, 0x00010000u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword_as_words(v6_zero, 0x00000002u));
    nmo_chunk_close(v6_zero);

    nmo_mesh_state_t s6;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&s6, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(&s6, v6_zero, NULL, &deser));
    ASSERT_TRUE(s6.zero_normals_stored);
    ASSERT_FALSE(nmo_mesh_normals_are_derived(&s6));
    ASSERT_FLOAT_EQ(1.0f, s6.faces[0].normal.z, 1.0e-6f);

    /* Upgrading to v10 preserves the explicit zero-normals block (0x04 clear). */
    nmo_chunk_t *upgraded = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(upgraded);
    upgraded->class_id = NMO_CID_MESH;
    upgraded->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_mesh_serialize(&s6, upgraded, NULL, &ser));
    nmo_chunk_close(upgraded);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(upgraded));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(upgraded, CK_STATESAVE_MESHVERTICES));
    int32_t up_count = 0;
    uint32_t up_flags = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(upgraded, &up_count));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(upgraded, &up_flags));
    ASSERT_EQ(3, up_count);
    ASSERT_TRUE((up_flags & NMO_VERTEX_NORMALS_MISSING) == 0u);

    /* Version 6 lit with 0x04 set -> normals omitted, NOT zero_normals_stored. */
    nmo_chunk_t *v6_omitted = begin_legacy_mesh_chunk(arena, 6, 0u);
    ASSERT_NOT_NULL(v6_omitted);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(v6_omitted, CK_STATESAVE_MESHVERTICES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(v6_omitted, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(v6_omitted, NMO_VERTEX_NORMALS_MISSING | NMO_VERTEX_UV_UNIFORM));
    const float v6_omit_block[] = {1, 2, 3, 0, 0};
    write_floats(v6_omitted, v6_omit_block, sizeof(v6_omit_block) / sizeof(v6_omit_block[0]));
    nmo_chunk_close(v6_omitted);
    nmo_mesh_state_t s6_omit;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&s6_omit, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(&s6_omit, v6_omitted, NULL, &deser));
    ASSERT_FALSE(s6_omit.zero_normals_stored);
    ASSERT_TRUE(nmo_mesh_normals_are_derived(&s6_omit));

    /* Version 4 lit record with explicit zero normal -> zero_normals_stored = true. */
    nmo_chunk_t *v4_zero = begin_legacy_mesh_chunk(arena, 4, 0u);
    ASSERT_NOT_NULL(v4_zero);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(v4_zero, CK_STATESAVE_MESHVERTICES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(v4_zero, 1));
    const float v4_rec[] = {1, 0, 0, 0, 0, 0, 0.5f, 0.5f};
    write_floats(v4_zero, v4_rec, 8);
    nmo_chunk_close(v4_zero);
    nmo_mesh_state_t s4;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&s4, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(&s4, v4_zero, NULL, &deser));
    ASSERT_TRUE(s4.zero_normals_stored);

    /* Version 0 framed record with explicit zero normal -> zero_normals_stored = true. */
    nmo_chunk_t *v0_zero = begin_legacy_mesh_chunk(arena, 0, 0u);
    ASSERT_NOT_NULL(v0_zero);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(v0_zero, CK_STATESAVE_MESHVERTICES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(v0_zero, 1));
    const float z3[] = {0, 0, 0};
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(v0_zero, 12u));
    write_floats(v0_zero, z3, 3);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(v0_zero, 12u));
    write_floats(v0_zero, z3, 3);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(v0_zero, 0xFFFFFFFFu));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(v0_zero, 0u));
    const float z2[] = {0, 0};
    write_floats(v0_zero, z2, 2);
    nmo_chunk_close(v0_zero);
    nmo_mesh_state_t s0;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&s0, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(&s0, v0_zero, NULL, &deser));
    ASSERT_TRUE(s0.zero_normals_stored);

    nmo_mesh_vtable.destroy(&s6, NULL, NULL);
    nmo_mesh_vtable.destroy(&s6_omit, NULL, NULL);
    nmo_mesh_vtable.destroy(&s4, NULL, NULL);
    nmo_mesh_vtable.destroy(&s0, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, mesh_material_refs_round_trip_without_compaction);
    REGISTER_TEST(chunk_id_remap, mesh_writes_the_current_layout);
    REGISTER_TEST(chunk_id_remap, legacy_mesh_vertices_version_5_follow_the_lit_mode);
    REGISTER_TEST(chunk_id_remap, legacy_mesh_vertices_before_version_5_are_records);
    REGISTER_TEST(chunk_id_remap, legacy_mesh_faces_bring_their_material_groups);
    REGISTER_TEST(chunk_id_remap, legacy_mesh_lines_are_framed_from_version_1);
    REGISTER_TEST(chunk_id_remap, mesh_material_sections_and_failures_are_atomic);
    REGISTER_TEST(chunk_id_remap, mesh_serializer_refuses_indices_the_engine_would_not_check);
    REGISTER_TEST(chunk_id_remap, legacy_mesh_tracks_stored_zero_normals_and_builds_face_normals);
TEST_MAIN_END()
