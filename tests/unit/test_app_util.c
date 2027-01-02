/**
 * @file test_app_util.c
 * @brief Tests for app utility helpers migrated from tools.
 */

#include "test_framework.h"
#include "nmo.h"

#include "../../src/document/document_internal.h"
#include "../../src/export/export_json_util_internal.h"
#include "core/nmo_hex.h"
#include "core/nmo_path.h"
#include "core/nmo_utils.h"
#include "type/nmo_type_query.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "yyjson.h"

#include <stdlib.h>
#include <string.h>

TEST(app_util, document_open_close) {
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    nmo_context_t *ctx = NULL;
    nmo_document_t *document = NULL;
    char errbuf[256] = {0};

    bool ok = nmo_document_internal_open_file_with_context(
        NMO_TEST_DATA_FILE("Nop.cmo"), &ctx, &document, errbuf, sizeof(errbuf));
    ASSERT_TRUE(ok);
    ASSERT_NOT_NULL(ctx);
    ASSERT_NOT_NULL(document);

    nmo_document_internal_close_with_context(ctx, document);
}

TEST(app_util, document_open_invalid_args) {
    nmo_context_t *ctx = NULL;
    nmo_document_t *document = NULL;
    char errbuf[64] = {0};

    bool ok = nmo_document_internal_open_file_with_context(NULL, &ctx, &document, errbuf, sizeof(errbuf));
    ASSERT_FALSE(ok);
    ASSERT_STR_EQ("Invalid arguments", errbuf);
}

TEST(app_util, type_query_roundtrip) {
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);

    const char *name = nmo_type_query_class_name_from_id(nmo_context_get_type_registry(ctx), NMO_CID_OBJECT);
    ASSERT_NOT_NULL(name);
    ASSERT_TRUE(name[0] != '\0');

    nmo_class_id_t class_id = nmo_type_query_class_id_from_name(nmo_context_get_type_registry(ctx), name);
    ASSERT_EQ(NMO_CID_OBJECT, class_id);

    ASSERT_TRUE(nmo_type_query_class_is_derived_from(nmo_context_get_type_registry(ctx), NMO_CID_CAMERA, NMO_CID_OBJECT));
    ASSERT_FALSE(nmo_type_query_class_is_derived_from(nmo_context_get_type_registry(ctx), NMO_CID_OBJECT, NMO_CID_CAMERA));

    nmo_document_t *document = nmo_document_internal_load(ctx, NMO_TEST_DATA_FILE("Nop.cmo"));
    ASSERT_NOT_NULL(document);

    nmo_object_t **objects = NULL;
    size_t object_count = 0;
    ASSERT_EQ(NMO_OK, nmo_document_internal_get_objects(document, &objects, &object_count));
    ASSERT_NOT_NULL(objects);
    ASSERT_TRUE(object_count > 0);

    nmo_type_registry_t *registry = nmo_context_get_type_registry(ctx);
    ASSERT_NOT_NULL(registry);

    nmo_object_t *obj = objects[0];
    ASSERT_TRUE(nmo_type_query_object_is_derived_from_guid(registry, obj, CKPGUID_OBJECT));
    ASSERT_NOT_NULL(nmo_type_query_object_get_ancestor_state_by_guid(registry, obj, CKPGUID_OBJECT));

    nmo_document_release(document);

    nmo_context_release(ctx);
}

TEST(app_util, type_query_prefers_explicit_object_type) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_type_registry_t *registry = nmo_context_get_type_registry(ctx);
    ASSERT_NOT_NULL(registry);

    nmo_object_t *obj = nmo_object_create(NULL, 1u, 0);
    ASSERT_NOT_NULL(obj);
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(obj, CKPGUID_CAMERA));
    ASSERT_EQ(NMO_OK, nmo_object_alloc_state(obj, 1u));

    const nmo_type_descriptor_t *type =
        nmo_type_query_find_for_object(registry, obj);
    ASSERT_NOT_NULL(type);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_CAMERA, type->guid));
    ASSERT_TRUE(nmo_type_query_object_is_derived_from_guid(
        registry, obj, CKPGUID_OBJECT));
    ASSERT_TRUE(nmo_type_query_object_is_derived_from_class(
        registry, obj, NMO_CID_3DENTITY));
    ASSERT_FALSE(nmo_type_query_object_is_derived_from_class(
        registry, obj, NMO_CID_MESH));
    ASSERT_EQ(nmo_object_get_state(obj),
              nmo_type_query_object_get_ancestor_state_by_guid(
                  registry, obj, CKPGUID_OBJECT));

    nmo_object_destroy(obj);
    nmo_context_release(ctx);
}

TEST(app_util, ref_class_check_uses_explicit_object_type) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_allocator_t allocator = nmo_allocator_default();
    nmo_object_repository_t *repository =
        nmo_object_repository_create(&allocator);
    ASSERT_NOT_NULL(repository);

    nmo_object_t *target = nmo_object_create(&allocator, 7u, 0);
    ASSERT_NOT_NULL(target);
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(target, CKPGUID_CAMERA));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repository, &target));
    ASSERT_NULL(target);

    nmo_ref_t ref = nmo_ref_from_id(7u);
    nmo_ref_check_class(
        &ref, repository, nmo_context_get_type_registry(ctx),
        NMO_CID_3DENTITY);
    ASSERT_EQ(NMO_REF_RESOLVED, ref.state);

    nmo_ref_check_class(
        &ref, repository, nmo_context_get_type_registry(ctx), NMO_CID_MESH);
    ASSERT_EQ(NMO_REF_CLASS_MISMATCH, ref.state);

    nmo_object_repository_destroy(repository);
    nmo_context_release(ctx);
}

TEST(app_util, type_query_falls_back_from_unknown_explicit_type) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_type_registry_t *registry = nmo_context_get_type_registry(ctx);
    ASSERT_NOT_NULL(registry);

    nmo_object_t *obj = nmo_object_create(NULL, 1u, NMO_CID_OBJECT);
    ASSERT_NOT_NULL(obj);
    const nmo_guid_t unknown_guid = NMO_GUID_INIT(0xF00DBAAAu, 0x13572468u);
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(obj, unknown_guid));

    const nmo_type_descriptor_t *type =
        nmo_type_query_find_for_object(registry, obj);
    ASSERT_NOT_NULL(type);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_OBJECT, type->guid));

    nmo_object_destroy(obj);
    nmo_context_release(ctx);
}

TEST(app_util, json_util_sanitizes_invalid_utf8) {
    yyjson_mut_doc *doc = yyjson_mut_doc_new(NULL);
    ASSERT_NOT_NULL(doc);

    yyjson_mut_val *root = yyjson_mut_obj(doc);
    ASSERT_NOT_NULL(root);
    yyjson_mut_doc_set_root(doc, root);

    const char invalid_name[] = { 'A', '\xFF', 'B', '\0' };
    ASSERT_TRUE(nmo_json_add_str_safe(doc, root, "name", invalid_name));

    yyjson_mut_val *name = yyjson_mut_obj_get(root, "name");
    yyjson_mut_val *raw_hex = yyjson_mut_obj_get(root, "name_raw_hex");
    yyjson_mut_val *raw_len = yyjson_mut_obj_get(root, "name_raw_len");
    ASSERT_NOT_NULL(name);
    ASSERT_NOT_NULL(raw_hex);
    ASSERT_NOT_NULL(raw_len);

    yyjson_mut_doc_free(doc);
}

TEST(app_util, hex_util_roundtrip) {
    char byte_hex[2] = {0};
    nmo_hex_write_byte(byte_hex, 0xAF, true);
    ASSERT_EQ('A', byte_hex[0]);
    ASSERT_EQ('F', byte_hex[1]);

    const uint8_t bytes[] = {0x00, 0x12, 0xAB, 0xFF};
    char *hex = nmo_hex_bytes_to_string(bytes, sizeof(bytes), true);
    ASSERT_NOT_NULL(hex);
    ASSERT_STR_EQ("0012ABFF", hex);
    free(hex);
}

TEST(app_util, text_escape_bytes) {
    char *copy = nmo_text_strdup_or_empty(NULL);
    ASSERT_NOT_NULL(copy);
    ASSERT_STR_EQ("", copy);
    free(copy);

    const char raw[] = {'A', '\n', 'B', '\xFF', '\0'};
    char *escaped = nmo_text_escape_bytes(raw);
    ASSERT_NOT_NULL(escaped);
    ASSERT_STR_EQ("A\\x0AB\\xFF", escaped);
    free(escaped);

    const char ctrl[] = {0x01, 0x7F, '\0'};
    char *escaped_ctrl = nmo_text_escape_bytes(ctrl);
    ASSERT_NOT_NULL(escaped_ctrl);
    ASSERT_STR_EQ("\\x01\\x7F", escaped_ctrl);
    free(escaped_ctrl);
}

TEST(app_util, text_copy_and_printf) {
    char *prefix = nmo_text_copy("abcdef", 3);
    ASSERT_NOT_NULL(prefix);
    ASSERT_STR_EQ("abc", prefix);
    free(prefix);

    char *empty = nmo_text_copy("", 0);
    ASSERT_NOT_NULL(empty);
    ASSERT_STR_EQ("", empty);
    free(empty);

    char *null_empty = nmo_text_copy(NULL, 0);
    ASSERT_NOT_NULL(null_empty);
    ASSERT_STR_EQ("", null_empty);
    free(null_empty);

    ASSERT_NULL(nmo_text_copy(NULL, 4));
    ASSERT_NULL(nmo_text_copy("abc", SIZE_MAX));

    char *formatted = nmo_text_printf("%s:%d", "nmo", 42);
    ASSERT_NOT_NULL(formatted);
    ASSERT_STR_EQ("nmo:42", formatted);
    free(formatted);

    char *empty_fmt = nmo_text_printf("%s", "");
    ASSERT_NOT_NULL(empty_fmt);
    ASSERT_STR_EQ("", empty_fmt);
    free(empty_fmt);

    const char *null_fmt = NULL;
    ASSERT_NULL(nmo_text_printf(null_fmt));
}

TEST(app_util, path_basename) {
    ASSERT_STR_EQ("", nmo_path_basename(NULL));
    ASSERT_STR_EQ("", nmo_path_basename(""));
    ASSERT_STR_EQ("file.cmo", nmo_path_basename("C:\\tmp\\file.cmo"));
    ASSERT_STR_EQ("abc.nmo", nmo_path_basename("/var/data/abc.nmo"));
    ASSERT_STR_EQ("", nmo_path_basename("C:\\tmp\\"));
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(app_util, document_open_close);
    REGISTER_TEST(app_util, document_open_invalid_args);
    REGISTER_TEST(app_util, type_query_roundtrip);
    REGISTER_TEST(app_util, type_query_prefers_explicit_object_type);
    REGISTER_TEST(app_util, ref_class_check_uses_explicit_object_type);
    REGISTER_TEST(app_util, type_query_falls_back_from_unknown_explicit_type);
    REGISTER_TEST(app_util, json_util_sanitizes_invalid_utf8);
    REGISTER_TEST(app_util, hex_util_roundtrip);
    REGISTER_TEST(app_util, text_escape_bytes);
    REGISTER_TEST(app_util, text_copy_and_printf);
    REGISTER_TEST(app_util, path_basename);
TEST_MAIN_END()
