#include "test_framework.h"
#include "object/nmo_context.h"
#include "../../src/document/document_internal.h"
#include "../../src/document/nmo_runtime_kernel.h"
#include "../../src/document/nmo_deserializer.h"
#include "../../src/document/nmo_reference_resolver.h"

/**
 * Loading a valid NMO file with NMO_LOAD_STRICT should succeed
 * (well-formed files have no unresolved references).
 */
TEST(strict_load, clean_file_succeeds) {
    TEST_REQUIRE_FIXTURE("Ballance/P_Modul_01.nmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_load_options_t opts = nmo_load_options_default();
    opts.flags |= NMO_LOAD_STRICT;

    nmo_runtime_report_t report = {0};
    int result = nmo_document_internal_load_file(document, NMO_TEST_DATA_FILE("Ballance/P_Modul_01.nmo"), &opts, &report);
    ASSERT_EQ(NMO_OK, result);

    /* Verify load stats show zero unresolved */
    nmo_runtime_load_stats_t stats = {0};
    if (nmo_document_get_runtime_load_stats(document, &stats) == NMO_OK) {
        ASSERT_EQ(0u, stats.references.unresolved);
    }

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/**
 * Non-strict loading with a valid file also succeeds (regression guard).
 */
TEST(strict_load, non_strict_default_succeeds) {
    TEST_REQUIRE_FIXTURE("Ballance/P_Modul_01.nmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_runtime_report_t report = {0};
    int result = nmo_document_internal_load_file(document, NMO_TEST_DATA_FILE("Ballance/P_Modul_01.nmo"), NULL, &report);
    ASSERT_EQ(NMO_OK, result);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/**
 * When unresolved references exist and NMO_LOAD_STRICT is set,
 * finalize_load must return NMO_ERR_VALIDATION_FAILED.
 *
 * Uses the low-level API to inject an unresolvable reference,
 * then calls finalize_load with STRICT options.
 */
TEST(strict_load, unresolved_refs_fails) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    /* Register a reference that cannot be resolved (no object with ID 99999) */
    nmo_reference_resolver_t *resolver = nmo_document_internal_ensure_reference_resolver(document);
    ASSERT_NOT_NULL(resolver);

    nmo_object_ref_t ref = {0};
    ref.id = 99999;
    ref.class_id = 1;
    nmo_reference_resolver_register_reference(resolver, &ref);

    /* Build a finalize_load request with STRICT */
    nmo_load_options_t opts = nmo_load_options_default();
    opts.flags |= NMO_LOAD_STRICT;

    nmo_runtime_request_t request;
    memset(&request, 0, sizeof(request));
    request.kind = NMO_RUNTIME_OP_LOAD;
    request.payload.load.options = &opts;

    nmo_runtime_report_t report = {0};
    int result = nmo_runtime_kernel_finalize_load(document, &request, &report);

    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, result);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/**
 * Same unresolved reference but without STRICT should succeed.
 */
TEST(strict_load, unresolved_refs_non_strict_succeeds) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_reference_resolver_t *resolver = nmo_document_internal_ensure_reference_resolver(document);
    ASSERT_NOT_NULL(resolver);

    nmo_object_ref_t ref = {0};
    ref.id = 99999;
    ref.class_id = 1;
    nmo_reference_resolver_register_reference(resolver, &ref);

    nmo_runtime_request_t request;
    memset(&request, 0, sizeof(request));
    request.kind = NMO_RUNTIME_OP_LOAD;
    /* No STRICT flag - options is NULL */

    nmo_runtime_report_t report = {0};
    int result = nmo_runtime_kernel_finalize_load(document, &request, &report);

    ASSERT_EQ(NMO_OK, result);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(strict_load, clean_file_succeeds);
    REGISTER_TEST(strict_load, non_strict_default_succeeds);
    REGISTER_TEST(strict_load, unresolved_refs_fails);
    REGISTER_TEST(strict_load, unresolved_refs_non_strict_succeeds);
TEST_MAIN_END()

