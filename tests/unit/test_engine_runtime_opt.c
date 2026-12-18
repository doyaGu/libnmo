#include "engine_fixture.h"
#include "fail_once_allocator.h"

#include "../../src/engine/kernel/entity3d/transform.h"
#include "../../src/engine/motion/collision/collision_internal.h"
#include "../../src/engine/objects/mesh/mesh.h"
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

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)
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

/* Dynamic object O(1) map, lazy tombstone compaction, module binary search, and checkpoint rollback. */
TEST(engine_runtime_opt, dynamic_objects_compaction_module_bsearch_and_rollback)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    fixture_begin_edit(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    nmo_object_id_t dyn[100];
    nmo_object_id_t keep_static[4];
    for (size_t i = 0; i < 4; i++) {
        keep_static[i] = nmo_engine_object_create(f.engine, NMO_CID_3DENTITY, "Static", false);
        ASSERT_NE(0u, keep_static[i]);
        ASSERT_FALSE(eng_is_dynamic(f.engine, keep_static[i]));
    }
    for (size_t i = 0; i < 100; i++) {
        dyn[i] = nmo_engine_object_create(f.engine, NMO_CID_3DENTITY, "Dyn", true);
        ASSERT_NE(0u, dyn[i]);
        ASSERT_TRUE(eng_is_dynamic(f.engine, dyn[i]));
    }

    /* Destroy 50 of 100 dynamic objects -> objects.count >= 64 && dead_count * 2 >= count triggers compaction. */
    for (size_t i = 0; i < 50; i++) {
        nmo_engine_destroy_object(f.engine, dyn[i]);
    }
    ASSERT_EQ(0u, f.engine->dynamic.dead_count);
    ASSERT_EQ(50u, f.engine->dynamic.objects.count);
    /* Destroy 25 more -> leaves 25 tombstones for eng_destroy_dynamic_objects to compact. */
    for (size_t i = 50; i < 75; i++) {
        nmo_engine_destroy_object(f.engine, dyn[i]);
    }
    ASSERT_EQ(25u, f.engine->dynamic.dead_count);
    ASSERT_EQ(50u, f.engine->dynamic.objects.count);
    for (size_t i = 0; i < 75; i++) {
        ASSERT_FALSE(eng_is_dynamic(f.engine, dyn[i]));
    }
    for (size_t i = 75; i < 100; i++) {
        ASSERT_TRUE(eng_is_dynamic(f.engine, dyn[i]));
    }
    for (size_t i = 0; i < 4; i++) {
        ASSERT_FALSE(eng_is_dynamic(f.engine, keep_static[i]));
    }

    /* Module binary search boundaries: 0, owner_id (module 0), runtime IDs, and past-end IDs. */
    ASSERT_NULL(eng_module_of(f.engine, 0u, NULL));
    nmo_object_id_t local_id = 0u;
    const eng_module_t *owner_mod = eng_module_of(f.engine, f.owner_id, &local_id);
    ASSERT_NOT_NULL(owner_mod);
    ASSERT_TRUE(f.owner_id > owner_mod->offset && f.owner_id <= owner_mod->limit);
    ASSERT_EQ(f.owner_id - owner_mod->offset, local_id);
    const eng_module_t *last_mod = &NMO_ARRAY_DATA(eng_module_t, &f.engine->modules)[f.engine->modules.count - 1u];
    ASSERT_NULL(eng_module_of(f.engine, last_mod->limit + 1u, NULL));
    ASSERT_EQ(last_mod->limit + 1u, eng_next_engine_id(f.engine));

#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &cp));
    ASSERT_NOT_NULL(cp);

    /* Branch creates more dynamic objects, then deletes all dynamic objects. */
    nmo_object_id_t branch_dyn[16];
    for (size_t i = 0; i < 16; i++) {
        branch_dyn[i] = nmo_engine_object_create(f.engine, NMO_CID_3DENTITY, "BranchDyn", true);
        ASSERT_NE(0u, branch_dyn[i]);
        ASSERT_TRUE(eng_is_dynamic(f.engine, branch_dyn[i]));
    }
    ASSERT_EQ(NMO_OK, eng_destroy_dynamic_objects(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(0u, f.engine->dynamic.objects.count);
    for (size_t i = 75; i < 100; i++) {
        ASSERT_FALSE(eng_is_dynamic(f.engine, dyn[i]));
    }
    for (size_t i = 0; i < 16; i++) {
        ASSERT_FALSE(eng_is_dynamic(f.engine, branch_dyn[i]));
    }

    /* Restore checkpoint: all 25 pre-branch dynamic objects (plus 25 tombstones) must return intact. */
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    ASSERT_EQ(25u, f.engine->dynamic.dead_count);
    ASSERT_EQ(50u, f.engine->dynamic.objects.count);
    for (size_t i = 0; i < 75; i++) {
        ASSERT_FALSE(eng_is_dynamic(f.engine, dyn[i]));
    }
    for (size_t i = 75; i < 100; i++) {
        ASSERT_TRUE(eng_is_dynamic(f.engine, dyn[i]));
    }
    for (size_t i = 0; i < 16; i++) {
        ASSERT_FALSE(eng_is_dynamic(f.engine, branch_dyn[i]));
    }
    ASSERT_EQ(NMO_OK, eng_destroy_dynamic_objects(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    for (size_t i = 75; i < 100; i++) {
        ASSERT_FALSE(eng_is_dynamic(f.engine, dyn[i]));
    }
    nmo_engine_checkpoint_destroy(cp);
#endif
    fixture_end(&f);
}

/* Cached mesh local bounding box, dirty invalidation on vertex writes, and checkpoint rollback. */
TEST(engine_runtime_opt, mesh_local_box_cache_invalidation_and_rollback)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t mesh = make_box_mesh(&f, "BoxMesh", -1.0f, -2.0f, -3.0f, 4.0f, 5.0f, 6.0f);
    ASSERT_NE(0u, mesh);
    nmo_object_id_t entity = make_entity_with_mesh(&f, "BoxEntity", mesh, 0.0f, 0.0f, 0.0f);
    ASSERT_NE(0u, entity);

    nmo_object_id_t empty_mesh = fixture_create(&f, NMO_CID_MESH, "EmptyMesh");
    ASSERT_NE(0u, empty_mesh);
    nmo_object_id_t empty_entity = make_entity_with_mesh(&f, "EmptyEntity", empty_mesh, 0.0f, 0.0f, 0.0f);
    ASSERT_NE(0u, empty_entity);

    fixture_begin_edit(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    int32_t eidx = eng_entity_index(f.engine, entity);
    int32_t empty_idx = eng_entity_index(f.engine, empty_entity);
    ASSERT_TRUE(eidx >= 0 && empty_idx >= 0);

    eng_vector_t bmin, bmax;
    ASSERT_TRUE(eng_entity_local_box(f.engine, eidx, &bmin, &bmax));
    ASSERT_FLOAT_EQ(-1.0f, bmin.x, 1e-5f);
    ASSERT_FLOAT_EQ(-2.0f, bmin.y, 1e-5f);
    ASSERT_FLOAT_EQ(-3.0f, bmin.z, 1e-5f);
    ASSERT_FLOAT_EQ(4.0f, bmax.x, 1e-5f);
    ASSERT_FLOAT_EQ(5.0f, bmax.y, 1e-5f);
    ASSERT_FLOAT_EQ(6.0f, bmax.z, 1e-5f);
    ASSERT_TRUE(eng_map_get(&f.engine->mesh_box_dirty, mesh) < 0);

    /* 0-vertex mesh yields all-zero valid box. */
    ASSERT_TRUE(eng_entity_local_box(f.engine, empty_idx, &bmin, &bmax));
    ASSERT_FLOAT_EQ(0.0f, bmin.x, 1e-5f);
    ASSERT_FLOAT_EQ(0.0f, bmax.z, 1e-5f);

    const nmo_vector_t restored = {8.0f, 9.0f, 10.0f};
    nmo_engine_mesh_restore_positions(f.engine, mesh, &restored, sizeof(restored));
    ASSERT_TRUE(eng_entity_local_box(f.engine, eidx, &bmin, &bmax));
    ASSERT_FLOAT_EQ(8.0f, bmax.x, 1e-5f);
    ASSERT_FLOAT_EQ(9.0f, bmax.y, 1e-5f);
    ASSERT_FLOAT_EQ(10.0f, bmax.z, 1e-5f);
    nmo_engine_mesh_positions_changed(f.engine, mesh, false);

    /* Direct vertex write marks mesh dirty and eng_entity_local_box reflects the edit immediately. */
    const nmo_vector_t p1 = {10.0f, 20.0f, 30.0f};
    nmo_engine_mesh_set_vertex_position(f.engine, mesh, 0, &p1);
    ASSERT_TRUE(eng_map_get(&f.engine->mesh_box_dirty, mesh) >= 0);
    ASSERT_TRUE(eng_entity_local_box(f.engine, eidx, &bmin, &bmax));
    ASSERT_FLOAT_EQ(10.0f, bmax.x, 1e-5f);
    ASSERT_FLOAT_EQ(20.0f, bmax.y, 1e-5f);
    ASSERT_FLOAT_EQ(30.0f, bmax.z, 1e-5f);

    /* Finalizing vertex moves refreshes the cached local box and clears the dirty entry. */
    nmo_engine_mesh_positions_changed(f.engine, mesh, false);
    ASSERT_TRUE(eng_map_get(&f.engine->mesh_box_dirty, mesh) < 0);
    ASSERT_TRUE(eng_entity_local_box(f.engine, eidx, &bmin, &bmax));
    ASSERT_FLOAT_EQ(10.0f, bmax.x, 1e-5f);
    ASSERT_FLOAT_EQ(20.0f, bmax.y, 1e-5f);
    ASSERT_FLOAT_EQ(30.0f, bmax.z, 1e-5f);

#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &cp));
    ASSERT_NOT_NULL(cp);

    /* Branch 1: unfinalized dirty vertex edit, then restore. */
    const nmo_vector_t p2 = {50.0f, 60.0f, 70.0f};
    nmo_engine_mesh_set_vertex_position(f.engine, mesh, 1, &p2);
    ASSERT_TRUE(eng_map_get(&f.engine->mesh_box_dirty, mesh) >= 0);
    ASSERT_TRUE(eng_entity_local_box(f.engine, eidx, &bmin, &bmax));
    ASSERT_FLOAT_EQ(50.0f, bmax.x, 1e-5f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));

    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    ASSERT_TRUE(eng_map_get(&f.engine->mesh_box_dirty, mesh) < 0);
    ASSERT_TRUE(eng_entity_local_box(f.engine, eidx, &bmin, &bmax));
    ASSERT_FLOAT_EQ(10.0f, bmax.x, 1e-5f);
    ASSERT_FLOAT_EQ(20.0f, bmax.y, 1e-5f);
    ASSERT_FLOAT_EQ(30.0f, bmax.z, 1e-5f);

    /* Branch 2: finalized vertex edit, then restore. */
    const nmo_vector_t p3 = {-99.0f, -88.0f, -77.0f};
    nmo_engine_mesh_set_vertex_position(f.engine, mesh, 2, &p3);
    nmo_engine_mesh_positions_changed(f.engine, mesh, false);
    ASSERT_TRUE(eng_entity_local_box(f.engine, eidx, &bmin, &bmax));
    ASSERT_FLOAT_EQ(-99.0f, bmin.x, 1e-5f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));

    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    ASSERT_TRUE(eng_entity_local_box(f.engine, eidx, &bmin, &bmax));
    ASSERT_FLOAT_EQ(-1.0f, bmin.x, 1e-5f);
    ASSERT_FLOAT_EQ(10.0f, bmax.x, 1e-5f);
    nmo_engine_checkpoint_destroy(cp);
#endif
    fixture_end(&f);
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

/* Intrusive IO/link retirement, delayed-link cleanup, script_host removal, and checkpoint rollback. */
TEST(engine_runtime_opt, graph_retire_intrusive_links_delayed_and_rollback)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "DelayScript", &f.script_in);
    fixture_begin_edit(&f);

    nmo_object_id_t first = fixture_block(&f, GUID_NOP, "First");
    nmo_object_id_t second = fixture_block(&f, GUID_NOP, "Second");
    ASSERT_TRUE(first != 0u && second != 0u);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, first, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, first, 0), BLOCK_IN(&f, second, 0), 2);

#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    int32_t script_node = eng_map_get(&f.engine->node_map, f.script_id);
    ASSERT_TRUE(script_node >= 0);
    const eng_node_t *snode = &NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[script_node];
    nmo_object_id_t delayed_link = 0u;
    for (uint32_t i = 0; i < snode->link_count; i++) {
        const eng_link_t *lnk = &NMO_ARRAY_DATA(eng_link_t, &f.engine->links)[snode->first_link + i];
        if (lnk->initial_delay == 2) {
            delayed_link = lnk->id;
            break;
        }
    }
    ASSERT_NE(0u, delayed_link);
    ASSERT_TRUE(eng_map_get(&f.engine->link_map, delayed_link) >= 0);
    ASSERT_EQ(f.owner_id, snode->script_host);

    /* Frame 1: First runs and enqueues the delayed link (delay 2 -> 1). */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, first));
    ASSERT_EQ(0u, runs(&f, second));
    ASSERT_EQ(1u, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[script_node].delayed_count);

#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &cp));
    ASSERT_NOT_NULL(cp);

    /* Branch: retire the delayed link mid-flight and step 2 frames -> Second must never run. */
    nmo_engine_destroy_object(f.engine, delayed_link);
    ASSERT_TRUE(eng_map_get(&f.engine->link_map, delayed_link) < 0);
    ASSERT_EQ(0u, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[script_node].delayed_count);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(0u, runs(&f, second));

    /* Restore: delayed link is back in link_map and delayed list, and fires Second cleanly. */
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    ASSERT_TRUE(eng_map_get(&f.engine->link_map, delayed_link) >= 0);
    ASSERT_EQ(1u, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[script_node].delayed_count);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, second));
    nmo_engine_checkpoint_destroy(cp);
#endif

    /* Copy the owner + script dynamically, then destroy the copy to exercise eng_retire_behavior. */
    nmo_object_id_t copied_owner = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects_with_options(f.engine, &f.owner_id, 1, 0u, true, true, &copied_owner));
    ASSERT_NE(0u, copied_owner);
    ASSERT_TRUE(eng_is_dynamic(f.engine, copied_owner));
    nmo_engine_destroy_object(f.engine, copied_owner);
    ASSERT_FALSE(eng_is_dynamic(f.engine, copied_owner));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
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

/* Flat open-addressed eng_map_t: reserve, churn, backward-shift deletion, and checkpoint rollback. */
TEST(engine_runtime_opt, eng_map_flat_table_churn_backward_shift_and_rollback)
{
    /* 1. Default heap allocator (allocator == NULL): insert 1000, remove odd, reinsert, high keys. */
    eng_map_t heap_map = {0};
    ASSERT_EQ(0u, eng_map_count(&heap_map));
    ASSERT_EQ(-1, eng_map_get(&heap_map, 1u));
    ASSERT_TRUE(eng_map_put(&heap_map, 0u, 99)); /* key 0 is a no-op */
    ASSERT_EQ(0u, eng_map_count(&heap_map));

    ASSERT_TRUE(eng_map_reserve(&heap_map, 64u));
    for (uint32_t k = 1u; k <= 1000u; k++) {
        ASSERT_TRUE(eng_map_put(&heap_map, k, (int32_t)(k * 3u)));
    }
    ASSERT_TRUE(eng_map_put(&heap_map, UINT32_MAX - 1u, 777));
    ASSERT_EQ(1001u, eng_map_count(&heap_map));
    ASSERT_EQ(777, eng_map_get(&heap_map, UINT32_MAX - 1u));

    /* Remove all 500 odd keys via backward-shift deletion and verify every even key survives. */
    for (uint32_t k = 1u; k <= 1000u; k += 2u) {
        eng_map_remove(&heap_map, k);
    }
    ASSERT_EQ(501u, eng_map_count(&heap_map));
    for (uint32_t k = 1u; k <= 1000u; k++) {
        if ((k & 1u) != 0u) {
            ASSERT_EQ(-1, eng_map_get(&heap_map, k));
        } else {
            ASSERT_EQ((int32_t)(k * 3u), eng_map_get(&heap_map, k));
        }
    }
    ASSERT_EQ(777, eng_map_get(&heap_map, UINT32_MAX - 1u));

    /* Overwrite even keys and re-insert odd keys to verify zero probe corruption. */
    for (uint32_t k = 2u; k <= 1000u; k += 2u) {
        ASSERT_TRUE(eng_map_put(&heap_map, k, (int32_t)k));
    }
    for (uint32_t k = 1u; k <= 1000u; k += 2u) {
        ASSERT_TRUE(eng_map_put(&heap_map, k, -(int32_t)k));
    }
    ASSERT_EQ(1001u, eng_map_count(&heap_map));
    for (uint32_t k = 1u; k <= 1000u; k++) {
        ASSERT_EQ((k & 1u) != 0u ? -(int32_t)k : (int32_t)k, eng_map_get(&heap_map, k));
    }
    eng_map_release(&heap_map);
    ASSERT_EQ(0u, eng_map_count(&heap_map));

    /* 2. World-allocator map inside engine runtime_region rolls back cleanly on checkpoint restore. */
    engine_fixture_t f;
    fixture_begin_document(&f);
    fixture_begin_edit(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    nmo_object_id_t e1 = nmo_engine_object_create(f.engine, NMO_CID_3DENTITY, "MapE1", false);
    nmo_object_id_t e2 = nmo_engine_object_create(f.engine, NMO_CID_3DENTITY, "MapE2", false);
    ASSERT_TRUE(e1 != 0u && e2 != 0u);
    int32_t idx1 = eng_map_get(&f.engine->entity_map, e1);
    int32_t idx2 = eng_map_get(&f.engine->entity_map, e2);
    ASSERT_TRUE(idx1 >= 0 && idx2 >= 0);

#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &cp));
    ASSERT_NOT_NULL(cp);

    nmo_engine_destroy_object(f.engine, e1);
    nmo_object_id_t e3 = nmo_engine_object_create(f.engine, NMO_CID_3DENTITY, "MapE3", false);
    ASSERT_NE(0u, e3);
    ASSERT_EQ(-1, eng_map_get(&f.engine->entity_map, e1));
    ASSERT_TRUE(eng_map_get(&f.engine->entity_map, e3) >= 0);

    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    ASSERT_EQ(idx1, eng_map_get(&f.engine->entity_map, e1));
    ASSERT_EQ(idx2, eng_map_get(&f.engine->entity_map, e2));
    ASSERT_EQ(-1, eng_map_get(&f.engine->entity_map, e3));
    nmo_engine_checkpoint_destroy(cp);
#endif
    fixture_end(&f);
}

#ifdef NMO_COW_ENABLED
#include "engine/nmo_engine_checkpoint_provider.h"
#include "engine/sdk/nmo_engine_mesh.h"
#include "../../src/engine/services/particles/particles_internal.h"
#include "engine/nmo_engine_render.h"

TEST(engine_runtime_opt, reject_incompatible_projection_before_filtering_dirty_slots)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_block(&f, GUID_NOP, "Nop");
    f.region_capacity = 8u * 1024u * 1024u;
    fixture_commit(&f, NULL);
    nmo_engine_t *e = f.engine;
    ASSERT_EQ(NMO_OK, nmo_engine_start(e, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
    uint32_t slot = (uint32_t)e->params.count;
    ASSERT_TRUE(eng_param_reserve(e, slot + 1));
    ASSERT_TRUE(NMO_ARRAY_RESERVE(eng_param_t, &e->params, slot + 1, e->world_allocator));
    eng_param_t *param = NMO_ARRAY_DATA(eng_param_t, &e->params) + slot;
    *param = (eng_param_t){.kind = ENG_PARAM_OUTPUT, .type = CKPGUID_INT};
    ++e->params.count;
    eng_param_bind(e, slot);
    ASSERT_EQ(NMO_OK, eng_param_write(e, param, &slot, sizeof(slot)));
    nmo_engine_checkpoint_t *root = NULL, *fallback = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_sector_root(e, 0, &root));
    nmo_engine_transfer_begin(e);
    ASSERT_NOT_NULL(e->param_delta);
    /* Projection would filter the noncanonical slot out of the delta. */
    ((unsigned char *)eng_param_slot_mut(e, slot))[13] = 0x35;
    ASSERT_EQ(1u, e->param_delta->count);
    const size_t before = nmo_memory_region_used(e->runtime_region);
    unsigned char *extra = nmo_alloc(nmo_memory_region_get_allocator(e->runtime_region), 65536, 16);
    ASSERT_NOT_NULL(extra);
    extra[0] = 37;
    ASSERT_TRUE(nmo_memory_region_used(e->runtime_region) > before);
    for (int i = 0; i < 2; ++i) {
        if (i) eng_bump_vm_epoch(e);
        nmo_engine_checkpoint_t *undo = root;
        nmo_engine_transfer_status_t status;
        nmo_engine_checkpoint_stats_t stats;
        size_t bytes = 0;
        ASSERT_NULL(nmo_engine_transfer_publish(e, root, 1, NULL, &bytes, &status, &stats, &undo));
        ASSERT_EQ(i ? NMO_ENGINE_TRANSFER_TOPOLOGY : NMO_ENGINE_TRANSFER_REGION_SIZE, status);
        ASSERT_NULL(undo);
        ASSERT_NOT_NULL(e->param_delta);
        ASSERT_EQ(1u, e->param_delta->count);
        ASSERT_EQ(37u, extra[0]);
    }
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_relative(e, root, &fallback));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
    ASSERT_EQ(before, nmo_memory_region_used(e->runtime_region));
    nmo_engine_transfer_t *packet = nmo_engine_transfer_publish(e, root, 1, NULL, &(size_t){0}, NULL,
                                                               &(nmo_engine_checkpoint_stats_t){0}, NULL);
    ASSERT_NOT_NULL(packet);
    nmo_engine_transfer_release(packet);
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, fallback));
    ASSERT_EQ(37u, extra[0]);
    ASSERT_EQ(0x35, ((const unsigned char *)eng_param_slot_ro(e, slot))[13]);
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
    nmo_engine_checkpoint_destroy(fallback);
    nmo_engine_checkpoint_destroy(root);
    fixture_end(&f);
}

TEST(engine_runtime_opt, dormant_mesh_and_emitter_activate_after_transfer)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t mesh = make_box_mesh(&f, "Box", -1, -1, -1, 1, 1, 1);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t a = fixture_block(&f, GUID_NOP, "First");
    nmo_object_id_t b = fixture_block(&f, GUID_NOP, "Second"), more[31];
    for (size_t i = 0; i < 31; ++i) more[i] = fixture_block(&f, GUID_NOP, "Dormant");
    f.region_capacity = 8u * 1024u * 1024u;
    fixture_commit(&f, NULL);
    nmo_engine_t *e = f.engine;
    if (!eng_particles_state(e)) ASSERT_EQ(NMO_OK, nmo_engine_particles_register(e));
    ASSERT_EQ(NMO_OK, nmo_engine_start(e, NMO_ENGINE_START_ALL));
    nmo_engine_block_t first = {e, eng_map_get(&e->node_map, a)};
    nmo_engine_block_t second = {e, eng_map_get(&e->node_map, b)};
    ASSERT_TRUE(first.node >= 0 && second.node >= 0);
    NMO_ARRAY_DATA(eng_node_t, &e->nodes)[first.node].owner = mesh;
    ASSERT_EQ(NMO_ENGINE_BR_OK, nmo_engine_mesh_reserve_target(&first, NMO_ENGINE_MSG_LOAD));
    ASSERT_NULL(eng_mesh_handle_find(e, mesh));
    ASSERT_TRUE(nmo_engine_block_prepare_particles(&first));
    const eng_particles_t *systems = eng_particles_state(e);
    ASSERT_EQ(1u, systems->emitters.count);
    nmo_engine_checkpoint_t *root = NULL, *child = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_sector_root(e, 0, &root));
    ASSERT_TRUE(nmo_engine_block_prepare_particles(&second));
    for (size_t i = 0; i < 31; ++i) {
        nmo_engine_block_t extra = {e, eng_map_get(&e->node_map, more[i])};
        ASSERT_TRUE(nmo_engine_block_prepare_particles(&extra));
    }
    eng_mesh_handle_t *handle = eng_mesh_handle(e, mesh);
    ASSERT_NOT_NULL(handle);
    uint32_t version = handle->version;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_relative(e, root, &child));
    size_t bytes;
    nmo_engine_transfer_t *packet = nmo_engine_transfer_capture(e, child, 9, NULL, &bytes);
    ASSERT_NOT_NULL(packet);
    nmo_engine_checkpoint_destroy(child);
    for (int i = 0; i < 2; ++i) {
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
        ASSERT_NULL(eng_mesh_handle_find(e, mesh));
        ASSERT_EQ(1u, systems->emitters.count);
        ASSERT_TRUE(nmo_engine_transfer_apply(e, root, 9, packet));
        ASSERT_EQ(33u, systems->emitters.count);
        ASSERT_TRUE(nmo_engine_block_prepare_particles(&second));
        ASSERT_EQ(33u, systems->emitters.count);
        ASSERT_NOT_NULL(eng_mesh_handle_find(e, mesh));
        ASSERT_EQ(version, eng_mesh_handle_find(e, mesh)->version);
        ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
    }
    nmo_engine_transfer_release(packet);
    nmo_engine_checkpoint_destroy(root);
    fixture_end(&f);
}

#include "../../src/engine/kernel/graph/graph_snapshot.h"

TEST(engine_runtime_opt, sparse_param_groups_survive_parent_release_and_reject_unmapped_writes)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    f.region_capacity = 8u * 1024u * 1024u;
    fixture_commit(&f, NULL);
    nmo_engine_t *e = f.engine;
    ASSERT_EQ(NMO_OK, nmo_engine_start(e, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
    const uint32_t first = (uint32_t)e->params.count;
    const uint32_t count = ENG_PARAM_GROUP + 7;
    ASSERT_TRUE(eng_param_reserve(e, first + count));
    ASSERT_TRUE(NMO_ARRAY_RESERVE(eng_param_t, &e->params, first + count, e->world_allocator));
    eng_param_t *params = NMO_ARRAY_DATA(eng_param_t, &e->params) + first;
    for (uint32_t i = 0; i < count; ++i) {
        params[i] = (eng_param_t){.kind = ENG_PARAM_OUTPUT, .type = CKPGUID_INT};
        ++e->params.count;
        eng_param_bind(e, first + i);
        ASSERT_EQ(NMO_OK, eng_param_write(e, &params[i], &i, sizeof(i)));
    }
    nmo_engine_checkpoint_t *root = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_sector_root(e, 0, &root));
    nmo_engine_transfer_begin(e);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t value = 1234 + i;
        ASSERT_EQ(NMO_OK, eng_param_write(e, &params[i], &value, sizeof(value)));
    }
    /* A private padding write must never be published, even mixed with
     * two pages of transferable values. Preserve it for local fallback. */
    ((unsigned char *)eng_param_slot_mut(e, first))[13] = 0x35;
    size_t bytes;
    nmo_engine_checkpoint_stats_t stats;
    nmo_engine_transfer_status_t status;
    ASSERT_NULL(nmo_engine_transfer_publish(e, root, 9, NULL, &bytes, &status, &stats, NULL));
    ASSERT_EQ(NMO_ENGINE_TRANSFER_UNMAPPED, status);
    ASSERT_EQ(0x35, ((const unsigned char *)eng_param_slot_ro(e, first))[13]);
    ASSERT_EQ(count - 1u, e->param_delta->count);
    ((unsigned char *)eng_param_slot_mut(e, first))[13] = 0;
    nmo_engine_transfer_t *child = nmo_engine_transfer_publish(e, root, 9, NULL, &bytes,
                                                               &status, &stats, NULL);
    ASSERT_NOT_NULL(child);
    const void *second = e->param_delta->pages[1];
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
    ASSERT_NULL(e->param_delta);
    ASSERT_FALSE(nmo_engine_transfer_apply(e, root, 10, child));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(e, root));
    ASSERT_TRUE(nmo_engine_transfer_apply(e, root, 9, child));
    nmo_engine_transfer_release(child);
    ASSERT_NOT_NULL(e->param_delta);
    ASSERT_TRUE(e->param_delta->pages[1] == second);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t value;
        memcpy(&value, eng_param_slot_ro(e, first + i), sizeof(value));
        ASSERT_EQ(1234 + i, value);
    }
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(e, root));
    nmo_engine_checkpoint_destroy(root);
    fixture_end(&f);
}

TEST(engine_runtime_opt, published_graph_pages_share_detach_and_materialize_before_undo)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t id = fixture_block(&f, GUID_NOP, "Nop");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, id, 0), 0);
    f.region_capacity = 8u * 1024u * 1024u;
    fixture_commit(&f, NULL);
    nmo_engine_t *e = f.engine;
    ASSERT_EQ(NMO_OK, nmo_engine_start(e, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
    const uint32_t idx = (uint32_t)e->params.count;
    ASSERT_TRUE(eng_param_reserve(e, idx + 1u));
    ASSERT_TRUE(NMO_ARRAY_RESERVE(eng_param_t, &e->params, idx + 1u, e->world_allocator));
    eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &e->params)[e->params.count++];
    *param = (eng_param_t){.kind = ENG_PARAM_OUTPUT, .type = CKPGUID_STRING};
    eng_param_bind(e, idx);
    ASSERT_EQ(NMO_OK, eng_param_write(e, param, "a", 2));
    const eng_param_h key = {idx};
    const uint32_t page = idx >> ENG_HOT_PAGE_SHIFT;
    void *tag_root = e->param_tags.pages[page];
    nmo_engine_checkpoint_t *root = NULL, *undo = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_sector_root(e, 0, &root));
    eng_paged_table_t *bits = &e->hot.node_active_bits;
    void *local = bits->pages[0];
    bool initial = eng_bit_get(bits, 0);
    int32_t delay = eng_link_delay(e, 0);
    nmo_engine_transfer_begin(e);
    /* An armed, untouched local page is not a refcounted allocation. */
    eng_graph_snapshot_t *graph = eng_graph_snapshot_capture(&e->hot, NULL);
    ASSERT_NOT_NULL(graph);
    eng_graph_snapshot_release(graph);
    ASSERT_TRUE(eng_bit_set(e, bits, 0, !initial));
    eng_set_link_delay(e, 0, delay ^ 1);
    ASSERT_EQ(NMO_OK, eng_param_write(e, param, "abcd", 5));
    void *tag_child = e->param_tags.pages[page];
    ASSERT_TRUE(tag_child != tag_root);
    void *published = bits->pages[0];
    ASSERT_TRUE(local != published);
    size_t bytes;
    nmo_engine_checkpoint_stats_t stats;
    nmo_engine_transfer_t *first = nmo_engine_transfer_publish(e, root, 8, NULL, &bytes,
                                                               NULL, &stats, NULL);
    ASSERT_NOT_NULL(first);
    ASSERT_NOT_NULL(e->param_delta);
    ASSERT_EQ(1u, e->param_delta->count);
    const void *value_child = e->param_delta->pages[0];
    const void *borrow = eng_param_slot_ro(e, idx);
    ASSERT_TRUE(bits->pages[0] == published);
    ASSERT_TRUE(eng_bit_set(e, bits, 0, initial));
    ASSERT_TRUE(bits->pages[0] != published);
    ASSERT_EQ(NMO_OK, eng_param_write(e, param, "ab", 3));
    ASSERT_TRUE(tag_child != e->param_tags.pages[page]);
    ASSERT_TRUE(value_child != e->param_delta->pages[0]);
    ASSERT_TRUE(!memcmp("abcd", borrow, 5));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
    ASSERT_EQ(2u, eng_param_size_tag(e, key));
    ASSERT_TRUE(nmo_engine_transfer_apply(e, root, 8, first));
    ASSERT_TRUE(tag_child == e->param_tags.pages[page]);
    ASSERT_NOT_NULL(e->param_delta);
    ASSERT_TRUE(value_child == e->param_delta->pages[0]);
    ASSERT_EQ(5u, eng_param_size_tag(e, key));
    ASSERT_TRUE(bits->pages[0] == published);
    ASSERT_EQ(!initial, eng_bit_get(bits, 0));
    ASSERT_EQ(delay ^ 1, eng_link_delay(e, 0));

    /* A descendant may retain the unchanged page after its parent dies. */
    nmo_engine_transfer_begin(e);
    eng_set_link_delay(e, 0, delay);
    nmo_engine_transfer_t *next = nmo_engine_transfer_publish(e, root, 8, NULL, &bytes,
                                                              NULL, &stats, &undo);
    ASSERT_NOT_NULL(next);
    ASSERT_NOT_NULL(undo);
    nmo_engine_transfer_release(first);
    ASSERT_FALSE(nmo_engine_checkpoint_matches(e, root));
    ASSERT_TRUE(bits->pages[0] == local);
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore_timed(e, root, undo, NULL));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(e, root));
    nmo_engine_checkpoint_destroy(undo);
    ASSERT_TRUE(nmo_engine_transfer_apply(e, root, 8, next));
    nmo_engine_transfer_release(next);
    ASSERT_TRUE(tag_child == e->param_tags.pages[page]);
    ASSERT_NOT_NULL(e->param_delta);
    ASSERT_TRUE(value_child == e->param_delta->pages[0]);
    ASSERT_EQ(5u, eng_param_size_tag(e, key));
    ASSERT_TRUE(!memcmp("abcd", eng_param_slot_ro(e, idx), 5));
    /* A write before begin detaches to local storage. Re-arming it
     * must not duplicate the imported page in the first-write list. */
    ASSERT_EQ(NMO_OK, eng_param_write(e, param, "a", 2));
    ASSERT_TRUE(tag_root == e->param_tags.pages[page]);
    nmo_engine_transfer_begin(e);
    ASSERT_EQ(NMO_OK, eng_param_write(e, param, "abc", 4));
    uint32_t touched;
    ASSERT_EQ(page, eng_page_view_indices(&e->param_tags, &touched)[0]);
    ASSERT_EQ(1u, touched);
    ASSERT_TRUE(bits->pages[0] == published);
    ASSERT_EQ(!initial, eng_bit_get(bits, 0));
    ASSERT_EQ(delay, eng_link_delay(e, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
    nmo_engine_checkpoint_destroy(root);
    fixture_end(&f);
}

TEST(engine_runtime_opt, indexed_transfer_checks_unmodeled_bytes_and_reuses_local_root)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    nmo_object_id_t material = fixture_create(&f, NMO_CID_MATERIAL, "Material");
    nmo_object_id_t lamp = fixture_create(&f, NMO_CID_TARGETLIGHT, "Lamp");
    nmo_object_id_t tex = fixture_create(&f, NMO_CID_TEXTURE, "Texture");
    fixture_begin_edit(&f);
    nmo_object_id_t id = fixture_block(&f, GUID_NOP, "Nop");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, id, 0), 0);
    f.region_capacity = 8u * 1024u * 1024u;
    fixture_commit(&f, NULL);
    nmo_engine_t *e = f.engine;
    ASSERT_EQ(NMO_OK, nmo_engine_start(e, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
    nmo_engine_block_t block = {e, eng_map_get(&e->node_map, id)};
    uint32_t *private = nmo_engine_block_state(&block, sizeof(*private));
    ASSERT_NOT_NULL(private);
    *private = 37;
    eng_paged_table_t *bits = &e->hot.node_active_bits;
    bool initial = eng_bit_get(bits, 0);
    void *local = bits->pages[0];
    nmo_engine_checkpoint_t *root = NULL, *child = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_sector_root(e, 0, &root));
    const nmo_color_t color = {0.125f, 0.25f, 0.75f, 0.5f};
    ASSERT_TRUE(nmo_engine_light_write(e, lamp, NMO_ENGINE_LIGHT_COLOR, &color, sizeof(color)));
    ASSERT_TRUE(nmo_engine_material_set_texture(e, material, tex));
    ASSERT_TRUE(nmo_engine_material_set_colors(e, material, &color, NULL));
    ASSERT_TRUE(eng_bit_set(e, bits, 0, !initial));
    (void)nmo_engine_block_random(&block);
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_relative(e, root, &child));
    size_t bytes = 0;
    nmo_engine_transfer_t *packet = nmo_engine_transfer_capture(e, child, 17, NULL, &bytes);
    ASSERT_NOT_NULL(packet);
    nmo_engine_transfer_status_t status;
    nmo_engine_checkpoint_stats_t projected;
    nmo_engine_checkpoint_t *undo = NULL;
    nmo_engine_transfer_t *direct = nmo_engine_transfer_publish(e, root, 17, NULL, &bytes,
                                                               &status, &projected, &undo);
    ASSERT_NOT_NULL(direct);
    ASSERT_EQ(NMO_ENGINE_TRANSFER_OK, status);
    ASSERT_EQ(0u, projected.engine_bytes);
    ASSERT_NOT_NULL(undo);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_checkpoint_restore(e, undo));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(e, child));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore_timed(e, root, undo, NULL));
    nmo_engine_checkpoint_destroy(undo);
    ASSERT_TRUE(nmo_engine_checkpoint_matches(e, root));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, child));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(e, child));
    nmo_engine_transfer_begin(e);
    ASSERT_TRUE(eng_bit_set(e, bits, 0, initial));
    *private = 38;
    ASSERT_FALSE(nmo_engine_checkpoint_matches(e, child));
    ASSERT_NULL(nmo_engine_transfer_capture(e, child, 17, NULL, &bytes));
    /* A rejected projection must still permit a full local fallback at
     * precisely the same boundary, including private bytes. */
    ASSERT_NULL(nmo_engine_transfer_publish(e, root, 17, NULL, &bytes, &status, &projected, NULL));
    ASSERT_EQ(NMO_ENGINE_TRANSFER_UNMAPPED, status);
    ASSERT_EQ(38u, *private);
    ASSERT_EQ(initial, eng_bit_get(bits, 0));
    nmo_engine_checkpoint_t *undeclared = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_relative(e, root, &undeclared));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(e, undeclared));
    ASSERT_NULL(nmo_engine_transfer_capture_saved_ex(e, undeclared, 17, NULL, &bytes, &status));
    ASSERT_EQ(NMO_ENGINE_TRANSFER_UNMAPPED, status);
    nmo_engine_checkpoint_destroy(undeclared);
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
    ASSERT_TRUE(nmo_engine_transfer_apply(e, root, 17, direct));
    nmo_engine_transfer_release(direct);
    ASSERT_TRUE(nmo_engine_checkpoint_matches(e, child));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
    *private = 39;
    ASSERT_FALSE(nmo_engine_transfer_apply(e, root, 17, packet));
    ASSERT_EQ(39u, *private);
    for (int i = 0; i < 2; ++i) {
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
        ASSERT_TRUE(nmo_engine_transfer_apply(e, root, 17, packet));
        nmo_engine_material_t restored;
        ASSERT_TRUE(nmo_engine_material(e, material, &restored));
        ASSERT_EQ(0, memcmp(restored.diffuse, &color, sizeof(color)));
        ASSERT_TRUE(bits->pages[0] != local && bits->page_shared[0]);
        ASSERT_EQ(!initial, eng_bit_get(bits, 0));
        ASSERT_FALSE(eng_bit_set(e, bits, 0, !initial));
        ASSERT_TRUE(bits->page_shared[0]);
        if (!i) {
            ASSERT_TRUE(eng_bit_set(e, bits, 0, initial));
            ASSERT_TRUE(bits->pages[0] == local && !bits->page_shared[0]);
            ASSERT_EQ(initial, eng_bit_get(bits, 0));
        } else {
            nmo_engine_transfer_release(packet);
            packet = NULL;
            ASSERT_TRUE(nmo_engine_checkpoint_matches(e, child));
            ASSERT_TRUE(bits->pages[0] == local && !bits->page_shared);
        }
        ASSERT_EQ(37u, *private);
    }
    nmo_engine_transfer_release(packet);
    nmo_engine_checkpoint_destroy(child);
    nmo_engine_checkpoint_destroy(root);
    fixture_end(&f);
}

TEST(engine_runtime_opt, transfer_rejects_wrong_root_and_undeclared_private_bytes)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t id = fixture_block(&f, GUID_NOP, "Nop");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, id, 0), 0);
    f.region_capacity = 8u * 1024u * 1024u;
    fixture_commit(&f, NULL);
    nmo_engine_t *e = f.engine;
    ASSERT_EQ(NMO_OK, nmo_engine_start(e, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
    nmo_engine_block_t block = {e, eng_map_get(&e->node_map, id)};
    uint32_t *data = nmo_engine_block_state(&block, sizeof(uint32_t));
    ASSERT_NOT_NULL(data);
    *data = 37;
    nmo_engine_checkpoint_t *root = NULL, *child = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(e, 0, &root));
    *data = 41;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_relative(e, root, &child));
    size_t bytes = 0;
    ASSERT_NULL(nmo_engine_transfer_capture(e, child, 9, NULL, &bytes));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(e, child));
    nmo_engine_checkpoint_destroy(child);
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
    ASSERT_EQ(37u, *data);
    (void)nmo_engine_block_random(&block);
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_relative(e, root, &child));
    nmo_engine_transfer_t *packet = nmo_engine_transfer_capture(e, child, 9, NULL, &bytes);
    ASSERT_NOT_NULL(packet);
    ASSERT_TRUE(bytes > 0);
    ASSERT_FALSE(nmo_engine_transfer_apply(e, root, 9, packet));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(e, child));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
    ASSERT_FALSE(nmo_engine_transfer_apply(e, root, 10, packet));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(e, root));
    ASSERT_TRUE(nmo_engine_transfer_apply(e, root, 9, packet));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(e, child));
    nmo_engine_transfer_release(packet);
    nmo_engine_checkpoint_destroy(child);
    nmo_engine_checkpoint_destroy(root);
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
    ASSERT_EQ(2u, nmo_engine_frame(e));
    fixture_end(&f);
}
#endif

TEST(engine_runtime_opt, overflow_and_block_handles_survive_writes_and_rollback)
{
    for (unsigned region = 0; region < 2; ++region) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        nmo_object_id_t id = fixture_block(&f, GUID_NOP, "Nop");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, id, 0), 0);
#ifdef NMO_HAS_CHECKPOINTS
        if (region) f.region_capacity = 8u * 1024u * 1024u;
#endif
        fixture_commit(&f, NULL);
        nmo_engine_t *e = f.engine;
        ASSERT_EQ(NMO_OK, nmo_engine_start(e, NMO_ENGINE_START_ALL));
        nmo_engine_block_t block = {e, eng_map_get(&e->node_map, id)};
        uint32_t *private_data = nmo_engine_block_state(&block, 48);
        ASSERT_NOT_NULL(private_data);
        *private_data = 19;
        uint32_t index = (uint32_t)e->params.count;
        ASSERT_TRUE(eng_param_reserve(e, index + 1u));
        ASSERT_TRUE(NMO_ARRAY_RESERVE(eng_param_t, &e->params, index + 1u, e->world_allocator));
        eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &e->params)[e->params.count++];
        *param = (eng_param_t){.kind = ENG_PARAM_OUTPUT};
        eng_param_bind(e, index);
        uint32_t words[16] = {7, 8, 9, 10, 11, 12, 13, 14};
        ASSERT_EQ(NMO_OK, eng_param_write(e, param, words, 32));
        ASSERT_NE(0u, param->value.payload);
        ASSERT_EQ(0, memcmp(eng_param_payload(e, param), words, 32));
#ifdef NMO_HAS_CHECKPOINTS
        nmo_engine_checkpoint_t *image = NULL;
        if (region) {
            ASSERT_EQ(0u, e->heap_payloads.count);
            ASSERT_EQ(0u, e->indirect_blobs.count);
            ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(e, 0u, &image));
        }
#endif
        *private_data = 77;
        ASSERT_EQ(NMO_OK, eng_param_write(e, param, words, 4));
        ASSERT_EQ(0u, param->value.payload);
        ASSERT_EQ(NMO_OK, eng_param_write(e, param, words, sizeof(words)));
        ASSERT_EQ(0, memcmp(eng_param_payload(e, param), words, sizeof(words)));
#ifdef NMO_HAS_CHECKPOINTS
        if (region) {
            ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, image));
            nmo_engine_checkpoint_destroy(image);
        }
#endif
        ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
        param = &NMO_ARRAY_DATA(eng_param_t, &e->params)[index];
        ASSERT_EQ(region ? 32u : sizeof(words), param->value.size);
        ASSERT_EQ(0, memcmp(eng_param_payload(e, param), words, param->value.size));
        ASSERT_EQ(region ? 19u : 77u, *(uint32_t *)nmo_engine_block_state(&block, 48));
        fixture_end(&f);
#ifndef NMO_HAS_CHECKPOINTS
        break;
#endif
    }
}

TEST(engine_runtime_opt, manager_handles_resolve_private_state_after_restore)
{
    static const eng_manager_desc_t desc = {.state_size = sizeof(uint32_t)};
    for (unsigned region = 0; region < 2; ++region) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        fixture_begin_edit(&f);
#ifdef NMO_HAS_CHECKPOINTS
        if (region) f.region_capacity = 8u * 1024u * 1024u;
#endif
        fixture_commit(&f, NULL);
        void *state = NULL;
        uint32_t slot = 0;
        ASSERT_EQ(NMO_OK, eng_add_manager_ex(f.engine, &desc, &state, &slot));
        ASSERT_NOT_NULL(state);
        ASSERT_NE(0u, slot);
        const nmo_array_t *managers = &f.engine->managers;
        eng_manager_state_h handle = NMO_ARRAY_DATA(eng_manager_t, managers)[managers->count - 1].state;
        ASSERT_EQ((uintptr_t)state - (uintptr_t)f.engine, f.engine->manager_states.offsets[slot]);
        ASSERT_TRUE(eng_manager_resolve(f.engine, handle) == state);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        *(uint32_t *)state = 37;
#ifdef NMO_HAS_CHECKPOINTS
        if (region) {
            ASSERT_EQ(0u, handle.value & ENG_MANAGER_INDIRECT);
            ASSERT_EQ(0u, f.engine->manager_states.indirect.count);
            nmo_engine_checkpoint_t *image = NULL;
            ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &image));
            *(uint32_t *)eng_manager_slot_state(f.engine, slot) = 59;
            ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, image));
            nmo_engine_checkpoint_destroy(image);
        } else
#endif
        {
            ASSERT_TRUE((handle.value & ENG_MANAGER_INDIRECT) != 0);
        }
        ASSERT_EQ(37u, *(uint32_t *)eng_manager_state(f.engine, &desc));
        ASSERT_EQ(37u, *(uint32_t *)eng_manager_slot_state(f.engine, slot));
        fixture_end(&f);
#ifndef NMO_HAS_CHECKPOINTS
        break;
#endif
    }
}

TEST(engine_runtime_opt, entity_slots_follow_column_growth_and_rollback)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    fixture_begin_edit(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_object_id_t id = nmo_engine_object_create(f.engine, NMO_CID_3DENTITY, "First", false);
    ASSERT_NE(0u, id);
    int32_t slot = eng_entity_index(f.engine, id);
    ASSERT_GE(slot, 0);
    const uint32_t version = f.engine->entity_layout_version;
    eng_entity_render_at(f.engine, slot)->frustum = ENG_FRUSTUM_INSIDE;
#ifdef NMO_HAS_CHECKPOINTS
    const eng_entity_slot_t saved = *eng_entity_slot(f.engine, (size_t)slot);
    ASSERT_NE(0u, saved.transform_offset);
    ASSERT_NE(0u, saved.render_offset);
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &cp));
#endif
    for (int i = 0; i < 128; ++i) {
        ASSERT_NE(0u, nmo_engine_object_create(f.engine, NMO_CID_3DENTITY, "Extra", false));
    }
    ASSERT_NE(version, f.engine->entity_layout_version);
    ASSERT_TRUE(eng_entity_at(f.engine, (size_t)slot) ==
                nmo_world_get(f.engine->world, id, f.engine->entity_cid));
    ASSERT_TRUE(eng_entity_render_at(f.engine, slot) ==
                nmo_world_get(f.engine->world, id, f.engine->entity_render_cid));
    ASSERT_EQ(ENG_FRUSTUM_INSIDE, eng_entity_render_const_at(f.engine, slot)->frustum);
#ifdef NMO_HAS_CHECKPOINTS
    eng_entity_render_at(f.engine, slot)->frustum = ENG_FRUSTUM_OUTSIDE;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    ASSERT_EQ(saved.transform_offset, eng_entity_slot(f.engine, (size_t)slot)->transform_offset);
    ASSERT_EQ(saved.render_offset, eng_entity_slot(f.engine, (size_t)slot)->render_offset);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(id, eng_entity_const_at(f.engine, slot)->id);
    ASSERT_EQ(ENG_FRUSTUM_INSIDE, eng_entity_render_const_at(f.engine, slot)->frustum);
    nmo_engine_checkpoint_destroy(cp);
#endif
    fixture_end(&f);
}

/* Per-frame executed_last_frame and last_frame_entities dirty lists with checkpoint rollback. */
TEST(engine_runtime_opt, executed_last_frame_and_last_frame_entities_rollback)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "ExecScript", &f.script_in);
    nmo_object_id_t mesh = make_box_mesh(&f, "LfBox", -1.0f, -1.0f, -1.0f, 1.0f, 1.0f, 1.0f);
    nmo_object_id_t ent = make_entity_with_mesh(&f, "LfEntity", mesh, 5.0f, 0.0f, 0.0f);
    ASSERT_TRUE(mesh != 0u && ent != 0u);

    fixture_begin_edit(&f);
    nmo_object_id_t blk = fixture_block(&f, GUID_NOP, "NopOnce");
    ASSERT_NE(0u, blk);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, blk, 0), 0);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    int32_t bnode = eng_map_get(&f.engine->node_map, blk);
    int32_t eidx = eng_entity_index(f.engine, ent);
    ASSERT_TRUE(bnode >= 0 && eidx >= 0);

    /* Enable CK_3DENTITY_UPDATELASTFRAME and register with eng_entity_note_last_frame. */
    eng_entity_at(f.engine, eidx)->entity_flags |= CK_3DENTITY_UPDATELASTFRAME;
    eng_entity_note_last_frame(f.engine, eidx);
    ASSERT_EQ(1u, f.engine->last_frame_entities.count);

    /* Frame 1: blk executes (CKBEHAVIOR_EXECUTEDLASTFRAME set), last_frame matrix saves x=5. */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_TRUE((eng_node_flags(f.engine, &NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[bnode]) & CKBEHAVIOR_EXECUTEDLASTFRAME) != 0u);
    eng_vector_t p12 = {12.0f, 0.0f, 0.0f};
    eng_entity_set_position(f.engine, eidx, &p12, -1, false);
    ASSERT_FLOAT_EQ(5.0f, eng_entity_last_frame_matrix(f.engine, eidx)->m[3][0], 1e-5f);

#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &cp));
    ASSERT_NOT_NULL(cp);

    /* Branch: clear UPDATELASTFRAME and step -> list compacts to 0 and EXECUTEDLASTFRAME clears. */
    eng_entity_at(f.engine, eidx)->entity_flags &= ~(uint32_t)CK_3DENTITY_UPDATELASTFRAME;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(0u, f.engine->last_frame_entities.count);
    ASSERT_FALSE(eng_entity_at(f.engine, eidx)->in_last_frame_list);
    ASSERT_EQ(0u, eng_node_flags(f.engine, &NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[bnode]) & CKBEHAVIOR_EXECUTEDLASTFRAME);

    /* Restore: tracking list, EXECUTEDLASTFRAME, and saved x=5 last-frame matrix all return. */
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    ASSERT_EQ(1u, f.engine->last_frame_entities.count);
    ASSERT_TRUE(eng_entity_at(f.engine, eidx)->in_last_frame_list);
    ASSERT_FLOAT_EQ(5.0f, eng_entity_last_frame_matrix(f.engine, eidx)->m[3][0], 1e-5f);
    ASSERT_TRUE((eng_node_flags(f.engine, &NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[bnode]) & CKBEHAVIOR_EXECUTEDLASTFRAME) != 0u);

    /* Frame 2 after restore: last_frame matrix updates to x=12, EXECUTEDLASTFRAME clears. */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_FLOAT_EQ(12.0f, eng_entity_last_frame_matrix(f.engine, eidx)->m[3][0], 1e-5f);
    ASSERT_EQ(0u, eng_node_flags(f.engine, &NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[bnode]) & CKBEHAVIOR_EXECUTEDLASTFRAME);
    nmo_engine_checkpoint_destroy(cp);
#endif
    fixture_end(&f);
}

/* Cached entity class_id and hidden mirroring, local_box class bitmask, and script_node fast path. */
TEST(engine_runtime_opt, entity_cached_state_hidden_and_script_node_fast_path)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "NodeScript", &f.script_in);
    nmo_object_id_t mesh = make_box_mesh(&f, "FastMesh", -2.0f, -3.0f, -4.0f, 2.0f, 3.0f, 4.0f);
    nmo_object_id_t ent = make_entity_with_mesh(&f, "FastEnt", mesh, 0.0f, 0.0f, 0.0f);
    ASSERT_TRUE(mesh != 0u && ent != 0u);

    fixture_begin_edit(&f);
    nmo_object_id_t blk = fixture_block(&f, GUID_NOP, "FastBlock");
    ASSERT_NE(0u, blk);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, blk, 0), 0);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    int32_t eidx = eng_entity_index(f.engine, ent);
    ASSERT_TRUE(eidx >= 0);
    const eng_entity_t *e = eng_entity_const_at(f.engine, eidx);
    ASSERT_EQ((nmo_class_id_t)NMO_CID_3DOBJECT, e->class_id);
    ASSERT_NOT_NULL(nmo_world_get(f.engine->world, e->id, NMO_CID_3DENTITY));
    ASSERT_FALSE(e->hidden);
    /* NMO_CID_3DOBJECT has no custom local_box kind; NMO_CID_SPRITE3D does. */
    ASSERT_EQ(0ull, f.engine->object_kind_local_box_classes & (1ull << NMO_CID_3DOBJECT));
    ASSERT_NE(0ull, f.engine->object_kind_local_box_classes & (1ull << NMO_CID_SPRITE3D));

    /* Hide mirrors into entity->hidden so eng_entity_local_box returns false while hidden. */
    eng_vector_t bmin, bmax;
    ASSERT_TRUE(eng_entity_local_box(f.engine, eidx, &bmin, &bmax));
    ASSERT_FLOAT_EQ(-2.0f, bmin.x, 1e-5f);
    eng_set_hidden(f.engine, ent, true);
    ASSERT_TRUE(eng_entity_const_at(f.engine, eidx)->hidden);
    ASSERT_FALSE(eng_entity_local_box(f.engine, eidx, &bmin, &bmax));
    eng_set_hidden(f.engine, ent, false);
    ASSERT_FALSE(eng_entity_const_at(f.engine, eidx)->hidden);
    ASSERT_TRUE(eng_entity_local_box(f.engine, eidx, &bmin, &bmax));
    ASSERT_FLOAT_EQ(4.0f, bmax.z, 1e-5f);

    /* nmo_engine_script_node direct index fast path matches building block & script metadata. */
    const nmo_script_node_t *snode = nmo_engine_script_node(f.engine, f.script_id);
    const nmo_script_node_t *bnode = nmo_engine_script_node(f.engine, blk);
    ASSERT_NOT_NULL(snode);
    ASSERT_NOT_NULL(bnode);
    ASSERT_EQ(NMO_SCRIPT_NODE_SCRIPT, snode->kind);
    ASSERT_EQ(NMO_SCRIPT_NODE_BUILDING_BLOCK, bnode->kind);
    ASSERT_NULL(nmo_engine_script_node(f.engine, 0u));

#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &cp));
    ASSERT_NOT_NULL(cp);
    eng_set_hidden(f.engine, ent, true);
    ASSERT_FALSE(eng_entity_local_box(f.engine, eidx, &bmin, &bmax));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    ASSERT_FALSE(eng_entity_const_at(f.engine, eidx)->hidden);
    ASSERT_TRUE(eng_entity_local_box(f.engine, eidx, &bmin, &bmax));
    ASSERT_FLOAT_EQ(4.0f, bmax.z, 1e-5f);
    ASSERT_EQ(bnode, nmo_engine_script_node(f.engine, blk));
    nmo_engine_checkpoint_destroy(cp);
#endif
    fixture_end(&f);
}

TEST(engine_runtime_opt, block_lookup_after_index_allocation_failure)
{
    fail_once_state_t fault = {.fail_at = 1};
    nmo_allocator_t allocator = fail_once_allocator(&fault);
    nmo_engine_t engine = {.host_allocator = &allocator};
    nmo_engine_block_desc_t desc = {.guid = GUID_CUSTOM_OPT_BLOCK, .function = custom_opt_block_fn};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(&engine, &desc));
    ASSERT_NULL(engine.block_map);
    desc.guid = GUID_NOP;
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(&engine, &desc));
    ASSERT_TRUE(nmo_engine_has_block(&engine, GUID_NOP));
    ASSERT_TRUE(nmo_engine_has_block(&engine, GUID_CUSTOM_OPT_BLOCK));
    desc.guid = GUID_CUSTOM_OPT_BLOCK;
    ASSERT_EQ(NMO_OK, nmo_engine_register_block_ex(&engine, &desc, NMO_ENGINE_BLOCK_CHECKPOINT_SAFE));
    ASSERT_EQ(2u, engine.blocks.count);
    ASSERT_EQ(1u, engine.unsafe_block_count);
    nmo_array_dispose(&engine.blocks);
}

TEST(engine_runtime_opt, script_node_after_created_module_rebuild)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    nmo_object_id_t owner = nmo_engine_object_create(f.engine, NMO_CID_3DENTITY, "Owner", false);
    ASSERT_NE(0u, owner);
    nmo_object_id_t first = eng_create_related_object_with_options(f.engine, owner, NMO_CID_BEHAVIOR, "First", false);
    nmo_object_id_t second = eng_create_related_object_with_options(f.engine, owner, NMO_CID_BEHAVIOR, "Second", false);
    ASSERT_NE(0u, first);
    ASSERT_NE(0u, second);
    const nmo_script_node_t *node = nmo_engine_script_node(f.engine, second);
    ASSERT_NOT_NULL(node);
    ASSERT_EQ(second, node->id);
    nmo_engine_destroy_object(f.engine, first);
    ASSERT_NE(0u, eng_create_related_object_with_options(f.engine, owner, NMO_CID_BEHAVIOR, "Third", false));
    node = nmo_engine_script_node(f.engine, second);
    ASSERT_NOT_NULL(node);
    ASSERT_EQ(second, node->id);
    fixture_end(&f);
}

TEST(engine, unique_entity_lookup_follows_renames_and_rejects_duplicates)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t a = fixture_create(&f, NMO_CID_3DOBJECT, "Twin");
    nmo_object_id_t b = fixture_create(&f, NMO_CID_3DOBJECT, "Twin");
    fixture_commit_bare(&f, NULL);
    ASSERT_TRUE(a && b && a != b);
    ASSERT_EQ(0u, nmo_engine_unique_entity_named(f.engine, "Twin"));
    ASSERT_EQ(NMO_OK, nmo_world_set_name(nmo_engine_world(f.engine), b, "Other"));
    ASSERT_EQ(a, nmo_engine_unique_entity_named(f.engine, "Twin"));
    ASSERT_EQ(b, nmo_engine_unique_entity_named(f.engine, "Other"));
    ASSERT_EQ(0u, nmo_engine_unique_entity_named(f.engine, "Missing"));
    fixture_end(&f);
}

#ifdef NMO_HAS_CHECKPOINTS
static void count_event(const nmo_engine_event_t *event, void *user)
{
    (void)event;
    ++*(unsigned *)user;
}

TEST(engine_runtime_opt, restore_execution_counter_and_trace_filter)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t block = fixture_block(&f, GUID_NOP, "Once");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 0);
    f.region_capacity = 8u * 1024u * 1024u;
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    unsigned events = 0;
    nmo_engine_set_trace(f.engine, count_event, &events);
    nmo_engine_set_trace_events(f.engine, UINT64_C(1) << NMO_ENGINE_EVENT_FRAME_END);
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &cp));
    nmo_engine_set_trace_events(f.engine, 0);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(0u, events);
    ASSERT_EQ(1u, nmo_engine_block_executions(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    ASSERT_EQ(0u, nmo_engine_block_executions(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, events);
    ASSERT_EQ(1u, nmo_engine_block_executions(f.engine));
    nmo_engine_checkpoint_destroy(cp);
    fixture_end(&f);
}
#endif

TEST(engine_runtime_opt, uniform_fill_repairs_a_changed_vertex_without_a_new_color_input)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t mesh = make_box_mesh(&f, "Box", -1, -1, -1, 1, 1, 1);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    uint32_t color = 0xff123456u;
    ASSERT_TRUE(eng_mesh_fill_colors(f.engine, mesh, color, NULL));
    eng_mesh_handle_t *copy = eng_mesh_handle_find(f.engine, mesh);
    ASSERT_NOT_NULL(copy);
    uint32_t version = copy->version;
    ASSERT_TRUE(eng_mesh_fill_colors(f.engine, mesh, color, NULL));
    ASSERT_EQ(version, copy->version);
    uint32_t *colors = eng_mesh_colors_mut(f.engine, copy);
    ASSERT_NOT_NULL(colors);
    colors[7] ^= 1u;
    ASSERT_TRUE(eng_mesh_fill_colors(f.engine, mesh, color, NULL));
    ASSERT_NE(version, copy->version);
    ASSERT_EQ(color, eng_mesh_state(f.engine, mesh)->vertex_colors[7]);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
#ifdef NMO_COW_ENABLED
    REGISTER_TEST(engine_runtime_opt, reject_incompatible_projection_before_filtering_dirty_slots);
    REGISTER_TEST(engine_runtime_opt, dormant_mesh_and_emitter_activate_after_transfer);
    REGISTER_TEST(engine_runtime_opt, sparse_param_groups_survive_parent_release_and_reject_unmapped_writes);
    REGISTER_TEST(engine_runtime_opt, published_graph_pages_share_detach_and_materialize_before_undo);
    REGISTER_TEST(engine_runtime_opt, indexed_transfer_checks_unmodeled_bytes_and_reuses_local_root);
    REGISTER_TEST(engine_runtime_opt, transfer_rejects_wrong_root_and_undeclared_private_bytes);
#endif
    REGISTER_TEST(engine_runtime_opt, overflow_and_block_handles_survive_writes_and_rollback);
    REGISTER_TEST(engine_runtime_opt, uniform_fill_repairs_a_changed_vertex_without_a_new_color_input);
    REGISTER_TEST(engine_runtime_opt, manager_handles_resolve_private_state_after_restore);
    REGISTER_TEST(engine_runtime_opt, entity_slots_follow_column_growth_and_rollback);
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_runtime_opt, restore_execution_counter_and_trace_filter);
#endif
    REGISTER_TEST(engine, unique_entity_lookup_follows_renames_and_rejects_duplicates);
    REGISTER_TEST(engine_runtime_opt, block_lookup_after_index_allocation_failure);
    REGISTER_TEST(engine_runtime_opt, script_node_after_created_module_rebuild);
    REGISTER_TEST(engine_runtime_opt, dynamic_objects_compaction_module_bsearch_and_rollback);
    REGISTER_TEST(engine_runtime_opt, mesh_local_box_cache_invalidation_and_rollback);
    REGISTER_TEST(engine_runtime_opt, collision_sync_dirty_tracking_moving_boxes_and_rollback);
    REGISTER_TEST(engine_runtime_opt, graph_retire_intrusive_links_delayed_and_rollback);
    REGISTER_TEST(engine_runtime_opt, scene_sorted_insert_and_block_registry_safety);
    REGISTER_TEST(engine_runtime_opt, eng_map_flat_table_churn_backward_shift_and_rollback);
    REGISTER_TEST(engine_runtime_opt, executed_last_frame_and_last_frame_entities_rollback);
    REGISTER_TEST(engine_runtime_opt, entity_cached_state_hidden_and_script_node_fast_path);
TEST_MAIN_END()
