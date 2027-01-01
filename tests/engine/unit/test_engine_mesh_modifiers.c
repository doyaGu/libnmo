#include "engine_fixture.h"
#include "core/nmo_arena.h"
#include "engine/sdk/nmo_engine_mesh_edit.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_ref.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_query.h"
#include "engine/engine_internal.h"
#include "engine/kernel/entity3d/transform.h"

#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

/* A mesh of `side` x `side` vertices one apart in XZ (rows along Z) at height `y`, two faces a square */
static nmo_object_id_t grid_mesh(engine_fixture_t *f, const char *name, int side, float y)
{
    nmo_object_id_t mesh = fixture_create(f, NMO_CID_MESH, name);
    nmo_mesh_state_t *state = mesh != 0 ? (nmo_mesh_state_t *)fixture_state(f, mesh) : NULL;
    if (state == NULL) {
        return 0;
    }
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    uint32_t count = (uint32_t)(side * side), faces = (uint32_t)(2 * (side - 1) * (side - 1));
    state->vertices = (nmo_vertex_t *)nmo_arena_alloc(arena, count * sizeof(nmo_vertex_t), _Alignof(nmo_vertex_t));
    state->faces = (nmo_face_t *)nmo_arena_alloc(arena, faces * sizeof(nmo_face_t), _Alignof(nmo_face_t));
    state->face_vertex_indices = (uint16_t *)nmo_arena_alloc(arena, faces * 3 * sizeof(uint16_t), _Alignof(uint16_t));
    state->vertex_colors = (uint32_t *)nmo_arena_alloc(arena, count * sizeof(uint32_t), _Alignof(uint32_t));
    state->vertex_specular = (uint32_t *)nmo_arena_alloc(arena, count * sizeof(uint32_t), _Alignof(uint32_t));
    if (state->vertices == NULL || state->faces == NULL || state->face_vertex_indices == NULL ||
        state->vertex_colors == NULL || state->vertex_specular == NULL) {
        return 0;
    }
    for (uint32_t v = 0; v < count; v++) {
        state->vertex_colors[v] = 0xFFFFFFFFu;
        state->vertex_specular[v] = 0u;
    }
    memset(state->vertices, 0, count * sizeof(nmo_vertex_t));
    memset(state->faces, 0, faces * sizeof(nmo_face_t));
    for (int r = 0; r < side; r++) {
        for (int c = 0; c < side; c++) {
            nmo_vertex_t *v = &state->vertices[r * side + c];
            v->position = (nmo_vector_t){(float)c, y, (float)r};
            v->normal = (nmo_vector_t){0.0f, 1.0f, 0.0f};
            v->uv = (nmo_vector2_t){(float)c / (float)(side - 1), (float)r / (float)(side - 1)};
        }
    }
    uint32_t k = 0;
    for (int r = 0; r + 1 < side; r++) {
        for (int c = 0; c + 1 < side; c++) {
            const uint16_t a = (uint16_t)(r * side + c), b = (uint16_t)(a + 1), d = (uint16_t)(a + side);
            const uint16_t e = (uint16_t)(d + 1);
            const uint16_t quad[6] = {a, d, b, b, d, e};
            memcpy(&state->face_vertex_indices[k * 3], quad, sizeof(quad));
            state->faces[k].normal = state->faces[k + 1].normal = (nmo_vector_t){0.0f, 1.0f, 0.0f};
            k += 2;
        }
    }
    /* one group, no material: a mesh with faces saves at least one */
    state->material_groups = (nmo_material_group_t *)nmo_arena_alloc(arena, sizeof(nmo_material_group_t),
                                                                      _Alignof(nmo_material_group_t));
    if (state->material_groups == NULL) {
        return 0;
    }
    memset(state->material_groups, 0, sizeof(nmo_material_group_t));
    state->material_group_count = 1;
    state->has_material_groups = 1;
    state->vertex_count = count;
    state->face_count = faces;
    nmo_mesh_update_bounding_volumes(state);
    return mesh;
}

/* A 3D object at (x, y, z) showing `mesh`, which is its one mesh */
static nmo_object_id_t object_with(engine_fixture_t *f, const char *name, nmo_object_id_t mesh, float x, float y,
                                   float z)
{
    nmo_object_id_t object = fixture_create(f, NMO_CID_3DOBJECT, name);
    nmo_3dentity_state_t *state = object != 0 ? (nmo_3dentity_state_t *)fixture_state(f, object) : NULL;
    if (state == NULL) {
        return 0;
    }
    state->world_matrix[12] = x;
    state->world_matrix[13] = y;
    state->world_matrix[14] = z;
    if (mesh != 0) {
        nmo_arena_t *arena = nmo_document_internal_arena(f->document);
        state->current_mesh = nmo_ref_from_id(mesh);
        state->mesh_ids = (nmo_ref_t *)nmo_arena_alloc(arena, sizeof(nmo_ref_t), _Alignof(nmo_ref_t));
        if (state->mesh_ids != NULL) {
            state->mesh_ids[0] = nmo_ref_from_id(mesh);
            state->mesh_count = 1;
        }
    }
    return object;
}

/* A duplicate is made in a range of its own; its material groups still name the source's
   materials, which are in the same document */
TEST(engine_mesh_modifiers, a_duplicated_mesh_keeps_its_materials)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t mesh = grid_mesh(&f, "Painted", 2, 0.0f);
    nmo_object_id_t material = fixture_create(&f, NMO_CID_MATERIAL, "Paint");
    nmo_object_id_t object = object_with(&f, "Holder", mesh, 0.0f, 0.0f, 0.0f);
    ASSERT_TRUE(mesh != 0 && material != 0 && object != 0);
    nmo_mesh_state_t *state = (nmo_mesh_state_t *)fixture_state(&f, mesh);
    state->material_groups[0].material = nmo_ref_from_id(material);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);
    nmo_object_id_t copy = nmo_engine_mesh_duplicate(f.engine, object, mesh, "Painted copy");
    ASSERT_TRUE(copy != 0 && copy != mesh);
    ASSERT_TRUE(eng_module_of(f.engine, copy, NULL) != eng_module_of(f.engine, mesh, NULL));
    const nmo_mesh_state_t *copied = nmo_world_get(f.engine->world, copy, NMO_CID_MESH);
    ASSERT_NOT_NULL(copied);
    ASSERT_EQ(1u, copied->material_group_count);
    ASSERT_EQ(material, nmo_world_ref(f.engine->world, copy, &copied->material_groups[0].material));
    fixture_end(&f);
}

TEST(engine_mesh_modifiers, dissociating_faces_gives_each_corner_a_vertex)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t mesh = grid_mesh(&f, "Mesh", 3, 0.0f);
    ASSERT_TRUE(mesh != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);
    ASSERT_TRUE(eng_mesh_dissociate_faces(f.engine, mesh));
    nmo_engine_mesh_t out;
    ASSERT_TRUE(nmo_engine_mesh(f.engine, mesh, &out));
    ASSERT_EQ(24, out.vertex_count);
    ASSERT_EQ(8, out.face_count);
    for (int k = 0; k < 24; k++) {
        ASSERT_EQ(k, out.indices[k]);
    }
    /* face 1 was (1, 3, 4) */
    ASSERT_FLOAT_EQ(1.0f, out.vertices[3].position.x, 0.0f);
    ASSERT_FLOAT_EQ(0.0f, out.vertices[4].position.x, 0.0f);
    ASSERT_FLOAT_EQ(1.0f, out.vertices[4].position.z, 0.0f);
    fixture_end(&f);
}

static int32_t ref_mm_rand(uint32_t *seed)
{
    *seed = *seed * 214013u + 2531011u;
    return (int32_t)((*seed >> 16) & 0x7fffu);
}

static float ref_perlin_noise3(const int32_t p[514], float g3[514][3], const float vec[3])
{
    int32_t b0[3], b1[3];
    float r0[3], r1[3];
    for (int i = 0; i < 3; i++) {
        float t = vec[i] + 0x1000;
        b0[i] = ((int32_t)t) & 0xff;
        b1[i] = (b0[i] + 1) & 0xff;
        r0[i] = t - (float)(int32_t)t;
        r1[i] = r0[i] - 1.0f;
    }
    int32_t i = p[b0[0]], j = p[b1[0]];
    int32_t b00 = p[i + b0[1]], b10 = p[j + b0[1]], b01 = p[i + b1[1]], b11 = p[j + b1[1]];
    float t = r0[0] * r0[0] * (3.0f - 2.0f * r0[0]);
    float sy = r0[1] * r0[1] * (3.0f - 2.0f * r0[1]);
    float sz = r0[2] * r0[2] * (3.0f - 2.0f * r0[2]);
    #define REF_AT3(q, rx, ry, rz) ((rx) * (q)[0] + (ry) * (q)[1] + (rz) * (q)[2])
    float u = REF_AT3(g3[b00 + b0[2]], r0[0], r0[1], r0[2]);
    float v = REF_AT3(g3[b10 + b0[2]], r1[0], r0[1], r0[2]);
    float a = u + t * (v - u);
    u = REF_AT3(g3[b01 + b0[2]], r0[0], r1[1], r0[2]);
    v = REF_AT3(g3[b11 + b0[2]], r1[0], r1[1], r0[2]);
    float b = u + t * (v - u);
    float c = a + sy * (b - a);
    u = REF_AT3(g3[b00 + b1[2]], r0[0], r0[1], r1[2]);
    v = REF_AT3(g3[b10 + b1[2]], r1[0], r0[1], r1[2]);
    a = u + t * (v - u);
    u = REF_AT3(g3[b01 + b1[2]], r0[0], r1[1], r1[2]);
    v = REF_AT3(g3[b11 + b1[2]], r1[0], r1[1], r1[2]);
    b = u + t * (v - u);
    float d = a + sy * (b - a);
    #undef REF_AT3
    return c + sz * (d - c);
}

TEST(engine_mesh_modifiers, mesh_noise_matches_fixed_seed_perlin_table)
{
    int32_t ref_p[514] = {0};
    float ref_g3[514][3] = {{0}};
    uint32_t seed = 1u;
    int i;
    for (i = 0; i < 256; i++) {
        ref_p[i] = i;
        (void)ref_mm_rand(&seed);
        (void)ref_mm_rand(&seed);
        (void)ref_mm_rand(&seed);
        for (int j = 0; j < 3; j++) {
            ref_g3[i][j] = (float)((ref_mm_rand(&seed) % 512) - 256) / 256.0f;
        }
        float s = sqrtf(ref_g3[i][0] * ref_g3[i][0] + ref_g3[i][1] * ref_g3[i][1] +
                        ref_g3[i][2] * ref_g3[i][2]);
        ref_g3[i][0] /= s;
        ref_g3[i][1] /= s;
        ref_g3[i][2] /= s;
    }
    while (--i) {
        int32_t k = ref_p[i], j = ref_mm_rand(&seed) % 256;
        ref_p[i] = ref_p[j];
        ref_p[j] = k;
    }
    for (i = 0; i < 258; i++) {
        ref_p[256 + i] = ref_p[i];
        memcpy(ref_g3[256 + i], ref_g3[i], sizeof(ref_g3[i]));
    }

    engine_fixture_t f = {0};
    fixture_begin_document(&f);
    nmo_object_id_t mesh = grid_mesh(&f, "NoiseMesh", 3, 0.25f);
    ASSERT_TRUE(mesh != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    nmo_engine_mesh_t before;
    ASSERT_TRUE(nmo_engine_mesh(f.engine, mesh, &before));
    ASSERT_EQ(9u, before.vertex_count);
    nmo_vector_t expected[9];
    const nmo_vector_t axis = {0.4f, 0.7f, 0.2f};
    const float scale = 1.5f;
    const float noise_seed = 0.75f;
    for (uint32_t v = 0; v < 9u; v++) {
        nmo_vector_t p = before.vertices[v].position;
        float sp[3] = {p.x * scale + 0.5f, p.y * scale + 0.5f, p.z * scale + 0.5f};
        float n[3] = {sp[1], sp[2], noise_seed};
        float dx = ref_perlin_noise3(ref_p, ref_g3, n);
        n[0] = sp[0];
        float dy = ref_perlin_noise3(ref_p, ref_g3, n);
        n[1] = sp[1];
        float dz = ref_perlin_noise3(ref_p, ref_g3, n);
        expected[v] = (nmo_vector_t){
            p.x + dx * axis.x,
            p.y + dy * axis.y,
            p.z + dz * axis.z,
        };
    }

    nmo_engine_mesh_noise(f.engine, mesh, &axis, scale, noise_seed);
    nmo_engine_mesh_t after;
    ASSERT_TRUE(nmo_engine_mesh(f.engine, mesh, &after));
    for (uint32_t v = 0; v < 9u; v++) {
        ASSERT_MEM_EQ(&expected[v], &after.vertices[v].position, sizeof(nmo_vector_t));
    }
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_mesh_modifiers, mesh_noise_matches_fixed_seed_perlin_table);
REGISTER_TEST(engine_mesh_modifiers, a_duplicated_mesh_keeps_its_materials);
REGISTER_TEST(engine_mesh_modifiers, dissociating_faces_gives_each_corner_a_vertex);
TEST_MAIN_END()
