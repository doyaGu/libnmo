#include "test_framework.h"
#include "../../src/document/document_internal.h"
#include "object/nmo_context.h"
#include "../../src/document/nmo_reference_resolver.h"

TEST(session_reference_resolver, ensure_and_reset) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *session = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(session);

    ASSERT_NULL(nmo_document_internal_get_reference_resolver(session));

    nmo_reference_resolver_t *resolver = nmo_document_internal_ensure_reference_resolver(session);
    ASSERT_NOT_NULL(resolver);
    ASSERT_EQ(resolver, nmo_document_internal_get_reference_resolver(session));

    nmo_document_internal_reset_reference_resolver(session);
    ASSERT_NULL(nmo_document_internal_get_reference_resolver(session));

    nmo_reference_resolver_t *resolver_again = nmo_document_internal_ensure_reference_resolver(session);
    ASSERT_NOT_NULL(resolver_again);
    ASSERT_EQ(resolver_again, nmo_document_internal_get_reference_resolver(session));

    nmo_document_release(session);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(session_reference_resolver, ensure_and_reset);
TEST_MAIN_END()

