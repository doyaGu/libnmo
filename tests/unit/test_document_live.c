/**
 * @file test_document_live.c
 * @brief Executor live access: exclusive with edits, caches held back, and the
 *        object operations an executor makes in place.
 */

#include "../test_framework.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_objects.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_context.h"
#include "object/nmo_object_repository.h"
#include "runtime/nmo_document.h"
#include "runtime/nmo_document_live.h"
#include "runtime/nmo_workspace.h"
#include "session/nmo_runtime_kernel.h"
#include "../../src/behavior/behavior_internal.h"
#include "../../src/runtime/runtime_internal.h"

#define LIVE_FIXTURE "data/Ballance/Camera.nmo"

static void load(nmo_context_t *ctx, nmo_document_t **out)
{
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, LIVE_FIXTURE, NULL, NULL, out));
}

/* Two named objects of the document, in file order */
static void two_named(nmo_document_t *document, nmo_object_id_t out[2])
{
    size_t found = 0;
    for (size_t i = 0; found < 2 && i < nmo_document_object_count(document); i++) {
        const nmo_object_id_t id = nmo_document_object_at(document, i);
        if (nmo_document_object_name(document, id) != NULL) out[found++] = id;
    }
    ASSERT_EQ((size_t)2, found);
}

TEST(document_live, excludes_edits_and_a_second_holder)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    nmo_workspace_t *workspace = NULL;
    ASSERT_EQ(NMO_OK, nmo_workspace_create(ctx, document, &workspace));

    nmo_document_live_t *live = NULL, *second = (nmo_document_live_t *)document;
    ASSERT_EQ(NMO_OK, nmo_document_live_begin(document, &live));
    ASSERT_NOT_NULL(live);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_document_live_begin(document, &second));
    ASSERT_NULL(second);
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_document_edit_begin(nmo_workspace_get_document(workspace), "while live", &edit));
    nmo_document_live_end(live);

    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(nmo_workspace_get_document(workspace), "after live", &edit));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_document_live_begin(document, &live));
    nmo_document_edit_rollback(edit);
    ASSERT_EQ(NMO_OK, nmo_document_live_begin(document, &live));
    nmo_document_live_end(live);
    nmo_document_live_end(NULL);

    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_live_begin(NULL, &live));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_live_begin(document, NULL));
    nmo_workspace_destroy(workspace);
    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_live, refuses_a_partial_load)
{
    TEST_REQUIRE_FILE(LIVE_FIXTURE);
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_load_options_t options = nmo_load_options_default();
    options.profile = NMO_LOAD_PROFILE_METADATA;
    nmo_document_t *document = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, LIVE_FIXTURE, &options, NULL, &document));
    nmo_document_live_t *live = NULL;
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_document_live_begin(document, &live));
    ASSERT_NULL(live);
    nmo_document_release(document);
    nmo_context_release(ctx);
}

/* While live the derived caches are not built; afterwards they are rebuilt */
TEST(document_live, holds_back_derived_caches)
{
    TEST_REQUIRE_FILE(LIVE_FIXTURE);
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = NULL;
    load(ctx, &document);
    nmo_session_t *session = nmo_document_internal_session(document);
    ASSERT_NOT_NULL(nmo_session_get_ref_graph(session));
    ASSERT_NOT_NULL(nmo_document_internal_behavior_index(document));

    nmo_document_live_t *live = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_live_begin(document, &live));
    ASSERT_NULL(nmo_session_get_ref_graph(session));
    ASSERT_NULL(nmo_document_internal_behavior_index(document));
    nmo_document_live_end(live);

    ASSERT_NOT_NULL(nmo_session_get_ref_graph(session));
    ASSERT_NOT_NULL(nmo_document_internal_behavior_index(document));
    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_live, creates_copies_and_discards_objects)
{
    TEST_REQUIRE_FILE(LIVE_FIXTURE);
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = NULL;
    load(ctx, &document);
    nmo_object_id_t named[2];
    two_named(document, named);
    const size_t before = nmo_document_object_count(document);

    nmo_document_live_t *live = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_live_begin(document, &live));
    nmo_object_repository_t *repo = nmo_document_live_repository(live);
    ASSERT_EQ(nmo_document_get_repository(document), repo);
    ASSERT_NOT_NULL(nmo_document_live_arena(live));

    nmo_object_id_t created = 0;
    ASSERT_EQ(NMO_OK, nmo_document_live_create_object(live, NMO_CID_3DENTITY, "Live Entity",
                                                      NMO_GUID(0u, 0u), &created));
    ASSERT_TRUE(created != 0);
    ASSERT_STR_EQ("Live Entity", nmo_document_object_name(document, created));

    /* Copies come back in request order, 0 for an ID that is not there */
    const nmo_object_id_t missing = 0x7fff0000u;
    const nmo_object_id_t ids[3] = {named[1], missing, named[0]};
    nmo_object_id_t copies[3] = {1u, 1u, 1u};
    ASSERT_EQ(NMO_OK, nmo_document_live_copy_objects(live, ids, 3, 0u, copies));
    ASSERT_TRUE(copies[0] != 0 && copies[2] != 0 && copies[0] != copies[2]);
    ASSERT_EQ(0u, copies[1]);
    ASSERT_STR_EQ(nmo_document_object_name(document, named[1]), nmo_document_object_name(document, copies[0]));
    ASSERT_STR_EQ(nmo_document_object_name(document, named[0]), nmo_document_object_name(document, copies[2]));
    ASSERT_EQ(before + 3u, nmo_document_object_count(document));
    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_document_live_copy_objects(live, ids, 3, NMO_RUNTIME_REQUEST_STRICT, copies));

    ASSERT_EQ(NMO_OK, nmo_document_live_discard_object(live, copies[0]));
    ASSERT_NULL(nmo_object_repository_find_by_id(repo, copies[0]));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_document_live_discard_object(live, copies[0]));
    ASSERT_EQ(NMO_OK, nmo_document_live_discard_object(live, created));
    ASSERT_EQ(before + 1u, nmo_document_object_count(document));

    nmo_document_live_end(live);
    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(document_live, excludes_edits_and_a_second_holder);
    REGISTER_TEST(document_live, refuses_a_partial_load);
    REGISTER_TEST(document_live, holds_back_derived_caches);
    REGISTER_TEST(document_live, creates_copies_and_discards_objects);
TEST_MAIN_END()
