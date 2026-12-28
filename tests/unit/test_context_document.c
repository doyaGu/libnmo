/**
 * @file test_context_document.c
 * @brief Test suite for context and document
 */

#include "test_framework.h"
#include "document/nmo_document.h"
#include "document/nmo_document_load.h"
#include "object/nmo_context.h"
#include "../../src/document/document_internal.h"
#include "../../src/document/nmo_document_pipeline.h"
#include "type/nmo_type_system.h"
#include "type/nmo_operation_system.h"
#include "type/nmo_type_runtime.h"
#include "core/nmo_allocator.h"
#include "core/nmo_logger.h"
#include <stdio.h>
#include <stdlib.h>

static void *test_malloc_alloc(void *user_data, size_t size, size_t alignment) {
    (void)user_data;
    (void)alignment;
    return malloc(size);
}

static void test_malloc_free(void *user_data, void *ptr) {
    (void)user_data;
    free(ptr);
}

static void test_log_counter(void *user_data, nmo_log_level_t level, const char *message) {
    (void)level;
    (void)message;
    int *counter = (int *)user_data;
    (*counter)++;
}

/**
 * Test context creation with default settings
 */
TEST(context_document, create_default) {
    nmo_context_desc_t desc = {0};  // Zero-initialized for defaults
    nmo_context_t* ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    /* Check refcount */
    int refcount = nmo_context_get_refcount(ctx);
    ASSERT_EQ(1, refcount);

    /* Check that we have a type registry (replaces deprecated schema_registry) */
    nmo_type_registry_t* type_reg = nmo_context_get_type_registry(ctx);
    ASSERT_NOT_NULL(type_reg);
    nmo_operation_registry_t* op_reg = nmo_context_get_operation_registry(ctx);
    ASSERT_NOT_NULL(op_reg);

    const nmo_type_runtime_t *runtime = nmo_context_get_type_runtime(ctx);
    ASSERT_NOT_NULL(runtime);
    ASSERT_EQ(type_reg, runtime->types);
    ASSERT_EQ(op_reg, runtime->ops);

    /* Check allocator and logger */
    nmo_allocator_t* allocator = nmo_context_get_allocator(ctx);
    ASSERT_NOT_NULL(allocator);

    nmo_logger_t* logger = nmo_context_get_logger(ctx);
    ASSERT_NOT_NULL(logger);

    nmo_context_release(ctx);
}

/**
 * Test context creation with custom settings
 */
TEST(context_document, create_custom) {
    int alloc_tag = 123;
    int log_counter = 0;

    nmo_allocator_t allocator = nmo_allocator_custom(test_malloc_alloc, test_malloc_free, &alloc_tag);
    nmo_logger_t logger = nmo_logger_custom(test_log_counter, &log_counter, NMO_LOG_INFO);

    nmo_context_desc_t desc = {
        .allocator = &allocator,
        .logger = &logger,
        .thread_pool_size = 4
    };

    nmo_context_t* ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    /* Verify custom settings */
    nmo_allocator_t* ctx_allocator = nmo_context_get_allocator(ctx);
    ASSERT_NOT_NULL(ctx_allocator);
    ASSERT_NE(&allocator, ctx_allocator);
    ASSERT_EQ(allocator.alloc, ctx_allocator->alloc);
    ASSERT_EQ(allocator.free, ctx_allocator->free);
    ASSERT_EQ(allocator.user_data, ctx_allocator->user_data);

    nmo_logger_t* ctx_logger = nmo_context_get_logger(ctx);
    ASSERT_NOT_NULL(ctx_logger);
    ASSERT_NE(&logger, ctx_logger);
    ASSERT_EQ(logger.log, ctx_logger->log);
    ASSERT_EQ(logger.user_data, ctx_logger->user_data);
    ASSERT_EQ(logger.level, ctx_logger->level);

    /* Mutating the original desc structs should not affect the context */
    logger.level = NMO_LOG_ERROR;
    allocator.user_data = NULL;
    ASSERT_EQ(NMO_LOG_INFO, ctx_logger->level);
    ASSERT_EQ(&alloc_tag, ctx_allocator->user_data);

    /* Logger switching should replace the logger callback */
    ASSERT_EQ(&test_log_counter, ctx_logger->log);
    nmo_context_enable_logging(ctx, 0);
    ctx_logger = nmo_context_get_logger(ctx);
    ASSERT_NE(&test_log_counter, ctx_logger->log);
    nmo_context_enable_logging(ctx, 1);
    ctx_logger = nmo_context_get_logger(ctx);
    ASSERT_NE(&test_log_counter, ctx_logger->log);

    /* Setting log level should take effect */
    nmo_context_set_log_level(ctx, NMO_LOG_ERROR);
    ctx_logger = nmo_context_get_logger(ctx);
    ASSERT_EQ(NMO_LOG_ERROR, ctx_logger->level);

    nmo_context_release(ctx);
}

/**
 * Test context reference counting
 */
TEST(context_document, refcounting) {
    nmo_context_desc_t desc = {0};  // Zero-initialized for defaults
    nmo_context_t* ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    int refcount = nmo_context_get_refcount(ctx);
    ASSERT_EQ(1, refcount);

    /* Retain */
    nmo_context_retain(ctx);
    refcount = nmo_context_get_refcount(ctx);
    ASSERT_EQ(2, refcount);

    /* Retain again */
    nmo_context_retain(ctx);
    refcount = nmo_context_get_refcount(ctx);
    ASSERT_EQ(3, refcount);

    /* Release (should not destroy) */
    nmo_context_release(ctx);
    refcount = nmo_context_get_refcount(ctx);
    ASSERT_EQ(2, refcount);

    /* Release again (should not destroy) */
    nmo_context_release(ctx);
    refcount = nmo_context_get_refcount(ctx);
    ASSERT_EQ(1, refcount);

    /* Final release (should destroy) */
    nmo_context_release(ctx);
}

/**
 * Test document creation
 */
TEST(context_document, document_create) {
    nmo_context_desc_t desc = {0};  // Zero-initialized for defaults
    nmo_context_t* ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t* document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    /* Verify document retains context */
    nmo_context_t* retained_ctx = nmo_document_get_context(document);
    ASSERT_EQ(ctx, retained_ctx);

    /* Verify document has arena */
    nmo_arena_t* arena = nmo_document_internal_arena(document);
    ASSERT_NOT_NULL(arena);

    /* Verify document has repository */
    nmo_object_repository_t* repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/**
 * Test document retain/release behavior for context
 */
TEST(context_document, document_retains_context) {
    nmo_context_desc_t desc = {0};  // Zero-initialized for defaults
    nmo_context_t* ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    int initial_refcount = nmo_context_get_refcount(ctx);
    ASSERT_EQ(1, initial_refcount);

    nmo_document_t* document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    /* Document creation retains one reference */
    int refcount_after_document = nmo_context_get_refcount(ctx);
    ASSERT_EQ(2, refcount_after_document);

    nmo_document_release(document);

    /* Releasing the document releases its reference */
    int refcount_after_destroy = nmo_context_get_refcount(ctx);
    ASSERT_EQ(1, refcount_after_destroy);

    nmo_context_release(ctx);
}

/**
 * Test multiple documents with same context
 */
TEST(context_document, multiple_documents) {
    nmo_context_desc_t desc = {0};  // Zero-initialized for defaults
    nmo_context_t* ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t* document1 = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document1);

    nmo_document_t* document2 = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document2);

    nmo_document_t* document3 = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document3);

    /* All documents should share the same context */
    ASSERT_EQ(ctx, nmo_document_get_context(document1));
    ASSERT_EQ(ctx, nmo_document_get_context(document2));
    ASSERT_EQ(ctx, nmo_document_get_context(document3));

    /* But each should have its own arena and repository */
    nmo_arena_t* arena1 = nmo_document_internal_arena(document1);
    nmo_arena_t* arena2 = nmo_document_internal_arena(document2);
    nmo_arena_t* arena3 = nmo_document_internal_arena(document3);

    ASSERT_NE(arena1, arena2);
    ASSERT_NE(arena2, arena3);
    ASSERT_NE(arena1, arena3);

    nmo_object_repository_t* repo1 = nmo_document_internal_repository(document1);
    nmo_object_repository_t* repo2 = nmo_document_internal_repository(document2);
    nmo_object_repository_t* repo3 = nmo_document_internal_repository(document3);

    ASSERT_NE(repo1, repo2);
    ASSERT_NE(repo2, repo3);
    ASSERT_NE(repo1, repo3);

    nmo_document_release(document1);
    nmo_document_release(document2);
    nmo_document_release(document3);
    nmo_context_release(ctx);
}

/**
 * Test document file info
 */
TEST(context_document, document_file_info) {
    nmo_context_desc_t desc = {0};  // Zero-initialized for defaults
    nmo_context_t* ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t* document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    /* Get default file info (should be all zeros) */
    nmo_file_info_t info = nmo_document_get_file_info(document);
    ASSERT_EQ(0, info.file_version);
    ASSERT_EQ(0, info.file_version2);
    ASSERT_EQ(0, info.product_version);
    ASSERT_EQ(0, info.product_build);
    ASSERT_EQ(0, info.object_count);

    /* Set file info */
    nmo_file_info_t new_info = {
        .file_version = 8,
        .file_version2 = 1,
        .ck_version = 0x13022002,
        .product_version = 0x01020304,
        .product_build = 0x55667788,
        .file_size = 12345,
        .object_count = 42,
        .manager_count = 3,
        .write_mode = 0x01
    };

    int result = nmo_document_internal_set_file_info(document, &new_info);
    ASSERT_EQ(NMO_OK, result);

    /* Verify file info was set */
    info = nmo_document_get_file_info(document);
    ASSERT_EQ(8, info.file_version);
    ASSERT_EQ(1, info.file_version2);
    ASSERT_EQ(0x13022002, info.ck_version);
    ASSERT_EQ(0x01020304, info.product_version);
    ASSERT_EQ(0x55667788, info.product_build);
    ASSERT_EQ(12345, info.file_size);
    ASSERT_EQ(42, info.object_count);
    ASSERT_EQ(3, info.manager_count);
    ASSERT_EQ(0x01, info.write_mode);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/**
 * Test context/document with NULL inputs
 */
TEST(context_document, null_inputs) {
    /* NULL context descriptor is valid */
    nmo_context_desc_t desc = {0};  // Zero-initialized for defaults
    nmo_context_t* ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);
    nmo_context_release(ctx);

    /* NULL context for document creation should fail */
    nmo_document_t* document = nmo_document_create(NULL, NULL);
    ASSERT_NULL(document);

    /* NULL context retain/release should be safe */
    nmo_context_retain(NULL);
    nmo_context_release(NULL);

    /* NULL document destroy should be safe */
    nmo_document_release(NULL);
}

/**
 * Test type registry access from context (replaces deprecated schema_registry_access)
 */
TEST(context_document, type_registry_access) {
    nmo_context_desc_t desc = {0};  // Zero-initialized for defaults
    nmo_context_t* ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_type_registry_t* registry = nmo_context_get_type_registry(ctx);
    ASSERT_NOT_NULL(registry);

    /* Registry should be shared across all documents using this context */
    nmo_document_t* document1 = nmo_document_create(ctx, NULL);
    nmo_document_t* document2 = nmo_document_create(ctx, NULL);

    nmo_context_t* ctx1 = nmo_document_get_context(document1);
    nmo_context_t* ctx2 = nmo_document_get_context(document2);

    nmo_type_registry_t* reg1 = nmo_context_get_type_registry(ctx1);
    nmo_type_registry_t* reg2 = nmo_context_get_type_registry(ctx2);

    ASSERT_EQ(registry, reg1);
    ASSERT_EQ(registry, reg2);

    nmo_document_release(document1);
    nmo_document_release(document2);
    nmo_context_release(ctx);
}

TEST(context_document, operation_registry_access) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_operation_registry_t *registry = nmo_context_get_operation_registry(ctx);
    ASSERT_NOT_NULL(registry);

    nmo_document_t *document1 = nmo_document_create(ctx, NULL);
    nmo_document_t *document2 = nmo_document_create(ctx, NULL);

    nmo_context_t *ctx1 = nmo_document_get_context(document1);
    nmo_context_t *ctx2 = nmo_document_get_context(document2);

    nmo_operation_registry_t *reg1 = nmo_context_get_operation_registry(ctx1);
    nmo_operation_registry_t *reg2 = nmo_context_get_operation_registry(ctx2);

    ASSERT_EQ(registry, reg1);
    ASSERT_EQ(registry, reg2);

    nmo_document_release(document1);
    nmo_document_release(document2);
    nmo_context_release(ctx);
}

/* A document lives until its last holder lets go */
TEST(context_document, document_release_frees_after_last_holder) {
    nmo_allocator_stats_t stats = {0};
    nmo_allocator_tracking_t tracking;
    nmo_allocator_t allocator = nmo_allocator_tracking_init(&tracking, nmo_allocator_default(), &stats);
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document = nmo_document_create(ctx, &(nmo_document_desc_t){.allocator = &allocator});
    ASSERT_NOT_NULL(document);
    ASSERT_EQ(document, nmo_document_retain(document));
    nmo_document_release(document);
    ASSERT_NOT_NULL(nmo_document_get_repository(document));
    ASSERT_TRUE(stats.current_bytes > 0);

    nmo_document_release(document);
    ASSERT_EQ(0u, stats.current_bytes);
    ASSERT_EQ(stats.total_allocations, stats.total_frees);
    nmo_document_release(NULL);
    nmo_context_release(ctx);
}

/* Everything a document allocates comes from its descriptor's allocator */
TEST(context_document, document_uses_its_descriptor_allocator) {
    nmo_allocator_stats_t stats = {0};
    nmo_allocator_tracking_t tracking;
    nmo_allocator_t allocator = nmo_allocator_tracking_init(&tracking, nmo_allocator_default(), &stats);
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document = nmo_document_create(
        ctx, &(nmo_document_desc_t){.allocator = &allocator, .arena_block_size = 4096});
    ASSERT_NOT_NULL(document);
    const size_t small_allocated = stats.current_bytes;
    ASSERT_TRUE(small_allocated > 0);
    nmo_document_release(document);
    ASSERT_EQ(0u, stats.current_bytes);

    /* The default arena block is far larger than the one asked for above. */
    document = nmo_document_create(ctx, &(nmo_document_desc_t){.allocator = &allocator});
    ASSERT_NOT_NULL(document);
    ASSERT_TRUE(stats.current_bytes > small_allocated + 512u * 1024u);
    nmo_document_release(document);
    ASSERT_EQ(0u, stats.current_bytes);
    nmo_context_release(ctx);
}

/* A borrowing document leaves the context's count alone; a default one holds it */
TEST(context_document, document_borrow_context_takes_no_reference) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    const int initial = nmo_context_get_refcount(ctx);

    nmo_document_t *borrowing = nmo_document_create(ctx, &(nmo_document_desc_t){.borrow_context = true});
    ASSERT_NOT_NULL(borrowing);
    ASSERT_EQ(initial, nmo_context_get_refcount(ctx));
    nmo_document_release(borrowing);
    ASSERT_EQ(initial, nmo_context_get_refcount(ctx));

    nmo_document_t *holding = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(holding);
    ASSERT_EQ(initial + 1, nmo_context_get_refcount(ctx));
    nmo_document_release(holding);
    ASSERT_EQ(initial, nmo_context_get_refcount(ctx));
    nmo_context_release(ctx);
}

/* A descriptor's file info is the new document's */
TEST(context_document, document_desc_sets_initial_file_info) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    const nmo_file_info_t info = {.file_version = 9u, .ck_version = 0x13022002u};

    nmo_document_t *document = nmo_document_create(ctx, &(nmo_document_desc_t){.file_info = &info});
    ASSERT_NOT_NULL(document);
    nmo_file_info_t got = nmo_document_get_file_info(document);
    ASSERT_EQ(9u, got.file_version);
    ASSERT_EQ(0x13022002u, got.ck_version);
    nmo_document_release(document);

    document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    ASSERT_EQ(0u, nmo_document_get_file_info(document).file_version);
    nmo_document_release(document);
    nmo_context_release(ctx);
}

static nmo_status_t setup_catalog(nmo_type_registry_t *types, nmo_operation_registry_t *ops,
                                  void *user)
{
    int *calls = user;
    ++*calls;
    if (!ops || ops->finalized)
        return NMO_ERR_INVALID_STATE;
    const nmo_type_descriptor_t extra = {
        .guid = NMO_GUID(0x4e4d4607, 42), .name = "FixtureWord",
        .category = NMO_TYPE_CATEGORY_SCALAR, .size = 4, .alignment = 4
    };
    nmo_status_t status = nmo_type_registry_register(types, &extra);
    return *calls == 1 ? NMO_ERR_INVALID_ARGUMENT : status;
}

TEST(context_document, catalog_before_finalize) {
    int calls = 0;
    ASSERT_NULL(nmo_context_create_with_catalog(NULL, setup_catalog, &calls));
    ASSERT_EQ(1, calls);
    nmo_context_t *ctx = nmo_context_create_with_catalog(NULL, setup_catalog, &calls);
    ASSERT_NOT_NULL(ctx);
    ASSERT_EQ(2, calls);
    ASSERT_NOT_NULL(nmo_type_registry_find_by_name(nmo_context_get_type_registry(ctx), "FixtureWord"));
    ASSERT_TRUE(nmo_context_get_operation_registry(ctx)->finalized);
    nmo_context_release(ctx);
    ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    ASSERT_NULL(nmo_type_registry_find_by_name(nmo_context_get_type_registry(ctx), "FixtureWord"));
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(context_document, catalog_before_finalize);
    REGISTER_TEST(context_document, create_default);
    REGISTER_TEST(context_document, create_custom);
    REGISTER_TEST(context_document, refcounting);
    REGISTER_TEST(context_document, document_create);
    REGISTER_TEST(context_document, document_retains_context);
    REGISTER_TEST(context_document, multiple_documents);
    REGISTER_TEST(context_document, document_file_info);
    REGISTER_TEST(context_document, null_inputs);
    REGISTER_TEST(context_document, type_registry_access);
    REGISTER_TEST(context_document, operation_registry_access);
    REGISTER_TEST(context_document, document_release_frees_after_last_holder);
    REGISTER_TEST(context_document, document_uses_its_descriptor_allocator);
    REGISTER_TEST(context_document, document_borrow_context_takes_no_reference);
    REGISTER_TEST(context_document, document_desc_sets_initial_file_info);
TEST_MAIN_END()

