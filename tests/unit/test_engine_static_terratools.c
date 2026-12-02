/**
 * @file test_engine_static_terratools.c
 * @brief Verify nmo_engine + nmo_bb_terratools link and run TT Database Manager via SDK.
 */

#include "test_framework.h"
#include "nmo.h"
#include "nmo_engine.h"
#include "bb/nmo_bb_terratools.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"

#define TT_DATABASE_MANAGER_GUID NMO_GUID_INIT(0x4db6188e, 0x287e1410)

TEST(engine_static_terratools, register_terratools_manager_and_checkpoint)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(doc);

    nmo_engine_t *engine = NULL;
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_engine_create_with_region(doc, NULL, 4u * 1024u * 1024u, &engine));
#else
    ASSERT_EQ(NMO_OK, nmo_engine_create(doc, NULL, &engine));
#endif
    ASSERT_NOT_NULL(engine);

    ASSERT_EQ(NMO_OK, nmo_bb_terratools_register(engine));
    /* Second registration on the same engine is idempotent and preserves the active manager. */
    ASSERT_EQ(NMO_OK, nmo_bb_terratools_register(engine));

    void *db_state = NULL;
    const nmo_engine_manager_service_t *db_service =
        nmo_engine_active_manager_service(engine, (nmo_guid_t)TT_DATABASE_MANAGER_GUID, &db_state);
    ASSERT_NOT_NULL(db_service);
    ASSERT_NOT_NULL(db_state);

    ASSERT_EQ(NMO_OK, nmo_engine_start(engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(engine, 16.0f));
    ASSERT_EQ(1u, nmo_engine_frame(engine));

#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(engine, 0, &cp));
    ASSERT_NOT_NULL(cp);

    ASSERT_EQ(NMO_OK, nmo_engine_step(engine, 16.0f));
    ASSERT_EQ(2u, nmo_engine_frame(engine));

    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(engine, cp));
    ASSERT_EQ(1u, nmo_engine_frame(engine));
    nmo_engine_checkpoint_destroy(cp);
#endif

    nmo_engine_destroy(engine);
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_static_terratools, register_terratools_manager_and_checkpoint);
TEST_MAIN_END()
