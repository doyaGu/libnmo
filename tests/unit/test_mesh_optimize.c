/**
 * @file test_mesh_optimize.c
 * @brief Unit tests for CKMesh optimization, hard-edge safety, document dedup, and mesh clustering.
 */

#include "test_framework.h"

#include "core/nmo_arena.h"
#include "document/nmo_document.h"
#include "document/nmo_document_edit.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_save.h"
#include "document/nmo_save_options.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_asset_edit.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_context.h"
#include "object/nmo_mesh_optimize.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_ref.h"
#include "object/nmo_serialize_context.h"
#include "object/nmo_statesave_ids.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static uint32_t fbits(float f)
{
    uint32_t u = 0u;
    memcpy(&u, &f, sizeof(u));
    return u;
}

TEST(mesh_optimize, deduplicates_exact_corners_normalizes_neg_zero_and_is_idempotent) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 64 * 1024);
    ASSERT_NOT_NULL(arena);

    /* Two triangles forming a flat quad in z=0, with 6 unshared corners, -0.0f noise,
     * plus 1 unreferenced trailing vertex. */
    nmo_vertex_t verts[7];
    memset(verts, 0, sizeof(verts));
    const float neg0 = -0.0f;
    verts[0] = (nmo_vertex_t){{neg0, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}};
    verts[1] = (nmo_vertex_t){{1.0f, neg0, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}};
    verts[2] = (nmo_vertex_t){{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}};
    verts[3] = (nmo_vertex_t){{1.0f, 0.0f, neg0}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}}; /* dup of 1 */
    verts[4] = (nmo_vertex_t){{1.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}};
    verts[5] = (nmo_vertex_t){{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}}; /* dup of 2 */
    verts[6] = (nmo_vertex_t){{9.0f, 9.0f, 9.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 0.5f}}; /* unref */

    uint32_t colors[7], specs[7];
    for (int i = 0; i < 7; ++i) {
        colors[i] = 0xFFFFFFFFu;
        specs[i] = 0xFF000000u;
    }
    nmo_face_t faces[2];
    memset(faces, 0, sizeof(faces));
    faces[0].channel_mask = 0xFFFFu;
    faces[1].channel_mask = 0xFFFFu;
    uint16_t fidx[6] = {0, 1, 2, 3, 4, 5};

    nmo_mesh_state_t mesh;
    memset(&mesh, 0, sizeof(mesh));
    mesh.flags = VXMESH_VISIBLE | VXMESH_RENDERCHANNELS;
    mesh.vertex_count = 7u;
    mesh.vertices = verts;
    mesh.vertex_colors = colors;
    mesh.vertex_specular = specs;
    mesh.face_count = 2u;
    mesh.faces = faces;
    mesh.face_vertex_indices = fidx;

    nmo_mesh_optimize_stats_t s1;
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, NULL, &s1));
    ASSERT_TRUE(s1.modified);
    ASSERT_FALSE(s1.skipped);
    ASSERT_EQ(7u, s1.vertices_before);
    ASSERT_EQ(4u, s1.vertices_after);
    ASSERT_EQ(4u, mesh.vertex_count);
    ASSERT_TRUE(s1.normals_omitted);
    ASSERT_TRUE(nmo_mesh_normals_are_derived(&mesh));
    ASSERT_FALSE(mesh.zero_normals_stored);

    for (uint32_t i = 0u; i < mesh.vertex_count; ++i) {
        ASSERT_NE(0x80000000u, fbits(mesh.vertices[i].position.x));
        ASSERT_NE(0x80000000u, fbits(mesh.vertices[i].position.y));
        ASSERT_NE(0x80000000u, fbits(mesh.vertices[i].position.z));
    }

    /* Winding check: rebuilt normals must still point +z. */
    nmo_vector_t rebuilt[4];
    ASSERT_EQ(NMO_OK, nmo_mesh_build_vertex_normals(&mesh, rebuilt));
    for (int i = 0; i < 4; ++i) {
        ASSERT_FLOAT_EQ(0.0f, rebuilt[i].x, 1e-5f);
        ASSERT_FLOAT_EQ(0.0f, rebuilt[i].y, 1e-5f);
        ASSERT_FLOAT_EQ(1.0f, rebuilt[i].z, 1e-5f);
    }

    /* Second pass must be a strict no-op. */
    nmo_mesh_optimize_stats_t s2;
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, NULL, &s2));
    ASSERT_FALSE(s2.modified);
    ASSERT_EQ(4u, s2.vertices_after);

    nmo_arena_destroy(arena);
}

TEST(mesh_optimize, preserves_hard_edges_on_already_derived_normal_mesh) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 64 * 1024);
    ASSERT_NOT_NULL(arena);

    /* Two perpendicular triangles meeting along edge (0,0,0)-(1,0,0) with normals
     * already omitted (all zeros, zero_normals_stored=false), intentionally split
     * so face 0 has +z normal and face 1 has +y normal. Add a coplanar duplicate
     * triangle in z=0 whose shared edge MUST be welded while the 90-deg edge stays split. */
    nmo_vertex_t verts[9];
    memset(verts, 0, sizeof(verts));
    /* Face 0 in z=0 (+z normal) */
    verts[0].position = (nmo_vector_t){0.0f, 0.0f, 0.0f};
    verts[1].position = (nmo_vector_t){1.0f, 0.0f, 0.0f};
    verts[2].position = (nmo_vector_t){0.0f, 1.0f, 0.0f};
    /* Face 1 coplanar in z=0 (+z normal, duplicated corners) */
    verts[3].position = (nmo_vector_t){1.0f, 0.0f, 0.0f};
    verts[4].position = (nmo_vector_t){1.0f, 1.0f, 0.0f};
    verts[5].position = (nmo_vector_t){0.0f, 1.0f, 0.0f};
    /* Face 2 in y=0 (-y or +y normal, split along (0,0,0)-(1,0,0)) */
    verts[6].position = (nmo_vector_t){0.0f, 0.0f, 0.0f};
    verts[7].position = (nmo_vector_t){0.0f, 0.0f, 1.0f};
    verts[8].position = (nmo_vector_t){1.0f, 0.0f, 0.0f};

    uint32_t colors[9], specs[9];
    for (int i = 0; i < 9; ++i) {
        colors[i] = 0xFFFFFFFFu;
        specs[i] = 0xFF000000u;
    }
    nmo_face_t faces[3];
    memset(faces, 0, sizeof(faces));
    for (int i = 0; i < 3; ++i) faces[i].channel_mask = 0xFFFFu;
    uint16_t fidx[9] = {0, 1, 2, 3, 4, 5, 6, 7, 8};

    nmo_mesh_state_t mesh;
    memset(&mesh, 0, sizeof(mesh));
    mesh.flags = VXMESH_VISIBLE | VXMESH_RENDERCHANNELS;
    mesh.vertex_count = 9u;
    mesh.vertices = verts;
    mesh.vertex_colors = colors;
    mesh.vertex_specular = specs;
    mesh.face_count = 3u;
    mesh.faces = faces;
    mesh.face_vertex_indices = fidx;

    nmo_mesh_optimize_stats_t stats;
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, NULL, &stats));
    /* 4 vertices for the z=0 quad + 3 split vertices for the y=0 face = 7 total. */
    ASSERT_EQ(7u, mesh.vertex_count);

    nmo_vector_t rebuilt[7];
    ASSERT_EQ(NMO_OK, nmo_mesh_build_vertex_normals(&mesh, rebuilt));
    int count_z = 0, count_y = 0;
    for (int i = 0; i < 7; ++i) {
        if (fabsf(rebuilt[i].z - 1.0f) < 1e-4f && fabsf(rebuilt[i].y) < 1e-4f) count_z++;
        if (fabsf(rebuilt[i].y - 1.0f) < 1e-4f && fabsf(rebuilt[i].z) < 1e-4f) count_y++;
    }
    ASSERT_EQ(4, count_z);
    ASSERT_EQ(3, count_y);

    nmo_arena_destroy(arena);
}

TEST(mesh_optimize, preserves_explicit_zero_normals_and_custom_normals) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 64 * 1024);
    ASSERT_NOT_NULL(arena);

    nmo_vertex_t verts[3];
    memset(verts, 0, sizeof(verts));
    verts[0].position = (nmo_vector_t){0.0f, 0.0f, 0.0f};
    verts[1].position = (nmo_vector_t){1.0f, 0.0f, 0.0f};
    verts[2].position = (nmo_vector_t){0.0f, 1.0f, 0.0f};
    uint32_t colors[3] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    uint32_t specs[3] = {0xFF000000u, 0xFF000000u, 0xFF000000u};
    nmo_face_t face = {{0.0f, 0.0f, 1.0f}, 0u, 0xFFFFu};
    uint16_t fidx[3] = {0, 1, 2};

    nmo_mesh_state_t mesh;
    memset(&mesh, 0, sizeof(mesh));
    mesh.flags = VXMESH_VISIBLE | VXMESH_RENDERCHANNELS;
    mesh.vertex_count = 3u;
    mesh.vertices = verts;
    mesh.vertex_colors = colors;
    mesh.vertex_specular = specs;
    mesh.face_count = 1u;
    mesh.faces = &face;
    mesh.face_vertex_indices = fidx;
    mesh.zero_normals_stored = true;

    /* Visual mode keeps explicit zero normals. */
    nmo_mesh_optimize_stats_t s_vis;
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, NULL, &s_vis));
    ASSERT_TRUE(mesh.zero_normals_stored);
    ASSERT_FALSE(s_vis.normals_omitted);

    nmo_mesh_state_t collider = mesh;
    nmo_mesh_optimize_options_t exact = {.collider_only = true, .omit_derivable_normals = true};
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&collider, arena, &exact, &s_vis));
    ASSERT_TRUE(collider.zero_normals_stored);
    ASSERT_FALSE(s_vis.normals_omitted);

    /* Custom tilted normal exceeds tolerance -> preserved. */
    mesh.zero_normals_stored = false;
    verts[0].normal = (nmo_vector_t){0.0f, 0.6f, 0.8f};
    verts[1].normal = (nmo_vector_t){0.0f, 0.6f, 0.8f};
    verts[2].normal = (nmo_vector_t){0.0f, 0.6f, 0.8f};
    nmo_mesh_optimize_stats_t s_custom;
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, NULL, &s_custom));
    ASSERT_FALSE(s_custom.normals_omitted);
    ASSERT_FLOAT_EQ(0.6f, mesh.vertices[0].normal.y, 1e-6f);

    /* Collider mode drops normals, UVs, and zero_normals_stored. */
    verts[1].uv = (nmo_vector2_t){3.0f, 4.0f};
    mesh.zero_normals_stored = true;
    nmo_mesh_optimize_options_t copts = nmo_mesh_optimize_options_default();
    copts.collider_only = true;
    nmo_mesh_optimize_stats_t s_col;
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, &copts, &s_col));
    ASSERT_TRUE(s_col.modified);
    ASSERT_FALSE(mesh.zero_normals_stored);
    ASSERT_TRUE(nmo_mesh_normals_are_derived(&mesh));
    ASSERT_FLOAT_EQ(0.0f, mesh.vertices[1].uv.x, 0.0f);
    ASSERT_FLOAT_EQ(0.0f, mesh.vertices[1].uv.y, 0.0f);

    nmo_arena_destroy(arena);
}

TEST(mesh_optimize, compacts_materials_sorts_batches_and_handles_degenerate_tris) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 64 * 1024);
    ASSERT_NOT_NULL(arena);

    nmo_vertex_t verts[4];
    memset(verts, 0, sizeof(verts));
    verts[0].position = (nmo_vector_t){0.0f, 0.0f, 0.0f};
    verts[1].position = (nmo_vector_t){1.0f, 0.0f, 0.0f};
    verts[2].position = (nmo_vector_t){1.0f, 1.0f, 0.0f};
    verts[3].position = (nmo_vector_t){0.0f, 1.0f, 0.0f};
    uint32_t colors[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    uint32_t specs[4] = {0xFF000000u, 0xFF000000u, 0xFF000000u, 0xFF000000u};
    float weights[4] = {0.1f, 0.2f, 0.3f, 0.4f};
    nmo_vector2_t ch_uvs[4] = {{0.1f, 0.0f}, {0.2f, 0.0f}, {0.3f, 0.0f}, {0.4f, 0.0f}};
    nmo_material_channel_t ch = {
        .material = nmo_ref_from_id(99u),
        .flags = 1u,
        .uv_count = 4u,
        .uv_coords = ch_uvs,
    };

    /* Slot 0 null sentinel (reserved by Virtools CKMesh::GetMaterial(i) -> slot i + 1),
     * slot 1 = mat 10, slot 2 = unused mat 30, slot 3 = mat 20, slot 4 = dup of mat 10. */
    nmo_material_group_t mgroups[5] = {
        {nmo_ref_from_raw(NMO_OBJECT_ID_NONE), 0},
        {nmo_ref_from_id(10u), 0},
        {nmo_ref_from_id(30u), 0},
        {nmo_ref_from_id(20u), 0},
        {nmo_ref_from_id(10u), 0},
    };
    /* Interleaved materials + degenerate triangle (2, 2, 1). */
    nmo_face_t faces[5];
    memset(faces, 0, sizeof(faces));
    uint32_t fm[5] = {3u, 1u, 3u, 4u, 1u};
    for (int i = 0; i < 5; ++i) {
        faces[i].material_group_idx = fm[i];
        faces[i].channel_mask = 0xFFFFu;
    }
    uint16_t fidx[15] = {
        3, 0, 1,
        0, 1, 2,
        2, 2, 1, /* degenerate repeated vertex */
        0, 2, 3,
        1, 2, 3,
    };

    nmo_mesh_state_t mesh;
    memset(&mesh, 0, sizeof(mesh));
    mesh.flags = VXMESH_VISIBLE | VXMESH_RENDERCHANNELS;
    mesh.vertex_count = 4u;
    mesh.vertices = verts;
    mesh.vertex_colors = colors;
    mesh.vertex_specular = specs;
    mesh.vertex_weights = weights;
    mesh.vertex_weight_count = 4u;
    mesh.material_channel_count = 1u;
    mesh.material_channels = &ch;
    mesh.has_material_channels = 1u;
    mesh.material_group_count = 5u;
    mesh.material_groups = mgroups;
    mesh.has_material_groups = 1u;
    mesh.face_count = 5u;
    mesh.faces = faces;
    mesh.face_vertex_indices = fidx;

    nmo_mesh_optimize_stats_t stats;
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, NULL, &stats));
    ASSERT_TRUE(stats.modified);
    ASSERT_EQ(5u, stats.material_groups_before);
    ASSERT_EQ(3u, stats.material_groups_after);
    ASSERT_EQ(4u, stats.material_switches_before);
    ASSERT_EQ(1u, stats.material_switches_after);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_ref_runtime_id(&mesh.material_groups[0].material));
    ASSERT_EQ(10u, nmo_ref_runtime_id(&mesh.material_groups[1].material));
    ASSERT_EQ(20u, nmo_ref_runtime_id(&mesh.material_groups[2].material));
    /* First 3 faces are slot 1 (mat 10), last 2 are slot 2 (mat 20). */
    ASSERT_EQ(1u, mesh.faces[0].material_group_idx);
    ASSERT_EQ(1u, mesh.faces[1].material_group_idx);
    ASSERT_EQ(1u, mesh.faces[2].material_group_idx);
    ASSERT_EQ(2u, mesh.faces[3].material_group_idx);
    ASSERT_EQ(2u, mesh.faces[4].material_group_idx);

    /* Verify channel UV and weight stayed paired with each remapped vertex position. */
    for (uint32_t i = 0u; i < mesh.vertex_count; ++i) {
        const nmo_vector_t *p = &mesh.vertices[i].position;
        float expected = 0.0f;
        if (p->x == 0.0f && p->y == 0.0f) expected = 0.1f;
        else if (p->x == 1.0f && p->y == 0.0f) expected = 0.2f;
        else if (p->x == 1.0f && p->y == 1.0f) expected = 0.3f;
        else if (p->x == 0.0f && p->y == 1.0f) expected = 0.4f;
        ASSERT_FLOAT_EQ(expected, mesh.vertex_weights[i], 1e-6f);
        ASSERT_FLOAT_EQ(expected, mesh.material_channels[0].uv_coords[i].x, 1e-6f);
    }

    nmo_arena_destroy(arena);
}

TEST(mesh_optimize, preserves_unused_slot_zero_null_material_sentinel) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16 * 1024);
    ASSERT_NOT_NULL(arena);

    nmo_vertex_t verts[3];
    memset(verts, 0, sizeof(verts));
    verts[0].position = (nmo_vector_t){0.0f, 0.0f, 0.0f};
    verts[1].position = (nmo_vector_t){1.0f, 0.0f, 0.0f};
    verts[2].position = (nmo_vector_t){0.0f, 1.0f, 0.0f};
    uint32_t colors[3] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    uint32_t specs[3] = {0xFF000000u, 0xFF000000u, 0xFF000000u};
    nmo_material_group_t mgroups[2] = {
        {nmo_ref_from_raw(0u), 0},
        {nmo_ref_from_id(42u), 0},
    };
    nmo_face_t face = {{0.0f, 0.0f, 1.0f}, 1u, 0xFFFFu};
    uint16_t fidx[3] = {0u, 1u, 2u};

    nmo_mesh_state_t mesh;
    memset(&mesh, 0, sizeof(mesh));
    mesh.flags = VXMESH_VISIBLE | VXMESH_RENDERCHANNELS;
    mesh.vertex_count = 3u;
    mesh.vertices = verts;
    mesh.vertex_colors = colors;
    mesh.vertex_specular = specs;
    mesh.material_group_count = 2u;
    mesh.material_groups = mgroups;
    mesh.has_material_groups = 1u;
    mesh.face_count = 1u;
    mesh.faces = &face;
    mesh.face_vertex_indices = fidx;

    nmo_mesh_optimize_stats_t stats;
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, NULL, &stats));
    ASSERT_FALSE(stats.modified);
    ASSERT_EQ(2u, stats.material_groups_before);
    ASSERT_EQ(2u, stats.material_groups_after);
    ASSERT_EQ(42u, nmo_ref_runtime_id(&mesh.material_groups[1].material));
    ASSERT_EQ(1u, mesh.faces[0].material_group_idx);

    nmo_arena_destroy(arena);
}

TEST(mesh_optimize, skips_progressive_and_procedural_and_oob_meshes) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 16 * 1024);
    ASSERT_NOT_NULL(arena);

    nmo_vertex_t verts[3];
    memset(verts, 0, sizeof(verts));
    nmo_face_t face = {{0, 0, 1}, 0u, 0xFFFFu};
    uint16_t fidx[3] = {0, 1, 2};
    nmo_mesh_state_t mesh;
    memset(&mesh, 0, sizeof(mesh));
    mesh.vertex_count = 3u;
    mesh.vertices = verts;
    mesh.face_count = 1u;
    mesh.faces = &face;
    mesh.face_vertex_indices = fidx;

    nmo_mesh_optimize_stats_t s;
    mesh.has_progressive_mesh = true;
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, NULL, &s));
    ASSERT_TRUE(s.skipped);
    ASSERT_FALSE(s.modified);

    mesh.has_progressive_mesh = false;
    mesh.flags = VXMESH_PROCEDURALPOS;
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, NULL, &s));
    ASSERT_TRUE(s.skipped);

    mesh.flags = VXMESH_PROCEDURALUV;
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, NULL, &s));
    ASSERT_TRUE(s.skipped);

    mesh.flags = VXMESH_VISIBLE;
    fidx[2] = 9u;
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, NULL, &s));
    ASSERT_TRUE(s.skipped);

    nmo_arena_destroy(arena);
}

TEST(mesh_optimize, document_dedups_non_shadow_keeps_shadow_unique_and_clusters_on_save) {
    nmo_context_desc_t cdesc = {0};
    nmo_context_t *ctx = nmo_context_create(&cdesc);
    ASSERT_NOT_NULL(ctx);

    const nmo_file_info_t finfo = {.file_version = 8u};
    nmo_document_t *doc = nmo_document_create(ctx, &(nmo_document_desc_t){.file_info = &finfo});
    ASSERT_NOT_NULL(doc);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "setup", &edit));

    nmo_object_id_t mat_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_MATERIAL, .name = "M"}, &mat_id));

    /* Create 2 plain entities with identical cube meshes, 2 Shadow entities with identical
     * cube meshes separated by 1 collider entity in Phys_FloorStopper. */
    const char *ent_names[5] = {"PlainA", "ShadowA", "Stopper", "ShadowB", "PlainB"};
    nmo_object_id_t ent_ids[5] = {0};
    nmo_object_id_t mesh_ids[5] = {0};
    for (int i = 0; i < 5; ++i) {
        char mname[32];
        snprintf(mname, sizeof(mname), "%s_Mesh", ent_names[i]);
        ASSERT_EQ(NMO_OK, nmo_object_edit_create(
            edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_3DOBJECT, .name = ent_names[i]},
            &ent_ids[i]));
        ASSERT_EQ(NMO_OK, nmo_object_edit_create(
            edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_MESH, .name = mname},
            &mesh_ids[i]));
        ASSERT_EQ(NMO_OK, nmo_asset_edit_set_primitive_mesh(edit, mesh_ids[i], NMO_PRIMITIVE_CUBE, mat_id));
        ASSERT_EQ(NMO_OK, nmo_asset_edit_bind_entity_mesh(edit, ent_ids[i], mesh_ids[i]));
    }

    nmo_object_id_t shadow_gid = 0u, stopper_gid = 0u;
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_GROUP, .name = "Shadow"}, &shadow_gid));
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_group_member(edit, shadow_gid, ent_ids[1]));
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_group_member(edit, shadow_gid, ent_ids[3]));

    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_GROUP, .name = "Phys_FloorStopper"}, &stopper_gid));
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_group_member(edit, stopper_gid, ent_ids[2]));

    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    const char *keep_unique[1] = {"Shadow"};
    const char *colliders[1] = {"Phys_FloorStopper"};
    nmo_document_optimize_options_t dopts = nmo_document_optimize_options_default();
    dopts.keep_unique_groups = keep_unique;
    dopts.keep_unique_group_count = 1u;
    dopts.collider_groups = colliders;
    dopts.collider_group_count = 1u;

    nmo_document_optimize_stats_t dstats;
    ASSERT_EQ(NMO_OK, nmo_document_optimize_meshes(doc, &dopts, &dstats));
    ASSERT_EQ(5u, dstats.meshes_visited);
    /* PlainA & PlainB merged into 1; ShadowA & ShadowB kept distinct; Stopper welded 24 -> 8 verts. */
    ASSERT_EQ(1u, dstats.meshes_deduplicated);

    const char *out_path = "test_mesh_optimize_cluster.nmo";
    remove(out_path);
    nmo_save_options_t sopts = nmo_save_options_default();
    sopts.flags |= NMO_SAVE_COMPRESSED | NMO_SAVE_CLUSTER_MESHES;
    sopts.compression_level = 9;
    sopts.durability = NMO_SAVE_DURABILITY_FAST;
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, out_path, &sopts));

    nmo_document_t *loaded = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, out_path, NULL, &loaded));
    ASSERT_NOT_NULL(loaded);

    const nmo_object_repository_t *lrepo = nmo_document_get_repository(loaded);
    size_t lcount = 0u;
    nmo_object_t **lobjs = nmo_object_repository_get_all((nmo_object_repository_t *)lrepo, &lcount);
    size_t loaded_meshes = 0u;
    nmo_object_id_t plain_a_m = 0u, plain_b_m = 0u, shadow_a_m = 0u, shadow_b_m = 0u, stopper_m = 0u;
    int stopper_mesh_ord = -1;
    int cube24_ords[3] = {-1, -1, -1};
    int cube24_n = 0;
    for (size_t i = 0u; i < lcount; ++i) {
        nmo_object_t *o = lobjs[i];
        const char *name = nmo_object_get_name(o);
        if (o->class_id == NMO_CID_MESH) {
            const nmo_mesh_state_t *ms = (const nmo_mesh_state_t *)nmo_object_get_state(o);
            ASSERT_TRUE(nmo_mesh_normals_are_derived(ms));
            if (ms->vertex_count == 8u) {
                stopper_mesh_ord = (int)loaded_meshes;
            } else if (ms->vertex_count == 24u && cube24_n < 3) {
                cube24_ords[cube24_n++] = (int)loaded_meshes;
            }
            loaded_meshes++;
        } else if (o->class_id == NMO_CID_3DOBJECT && name != NULL) {
            const nmo_3dentity_state_t *es = (const nmo_3dentity_state_t *)nmo_object_get_state(o);
            nmo_object_id_t mid = nmo_ref_runtime_id(&es->current_mesh);
            if (strcmp(name, "PlainA") == 0) plain_a_m = mid;
            else if (strcmp(name, "PlainB") == 0) plain_b_m = mid;
            else if (strcmp(name, "ShadowA") == 0) shadow_a_m = mid;
            else if (strcmp(name, "ShadowB") == 0) shadow_b_m = mid;
            else if (strcmp(name, "Stopper") == 0) stopper_m = mid;
        }
    }
    ASSERT_EQ(4u, loaded_meshes);
    ASSERT_NE(0u, plain_a_m);
    ASSERT_EQ(plain_a_m, plain_b_m);
    ASSERT_NE(0u, shadow_a_m);
    ASSERT_NE(0u, shadow_b_m);
    ASSERT_NE(shadow_a_m, shadow_b_m);
    ASSERT_NE(0u, stopper_m);
    /* Clustered order: 8-vertex Stopper first (ord 0), then the three 24-vertex cubes adjacent (1,2,3). */
    ASSERT_EQ(0, stopper_mesh_ord);
    ASSERT_EQ(3, cube24_n);
    ASSERT_EQ(1, cube24_ords[0]);
    ASSERT_EQ(2, cube24_ords[1]);
    ASSERT_EQ(3, cube24_ords[2]);

    remove(out_path);
    nmo_document_release(loaded);
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

TEST(mesh_optimize, idempotent_on_mesh_with_script_metadata) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 64 * 1024);
    ASSERT_NOT_NULL(arena);

    nmo_vertex_t verts[3];
    memset(verts, 0, sizeof(verts));
    verts[0].position = (nmo_vector_t){0.0f, 0.0f, 0.0f};
    verts[1].position = (nmo_vector_t){1.0f, 0.0f, 0.0f};
    verts[2].position = (nmo_vector_t){0.0f, 1.0f, 0.0f};
    verts[0].normal = (nmo_vector_t){0.0f, 0.0f, 1.0f};
    verts[1].normal = (nmo_vector_t){0.0f, 0.0f, 1.0f};
    verts[2].normal = (nmo_vector_t){0.0f, 0.0f, 1.0f};
    uint32_t colors[3] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    uint32_t specs[3] = {0xFF000000u, 0xFF000000u, 0xFF000000u};
    nmo_face_t face = {{0.0f, 0.0f, 1.0f}, 0u, 0xFFFFu};
    uint16_t fidx[3] = {0, 1, 2};
    nmo_ref_t dummy_script = nmo_ref_from_id(42u);

    nmo_mesh_state_t mesh;
    memset(&mesh, 0, sizeof(mesh));
    mesh.beobject.has_scripts_section = true;
    mesh.beobject.scripts.data = &dummy_script;
    mesh.beobject.scripts.count = 1u;
    mesh.beobject.scripts.capacity = 1u;
    mesh.beobject.scripts.element_size = sizeof(dummy_script);
    mesh.flags = VXMESH_VISIBLE | VXMESH_RENDERCHANNELS;
    mesh.vertex_count = 3u;
    mesh.vertices = verts;
    mesh.vertex_colors = colors;
    mesh.vertex_specular = specs;
    mesh.face_count = 1u;
    mesh.faces = &face;
    mesh.face_vertex_indices = fidx;

    nmo_mesh_optimize_stats_t s1;
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, NULL, &s1));
    ASSERT_TRUE(s1.modified);
    ASSERT_TRUE(s1.normals_omitted);
    ASSERT_EQ(1u, mesh.beobject.scripts.count);

    const nmo_vertex_t *saved_verts = mesh.vertices;
    nmo_mesh_optimize_stats_t s2;
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, NULL, &s2));
    ASSERT_FALSE(s2.modified);
    ASSERT_TRUE(mesh.vertices == saved_verts);

    nmo_arena_destroy(arena);
}

TEST(mesh_optimize, canonical_cyclic_rotation_for_degenerate_triangles) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 64 * 1024);
    ASSERT_NOT_NULL(arena);

    const uint16_t inputs[2][3] = {
        {1u, 2u, 1u},
        {2u, 1u, 1u},
    };
    for (int k = 0; k < 2; ++k) {
        nmo_vertex_t verts[3];
        memset(verts, 0, sizeof(verts));
        verts[0].position = (nmo_vector_t){0.0f, 0.0f, 0.0f};
        verts[1].position = (nmo_vector_t){1.0f, 0.0f, 0.0f};
        verts[2].position = (nmo_vector_t){0.0f, 1.0f, 0.0f};
        uint32_t colors[3] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
        uint32_t specs[3] = {0xFF000000u, 0xFF000000u, 0xFF000000u};
        nmo_material_group_t mgroups[2] = {
            {nmo_ref_from_id(10u), 0},
            {nmo_ref_from_id(20u), 0},
        };
        nmo_face_t faces[2];
        memset(faces, 0, sizeof(faces));
        faces[0].material_group_idx = 0u;
        faces[0].channel_mask = 0xFFFFu;
        faces[1].material_group_idx = 1u;
        faces[1].channel_mask = 0xFFFFu;
        uint16_t fidx[6] = {0u, 1u, 2u, inputs[k][0], inputs[k][1], inputs[k][2]};

        nmo_mesh_state_t mesh;
        memset(&mesh, 0, sizeof(mesh));
        mesh.flags = VXMESH_VISIBLE | VXMESH_RENDERCHANNELS;
        mesh.vertex_count = 3u;
        mesh.vertices = verts;
        mesh.vertex_colors = colors;
        mesh.vertex_specular = specs;
        mesh.material_group_count = 2u;
        mesh.material_groups = mgroups;
        mesh.has_material_groups = 1u;
        mesh.face_count = 2u;
        mesh.faces = faces;
        mesh.face_vertex_indices = fidx;

        nmo_mesh_optimize_stats_t s1;
        ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, NULL, &s1));
        ASSERT_EQ(1u, mesh.face_vertex_indices[3]);
        ASSERT_EQ(1u, mesh.face_vertex_indices[4]);
        ASSERT_EQ(2u, mesh.face_vertex_indices[5]);

        nmo_mesh_optimize_stats_t s2;
        ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, NULL, &s2));
        ASSERT_FALSE(s2.modified);
    }

    nmo_arena_destroy(arena);
}

TEST(mesh_optimize, collider_only_clears_weights_channels_and_channel_mask) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 64 * 1024);
    ASSERT_NOT_NULL(arena);

    nmo_vertex_t verts[3];
    memset(verts, 0, sizeof(verts));
    verts[0].position = (nmo_vector_t){0.0f, 0.0f, 0.0f};
    verts[1].position = (nmo_vector_t){1.0f, 0.0f, 0.0f};
    verts[2].position = (nmo_vector_t){0.0f, 1.0f, 0.0f};
    verts[0].uv = (nmo_vector2_t){0.25f, 0.75f};
    uint32_t colors[3] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    uint32_t specs[3] = {0xFF000000u, 0xFF000000u, 0xFF000000u};
    float weights[3] = {0.25f, 0.5f, 0.75f};
    nmo_vector2_t ch_uvs[3] = {{0.1f, 0.2f}, {0.3f, 0.4f}, {0.5f, 0.6f}};
    nmo_material_channel_t ch = {
        .material = nmo_ref_from_id(77u),
        .flags = 1u,
        .uv_count = 3u,
        .uv_coords = ch_uvs,
    };
    nmo_face_t face = {{0.0f, 0.0f, 1.0f}, 0u, 0x0003u};
    uint16_t fidx[3] = {0u, 1u, 2u};

    nmo_mesh_state_t mesh;
    memset(&mesh, 0, sizeof(mesh));
    mesh.flags = VXMESH_VISIBLE | VXMESH_RENDERCHANNELS;
    mesh.vertex_count = 3u;
    mesh.vertices = verts;
    mesh.vertex_colors = colors;
    mesh.vertex_specular = specs;
    mesh.vertex_weights = weights;
    mesh.vertex_weight_count = 3u;
    mesh.material_channel_count = 1u;
    mesh.material_channels = &ch;
    mesh.has_material_channels = 1u;
    mesh.face_count = 1u;
    mesh.faces = &face;
    mesh.face_vertex_indices = fidx;

    nmo_mesh_optimize_options_t copts = nmo_mesh_optimize_options_default();
    copts.collider_only = true;
    nmo_mesh_optimize_stats_t s1;
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, &copts, &s1));
    ASSERT_TRUE(s1.modified);
    ASSERT_TRUE(mesh.vertex_weights == NULL);
    ASSERT_EQ(0u, mesh.vertex_weight_count);
    ASSERT_TRUE(mesh.material_channels == NULL);
    ASSERT_EQ(0u, mesh.material_channel_count);
    ASSERT_EQ(0u, mesh.has_material_channels);
    ASSERT_EQ(0xFFFFu, mesh.faces[0].channel_mask);
    ASSERT_FLOAT_EQ(0.0f, mesh.vertices[0].uv.x, 0.0f);
    ASSERT_FLOAT_EQ(0.0f, mesh.vertices[0].uv.y, 0.0f);

    nmo_mesh_optimize_stats_t s2;
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, &copts, &s2));
    ASSERT_FALSE(s2.modified);

    nmo_arena_destroy(arena);
}

TEST(mesh_optimize, collider_weld_respects_vertex_deduplication_option) {
    nmo_arena_t *arena = nmo_arena_create(NULL, 0);
    ASSERT_NOT_NULL(arena);
    /* Vertex 0 is unused; vertices 1 and 4 coincide but have separate indices. */
    nmo_vertex_t verts[5] = {
        {.position = {9, -0.0f, 0}}, {.uv = {1, 1}, .normal = {-0.0f, 1, 0}}, {.position = {1, 0, 0}},
        {.position = {0, 1, 0}}, {.position = {0, 0, 0}},
    };
    uint16_t corners[] = {1, 2, 3, 4, 3, 2};
    nmo_face_t faces[2] = {0};
    nmo_mesh_state_t mesh = {
        .vertex_count = 5, .vertices = verts, .face_count = 2,
        .faces = faces, .face_vertex_indices = corners,
    };
    nmo_mesh_optimize_options_t opts = {.collider_only = true};
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, &opts, NULL));
    ASSERT_EQ(5u, mesh.vertex_count);
    ASSERT_MEM_EQ(corners, mesh.face_vertex_indices, sizeof(corners));
    ASSERT_FLOAT_EQ(0.0f, mesh.vertices[1].uv.x, 0.0f);
    ASSERT_EQ(0x80000000u, fbits(mesh.vertices[0].position.y));
    ASSERT_MEM_EQ(&verts[1].normal, &mesh.vertices[1].normal, sizeof(verts[1].normal));

    opts.deduplicate_vertices = true;
    ASSERT_EQ(NMO_OK, nmo_mesh_optimize(&mesh, arena, &opts, NULL));
    ASSERT_EQ(3u, mesh.vertex_count);
    nmo_arena_destroy(arena);
}

TEST(mesh_optimize, non_entity_incoming_ref_blocks_dedup_and_collider_mode) {
    nmo_context_desc_t cdesc = {0};
    nmo_context_t *ctx = nmo_context_create(&cdesc);
    ASSERT_NOT_NULL(ctx);

    const nmo_file_info_t finfo = {.file_version = 8u};
    nmo_document_t *doc = nmo_document_create(ctx, &(nmo_document_desc_t){.file_info = &finfo});
    ASSERT_NOT_NULL(doc);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "setup", &edit));

    nmo_object_id_t mat_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_MATERIAL, .name = "M"}, &mat_id));

    const char *names[] = {"PlainPinned", "PlainFree", "ColPinned", "ColFree",
                           "Modern", "Legacy", "Scripted", "Skinned"};
    nmo_object_id_t ent_ids[8] = {0};
    nmo_object_id_t mesh_ids[8] = {0};
    for (int i = 0; i < 8; ++i) {
        char mname[32];
        snprintf(mname, sizeof(mname), "%s_Mesh", names[i]);
        ASSERT_EQ(NMO_OK, nmo_object_edit_create(
            edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_3DOBJECT, .name = names[i]},
            &ent_ids[i]));
        ASSERT_EQ(NMO_OK, nmo_object_edit_create(
            edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_MESH, .name = mname},
            &mesh_ids[i]));
        ASSERT_EQ(NMO_OK, nmo_asset_edit_set_primitive_mesh(edit, mesh_ids[i], NMO_PRIMITIVE_CUBE, mat_id));
        ASSERT_EQ(NMO_OK, nmo_asset_edit_bind_entity_mesh(edit, ent_ids[i], mesh_ids[i]));
    }

    nmo_object_id_t col_gid = 0u, direct_gid = 0u;
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_GROUP, .name = "Phys_FloorStopper"},
        &col_gid));
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_group_member(edit, col_gid, ent_ids[2]));
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_group_member(edit, col_gid, ent_ids[3]));
    /* One owner of PlainFree is a collider, the other is visible. */
    nmo_object_id_t extra_owner, script;
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit, &(nmo_object_create_desc_t){
        .class_id = NMO_CID_3DOBJECT, .name = "ExtraOwner"}, &extra_owner));
    ASSERT_EQ(NMO_OK, nmo_asset_edit_bind_entity_mesh(edit, extra_owner, mesh_ids[1]));
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_group_member(edit, col_gid, extra_owner));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit, &(nmo_object_create_desc_t){
        .class_id = NMO_CID_BEHAVIOR, .name = "Script"}, &script));
    nmo_mesh_state_t *protected_meshes[4];
    for (int i = 0; i < 4; i++) {
        ASSERT_EQ(NMO_OK, nmo_object_edit_add_group_member(edit, col_gid, ent_ids[4 + i]));
        protected_meshes[i] = nmo_object_get_state(nmo_object_repository_find_by_id(
            nmo_document_get_repository(doc), mesh_ids[4 + i]));
    }
    ASSERT_EQ(NMO_OK, nmo_beobject_attribute_array_append(
        &protected_meshes[0]->beobject.attributes, 0, 1, NULL));
    ASSERT_EQ(NMO_OK, nmo_array_append(&protected_meshes[1]->beobject.legacy_attributes,
                                      &(nmo_beobject_legacy_attribute_t){0}));
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &protected_meshes[2]->beobject.scripts, script));
    nmo_3dentity_skin_t skin = {0};
    nmo_3dentity_state_t *skinned = nmo_object_get_state(nmo_object_repository_find_by_id(
        nmo_document_get_repository(doc), ent_ids[7]));
    skinned->skin = &skin;
    float weights[24] = {0};
    nmo_vector2_t uvs[24] = {0};
    for (int i = 0; i < 24; ++i) {
        weights[i] = 0.25f;
        uvs[i].x = 0.75f;
        protected_meshes[0]->vertices[i].uv.x = 0.5f;
    }
    nmo_material_channel_t channel = {
        .material = nmo_ref_from_id(mat_id), .uv_count = 24, .uv_coords = uvs,
    };
    protected_meshes[0]->vertex_weights = weights;
    protected_meshes[0]->vertex_weight_count = 24;
    protected_meshes[0]->material_channel_count = 1;
    protected_meshes[0]->has_material_channels = 1;
    protected_meshes[0]->material_channels = &channel;

    /* Directly place PlainPinned_Mesh and ColPinned_Mesh into a CKGroup (non-CK3dEntity ref). */
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_GROUP, .name = "DirectMeshes"},
        &direct_gid));
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_group_member(edit, direct_gid, mesh_ids[0]));
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_group_member(edit, direct_gid, mesh_ids[2]));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    const char *colliders[1] = {"Phys_FloorStopper"};
    nmo_document_optimize_options_t dopts = nmo_document_optimize_options_default();
    dopts.collider_groups = colliders;
    dopts.collider_group_count = 1u;

    nmo_document_optimize_stats_t dstats;
    ASSERT_EQ(NMO_OK, nmo_document_optimize_meshes(doc, &dopts, &dstats));
    ASSERT_EQ(0u, dstats.meshes_deduplicated);

    const nmo_object_repository_t *repo = nmo_document_get_repository(doc);
    nmo_object_t *col_pinned = nmo_object_repository_find_by_id(
        (nmo_object_repository_t *)repo, mesh_ids[2]);
    nmo_object_t *col_free = nmo_object_repository_find_by_id(
        (nmo_object_repository_t *)repo, mesh_ids[3]);
    ASSERT_NOT_NULL(col_pinned);
    ASSERT_NOT_NULL(col_free);
    const nmo_mesh_state_t *cp_state = (const nmo_mesh_state_t *)nmo_object_get_state(col_pinned);
    const nmo_mesh_state_t *cf_state = (const nmo_mesh_state_t *)nmo_object_get_state(col_free);
    /* Pinned collider stays visual (24 verts); free collider welds to 8 verts. */
    ASSERT_EQ(24u, cp_state->vertex_count);
    ASSERT_EQ(8u, cf_state->vertex_count);
    nmo_mesh_state_t *mixed = nmo_object_get_state(nmo_object_repository_find_by_id(repo, mesh_ids[1]));
    ASSERT_EQ(24u, mixed->vertex_count);
    for (int i = 0; i < 4; i++)
        ASSERT_EQ(24u, protected_meshes[i]->vertex_count);
    dopts.mesh.collider_only = true;
    ASSERT_EQ(NMO_OK, nmo_document_optimize_meshes(doc, &dopts, &dstats));
    for (int i = 0; i < 4; i++)
        ASSERT_EQ(24u, protected_meshes[i]->vertex_count);
    ASSERT_EQ(24u, protected_meshes[0]->vertex_weight_count);
    ASSERT_EQ(1u, protected_meshes[0]->material_channel_count);
    ASSERT_FLOAT_EQ(0.25f, protected_meshes[0]->vertex_weights[0], 0.0f);
    ASSERT_FLOAT_EQ(0.5f, protected_meshes[0]->vertices[0].uv.x, 0.0f);
    ASSERT_FLOAT_EQ(0.75f, protected_meshes[0]->material_channels[0].uv_coords[0].x, 0.0f);

    nmo_document_release(doc);
    nmo_context_release(ctx);
}

static long test_file_size(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return -1L;
    if (fseek(fp, 0L, SEEK_END) != 0) {
        fclose(fp);
        return -1L;
    }
    long sz = ftell(fp);
    fclose(fp);
    return sz;
}

TEST(mesh_optimize, single_stream_level9_deflate_roundtrips_large_document) {
    nmo_context_desc_t cdesc = {0};
    nmo_context_t *ctx = nmo_context_create(&cdesc);
    ASSERT_NOT_NULL(ctx);

    const nmo_file_info_t finfo = {.file_version = 8u};
    nmo_document_t *doc = nmo_document_create(ctx, &(nmo_document_desc_t){.file_info = &finfo});
    ASSERT_NOT_NULL(doc);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "setup", &edit));
    nmo_object_id_t mat_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_MATERIAL, .name = "M"}, &mat_id));

    /* 160 distinct cube meshes exceed the 128 KiB parallel-deflate threshold. */
    const int mesh_total = 160;
    for (int i = 0; i < mesh_total; ++i) {
        char mname[32];
        snprintf(mname, sizeof(mname), "Cube_%03d", i);
        nmo_object_id_t mid = 0u;
        ASSERT_EQ(NMO_OK, nmo_object_edit_create(
            edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_MESH, .name = mname}, &mid));
        ASSERT_EQ(NMO_OK, nmo_asset_edit_set_primitive_mesh(edit, mid, NMO_PRIMITIVE_CUBE, mat_id));
    }
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    const char *p6 = "test_mesh_optimize_lvl6.nmo";
    const char *p9 = "test_mesh_optimize_lvl9.nmo";
    remove(p6);
    remove(p9);

    nmo_save_perf_stats_t perf9;
    nmo_save_perf_stats_reset(&perf9);

    nmo_save_options_t s6 = nmo_save_options_default();
    s6.flags |= NMO_SAVE_COMPRESSED | NMO_SAVE_CLUSTER_MESHES;
    s6.compression_level = 6;
    s6.durability = NMO_SAVE_DURABILITY_FAST;
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, p6, &s6));

    nmo_save_options_t s9 = s6;
    s9.compression_level = 9;
    s9.collect_perf_stats = true;
    s9.perf_stats = &perf9;
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, p9, &s9));

    ASSERT_TRUE(perf9.data_unpacked_bytes > 128u * 1024u);
    long sz6 = test_file_size(p6);
    long sz9 = test_file_size(p9);
    ASSERT_TRUE(sz6 > 0L);
    ASSERT_TRUE(sz9 > 0L);
    ASSERT_TRUE(sz9 <= sz6);

    nmo_document_t *loaded = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, p9, NULL, &loaded));
    ASSERT_NOT_NULL(loaded);
    const nmo_object_repository_t *lrepo = nmo_document_get_repository(loaded);
    size_t lcount = 0u;
    nmo_object_t **lobjs = nmo_object_repository_get_all((nmo_object_repository_t *)lrepo, &lcount);
    int loaded_meshes = 0;
    for (size_t i = 0u; i < lcount; ++i) {
        if (lobjs[i]->class_id == NMO_CID_MESH) {
            loaded_meshes++;
        }
    }
    ASSERT_EQ(mesh_total, loaded_meshes);

    remove(p6);
    remove(p9);
    nmo_document_release(loaded);
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(mesh_optimize, deduplicates_exact_corners_normalizes_neg_zero_and_is_idempotent);
    REGISTER_TEST(mesh_optimize, preserves_hard_edges_on_already_derived_normal_mesh);
    REGISTER_TEST(mesh_optimize, preserves_explicit_zero_normals_and_custom_normals);
    REGISTER_TEST(mesh_optimize, compacts_materials_sorts_batches_and_handles_degenerate_tris);
    REGISTER_TEST(mesh_optimize, preserves_unused_slot_zero_null_material_sentinel);
    REGISTER_TEST(mesh_optimize, skips_progressive_and_procedural_and_oob_meshes);
    REGISTER_TEST(mesh_optimize, document_dedups_non_shadow_keeps_shadow_unique_and_clusters_on_save);
    REGISTER_TEST(mesh_optimize, idempotent_on_mesh_with_script_metadata);
    REGISTER_TEST(mesh_optimize, canonical_cyclic_rotation_for_degenerate_triangles);
    REGISTER_TEST(mesh_optimize, collider_only_clears_weights_channels_and_channel_mask);
    REGISTER_TEST(mesh_optimize, collider_weld_respects_vertex_deduplication_option);
    REGISTER_TEST(mesh_optimize, non_entity_incoming_ref_blocks_dedup_and_collider_mode);
    REGISTER_TEST(mesh_optimize, single_stream_level9_deflate_roundtrips_large_document);
TEST_MAIN_END()
