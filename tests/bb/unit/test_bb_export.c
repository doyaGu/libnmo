/**
 * @file test_engine_export.c
 * @brief Unit tests for nmo_engine_export.h (engine -> document export & save).
 */

#include "bb_fixture.h"
#include "engine/kernel/entity3d/transform.h"

#include "document/nmo_document_build.h"
#include "document/nmo_document_file_state.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_objects.h"
#include "document/nmo_document_save.h"
#include "engine/nmo_engine_export.h"
#include "engine/sdk/nmo_engine_material.h"
#include "engine/sdk/nmo_engine_time.h"
#include "object/builtin/nmo_timemanager_schemas.h"
#include "object/nmo_manager_guids.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/nmo_object_system.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "type/nmo_type_guids.h"

#include <stdio.h>
#include <string.h>

#ifdef NMO_HAS_CHECKPOINTS
TEST(engine_export, checkpoint_region_detachment_survives_restore_and_destroy_under_asan)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 2u * 1024u * 1024u;
    nmo_object_id_t member_id = fixture_create(&f, NMO_CID_3DENTITY, "GroupMember");
    nmo_object_id_t group_id = fixture_create(&f, NMO_CID_GROUP, "RegionGroup");
    ASSERT_TRUE(member_id != 0u && group_id != 0u);
    nmo_group_state_t *group = (nmo_group_state_t *)fixture_state(&f, group_id);
    ASSERT_NOT_NULL(group);
    group->has_group_data = 1u;
    nmo_ref_t *slot = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&group->object_ids, 1u, (void **)&slot));
    *slot = nmo_ref_from_id(member_id);

    fixture_commit(&f, NULL);
    fixture_attach_stub_checkpoint_provider(&f);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    nmo_engine_checkpoint_t *ckpt = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &ckpt));
    ASSERT_NOT_NULL(ckpt);

    /* Export with options == NULL (must default to host_allocator + destination copy allocator) */
    nmo_document_t *exported = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, NULL, &exported, NULL));
    ASSERT_NOT_NULL(exported);

    /* Rollback checkpoint and tear down engine + runtime_region completely */
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, ckpt));
    nmo_engine_checkpoint_destroy(ckpt);
    fixture_end(&f);

    /* Exported document's group and arrays must still be intact and writable under ASan */
    nmo_object_t *exp_group = nmo_object_repository_find_by_name(
        nmo_document_internal_repository(exported), "RegionGroup");
    ASSERT_NOT_NULL(exp_group);
    nmo_group_state_t *exp_state = (nmo_group_state_t *)nmo_object_get_state(exp_group);
    ASSERT_NOT_NULL(exp_state);
    ASSERT_EQ(1u, exp_state->object_ids.count);

    nmo_ref_t *extra = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&exp_state->object_ids, 1u, (void **)&extra));
    *extra = nmo_ref_from_id(exp_group->id);

    const char *save_path = NMO_TEST_SCRATCH_FILE("test_engine_export_region_detached.nmo");
    remove(save_path);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(exported, save_path, NULL));
    nmo_document_release(exported);
    remove(save_path);
}
#endif

TEST_MAIN_BEGIN()
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_export,
                  checkpoint_region_detachment_survives_restore_and_destroy_under_asan);
#endif
TEST_MAIN_END()
