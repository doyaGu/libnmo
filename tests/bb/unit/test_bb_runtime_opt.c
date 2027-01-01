#include "bb_fixture.h"

#include "engine/kernel/entity3d/transform.h"
#include "engine/motion/collision/collision_internal.h"
#include "engine/objects/mesh/mesh.h"
#include "engine/nmo_engine_diagnostics.h"
#include "engine/nmo_world.h"
#include "engine/sdk/nmo_engine_attribute.h"
#include "engine/sdk/nmo_engine_block.h"
#include "engine/sdk/nmo_engine_collision.h"
#include "engine/sdk/nmo_engine_light.h"
#include "engine/sdk/nmo_engine_material.h"
#include "engine/sdk/nmo_engine_mesh_edit.h"
#include "engine/sdk/nmo_engine_object.h"
#include "engine/sdk/nmo_engine_scene.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_object_edit.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#include <string.h>
#define GUID_CUSTOM_OPT_BLOCK NMO_GUID(0x51a7c201, 0x7b93e402)

static nmo_object_id_t make_box_mesh(engine_fixture_t *f, const char *name,
                                     float x0, float y0, float z0,
                                     float x1, float y1, float z1)
{
    nmo_object_id_t mesh = fixture_create(f, NMO_CID_MESH, name);
    nmo_mesh_state_t *state = mesh != 0 ? (nmo_mesh_state_t *)fixture_state(f, mesh) : NULL;
    if (state == NULL) {
        return 0;
    }
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    state->vertices = (nmo_vertex_t *)nmo_arena_alloc(arena, 8u * sizeof(nmo_vertex_t), _Alignof(nmo_vertex_t));
    state->faces = (nmo_face_t *)nmo_arena_alloc(arena, 2u * sizeof(nmo_face_t), _Alignof(nmo_face_t));
    state->face_vertex_indices = (uint16_t *)nmo_arena_alloc(arena, 6u * sizeof(uint16_t), _Alignof(uint16_t));
    if (state->vertices == NULL || state->faces == NULL || state->face_vertex_indices == NULL) {
        return 0;
    }
    memset(state->vertices, 0, 8u * sizeof(nmo_vertex_t));
    memset(state->faces, 0, 2u * sizeof(nmo_face_t));
    const nmo_vector_t corners[8] = {
        {x0, y0, z0}, {x1, y0, z0}, {x1, y1, z0}, {x0, y1, z0},
        {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1},
    };
    for (uint32_t i = 0; i < 8u; i++) {
        state->vertices[i].position = corners[i];
        state->vertices[i].normal = (nmo_vector_t){0.0f, 1.0f, 0.0f};
    }
    const uint16_t idx[6] = {0, 1, 2, 0, 2, 3};
    memcpy(state->face_vertex_indices, idx, sizeof(idx));
    state->faces[0].normal = state->faces[1].normal = (nmo_vector_t){0.0f, 0.0f, 1.0f};
    state->vertex_count = 8u;
    state->face_count = 2u;
    nmo_mesh_update_bounding_volumes(state);
    return mesh;
}

static nmo_object_id_t make_entity_with_mesh(engine_fixture_t *f, const char *name,
                                             nmo_object_id_t mesh, float x, float y, float z)
{
    nmo_object_id_t entity = fixture_create(f, NMO_CID_3DOBJECT, name);
    nmo_3dentity_state_t *state = entity != 0 ? (nmo_3dentity_state_t *)fixture_state(f, entity) : NULL;
    if (state == NULL) {
        return 0;
    }
    memset(state->world_matrix, 0, sizeof(state->world_matrix));
    state->world_matrix[0] = state->world_matrix[5] = state->world_matrix[10] = state->world_matrix[15] = 1.0f;
    state->world_matrix[12] = x;
    state->world_matrix[13] = y;
    state->world_matrix[14] = z;
    if (mesh != 0) {
        nmo_arena_t *arena = nmo_document_internal_arena(f->document);
        state->current_mesh = nmo_ref_from_id(mesh);
        state->mesh_ids = (nmo_ref_t *)nmo_arena_alloc(arena, sizeof(nmo_ref_t), _Alignof(nmo_ref_t));
        if (state->mesh_ids != NULL) {
            state->mesh_ids[0] = nmo_ref_from_id(mesh);
            state->mesh_count = 1u;
        }
    }
    return entity;
}

static uint32_t ensure_attr_type(engine_fixture_t *f, const char *name, uint32_t class_id)
{
    nmo_manager_entry_create_options_t create = {
        .enabled = true,
        .attribute_type_guid = CKPGUID_OBSTACLE,
        .category = "Collision",
        .has_compatible_class_id = true,
        .compatible_class_id = class_id,
        .has_flags = true,
        .flags = 0u,
    };
    uint32_t type = UINT32_MAX;
    nmo_status_t status = nmo_object_edit_ensure_attribute_manager_entry(
        nmo_script_edit_document_edit(f->tx), name, &create, &type);
    return status == NMO_OK ? type : UINT32_MAX;
}

static int custom_opt_block_fn(nmo_engine_block_t *block)
{
    (void)block;
    return NMO_ENGINE_BR_OK;
}

/* Collision manager cm_sync version gating, single-pass moving box update, and checkpoint rollback. */
TEST(engine_runtime_opt, collision_sync_dirty_tracking_moving_boxes_and_rollback)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t mesh = make_box_mesh(&f, "UnitBox", -1.0f, -1.0f, -1.0f, 1.0f, 1.0f, 1.0f);
    ASSERT_NE(0u, mesh);
    nmo_object_id_t fixed_e = make_entity_with_mesh(&f, "FixedBox", mesh, 0.0f, 0.0f, 0.0f);
    nmo_object_id_t moving_e = make_entity_with_mesh(&f, "MovingBox", mesh, 5.0f, 0.0f, 0.0f);
    nmo_object_id_t extra_e = make_entity_with_mesh(&f, "ExtraBox", mesh, 10.0f, 0.0f, 0.0f);
    ASSERT_TRUE(fixed_e != 0u && moving_e != 0u && extra_e != 0u);

    fixture_begin_edit(&f);
    uint32_t fixed_attr = ensure_attr_type(&f, "Fixed Obstacle", NMO_CID_3DENTITY);
    uint32_t moving_attr = ensure_attr_type(&f, "Moving Obstacle", NMO_CID_3DENTITY);
    ASSERT_TRUE(fixed_attr != UINT32_MAX && moving_attr != UINT32_MAX);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    nmo_engine_collision_add_obstacle(f.engine, fixed_e, false, CKCOLLISION_BOX, 1);
    nmo_engine_collision_add_obstacle(f.engine, moving_e, true, CKCOLLISION_BOX, 1);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));

    collision_manager_t *cm = eng_collision_manager(f.engine);
    ASSERT_NOT_NULL(cm);
    ASSERT_TRUE(cm->launched);
    ASSERT_EQ(2u, cm->obstacles.count);
    ASSERT_EQ(1u, cm->moving_ids.count);
    ASSERT_EQ(1u, cm->movings.count);
    ASSERT_EQ(f.engine->attributes.version, cm->synced_attr_version);
    ASSERT_EQ(f.engine->entity_membership_version, cm->synced_entity_version);

    /* Moving obstacle's bounds match the saved moving hierarchy box on post-process. */
    int32_t mov_obs_idx = eng_map_get(&cm->obstacle_map, moving_e);
    ASSERT_TRUE(mov_obs_idx >= 0);
    const obstacle_t *mov_obs = &NMO_ARRAY_DATA(obstacle_t, &cm->obstacles)[mov_obs_idx];
    const saved_moving_t *saved = &NMO_ARRAY_DATA(saved_moving_t, &cm->movings)[0];
    ASSERT_FLOAT_EQ(4.0f, mov_obs->min.x, 1e-4f);
    ASSERT_FLOAT_EQ(6.0f, mov_obs->max.x, 1e-4f);
    ASSERT_FLOAT_EQ(saved->min.x, mov_obs->min.x, 1e-6f);
    ASSERT_FLOAT_EQ(saved->max.x, mov_obs->max.x, 1e-6f);

    /* Translating moving_e updates moving bounds on the next step even when attr/entity versions are unchanged. */
    int32_t mov_eidx = eng_entity_index(f.engine, moving_e);
    ASSERT_TRUE(mov_eidx >= 0);
    eng_vector_t new_pos = {20.0f, 0.0f, 0.0f};
    eng_entity_set_position(f.engine, mov_eidx, &new_pos, -1, false);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    mov_obs_idx = eng_map_get(&cm->obstacle_map, moving_e);
    ASSERT_TRUE(mov_obs_idx >= 0);
    mov_obs = &NMO_ARRAY_DATA(obstacle_t, &cm->obstacles)[mov_obs_idx];
    ASSERT_FLOAT_EQ(19.0f, mov_obs->min.x, 1e-4f);
    ASSERT_FLOAT_EQ(21.0f, mov_obs->max.x, 1e-4f);

#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &cp));
    ASSERT_NOT_NULL(cp);

    /* Branch: remove Moving Obstacle from moving_e, add Fixed Obstacle to extra_e. */
    ASSERT_TRUE(nmo_engine_object_remove_attribute(f.engine, moving_e, (int32_t)moving_attr));
    nmo_engine_collision_add_obstacle(f.engine, extra_e, false, CKCOLLISION_BOX, 1);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(2u, cm->obstacles.count);
    ASSERT_EQ(0u, cm->moving_ids.count);
    ASSERT_TRUE(eng_map_get(&cm->obstacle_map, moving_e) < 0);
    ASSERT_TRUE(eng_map_get(&cm->obstacle_map, extra_e) >= 0);

    /* Restore: moving_e is back in obstacle_map and moving_ids; extra_e is gone. */
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(2u, cm->obstacles.count);
    ASSERT_EQ(1u, cm->moving_ids.count);
    ASSERT_TRUE(eng_map_get(&cm->obstacle_map, moving_e) >= 0);
    ASSERT_TRUE(eng_map_get(&cm->obstacle_map, extra_e) < 0);
    nmo_engine_checkpoint_destroy(cp);
#endif
    fixture_end(&f);
}

/* Scene sorted binary insert and block registry hash lookup / unsafe_block_count tracking. */
TEST(engine_runtime_opt, scene_sorted_insert_and_block_registry_safety)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    fixture_begin_edit(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    fixture_commit(&f, NULL);

    ASSERT_FALSE(f.engine->has_level_scene);
    nmo_object_id_t created = nmo_engine_object_create(f.engine, NMO_CID_3DENTITY, "Member", false);
    ASSERT_NE(0u, created);
    nmo_engine_scene_add_created_object(f.engine, created);
    ASSERT_TRUE(eng_scene_contains(&f.engine->level_scene, created));
    ASSERT_NULL(eng_find_scene_member(&f.engine->level_scene, created));
    nmo_engine_scene_set_membership(f.engine, 0u, created, true, true);
    ASSERT_NOT_NULL(eng_find_scene_member(&f.engine->level_scene, created));

    /* 1. Out-of-order and duplicate eng_scene_insert keeps scene->members sorted by ascending id. */
    eng_scene_t scene = {0};
    scene.objects.allocator = f.engine->world_allocator;
    scene.ics.map.allocator = f.engine->world_allocator;
    const nmo_object_id_t input_ids[] = {500u, 100u, 300u, 200u, 400u, 300u, 100u};
    for (size_t i = 0; i < sizeof(input_ids) / sizeof(input_ids[0]); i++) {
        ASSERT_TRUE(eng_scene_insert(&scene, input_ids[i], (uint32_t)(i + 1u)));
    }
    ASSERT_EQ(5u, scene.members.count);
    const nmo_object_id_t expected_ids[] = {100u, 200u, 300u, 400u, 500u};
    const eng_scene_member_t *actual = NMO_ARRAY_DATA(eng_scene_member_t, &scene.members);
    for (size_t i = 0; i < 5u; i++) {
        ASSERT_EQ(expected_ids[i], actual[i].id);
        ASSERT_TRUE(eng_scene_contains(&scene, expected_ids[i]));
        ASSERT_NOT_NULL(eng_find_scene_member(&scene, expected_ids[i]));
    }
    eng_free_scene(&scene);

    /* 2. Block registry O(1) lookup and unsafe_block_count tracking across register/overwrite. */
    const uint32_t initial_unsafe = f.engine->unsafe_block_count;
    ASSERT_EQ(0u, initial_unsafe);
    ASSERT_NOT_NULL(f.engine->block_map);

    const nmo_engine_block_desc_t safe_desc = {
        .guid = GUID_CUSTOM_OPT_BLOCK,
        .name = "CustomOptSafe",
        .function = custom_opt_block_fn,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block_ex(f.engine, &safe_desc, NMO_ENGINE_BLOCK_CHECKPOINT_SAFE));
    ASSERT_EQ(0u, f.engine->unsafe_block_count);

    /* Overwriting same GUID without CHECKPOINT_SAFE increments unsafe_block_count. */
    const nmo_engine_block_desc_t unsafe_desc = {
        .guid = GUID_CUSTOM_OPT_BLOCK,
        .name = "CustomOptUnsafe",
        .function = custom_opt_block_fn,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block_ex(f.engine, &unsafe_desc, 0u));
    ASSERT_EQ(1u, f.engine->unsafe_block_count);

    /* Overwriting back with CHECKPOINT_SAFE decrements unsafe_block_count back to 0. */
    ASSERT_EQ(NMO_OK, nmo_engine_register_block_ex(f.engine, &safe_desc, NMO_ENGINE_BLOCK_CHECKPOINT_SAFE));
    ASSERT_EQ(0u, f.engine->unsafe_block_count);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_status(f.engine, 0u));
#endif
    fixture_end(&f);
}

#ifdef NMO_COW_ENABLED
#include "engine/nmo_engine_checkpoint_provider.h"
#include "engine/sdk/nmo_engine_mesh.h"
#include "engine/services/particles/particles_internal.h"
#include "engine/nmo_engine_render.h"

#include "engine/kernel/graph/graph_snapshot.h"
#endif

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_runtime_opt, collision_sync_dirty_tracking_moving_boxes_and_rollback);
    REGISTER_TEST(engine_runtime_opt, scene_sorted_insert_and_block_registry_safety);
TEST_MAIN_END()
