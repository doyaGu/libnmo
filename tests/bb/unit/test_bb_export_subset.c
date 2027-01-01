/**
 * @file test_engine_export_subset.c
 * @brief M5 tests for subset export (include_ids) and Virtools CK_DEPENDENCIES_SAVE
 *        dependency closure modes (DEFAULT, NONE, FULL, CUSTOM), dynamic boundaries,
 *        argument validation, and strict read-only checkpoint safety.
 */

#include "bb_fixture.h"

#include "document/nmo_document_load.h"
#include "document/nmo_document_objects.h"
#include "document/nmo_document_save.h"
#include "object/nmo_object_edit.h"
#include "engine/nmo_engine_export.h"
#include "engine/sdk/nmo_engine_camera.h"
#include "engine/sdk/nmo_engine_curve.h"
#include "engine/sdk/nmo_engine_light.h"
#include "engine/sdk/nmo_engine_material.h"
#include "engine/sdk/nmo_engine_object.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "engine/sdk/nmo_engine_scene.h"
#include "object/builtin/nmo_2dentity_schemas.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_grid_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_layer_schemas.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_light_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "object/builtin/nmo_sprite3d_schemas.h"
#include "object/builtin/nmo_targetcamera_schemas.h"
#include "object/builtin/nmo_targetlight_schemas.h"
#include "object/builtin/nmo_texture_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_statesave_ids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef NMO_HAS_CHECKPOINTS
static void init_entity_identity(engine_fixture_t *f, nmo_object_id_t id, float x, float y, float z)
{
    nmo_3dentity_state_t *st = (nmo_3dentity_state_t *)fixture_state(f, id);
    ASSERT_NOT_NULL(st);
    memset(st->world_matrix, 0, sizeof(st->world_matrix));
    st->world_matrix[0] = 1.0f;
    st->world_matrix[5] = 1.0f;
    st->world_matrix[10] = 1.0f;
    st->world_matrix[15] = 1.0f;
    st->world_matrix[12] = x;
    st->world_matrix[13] = y;
    st->world_matrix[14] = z;
    st->moveable_flags = NMO_3DENTITY_CTOR_MOVEABLE_FLAGS;
    st->has_entityndata_chunk = 1u;
    st->has_matrix_chunk = 1u;
}

static void attach_mesh_to_entity(
    engine_fixture_t *f,
    nmo_object_id_t entity_id,
    nmo_object_id_t mesh_id)
{
    nmo_3dentity_state_t *st = (nmo_3dentity_state_t *)fixture_state(f, entity_id);
    ASSERT_NOT_NULL(st);
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_ref_t *refs = (nmo_ref_t *)nmo_arena_alloc(arena, sizeof(nmo_ref_t), _Alignof(nmo_ref_t));
    ASSERT_NOT_NULL(refs);
    refs[0] = nmo_ref_from_id(mesh_id);
    st->mesh_ids = refs;
    st->mesh_count = 1u;
    st->current_mesh = nmo_ref_from_id(mesh_id);
    st->has_mesh_chunk = 1u;
}

static void attach_material_to_mesh(
    engine_fixture_t *f,
    nmo_object_id_t mesh_id,
    nmo_object_id_t mat_id)
{
    nmo_mesh_state_t *ms = (nmo_mesh_state_t *)fixture_state(f, mesh_id);
    ASSERT_NOT_NULL(ms);
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_material_group_t *grp = (nmo_material_group_t *)nmo_arena_alloc(
        arena, sizeof(*grp), _Alignof(nmo_material_group_t));
    ASSERT_NOT_NULL(grp);
    memset(grp, 0, sizeof(*grp));
    grp->material = nmo_ref_from_id(mat_id);
    ms->material_groups = grp;
    ms->material_group_count = 1u;
}

TEST(engine_export_subset, subset_closure_is_bitwise_readonly_on_checkpoint_engine)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 16u * 1024u * 1024u;
    init_entity_identity(&f, f.owner_id, 1.0f, 2.0f, 3.0f);
    nmo_object_id_t child = fixture_create(&f, NMO_CID_3DENTITY, "RoChild");
    nmo_object_id_t mesh = fixture_create(&f, NMO_CID_MESH, "RoMesh");
    nmo_object_id_t mat = fixture_create(&f, NMO_CID_MATERIAL, "RoMat");
    ASSERT_TRUE(child && mesh && mat);
    init_entity_identity(&f, child, 4.0f, 5.0f, 6.0f);
    ((nmo_3dentity_state_t *)fixture_state(&f, child))->parent = nmo_ref_from_id(f.owner_id);
    attach_mesh_to_entity(&f, f.owner_id, mesh);
    attach_material_to_mesh(&f, mesh, mat);
    fixture_commit(&f, NULL);
    fixture_attach_stub_checkpoint_provider(&f);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    nmo_engine_checkpoint_t *before = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &before));
    ASSERT_NOT_NULL(before);
    ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, before));

    const nmo_engine_export_dependencies_t full_deps = {
        .mode = NMO_ENGINE_EXPORT_DEPS_FULL,
    };
    nmo_engine_export_options_t opts = nmo_engine_export_options_default();
    opts.flags = NMO_ENGINE_EXPORT_NO_SAVE_HOOKS;
    opts.include_ids = &f.owner_id;
    opts.include_count = 1u;
    opts.dependencies = &full_deps;

    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &opts, &doc, NULL));
    ASSERT_NOT_NULL(doc);
    nmo_document_release(doc);

    ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, before));
    nmo_engine_checkpoint_destroy(before);
    fixture_end(&f);
}
#endif

TEST_MAIN_BEGIN()
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_export_subset, subset_closure_is_bitwise_readonly_on_checkpoint_engine);
#endif
TEST_MAIN_END()
