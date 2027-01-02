/**
 * @file test_scene_query_raster.c
 * @brief Unit tests for C17 scene BVH raycast and software triangle rasterizer.
 */

#include "test_framework.h"

#include "document/nmo_document_load.h"
#include "document/nmo_load_options.h"
#include "document/nmo_scene_query.h"
#include "document/nmo_scene_raster.h"
#include "object/nmo_context.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

TEST(scene_query, empty_bvh_and_validation) {
    nmo_scene_bvh_t *bvh = NULL;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_scene_bvh_create(NULL, NULL, 1u, &bvh));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_scene_bvh_create(NULL, NULL, 0u, NULL));

    ASSERT_EQ(NMO_OK, nmo_scene_bvh_create(NULL, NULL, 0u, &bvh));
    ASSERT_NOT_NULL(bvh);
    ASSERT_EQ(0u, nmo_scene_bvh_triangle_count(bvh));
    ASSERT_EQ(0u, nmo_scene_bvh_node_count(bvh));

    const float origins[3] = {0.0f, 0.0f, 0.0f};
    const float dir[3] = {0.0f, 1.0f, 0.0f};
    float hit_t[1] = {-1.0f};
    int32_t hit_id[1] = {42};
    ASSERT_EQ(NMO_OK, nmo_scene_bvh_cast_parallel_batch(
        bvh, origins, 1u, dir, 0.1f, 50.0f, hit_t, hit_id));
    ASSERT_FLOAT_EQ(50.0f, hit_t[0], 1.0e-5f);
    ASSERT_EQ(-1, hit_id[0]);

    ASSERT_EQ(NMO_OK, nmo_scene_bvh_cast_rays(
        bvh, origins, dir, 1u, 0.1f, 25.0f, hit_t, hit_id));
    ASSERT_FLOAT_EQ(25.0f, hit_t[0], 1.0e-5f);
    ASSERT_EQ(-1, hit_id[0]);

    /* Zero rays is a no-op */
    ASSERT_EQ(NMO_OK, nmo_scene_bvh_cast_parallel_batch(
        bvh, NULL, 0u, dir, 0.1f, 25.0f, NULL, NULL));

    /* Invalid range */
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_scene_bvh_cast_parallel_batch(
        bvh, origins, 1u, dir, 10.0f, 5.0f, hit_t, hit_id));

    nmo_scene_bvh_destroy(bvh);
    nmo_scene_bvh_destroy(NULL);
    ASSERT_EQ(0u, nmo_scene_bvh_triangle_count(NULL));
    ASSERT_EQ(0u, nmo_scene_bvh_node_count(NULL));
}

TEST(scene_query, front_back_occlusion_and_axis_aligned_rays) {
    /* Two parallel triangles in Y=5 (obj 10) and Y=10 (obj 20), spanning [-2,2]x[-2,2]. */
    const float tris[18] = {
        /* Far triangle at Y=10 */
        -2.0f, 10.0f, -2.0f,
         2.0f, 10.0f, -2.0f,
         0.0f, 10.0f,  2.0f,
        /* Near triangle at Y=5 (only covers x in [-1, 1]) */
        -1.0f,  5.0f, -1.0f,
         1.0f,  5.0f, -1.0f,
         0.0f,  5.0f,  1.0f,
    };
    const uint32_t obj_ids[2] = {20u, 10u};

    nmo_scene_bvh_t *bvh = NULL;
    ASSERT_EQ(NMO_OK, nmo_scene_bvh_create(tris, obj_ids, 2u, &bvh));
    ASSERT_EQ(2u, nmo_scene_bvh_triangle_count(bvh));
    ASSERT_TRUE(nmo_scene_bvh_node_count(bvh) >= 1u);

    /* Four axis-aligned rays along +Y (dx=0, dz=0 exercises safe zero-component slabs):
     * 0: (0, 0, 0) -> hits near (obj 10) at t=5
     * 1: (1.2, 0, -1.5) -> misses near, hits far (obj 20) at t=10
     * 2: (5, 0, 5) -> misses both
     * 3: (0, 6, 0) -> past near, hits far (obj 20) at t=4
     */
    const float origins[12] = {
        0.0f, 0.0f,  0.0f,
        1.2f, 0.0f, -1.5f,
        5.0f, 0.0f,  5.0f,
        0.0f, 6.0f,  0.0f,
    };
    const float dir[3] = {0.0f, 1.0f, 0.0f};
    float hit_t[4];
    int32_t hit_id[4];

    ASSERT_EQ(NMO_OK, nmo_scene_bvh_cast_parallel_batch(
        bvh, origins, 4u, dir, 0.1f, 30.0f, hit_t, hit_id));

    ASSERT_FLOAT_EQ(5.0f, hit_t[0], 1.0e-4f);
    ASSERT_EQ(10, hit_id[0]);

    ASSERT_FLOAT_EQ(10.0f, hit_t[1], 1.0e-4f);
    ASSERT_EQ(20, hit_id[1]);

    ASSERT_FLOAT_EQ(30.0f, hit_t[2], 1.0e-4f);
    ASSERT_EQ(-1, hit_id[2]);

    ASSERT_FLOAT_EQ(4.0f, hit_t[3], 1.0e-4f);
    ASSERT_EQ(20, hit_id[3]);

    /* Compare general ray cast against parallel batch */
    const float dirs[12] = {
        0.0f, 1.0f, 0.0f,
        0.0f, 1.0f, 0.0f,
        0.0f, 1.0f, 0.0f,
        0.0f, 1.0f, 0.0f,
    };
    float hit_t2[4];
    int32_t hit_id2[4];
    ASSERT_EQ(NMO_OK, nmo_scene_bvh_cast_rays(
        bvh, origins, dirs, 4u, 0.1f, 30.0f, hit_t2, hit_id2));
    for (int i = 0; i < 4; ++i) {
        ASSERT_FLOAT_EQ(hit_t[i], hit_t2[i], 1.0e-6f);
        ASSERT_EQ(hit_id[i], hit_id2[i]);
    }

    /* t_min / t_max clamping excludes near triangle when t_min = 6 */
    ASSERT_EQ(NMO_OK, nmo_scene_bvh_cast_parallel_batch(
        bvh, origins, 1u, dir, 6.0f, 30.0f, hit_t, hit_id));
    ASSERT_FLOAT_EQ(10.0f, hit_t[0], 1.0e-4f);
    ASSERT_EQ(20, hit_id[0]);

    nmo_scene_bvh_destroy(bvh);
}

TEST(scene_query, large_grid_bvh_matches_exact_cell) {
    /* 64x64 grid = 8,192 triangles exercising deep binned SAH splits */
    const uint32_t grid = 64u;
    const uint32_t tri_count = grid * grid * 2u;
    float *tris = (float *)malloc((size_t)tri_count * 9u * sizeof(float));
    uint32_t *ids = (uint32_t *)malloc((size_t)tri_count * sizeof(uint32_t));
    ASSERT_NOT_NULL(tris);
    ASSERT_NOT_NULL(ids);

    uint32_t idx = 0u;
    for (uint32_t gy = 0u; gy < grid; ++gy) {
        for (uint32_t gx = 0u; gx < grid; ++gx) {
            const float x0 = (float)gx;
            const float z0 = (float)gy;
            const float h = 2.0f + 0.125f * (float)((gx + gy) % 8u);
            const uint32_t cell_id = gy * grid + gx;

            float *t0 = tris + (size_t)idx * 9u;
            t0[0] = x0;        t0[1] = h; t0[2] = z0;
            t0[3] = x0 + 1.0f; t0[4] = h; t0[5] = z0;
            t0[6] = x0 + 1.0f; t0[7] = h; t0[8] = z0 + 1.0f;
            ids[idx++] = cell_id;

            float *t1 = tris + (size_t)idx * 9u;
            t1[0] = x0;        t1[1] = h; t1[2] = z0;
            t1[3] = x0 + 1.0f; t1[4] = h; t1[5] = z0 + 1.0f;
            t1[6] = x0;        t1[7] = h; t1[8] = z0 + 1.0f;
            ids[idx++] = cell_id;
        }
    }

    nmo_scene_bvh_t *bvh = NULL;
    ASSERT_EQ(NMO_OK, nmo_scene_bvh_create(tris, ids, tri_count, &bvh));
    ASSERT_EQ(tri_count, nmo_scene_bvh_triangle_count(bvh));
    ASSERT_TRUE(nmo_scene_bvh_node_count(bvh) > 100u);

    /* Cast 256 downward rays onto cell centers + misses outside */
    const uint32_t ray_count = 256u;
    float origins[256 * 3];
    for (uint32_t i = 0u; i < ray_count; ++i) {
        const uint32_t gx = (i * 13u) % grid;
        const uint32_t gy = (i * 29u) % grid;
        origins[i * 3u + 0u] = (float)gx + 0.37f;
        origins[i * 3u + 1u] = 20.0f;
        origins[i * 3u + 2u] = (float)gy + 0.61f;
    }
    const float dir[3] = {0.0f, -1.0f, 0.0f};
    float hit_t[256];
    int32_t hit_id[256];

    ASSERT_EQ(NMO_OK, nmo_scene_bvh_cast_parallel_batch(
        bvh, origins, ray_count, dir, 0.1f, 50.0f, hit_t, hit_id));

    for (uint32_t i = 0u; i < ray_count; ++i) {
        const uint32_t gx = (i * 13u) % grid;
        const uint32_t gy = (i * 29u) % grid;
        const float expected_h = 2.0f + 0.125f * (float)((gx + gy) % 8u);
        const int32_t expected_id = (int32_t)(gy * grid + gx);
        ASSERT_EQ(expected_id, hit_id[i]);
        ASSERT_FLOAT_EQ(20.0f - expected_h, hit_t[i], 1.0e-4f);
    }

    nmo_scene_bvh_destroy(bvh);
    free(ids);
    free(tris);
}

TEST(scene_raster, ortho_zbuffer_textures_and_specular) {
    /* Two overlapping quads in XY plane facing +Z:
     * Tri 0 (back, z=0): textured with a 2x2 red/green/blue/white checkerboard
     * Tri 1 (front, z=5): smaller smooth specular triangle covering center
     */
    const float tris[18] = {
        /* Back triangle (z=0), covers whole [-4, 4] x [-4, 4] */
        -5.0f, -5.0f, 0.0f,
         5.0f, -5.0f, 0.0f,
         0.0f,  6.0f, 0.0f,
        /* Front triangle (z=5), covers center [-1.5, 1.5] x [-1.5, 1.5] */
        -1.5f, -1.5f, 5.0f,
         1.5f, -1.5f, 5.0f,
         0.0f,  1.5f, 5.0f,
    };
    const float normals[18] = {
        0.0f, 0.0f, 1.0f,  0.0f, 0.0f, 1.0f,  0.0f, 0.0f, 1.0f,
        0.0f, 0.0f, 1.0f,  0.0f, 0.0f, 1.0f,  0.0f, 0.0f, 1.0f,
    };
    const float uvs[12] = {
        0.0f, 0.0f,  2.0f, 0.0f,  1.0f, 2.0f,
        0.0f, 0.0f,  0.0f, 0.0f,  0.0f, 0.0f,
    };
    const uint8_t tri_rgb[6] = {
        200u, 200u, 200u,
        180u, 190u, 205u,
    };
    const uint8_t tri_flags[2] = {
        NMO_RASTER_TRI_HAS_TEXTURE,
        NMO_RASTER_TRI_SMOOTH_NORMALS | NMO_RASTER_TRI_SPECULAR,
    };
    const int32_t tri_tex_ids[2] = {0, -1};

    const uint8_t tex_pixels[2 * 2 * 3] = {
        255u,   0u,   0u,    0u, 255u,   0u,
          0u,   0u, 255u,  255u, 255u, 255u,
    };
    const nmo_raster_texture_t tex = {tex_pixels, 2u, 2u};

    nmo_raster_ortho_camera_t cam;
    memset(&cam, 0, sizeof(cam));
    /* Identity rotation: px = x, py = y, pz = z */
    cam.rot[0] = 1.0f; cam.rot[4] = 1.0f; cam.rot[8] = 1.0f;
    cam.bounds[0] = -10.0f; cam.bounds[1] = 10.0f;
    cam.bounds[2] = -10.0f; cam.bounds[3] = 10.0f;
    cam.bounds[4] = -10.0f; cam.bounds[5] = 10.0f;
    cam.left = -4.0f;
    cam.top = 4.0f;
    cam.scale = 8.0f; /* 64x64 image covers [-4, 4] x [-4, 4] */
    cam.light[0] = 0.0f; cam.light[1] = 0.0f; cam.light[2] = 1.0f;
    cam.background[0] = 12u; cam.background[1] = 18u; cam.background[2] = 28u;
    cam.clear_buffers = 1u;
    cam.width = 64u;
    cam.height = 64u;

    uint8_t rgb[64 * 64 * 3];
    float depth[64 * 64];
    ASSERT_EQ(NMO_OK, nmo_scene_raster_ortho(
        tris, normals, uvs, tri_rgb, tri_flags, tri_tex_ids, 2u,
        &tex, 1u, &cam, rgb, depth));

    /* Corner (0,0) is outside both triangles -> background color */
    ASSERT_EQ(12u, rgb[0]);
    ASSERT_EQ(18u, rgb[1]);
    ASSERT_EQ(28u, rgb[2]);

    /* Center pixel (32, 32) is covered by front rail triangle at z=5 */
    const size_t center = (32u * 64u + 32u);
    ASSERT_FLOAT_EQ(5.0f, depth[center], 1.0e-3f);
    /* Rail specular with light=(0,0,1), view=(0,0,1), normal=(0,0,1) produces a bright highlight */
    ASSERT_TRUE(rgb[center * 3u + 0u] > 200u);
    ASSERT_TRUE(rgb[center * 3u + 1u] > 200u);
    ASSERT_TRUE(rgb[center * 3u + 2u] > 200u);

    /* Lower-left of back triangle at world (-2.5, -2.5) -> sx=12, sy=52 -> z=0 */
    const size_t back_px = (52u * 64u + 12u);
    ASSERT_FLOAT_EQ(0.0f, depth[back_px], 1.0e-3f);
    ASSERT_TRUE(rgb[back_px * 3u] != 12u || rgb[back_px * 3u + 1u] != 18u);

    /* Invalid camera dimensions rejected */
    cam.width = 0u;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_scene_raster_ortho(
        tris, normals, uvs, tri_rgb, tri_flags, tri_tex_ids, 2u,
        &tex, 1u, &cam, rgb, depth));
}

TEST(scene_raster, perspective_near_clipping_and_inv_depth) {
    /* Triangle straddling the near plane (z=0.5 .. z=10) directly in front of camera at origin looking +Z */
    const float tris[9] = {
        -4.0f, -4.0f,  0.2f, /* behind near_plane=1.0 */
         4.0f, -4.0f,  5.0f,
         0.0f,  4.0f,  5.0f,
    };
    const uint8_t tri_rgb[3] = {200u, 100u, 50u};

    nmo_raster_persp_camera_t cam;
    memset(&cam, 0, sizeof(cam));
    cam.eye[0] = 0.0f; cam.eye[1] = 0.0f; cam.eye[2] = 0.0f;
    cam.basis[0] = 1.0f; cam.basis[4] = 1.0f; cam.basis[8] = 1.0f;
    cam.focal_scale = 1.8f;
    cam.aspect = 1.0f;
    cam.near_plane = 1.0f;
    cam.far_plane = 100.0f;
    cam.light[0] = 0.0f; cam.light[1] = 0.0f; cam.light[2] = -1.0f;
    cam.background[0] = 5u; cam.background[1] = 10u; cam.background[2] = 15u;
    cam.clear_buffers = 1u;
    cam.width = 64u;
    cam.height = 64u;

    uint8_t rgb[64 * 64 * 3];
    float inv_depth[64 * 64];
    ASSERT_EQ(NMO_OK, nmo_scene_raster_perspective(
        tris, tri_rgb, 1u, &cam, rgb, inv_depth));

    /* Clipped quad produces visible pixels with valid 1/cz in [1/5, 1/1] */
    uint32_t lit_pixels = 0u;
    for (uint32_t i = 0u; i < 64u * 64u; ++i) {
        if (inv_depth[i] > 0.0f) {
            ++lit_pixels;
            ASSERT_TRUE(inv_depth[i] >= 0.19f && inv_depth[i] <= 1.01f);
            ASSERT_TRUE(rgb[i * 3u + 0u] > rgb[i * 3u + 2u]);
        }
    }
    ASSERT_TRUE(lit_pixels > 200u);

    /* Invalid near/far planes rejected */
    cam.near_plane = 0.0f;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_scene_raster_perspective(
        tris, tri_rgb, 1u, &cam, rgb, inv_depth));
}

TEST(scene_query, extract_document_geometry_feeds_bvh_and_raster) {
    const char *box_path = NMO_TEST_DATA_FILE("Ballance/P_Box.nmo");
    TEST_REQUIRE_FILE(box_path);

    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){ .data_dir = NMO_TEST_DATA_DIR });
    ASSERT_NOT_NULL(ctx);
    nmo_load_options_t opts = nmo_load_options_default();
    opts.profile = NMO_LOAD_PROFILE_FULL;
    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, box_path, &opts, &doc));
    ASSERT_NOT_NULL(doc);

    nmo_scene_geometry_t *geom = NULL;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_extract_scene_geometry(NULL, 0u, &geom));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_extract_scene_geometry(doc, 0u, NULL));

    ASSERT_EQ(NMO_OK, nmo_document_extract_scene_geometry(
        doc, NMO_SCENE_EXTRACT_INCLUDE_HIDDEN | NMO_SCENE_EXTRACT_DERIVE_NORMALS, &geom));
    ASSERT_NOT_NULL(geom);

    nmo_scene_geometry_view_t view;
    ASSERT_EQ(NMO_OK, nmo_scene_geometry_view(geom, &view));
    ASSERT_TRUE(view.entity_count >= 1u);
    ASSERT_TRUE(view.triangle_count > 0u);
    ASSERT_NOT_NULL(view.entities);
    ASSERT_NOT_NULL(view.positions_xyz);
    ASSERT_NOT_NULL(view.normals_xyz);
    ASSERT_NOT_NULL(view.uvs_uv);
    ASSERT_NOT_NULL(view.tri_entity_index);
    ASSERT_NOT_NULL(view.tri_material_id);
    ASSERT_NOT_NULL(view.tri_material_slot);

    const nmo_scene_entity_span_t *span = &view.entities[0];
    ASSERT_EQ(0u, span->first_triangle);
    ASSERT_TRUE(span->triangle_count > 0u);
    ASSERT_TRUE(span->bbox_min[0] <= span->bbox_max[0]);
    ASSERT_TRUE(span->bbox_min[1] <= span->bbox_max[1]);
    ASSERT_TRUE(span->bbox_min[2] <= span->bbox_max[2]);

    /* Feed extracted geometry zero-copy into BVH and cast a ray at the box center. */
    nmo_scene_bvh_t *bvh = NULL;
    ASSERT_EQ(NMO_OK, nmo_scene_bvh_create(
        view.positions_xyz, view.tri_entity_index, view.triangle_count, &bvh));
    ASSERT_EQ(view.triangle_count, nmo_scene_bvh_triangle_count(bvh));

    const float cx = 0.5f * (span->bbox_min[0] + span->bbox_max[0]);
    const float cy = 0.5f * (span->bbox_min[1] + span->bbox_max[1]);
    const float cz = 0.5f * (span->bbox_min[2] + span->bbox_max[2]);
    const float origin[3] = {cx, span->bbox_max[1] + 10.0f, cz};
    const float down[3] = {0.0f, -1.0f, 0.0f};
    float hit_t = 0.0f;
    int32_t hit_ent = -1;
    ASSERT_EQ(NMO_OK, nmo_scene_bvh_cast_parallel_batch(
        bvh, origin, 1u, down, 0.1f, 50.0f, &hit_t, &hit_ent));
    ASSERT_EQ(0, hit_ent);
    ASSERT_TRUE(hit_t > 9.0f && hit_t < 15.0f);

    /* Feed the same extracted buffers zero-copy into the ortho rasterizer. */
    uint8_t *tri_rgb = (uint8_t *)malloc((size_t)view.triangle_count * 3u);
    ASSERT_NOT_NULL(tri_rgb);
    memset(tri_rgb, 180, (size_t)view.triangle_count * 3u);

    nmo_raster_ortho_camera_t cam;
    memset(&cam, 0, sizeof(cam));
    cam.rot[0] = 1.0f; cam.rot[4] = 1.0f; cam.rot[8] = 1.0f;
    cam.left = cx - 5.0f;
    cam.top = cy + 5.0f;
    cam.scale = 6.4f;
    cam.light[0] = 0.35f; cam.light[1] = 0.8f; cam.light[2] = 0.48f;
    cam.background[0] = 10u; cam.background[1] = 10u; cam.background[2] = 10u;
    cam.clear_buffers = 1u;
    cam.width = 64u;
    cam.height = 64u;

    uint8_t rgb[64 * 64 * 3];
    ASSERT_EQ(NMO_OK, nmo_scene_raster_ortho(
        view.positions_xyz, view.normals_xyz, view.uvs_uv, tri_rgb, NULL, NULL,
        view.triangle_count, NULL, 0u, &cam, rgb, NULL));

    uint32_t drawn = 0u;
    for (uint32_t i = 0u; i < 64u * 64u; ++i) {
        if (rgb[i * 3u] != 10u) {
            ++drawn;
        }
    }
    ASSERT_TRUE(drawn > 100u);

    free(tri_rgb);
    nmo_scene_bvh_destroy(bvh);
    nmo_scene_geometry_destroy(geom);
    nmo_scene_geometry_destroy(NULL);
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(scene_query, empty_bvh_and_validation);
    REGISTER_TEST(scene_query, front_back_occlusion_and_axis_aligned_rays);
    REGISTER_TEST(scene_query, large_grid_bvh_matches_exact_cell);
    REGISTER_TEST(scene_query, extract_document_geometry_feeds_bvh_and_raster);
    REGISTER_TEST(scene_raster, ortho_zbuffer_textures_and_specular);
    REGISTER_TEST(scene_raster, perspective_near_clipping_and_inv_depth);
TEST_MAIN_END()
