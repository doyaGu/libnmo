/**
 * @file test_document_objects.c
 * @brief The objects of a document by id
 */

#include "../test_framework.h"

#include "document/nmo_document_edit.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_objects.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_context.h"
#include "object/nmo_object_edit.h"
#include "../../src/document/nmo_deserializer.h"
#include "yyjson.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define BOX "data/Ballance/P_Box.nmo"

static nmo_document_t *load(nmo_context_t *ctx, nmo_load_profile_t profile)
{
    nmo_load_options_t options = nmo_load_options_default();
    options.profile = profile;
    nmo_document_t *document = NULL;
    return nmo_document_load_file(ctx, BOX, &options, &document) == NMO_OK ? document : NULL;
}

/* The value of a field in an object's JSON, as text: "" when absent */
static void field_value(nmo_document_t *document, nmo_object_id_t id, const char *name,
                        char *out, size_t size)
{
    out[0] = '\0';
    char *json = NULL;
    size_t length = 0;
    if (nmo_document_object_json(document, id, &json, &length) != NMO_OK) return;
    yyjson_doc *doc = yyjson_read(json, length, 0);
    yyjson_val *field;
    size_t i, max;
    yyjson_arr_foreach(yyjson_obj_get(yyjson_doc_get_root(doc), "fields"), i, max, field) {
        if (strcmp(yyjson_get_str(yyjson_obj_get(field, "name")), name) == 0) {
            yyjson_val *value = yyjson_obj_get(field, "value");
            if (yyjson_is_int(value)) snprintf(out, size, "%lld", (long long)yyjson_get_sint(value));
            else if (yyjson_is_str(value)) snprintf(out, size, "%s", yyjson_get_str(value));
        }
    }
    yyjson_doc_free(doc);
    nmo_document_free_json(json);
}

static const char priority_five[] =
    "{\"objects\":[{\"id\":%u,\"class_name\":\"CK3dObject\",\"name\":\"P_Box_MF\","
    "\"fields\":[{\"name\":\"priority\",\"owner_type_guid\":\"{71D80779-402F42F3}\","
    "\"type_guid\":\"{5A5716FD-44E276D7}\",\"kind\":\"scalar\",\"value\":5}]}]}";

TEST(document_objects, names_classes_fields_and_edits_by_id)
{
    TEST_REQUIRE_FILE(BOX);
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){ .data_dir = NMO_TEST_DATA_DIR });
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = load(ctx, NMO_LOAD_PROFILE_FULL);
    ASSERT_NOT_NULL(document);

    const size_t count = nmo_document_object_count(document);
    ASSERT_EQ(6u, count);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_document_object_at(document, count));
    nmo_object_id_t box = NMO_OBJECT_ID_NONE;
    for (size_t i = 0; i < count; ++i) {
        const nmo_object_id_t id = nmo_document_object_at(document, i);
        ASSERT_TRUE(id != NMO_OBJECT_ID_NONE);
        if (nmo_document_object_class(document, id) == NMO_CID_3DOBJECT) box = id;
    }
    ASSERT_TRUE(box != NMO_OBJECT_ID_NONE);
    ASSERT_STR_EQ("P_Box_MF", nmo_document_object_name(document, box));
    ASSERT_STR_EQ("CK3dObject", nmo_document_class_name(document, NMO_CID_3DOBJECT));
    ASSERT_EQ((nmo_class_id_t)NMO_CID_3DENTITY, nmo_document_class_id(document, "CK3dEntity"));
    ASSERT_EQ(0u, nmo_document_class_id(document, "NoSuchClass"));
    ASSERT_TRUE(nmo_document_class_is_derived(document, NMO_CID_3DOBJECT, NMO_CID_3DENTITY));
    ASSERT_TRUE(nmo_document_class_is_derived(document, NMO_CID_3DOBJECT, NMO_CID_3DOBJECT));
    ASSERT_FALSE(nmo_document_class_is_derived(document, NMO_CID_MESH, NMO_CID_3DENTITY));

    char value[128];
    field_value(document, box, "priority", value, sizeof(value));
    ASSERT_STR_EQ("0", value);
    char edit[512];
    snprintf(edit, sizeof(edit), priority_five, (unsigned)box);
    size_t written = 0;
    ASSERT_EQ(NMO_OK, nmo_document_import_json(document, edit, strlen(edit), &written));
    ASSERT_EQ(1u, written);
    field_value(document, box, "priority", value, sizeof(value));
    ASSERT_STR_EQ("5", value);

    /* An id that names no object */
    const nmo_object_id_t missing = 0x7FFFFFFFu;
    ASSERT_NULL(nmo_document_object_name(document, missing));
    ASSERT_EQ(0u, nmo_document_object_class(document, missing));
    char *json = (char *)1;
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_document_object_json(document, missing, &json, NULL));
    ASSERT_NULL(json);
    nmo_document_free_json(NULL);
    ASSERT_EQ(0u, nmo_document_object_count(NULL));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_objects, a_partial_document_is_not_edited)
{
    TEST_REQUIRE_FILE(BOX);
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){ .data_dir = NMO_TEST_DATA_DIR });
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = load(ctx, NMO_LOAD_PROFILE_OBJECTS);
    ASSERT_NOT_NULL(document);
    char edit[512];
    snprintf(edit, sizeof(edit), priority_five, 5u);
    size_t written = 99;
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_document_import_json(document, edit, strlen(edit), &written));
    ASSERT_EQ(0u, written);
    /* Its objects have no state until one is asked for */
    char value[128];
    field_value(document, 5u, "priority", value, sizeof(value));
    ASSERT_STR_EQ("", value);
    ASSERT_EQ(NMO_OK, nmo_document_load_object_state(document, 5u));
    field_value(document, 5u, "priority", value, sizeof(value));
    ASSERT_STR_EQ("0", value);
    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_objects, latin1_object_name_exports_valid_json)
{
    TEST_REQUIRE_FILE(BOX);
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){ .data_dir = NMO_TEST_DATA_DIR });
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = load(ctx, NMO_LOAD_PROFILE_FULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t box = NMO_OBJECT_ID_NONE;
    const size_t count = nmo_document_object_count(document);
    for (size_t i = 0; i < count; ++i) {
        const nmo_object_id_t id = nmo_document_object_at(document, i);
        if (nmo_document_object_class(document, id) == NMO_CID_3DOBJECT) {
            box = id;
            break;
        }
    }
    ASSERT_TRUE(box != NMO_OBJECT_ID_NONE);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(document, "latin1-name", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, box, "A01_Gel\xE4nder_01"));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    char *json = NULL;
    size_t length = 0;
    ASSERT_EQ(NMO_OK, nmo_document_object_json(document, box, &json, &length));
    ASSERT_NOT_NULL(json);
    ASSERT_TRUE(length > 0u);

    yyjson_doc *doc = yyjson_read(json, length, 0);
    ASSERT_NOT_NULL(doc);
    yyjson_val *root = yyjson_doc_get_root(doc);
    ASSERT_STR_EQ("A01_Gel\xC3\xA4nder_01", yyjson_get_str(yyjson_obj_get(root, "name")));
    ASSERT_STR_EQ("4130315F47656CE46E6465725F3031",
                  yyjson_get_str(yyjson_obj_get(root, "name_raw_hex")));
    ASSERT_EQ(15u, yyjson_get_uint(yyjson_obj_get(root, "name_raw_len")));

    yyjson_doc_free(doc);
    nmo_document_free_json(json);
    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_objects, binary_mesh_view_and_materials)
{
    TEST_REQUIRE_FILE(BOX);
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){ .data_dir = NMO_TEST_DATA_DIR });
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = load(ctx, NMO_LOAD_PROFILE_FULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t mesh_id = NMO_OBJECT_ID_NONE;
    nmo_object_id_t entity_id = NMO_OBJECT_ID_NONE;
    const size_t count = nmo_document_object_count(document);
    for (size_t i = 0; i < count; ++i) {
        const nmo_object_id_t id = nmo_document_object_at(document, i);
        const nmo_class_id_t cid = nmo_document_object_class(document, id);
        if (cid == NMO_CID_MESH) mesh_id = id;
        if (cid == NMO_CID_3DOBJECT) entity_id = id;
    }
    ASSERT_TRUE(mesh_id != NMO_OBJECT_ID_NONE);
    ASSERT_TRUE(entity_id != NMO_OBJECT_ID_NONE);

    nmo_document_mesh_view_t view;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_mesh_view(NULL, mesh_id, &view));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_mesh_view(document, mesh_id, NULL));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_document_mesh_view(document, 0x7FFFFFFFu, &view));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_document_mesh_view(document, entity_id, &view));

    ASSERT_EQ(NMO_OK, nmo_document_mesh_view(document, mesh_id, &view));
    ASSERT_TRUE(view.vertex_count > 0u);
    ASSERT_TRUE(view.face_count > 0u);
    ASSERT_NOT_NULL(view.vertices);
    ASSERT_NOT_NULL(view.face_indices);
    for (uint32_t i = 0; i < view.vertex_count * 8u; ++i) {
        ASSERT_TRUE(isfinite(view.vertices[i]));
    }
    for (uint32_t i = 0; i < view.face_count * 3u; ++i) {
        ASSERT_TRUE(view.face_indices[i] < view.vertex_count);
    }

    uint32_t *face_mats = (uint32_t *)calloc(view.face_count, sizeof(uint32_t));
    ASSERT_NOT_NULL(face_mats);
    ASSERT_EQ(NMO_ERR_BUFFER_OVERRUN,
              nmo_document_mesh_face_materials(document, mesh_id, face_mats, view.face_count - 1u));
    ASSERT_EQ(NMO_OK,
              nmo_document_mesh_face_materials(document, mesh_id, face_mats, view.face_count));
    if (view.material_group_count > 0u) {
        nmo_object_id_t *mats =
            (nmo_object_id_t *)calloc(view.material_group_count, sizeof(nmo_object_id_t));
        ASSERT_NOT_NULL(mats);
        ASSERT_EQ(NMO_ERR_BUFFER_OVERRUN,
                  nmo_document_mesh_materials(document, mesh_id, mats, view.material_group_count - 1u));
        ASSERT_EQ(NMO_OK,
                  nmo_document_mesh_materials(document, mesh_id, mats, view.material_group_count));
        for (uint32_t i = 0; i < view.face_count; ++i) {
            ASSERT_TRUE(face_mats[i] < view.material_group_count);
        }
        for (uint32_t i = 0; i < view.material_group_count; ++i) {
            if (mats[i] != NMO_OBJECT_ID_NONE) {
                ASSERT_EQ((nmo_class_id_t)NMO_CID_MATERIAL,
                          nmo_document_object_class(document, mats[i]));
            }
        }
        free(mats);
    }
    free(face_mats);

    /* Partial profile document has no loaded mesh state yet. */
    nmo_document_t *partial = load(ctx, NMO_LOAD_PROFILE_OBJECTS);
    ASSERT_NOT_NULL(partial);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_document_mesh_view(partial, mesh_id, &view));
    nmo_document_release(partial);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_objects, binary_entity3d_view_and_group_members)
{
    TEST_REQUIRE_FILE(BOX);
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){ .data_dir = NMO_TEST_DATA_DIR });
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = load(ctx, NMO_LOAD_PROFILE_FULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t entity_id = NMO_OBJECT_ID_NONE;
    nmo_object_id_t mesh_id = NMO_OBJECT_ID_NONE;
    nmo_object_id_t group_id = NMO_OBJECT_ID_NONE;
    const size_t count = nmo_document_object_count(document);
    for (size_t i = 0; i < count; ++i) {
        const nmo_object_id_t id = nmo_document_object_at(document, i);
        const nmo_class_id_t cid = nmo_document_object_class(document, id);
        if (cid == NMO_CID_3DOBJECT) entity_id = id;
        if (cid == NMO_CID_MESH) mesh_id = id;
        if (cid == NMO_CID_GROUP) group_id = id;
    }
    ASSERT_TRUE(entity_id != NMO_OBJECT_ID_NONE);
    ASSERT_TRUE(mesh_id != NMO_OBJECT_ID_NONE);

    nmo_document_entity3d_view_t eview;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_entity3d_view(NULL, entity_id, &eview));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_entity3d_view(document, entity_id, NULL));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_document_entity3d_view(document, 0x7FFFFFFFu, &eview));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_document_entity3d_view(document, mesh_id, &eview));

    ASSERT_EQ(NMO_OK, nmo_document_entity3d_view(document, entity_id, &eview));
    ASSERT_EQ(mesh_id, eview.current_mesh_id);
    for (int i = 0; i < 16; ++i) {
        ASSERT_TRUE(isfinite(eview.world_matrix[i]));
    }

    size_t member_count = 99u;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_document_group_members(NULL, entity_id, NULL, 0u, &member_count));
    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_document_group_members(document, 0x7FFFFFFFu, NULL, 0u, &member_count));
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
              nmo_document_group_members(document, entity_id, NULL, 0u, &member_count));

    if (group_id != NMO_OBJECT_ID_NONE) {
        ASSERT_EQ(NMO_OK, nmo_document_group_members(document, group_id, NULL, 0u, &member_count));
        if (member_count > 0u) {
            nmo_object_id_t *members =
                (nmo_object_id_t *)calloc(member_count, sizeof(nmo_object_id_t));
            ASSERT_NOT_NULL(members);
            ASSERT_EQ(NMO_ERR_BUFFER_OVERRUN,
                      nmo_document_group_members(document, group_id, members, member_count - 1u, NULL));
            ASSERT_EQ(NMO_OK,
                      nmo_document_group_members(document, group_id, members, member_count, &member_count));
            free(members);
        }
    }

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(document_objects, names_classes_fields_and_edits_by_id);
    REGISTER_TEST(document_objects, a_partial_document_is_not_edited);
    REGISTER_TEST(document_objects, latin1_object_name_exports_valid_json);
    REGISTER_TEST(document_objects, binary_mesh_view_and_materials);
    REGISTER_TEST(document_objects, binary_entity3d_view_and_group_members);
TEST_MAIN_END()
