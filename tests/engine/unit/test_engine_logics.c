/**
 * @file test_engine_logics.c
 * @brief Logics.dll blocks of the streaming, loop, interpolator and message
 *        families, run in graphs: which outputs open (each feeds a Nop whose
 *        runs are counted) and what the outputs hold.
 */

#include "engine_entity_fixture.h"
#include "engine/sdk/nmo_engine_collision.h"
#include "engine/engine_internal.h"

#include "core/nmo_array.h"
#include "object/nmo_ref.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/builtin/nmo_synchro_schemas.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_operations.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#include <math.h>

static void start(engine_fixture_t *f)
{
    fixture_commit_nop(f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f->engine, NMO_ENGINE_START_ALL));
}

TEST(engine_logics, parameter_type_queries_follow_registered_derivation)
{
    engine_fixture_t f;
    fixture_begin(&f);
    start(&f);
    ASSERT_TRUE(nmo_engine_parameter_type_is_derived_from(f.engine, CKPGUID_ANGLE,
                                                          CKPGUID_FLOAT));
    ASSERT_TRUE(nmo_engine_parameter_type_is_derived_from(f.engine, CKPGUID_FLOAT,
                                                          CKPGUID_FLOAT));
    ASSERT_FALSE(nmo_engine_parameter_type_is_derived_from(f.engine, CKPGUID_FLOAT,
                                                           CKPGUID_ANGLE));
    ASSERT_FALSE(nmo_engine_parameter_type_is_derived_from(
        f.engine, NMO_GUID(0xfeedfaceu, 0x01234567u), CKPGUID_FLOAT));
    fixture_end(&f);
}

/* A group of `count` objects */
static nmo_object_id_t make_group(engine_fixture_t *f, const char *name, const nmo_object_id_t *objects,
                                  size_t count)
{
    nmo_object_id_t group = fixture_create(f, NMO_CID_GROUP, name);
    nmo_group_state_t *state = (nmo_group_state_t *)fixture_state(f, group);
    nmo_ref_t *members = NULL;
    if (state == NULL || (count > 0 && nmo_array_extend(&state->object_ids, count, (void **)&members) != NMO_OK)) {
        return 0;
    }
    for (size_t i = 0; i < count; i++) {
        members[i] = nmo_ref_from_id(objects[i]);
    }
    return group;
}

/* A 3D object at `x`, `z` with a unit cube mesh (vertices only: boxes, no faces) */
static nmo_object_id_t cube_at(engine_fixture_t *f, const char *name, float x, float z)
{
    nmo_object_id_t object = fixture_create(f, NMO_CID_3DOBJECT, name);
    nmo_object_id_t mesh = fixture_create(f, NMO_CID_MESH, name);
    nmo_3dentity_state_t *entity = (nmo_3dentity_state_t *)fixture_state(f, object);
    nmo_mesh_state_t *state = (nmo_mesh_state_t *)fixture_state(f, mesh);
    if (entity == NULL || state == NULL) {
        return 0;
    }
    memset(entity->world_matrix, 0, sizeof(entity->world_matrix));
    entity->world_matrix[0] = entity->world_matrix[5] = entity->world_matrix[10] = 1.0f;
    entity->world_matrix[15] = 1.0f;
    entity->world_matrix[12] = x;
    entity->world_matrix[14] = z;
    entity->has_entityndata_chunk = 1;
    state->vertices = (nmo_vertex_t *)nmo_arena_alloc(nmo_document_internal_arena(f->document),
                                                      8u * sizeof(nmo_vertex_t), _Alignof(nmo_vertex_t));
    if (state->vertices == NULL) {
        return 0;
    }
    memset(state->vertices, 0, 8u * sizeof(nmo_vertex_t));
    for (int i = 0; i < 8; i++) {
        state->vertices[i].position =
            (nmo_vector_t){(i & 1) ? 0.5f : -0.5f, (i & 2) ? 0.5f : -0.5f, (i & 4) ? 0.5f : -0.5f};
    }
    state->vertex_count = 8;
    entity->current_mesh = nmo_ref_from_id(mesh);
    return object;
}

TEST(engine_logics, box_raycast_skips_singular_transforms_in_either_order)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t flat = cube_at(&f, "Flat", 5, 0);
    nmo_object_id_t skew = cube_at(&f, "Dependent axes", 5, 10);
    nmo_object_id_t front = cube_at(&f, "Front", 100, 0);
    nmo_object_id_t back = cube_at(&f, "Back", -100, 0);
    nmo_3dentity_state_t *entity = fixture_state(&f, flat);
    ASSERT_NOT_NULL(entity);
    entity->world_matrix[0] = 0;
    entity = fixture_state(&f, skew);
    ASSERT_NOT_NULL(entity);
    entity->world_matrix[0] = entity->world_matrix[4] = 1.1f;
    entity->world_matrix[1] = entity->world_matrix[5] = 1.2f;
    nmo_object_id_t groups[] = {
        make_group(&f, "Front first", (nmo_object_id_t[]){front, flat, skew, back}, 4),
        make_group(&f, "Back first", (nmo_object_id_t[]){back, skew, flat, front}, 4),
    };
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int i = 0; i < 2; i++) {
        nmo_engine_ray_point_t hit;
        ASSERT_EQ(NMO_OK, nmo_engine_box_raycast(f.engine, (nmo_vector_t){0},
                      (nmo_vector_t){1, 0, 0}, 200, groups[i], f.owner_id, &hit));
        ASSERT_EQ(front, hit.object);
        ASSERT_FLOAT_EQ(99.5f, hit.distance, 0);
    }
    fixture_end(&f);
}

TEST(engine_logics, box_raycast_uses_the_requested_depth)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t far_cube = cube_at(&f, "Far", 400, 0);
    nmo_object_id_t group = make_group(&f, "Boxes", &far_cube, 1);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_ray_point_t hit;
    const nmo_vector_t origin = {0}, direction = {1, 0, 0};
    ASSERT_EQ(NMO_OK, nmo_engine_box_raycast(f.engine, origin, direction, 399.5f, group, 0, &hit));
    ASSERT_EQ(0u, hit.object);
    ASSERT_EQ(NMO_OK, nmo_engine_box_raycast(f.engine, origin, direction, 500, group, 0, &hit));
    ASSERT_EQ(far_cube, hit.object);
    ASSERT_FLOAT_EQ(399.5f, hit.distance, 0);
    fixture_end(&f);
}

TEST(engine_logics, collision_queries_use_positions_for_missing_geometry)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t camera = fixture_create(&f, NMO_CID_CAMERA, "Camera");
    nmo_object_id_t empty = fixture_create(&f, NMO_CID_3DENTITY, "Empty mesh");
    nmo_object_id_t point = fixture_create(&f, NMO_CID_3DENTITY, "No mesh");
    nmo_object_id_t parent = fixture_create(&f, NMO_CID_3DENTITY, "Behind camera");
    nmo_object_id_t mesh = fixture_create(&f, NMO_CID_MESH, "Empty");
    ASSERT_TRUE(place_entity(&f, camera, 0, 0, 0, 0));
    ASSERT_TRUE(place_entity(&f, point, 0, 1, 20, 0));
    ASSERT_TRUE(place_entity(&f, parent, 0, 0, -20, 0));
    ASSERT_TRUE(place_entity(&f, empty, 0, 0, 20, parent));
    ((nmo_3dentity_state_t *)fixture_state(&f, empty))->current_mesh = nmo_ref_from_id(mesh);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_ENGINE_FIRST_ABOVE, nmo_engine_collision_vertical_overlap(f.engine, point, empty));
    ASSERT_EQ(NMO_ENGINE_SECOND_ABOVE, nmo_engine_collision_vertical_overlap(f.engine, empty, point));
    ASSERT_FALSE(nmo_engine_collision_faces(f.engine, point, empty));
    for (int local = 0; local < 2; ++local) {
        ASSERT_TRUE(nmo_engine_collision_frustum(f.engine, camera, point, local, false));
        ASSERT_TRUE(nmo_engine_collision_frustum(f.engine, camera, point, local, true));
        ASSERT_FALSE(nmo_engine_collision_frustum(f.engine, camera, parent, local, false));
        ASSERT_TRUE(nmo_engine_collision_frustum(f.engine, camera, parent, local, true));
    }
    eng_entity_set_user_box(f.engine, eng_entity_index(f.engine, point),
                            &(nmo_vector_t){-1, -3, -1}, &(nmo_vector_t){1, 1, 1}, true);
    ASSERT_EQ(NMO_ENGINE_HEIGHT_CONTAINED, nmo_engine_collision_vertical_overlap(f.engine, point, empty));
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_logics, parameter_type_queries_follow_registered_derivation);
    REGISTER_TEST(engine_logics, box_raycast_skips_singular_transforms_in_either_order);
    REGISTER_TEST(engine_logics, box_raycast_uses_the_requested_depth);
    REGISTER_TEST(engine_logics, collision_queries_use_positions_for_missing_geometry);
TEST_MAIN_END()
