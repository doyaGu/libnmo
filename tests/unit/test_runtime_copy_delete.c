#include "test_framework.h"
#include "object/nmo_context.h"
#include "../../src/document/document_internal.h"

TEST(runtime_copy_delete, copy_then_delete_roundtrip) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t id = 0;
    nmo_runtime_report_t report = {0};
    ASSERT_EQ(
        NMO_OK,
        nmo_document_internal_create_object(document, 1, "copy-src", (nmo_guid_t){0, 0}, &id, &report));
    ASSERT_TRUE(id != 0);

    ASSERT_EQ(
        NMO_OK,
        nmo_document_internal_copy_objects(document, &id, 1, NMO_RUNTIME_REQUEST_DEFAULT, &report));
    ASSERT_EQ(1u, report.copied_objects);

    ASSERT_EQ(
        NMO_OK,
        nmo_document_internal_destroy_objects(document, &id, 1, NMO_RUNTIME_REQUEST_DEFAULT, &report));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(runtime_copy_delete, copy_then_delete_roundtrip);
TEST_MAIN_END()

