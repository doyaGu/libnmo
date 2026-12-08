/**
 * @file test_mesh_normals.c
 * @brief Derived vertex normals of a mesh whose file omits them.
 */

#include "test_framework.h"

#include "core/nmo_arena.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_serialize_context.h"
#include "object/nmo_statesave_ids.h"

#include <math.h>
#include <string.h>

/* Two triangles sharing the edge 1-2 and lying in the z = 0 plane, wound so
 * that cross(p1 - p0, p2 - p0) points along +z. */
static void make_quad(nmo_mesh_state_t *mesh, nmo_vertex_t vertices[4],
                      uint16_t indices[6])
{
    memset(mesh, 0, sizeof(*mesh));
    memset(vertices, 0, 4 * sizeof(*vertices));
    vertices[0].position = (nmo_vector_t){0.0f, 0.0f, 0.0f};
    vertices[1].position = (nmo_vector_t){1.0f, 0.0f, 0.0f};
    vertices[2].position = (nmo_vector_t){0.0f, 1.0f, 0.0f};
    vertices[3].position = (nmo_vector_t){1.0f, 1.0f, 0.0f};
    const uint16_t ids[6] = {0, 1, 2, 1, 3, 2};
    memcpy(indices, ids, sizeof(ids));

    mesh->vertices = vertices;
    mesh->vertex_count = 4;
    mesh->face_vertex_indices = indices;
    mesh->face_count = 2;
}

TEST(mesh_normals, all_zero_normals_count_as_derived) {
    nmo_mesh_state_t mesh;
    nmo_vertex_t vertices[4];
    uint16_t indices[6];
    make_quad(&mesh, vertices, indices);

    ASSERT_TRUE(nmo_mesh_normals_are_derived(&mesh));

    mesh.zero_normals_stored = true;
    ASSERT_FALSE(nmo_mesh_normals_are_derived(&mesh));

    mesh.zero_normals_stored = false;
    vertices[2].normal = (nmo_vector_t){0.0f, 0.0f, 1.0f};
    ASSERT_FALSE(nmo_mesh_normals_are_derived(&mesh));
}

TEST(mesh_normals, builds_unit_normals_from_face_winding) {
    nmo_mesh_state_t mesh;
    nmo_vertex_t vertices[4];
    uint16_t indices[6];
    make_quad(&mesh, vertices, indices);

    nmo_vector_t normals[4];
    ASSERT_EQ(NMO_OK, nmo_mesh_build_vertex_normals(&mesh, normals));
    for (int i = 0; i < 4; ++i) {
        ASSERT_FLOAT_EQ(0.0f, normals[i].x, 0.0001f);
        ASSERT_FLOAT_EQ(0.0f, normals[i].y, 0.0001f);
        ASSERT_FLOAT_EQ(1.0f, normals[i].z, 0.0001f);
    }
}

TEST(mesh_normals, averages_faces_that_meet_at_a_vertex) {
    /* A roof: the shared vertices 1 and 2 see both slopes and get the mean
     * direction; the outer vertices keep their own face's normal. */
    nmo_mesh_state_t mesh;
    nmo_vertex_t vertices[4];
    uint16_t indices[6];
    make_quad(&mesh, vertices, indices);
    vertices[3].position = (nmo_vector_t){1.0f, 1.0f, 1.0f};

    nmo_vector_t normals[4];
    ASSERT_EQ(NMO_OK, nmo_mesh_build_vertex_normals(&mesh, normals));

    /* Face 0 is (v0, v1, v2) with normal +z. Face 1 is (v1, v3, v2): with
     * e1 = (0,1,1) and e2 = (-1,1,0) its normal is cross(e1, e2) = (-1,-1,1). */
    const float f1x = -1.0f;
    const float f1y = -1.0f;
    const float f1z = 1.0f;
    const float f1len = sqrtf(f1x * f1x + f1y * f1y + f1z * f1z);
    const float sx = f1x / f1len;
    const float sy = f1y / f1len;
    const float sz = 1.0f + f1z / f1len;
    const float slen = sqrtf(sx * sx + sy * sy + sz * sz);

    ASSERT_FLOAT_EQ(sx / slen, normals[1].x, 0.0001f);
    ASSERT_FLOAT_EQ(sy / slen, normals[1].y, 0.0001f);
    ASSERT_FLOAT_EQ(sz / slen, normals[1].z, 0.0001f);
    ASSERT_FLOAT_EQ(0.0f, normals[0].x, 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, normals[0].z, 0.0001f);
}

TEST(mesh_normals, ignores_faces_with_bad_indices_and_degenerate_faces) {
    nmo_mesh_state_t mesh;
    nmo_vertex_t vertices[4];
    uint16_t indices[6];
    make_quad(&mesh, vertices, indices);
    indices[3] = 9;                       /* out of range: second face skipped */
    vertices[2].position = vertices[0].position;   /* first face degenerate */

    nmo_vector_t normals[4];
    ASSERT_EQ(NMO_OK, nmo_mesh_build_vertex_normals(&mesh, normals));
    for (int i = 0; i < 4; ++i) {
        ASSERT_FLOAT_EQ(0.0f, normals[i].x, 0.0001f);
        ASSERT_FLOAT_EQ(0.0f, normals[i].y, 0.0001f);
        ASSERT_FLOAT_EQ(0.0f, normals[i].z, 0.0001f);
    }
}

TEST(mesh_normals, finite_scales_keep_unit_normals_and_radius) {
    const float scales[] = {1.0e-30f, 1.0e30f};
    for (size_t scale = 0u; scale < sizeof(scales) / sizeof(scales[0]); ++scale) {
        nmo_mesh_state_t mesh;
        nmo_vertex_t vertices[4];
        uint16_t indices[6];
        make_quad(&mesh, vertices, indices);
        for (size_t i = 0u; i < 4u; ++i) {
            vertices[i].position.x *= scales[scale];
            vertices[i].position.y *= scales[scale];
        }
        nmo_vector_t normals[4];
        ASSERT_EQ(NMO_OK, nmo_mesh_build_vertex_normals(&mesh, normals));
        for (size_t i = 0u; i < 4u; ++i) {
            ASSERT_TRUE(isfinite(normals[i].x) && isfinite(normals[i].y) && isfinite(normals[i].z));
            ASSERT_FLOAT_EQ(1.0f, normals[i].z, 1.0e-6f);
        }
        nmo_mesh_update_bounding_volumes(&mesh);
        ASSERT_TRUE(isfinite(mesh.radius));
        ASSERT_FLOAT_EQ(sqrtf(0.5f), mesh.radius / scales[scale], 1.0e-6f);
    }
}

TEST(mesh_normals, nearly_opposite_faces_keep_the_residual_direction) {
    nmo_vertex_t vertices[5] = {0};
    vertices[1].position = (nmo_vector_t){1.0f, 0.0f, 0.0f};
    vertices[2].position = (nmo_vector_t){0.0f, 1.0f, 0.0f};
    vertices[3].position = (nmo_vector_t){0.0f, 1.0f, 0.0f};
    vertices[4].position = (nmo_vector_t){1.0f, 0.0f, 1.0e-30f};
    uint16_t indices[] = {0u, 1u, 2u, 0u, 3u, 4u};
    nmo_mesh_state_t mesh = {
        .vertices = vertices, .vertex_count = 5u,
        .face_vertex_indices = indices, .face_count = 2u};
    nmo_vector_t normals[5];
    ASSERT_EQ(NMO_OK, nmo_mesh_build_vertex_normals(&mesh, normals));
    ASSERT_TRUE(isfinite(normals[0].x));
    ASSERT_FLOAT_EQ(1.0f, normals[0].x, 1.0e-6f);
    ASSERT_EQ(0.0f, normals[0].y);
    ASSERT_EQ(0.0f, normals[0].z);
}

TEST(mesh_normals, update_face_normals_handles_scales_degenerate_and_oob) {
    nmo_mesh_state_t mesh;
    nmo_vertex_t vertices[4];
    uint16_t indices[6];
    nmo_face_t faces[2] = {0};
    make_quad(&mesh, vertices, indices);
    mesh.faces = faces;
    faces[0].normal = (nmo_vector_t){9.0f, 9.0f, 9.0f};
    faces[1].normal = (nmo_vector_t){9.0f, 9.0f, 9.0f};

    nmo_mesh_update_face_normals(&mesh);
    ASSERT_FLOAT_EQ(0.0f, faces[0].normal.x, 1.0e-6f);
    ASSERT_FLOAT_EQ(0.0f, faces[0].normal.y, 1.0e-6f);
    ASSERT_FLOAT_EQ(1.0f, faces[0].normal.z, 1.0e-6f);
    ASSERT_FLOAT_EQ(1.0f, faces[1].normal.z, 1.0e-6f);

    /* Extreme coordinate scales stay finite and unit length. */
    const float scales[] = {1.0e-30f, 1.0e30f};
    for (size_t s = 0u; s < sizeof(scales) / sizeof(scales[0]); ++s) {
        make_quad(&mesh, vertices, indices);
        mesh.faces = faces;
        for (size_t i = 0u; i < 4u; ++i) {
            vertices[i].position.x *= scales[s];
            vertices[i].position.y *= scales[s];
        }
        nmo_mesh_update_face_normals(&mesh);
        ASSERT_TRUE(isfinite(faces[0].normal.z));
        ASSERT_FLOAT_EQ(1.0f, faces[0].normal.z, 1.0e-6f);
    }

    /* Degenerate and out-of-range faces are zeroed rather than left stale or NaN. */
    make_quad(&mesh, vertices, indices);
    mesh.faces = faces;
    vertices[2].position = vertices[0].position;
    indices[3] = 9u;
    nmo_mesh_update_face_normals(&mesh);
    ASSERT_EQ(0.0f, faces[0].normal.x);
    ASSERT_EQ(0.0f, faces[0].normal.y);
    ASSERT_EQ(0.0f, faces[0].normal.z);
    ASSERT_EQ(0.0f, faces[1].normal.x);
    ASSERT_EQ(0.0f, faces[1].normal.y);
    ASSERT_EQ(0.0f, faces[1].normal.z);
}

TEST(mesh_normals, generated_and_procedural_flags_omit_normals_on_save) {
    const uint32_t flag_cases[] = {VXMESH_GENNORMALS, VXMESH_PROCEDURALPOS};
    for (size_t c = 0u; c < sizeof(flag_cases) / sizeof(flag_cases[0]); ++c) {
        nmo_arena_t *arena = nmo_arena_create(NULL, 16384);
        ASSERT_NOT_NULL(arena);
        nmo_serialize_context_t ser = nmo_serialize_context_create(
            arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
        nmo_deserialize_context_t deser = nmo_deserialize_context_create(
            arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);

        nmo_mesh_state_t source;
        ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&source, NULL, NULL));
        source.flags = VXMESH_VISIBLE | flag_cases[c];
        nmo_vertex_t vertices[3] = {0};
        vertices[1].position = (nmo_vector_t){2.0f, 0.0f, 0.0f};
        vertices[2].position = (nmo_vector_t){0.0f, 3.0f, 0.0f};
        vertices[0].normal = (nmo_vector_t){0.0f, 0.0f, 1.0f};
        vertices[1].normal = (nmo_vector_t){0.0f, 0.0f, 1.0f};
        vertices[2].normal = (nmo_vector_t){0.0f, 0.0f, 1.0f};
        uint32_t colors[3] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
        uint32_t specular[3] = {0u, 0u, 0u};
        nmo_face_t face = {.material_group_idx = 0u, .channel_mask = 0xFFFFu};
        uint16_t indices[3] = {0u, 1u, 2u};
        nmo_material_group_t group = {0};
        source.vertex_count = 3u;
        source.vertices = vertices;
        source.vertex_colors = colors;
        source.vertex_specular = specular;
        source.zero_normals_stored = true;
        source.face_count = 1u;
        source.faces = &face;
        source.face_vertex_indices = indices;
        source.material_group_count = 1u;
        source.material_groups = &group;

        nmo_chunk_t *chunk = nmo_chunk_create(arena);
        ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_MESH;
        chunk->data_version = NMO_CHUNK_DATA_VERSION_CURRENT;
        chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_mesh_serialize(&source, chunk, NULL, &ser));
        nmo_chunk_close(chunk);

        ASSERT_EQ(NMO_OK, nmo_chunk_start_read(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(chunk, CK_STATESAVE_MESHVERTICES));
        int32_t count = 0;
        uint32_t save_flags = 0u;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_int(chunk, &count));
        ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(chunk, &save_flags));
        ASSERT_EQ(3, count);
        ASSERT_TRUE((save_flags & NMO_VERTEX_NORMALS_MISSING) != 0u);
        ASSERT_TRUE((save_flags & NMO_VERTEX_POS_EXTERNAL) == 0u);

        nmo_mesh_state_t loaded;
        ASSERT_EQ(NMO_OK, nmo_mesh_vtable.create(&loaded, NULL, NULL));
        ASSERT_EQ(NMO_OK, nmo_mesh_deserialize(&loaded, chunk, NULL, &deser));
        ASSERT_FALSE(loaded.zero_normals_stored);
        ASSERT_TRUE(nmo_mesh_normals_are_derived(&loaded));
        /* Non-zero positions remain preserved even under VXMESH_PROCEDURALPOS. */
        ASSERT_FLOAT_EQ(2.0f, loaded.vertices[1].position.x, 1.0e-6f);
        /* Face normals are populated on deserialize (RCKMesh::BuildFaceNormals). */
        ASSERT_FLOAT_EQ(0.0f, loaded.faces[0].normal.x, 1.0e-6f);
        ASSERT_FLOAT_EQ(0.0f, loaded.faces[0].normal.y, 1.0e-6f);
        ASSERT_FLOAT_EQ(1.0f, loaded.faces[0].normal.z, 1.0e-6f);

        nmo_mesh_vtable.destroy(&loaded, NULL, NULL);
        nmo_mesh_vtable.destroy(&source, NULL, NULL);
        nmo_arena_destroy(arena);
    }
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(mesh_normals, all_zero_normals_count_as_derived);
    REGISTER_TEST(mesh_normals, builds_unit_normals_from_face_winding);
    REGISTER_TEST(mesh_normals, averages_faces_that_meet_at_a_vertex);
    REGISTER_TEST(mesh_normals, ignores_faces_with_bad_indices_and_degenerate_faces);
    REGISTER_TEST(mesh_normals, finite_scales_keep_unit_normals_and_radius);
    REGISTER_TEST(mesh_normals, nearly_opposite_faces_keep_the_residual_direction);
    REGISTER_TEST(mesh_normals, update_face_normals_handles_scales_degenerate_and_oob);
    REGISTER_TEST(mesh_normals, generated_and_procedural_flags_omit_normals_on_save);
TEST_MAIN_END()
