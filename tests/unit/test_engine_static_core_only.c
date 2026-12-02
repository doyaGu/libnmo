/**
 * @file test_engine_static_core_only.c
 * @brief Verify nmo_engine links, steps, and checkpoints standalone without any block pack.
 */

#include "test_framework.h"
#include "nmo.h"
#include "nmo_engine.h"

TEST(engine_static_core_only, start_step_and_checkpoint_without_packs)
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

    ASSERT_EQ(NMO_OK, nmo_engine_start(engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(engine, 16.0f));
    ASSERT_EQ(1u, nmo_engine_frame(engine));

#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *cp = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(engine, 0, &cp));
    ASSERT_NOT_NULL(cp);

    ASSERT_EQ(NMO_OK, nmo_engine_step(engine, 16.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(engine, 16.0f));
    ASSERT_EQ(3u, nmo_engine_frame(engine));

    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(engine, cp));
    ASSERT_EQ(1u, nmo_engine_frame(engine));
    ASSERT_EQ(NMO_OK, nmo_engine_step(engine, 16.0f));
    ASSERT_EQ(2u, nmo_engine_frame(engine));

    nmo_engine_checkpoint_destroy(cp);
#endif

    nmo_engine_destroy(engine);
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_static_core_only, start_step_and_checkpoint_without_packs);
TEST_MAIN_END()
