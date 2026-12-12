/**
 * @file test_comparison.c
 * @brief Unit tests for Phase 2.4 DOM comparison API
 */

#include "test_framework.h"
#include "document/nmo_document_compare.h"
#include "document/nmo_document_load.h"
#include "object/nmo_object_edit.h"
#include "object/builtin/nmo_behaviorio_schemas.h"
#include "../../src/document/document_internal.h"
#include "../../src/document/nmo_document_pipeline.h"
#include "object/nmo_context.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_shadow_storage.h"
#include "format/nmo_object.h"
#include "format/nmo_data.h"
#include "format/nmo_chunk.h"
#include "format/nmo_header1.h"
#include "core/nmo_guid.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_mesh_optimize.h"
#include <string.h>

/* ============================================================================
 * Helper Functions
 * ============================================================================ */

static nmo_context_t* create_test_context(void) {
    nmo_context_desc_t desc = {
        .allocator = NULL,
        .logger = NULL,
        .thread_pool_size = 1,
    };
    return nmo_context_create(&desc);
}

static nmo_object_t* create_test_object(const nmo_allocator_t *allocator,
                                        uint32_t id,
                                        uint32_t class_id,
                                        const char *name) {
    nmo_object_t *obj = nmo_object_create(allocator, (nmo_object_id_t)id, (nmo_class_id_t)class_id);
    if (obj == NULL) return NULL;

    if (name != NULL) {
        if (nmo_object_set_name(obj, name) != NMO_OK) {
            nmo_object_destroy(obj);
            return NULL;
        }
    }

    return obj;
}

static int has_diff_type(const nmo_comparison_result_t *result, nmo_diff_type_t type) {
    if (result == NULL) {
        return 0;
    }
    for (int i = 0; i < result->diff_count; i++) {
        if (result->diffs[i].type == type) {
            return 1;
        }
    }
    return 0;
}

static int compare_documents(const nmo_document_t *document1,
                             const nmo_document_t *document2,
                             nmo_compare_flags_t flags,
                             nmo_comparison_result_t *result)
{
    if (document1 == NULL || document2 == NULL || result == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return nmo_document_compare(document1, document2, flags, result);
}

/* ============================================================================
 * Result Initialization Tests
 * ============================================================================ */

TEST(comparison, result_init) {
    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);
    
    ASSERT_EQ(result.match, 1);
    ASSERT_EQ(result.diff_count, 0);
    ASSERT_EQ(result.diff_overflow, 0);
    ASSERT_EQ(result.objects_compared, 0);
    ASSERT_EQ(result.objects_matched, 0);
}

TEST(comparison, result_init_null_safe) {
    /* Should not crash with NULL */
    nmo_comparison_result_init(NULL);
}

/* ============================================================================
 * Add Diff Tests
 * ============================================================================ */

TEST(comparison, add_diff_basic) {
    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);
    
    nmo_comparison_add_diff(&result, NMO_DIFF_OBJECT_NAME, 42, "test context");
    
    ASSERT_EQ(result.match, 0);  /* Any diff means no match */
    ASSERT_EQ(result.diff_count, 1);
    ASSERT_EQ(result.diffs[0].type, NMO_DIFF_OBJECT_NAME);
    ASSERT_EQ(result.diffs[0].object_id, 42);
    ASSERT_STR_EQ(result.diffs[0].context, "test context");
}

TEST(comparison, add_diff_overflow) {
    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);
    
    /* Add more than NMO_MAX_DIFFS */
    for (int i = 0; i < NMO_MAX_DIFFS + 10; i++) {
        nmo_comparison_add_diff(&result, NMO_DIFF_OBJECT_NAME, i, "overflow test");
    }
    
    ASSERT_EQ(result.diff_count, NMO_MAX_DIFFS);
    ASSERT_EQ(result.diff_overflow, 1);
}

TEST(comparison, add_diff_null_context) {
    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);
    
    nmo_comparison_add_diff(&result, NMO_DIFF_FILE_VERSION, 0, NULL);
    
    ASSERT_EQ(result.diff_count, 1);
    ASSERT_EQ(result.diffs[0].context[0], '\0');
}

/* ============================================================================
 * Document Comparison Tests
 * ============================================================================ */

TEST(comparison, identical_empty_documents) {
    nmo_context_t *ctx = create_test_context();
    ASSERT_NOT_NULL(ctx);
    
    nmo_document_t *document1 = nmo_document_create(ctx, NULL);
    nmo_document_t *document2 = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document1);
    ASSERT_NOT_NULL(document2);
    
    /* Set identical file info */
    nmo_file_info_t info = {
        .file_version = 8,
        .ck_version = 0x13022002,
        .object_count = 0,
        .manager_count = 0,
    };
    nmo_document_internal_set_file_info(document1, &info);
    nmo_document_internal_set_file_info(document2, &info);
    
    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);
    
    int err = compare_documents(document1, document2, NMO_COMPARE_DEFAULT, &result);
    ASSERT_EQ(err, NMO_OK);
    ASSERT_EQ(result.match, 1);
    ASSERT_EQ(result.diff_count, 0);
    
    nmo_document_release(document1);
    nmo_document_release(document2);
    nmo_context_release(ctx);
}

TEST(comparison, different_file_versions) {
    nmo_context_t *ctx = create_test_context();
    ASSERT_NOT_NULL(ctx);
    
    nmo_document_t *document1 = nmo_document_create(ctx, NULL);
    nmo_document_t *document2 = nmo_document_create(ctx, NULL);
    
    nmo_file_info_t info1 = { .file_version = 8 };
    nmo_file_info_t info2 = { .file_version = 9 };
    nmo_document_internal_set_file_info(document1, &info1);
    nmo_document_internal_set_file_info(document2, &info2);
    
    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);
    
    compare_documents(document1, document2, NMO_COMPARE_FILE_INFO, &result);
    
    ASSERT_EQ(result.match, 0);
    ASSERT_TRUE(result.diff_count > 0);
    ASSERT_EQ(result.diffs[0].type, NMO_DIFF_FILE_VERSION);
    
    nmo_document_release(document1);
    nmo_document_release(document2);
    nmo_context_release(ctx);
}

TEST(comparison, different_object_counts) {
    nmo_context_t *ctx = create_test_context();
    ASSERT_NOT_NULL(ctx);
    
    nmo_document_t *document1 = nmo_document_create(ctx, NULL);
    nmo_document_t *document2 = nmo_document_create(ctx, NULL);
    
    nmo_file_info_t info1 = { .object_count = 5 };
    nmo_file_info_t info2 = { .object_count = 10 };
    nmo_document_internal_set_file_info(document1, &info1);
    nmo_document_internal_set_file_info(document2, &info2);
    
    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);
    
    compare_documents(document1, document2, NMO_COMPARE_FILE_INFO, &result);
    
    ASSERT_EQ(result.match, 0);
    
    nmo_document_release(document1);
    nmo_document_release(document2);
    nmo_context_release(ctx);
}

TEST(comparison, documents_with_objects) {
    nmo_context_t *ctx = create_test_context();
    ASSERT_NOT_NULL(ctx);
    
    nmo_document_t *document1 = nmo_document_create(ctx, NULL);
    nmo_document_t *document2 = nmo_document_create(ctx, NULL);
    
    nmo_object_repository_t *repo1 = nmo_document_internal_repository(document1);
    nmo_object_repository_t *repo2 = nmo_document_internal_repository(document2);
    
    /* Add identical objects to both documents */
    const nmo_allocator_t *allocator = nmo_context_get_allocator(ctx);
    nmo_object_t *obj1 = create_test_object(allocator, 1, 0x10000001, "TestObject");
    nmo_object_t *obj2 = create_test_object(allocator, 1, 0x10000001, "TestObject");
    ASSERT_NOT_NULL(obj1);
    ASSERT_NOT_NULL(obj2);

    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo1, &obj1));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo2, &obj2));
    
    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);
    
    compare_documents(document1, document2,
                     NMO_COMPARE_NAMES | NMO_COMPARE_CLASS_IDS, &result);
    
    ASSERT_EQ(result.match, 1);
    ASSERT_EQ(result.objects_compared, 1);
    ASSERT_EQ(result.objects_matched, 1);
    
    nmo_document_release(document1);
    nmo_document_release(document2);
    nmo_context_release(ctx);
}

TEST(comparison, chunk_class_metadata_is_compared) {
    nmo_context_t *ctx = create_test_context();
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document1 = nmo_document_create(ctx, NULL);
    nmo_document_t *document2 = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document1);
    ASSERT_NOT_NULL(document2);

    const nmo_allocator_t *allocator = nmo_context_get_allocator(ctx);
    nmo_object_t *obj1 = create_test_object(allocator, 1, 41, "Box");
    nmo_object_t *obj2 = create_test_object(allocator, 1, 41, "Box");
    ASSERT_NOT_NULL(obj1);
    ASSERT_NOT_NULL(obj2);
    nmo_chunk_t *chunk1 = nmo_chunk_create(nmo_document_internal_arena(document1));
    nmo_chunk_t *chunk2 = nmo_chunk_create(nmo_document_internal_arena(document2));
    ASSERT_NOT_NULL(chunk1);
    ASSERT_NOT_NULL(chunk2);
    chunk1->class_id = 33;
    chunk2->class_id = 41;
    ASSERT_EQ(NMO_OK, nmo_object_set_chunk(obj1, chunk1));
    ASSERT_EQ(NMO_OK, nmo_object_set_chunk(obj2, chunk2));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(nmo_document_internal_repository(document1), &obj1));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(nmo_document_internal_repository(document2), &obj2));

    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);
    ASSERT_EQ(NMO_OK, compare_documents(document1, document2, NMO_COMPARE_CHUNKS, &result));
    ASSERT_FALSE(result.match);
    ASSERT_TRUE(has_diff_type(&result, NMO_DIFF_OBJECT_CHUNK_METADATA));

    nmo_document_release(document1);
    nmo_document_release(document2);
    nmo_context_release(ctx);
}

TEST(comparison, plugin_dependencies_are_compared) {
    nmo_context_t *ctx = create_test_context();
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document1 = nmo_document_create(ctx, NULL);
    nmo_document_t *document2 = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document1);
    ASSERT_NOT_NULL(document2);
    nmo_plugin_dep_t dep = {0};
    dep.guid.d1 = 1;
    ASSERT_EQ(NMO_OK, nmo_document_internal_set_plugin_dependencies(document2, &dep, 1));

    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);
    ASSERT_EQ(NMO_OK, compare_documents(document1, document2, NMO_COMPARE_FILE_INFO, &result));
    ASSERT_FALSE(result.match);
    ASSERT_TRUE(has_diff_type(&result, NMO_DIFF_PLUGIN_DEPENDENCIES));

    nmo_document_release(document1);
    nmo_document_release(document2);
    nmo_context_release(ctx);
}

TEST(comparison, different_object_names) {
    nmo_context_t *ctx = create_test_context();
    ASSERT_NOT_NULL(ctx);
    
    nmo_document_t *document1 = nmo_document_create(ctx, NULL);
    nmo_document_t *document2 = nmo_document_create(ctx, NULL);
    
    nmo_object_repository_t *repo1 = nmo_document_internal_repository(document1);
    nmo_object_repository_t *repo2 = nmo_document_internal_repository(document2);
    
    /* Add objects with different names */
    const nmo_allocator_t *allocator = nmo_context_get_allocator(ctx);
    nmo_object_t *obj1 = create_test_object(allocator, 1, 0x10000001, "Object_A");
    nmo_object_t *obj2 = create_test_object(allocator, 1, 0x10000001, "Object_B");
    ASSERT_NOT_NULL(obj1);
    ASSERT_NOT_NULL(obj2);

    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo1, &obj1));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo2, &obj2));
    
    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);
    
    compare_documents(document1, document2, NMO_COMPARE_NAMES, &result);
    
    ASSERT_EQ(result.match, 0);
    ASSERT_EQ(result.diffs[0].type, NMO_DIFF_OBJECT_NAME);
    
    nmo_document_release(document1);
    nmo_document_release(document2);
    nmo_context_release(ctx);
}

TEST(comparison, ignore_order_matches_by_file_id) {
    nmo_context_t *ctx = create_test_context();
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document1 = nmo_document_create(ctx, NULL);
    nmo_document_t *document2 = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document1);
    ASSERT_NOT_NULL(document2);

    nmo_object_repository_t *repo1 = nmo_document_internal_repository(document1);
    nmo_object_repository_t *repo2 = nmo_document_internal_repository(document2);
    const nmo_allocator_t *allocator = nmo_context_get_allocator(ctx);

    nmo_object_t *a1 = create_test_object(allocator, 100, 0x10000001, "A");
    nmo_object_t *b1 = create_test_object(allocator, 101, 0x10000001, "B");
    nmo_object_t *b2 = create_test_object(allocator, 201, 0x10000001, "B");
    nmo_object_t *a2 = create_test_object(allocator, 200, 0x10000001, "A");
    ASSERT_NOT_NULL(a1);
    ASSERT_NOT_NULL(b1);
    ASSERT_NOT_NULL(a2);
    ASSERT_NOT_NULL(b2);

    a1->file_id = 10; b1->file_id = 11;
    a2->file_id = 10; b2->file_id = 11;

    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo1, &a1));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo1, &b1));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo2, &b2)); /* reversed order */
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo2, &a2));

    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);

    int err = compare_documents(
        document1,
        document2,
        NMO_COMPARE_NAMES | NMO_COMPARE_CLASS_IDS | NMO_COMPARE_CHUNKS | NMO_COMPARE_IGNORE_ORDER,
        &result);

    ASSERT_EQ(err, NMO_OK);
    ASSERT_EQ(result.match, 1);
    ASSERT_EQ(result.diff_count, 0);
    ASSERT_EQ(result.objects_matched, 2u);

    nmo_document_release(document1);
    nmo_document_release(document2);
    nmo_context_release(ctx);
}

TEST(comparison, order_mismatch_reported_without_ignore_order) {
    nmo_context_t *ctx = create_test_context();
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document1 = nmo_document_create(ctx, NULL);
    nmo_document_t *document2 = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document1);
    ASSERT_NOT_NULL(document2);

    nmo_object_repository_t *repo1 = nmo_document_internal_repository(document1);
    nmo_object_repository_t *repo2 = nmo_document_internal_repository(document2);
    const nmo_allocator_t *allocator = nmo_context_get_allocator(ctx);

    nmo_object_t *a1 = create_test_object(allocator, 10, 0x10000001, "A");
    nmo_object_t *b1 = create_test_object(allocator, 11, 0x10000001, "B");
    nmo_object_t *b2 = create_test_object(allocator, 20, 0x10000001, "B");
    nmo_object_t *a2 = create_test_object(allocator, 21, 0x10000001, "A");
    ASSERT_NOT_NULL(a1);
    ASSERT_NOT_NULL(b1);
    ASSERT_NOT_NULL(a2);
    ASSERT_NOT_NULL(b2);

    a1->file_id = 100; b1->file_id = 101;
    a2->file_id = 100; b2->file_id = 101;

    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo1, &a1));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo1, &b1));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo2, &b2)); /* reversed order */
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo2, &a2));

    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);

    int err = compare_documents(
        document1,
        document2,
        NMO_COMPARE_NAMES | NMO_COMPARE_CLASS_IDS,
        &result);

    ASSERT_EQ(err, NMO_OK);
    ASSERT_EQ(result.match, 0);
    ASSERT_TRUE(has_diff_type(&result, NMO_DIFF_OBJECT_ORDER));

    nmo_document_release(document1);
    nmo_document_release(document2);
    nmo_context_release(ctx);
}

TEST(comparison, managers_match_by_guid_independent_of_order) {
    nmo_context_t *ctx = create_test_context();
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document1 = nmo_document_create(ctx, NULL);
    nmo_document_t *document2 = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document1);
    ASSERT_NOT_NULL(document2);

    nmo_manager_data_t mgrs1[2];
    nmo_manager_data_t mgrs2[2];
    memset(mgrs1, 0, sizeof(mgrs1));
    memset(mgrs2, 0, sizeof(mgrs2));

    mgrs1[0].guid = NMO_GUID(0x11111111u, 0x22222222u);
    mgrs1[1].guid = NMO_GUID(0x33333333u, 0x44444444u);
    mgrs2[0].guid = mgrs1[1].guid; /* reversed order */
    mgrs2[1].guid = mgrs1[0].guid;

    nmo_document_internal_set_manager_data(document1, mgrs1, 2);
    nmo_document_internal_set_manager_data(document2, mgrs2, 2);

    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);

    int err = compare_documents(document1, document2, NMO_COMPARE_MANAGERS, &result);
    ASSERT_EQ(err, NMO_OK);
    ASSERT_EQ(result.match, 1);
    ASSERT_EQ(result.diff_count, 0);
    ASSERT_EQ(result.managers_matched, 2u);

    nmo_document_release(document1);
    nmo_document_release(document2);
    nmo_context_release(ctx);
}

/* ============================================================================
 * Report Generation Tests
 * ============================================================================ */

TEST(comparison, format_report_match) {
    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);
    result.objects_compared = 10;
    result.objects_matched = 10;
    
    nmo_comparison_result_format_report(&result);
    
    ASSERT_TRUE(strstr(result.report, "MATCH") != NULL);
}

TEST(comparison, format_report_mismatch) {
    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);
    
    nmo_comparison_add_diff(&result, NMO_DIFF_FILE_VERSION, 0, "version 8 vs 9");
    nmo_comparison_result_format_report(&result);
    
    ASSERT_TRUE(strstr(result.report, "MISMATCH") != NULL);
    ASSERT_TRUE(strstr(result.report, "FILE_VERSION") != NULL);
}

/* ============================================================================
 * Null Safety Tests
 * ============================================================================ */

TEST(comparison, compare_null_documents) {
    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);
    
    int err = compare_documents(NULL, NULL, NMO_COMPARE_DEFAULT, &result);
    ASSERT_EQ(err, NMO_ERR_INVALID_ARGUMENT);
}

TEST(comparison, compare_null_result) {
    nmo_context_t *ctx = create_test_context();
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    
    int err = compare_documents(document, document, NMO_COMPARE_DEFAULT, NULL);
    ASSERT_EQ(err, NMO_ERR_INVALID_ARGUMENT);
    
    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(comparison, indexed_matcher_tiers_and_ambiguity) {
    nmo_context_t *ctx = create_test_context();
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document1 = nmo_document_create(ctx, NULL);
    nmo_document_t *document2 = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document1);
    ASSERT_NOT_NULL(document2);

    nmo_object_repository_t *repo1 = nmo_document_internal_repository(document1);
    nmo_object_repository_t *repo2 = nmo_document_internal_repository(document2);
    const nmo_allocator_t *allocator = nmo_context_get_allocator(ctx);

    /* Case 1: duplicate file_id in doc2 disambiguated by file_index (score 7 > 6). */
    nmo_object_t *a1 = create_test_object(allocator, 10, 41, "UniqueFileIdx");
    nmo_object_t *a2_wrong = create_test_object(allocator, 20, 41, "Other");
    nmo_object_t *a2_right = create_test_object(allocator, 21, 41, "UniqueFileIdx");
    ASSERT_NOT_NULL(a1);
    ASSERT_NOT_NULL(a2_wrong);
    ASSERT_NOT_NULL(a2_right);
    a1->file_id = 77; a1->file_index = 2;
    a2_wrong->file_id = 77; a2_wrong->file_index = 1;
    a2_right->file_id = 77; a2_right->file_index = 2;

    /* Case 2: fallback to (class_id, name) when file_id and id differ, plus ambiguity. */
    nmo_object_t *n1 = create_test_object(allocator, 11, 42, "UniqueByName");
    nmo_object_t *n2 = create_test_object(allocator, 22, 42, "UniqueByName");
    nmo_object_t *amb1 = create_test_object(allocator, 12, 43, "DupName");
    nmo_object_t *amb2a = create_test_object(allocator, 23, 43, "DupName");
    nmo_object_t *amb2b = create_test_object(allocator, 24, 43, "DupName");
    ASSERT_NOT_NULL(n1);
    ASSERT_NOT_NULL(n2);
    ASSERT_NOT_NULL(amb1);
    ASSERT_NOT_NULL(amb2a);
    ASSERT_NOT_NULL(amb2b);

    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo1, &a1));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo1, &n1));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo1, &amb1));

    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo2, &a2_wrong));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo2, &a2_right));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo2, &n2));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo2, &amb2a));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo2, &amb2b));

    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);
    ASSERT_EQ(NMO_OK, compare_documents(
        document1, document2,
        NMO_COMPARE_NAMES | NMO_COMPARE_CLASS_IDS | NMO_COMPARE_IGNORE_ORDER,
        &result));

    /* a1 matched a2_right (name matches), n1 matched n2 (name matches), amb1 reported ambiguous. */
    ASSERT_EQ(result.match, 0);
    ASSERT_EQ(result.objects_matched, 2u);
    ASSERT_TRUE(has_diff_type(&result, NMO_DIFF_OBJECT_MISSING));

    nmo_document_release(document1);
    nmo_document_release(document2);
    nmo_context_release(ctx);
}

/* ============================================================================
 * Test Registration
 * ============================================================================ */


typedef struct compare_allocator {
    nmo_allocator_t base;
    bool fail_next;
} compare_allocator_t;

static void *compare_alloc(void *user, size_t size, size_t align)
{
    compare_allocator_t *a = user;
    if (a->fail_next) {
        a->fail_next = false;
        return NULL;
    }
    return a->base.alloc(a->base.user_data, size, align);
}

static void compare_free(void *user, void *ptr)
{
    compare_allocator_t *a = user;
    a->base.free(a->base.user_data, ptr);
}

TEST(comparison, enumeration_failure_is_not_empty)
{
    compare_allocator_t a = {.base = nmo_allocator_default()};
    nmo_allocator_t allocator = {compare_alloc, compare_free, &a};
    nmo_context_t *ctx = create_test_context();
    nmo_document_t *empty = nmo_document_create(ctx, NULL);
    nmo_document_t *one = nmo_document_create(ctx, &(nmo_document_desc_t){.allocator = &allocator});
    nmo_object_id_t id;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        one, NMO_CID_OBJECT, "present", NMO_GUID_NULL, &id, NULL));
    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);
    a.fail_next = true;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_document_compare(one, empty, NMO_COMPARE_STRUCTURE, &result));
    ASSERT_FALSE(result.match);
    nmo_comparison_result_init(&result);
    a.fail_next = true;
    ASSERT_FALSE(nmo_document_compare_objects(empty, one, NMO_COMPARE_STRUCTURE, &result));
    ASSERT_FALSE(result.match);
    a.fail_next = true;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_document_optimize_meshes(one, NULL, NULL));
    nmo_comparison_result_init(&result);
    ASSERT_EQ(NMO_OK, nmo_document_compare(one, empty, NMO_COMPARE_STRUCTURE, &result));
    ASSERT_FALSE(result.match);
    ASSERT_EQ(1u, result.objects_compared);
    nmo_document_release(one);
    nmo_document_release(empty);
    nmo_context_release(ctx);
}

TEST(comparison, modifiers_keep_default_checks)
{
    nmo_context_t *ctx = create_test_context();
    nmo_document_t *one = nmo_document_create(ctx, NULL);
    nmo_document_t *empty = nmo_document_create(ctx, NULL);
    nmo_object_id_t id;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        one, NMO_CID_OBJECT, "present", NMO_GUID_NULL, &id, NULL));
    const nmo_compare_flags_t modifiers[] = {
        NMO_COMPARE_VERBOSE, NMO_COMPARE_IGNORE_ORDER,
        NMO_COMPARE_VERBOSE | NMO_COMPARE_IGNORE_ORDER
    };
    for (size_t i = 0; i < sizeof(modifiers) / sizeof(modifiers[0]); ++i) {
        nmo_comparison_result_t result;
        nmo_comparison_result_init(&result);
        ASSERT_EQ(NMO_OK, nmo_document_compare(one, empty, modifiers[i], &result));
        ASSERT_FALSE(result.match);
        ASSERT_EQ(1u, result.objects_compared);
        if (modifiers[i] & NMO_COMPARE_VERBOSE) ASSERT_TRUE(result.report[0] != '\0');
    }
    nmo_document_release(one);
    nmo_document_release(empty);
    nmo_context_release(ctx);
}

TEST(comparison, strict_checks_live_included_files)
{
    nmo_context_t *ctx = create_test_context();
    nmo_document_t *left = nmo_document_create(ctx, NULL);
    ASSERT_EQ(NMO_OK, nmo_document_internal_add_included_file(left, "data.bin", "abc", 3));
    const struct {
        const char *name;
        const char *data;
        bool match;
    } cases[] = {
        {NULL, NULL, false}, {"other.bin", "abc", false}, {"data.bin", "abcd", false},
        {"data.bin", "xyz", false}, {"data.bin", "abc", true}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        nmo_document_t *right = nmo_document_create(ctx, NULL);
        if (cases[i].name) {
            ASSERT_EQ(NMO_OK, nmo_document_internal_add_included_file_borrowed(
                right, cases[i].name, cases[i].data, (uint32_t)strlen(cases[i].data)));
        }
        nmo_comparison_result_t result;
        nmo_comparison_result_init(&result);
        ASSERT_EQ(NMO_OK, nmo_document_compare(left, right, NMO_COMPARE_STRICT, &result));
        ASSERT_EQ(cases[i].match, result.match);
        ASSERT_EQ(!cases[i].match, has_diff_type(&result, NMO_DIFF_SHADOW_DATA));
        ASSERT_EQ(NMO_OK, nmo_shadow_capture_included_files(
            nmo_document_internal_shadow_storage(right), "raw", 3));
        nmo_comparison_result_init(&result);
        ASSERT_EQ(NMO_OK, nmo_document_compare(left, right, NMO_COMPARE_STRICT, &result));
        ASSERT_FALSE(result.match);
        ASSERT_EQ(1, result.diff_count);
        nmo_document_release(right);
    }
    nmo_document_release(left);
    nmo_context_release(ctx);
}

TEST(comparison, unsaved_io_flags)
{
    nmo_context_t *ctx = create_test_context();
    nmo_document_t *docs[2];
    nmo_behaviorio_state_t *ports[2];
    for (int i = 0; i < 2; ++i) {
        docs[i] = nmo_document_create(ctx, NULL);
        nmo_object_id_t id;
        ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
            docs[i], NMO_CID_BEHAVIORIO, "Port", NMO_GUID_NULL, &id, NULL));
        nmo_object_t *obj = nmo_object_repository_find_by_id(
            nmo_document_internal_repository(docs[i]), id);
        ASSERT_NOT_NULL(obj);
        ports[i] = nmo_object_get_state(obj);
        ASSERT_NOT_NULL(ports[i]);
        ports[i]->has_flags = true;
        ports[i]->old_flags = i ? NMO_BEHAVIORIO_OLD_OUT : NMO_BEHAVIORIO_OLD_IN;
    }
    nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);
    ASSERT_FALSE(nmo_document_compare_objects(docs[0], docs[1], NMO_COMPARE_CHUNKS, &result));
    ASSERT_EQ(1, result.diff_count);
    ports[0]->old_flags = ports[1]->old_flags;
    nmo_comparison_result_init(&result);
    ASSERT_TRUE(nmo_document_compare_objects(docs[0], docs[1], NMO_COMPARE_CHUNKS, &result));
    nmo_document_release(docs[0]);
    nmo_document_release(docs[1]);
    nmo_context_release(ctx);
}

TEST(comparison, strict_checks_live_parameter_values)
{
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    nmo_context_t *ctx = create_test_context();
    nmo_document_t *docs[2] = {NULL, NULL};
    for (int i = 0; i < 2; ++i) {
        ASSERT_EQ(NMO_OK, nmo_document_load_file(
            ctx, NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"), NULL, &docs[i]));
    }
    nmo_comparison_result_t result;
    const nmo_object_id_t delay = 3;
    nmo_object_t *obj = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(docs[0]), delay);
    ASSERT_NOT_NULL(obj);
    const nmo_chunk_t *original = obj->chunk;
    for (int i = 0; i < 2; ++i) {
        nmo_document_edit_t *edit = NULL;
        ASSERT_EQ(NMO_OK, nmo_document_edit_begin(docs[i], "change delay", &edit));
        ASSERT_EQ(NMO_OK, nmo_object_edit_set_parameter_value(edit, delay, "12.5"));
        ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
        nmo_comparison_result_init(&result);
        ASSERT_EQ(NMO_OK, nmo_document_compare(docs[0], docs[1], NMO_COMPARE_STRICT, &result));
        ASSERT_EQ(i, result.match);
        ASSERT_EQ(1 - i, result.diff_count);
        if (i == 0) {
            ASSERT_EQ(delay, result.diffs[0].object_id);
            ASSERT_EQ(NMO_DIFF_OBJECT_CHUNK_DATA, result.diffs[0].type);
            nmo_comparison_result_init(&result);
            ASSERT_EQ(NMO_OK, nmo_document_compare(docs[0], docs[1], NMO_COMPARE_DEFAULT, &result));
            ASSERT_TRUE(result.match);
        }
        ASSERT_TRUE(original == obj->chunk);
    }
    nmo_document_release(docs[0]);
    nmo_document_release(docs[1]);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(comparison, strict_checks_live_parameter_values);
    REGISTER_TEST(comparison, unsaved_io_flags);
    REGISTER_TEST(comparison, modifiers_keep_default_checks);
    REGISTER_TEST(comparison, strict_checks_live_included_files);
    REGISTER_TEST(comparison, enumeration_failure_is_not_empty);
    REGISTER_TEST(comparison, chunk_class_metadata_is_compared);
    REGISTER_TEST(comparison, plugin_dependencies_are_compared);
    /* Result initialization */
    REGISTER_TEST(comparison, result_init);
    REGISTER_TEST(comparison, result_init_null_safe);
    
    /* Add diff */
    REGISTER_TEST(comparison, add_diff_basic);
    REGISTER_TEST(comparison, add_diff_overflow);
    REGISTER_TEST(comparison, add_diff_null_context);
    
    /* Document comparison */
    REGISTER_TEST(comparison, identical_empty_documents);
    REGISTER_TEST(comparison, different_file_versions);
    REGISTER_TEST(comparison, different_object_counts);
    REGISTER_TEST(comparison, documents_with_objects);
    REGISTER_TEST(comparison, different_object_names);
    REGISTER_TEST(comparison, ignore_order_matches_by_file_id);
    REGISTER_TEST(comparison, order_mismatch_reported_without_ignore_order);
    REGISTER_TEST(comparison, managers_match_by_guid_independent_of_order);
    
    /* Report generation */
    REGISTER_TEST(comparison, format_report_match);
    REGISTER_TEST(comparison, format_report_mismatch);
    
    /* Null safety */
    REGISTER_TEST(comparison, compare_null_documents);
    REGISTER_TEST(comparison, compare_null_result);
    REGISTER_TEST(comparison, indexed_matcher_tiers_and_ambiguity);
TEST_MAIN_END()

