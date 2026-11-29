/**
 * @file test_document_basics.c
 * @brief Unit tests for document basics
 */

#include "test_framework.h"
#include "nmo.h"
#include "document/nmo_document.h"
#include "object/nmo_object_index.h"
#include "object/nmo_object_query.h"
#include "../../src/document/document_internal.h"

static nmo_object_t *create_document_object(
    nmo_document_t *document,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const char *name
) {
    nmo_context_t *ctx = nmo_document_get_context(document);
    const nmo_allocator_t *allocator = nmo_context_get_allocator(ctx);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_object_t *object = nmo_object_create(allocator, id, class_id);
    if (object == NULL) {
        return NULL;
    }

    if (name != NULL) {
        if (nmo_object_set_name(object, name) != NMO_OK) {
            nmo_object_destroy(object);
            return NULL;
        }
    }

    nmo_object_t *repo_object = object;
    if (nmo_object_repository_add(repo, &object) != NMO_OK) {
        nmo_object_destroy(object);
        return NULL;
    }

    return repo_object;
}

static size_t count_document_objects_by_class(
    nmo_document_t *document,
    nmo_class_id_t class_id)
{
    nmo_object_query_t query = {
        .class_id = class_id,
        .include_derived_classes = false
    };
    size_t count = 0;
    nmo_status_t status = nmo_object_query_count(document, &query, &count);
    if (status != NMO_OK) {
        return (size_t)-1;
    }
    return count;
}

/**
 * Test document creation and destruction
 */
TEST(document, create) {
    nmo_context_desc_t desc = {0};  // Zero-initialized for defaults
    nmo_context_t* ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);
    
    nmo_document_t* document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    
    nmo_document_release(document);
    nmo_context_release(ctx);
}

/**
 * Test getting context from document
 */
TEST(document, get_context) {
    nmo_context_desc_t desc = {0};  // Zero-initialized for defaults
    nmo_context_t* ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);
    
    nmo_document_t* document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    
    nmo_context_t* retrieved_ctx = nmo_document_get_context(document);
    ASSERT_EQ(retrieved_ctx, ctx);
    
    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document, index_incremental_updates) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_t *obj1 = create_document_object(document, 10, 42, "Alpha");
    ASSERT_NOT_NULL(obj1);
    ASSERT_NOT_NULL(create_document_object(document, 11, 42, "Beta"));

    ASSERT_EQ(NMO_OK, nmo_document_internal_rebuild_indexes(document, NMO_INDEX_BUILD_ALL));
    ASSERT_EQ(2u, count_document_objects_by_class(document, 42));

    ASSERT_NOT_NULL(create_document_object(document, 12, 42, "Gamma"));
    ASSERT_EQ(3u, count_document_objects_by_class(document, 42));

    nmo_object_query_t gamma_query = {
        .name = "Gamma",
        .name_mode = NMO_OBJECT_QUERY_NAME_EXACT,
        .name_case_insensitive = false
    };
    nmo_object_t *found = NULL;
    ASSERT_EQ(NMO_OK, nmo_object_query_find_first(document, &gamma_query, &found, NULL));
    ASSERT_NOT_NULL(found);
    ASSERT_EQ(12, found->id);

    ASSERT_EQ(NMO_OK, nmo_object_repository_remove(
        nmo_document_internal_repository(document), obj1->id));
    ASSERT_EQ(2u, count_document_objects_by_class(document, 42));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document, object_index_stats) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    ASSERT_NOT_NULL(create_document_object(document, 1, 100, "First"));
    ASSERT_NOT_NULL(create_document_object(document, 2, 200, "Second"));

    nmo_index_stats_t stats;
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_document_internal_get_object_index_stats(document, &stats));

    ASSERT_EQ(NMO_OK, nmo_document_internal_rebuild_indexes(document, NMO_INDEX_BUILD_CLASS | NMO_INDEX_BUILD_NAME));
    ASSERT_EQ(NMO_OK, nmo_document_internal_get_object_index_stats(document, &stats));
    ASSERT_EQ(2u, stats.total_objects);
    ASSERT_EQ(2u, stats.name_index_entries);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document, borrowed_document_query_facade) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    ASSERT_NOT_NULL(create_document_object(document, 21, 100, "Alpha"));
    ASSERT_NOT_NULL(create_document_object(document, 22, 100, "Beta"));


    size_t count = 0;
    ASSERT_EQ(NMO_OK, nmo_object_query_count(document, NULL, &count));
    ASSERT_EQ(2u, count);

    nmo_object_query_t query = {
        .name = "Beta",
        .name_mode = NMO_OBJECT_QUERY_NAME_EXACT
    };
    nmo_object_t *found = NULL;
    ASSERT_EQ(NMO_OK, nmo_object_query_find_first(document, &query, &found, NULL));
    ASSERT_NOT_NULL(found);
    ASSERT_EQ(22, found->id);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document, stable_object_owner_facade) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    ASSERT_NOT_NULL(document);

    ASSERT_NOT_NULL(create_document_object(document, 31, 100, "Gamma"));
    ASSERT_NOT_NULL(create_document_object(document, 32, 100, "Delta"));

    size_t count = 0;
    ASSERT_EQ(NMO_OK, nmo_object_query_count(document, NULL, &count));
    ASSERT_EQ(2u, count);

    nmo_object_selector_t selector = {
        .name = "Delta"
    };
    nmo_object_t *found = NULL;
    ASSERT_EQ(NMO_OK, nmo_object_query_resolve_one(document, &selector, &found, NULL));
    ASSERT_NOT_NULL(found);
    ASSERT_EQ(32u, found->id);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(document, create);
    REGISTER_TEST(document, get_context);
    REGISTER_TEST(document, index_incremental_updates);
    REGISTER_TEST(document, object_index_stats);
    REGISTER_TEST(document, borrowed_document_query_facade);
    REGISTER_TEST(document, stable_object_owner_facade);
TEST_MAIN_END()



