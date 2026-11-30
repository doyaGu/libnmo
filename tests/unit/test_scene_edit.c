#include "test_framework.h"

#include "core/nmo_array.h"
#include "document/nmo_document.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"
#include "object/nmo_object_query.h"
#include "object/nmo_scene_edit.h"
#include "object/nmo_context.h"
#include "document/nmo_document.h"
#include "type/nmo_type_query.h"

typedef struct scene_edit_fixture {
    nmo_context_t *ctx;
    nmo_document_t *document;
} scene_edit_fixture_t;

static void scene_edit_fixture_destroy(scene_edit_fixture_t *fixture)
{
    if (fixture == NULL) {
        return;
    }
    if (fixture->document != NULL) {
        nmo_document_release(fixture->document);
    }
    if (fixture->ctx != NULL) {
        nmo_context_release(fixture->ctx);
    }
}

static void scene_edit_fixture_create(scene_edit_fixture_t *fixture)
{
    fixture->ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(fixture->ctx);
    fixture->document = nmo_document_create(fixture->ctx, NULL);
    ASSERT_NOT_NULL(fixture->document);
    ASSERT_NOT_NULL(fixture->document);
}

static nmo_object_t *find_one_or_null(nmo_document_t *document, nmo_object_id_t object_id)
{
    nmo_object_t *object = NULL;
    if (nmo_object_query_find_first(
            document,
            &(nmo_object_query_t){.object_id = object_id},
            &object,
            NULL) != NMO_OK) {
        return NULL;
    }
    return object;
}

static void create_committed_scene_and_object(
    scene_edit_fixture_t *fixture,
    nmo_object_id_t *out_scene_id,
    nmo_object_id_t *out_object_id)
{
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture->document, "create scene objects", &edit));

    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_SCENE,
                      .name = "Scene",
                      .type_guid = NMO_GUID_NULL,
                  },
                  out_scene_id));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_3DENTITY,
                      .name = "Cube",
                      .type_guid = NMO_GUID_NULL,
                  },
                  out_object_id));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    ASSERT_TRUE(*out_scene_id != 0);
    ASSERT_TRUE(*out_object_id != 0);
}

static void create_committed_scene_camera_and_object(
    scene_edit_fixture_t *fixture,
    nmo_object_id_t *out_scene_id,
    nmo_object_id_t *out_camera_id,
    nmo_object_id_t *out_object_id)
{
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture->document, "create scene camera", &edit));

    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_SCENE,
                      .name = "Scene",
                      .type_guid = NMO_GUID_NULL,
                  },
                  out_scene_id));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_CAMERA,
                      .name = "Camera",
                      .type_guid = NMO_GUID_NULL,
                  },
                  out_camera_id));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_3DENTITY,
                      .name = "Cube",
                      .type_guid = NMO_GUID_NULL,
                  },
                  out_object_id));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    ASSERT_TRUE(*out_scene_id != 0);
    ASSERT_TRUE(*out_camera_id != 0);
    ASSERT_TRUE(*out_object_id != 0);
}

TEST(scene_edit, adds_object_to_scene_membership) {
    scene_edit_fixture_t fixture = {0};
    scene_edit_fixture_create(&fixture);

    nmo_object_id_t scene_id = 0;
    nmo_object_id_t object_id = 0;
    create_committed_scene_and_object(&fixture, &scene_id, &object_id);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture.document, "add scene object", &edit));
    ASSERT_EQ(NMO_OK,
              nmo_scene_edit_add_object(
                  edit,
                  scene_id,
                  object_id,
                  NMO_SCENE_MEMBERSHIP_ACTIVE | NMO_SCENE_MEMBERSHIP_START_ACTIVE));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_object_t *scene_object = find_one_or_null(fixture.document, scene_id);
    ASSERT_NOT_NULL(scene_object);
    nmo_scene_state_t *scene_state =
        (nmo_scene_state_t *)nmo_object_get_state(scene_object);
    ASSERT_NOT_NULL(scene_state);
    ASSERT_EQ(1u, nmo_array_size(&scene_state->object_descs));
    nmo_scene_object_desc_t *desc =
        NMO_ARRAY_GET(nmo_scene_object_desc_t, &scene_state->object_descs, 0);
    ASSERT_NOT_NULL(desc);
    ASSERT_EQ(object_id, nmo_ref_runtime_id(&desc->ref));
    ASSERT_TRUE((desc->flags & CK_SCENEOBJECT_ACTIVE) != 0u);
    ASSERT_TRUE((desc->flags & CK_SCENEOBJECT_START_ACTIVATE) != 0u);

    scene_edit_fixture_destroy(&fixture);
}

TEST(scene_edit, rollback_removes_scene_membership) {
    scene_edit_fixture_t fixture = {0};
    scene_edit_fixture_create(&fixture);

    nmo_object_id_t scene_id = 0;
    nmo_object_id_t object_id = 0;
    create_committed_scene_and_object(&fixture, &scene_id, &object_id);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture.document, "rollback scene object", &edit));
    ASSERT_EQ(NMO_OK,
              nmo_scene_edit_add_object(
                  edit,
                  scene_id,
                  object_id,
                  NMO_SCENE_MEMBERSHIP_ACTIVE));
    nmo_document_edit_rollback(edit);

    nmo_object_t *scene_object = find_one_or_null(fixture.document, scene_id);
    ASSERT_NOT_NULL(scene_object);
    nmo_scene_state_t *scene_state =
        (nmo_scene_state_t *)nmo_object_get_state(scene_object);
    ASSERT_NOT_NULL(scene_state);
    ASSERT_EQ(0u, nmo_array_size(&scene_state->object_descs));
    ASSERT_NOT_NULL(find_one_or_null(fixture.document, object_id));

    scene_edit_fixture_destroy(&fixture);
}

TEST(scene_edit, rejects_invalid_membership) {
    scene_edit_fixture_t fixture = {0};
    scene_edit_fixture_create(&fixture);

    nmo_object_id_t scene_id = 0;
    nmo_object_id_t object_id = 0;
    create_committed_scene_and_object(&fixture, &scene_id, &object_id);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture.document, "invalid scene object", &edit));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_scene_edit_add_object(NULL, scene_id, object_id, NMO_SCENE_MEMBERSHIP_ACTIVE));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_scene_edit_add_object(edit, object_id, scene_id, NMO_SCENE_MEMBERSHIP_ACTIVE));
    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_scene_edit_add_object(edit, scene_id, 999999u, NMO_SCENE_MEMBERSHIP_ACTIVE));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_scene_edit_add_object(edit, scene_id, object_id, 1u << 31));
    nmo_document_edit_rollback(edit);

    scene_edit_fixture_destroy(&fixture);
}

TEST(scene_edit, sets_environment_preserving_unset_fields) {
    scene_edit_fixture_t fixture = {0};
    scene_edit_fixture_create(&fixture);

    nmo_object_id_t scene_id = 0;
    nmo_object_id_t object_id = 0;
    create_committed_scene_and_object(&fixture, &scene_id, &object_id);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture.document, "scene environment", &edit));
    nmo_object_field_edit_result_t field_result = {0};
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_fields(
                  edit,
                  scene_id,
                  (const nmo_object_field_edit_t[]){
                      {"background_color", "(0,0,0,1)"},
                      {"ambient_light_color", "(0.4,0.5,0.6,1)"},
                      {"fog_mode", "3"},
                      {"fog_color", "(0.7,0.8,0.9,1)"},
                      {"fog_start", "12"},
                      {"fog_end", "34"},
                      {"fog_density", "0.25"},
                  },
                  7u,
                  &field_result));
    ASSERT_EQ(0u, field_result.failed);

    ASSERT_EQ(NMO_OK,
              nmo_scene_edit_set_environment(
                  edit,
                  scene_id,
                  &(nmo_scene_environment_settings_t){
                      .has_background_color = true,
                      .background_color = {0.1f, 0.2f, 0.3f, 1.0f},
                  }));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_scene_edit_set_environment(
                  edit,
                  object_id,
                  &(nmo_scene_environment_settings_t){
                      .has_background_color = true,
                      .background_color = {0.1f, 0.2f, 0.3f, 1.0f},
                  }));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_scene_edit_set_environment(edit, scene_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_object_t *scene_object = find_one_or_null(fixture.document, scene_id);
    ASSERT_NOT_NULL(scene_object);
    const nmo_scene_state_t *scene_state =
        (const nmo_scene_state_t *)nmo_object_get_state(scene_object);
    ASSERT_NOT_NULL(scene_state);
    ASSERT_EQ(0xFF1A334Du, scene_state->background_color);
    ASSERT_EQ(0xFF668099u, scene_state->ambient_light_color);
    ASSERT_EQ(VXFOG_LINEAR, scene_state->fog_mode);
    ASSERT_EQ(0xFFB3CCE6u, scene_state->fog_color);
    ASSERT_FLOAT_EQ(12.0f, scene_state->fog_start, 0.0001f);
    ASSERT_FLOAT_EQ(34.0f, scene_state->fog_end, 0.0001f);
    ASSERT_FLOAT_EQ(0.25f, scene_state->fog_density, 0.0001f);

    scene_edit_fixture_destroy(&fixture);
}

TEST(scene_edit, sets_active_camera)
{
    scene_edit_fixture_t fixture = {0};
    scene_edit_fixture_create(&fixture);

    nmo_object_id_t scene_id = 0;
    nmo_object_id_t camera_id = 0;
    nmo_object_id_t object_id = 0;
    create_committed_scene_camera_and_object(
        &fixture,
        &scene_id,
        &camera_id,
        &object_id);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture.document, "active camera", &edit));
    ASSERT_EQ(NMO_OK,
              nmo_scene_edit_set_active_camera(edit, scene_id, camera_id));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_scene_edit_set_active_camera(edit, object_id, camera_id));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_scene_edit_set_active_camera(edit, scene_id, object_id));
    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_scene_edit_set_active_camera(edit, scene_id, 999999u));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_object_t *scene_object = find_one_or_null(fixture.document, scene_id);
    ASSERT_NOT_NULL(scene_object);
    const nmo_scene_state_t *scene_state =
        (const nmo_scene_state_t *)nmo_object_get_state(scene_object);
    ASSERT_NOT_NULL(scene_state);
    ASSERT_EQ(camera_id, nmo_ref_runtime_id(&scene_state->starting_camera));

    scene_edit_fixture_destroy(&fixture);
}

/* The environment and the camera are undone field by field: the scene's list
 * of objects, which an add in the same edit may move, keeps its own undo. */
TEST(scene_edit, rollback_after_settings_and_members_keeps_scene_intact)
{
    scene_edit_fixture_t fixture = {0};
    scene_edit_fixture_create(&fixture);

    nmo_object_id_t scene_id = 0;
    nmo_object_id_t camera_id = 0;
    nmo_object_id_t object_id = 0;
    create_committed_scene_camera_and_object(&fixture, &scene_id, &camera_id, &object_id);
    nmo_object_t *scene_object = find_one_or_null(fixture.document, scene_id);
    ASSERT_NOT_NULL(scene_object);
    nmo_scene_state_t *scene_state = (nmo_scene_state_t *)nmo_object_get_state(scene_object);
    ASSERT_NOT_NULL(scene_state);
    const uint32_t background = scene_state->background_color;

    /* a member already: the list has storage an add can move */
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture.document, "first member", &edit));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_add_object(edit, scene_id, object_id,
                                                NMO_SCENE_MEMBERSHIP_ACTIVE));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture.document, "settings then members", &edit));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_set_environment(
                          edit, scene_id,
                          &(nmo_scene_environment_settings_t){
                              .has_background_color = true,
                              .background_color = {0.1f, 0.2f, 0.3f, 1.0f},
                          }));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_set_active_camera(edit, scene_id, camera_id));
    /* enough members that the list grows past its first allocation */
    for (int i = 0; i < 40; ++i) {
        nmo_object_id_t member_id = 0;
        ASSERT_EQ(NMO_OK, nmo_object_edit_create(
                              edit,
                              &(nmo_object_create_desc_t){
                                  .class_id = NMO_CID_3DENTITY,
                                  .name = "Member",
                                  .type_guid = NMO_GUID_NULL,
                              },
                              &member_id));
        ASSERT_EQ(NMO_OK, nmo_scene_edit_add_object(edit, scene_id, member_id,
                                                    NMO_SCENE_MEMBERSHIP_ACTIVE));
    }
    nmo_document_edit_rollback(edit);

    ASSERT_EQ(1u, nmo_array_size(&scene_state->object_descs));
    nmo_scene_object_desc_t *desc =
        NMO_ARRAY_GET(nmo_scene_object_desc_t, &scene_state->object_descs, 0);
    ASSERT_NOT_NULL(desc);
    ASSERT_EQ(object_id, nmo_ref_runtime_id(&desc->ref));
    ASSERT_EQ(background, scene_state->background_color);
    ASSERT_EQ(0u, nmo_ref_runtime_id(&scene_state->starting_camera));

    /* the list is whole: an edit after it adds to it */
    nmo_object_id_t later_id = 0;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture.document, "add after rollback", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
                          edit,
                          &(nmo_object_create_desc_t){
                              .class_id = NMO_CID_3DENTITY,
                              .name = "Later",
                              .type_guid = NMO_GUID_NULL,
                          },
                          &later_id));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_add_object(edit, scene_id, later_id,
                                                NMO_SCENE_MEMBERSHIP_ACTIVE));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    ASSERT_EQ(2u, nmo_array_size(&scene_state->object_descs));

    scene_edit_fixture_destroy(&fixture);
}

/* An object put in every scene another is in, as that one is there: a copy
 * that is to start as its original does */
TEST(scene_edit, copies_scene_membership)
{
    scene_edit_fixture_t fixture = {0};
    scene_edit_fixture_create(&fixture);

    nmo_object_id_t scene_id = 0;
    nmo_object_id_t original_id = 0;
    create_committed_scene_and_object(&fixture, &scene_id, &original_id);
    nmo_object_id_t copy_id = 0;
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture.document, "original in scene", &edit));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_add_object(
                          edit, scene_id, original_id,
                          NMO_SCENE_MEMBERSHIP_ACTIVE | NMO_SCENE_MEMBERSHIP_START_ACTIVE));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
                          edit,
                          &(nmo_object_create_desc_t){
                              .class_id = NMO_CID_3DENTITY,
                              .name = "Copy",
                              .type_guid = NMO_GUID_NULL,
                          },
                          &copy_id));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    nmo_object_t *scene_object = find_one_or_null(fixture.document, scene_id);
    ASSERT_NOT_NULL(scene_object);
    nmo_scene_state_t *scene_state = (nmo_scene_state_t *)nmo_object_get_state(scene_object);
    ASSERT_EQ(1u, nmo_array_size(&scene_state->object_descs));

    /* rolled back: no trace */
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture.document, "copy rolled back", &edit));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_copy_membership(edit, copy_id, original_id));
    ASSERT_EQ(2u, nmo_array_size(&scene_state->object_descs));
    nmo_document_edit_rollback(edit);
    ASSERT_EQ(1u, nmo_array_size(&scene_state->object_descs));

    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture.document, "copy membership", &edit));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_copy_membership(edit, copy_id, original_id));
    /* twice changes nothing */
    ASSERT_EQ(NMO_OK, nmo_scene_edit_copy_membership(edit, copy_id, original_id));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    ASSERT_EQ(2u, nmo_array_size(&scene_state->object_descs));
    const nmo_scene_object_desc_t *descs =
        NMO_ARRAY_DATA(nmo_scene_object_desc_t, &scene_state->object_descs);
    ASSERT_EQ(copy_id, nmo_ref_runtime_id(&descs[1].ref));
    ASSERT_EQ(descs[0].flags, descs[1].flags);
    ASSERT_TRUE((descs[1].flags & CK_SCENEOBJECT_START_ACTIVATE) != 0u);

    scene_edit_fixture_destroy(&fixture);
}

TEST(scene_edit, edits_explicit_scene_types)
{
    scene_edit_fixture_t fixture = {0};
    scene_edit_fixture_create(&fixture);

    nmo_object_id_t scene_id = 0u;
    nmo_object_id_t camera_id = 0u;
    nmo_object_id_t object_id = 0u;
    nmo_object_id_t conflicting_scene_id = 0u;
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK,
              nmo_document_edit_begin(
                  fixture.document, "create typed scene", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){
            .class_id = NMO_CID_OBJECT,
            .name = "Typed scene",
            .type_guid = CKPGUID_SCENE,
        },
        &scene_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){
            .class_id = NMO_CID_OBJECT,
            .name = "Typed camera",
            .type_guid = CKPGUID_CAMERA,
        },
        &camera_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){
            .class_id = NMO_CID_3DENTITY,
            .name = "Object",
        },
        &object_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){
            .class_id = NMO_CID_SCENE,
            .name = "Conflicting raw scene",
            .type_guid = CKPGUID_DATAARRAY,
        },
        &conflicting_scene_id));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    ASSERT_EQ(NMO_OK,
              nmo_document_edit_begin(
                  fixture.document, "edit typed scene", &edit));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_add_object(
        edit, scene_id, object_id, NMO_SCENE_MEMBERSHIP_ACTIVE));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_set_environment(
        edit,
        scene_id,
        &(nmo_scene_environment_settings_t){
            .has_background_color = true,
            .background_color = {0.25f, 0.5f, 0.75f, 1.0f},
        }));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_set_active_camera(
        edit, scene_id, camera_id));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_scene_edit_set_environment(
        edit,
        conflicting_scene_id,
        &(nmo_scene_environment_settings_t){
            .has_background_color = true,
        }));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    const nmo_type_registry_t *registry =
        nmo_context_get_type_registry(fixture.ctx);
    nmo_scene_state_t *scene = (nmo_scene_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry,
            find_one_or_null(fixture.document, scene_id),
            CKPGUID_SCENE);
    ASSERT_NOT_NULL(scene);
    ASSERT_EQ(1u, nmo_array_size(&scene->object_descs));
    ASSERT_EQ(0xFF4080BFu, scene->background_color);
    ASSERT_EQ(camera_id, nmo_ref_runtime_id(&scene->starting_camera));

    scene_edit_fixture_destroy(&fixture);
}

TEST(scene_edit, updates_object_flags_in_scene_and_level_scene_with_rollback)
{
    scene_edit_fixture_t fixture = {0};
    scene_edit_fixture_create(&fixture);

    nmo_object_id_t level_id = 0u;
    nmo_object_id_t scene_id = 0u;
    nmo_object_id_t object_id = 0u;
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture.document, "setup", &edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){.class_id = NMO_CID_LEVEL, .name = "Level"},
                  &level_id));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){.class_id = NMO_CID_SCENE, .name = "Scene"},
                  &scene_id));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){.class_id = NMO_CID_3DENTITY, .name = "Actor"},
                  &object_id));
    ASSERT_EQ(NMO_OK,
              nmo_scene_edit_add_object(
                  edit,
                  scene_id,
                  object_id,
                  NMO_SCENE_MEMBERSHIP_ACTIVE | NMO_SCENE_MEMBERSHIP_START_ACTIVE));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_set_level_scene(edit, level_id, scene_id));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    const uint32_t inactive = CK_SCENEOBJECT_START_DEACTIVATE | CK_SCENEOBJECT_START_RESET;
    nmo_scene_state_t *scene_state =
        (nmo_scene_state_t *)nmo_object_get_state(find_one_or_null(fixture.document, scene_id));
    ASSERT_NOT_NULL(scene_state);

    /* Rolled back edit leaves the original START_ACTIVATE flags intact. */
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture.document, "rollback flags", &edit));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_set_object_flags(edit, object_id, inactive));
    const nmo_scene_object_desc_t *descs =
        NMO_ARRAY_DATA(nmo_scene_object_desc_t, &scene_state->object_descs);
    ASSERT_EQ(inactive, descs[0].flags);
    nmo_document_edit_rollback(edit);
    ASSERT_TRUE((descs[0].flags & CK_SCENEOBJECT_START_ACTIVATE) != 0u);

    /* Committed edit updates both the CKScene and the CKLevel embedded scene. */
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture.document, "deactivate", &edit));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_set_object_flags(edit, object_id, inactive));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    ASSERT_EQ(inactive, descs[0].flags);
    ASSERT_TRUE((descs[0].flags & CK_SCENEOBJECT_START_ACTIVATE) == 0u);

    scene_edit_fixture_destroy(&fixture);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(scene_edit, adds_object_to_scene_membership);
REGISTER_TEST(scene_edit, rollback_removes_scene_membership);
REGISTER_TEST(scene_edit, rejects_invalid_membership);
REGISTER_TEST(scene_edit, sets_environment_preserving_unset_fields);
REGISTER_TEST(scene_edit, sets_active_camera);
REGISTER_TEST(scene_edit, rollback_after_settings_and_members_keeps_scene_intact);
REGISTER_TEST(scene_edit, copies_scene_membership);
REGISTER_TEST(scene_edit, edits_explicit_scene_types);
REGISTER_TEST(scene_edit, updates_object_flags_in_scene_and_level_scene_with_rollback);
TEST_MAIN_END()
