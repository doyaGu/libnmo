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

/* Cached entity class_id/state_ptr/hidden mirroring, local_box class bitmask, and script_node fast path. */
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
    ASSERT_NOT_NULL(e->state_ptr);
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

typedef struct search_log {
    unsigned calls, redirects;
} search_log_t;

static int search_test_original(nmo_engine_block_t *block)
{
    search_log_t *log = nmo_engine_block_user_data(block);
    log->calls++;
    nmo_engine_block_activate_input(block, 0, false);
    return NMO_ENGINE_BR_OK;
}

static int search_test_flow(nmo_engine_block_t *block)
{
    search_log_t *log = nmo_engine_block_user_data(block);
    log->redirects++;
    nmo_engine_block_activate_input(block, 0, false);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static int search_replacement(nmo_engine_block_t *block)
{
    return search_test_original(block);
}

static int search_load_rebind(nmo_engine_block_t *block, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD) nmo_engine_block_set_function(block, search_replacement);
    return NMO_ENGINE_BR_OK;
}

static int search_test_rebind(nmo_engine_block_t *block, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_EDITED) nmo_engine_block_set_function(block, search_replacement);
    return NMO_ENGINE_BR_OK;
}

static void check_search_leaf(bool replace_at_load)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t id = fixture_block(&f, GUID_NOP, "Overlay");
    ASSERT_TRUE(id != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, id, 0), 0);
    fixture_commit_bare(&f, NULL);
    search_log_t log = {0};
    const nmo_engine_block_desc_t desc = {
        .guid = GUID_NOP, .name = "Overlay", .function = search_test_original,
        .callback = replace_at_load ? search_load_rebind : search_test_rebind, .user_data = &log,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_register_search_leaf(f.engine, GUID_NOP,
              search_test_original, search_test_flow));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, nmo_engine_block_executions(f.engine));
    if (!replace_at_load) {
        ASSERT_EQ(1u, log.redirects);
        ASSERT_EQ(0u, log.calls);
        ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_edited(f.engine, id, NULL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    }
    ASSERT_EQ(replace_at_load ? 0u : 1u, log.redirects);
    ASSERT_EQ(1u, log.calls);
    fixture_end(&f);
}

TEST(engine, search_leaf_rechecks_the_live_function)
{
    check_search_leaf(true);
    check_search_leaf(false);
}

TEST(engine_runtime_opt, hot_parameter_transitions_and_function_contract)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t counter = fixture_block(&f, NMO_GUID(0x998f000f, 0xf000f899), "Counter");
    nmo_object_id_t out = BLOCK_POUT(&f, counter, 0);
    fixture_input_int(&f, BLOCK_PIN(&f, counter, 0), 3);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    fixture_link(&f, f.script_in, BLOCK_IN(&f, counter, 0), 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_t *e = f.engine;
    eng_param_h h = {(uint32_t)eng_map_get(&e->param_map, out)};
    ASSERT_TRUE(h.idx < e->params.count);
    eng_param_t *p = &NMO_ARRAY_DATA(eng_param_t, &e->params)[h.idx];
    ASSERT_TRUE(eng_param_resize(e, p, 4));
    eng_param_store_u32_fast(e, h, 0x12345678u);
    ASSERT_EQ(4u, eng_param_size_tag(e, h));
    ASSERT_EQ(0u, (uintptr_t)eng_param_value_ro(e, h, NULL) % 16u);
    uint64_t epoch = e->vm_host->vm_epoch;
    /* SetValue with no explicit size may borrow the very slot it replaces. */
    ASSERT_EQ(NMO_OK, eng_param_write(e, p, eng_param_value_ro(e, h, NULL), 0));
    ASSERT_EQ(0x12345678u, eng_param_load_u32_fast(e, h));
    ASSERT_EQ(epoch, e->vm_host->vm_epoch);
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(e, 0, &cp));
#endif
    ASSERT_TRUE(eng_param_resize(e, p, 17));
    ASSERT_TRUE(e->vm_host->vm_epoch > epoch);
    ASSERT_EQ(ENG_PARAM_TAG_OVERFLOW, eng_param_size_tag(e, h));
    ASSERT_EQ(0, ((uint8_t *)eng_param_value_mut(e, h, NULL))[16]);
    ASSERT_TRUE(eng_param_resize(e, p, 16));
    ASSERT_EQ(16u, eng_param_size_tag(e, h));
    ASSERT_EQ(0x12345678u, eng_param_load_u32_fast(e, h));
    ASSERT_TRUE(eng_param_resize(e, p, 0));
    ASSERT_NULL(eng_param_value_ro(e, h, NULL));
    ASSERT_EQ(0u, eng_param_size_tag(e, h));
    int32_t index = eng_map_get(&e->node_map, counter);
    nmo_engine_block_t block = {.engine = e, .node = index};
    eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &e->nodes)[index];
    nmo_engine_block_set_function_intrinsic(&block, search_replacement, NMO_ENGINE_BLOCK_NO_REENTRY,
                                            NMO_ENGINE_INTRINSIC_NOP);
    ASSERT_EQ(NMO_ENGINE_BLOCK_NO_REENTRY, node->caps);
    ASSERT_EQ(NMO_ENGINE_INTRINSIC_NOP, node->intrinsic);
    nmo_engine_block_set_function(&block, search_replacement);
    ASSERT_EQ(0u, node->caps);
    ASSERT_EQ(NMO_ENGINE_INTRINSIC_NONE, node->intrinsic);
#ifdef NMO_HAS_CHECKPOINTS
    epoch = e->vm_host->vm_epoch;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, cp));
    ASSERT_TRUE(e->vm_host->vm_epoch > epoch);
    ASSERT_EQ(4u, eng_param_size_tag(e, h));
    ASSERT_EQ(0x12345678u, eng_param_load_u32_fast(e, h));
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
    ASSERT_EQ(1u, runs(&f, counter));
    nmo_engine_checkpoint_destroy(cp);
#endif
    fixture_end(&f);
}

static int grow_behavior_rows(nmo_engine_block_t *b)
{
    uint32_t *calls = nmo_engine_block_user_data(b);
    nmo_engine_block_activate_input(b, 0, false);
    if ((*calls)++ == 0) {
        /* Relocate the sparse slice while the manager is walking its owner. */
        for (unsigned i = 0; i < 64; ++i) {
            nmo_object_id_t id = nmo_engine_object_create(b->engine, NMO_CID_3DENTITY, "Extra", true);
            if (!id || !eng_beobject_ensure(b->engine, id)) return NMO_ENGINE_BR_GENERICERROR;
        }
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

TEST(engine_runtime_opt, scheduler_refreshes_rows_after_a_callback)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t block = fixture_block(&f, GUID_NOP, "Grow");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 0);
    fixture_commit_bare(&f, NULL);
    uint32_t calls = 0;
    const nmo_engine_block_desc_t desc = {
        .guid = GUID_NOP, .name = "Grow", .function = grow_behavior_rows, .user_data = &calls,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    uint32_t generation = f.engine->beobject_generation;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_TRUE(f.engine->beobject_generation >= generation + 64u);
    ASSERT_EQ(1u, calls);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(2u, calls);
    fixture_end(&f);
}

static int hide_successor(nmo_engine_block_t *b)
{
    nmo_object_id_t *target = nmo_engine_block_user_data(b);
    nmo_engine_block_activate_input(b, 0, false);
    nmo_engine_block_activate_output(b, 0, true);
    if (*target && nmo_world_set_hidden(b->engine->world, *target, true) != NMO_OK)
        return NMO_ENGINE_BR_GENERICERROR;
    return NMO_ENGINE_BR_OK;
}

TEST(engine_runtime_opt, vm_child_visibility_changes_during_host_call)
{
    engine_fixture_t f;
    fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    nmo_object_id_t first = fixture_block(&f, GUID_NOP, "First");
    nmo_object_id_t next = fixture_block(&f, GUID_NOP, "Next");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, first, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, first, 0), BLOCK_IN(&f, next, 0), 0);
    fixture_commit_bare(&f, NULL);
    nmo_object_id_t target = next;
    const nmo_engine_block_desc_t desc = {
        .guid = GUID_NOP, .name = "Hide", .function = hide_successor, .user_data = &target,
    };
    nmo_engine_t *e = f.engine;
    ASSERT_EQ(NMO_OK, nmo_engine_register_block_ex(e, &desc, NMO_ENGINE_BLOCK_CHECKPOINT_SAFE));
    ASSERT_EQ(NMO_OK, nmo_engine_start(e, NMO_ENGINE_START_ALL));
    uint64_t version = e->world->visibility_version;
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(e, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &cp));
#endif
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16));
    ASSERT_TRUE(e->vm_host->osr_exits > 0);
    ASSERT_TRUE(e->world->visibility_version > version);
    ASSERT_EQ(1u, nmo_engine_block_executions(e));
    ASSERT_FALSE(nmo_world_has(e->world, next));
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, cp));
    ASSERT_EQ(version, e->world->visibility_version);
    target = 0;
    ASSERT_TRUE(nmo_world_has(e->world, next));
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16));
    ASSERT_EQ(2u, nmo_engine_block_executions(e));
    nmo_engine_checkpoint_destroy(cp);
#endif
    fixture_end(&f);
}

typedef struct queue_observation {
    nmo_object_id_t trigger;
    uint32_t used;
    nmo_object_id_t rows[8][7];
} queue_observation_t;

static int observe_ready_queue(nmo_engine_block_t *b)
{
    queue_observation_t *log = nmo_engine_block_user_data(b);
    nmo_engine_t *e = b->engine;
    const eng_node_t *nodes = e->nodes.data;
    const eng_node_t *graph = &nodes[nodes[b->node].parent];
    if (log->used >= 8 || graph->stack_count > 5 || eng_node_in_stack(e, b->node))
        return NMO_ENGINE_BR_GENERICERROR;
    nmo_object_id_t *row = log->rows[log->used++];
    row[0] = nodes[b->node].id;
    row[1] = graph->stack_count;
    for (uint32_t i = 0; i < graph->stack_count; ++i) {
        int32_t index = *eng_index(e, graph->first_stack + i);
        if (!eng_node_in_stack(e, index)) return NMO_ENGINE_BR_GENERICERROR;
        row[i + 2] = nodes[index].id;
    }
    nmo_engine_block_activate_input(b, 0, false);
    if (log->used <= 3) return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    if (row[0] == log->trigger) nmo_engine_block_activate_output(b, 0, true);
    return NMO_ENGINE_BR_OK;
}

TEST(engine_runtime_opt, vm_ready_prefix_tracks_pops_and_equal_priority_insertions)
{
    queue_observation_t logs[2] = {0};
    for (unsigned i = 0; i < 2; ++i) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t ids[5];
        for (int j = 0; j < 5; ++j) ids[j] = fixture_block(&f, GUID_NOP, "Observe");
        for (int j = 0; j < 3; ++j) fixture_link(&f, f.script_in, BLOCK_IN(&f, ids[j], 0), 0);
        for (int j = 3; j < 5; ++j)
            fixture_link(&f, BLOCK_OUT(&f, ids[1], 0), BLOCK_IN(&f, ids[j], 0), 0);
        logs[i].trigger = ids[1];
        nmo_engine_options_t options = nmo_engine_options_default();
        if (i) options.exec_flags |= NMO_ENGINE_EXEC_DISABLE_VM;
        fixture_commit_bare(&f, &options);
        const nmo_engine_block_desc_t desc = {
            .guid = GUID_NOP, .name = "Observe", .function = observe_ready_queue, .user_data = &logs[i],
        };
        ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_EQ(3u, logs[i].used);
        /* No entry pulses. The second caller inserts two new siblings
           ahead of the last surviving member of the original stack. */
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_EQ(8u, logs[i].used);
        ASSERT_EQ(ids[4], logs[i].rows[5][0]);
        ASSERT_EQ(ids[3], logs[i].rows[5][3]);
        ASSERT_EQ(ids[2], logs[i].rows[5][2]);
        if (!i) ASSERT_TRUE(f.engine->vm_host->graphs >= 2);
        fixture_end(&f);
    }
    ASSERT_EQ(0, memcmp(logs[0].rows, logs[1].rows, sizeof(logs[0].rows)));
}

/* Test-only call counters distinguish a cache hit from recomputation. */
static unsigned decode_count;
static uint32_t decoded_words[2];

static void decode_words(nmo_engine_block_t *b, void *data)
{
    ++decode_count;
    uint32_t *words = data;
    words[0] = words[1] = 0;
    nmo_engine_block_get_input_value(b, 1, words, 4);
    nmo_engine_block_get_local_value(b, 0, words + 1, 4);
}

static unsigned resumed_decodes;

static int decode_block(nmo_engine_block_t *b)
{
    if (nmo_engine_block_resume_parameters(b, 2, 1, decode_words, decoded_words, sizeof(decoded_words))) {
        ++resumed_decodes;
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    nmo_engine_block_activate_input(b, 0, false);
    nmo_engine_block_decode_parameters(b, 2, 1, decode_words, decoded_words, sizeof(decoded_words));
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

TEST(engine_runtime_opt, decoder_reuses_unconnected_defaults_until_rebinding)
{
    engine_fixture_t f;
    fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    nmo_object_id_t id = fixture_block(&f, GUID_NOP, "Optional input"), local, pin;
    fixture_link(&f, f.script_in, BLOCK_IN(&f, id, 0), 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Setting", &local));
    for (int i = 0; i < 2; ++i)
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, id, NMO_SCRIPT_EDIT_PARAM_IN,
                                                        CKPGUID_INT, "Optional", &pin));
    fixture_commit_bare(&f, NULL);
    const nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Decode", .function = decode_block};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block_ex(f.engine, &desc, NMO_ENGINE_BLOCK_CHECKPOINT_SAFE));
    uint32_t value = 17;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local, &value, sizeof(value)));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    resumed_decodes = decode_count = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, decode_count);
    ASSERT_EQ(1u, resumed_decodes);
    ASSERT_EQ(0u, decoded_words[0]);
    ASSERT_EQ(value, decoded_words[1]);
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0, &cp));
#endif
    value = 23;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local, &value, sizeof(value)));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(2u, decode_count);
    ASSERT_EQ(0u, decoded_words[0]);
    ASSERT_EQ(value, decoded_words[1]);

    /* Simulate a topology edit that connects the optional pin. */
    eng_param_t *params = NMO_ARRAY_DATA(eng_param_t, &f.engine->params);
    int32_t input = eng_map_get(&f.engine->param_map, pin);
    int32_t source = eng_map_get(&f.engine->param_map, local);
    ASSERT_TRUE(input >= 0 && source >= 0);
    params[input].source = source;
    eng_bump_vm_epoch(f.engine);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(value, decoded_words[0]);
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(0u, decoded_words[0]);
    ASSERT_EQ(17u, decoded_words[1]);
    nmo_engine_checkpoint_destroy(cp);
#endif
    fixture_end(&f);
}

TEST(engine_runtime_opt, parameter_dependencies_track_shared_writes_locals_and_restore)
{
    engine_fixture_t f;
    fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    nmo_object_id_t id = fixture_block(&f, GUID_NOP, "Decode"), src, local;
    fixture_link(&f, f.script_in, BLOCK_IN(&f, id, 0), 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Source", &src));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Setting", &local));
    for (int i = 0; i < 2; ++i) {
        nmo_object_id_t pin;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, id, NMO_SCRIPT_EDIT_PARAM_IN,
                                                        CKPGUID_INT, "Input", &pin));
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, src, pin));
    }
    fixture_commit_bare(&f, NULL);
    const nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Decode", .function = decode_block};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block_ex(f.engine, &desc, NMO_ENGINE_BLOCK_CHECKPOINT_SAFE));
    uint32_t value = 0x80000000u;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, src, &value, 4));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local, &value, 4));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    resumed_decodes = decode_count = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, resumed_decodes);
    ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f.engine, BLOCK_IN(&f, id, 0), true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, resumed_decodes);
    ASSERT_EQ(1u, decode_count);
    ASSERT_EQ(value, decoded_words[0]);
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0, &cp));
#endif
    nmo_engine_block_t b = {.engine = f.engine, .node = eng_map_get(&f.engine->node_map, id)};
    ASSERT_FALSE(nmo_engine_block_try_decode_parameters(&b, 2, 1, decode_words, decoded_words, sizeof(decoded_words)));
    ASSERT_EQ(1u, decode_count);
    value = 0x7fc01234u;
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_input_source_value(&b, 0, &value, 4));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(value, decoded_words[0]);
    ASSERT_EQ(0x80000000u, decoded_words[1]);
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&b, 0, &value, 4));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(value, decoded_words[1]);
    unsigned before = decode_count;
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&b, 0, &value, 4));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(before, decode_count);
    uint32_t wide[5] = {17};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, src, wide, sizeof(wide)));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(17u, decoded_words[0]);
    unsigned calls = decode_count;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(calls + 1, decode_count);
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, cp));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(0x80000000u, decoded_words[0]);
    ASSERT_EQ(0x80000000u, decoded_words[1]);
    nmo_engine_checkpoint_destroy(cp);
#endif
    fixture_end(&f);
}

TEST(engine_runtime_opt, decoder_invalidates_only_readers_of_the_written_slot)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t src[2], id[3];
    for (int i = 0; i < 2; ++i)
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                        CKPGUID_INT, "Source", src + i));
    for (int i = 0; i < 3; ++i) {
        id[i] = fixture_block(&f, GUID_NOP, "Reader");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, id[i], 0), 0);
        nmo_object_id_t local;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, id[i], NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                        CKPGUID_INT, "Setting", &local));
        for (int j = 0; j < 2; ++j) {
            nmo_object_id_t pin;
            ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, id[i], NMO_SCRIPT_EDIT_PARAM_IN,
                                                            CKPGUID_INT, "Pin", &pin));
            ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, src[i / 2], pin));
        }
    }
    fixture_commit_bare(&f, NULL);
    const nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Reader", .function = decode_block};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    uint32_t value = 1;
    for (int i = 0; i < 2; ++i)
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, src[i], &value, 4));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    decode_count = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(3u, decode_count);
    nmo_engine_block_t alias = {.engine = f.engine, .node = eng_map_get(&f.engine->node_map, id[0])};
    value = 2;
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_input_source_value(&alias, 0, &value, 4));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(5u, decode_count);
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, src[1], &value, 4));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(6u, decode_count);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(6u, decode_count);
    fixture_end(&f);
}

static int listener_probe(nmo_engine_block_t *b)
{
    ++*(unsigned *)nmo_engine_block_user_data(b);
    if (!nmo_engine_block_state(b, sizeof(int32_t))) return NMO_ENGINE_BR_GENERICERROR;
    nmo_engine_block_activate_input(b, 0, false);
    nmo_engine_block_activate_input(b, 1, false);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

TEST(engine_runtime_opt, listener_group_requires_state_and_wakes_on_pending_output)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t id = fixture_block(&f, GUID_NOP, "Listener"), extra;
    fixture_link(&f, f.script_in, BLOCK_IN(&f, id, 0), 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f.tx, id, NMO_SCRIPT_EDIT_IO_INPUT, "Stop", &extra));
    fixture_commit_bare(&f, NULL);
    unsigned calls = 0;
    const nmo_engine_block_desc_t desc = {
        .guid = GUID_NOP, .name = "Listener", .function = listener_probe, .user_data = &calls,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block_intrinsic(f.engine, &desc, 0, NMO_ENGINE_INTRINSIC_LISTENER));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_block_t b = {.engine = f.engine, .node = eng_map_get(&f.engine->node_map, id)};
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, calls);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, calls);
    nmo_engine_block_activate_output(&b, 0, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(2u, calls);
    ASSERT_FALSE(nmo_engine_block_is_output_active(&b, 0));
    nmo_engine_block_activate_input(&b, 1, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(3u, calls);
    nmo_engine_block_set_function(&b, listener_probe);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(4u, calls);
    fixture_end(&f);
}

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

typedef struct nested_probe {
    nmo_object_id_t trigger;
    unsigned calls, visits;
    bool fused;
} nested_probe_t;

static int visit_nested(nmo_engine_block_t *b)
{
    nested_probe_t *probe = nmo_engine_block_user_data(b);
    ++probe->calls;
    if (nmo_engine_block_id(b) == probe->trigger && ++probe->visits == 2) {
        eng_vm_host_t *h = b->engine->vm_host;
        const eng_node_t *n = &NMO_ARRAY_DATA(eng_node_t, &b->engine->nodes)[b->node];
        if (h && h->vm_regs.sp) {
            eng_vm_plan_t *sub = h->vm_cache[n->parent].plan;
            probe->fused = sub && sub->running && sub->frame.caller && sub->frame.caller->caller;
        }
        /* Invalidate all three running plans after the innermost call. */
        nmo_engine_block_set_function(b, visit_nested);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

TEST(engine_runtime_opt, nested_static_regions_resume_each_parent_once_on_invalidation)
{
    engine_fixture_t pair[2];
    nested_probe_t probes[2] = {0};
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = pair + i;
        fixture_begin(f);
        nmo_object_id_t ids[5];
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_graph(f->tx, f->script_id, "Outer", ids));
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_graph(f->tx, ids[0], "Inner", ids + 1));
        probes[i].trigger = ids[2] = fixture_block_in(f, ids[1], GUID_NOP, "Trigger");
        ids[3] = fixture_block_in(f, ids[0], GUID_NOP, "Outer sibling");
        ids[4] = fixture_block(f, GUID_NOP, "Root sibling");
        nmo_engine_options_t options = nmo_engine_options_default();
        options.exec_flags = NMO_ENGINE_EXEC_VERIFY_VM | (i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
        fixture_commit_bare(f, &options);
        const nmo_engine_block_desc_t desc = {
            .guid = GUID_NOP, .name = "Visit", .function = visit_nested, .user_data = probes + i,
        };
        ASSERT_EQ(NMO_OK, nmo_engine_register_block(f->engine, &desc));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f->engine, NMO_ENGINE_START_ALL));
        for (int j = 0; j < 5; ++j)
            eng_set_node_active(f->engine, eng_map_get(&f->engine->node_map, ids[j]), true);
    }
    for (unsigned t = 1; t <= 4; ++t) {
        nmo_engine_vm_frame_t frames[2];
        for (int i = 0; i < 2; ++i) {
            nmo_engine_t *e = pair[i].engine;
            ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16));
            ASSERT_EQ(3u * t, probes[i].calls);
            ASSERT_TRUE(nmo_engine_vm_frame(e, &frames[i]));
            ASSERT_EQ(0u, e->vm_host->vm_regs.sp);
        }
        ASSERT_EQ(frames[0].size, frames[1].size);
        ASSERT_EQ(0, memcmp(frames[0].bytes, frames[1].bytes, frames[0].size));
    }
    ASSERT_TRUE(probes[0].fused);
    ASSERT_FALSE(probes[1].fused);
    fixture_end(pair);
    fixture_end(pair + 1);
}

static void compare_scalar_exit(bool shared)
{
    engine_fixture_t pair[2];
    nmo_object_id_t graph, output, producer, use;
    for (int i = 0; i < 2; ++i) {
        engine_fixture_t *f = pair + i;
        fixture_begin(f);
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_graph(f->tx, f->script_id, "Producer", &graph));
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f->tx, graph, NMO_SCRIPT_EDIT_IO_OUTPUT, "Out", &output));
        producer = fixture_block_in(f, graph, NMO_GUID(0x47dc3232, 0x64bf203a), "Delta");
        use = fixture_block(f, NMO_GUID(0x15151652, 0xaeefffd5), "Use");
        fixture_link_in(f, graph, BLOCK_OUT(f, producer, 0), output, 0);
        fixture_link(f, output, BLOCK_IN(f, use, 0), 0);
        if (shared) {
            ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f->tx, BLOCK_POUT(f, producer, 0),
                                                                BLOCK_PIN(f, use, 0)));
        } else {
            fixture_input_int(f, BLOCK_PIN(f, use, 0), 73);
        }
        nmo_engine_options_t options = nmo_engine_options_default();
        options.exec_flags = NMO_ENGINE_EXEC_VERIFY_VM | (i ? NMO_ENGINE_EXEC_DISABLE_VM : 0);
        fixture_commit(f, &options);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f->engine, NMO_ENGINE_START_ALL));
    }
    for (int t = 0; t < 3; ++t) {
        nmo_engine_vm_frame_t frames[2];
        for (int i = 0; i < 2; ++i) {
            nmo_engine_t *e = pair[i].engine;
            eng_set_node_active(e, eng_map_get(&e->node_map, pair[i].script_id), true);
            eng_set_node_active(e, eng_map_get(&e->node_map, graph), true);
            eng_set_node_active(e, eng_map_get(&e->node_map, producer), true);
            ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16 + t));
            ASSERT_TRUE(nmo_engine_vm_frame(e, &frames[i]));
        }
        ASSERT_EQ(frames[0].size, frames[1].size);
        ASSERT_EQ(0, memcmp(frames[0].bytes, frames[1].bytes, frames[0].size));
    }
#ifdef NMO_VM_GRAPH_SSA
    ASSERT_EQ(shared, pair[0].engine->vm_host->forwarded > 0);
#endif
    fixture_end(pair);
    fixture_end(pair + 1);
}

TEST(engine_runtime_opt, nested_scalar_exit_forwards_only_the_matching_slot)
{
    compare_scalar_exit(true);
    compare_scalar_exit(false);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_runtime_opt, nested_scalar_exit_forwards_only_the_matching_slot);
    REGISTER_TEST(engine_runtime_opt, nested_static_regions_resume_each_parent_once_on_invalidation);
    REGISTER_TEST(engine_runtime_opt, decoder_invalidates_only_readers_of_the_written_slot);
    REGISTER_TEST(engine_runtime_opt, decoder_reuses_unconnected_defaults_until_rebinding);
    REGISTER_TEST(engine_runtime_opt, parameter_dependencies_track_shared_writes_locals_and_restore);
    REGISTER_TEST(engine_runtime_opt, listener_group_requires_state_and_wakes_on_pending_output);
    REGISTER_TEST(engine_runtime_opt, uniform_fill_repairs_a_changed_vertex_without_a_new_color_input);
    REGISTER_TEST(engine_runtime_opt, vm_ready_prefix_tracks_pops_and_equal_priority_insertions);
    REGISTER_TEST(engine_runtime_opt, scheduler_refreshes_rows_after_a_callback);
    REGISTER_TEST(engine_runtime_opt, vm_child_visibility_changes_during_host_call);
    REGISTER_TEST(engine_runtime_opt, hot_parameter_transitions_and_function_contract);
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_runtime_opt, restore_execution_counter_and_trace_filter);
#endif
    REGISTER_TEST(engine, unique_entity_lookup_follows_renames_and_rejects_duplicates);
    REGISTER_TEST(engine, search_leaf_rechecks_the_live_function);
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
