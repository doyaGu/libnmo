/**
 * @file test_engine_export_scene.c
 * @brief M4 tests for live CKScene/CKLevel projection, Initial Conditions (IC)
 *        serialization across kernel/behavior/domain classes, untouched file_ic
 *        preservation, and manager SAVE_DATA persistence.
 */

#include "bb_fixture.h"
#include "engine_export_scene_fixture.h"
#include "engine/engine_internal.h"
#include "engine/motion/grid/grid.h"

#include "document/nmo_document_file_state.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_objects.h"
#include "document/nmo_document_save.h"
#include "engine/nmo_engine_export.h"
#include "engine/nmo_engine_render.h"
#include "engine/sdk/nmo_engine_animation.h"
#include "engine/sdk/nmo_engine_camera.h"
#include "engine/sdk/nmo_engine_curve.h"
#include "engine/sdk/nmo_engine_environment.h"
#include "engine/sdk/nmo_engine_grid.h"
#include "engine/sdk/nmo_engine_light.h"
#include "engine/sdk/nmo_engine_material.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "engine/sdk/nmo_engine_scene.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_data.h"
#include "object/builtin/nmo_2dentity_schemas.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_animation_schemas.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_grid_schemas.h"
#include "object/builtin/nmo_layer_schemas.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_light_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "object/builtin/nmo_sprite3d_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_statesave_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifdef NMO_HAS_CHECKPOINTS
static void set_identity_at_x(float m[16], float x)
{
    memset(m, 0, 16u * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1.0f;
    m[12] = x;
}

TEST(engine_export_scene, export_scene_is_strictly_readonly_checkpoint_identical)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 2u * 1024u * 1024u;

    nmo_object_id_t ent = fixture_create(&f, NMO_CID_3DENTITY, "CkptEnt");
    nmo_object_id_t level_scene = fixture_create(&f, NMO_CID_SCENE, "LevelScene");
    nmo_3dentity_state_t ic_s = *(nmo_3dentity_state_t *)fixture_state(&f, ent);
    set_identity_at_x(ic_s.world_matrix, 33.0f);
    ic_s.has_entityndata_chunk = 1u;
    nmo_chunk_t *file_ic = NULL;
    make_nonfile_ic(&f, NMO_CID_3DENTITY, &ic_s, &nmo_3dentity_vtable, &file_ic);
    const nmo_object_id_t members[] = {ent};
    nmo_chunk_t *const ics[] = {file_ic};
    install_level_with_scenes(&f, level_scene, members, ics, NULL, 1u, NULL, 0u, NULL);

    nmo_engine_options_t eopts = nmo_engine_options_default();
    eopts.max_iterations = 2345;
    fixture_commit(&f, &eopts);
    fixture_attach_stub_checkpoint_provider(&f);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));

    float live_m[16];
    set_identity_at_x(live_m, 77.0f);
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, ent, live_m, true));
    nmo_engine_save_initial_condition(f.engine, ent);

    nmo_engine_checkpoint_t *before = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &before));

    nmo_document_t *doc1 = NULL, *doc2 = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, NULL, &doc1, NULL));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, before));

    nmo_engine_export_options_t no_hooks = nmo_engine_export_options_default();
    no_hooks.flags = NMO_ENGINE_EXPORT_NO_SAVE_HOOKS;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &no_hooks, &doc2, NULL));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, before));

    nmo_document_release(doc2);
    nmo_document_release(doc1);
    nmo_engine_checkpoint_destroy(before);
    fixture_end(&f);
}
#endif

TEST_MAIN_BEGIN()
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_export_scene, export_scene_is_strictly_readonly_checkpoint_identical);
#endif
TEST_MAIN_END()
