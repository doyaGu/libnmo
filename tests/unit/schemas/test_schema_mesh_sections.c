#include "schema_test_helpers.h"

TEST(chunk_id_remap, mesh_fields_stay_in_identifier_sections) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_mesh_state_t state;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&state, NULL, NULL));
    state.flags = 0x12345678u;

    const struct {
        uint32_t identifier;
        size_t borrowed_payload_dwords;
    } empty_sections[] = {
        {CK_STATESAVE_MESHFLAGS, 0},
        {CK_STATESAVE_MESHMATERIALS, 0},
        {CK_STATESAVE_MESHVERTICES, 0},
        {CK_STATESAVE_MESHFACES, 0},
        {CK_STATESAVE_MESHLINES, 0},
        {CK_STATESAVE_MESHCHANNELS, 0},
        {CK_STATESAVE_MESHWEIGHTS, 0},
        {CK_STATESAVE_MESHFACECHANMASK, 0},
        {CK_STATESAVE_PROGRESSIVEMESH, 1},
    };
    for (size_t i = 0;
         i < sizeof(empty_sections) / sizeof(empty_sections[0]); ++i) {
        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_MESH;
        chunk->chunk_version = NMO_CHUNK_VERSION4;
        chunk->data_version = 9;
        chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            chunk, empty_sections[i].identifier));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0));
        for (size_t j = 0;
             j < empty_sections[i].borrowed_payload_dwords; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0));
        }
        nmo_chunk_close(chunk);

        ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_mesh_deserialize(
            &state, chunk, NULL, &deserialize_context));
        ASSERT_EQ(0x12345678u, state.flags);
    }

    nmo_chunk_t *short_legacy_vertices = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(short_legacy_vertices);
    short_legacy_vertices->class_id = NMO_CID_MESH;
    short_legacy_vertices->chunk_version = NMO_CHUNK_VERSION4;
    short_legacy_vertices->data_version = 7;
    short_legacy_vertices->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(short_legacy_vertices));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        short_legacy_vertices, CK_STATESAVE_MESHVERTICES));
    /* Three vertices announced, but the save flags and everything after
     * them are missing. */
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(short_legacy_vertices, 3));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(short_legacy_vertices, 0));
    nmo_chunk_close(short_legacy_vertices);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_mesh_deserialize(
        &state, short_legacy_vertices, NULL, &deserialize_context));
    ASSERT_EQ(0x12345678u, state.flags);

    static const struct {
        uint32_t identifier;
        uint32_t data_version;
        size_t payload_dwords;
    } trailing_sections[] = {
        {CK_STATESAVE_MESHFLAGS, 9u, 1u},
        {CK_STATESAVE_MESHMATERIALS, 9u, 1u},
        {CK_STATESAVE_MESHVERTICES, 9u, 1u},
        {CK_STATESAVE_MESHFACES, 9u, 1u},
        {CK_STATESAVE_MESHLINES, 9u, 1u},
        {CK_STATESAVE_MESHCHANNELS, 9u, 1u},
        {CK_STATESAVE_MESHWEIGHTS, 9u, 1u},
        {CK_STATESAVE_MESHFACECHANMASK, 9u, 1u},
        {CK_STATESAVE_MESHFLAGS, 8u, 1u},
        {CK_STATESAVE_MESHVERTICES, 8u, 2u},
        {CK_STATESAVE_MESHFACES, 8u, 1u},
        {CK_STATESAVE_MESHLINES, 8u, 1u},
        {CK_STATESAVE_MESHCHANNELS, 8u, 1u},
        {CK_STATESAVE_MESHWEIGHTS, 8u, 1u},
        {CK_STATESAVE_MESHFACECHANMASK, 8u, 1u},
    };
    for (size_t i = 0;
         i < sizeof(trailing_sections) / sizeof(trailing_sections[0]);
         ++i) {
        nmo_chunk_t *trailing = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(trailing);
        trailing->class_id = NMO_CID_MESH;
        trailing->chunk_version = NMO_CHUNK_VERSION4;
        trailing->data_version = trailing_sections[i].data_version;
        trailing->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trailing));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            trailing, trailing_sections[i].identifier));
        for (size_t j = 0; j < trailing_sections[i].payload_dwords; ++j) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0u));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(trailing, 0x12345678u));
        nmo_chunk_close(trailing);
        {
            /* Load reads the fields of the section and ignores the rest. */
            nmo_mesh_state_t extra_23;
            ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&extra_23, NULL, NULL));
            ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(&extra_23, trailing, NULL, &deserialize_context));
            nmo_mesh_vtable.destroy(&extra_23, NULL, NULL);
        }
        ASSERT_EQ(0x12345678u, state.flags);
    }

    for (uint32_t data_version = 8u; data_version <= 9u; ++data_version) {
        state.flags = 0x12345678u;
        nmo_chunk_t *oversized_masks = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(oversized_masks);
        oversized_masks->class_id = NMO_CID_MESH;
        oversized_masks->data_version = data_version;
        oversized_masks->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(oversized_masks));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            oversized_masks, CK_STATESAVE_MESHFACECHANMASK));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(oversized_masks, 1));
        nmo_chunk_close(oversized_masks);
        ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_mesh_deserialize(
            &state, oversized_masks, NULL, &deserialize_context));
        ASSERT_EQ(0x12345678u, state.flags);

        nmo_chunk_t *complete_oversized_masks = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(complete_oversized_masks);
        complete_oversized_masks->class_id = NMO_CID_MESH;
        complete_oversized_masks->data_version = data_version;
        complete_oversized_masks->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(complete_oversized_masks));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            complete_oversized_masks, CK_STATESAVE_MESHFACECHANMASK));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(complete_oversized_masks, 2));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(
            complete_oversized_masks, 0xABCD1234u));
        nmo_chunk_close(complete_oversized_masks);
        ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(
            &state, complete_oversized_masks, NULL, &deserialize_context));
    }

    nmo_chunk_t *progressive = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(progressive);
    progressive->class_id = NMO_CID_MESH;
    progressive->data_version = 9;
    progressive->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(progressive));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        progressive, CK_STATESAVE_PROGRESSIVEMESH));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(progressive, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(progressive, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(progressive, 3));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(progressive, 0x11223344u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(progressive, 0x55667788u));
    nmo_chunk_close(progressive);
    nmo_mesh_state_t progressive_state;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(
        &progressive_state, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(
        &progressive_state, progressive, NULL, &deserialize_context));
    ASSERT_TRUE(progressive_state.has_progressive_mesh);
    ASSERT_EQ(8u, progressive_state.pm_data_size);
    const uint32_t *progressive_data =
        (const uint32_t *)progressive_state.pm_data;
    ASSERT_EQ(0x11223344u, progressive_data[0]);
    ASSERT_EQ(0x55667788u, progressive_data[1]);

    nmo_mesh_vtable.destroy(&progressive_state, NULL, NULL);
    nmo_mesh_vtable.destroy(&state, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, mesh_preserves_large_material_sections) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_mesh_state_t source;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&source, NULL, NULL));
    const uint32_t group_count = 10000u;
    source.has_material_groups = 1;
    source.material_group_count = group_count;
    source.material_groups = nmo_arena_alloc(
        arena, sizeof(*source.material_groups) * group_count,
        _Alignof(nmo_material_group_t));
    ASSERT_NOT_NULL(source.material_groups);
    memset(source.material_groups, 0,
           sizeof(*source.material_groups) * group_count);
    for (uint32_t i = 0; i < group_count; ++i) {
        source.material_groups[i].material = nmo_ref_from_raw(
            (nmo_object_id_t)(i + 1u));
        source.material_groups[i].padding = (int32_t)i;
    }

    const uint32_t channel_count = 100u;
    source.has_material_channels = 1;
    source.material_channel_count = channel_count;
    source.material_channels = nmo_arena_alloc(
        arena, sizeof(*source.material_channels) * channel_count,
        _Alignof(nmo_material_channel_t));
    ASSERT_NOT_NULL(source.material_channels);
    memset(source.material_channels, 0,
           sizeof(*source.material_channels) * channel_count);
    for (uint32_t i = 0; i < channel_count; ++i) {
        source.material_channels[i].material = nmo_ref_from_raw(
            (nmo_object_id_t)(group_count + i + 1u));
        source.material_channels[i].flags = i;
    }
    /* A channel holds at most one texture coordinate per vertex. */
    const uint32_t uv_count = 100000u;
    source.vertex_count = uv_count;
    source.vertices = nmo_arena_alloc(
        arena, sizeof(*source.vertices) * uv_count, _Alignof(nmo_vertex_t));
    source.vertex_colors = nmo_arena_alloc(
        arena, sizeof(uint32_t) * uv_count, _Alignof(uint32_t));
    source.vertex_specular = nmo_arena_alloc(
        arena, sizeof(uint32_t) * uv_count, _Alignof(uint32_t));
    ASSERT_NOT_NULL(source.vertices);
    ASSERT_NOT_NULL(source.vertex_colors);
    ASSERT_NOT_NULL(source.vertex_specular);
    memset(source.vertices, 0, sizeof(*source.vertices) * uv_count);
    memset(source.vertex_colors, 0, sizeof(uint32_t) * uv_count);
    memset(source.vertex_specular, 0, sizeof(uint32_t) * uv_count);
    source.material_channels[channel_count - 1u].uv_count = uv_count;
    source.material_channels[channel_count - 1u].uv_coords = nmo_arena_alloc(
        arena, sizeof(nmo_vector2_t) * uv_count, _Alignof(nmo_vector2_t));
    ASSERT_NOT_NULL(
        source.material_channels[channel_count - 1u].uv_coords);
    memset(source.material_channels[channel_count - 1u].uv_coords, 0,
           sizeof(nmo_vector2_t) * uv_count);
    source.material_channels[channel_count - 1u]
        .uv_coords[uv_count - 1u].x = 1.25f;
    source.material_channels[channel_count - 1u]
        .uv_coords[uv_count - 1u].y = 2.5f;

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_MESH;
    chunk->chunk_version = NMO_CHUNK_VERSION4;
    chunk->data_version = 9;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_mesh_serialize(
        &source, chunk, NULL, &serialize_context));
    nmo_chunk_close(chunk);

    nmo_mesh_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(
        &loaded, chunk, NULL, &deserialize_context));
    ASSERT_EQ(group_count, loaded.material_group_count);
    ASSERT_EQ(group_count,
              loaded.material_groups[group_count - 1u].material.raw_id);
    ASSERT_EQ((int32_t)(group_count - 1u),
              loaded.material_groups[group_count - 1u].padding);
    ASSERT_EQ(channel_count, loaded.material_channel_count);
    ASSERT_EQ(group_count + channel_count,
              loaded.material_channels[channel_count - 1u].material.raw_id);
    ASSERT_EQ(uv_count,
              loaded.material_channels[channel_count - 1u].uv_count);
    ASSERT_EQ(1.25f, loaded.material_channels[channel_count - 1u]
                         .uv_coords[uv_count - 1u].x);
    ASSERT_EQ(2.5f, loaded.material_channels[channel_count - 1u]
                        .uv_coords[uv_count - 1u].y);

    nmo_mesh_vtable.destroy(&source, NULL, NULL);
    nmo_mesh_vtable.destroy(&loaded, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, mesh_rejects_truncated_large_lines_before_allocation) {
    fail_after_allocator_state_t allocator_state = {
        .allocation_count = 0,
        .allowed_allocations = 2,
    };
    nmo_allocator_t failing_allocator = nmo_allocator_custom(
        fail_after_alloc, fail_after_free, &allocator_state);
    nmo_arena_t *arena = nmo_arena_create(&failing_allocator, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_MESH;
    chunk->chunk_version = NMO_CHUNK_VERSION4;
    chunk->data_version = 9;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        chunk, CK_STATESAVE_MESHLINES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1000000));
    nmo_chunk_close(chunk);

    nmo_mesh_state_t state;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&state, NULL, NULL));
    state.flags = 0x12345678u;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_mesh_deserialize(
        &state, chunk, NULL, &deserialize_context));
    ASSERT_EQ(0x12345678u, state.flags);
    ASSERT_EQ(2u, allocator_state.allocation_count);

    nmo_mesh_vtable.destroy(&state, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, mesh_preserves_large_geometry_counts) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    const uint32_t line_count = 1000000u;
    nmo_mesh_state_t lines;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&lines, NULL, NULL));
    lines.line_count = line_count;
    lines.line_indices = nmo_arena_alloc(
        arena, sizeof(*lines.line_indices) * line_count * 2u,
        _Alignof(uint16_t));
    ASSERT_NOT_NULL(lines.line_indices);
    memset(lines.line_indices, 0,
           sizeof(*lines.line_indices) * line_count * 2u);
    lines.line_indices[line_count * 2u - 1u] = 0xABCDu;
    nmo_chunk_t *line_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(line_chunk);
    line_chunk->class_id = NMO_CID_MESH;
    line_chunk->chunk_version = NMO_CHUNK_VERSION4;
    line_chunk->data_version = 9;
    line_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_mesh_serialize(
        &lines, line_chunk, NULL, &serialize_context));
    nmo_chunk_close(line_chunk);
    nmo_mesh_state_t lines_loaded;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(
        &lines_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(
        &lines_loaded, line_chunk, NULL, &deserialize_context));
    ASSERT_EQ(line_count, lines_loaded.line_count);
    ASSERT_EQ(0xABCDu, lines_loaded.line_indices[line_count * 2u - 1u]);

    nmo_mesh_state_t face_boundary;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(
        &face_boundary, NULL, NULL));
    nmo_face_t boundary_face = {0};
    uint16_t boundary_indices[3] = {0};
    face_boundary.face_count = 10000000u;
    face_boundary.faces = &boundary_face;
    face_boundary.face_vertex_indices = boundary_indices;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.validate(
        &face_boundary, NULL, NULL));

    nmo_chunk_t *modern_faces = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(modern_faces);
    modern_faces->class_id = NMO_CID_MESH;
    modern_faces->chunk_version = NMO_CHUNK_VERSION4;
    modern_faces->data_version = 9;
    modern_faces->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(modern_faces));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        modern_faces, CK_STATESAVE_MESHFACES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(modern_faces, 10000000));
    nmo_chunk_close(modern_faces);
    nmo_mesh_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&failed, NULL, NULL));
    failed.flags = 0x12345678u;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_mesh_deserialize(
        &failed, modern_faces, NULL, &deserialize_context));
    ASSERT_EQ(0x12345678u, failed.flags);

    nmo_chunk_t *legacy_faces = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_faces);
    legacy_faces->class_id = NMO_CID_MESH;
    legacy_faces->chunk_version = NMO_CHUNK_VERSION4;
    legacy_faces->data_version = 8;
    legacy_faces->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy_faces));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_faces, CK_STATESAVE_MESHFACES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(legacy_faces, 10000000));
    nmo_chunk_close(legacy_faces);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_mesh_deserialize(
        &failed, legacy_faces, NULL, &deserialize_context));
    ASSERT_EQ(0x12345678u, failed.flags);

    nmo_mesh_vtable.destroy(&lines, NULL, NULL);
    nmo_mesh_vtable.destroy(&lines_loaded, NULL, NULL);
    nmo_mesh_vtable.destroy(&face_boundary, NULL, NULL);
    nmo_mesh_vtable.destroy(&failed, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, mesh_preserves_large_vertex_counts) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    const uint32_t vertex_count = 1000001u;
    nmo_mesh_state_t source;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&source, NULL, NULL));
    source.flags = VXMESH_PROCEDURALPOS;
    source.vertex_count = vertex_count;
    source.vertices = nmo_arena_alloc(
        arena, sizeof(*source.vertices) * vertex_count,
        _Alignof(nmo_vertex_t));
    source.vertex_colors = nmo_arena_alloc(
        arena, sizeof(*source.vertex_colors) * vertex_count,
        _Alignof(uint32_t));
    source.vertex_specular = nmo_arena_alloc(
        arena, sizeof(*source.vertex_specular) * vertex_count,
        _Alignof(uint32_t));
    ASSERT_NOT_NULL(source.vertices);
    ASSERT_NOT_NULL(source.vertex_colors);
    ASSERT_NOT_NULL(source.vertex_specular);
    memset(source.vertices, 0, sizeof(*source.vertices) * vertex_count);
    memset(source.vertex_colors, 0,
           sizeof(*source.vertex_colors) * vertex_count);
    memset(source.vertex_specular, 0,
           sizeof(*source.vertex_specular) * vertex_count);

    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_MESH;
    chunk->chunk_version = NMO_CHUNK_VERSION4;
    chunk->data_version = 9;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_mesh_serialize(
        &source, chunk, NULL, &serialize_context));
    nmo_chunk_close(chunk);
    nmo_mesh_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(
        &loaded, chunk, NULL, &deserialize_context));
    ASSERT_EQ(vertex_count, loaded.vertex_count);
    ASSERT_EQ(0u, loaded.vertex_colors[vertex_count - 1u]);
    ASSERT_EQ(0.0f, loaded.vertices[vertex_count - 1u].uv.x);

    nmo_chunk_t *legacy_truncated = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(legacy_truncated);
    legacy_truncated->class_id = NMO_CID_MESH;
    legacy_truncated->chunk_version = NMO_CHUNK_VERSION4;
    legacy_truncated->data_version = 8;
    legacy_truncated->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy_truncated));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        legacy_truncated, CK_STATESAVE_MESHVERTICES));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(legacy_truncated, 1000000));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy_truncated, 0u));
    nmo_chunk_close(legacy_truncated);
    nmo_mesh_state_t failed;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&failed, NULL, NULL));
    failed.flags = 0x12345678u;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_mesh_deserialize(
        &failed, legacy_truncated, NULL, &deserialize_context));
    ASSERT_EQ(0x12345678u, failed.flags);

    nmo_mesh_vtable.destroy(&source, NULL, NULL);
    nmo_mesh_vtable.destroy(&loaded, NULL, NULL);
    nmo_mesh_vtable.destroy(&failed, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, mesh_preserves_large_weight_counts) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 65536);
    ASSERT_NOT_NULL(arena);
    nmo_serialize_context_t serialize_context = nmo_serialize_context_create(
        arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

    const uint32_t weight_count = 10000000u;
    nmo_mesh_state_t source;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&source, NULL, NULL));
    source.vertex_weight_count = weight_count;
    source.vertex_weights = nmo_arena_alloc(
        arena, sizeof(*source.vertex_weights) * weight_count,
        _Alignof(float));
    ASSERT_NOT_NULL(source.vertex_weights);
    memset(source.vertex_weights, 0,
           sizeof(*source.vertex_weights) * weight_count);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_MESH;
    chunk->chunk_version = NMO_CHUNK_VERSION4;
    chunk->data_version = 9;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_mesh_serialize(
        &source, chunk, NULL, &serialize_context));
    nmo_chunk_close(chunk);
    nmo_mesh_state_t loaded;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(
        &loaded, chunk, NULL, &deserialize_context));
    ASSERT_EQ(weight_count, loaded.vertex_weight_count);
    ASSERT_EQ(0.0f, loaded.vertex_weights[weight_count - 1u]);

    float nonuniform_weights[3] = {0.125f, 0.5f, 0.875f};
    nmo_mesh_state_t nonuniform;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&nonuniform, NULL, NULL));
    nonuniform.vertex_weight_count = 3u;
    nonuniform.vertex_weights = nonuniform_weights;
    nmo_chunk_t *nonuniform_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(nonuniform_chunk);
    nonuniform_chunk->class_id = NMO_CID_MESH;
    nonuniform_chunk->chunk_version = NMO_CHUNK_VERSION4;
    nonuniform_chunk->data_version = 9;
    nonuniform_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_mesh_serialize(
        &nonuniform, nonuniform_chunk, NULL, &serialize_context));
    nmo_chunk_close(nonuniform_chunk);
    nmo_mesh_state_t nonuniform_loaded;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(
        &nonuniform_loaded, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(
        &nonuniform_loaded, nonuniform_chunk, NULL,
        &deserialize_context));
    ASSERT_EQ(3u, nonuniform_loaded.vertex_weight_count);
    ASSERT_EQ(0.125f, nonuniform_loaded.vertex_weights[0]);
    ASSERT_EQ(0.5f, nonuniform_loaded.vertex_weights[1]);
    ASSERT_EQ(0.875f, nonuniform_loaded.vertex_weights[2]);

    nmo_vertex_t fallback_vertices[2] = {0};
    uint32_t fallback_colors[2] = {0};
    uint32_t fallback_specular[2] = {0};
    float fallback_weights[2] = {0.25f, 0.75f};
    nmo_mesh_state_t fallback;
    nmo_mesh_state_t fallback_copy;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&fallback, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(
        &fallback_copy, NULL, NULL));
    fallback.vertex_count = 2u;
    fallback.vertices = fallback_vertices;
    fallback.vertex_colors = fallback_colors;
    fallback.vertex_specular = fallback_specular;
    fallback.vertex_weights = fallback_weights;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.copy(
        &fallback, &fallback_copy, NULL, arena));
    ASSERT_NOT_NULL(fallback_copy.vertex_weights);
    ASSERT_TRUE(fallback_copy.vertex_weights != fallback_weights);
    ASSERT_EQ(0.25f, fallback_copy.vertex_weights[0]);
    ASSERT_EQ(0.75f, fallback_copy.vertex_weights[1]);

    nmo_mesh_vtable.destroy(&source, NULL, NULL);
    nmo_mesh_vtable.destroy(&loaded, NULL, NULL);
    nmo_mesh_vtable.destroy(&nonuniform, NULL, NULL);
    nmo_mesh_vtable.destroy(&nonuniform_loaded, NULL, NULL);
    nmo_mesh_vtable.destroy(&fallback, NULL, NULL);
    nmo_mesh_vtable.destroy(&fallback_copy, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, mesh_rejects_truncated_large_weights_before_allocation) {
    fail_after_allocator_state_t allocator_state = {
        .allocation_count = 0,
        .allowed_allocations = 2,
    };
    nmo_allocator_t failing_allocator = nmo_allocator_custom(
        fail_after_alloc, fail_after_free, &allocator_state);
    nmo_arena_t *arena = nmo_arena_create(&failing_allocator, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_deserialize_context_t deserialize_context =
        nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_MESH;
    chunk->chunk_version = NMO_CHUNK_VERSION4;
    chunk->data_version = 9;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        chunk, CK_STATESAVE_MESHWEIGHTS));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 10000000));
    nmo_chunk_close(chunk);

    nmo_mesh_state_t state;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&state, NULL, NULL));
    state.flags = 0x12345678u;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_mesh_deserialize(
        &state, chunk, NULL, &deserialize_context));
    ASSERT_EQ(0x12345678u, state.flags);
    ASSERT_EQ(2u, allocator_state.allocation_count);

    nmo_mesh_vtable.destroy(&state, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST(chunk_id_remap, mesh_copy_preserves_material_records) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 32768);
    ASSERT_NOT_NULL(arena);
    nmo_mesh_state_t source;
    nmo_mesh_state_t copied;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&source, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&copied, NULL, NULL));

    nmo_material_group_t group = {
        .material = nmo_ref_from_raw(811),
        .padding = -17,
    };
    nmo_vector2_t uv = {.x = 1.25f, .y = 2.5f};
    nmo_material_channel_t channel = {
        .material = nmo_ref_from_raw(812),
        .flags = 19,
        .source_blend = 23,
        .dest_blend = 29,
        .uv_count = 1,
        .uv_coords = &uv,
    };
    source.has_material_groups = 1;
    source.material_group_count = 1;
    source.material_groups = &group;
    nmo_vertex_t copy_vertex = {0};
    uint32_t copy_color = 0;
    uint32_t copy_specular = 0;
    source.vertex_count = 1;
    source.vertices = &copy_vertex;
    source.vertex_colors = &copy_color;
    source.vertex_specular = &copy_specular;
    source.has_material_channels = 1;
    source.material_channel_count = 1;
    source.material_channels = &channel;

    nmo_beobject_legacy_attribute_t legacy_attribute = {
        .name = "LegacyName",
        .category = "LegacyCategory",
        .parameter_guid = {3u, 5u},
        .compatible_class_id = NMO_CID_OBJECT,
        .parameter = nmo_ref_from_raw(813),
    };
    ASSERT_EQ(NMO_OK, nmo_array_append(
        &source.beobject.legacy_attributes, &legacy_attribute));
    source.beobject.has_legacy_attributes = 1;

    const nmo_type_descriptor_t mesh_type = {
        .size = sizeof(nmo_mesh_state_t),
    };
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.copy(
        &source, &copied, &mesh_type, arena));
    ASSERT_TRUE(copied.material_groups != source.material_groups);
    ASSERT_TRUE(copied.material_channels != source.material_channels);
    ASSERT_TRUE(copied.material_channels[0].uv_coords !=
                source.material_channels[0].uv_coords);
    ASSERT_EQ(811u, copied.material_groups[0].material.raw_id);
    ASSERT_EQ(-17, copied.material_groups[0].padding);
    ASSERT_EQ(812u, copied.material_channels[0].material.raw_id);
    ASSERT_EQ(1u, copied.beobject.legacy_attributes.count);
    ASSERT_TRUE(copied.beobject.legacy_attributes.data !=
                source.beobject.legacy_attributes.data);
    ASSERT_TRUE(nmo_mesh_vtable.equals(&source, &copied));
    ASSERT_EQ(nmo_mesh_vtable.hash(&source), nmo_mesh_vtable.hash(&copied));

    fail_after_allocator_state_t allocator_state = {
        .allocation_count = 0,
        .allowed_allocations = 2,
    };
    nmo_allocator_t failing_allocator = nmo_allocator_custom(
        fail_after_alloc, fail_after_free, &allocator_state);
    nmo_arena_t *copy_arena = nmo_arena_create(&failing_allocator, 1);
    ASSERT_NOT_NULL(copy_arena);
    nmo_material_group_t preserved_group = {
        .material = nmo_ref_from_raw(814),
        .padding = 47,
    };
    nmo_mesh_state_t failed_copy;
    ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(
        &failed_copy, NULL, NULL));
    failed_copy.flags = 0x12345678u;
    failed_copy.material_group_count = 1;
    failed_copy.material_groups = &preserved_group;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_mesh_vtable.copy(
        &source, &failed_copy, NULL, copy_arena));
    ASSERT_EQ(0x12345678u, failed_copy.flags);
    ASSERT_EQ(1u, failed_copy.material_group_count);
    ASSERT_EQ(&preserved_group, failed_copy.material_groups);
    ASSERT_EQ(814u, failed_copy.material_groups[0].material.raw_id);

    copied.material_groups[0].padding = 99;
    ASSERT_FALSE(nmo_mesh_vtable.equals(&source, &copied));

    nmo_mesh_vtable.destroy(&failed_copy, NULL, NULL);
    nmo_arena_destroy(copy_arena);
    nmo_mesh_vtable.destroy(&source, NULL, NULL);
    nmo_mesh_vtable.destroy(&copied, NULL, NULL);
    nmo_arena_destroy(arena);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(chunk_id_remap, mesh_fields_stay_in_identifier_sections);
    REGISTER_TEST(chunk_id_remap, mesh_preserves_large_material_sections);
    REGISTER_TEST(chunk_id_remap, mesh_rejects_truncated_large_lines_before_allocation);
    REGISTER_TEST(chunk_id_remap, mesh_preserves_large_geometry_counts);
    REGISTER_TEST(chunk_id_remap, mesh_preserves_large_vertex_counts);
    REGISTER_TEST(chunk_id_remap, mesh_preserves_large_weight_counts);
    REGISTER_TEST(chunk_id_remap, mesh_rejects_truncated_large_weights_before_allocation);
    REGISTER_TEST(chunk_id_remap, mesh_copy_preserves_material_records);
TEST_MAIN_END()
