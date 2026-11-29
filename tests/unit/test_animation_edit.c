#include "test_framework.h"

#include "runtime/nmo_document.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_animation_schemas.h"
#include "object/nmo_animation_edit.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_edit.h"
#include "type/nmo_object_guids.h"
#include "object/nmo_object_query.h"
#include "object/nmo_context.h"
#include "runtime/nmo_workspace.h"
#include "type/nmo_type_query.h"
#include "core/nmo_allocator.h"
#include <stdlib.h>

static void create_workspace(
    nmo_context_t **out_ctx,
    nmo_document_t **out_doc,
    nmo_workspace_t **out_workspace)
{
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(doc);
    nmo_workspace_t *workspace = NULL;
    ASSERT_EQ(NMO_OK, nmo_workspace_create(ctx, doc, &workspace));
    *out_ctx = ctx;
    *out_doc = doc;
    *out_workspace = workspace;
}

static void destroy_workspace(
    nmo_context_t *ctx,
    nmo_document_t *doc,
    nmo_workspace_t *workspace)
{
    nmo_workspace_destroy(workspace);
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

static nmo_object_t *find_object(nmo_document_t *doc, nmo_object_id_t id)
{
    nmo_object_t *object = NULL;
    if (nmo_object_query_find_first(
            doc,
            &(nmo_object_query_t){.object_id = id},
            &object,
            NULL) != NMO_OK) {
        return NULL;
    }
    return object;
}

TEST(animation_edit, sets_object_animation_metadata)
{
    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    nmo_workspace_t *workspace = NULL;
    create_workspace(&ctx, &doc, &workspace);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(nmo_workspace_get_document(workspace), "animation", &edit));

    nmo_object_id_t animation_id = 0;
    nmo_object_id_t entity_id = 0;
    nmo_object_id_t material_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_OBJECTANIMATION,
                      .name = "Animation",
                  },
                  &animation_id));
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

    ASSERT_EQ(NMO_OK,
              nmo_animation_edit_set_object_animation(
                  edit,
                  animation_id,
                  &(nmo_object_animation_settings_t){
                      .format = CKOBJANIM_FORMAT_CONTROLLERS,
                      .entity_id = entity_id,
                      .has_root_position = true,
                      .root_position = {1.0f, 2.0f, 3.0f},
                      .has_flags = true,
                      .flags = 7u,
                      .has_length = true,
                      .length = 12.5f,
                  }));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_animation_edit_set_object_animation(edit, animation_id, NULL));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_animation_edit_set_object_animation(
                  edit,
                  material_id,
                  &(nmo_object_animation_settings_t){
                      .format = CKOBJANIM_FORMAT_CONTROLLERS,
                      .entity_id = entity_id,
                  }));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_animation_edit_set_object_animation(
                  edit,
                  animation_id,
                  &(nmo_object_animation_settings_t){
                      .format = CKOBJANIM_FORMAT_CONTROLLERS,
                      .entity_id = material_id,
                  }));
    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_animation_edit_set_object_animation(
                  edit,
                  animation_id,
                  &(nmo_object_animation_settings_t){
                      .format = CKOBJANIM_FORMAT_CONTROLLERS,
                      .entity_id = 999999u,
                  }));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_object_t *animation_object = find_object(doc, animation_id);
    ASSERT_NOT_NULL(animation_object);
    const nmo_objectanimation_state_t *animation =
        (const nmo_objectanimation_state_t *)nmo_object_get_state(animation_object);
    ASSERT_NOT_NULL(animation);
    ASSERT_EQ(CKOBJANIM_FORMAT_CONTROLLERS, animation->format);
    ASSERT_EQ(entity_id, nmo_ref_runtime_id(&animation->entity));
    ASSERT_TRUE(animation->has_root_pos);
    ASSERT_FLOAT_EQ(1.0f, animation->root_pos.x, 0.0001f);
    ASSERT_FLOAT_EQ(2.0f, animation->root_pos.y, 0.0001f);
    ASSERT_FLOAT_EQ(3.0f, animation->root_pos.z, 0.0001f);
    ASSERT_EQ(7u, animation->flags);
    ASSERT_TRUE(animation->has_length);
    ASSERT_FLOAT_EQ(12.5f, animation->length, 0.0001f);

    destroy_workspace(ctx, doc, workspace);
}

TEST(animation_edit, sets_object_animation_controllers)
{
    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    nmo_workspace_t *workspace = NULL;
    create_workspace(&ctx, &doc, &workspace);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(nmo_workspace_get_document(workspace), "animation", &edit));

    nmo_object_id_t animation_id = 0;
    nmo_object_id_t entity_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_OBJECTANIMATION,
                      .name = "Animation",
                  },
                  &animation_id));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_3DENTITY,
                      .name = "Entity",
                  },
                  &entity_id));

    float position_keys[] = {
        0.0f, 1.0f, 2.0f, 3.0f,
        1.0f, 4.0f, 5.0f, 6.0f,
    };
    nmo_objanim_controller_t controllers[] = {
        {
            .type = 0x637c4301u,
            .key_count = 2u,
            .data_size = sizeof(position_keys),
            .data = position_keys,
        },
    };
    nmo_objanim_controller_t malformed[] = {
        {
            .type = 0x637c4301u,
            .key_count = 1u,
            .data_size = sizeof(position_keys) - sizeof(float),
            .data = position_keys,
        },
    };

    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_animation_edit_set_object_animation(
                  edit,
                  animation_id,
                  &(nmo_object_animation_settings_t){
                      .format = CKOBJANIM_FORMAT_CONTROLLERS,
                      .entity_id = entity_id,
                      .controller_count = 1u,
                      .controllers = malformed,
                  }));
    ASSERT_EQ(NMO_OK,
              nmo_animation_edit_set_object_animation(
                  edit,
                  animation_id,
                  &(nmo_object_animation_settings_t){
                      .format = CKOBJANIM_FORMAT_CONTROLLERS,
                      .entity_id = entity_id,
                      .controller_count = 1u,
                      .controllers = controllers,
                  }));

    position_keys[1] = 99.0f;
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_object_t *animation_object = find_object(doc, animation_id);
    ASSERT_NOT_NULL(animation_object);
    const nmo_objectanimation_state_t *animation =
        (const nmo_objectanimation_state_t *)nmo_object_get_state(animation_object);
    ASSERT_NOT_NULL(animation);
    ASSERT_EQ(CKOBJANIM_FORMAT_CONTROLLERS, animation->format);
    ASSERT_EQ(1u, animation->controller_count);
    ASSERT_NOT_NULL(animation->controllers);
    ASSERT_EQ(0x637c4301u, animation->controllers[0].type);
    ASSERT_EQ(2u, animation->controllers[0].key_count);
    ASSERT_EQ(sizeof(position_keys), animation->controllers[0].data_size);
    ASSERT_NOT_NULL(animation->controllers[0].data);
    const float *stored_keys = (const float *)animation->controllers[0].data;
    ASSERT_FLOAT_EQ(1.0f, stored_keys[1], 0.0001f);
    ASSERT_FLOAT_EQ(6.0f, stored_keys[7], 0.0001f);

    destroy_workspace(ctx, doc, workspace);
}

TEST(animation_edit, scale_axis_key_size_depends_on_format)
{
    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    nmo_workspace_t *workspace = NULL;
    create_workspace(&ctx, &doc, &workspace);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(nmo_workspace_get_document(workspace), "animation", &edit));

    nmo_object_id_t animation_id = 0;
    nmo_object_id_t entity_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_OBJECTANIMATION,
                      .name = "Animation",
                  },
                  &animation_id));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_3DENTITY,
                      .name = "Entity",
                  },
                  &entity_id));

    /* time, unused float, quaternion / time, quaternion */
    float legacy_key[6] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    nmo_objanim_controller_t padded = {
        .type = 0x2f200b08u,
        .key_count = 1u,
        .data_size = sizeof(legacy_key),
        .data = legacy_key,
    };
    nmo_objanim_controller_t compact = padded;
    compact.data_size = 5u * sizeof(float);

    nmo_object_animation_settings_t settings = {
        .format = CKOBJANIM_FORMAT_NEWDATA,
        .entity_id = entity_id,
        .controller_count = 1u,
        .controllers = &padded,
    };
    ASSERT_EQ(NMO_OK,
              nmo_animation_edit_set_object_animation(edit, animation_id, &settings));
    settings.controllers = &compact;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_animation_edit_set_object_animation(edit, animation_id, &settings));

    settings.format = CKOBJANIM_FORMAT_CONTROLLERS;
    ASSERT_EQ(NMO_OK,
              nmo_animation_edit_set_object_animation(edit, animation_id, &settings));
    settings.controllers = &padded;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_animation_edit_set_object_animation(edit, animation_id, &settings));

    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    destroy_workspace(ctx, doc, workspace);
}

TEST(animation_edit, sets_object_animation_morph_keys)
{
    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    nmo_workspace_t *workspace = NULL;
    create_workspace(&ctx, &doc, &workspace);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(nmo_workspace_get_document(workspace), "animation", &edit));

    nmo_object_id_t animation_id = 0;
    nmo_object_id_t entity_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_OBJECTANIMATION,
                      .name = "MorphAnimation",
                  },
                  &animation_id));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_create(
                  edit,
                  &(nmo_object_create_desc_t){
                      .class_id = NMO_CID_3DENTITY,
                      .name = "Entity",
                  },
                  &entity_id));

    float morph_payload[] = {
        1.0f, 2.0f, 3.0f,
        4.0f, 5.0f, 6.0f,
    };
    nmo_objanim_morph_key_t morph_keys[] = {
        {
            .time_step = 0.25f,
            .data_size = sizeof(morph_payload),
            .data = morph_payload,
        },
    };
    nmo_objanim_morph_key_t malformed[] = {
        {
            .time_step = 0.5f,
            .data_size = 0u,
            .data = morph_payload,
        },
    };

    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_animation_edit_set_object_animation(
                  edit,
                  animation_id,
                  &(nmo_object_animation_settings_t){
                      .format = CKOBJANIM_FORMAT_NEWDATA,
                      .entity_id = entity_id,
                      .morph_key_count = 1u,
                      .morph_keys = malformed,
                  }));
    ASSERT_EQ(NMO_OK,
              nmo_animation_edit_set_object_animation(
                  edit,
                  animation_id,
                  &(nmo_object_animation_settings_t){
                      .format = CKOBJANIM_FORMAT_NEWDATA,
                      .entity_id = entity_id,
                      .morph_key_count = 1u,
                      .morph_keys = morph_keys,
                  }));

    morph_payload[1] = 99.0f;
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_object_t *animation_object = find_object(doc, animation_id);
    ASSERT_NOT_NULL(animation_object);
    const nmo_objectanimation_state_t *animation =
        (const nmo_objectanimation_state_t *)nmo_object_get_state(animation_object);
    ASSERT_NOT_NULL(animation);
    ASSERT_EQ(CKOBJANIM_FORMAT_NEWDATA, animation->format);
    ASSERT_EQ(1u, animation->morph_key_parsed_count);
    ASSERT_NOT_NULL(animation->morph_keys);
    ASSERT_FLOAT_EQ(0.25f, animation->morph_keys[0].time_step, 0.0001f);
    ASSERT_EQ(sizeof(morph_payload), animation->morph_keys[0].data_size);
    ASSERT_NOT_NULL(animation->morph_keys[0].data);
    const float *stored_payload = (const float *)animation->morph_keys[0].data;
    ASSERT_FLOAT_EQ(2.0f, stored_payload[1], 0.0001f);
    ASSERT_FLOAT_EQ(6.0f, stored_payload[5], 0.0001f);

    destroy_workspace(ctx, doc, workspace);
}

TEST(animation_edit, edits_explicit_animation_types)
{
    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    nmo_workspace_t *workspace = NULL;
    create_workspace(&ctx, &doc, &workspace);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK,
              nmo_document_edit_begin(
                  nmo_workspace_get_document(workspace), "typed animation", &edit));
    nmo_object_id_t animation_id = 0u;
    nmo_object_id_t entity_id = 0u;
    nmo_object_id_t conflicting_animation_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){
            .class_id = NMO_CID_OBJECT,
            .name = "Typed animation",
            .type_guid = CKPGUID_OBJECTANIMATION,
        },
        &animation_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){
            .class_id = NMO_CID_OBJECT,
            .name = "Typed entity",
            .type_guid = CKPGUID_3DENTITY,
        },
        &entity_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit,
        &(nmo_object_create_desc_t){
            .class_id = NMO_CID_OBJECTANIMATION,
            .name = "Conflicting animation",
            .type_guid = CKPGUID_MATERIAL,
        },
        &conflicting_animation_id));

    const nmo_object_animation_settings_t settings = {
        .format = CKOBJANIM_FORMAT_CONTROLLERS,
        .entity_id = entity_id,
        .has_length = true,
        .length = 8.0f,
    };
    ASSERT_EQ(NMO_OK, nmo_animation_edit_set_object_animation(
        edit, animation_id, &settings));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_animation_edit_set_object_animation(
                  edit, conflicting_animation_id, &settings));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_objectanimation_state_t *animation =
        (nmo_objectanimation_state_t *)
            nmo_type_query_object_get_ancestor_state_by_guid(
                nmo_context_get_type_registry(ctx),
                find_object(doc, animation_id),
                CKPGUID_OBJECTANIMATION);
    ASSERT_NOT_NULL(animation);
    ASSERT_EQ(entity_id, nmo_ref_runtime_id(&animation->entity));
    ASSERT_TRUE(animation->has_length);
    ASSERT_FLOAT_EQ(8.0f, animation->length, 0.0001f);

    destroy_workspace(ctx, doc, workspace);
}

typedef struct animation_edit_fail_allocator {
    int fail_large;
    size_t rejected;
} animation_edit_fail_allocator_t;

static void *animation_edit_alloc(void *user, size_t size, size_t alignment) {
    animation_edit_fail_allocator_t *probe = user;
    if (probe->fail_large && size >= 1024u * 1024u) {
        ++probe->rejected;
        return NULL;
    }
    nmo_allocator_t allocator = nmo_allocator_default();
    return allocator.alloc(allocator.user_data, size, alignment);
}

static void animation_edit_free(void *user, void *pointer) {
    (void)user;
    nmo_allocator_t allocator = nmo_allocator_default();
    allocator.free(allocator.user_data, pointer);
}

TEST(animation_edit, allocation_failure_preserves_the_current_animation) {
    for (int morph = 0; morph < 2; ++morph) {
        animation_edit_fail_allocator_t probe = {0};
        nmo_allocator_t allocator = {0};
        allocator.alloc = animation_edit_alloc;
        allocator.free = animation_edit_free;
        allocator.user_data = &probe;
        nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){.allocator = &allocator});
        ASSERT_NOT_NULL(ctx);
        nmo_document_t *doc = nmo_document_create(ctx, NULL);
        ASSERT_NOT_NULL(doc);
        nmo_workspace_t *workspace = NULL;
        ASSERT_EQ(NMO_OK, nmo_workspace_create(ctx, doc, &workspace));
        nmo_document_edit_t *edit = NULL;
        ASSERT_EQ(NMO_OK, nmo_document_edit_begin(nmo_workspace_get_document(workspace), "atomic animation", &edit));
        nmo_object_id_t animation_id = 0u, entity_id = 0u;
        ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit,
            &(nmo_object_create_desc_t){.class_id = NMO_CID_OBJECTANIMATION}, &animation_id));
        ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit,
            &(nmo_object_create_desc_t){.class_id = NMO_CID_3DENTITY}, &entity_id));
        nmo_objectanimation_state_t *state = nmo_object_get_state(find_object(doc, animation_id));
        ASSERT_NOT_NULL(state);
        uint8_t before[sizeof(*state)];
        memcpy(before, state, sizeof(before));
        const uint32_t payload_size = 1200000u; /* Whole vertices and position keys. */
        void *payload = calloc(1u, payload_size);
        ASSERT_NOT_NULL(payload);
        float small_key[4] = {0};
        nmo_objanim_controller_t controller = {
            .type = 0x637c4301u,
            .key_count = morph ? 1u : payload_size / 16u,
            .data_size = morph ? sizeof(small_key) : payload_size,
            .data = morph ? small_key : payload,
        };
        nmo_objanim_morph_key_t morph_key = {.data_size = payload_size, .data = payload};
        nmo_object_animation_settings_t settings = {
            .format = morph ? CKOBJANIM_FORMAT_NEWDATA : CKOBJANIM_FORMAT_CONTROLLERS,
            .entity_id = entity_id,
            .has_flags = true, .flags = 77u,
            .has_length = true, .length = 12.5f,
            .controller_count = 1u, .controllers = &controller,
            .morph_key_count = morph ? 1u : 0u,
            .morph_keys = morph ? &morph_key : NULL,
        };
        probe.fail_large = 1;
        const nmo_status_t status = nmo_animation_edit_set_object_animation(edit, animation_id, &settings);
        probe.fail_large = 0;
        ASSERT_EQ(NMO_ERR_NOMEM, status);
        ASSERT_TRUE(probe.rejected > 0u);
        ASSERT_MEM_EQ(before, state, sizeof(before));
        /* The same edit remains usable after a rejected operation. */
        controller.key_count = 1u;
        controller.data_size = sizeof(small_key);
        controller.data = small_key;
        settings.format = CKOBJANIM_FORMAT_CONTROLLERS;
        settings.morph_key_count = 0u;
        settings.morph_keys = NULL;
        ASSERT_EQ(NMO_OK, nmo_animation_edit_set_object_animation(edit, animation_id, &settings));
        ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
        ASSERT_EQ(77u, state->flags);
        ASSERT_EQ(1u, state->controller_count);
        free(payload);
        destroy_workspace(ctx, doc, workspace);
    }
}

TEST(animation_edit, unrepresentable_record_arrays_are_rejected_before_iteration) {
    nmo_context_t *ctx = NULL;
    nmo_document_t *doc = NULL;
    nmo_workspace_t *workspace = NULL;
    create_workspace(&ctx, &doc, &workspace);
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(nmo_workspace_get_document(workspace), "array extents", &edit));
    nmo_object_id_t animation_id = 0u, entity_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit,
        &(nmo_object_create_desc_t){.class_id = NMO_CID_OBJECTANIMATION}, &animation_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit,
        &(nmo_object_create_desc_t){.class_id = NMO_CID_3DENTITY}, &entity_id));
    nmo_objectanimation_state_t *state = nmo_object_get_state(find_object(doc, animation_id));
    ASSERT_NOT_NULL(state);
    uint8_t before[sizeof(*state)];
    memcpy(before, state, sizeof(before));
    float payload[4] = {0};
    nmo_objanim_controller_t controller = {
        .type = 0x637c4301u, .key_count = 1u, .data_size = sizeof(payload), .data = payload,
    };
    nmo_objanim_morph_key_t morph = {.data_size = 12u, .data = payload};
    nmo_object_animation_settings_t settings = {
        .format = CKOBJANIM_FORMAT_CONTROLLERS, .entity_id = entity_id,
        .controller_count = SIZE_MAX / sizeof(controller) + 1u,
        .controllers = &controller,
    };
    /* On 32-bit, these counts fit the wire integer but not their host record
       arrays. Never inspect the dummy records using the impossible counts. */
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_animation_edit_set_object_animation(edit, animation_id, &settings));
    ASSERT_MEM_EQ(before, state, sizeof(before));
    settings.controller_count = 0u;
    settings.controllers = NULL;
    settings.format = CKOBJANIM_FORMAT_NEWDATA;
    settings.morph_key_count = SIZE_MAX / sizeof(morph) + 1u;
    settings.morph_keys = &morph;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_animation_edit_set_object_animation(edit, animation_id, &settings));
    ASSERT_MEM_EQ(before, state, sizeof(before));
    nmo_document_edit_rollback(edit);
    destroy_workspace(ctx, doc, workspace);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(animation_edit, unrepresentable_record_arrays_are_rejected_before_iteration);
REGISTER_TEST(animation_edit, allocation_failure_preserves_the_current_animation);
REGISTER_TEST(animation_edit, sets_object_animation_metadata);
REGISTER_TEST(animation_edit, sets_object_animation_controllers);
REGISTER_TEST(animation_edit, scale_axis_key_size_depends_on_format);
REGISTER_TEST(animation_edit, sets_object_animation_morph_keys);
REGISTER_TEST(animation_edit, edits_explicit_animation_types);
TEST_MAIN_END()
