#include "test_framework.h"

#include "runtime/nmo_document.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_character_schemas.h"
#include "object/nmo_object_repository.h"
#include "object/builtin/nmo_light_schemas.h"
#include "object/builtin/nmo_object_schemas.h"
#include "object/builtin/nmo_targetcamera_schemas.h"
#include "object/builtin/nmo_targetlight_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_entity_edit.h"
#include "object/nmo_object_edit.h"
#include "type/nmo_object_guids.h"
#include "object/nmo_object_query.h"
#include "object/nmo_context.h"
#include "runtime/nmo_workspace.h"
#include "type/nmo_type_query.h"

typedef struct entity_edit_fixture {
    nmo_context_t *ctx;
    nmo_document_t *document;
    nmo_workspace_t *workspace;
} entity_edit_fixture_t;

static void entity_edit_fixture_destroy(entity_edit_fixture_t *fixture)
{
    if (!fixture) {
        return;
    }
    nmo_workspace_destroy(fixture->workspace);
    nmo_document_release(fixture->document);
    nmo_context_release(fixture->ctx);
}

static void entity_edit_fixture_create(entity_edit_fixture_t *fixture)
{
    fixture->ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(fixture->ctx);
    fixture->document = nmo_document_create(fixture->ctx, NULL);
    ASSERT_NOT_NULL(fixture->document);
    ASSERT_EQ(NMO_OK,
              nmo_workspace_create(fixture->ctx,
                                   fixture->document,
                                   &fixture->workspace));
}

static nmo_object_t *find_object(nmo_document_t *document, nmo_object_id_t id)
{
    nmo_object_t *object = NULL;
    if (nmo_object_query_find_first(
            document,
            &(nmo_object_query_t){.object_id = id},
            &object,
            NULL) != NMO_OK) {
        return NULL;
    }
    return object;
}

TEST(entity_edit, sets_parent)
{
    entity_edit_fixture_t fixture = {0};
    entity_edit_fixture_create(&fixture);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(nmo_workspace_get_document(fixture.workspace), "parent", &edit));

    nmo_object_id_t parent_id = 0;
    nmo_object_id_t child_id = 0;
    nmo_object_id_t material_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_3DENTITY,
                      .name = "Parent",
                  },
                  &parent_id));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_3DENTITY,
                      .name = "Child",
                  },
                  &child_id));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_MATERIAL,
                      .name = "Material",
                  },
                  &material_id));

    ASSERT_EQ(NMO_OK,
              nmo_entity_edit_set_parent(edit, child_id, parent_id));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_entity_edit_set_parent(edit, material_id, parent_id));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_entity_edit_set_parent(edit, child_id, material_id));
    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_entity_edit_set_parent(edit, child_id, 999999u));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_object_t *child_object = find_object(fixture.document, child_id);
    ASSERT_NOT_NULL(child_object);
    const nmo_3dentity_state_t *child =
        (const nmo_3dentity_state_t *)nmo_object_get_state(child_object);
    ASSERT_NOT_NULL(child);
    ASSERT_EQ(parent_id, nmo_ref_runtime_id(&child->parent));
    ASSERT_FALSE(child->has_parent_chunk);

    entity_edit_fixture_destroy(&fixture);
}

TEST(entity_edit, character_without_root_takes_its_first_child)
{
    entity_edit_fixture_t fixture = {0};
    entity_edit_fixture_create(&fixture);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(nmo_workspace_get_document(fixture.workspace), "character", &edit));
    nmo_object_id_t character_id = 0;
    nmo_object_id_t first_id = 0;
    nmo_object_id_t second_id = 0;
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_CHARACTER, .name = "Character"},
        &character_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_BODYPART, .name = "First"},
        &first_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_BODYPART, .name = "Second"},
        &second_id));

    nmo_object_repository_t *repository = nmo_document_get_repository(fixture.document);
    const nmo_object_t *character = find_object(fixture.document, character_id);
    ASSERT_NOT_NULL(repository);
    ASSERT_NOT_NULL(character);
    /* No child yet. */
    ASSERT_EQ(NMO_OBJECT_ID_NONE,
              nmo_character_effective_root_body_part(repository, character));

    ASSERT_EQ(NMO_OK, nmo_entity_edit_set_parent(edit, first_id, character_id));
    ASSERT_EQ(NMO_OK, nmo_entity_edit_set_parent(edit, second_id, character_id));
    ASSERT_EQ(first_id, nmo_character_effective_root_body_part(repository, character));

    /* A stored root wins. */
    nmo_character_state_t *state = (nmo_character_state_t *)nmo_object_get_state(character);
    ASSERT_NOT_NULL(state);
    state->root_body_part = nmo_ref_from_id(second_id);
    ASSERT_EQ(second_id, nmo_character_effective_root_body_part(repository, character));

    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    entity_edit_fixture_destroy(&fixture);
}

TEST(entity_edit, sets_world_matrix)
{
    entity_edit_fixture_t fixture = {0};
    entity_edit_fixture_create(&fixture);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(nmo_workspace_get_document(fixture.workspace), "matrix", &edit));

    nmo_object_id_t entity_id = 0;
    nmo_object_id_t material_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_3DENTITY,
                      .name = "Entity",
                  },
                  &entity_id));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_MATERIAL,
                      .name = "Material",
                  },
                  &material_id));

    const float matrix[16] = {
        2.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 3.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 4.0f, 0.0f,
        5.0f, 6.0f, 7.0f, 1.0f,
    };
    ASSERT_EQ(NMO_OK,
              nmo_entity_edit_set_world_matrix(edit, entity_id, matrix));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_entity_edit_set_world_matrix(edit, material_id, matrix));
    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_entity_edit_set_world_matrix(edit, 999999u, matrix));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_entity_edit_set_world_matrix(edit, entity_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_object_t *entity_object = find_object(fixture.document, entity_id);
    ASSERT_NOT_NULL(entity_object);
    const nmo_3dentity_state_t *entity =
        (const nmo_3dentity_state_t *)nmo_object_get_state(entity_object);
    ASSERT_NOT_NULL(entity);
    for (size_t i = 0; i < 16u; ++i) {
        ASSERT_FLOAT_EQ(matrix[i], entity->world_matrix[i], 0.0001f);
    }
    ASSERT_FALSE(entity->has_matrix_chunk);

    entity_edit_fixture_destroy(&fixture);
}

TEST(entity_edit, edits_explicit_entity_types)
{
    entity_edit_fixture_t fixture = {0};
    entity_edit_fixture_create(&fixture);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK,
              nmo_document_edit_begin(
                  nmo_workspace_get_document(fixture.workspace), "typed entities", &edit));

    nmo_object_id_t parent_id = 0u;
    nmo_object_id_t child_id = 0u;
    nmo_object_id_t camera_id = 0u;
    nmo_object_id_t light_id = 0u;
    nmo_object_id_t conflicting_camera_id = 0u;
    const nmo_object_create_desc_t typed_entity = {
        .class_id = NMO_CID_OBJECT,
        .type_guid = CKPGUID_3DENTITY,
    };
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){
            .class_id = typed_entity.class_id,
            .name = "Typed parent",
            .type_guid = typed_entity.type_guid,
        },
        &parent_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){
            .class_id = typed_entity.class_id,
            .name = "Typed child",
            .type_guid = typed_entity.type_guid,
        },
        &child_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){
            .class_id = NMO_CID_OBJECT,
            .name = "Typed target camera",
            .type_guid = CKPGUID_TARGETCAMERA,
        },
        &camera_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){
            .class_id = NMO_CID_OBJECT,
            .name = "Typed target light",
            .type_guid = CKPGUID_TARGETLIGHT,
        },
        &light_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){
            .class_id = NMO_CID_TARGETCAMERA,
            .name = "Conflicting camera",
            .type_guid = CKPGUID_MATERIAL,
        },
        &conflicting_camera_id));

    const float matrix[16] = {
        1.0f, 0.0f, 0.0f, 4.0f,
        0.0f, 1.0f, 0.0f, 5.0f,
        0.0f, 0.0f, 1.0f, 6.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    };
    ASSERT_EQ(NMO_OK, nmo_entity_edit_set_parent(
        edit, child_id, parent_id));
    ASSERT_EQ(NMO_OK, nmo_entity_edit_set_world_matrix(
        edit, child_id, matrix));
    ASSERT_EQ(NMO_OK, nmo_entity_edit_set_camera_settings(
        edit,
        camera_id,
        &(nmo_entity_camera_settings_t){
            .fov = 0.75f,
            .near_plane = 0.25f,
            .far_plane = 500.0f,
        }));
    ASSERT_EQ(NMO_OK, nmo_entity_edit_set_camera_target(
        edit, camera_id, child_id));
    ASSERT_EQ(NMO_OK, nmo_entity_edit_set_light_settings(
        edit,
        light_id,
        &(nmo_entity_light_settings_t){
            .diffuse = {0.1f, 0.2f, 0.3f, 1.0f},
            .range = 25.0f,
            .type = VX_LIGHTSPOT,
        }));
    /* CKLight cannot store a parallel light: a file would load it as a point light. */
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_entity_edit_set_light_settings(
        edit,
        light_id,
        &(nmo_entity_light_settings_t){
            .diffuse = {0.1f, 0.2f, 0.3f, 1.0f},
            .range = 25.0f,
            .type = VX_LIGHTPARA,
        }));
    ASSERT_EQ(NMO_OK, nmo_entity_edit_set_light_target(
        edit, light_id, parent_id));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_entity_edit_set_camera_settings(
                  edit,
                  conflicting_camera_id,
                  &(nmo_entity_camera_settings_t){0}));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    const nmo_type_registry_t *registry =
        nmo_context_get_type_registry(fixture.ctx);
    nmo_3dentity_state_t *child = (nmo_3dentity_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry,
            find_object(fixture.document, child_id),
            CKPGUID_3DENTITY);
    nmo_camera_state_t *camera = (nmo_camera_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry,
            find_object(fixture.document, camera_id),
            CKPGUID_CAMERA);
    nmo_targetcamera_state_t *target_camera = (nmo_targetcamera_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry,
            find_object(fixture.document, camera_id),
            CKPGUID_TARGETCAMERA);
    nmo_light_state_t *light = (nmo_light_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry,
            find_object(fixture.document, light_id),
            CKPGUID_LIGHT);
    nmo_targetlight_state_t *target_light = (nmo_targetlight_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry,
            find_object(fixture.document, light_id),
            CKPGUID_TARGETLIGHT);
    ASSERT_NOT_NULL(child);
    ASSERT_NOT_NULL(camera);
    ASSERT_NOT_NULL(target_camera);
    ASSERT_NOT_NULL(light);
    ASSERT_NOT_NULL(target_light);
    ASSERT_EQ(parent_id, nmo_ref_runtime_id(&child->parent));
    ASSERT_FLOAT_EQ(4.0f, child->world_matrix[3], 0.0001f);
    ASSERT_FLOAT_EQ(0.75f, camera->fov, 0.0001f);
    /* The edited values are stored in the section the engine always writes. */
    ASSERT_TRUE(camera->has_cameraonly_chunk);
    ASSERT_EQ(child_id, nmo_ref_runtime_id(&target_camera->target));
    ASSERT_FLOAT_EQ(25.0f, light->light_data.range, 0.0001f);
    ASSERT_EQ(parent_id, nmo_ref_runtime_id(&target_light->target));

    entity_edit_fixture_destroy(&fixture);
}

TEST(entity_edit, light_leaving_spot_resets_cones)
{
    entity_edit_fixture_t fixture = {0};
    entity_edit_fixture_create(&fixture);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK,
              nmo_document_edit_begin(nmo_workspace_get_document(fixture.workspace), "light type", &edit));
    nmo_object_id_t light_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){
            .class_id = NMO_CID_LIGHT,
            .name = "Light",
        },
        &light_id));
    ASSERT_EQ(NMO_OK, nmo_entity_edit_set_light_settings(
        edit,
        light_id,
        &(nmo_entity_light_settings_t){
            .diffuse = {1.0f, 1.0f, 1.0f, 1.0f},
            .range = 50.0f,
            .type = VX_LIGHTSPOT,
        }));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    /* A spot light with cones of its own, as a loaded file would hold. */
    const nmo_type_registry_t *registry =
        nmo_context_get_type_registry(fixture.ctx);
    nmo_light_state_t *light = (nmo_light_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, find_object(fixture.document, light_id), CKPGUID_LIGHT);
    ASSERT_NOT_NULL(light);
    light->light_data.inner_spot_cone = 0.1f;
    light->light_data.outer_spot_cone = 0.2f;
    light->light_data.falloff = 3.0f;

    ASSERT_EQ(NMO_OK,
              nmo_document_edit_begin(nmo_workspace_get_document(fixture.workspace), "to point", &edit));
    ASSERT_EQ(NMO_OK, nmo_entity_edit_set_light_settings(
        edit,
        light_id,
        &(nmo_entity_light_settings_t){
            .diffuse = {1.0f, 1.0f, 1.0f, 1.0f},
            .range = 50.0f,
            .type = VX_LIGHTPOINT,
        }));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    ASSERT_EQ(VX_LIGHTPOINT, light->light_data.type);
    ASSERT_FLOAT_EQ(0.69813174f, light->light_data.inner_spot_cone, 0.000001f);
    ASSERT_FLOAT_EQ(0.78539819f, light->light_data.outer_spot_cone, 0.000001f);
    ASSERT_FLOAT_EQ(1.0f, light->light_data.falloff, 0.000001f);

    entity_edit_fixture_destroy(&fixture);
}

TEST(entity_edit, setting_a_target_maintains_the_entity_target_flags)
{
    /* RCKTargetCamera::SetTarget / RCKTargetLight::SetTarget: the new target
     * gains the target flag and loses FRAME, the previous target the reverse. */
    entity_edit_fixture_t fixture = {0};
    entity_edit_fixture_create(&fixture);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK,
              nmo_document_edit_begin(nmo_workspace_get_document(fixture.workspace), "targets", &edit));
    nmo_object_id_t first_id = 0u;
    nmo_object_id_t second_id = 0u;
    nmo_object_id_t camera_id = 0u;
    nmo_object_id_t light_id = 0u;
    const nmo_object_create_desc_t entity_desc = {
        .class_id = NMO_CID_OBJECT,
        .type_guid = CKPGUID_3DENTITY,
    };
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){.class_id = entity_desc.class_id,
                                    .name = "First",
                                    .type_guid = entity_desc.type_guid},
        &first_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){.class_id = entity_desc.class_id,
                                    .name = "Second",
                                    .type_guid = entity_desc.type_guid},
        &second_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){.class_id = NMO_CID_OBJECT,
                                    .name = "Camera",
                                    .type_guid = CKPGUID_TARGETCAMERA},
        &camera_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){.class_id = NMO_CID_OBJECT,
                                    .name = "Light",
                                    .type_guid = CKPGUID_TARGETLIGHT},
        &light_id));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    const nmo_type_registry_t *registry =
        nmo_context_get_type_registry(fixture.ctx);
    nmo_3dentity_state_t *first = (nmo_3dentity_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, find_object(fixture.document, first_id), CKPGUID_3DENTITY);
    nmo_3dentity_state_t *second = (nmo_3dentity_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, find_object(fixture.document, second_id), CKPGUID_3DENTITY);
    ASSERT_NOT_NULL(first);
    ASSERT_NOT_NULL(second);
    first->entity_flags |= CK_3DENTITY_FRAME;
    second->entity_flags |= CK_3DENTITY_FRAME;

    ASSERT_EQ(NMO_OK,
              nmo_document_edit_begin(nmo_workspace_get_document(fixture.workspace), "aim", &edit));
    ASSERT_EQ(NMO_OK, nmo_entity_edit_set_camera_target(edit, camera_id, first_id));
    ASSERT_EQ(NMO_OK, nmo_entity_edit_set_light_target(edit, light_id, first_id));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    ASSERT_EQ(CK_3DENTITY_TARGETCAMERA | CK_3DENTITY_TARGETLIGHT,
              first->entity_flags & (CK_3DENTITY_TARGETCAMERA |
                                     CK_3DENTITY_TARGETLIGHT | CK_3DENTITY_FRAME));

    /* Re-aiming the camera moves its flag. Like the engine, the previous
     * target gets FRAME back even though the light still aims at it. */
    ASSERT_EQ(NMO_OK,
              nmo_document_edit_begin(nmo_workspace_get_document(fixture.workspace), "reaim", &edit));
    ASSERT_EQ(NMO_OK, nmo_entity_edit_set_camera_target(edit, camera_id, second_id));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    ASSERT_EQ(CK_3DENTITY_TARGETLIGHT | CK_3DENTITY_FRAME,
              first->entity_flags & (CK_3DENTITY_TARGETCAMERA |
                                     CK_3DENTITY_TARGETLIGHT | CK_3DENTITY_FRAME));
    ASSERT_EQ(CK_3DENTITY_TARGETCAMERA,
              second->entity_flags & (CK_3DENTITY_TARGETCAMERA |
                                      CK_3DENTITY_TARGETLIGHT | CK_3DENTITY_FRAME));

    entity_edit_fixture_destroy(&fixture);
}

static void assert_entity_visible(entity_edit_fixture_t *fixture, nmo_object_id_t id, bool visible)
{
    nmo_object_t *object = find_object(fixture->document, id);
    ASSERT_NOT_NULL(object);
    const nmo_3dentity_state_t *entity = (const nmo_3dentity_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            nmo_context_get_type_registry(fixture->ctx), object, CKPGUID_3DENTITY);
    const nmo_object_state_t *base = (const nmo_object_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            nmo_context_get_type_registry(fixture->ctx), object, CKPGUID_OBJECT);
    ASSERT_NOT_NULL(entity);
    ASSERT_NOT_NULL(base);
    ASSERT_EQ(visible, (entity->moveable_flags & (uint32_t)VX_MOVEABLE_VISIBLE) != 0u);
    ASSERT_EQ(visible, (base->visibility_flags & NMO_CKOBJECT_VISIBLE) != 0u);
}

TEST(entity_edit, sets_visible)
{
    entity_edit_fixture_t fixture = {0};
    entity_edit_fixture_create(&fixture);

    nmo_document_edit_t *edit = NULL;
    nmo_object_id_t entity_id = 0;
    nmo_object_id_t material_id = 0;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(nmo_workspace_get_document(fixture.workspace), "hide", &edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){.class_id = NMO_CID_3DOBJECT, .name = "Quader01"},
                  &entity_id));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){.class_id = NMO_CID_MATERIAL, .name = "Material"},
                  &material_id));
    ASSERT_EQ(NMO_OK, nmo_entity_edit_set_visible(edit, entity_id, false));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_entity_edit_set_visible(edit, material_id, false));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    assert_entity_visible(&fixture, entity_id, false);

    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(nmo_workspace_get_document(fixture.workspace), "show rollback", &edit));
    ASSERT_EQ(NMO_OK, nmo_entity_edit_set_visible(edit, entity_id, true));
    assert_entity_visible(&fixture, entity_id, true);
    nmo_document_edit_rollback(edit);
    assert_entity_visible(&fixture, entity_id, false);

    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(nmo_workspace_get_document(fixture.workspace), "show", &edit));
    ASSERT_EQ(NMO_OK, nmo_entity_edit_set_visible(edit, entity_id, true));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    assert_entity_visible(&fixture, entity_id, true);

    entity_edit_fixture_destroy(&fixture);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(entity_edit, sets_parent);
REGISTER_TEST(entity_edit, character_without_root_takes_its_first_child);
REGISTER_TEST(entity_edit, sets_world_matrix);
REGISTER_TEST(entity_edit, sets_visible);
REGISTER_TEST(entity_edit, edits_explicit_entity_types);
REGISTER_TEST(entity_edit, light_leaving_spot_resets_cones);
REGISTER_TEST(entity_edit, setting_a_target_maintains_the_entity_target_flags);
TEST_MAIN_END()
