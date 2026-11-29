/**
 * @file test_object_summary_api.c
 * @brief Direct tests for app-level object summary API.
 */

#include "test_framework.h"
#include "nmo.h"

#include "object/nmo_object_summary.h"
#include "../../src/document/document_internal.h"
#include "type/nmo_reflection.h"
#include "yyjson.h"

#include <stdalign.h>
#include <string.h>

typedef struct summary_raw_array_state {
    uint32_t item_count;
    uint32_t *items;
    uint32_t swatch_count;
    uint32_t *swatches;
} summary_raw_array_state_t;

static const nmo_type_field_t summary_raw_array_fields[] = {
    NMO_FIELD(summary_raw_array_state_t, item_count, CKPGUID_UINT32),
    NMO_FIELD_PTR_ARRAY(summary_raw_array_state_t, items, item_count, CKPGUID_UINT32),
    NMO_FIELD(summary_raw_array_state_t, swatch_count, CKPGUID_UINT32),
    NMO_FIELD_ARRAY_COUNTED(
        summary_raw_array_state_t, swatches, swatch_count, 1, CKPGUID_COLOR),
};

static const nmo_guid_t summary_raw_array_guid = NMO_GUID_INIT(0x51A4E001u, 0x00000001u);

static yyjson_mut_val *find_summary_field(yyjson_mut_val *fields, const char *name) {
    yyjson_mut_arr_iter iter;
    yyjson_mut_arr_iter_init(fields, &iter);
    yyjson_mut_val *field = NULL;
    while ((field = yyjson_mut_arr_iter_next(&iter)) != NULL) {
        yyjson_mut_val *field_name = yyjson_mut_obj_get(field, "name");
        if (field_name && strcmp(yyjson_mut_get_str(field_name), name) == 0) {
            return field;
        }
    }
    return NULL;
}

static nmo_object_t *find_reflective_object(nmo_context_t *ctx, nmo_session_t *session) {
    nmo_object_t **objects = NULL;
    size_t count = 0;
    if (nmo_session_get_objects(session, &objects, &count) != NMO_OK || !objects || count == 0) {
        return NULL;
    }

    for (size_t i = 0; i < count; ++i) {
        nmo_object_t *obj = objects[i];
        if (!obj) {
            continue;
        }
        if (nmo_summary_has_reflection(ctx, nmo_object_get_class_id(obj))) {
            return obj;
        }
    }
    return NULL;
}

TEST(object_summary_api, summarize_to_text_and_json) {
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, NMO_TEST_DATA_FILE("Nop.cmo"), NULL, NULL, &document));
    nmo_session_t *session = nmo_document_internal_session(document);

    nmo_object_t *obj = find_reflective_object(ctx, session);
    ASSERT_NOT_NULL(obj);

    nmo_summary_output_t text_out = {
        .stream = stdout,
        .json_doc = NULL,
        .json_data = NULL,
        .is_json = false,
        .colorize = false,
        .ctx = ctx,
        .document = document,
    };
    ASSERT_TRUE(nmo_object_summary(obj, &text_out));

    yyjson_mut_doc *doc = yyjson_mut_doc_new(NULL);
    ASSERT_NOT_NULL(doc);
    yyjson_mut_val *data = yyjson_mut_obj(doc);
    ASSERT_NOT_NULL(data);
    yyjson_mut_doc_set_root(doc, data);

    nmo_summary_output_t json_out = {
        .stream = NULL,
        .json_doc = doc,
        .json_data = data,
        .is_json = true,
        .colorize = false,
        .ctx = ctx,
        .document = document,
    };
    ASSERT_TRUE(nmo_object_summary(obj, &json_out));

    yyjson_mut_val *class_id = yyjson_mut_obj_get(data, "class_id");
    yyjson_mut_val *class_name = yyjson_mut_obj_get(data, "class_name");
    yyjson_mut_val *type_guid = yyjson_mut_obj_get(data, "type_guid");
    yyjson_mut_val *type_name = yyjson_mut_obj_get(data, "type_name");
    yyjson_mut_val *has_reflection = yyjson_mut_obj_get(data, "has_reflection");
    ASSERT_NOT_NULL(class_id);
    ASSERT_TRUE(yyjson_mut_is_uint(class_id));
    ASSERT_NOT_NULL(class_name);
    ASSERT_TRUE(yyjson_mut_is_str(class_name));
    ASSERT_NOT_NULL(type_guid);
    ASSERT_TRUE(yyjson_mut_is_str(type_guid));
    ASSERT_NOT_NULL(type_name);
    ASSERT_TRUE(yyjson_mut_is_str(type_name));
    ASSERT_NOT_NULL(has_reflection);
    ASSERT_TRUE(yyjson_mut_is_bool(has_reflection));
    ASSERT_TRUE(yyjson_mut_get_bool(has_reflection));

    yyjson_mut_val *fields = yyjson_mut_obj_get(data, "fields");
    ASSERT_NOT_NULL(fields);

    yyjson_mut_doc_free(doc);
    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(object_summary_api, snapshot_raw_pointer_array_emits_full_items) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);

    nmo_type_descriptor_t desc = {
        .guid = summary_raw_array_guid,
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 0,
        .category = NMO_TYPE_CATEGORY_STRUCT,
        .flags = 0,
        .name = "SummaryRawArrayState",
        .description = NULL,
        .base_type = NMO_NULL_GUID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = (uint32_t)sizeof(summary_raw_array_state_t),
        .alignment = (uint32_t)alignof(summary_raw_array_state_t),
        .fields = summary_raw_array_fields,
        .field_count = sizeof(summary_raw_array_fields) / sizeof(summary_raw_array_fields[0]),
        .vtable = NULL,
        .creator_plugin_guid = NMO_NULL_GUID,
        .saver_manager = 0,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .version = 0,
        .min_compatible_version = 0,
        .ext = NULL,
    };
    nmo_status_t status = nmo_type_registry_begin_update(nmo_context_get_type_registry(ctx));
    ASSERT_EQ(NMO_OK, status);
    status = nmo_type_registry_register(nmo_context_get_type_registry(ctx), &desc);
    ASSERT_EQ(NMO_OK, status);

    uint32_t item_values[] = {10u, 20u};
    uint32_t swatch_values[] = {0xFFFF0000u, 0xFF00FF00u};
    summary_raw_array_state_t state = {
        .item_count = 2u,
        .items = item_values,
        .swatch_count = 2u,
        .swatches = swatch_values,
    };

    nmo_object_t *obj = nmo_object_create(NULL, 100u, 0);
    ASSERT_NOT_NULL(obj);
    ASSERT_EQ(NMO_OK, nmo_object_set_type_guid(obj, summary_raw_array_guid));
    ASSERT_EQ(NMO_OK, nmo_object_alloc_state(obj, sizeof(state)));
    memcpy(nmo_object_get_state(obj), &state, sizeof(state));

    yyjson_mut_doc *doc = yyjson_mut_doc_new(NULL);
    ASSERT_NOT_NULL(doc);
    yyjson_mut_val *data = yyjson_mut_obj(doc);
    ASSERT_NOT_NULL(data);
    yyjson_mut_doc_set_root(doc, data);

    nmo_summary_output_t json_out = {
        .stream = NULL,
        .json_doc = doc,
        .json_data = data,
        .is_json = true,
        .colorize = false,
        .ctx = ctx,
        .document = NULL,
    };
    ASSERT_TRUE(nmo_object_summary(obj, &json_out));

    yyjson_mut_val *type_name = yyjson_mut_obj_get(data, "type_name");
    ASSERT_NOT_NULL(type_name);
    ASSERT_STR_EQ("SummaryRawArrayState", yyjson_mut_get_str(type_name));
    yyjson_mut_val *type_guid = yyjson_mut_obj_get(data, "type_guid");
    ASSERT_NOT_NULL(type_guid);
    char guid_buf[32];
    nmo_guid_format(summary_raw_array_guid, guid_buf, sizeof(guid_buf));
    ASSERT_STR_EQ(guid_buf, yyjson_mut_get_str(type_guid));
    yyjson_mut_val *class_id = yyjson_mut_obj_get(data, "class_id");
    ASSERT_NOT_NULL(class_id);
    ASSERT_EQ(0u, yyjson_mut_get_uint(class_id));
    ASSERT_NULL(yyjson_mut_obj_get(data, "class_name"));
    yyjson_mut_val *has_reflection = yyjson_mut_obj_get(data, "has_reflection");
    ASSERT_NOT_NULL(has_reflection);
    ASSERT_TRUE(yyjson_mut_get_bool(has_reflection));

    yyjson_mut_val *fields = yyjson_mut_obj_get(data, "fields");
    ASSERT_NOT_NULL(fields);
    ASSERT_TRUE(yyjson_mut_is_arr(fields));
    yyjson_mut_val *items = find_summary_field(fields, "items");
    ASSERT_NOT_NULL(items);
    yyjson_mut_val *owner_type_guid = yyjson_mut_obj_get(items, "owner_type_guid");
    ASSERT_NOT_NULL(owner_type_guid);
    ASSERT_STR_EQ(guid_buf, yyjson_mut_get_str(owner_type_guid));
    yyjson_mut_val *kind = yyjson_mut_obj_get(items, "kind");
    ASSERT_NOT_NULL(kind);
    ASSERT_STR_EQ("array", yyjson_mut_get_str(kind));
    yyjson_mut_val *count = yyjson_mut_obj_get(items, "count");
    ASSERT_NOT_NULL(count);
    ASSERT_EQ(2u, yyjson_mut_get_uint(count));
    yyjson_mut_val *values = yyjson_mut_obj_get(items, "items");
    ASSERT_NOT_NULL(values);
    ASSERT_TRUE(yyjson_mut_is_arr(values));
    ASSERT_EQ(2u, yyjson_mut_arr_size(values));
    ASSERT_EQ(10u, yyjson_mut_get_uint(yyjson_mut_arr_get(values, 0)));
    ASSERT_EQ(20u, yyjson_mut_get_uint(yyjson_mut_arr_get(values, 1)));
    ASSERT_NULL(yyjson_mut_obj_get(items, "preview"));
    ASSERT_NULL(yyjson_mut_obj_get(items, "is_array"));
    ASSERT_NULL(yyjson_mut_obj_get(items, "value_str"));

    yyjson_mut_val *swatches = find_summary_field(fields, "swatches");
    ASSERT_NOT_NULL(swatches);
    yyjson_mut_val *swatch_items = yyjson_mut_obj_get(swatches, "items");
    ASSERT_NOT_NULL(swatch_items);
    ASSERT_EQ(2u, yyjson_mut_arr_size(swatch_items));
    ASSERT_TRUE(yyjson_mut_is_str(yyjson_mut_arr_get(swatch_items, 0)));
    ASSERT_TRUE(yyjson_mut_is_str(yyjson_mut_arr_get(swatch_items, 1)));
    yyjson_mut_val *swatch_raw = yyjson_mut_obj_get(swatches, "raw_hex");
    ASSERT_NOT_NULL(swatch_raw);
    ASSERT_EQ(16u, strlen(yyjson_mut_get_str(swatch_raw)));

    yyjson_mut_doc_free(doc);
    nmo_object_destroy(obj);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(object_summary_api, summarize_to_text_and_json);
    REGISTER_TEST(object_summary_api, snapshot_raw_pointer_array_emits_full_items);
TEST_MAIN_END()
