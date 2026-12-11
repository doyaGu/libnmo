#include "test_framework.h"

#include "document/nmo_document.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_object_query.h"
#include "format/nmo_object.h"
#include "object/nmo_context.h"
#include "../../src/document/document_internal.h"
#include <stdio.h>

TEST(object_edit_api, rename_through_document_owner) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t object_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_document_internal_create_object(
                  document, NMO_CID_OBJECT, "old-name", (nmo_guid_t){0, 0}, &object_id, NULL));

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(document, "rename object", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, object_id, "new-name"));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_object_t *renamed = NULL;
    nmo_object_selector_t selector = {
        .name = "new-name"
    };
    ASSERT_EQ(NMO_OK,
              nmo_object_query_resolve_one(document, &selector, &renamed, NULL));
    ASSERT_NOT_NULL(renamed);
    ASSERT_EQ(object_id, nmo_object_get_id(renamed));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

typedef struct rename_allocator {
    nmo_allocator_t base;
    bool deny;
    size_t attempts;
} rename_allocator_t;

static void *rename_alloc(void *user, size_t size, size_t alignment) {
    rename_allocator_t *state = user;
    if (state->deny) {
        ++state->attempts;
        return NULL;
    }
    return state->base.alloc(state->base.user_data, size, alignment);
}

static void rename_free(void *user, void *ptr) {
    rename_allocator_t *state = user;
    state->base.free(state->base.user_data, ptr);
}

TEST(object_edit_api, rename_rollback_needs_no_allocation) {
    rename_allocator_t state = {.base = nmo_allocator_default()};
    nmo_allocator_t allocator = {rename_alloc, rename_free, &state};
    nmo_context_t *ctx = nmo_context_create(NULL);
    nmo_document_t *doc = nmo_document_create(ctx, &(nmo_document_desc_t){.allocator = &allocator});
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    nmo_object_id_t first, second;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_OBJECT, "shared", (nmo_guid_t){0}, &first, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_OBJECT, "shared", (nmo_guid_t){0}, &second, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_rebuild_indexes(doc, NMO_INDEX_BUILD_ALL));
    nmo_object_t *a = nmo_object_repository_find_by_id(repo, first);
    nmo_object_t *b = nmo_object_repository_find_by_id(repo, second);
    nmo_document_edit_t *edit;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "rename twice", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, first, "temporary"));
    ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, first, "other"));
    ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, second, NULL));
    ASSERT_TRUE(a == nmo_object_repository_find_by_name(repo, "other"));
    state.deny = true;
    nmo_document_edit_rollback(edit);
    state.deny = false;
    ASSERT_STR_EQ("shared", nmo_object_get_name(a));
    ASSERT_STR_EQ("shared", nmo_object_get_name(b));
    ASSERT_EQ(0u, state.attempts);
    ASSERT_TRUE(b == nmo_object_repository_find_by_name(repo, "shared"));
    ASSERT_NULL(nmo_object_repository_find_by_name(repo, "other"));
    ASSERT_NULL(nmo_object_repository_find_by_name(repo, "temporary"));
    size_t count = 0;
    nmo_object_t **matches = nmo_object_index_get_by_name_all(
        nmo_document_internal_object_index(doc), "shared", 0, &count);
    ASSERT_EQ(2u, count);
    ASSERT_TRUE(matches[0] == a && matches[1] == b);

    /* A failed index rebuild must give the journal back its original slots. */
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "reject rebuild", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, first, "temporary"));
    state.deny = true;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_document_edit_commit(edit));
    state.deny = false;
    ASSERT_EQ(NMO_INDEX_BUILD_ALL,
              nmo_object_index_get_active_flags(nmo_document_internal_object_index(doc)));
    ASSERT_TRUE(b == nmo_object_repository_find_by_name(repo, "shared"));
    matches = nmo_object_index_get_by_name_all(
        nmo_document_internal_object_index(doc), "shared", 0, &count);
    ASSERT_EQ(2u, count);
    ASSERT_TRUE(matches[0] == a && matches[1] == b);

    /* Commit cleanup must not dereference the deleted object. */
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "rename then delete", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, first, "deleted"));
    ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, &first, 1, NMO_RUNTIME_REQUEST_STRICT, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    ASSERT_NULL(nmo_object_repository_find_by_name(repo, "deleted"));
    ASSERT_TRUE(b == nmo_object_repository_find_by_name(repo, "shared"));
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

TEST(object_edit_api, large_duplicate_rename_restores_order_on_failed_commit) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    nmo_object_id_t ids[80];
    for (size_t i = 0; i < 80; ++i) {
        ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
            doc, NMO_CID_OBJECT, "group", (nmo_guid_t){0}, &ids[i], NULL));
    }
    ASSERT_EQ(NMO_OK, nmo_document_internal_rebuild_indexes(doc, NMO_INDEX_BUILD_ALL));
    nmo_document_edit_t *edit;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "split duplicates", &edit));
    for (size_t i = 0; i < 80; ++i) {
        if (i == 16 || i == 76) {
            /* Script validation can refresh the tables before the edit ends. */
            ASSERT_EQ(NMO_OK, nmo_document_apply_edit_flags(doc, NMO_DOCUMENT_EDIT_NAMES));
        }
        char name[24];
        snprintf(name, sizeof(name), "item-%u", (unsigned)i);
        ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, ids[(i * 13) % 80], name));
    }
    ASSERT_NULL(nmo_object_repository_find_by_name(repo, "group"));
    for (int i = 0; i < 2; ++i) {
        ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, ids, 1, NMO_RUNTIME_REQUEST_STRICT, NULL));
    }
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_document_edit_commit(edit));
    size_t count = 0;
    nmo_object_t **matches = nmo_object_index_get_by_name_all(
        nmo_document_internal_object_index(doc), "group", 0, &count);
    ASSERT_EQ(80u, count);
    ASSERT_TRUE(matches[79] == nmo_object_repository_find_by_name(repo, "group"));
    for (size_t i = 0; i < count; ++i) {
        ASSERT_EQ(ids[i], nmo_object_get_id(matches[i]));
        ASSERT_STR_EQ("group", nmo_object_get_name(matches[i]));
    }
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(object_edit_api, large_duplicate_rename_restores_order_on_failed_commit);
REGISTER_TEST(object_edit_api, rename_rollback_needs_no_allocation);
REGISTER_TEST(object_edit_api, rename_through_document_owner);
TEST_MAIN_END()



