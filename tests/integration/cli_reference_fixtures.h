/* Typed, nested and unresolved reference fixtures for the CLI validator. */
#ifndef CLI_REFERENCE_FIXTURES_H
#define CLI_REFERENCE_FIXTURES_H

static bool create_dangling_reference_fixture(const char *path) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    if (!ctx) return false;

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (!document) {
        nmo_context_release(ctx);
        return false;
    }

    nmo_object_id_t group_id = 0;
    bool ok = false;

    if (nmo_document_internal_create_object(document, NMO_CID_GROUP, "dangling-group",
            (nmo_guid_t){0, 0}, &group_id, NULL) != NMO_OK) {
        goto cleanup;
    }

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_object_t *group_obj = nmo_object_repository_find_by_id(repo, group_id);
    if (!group_obj || !group_obj->state) {
        goto cleanup;
    }

    nmo_group_state_t *group_state = (nmo_group_state_t *)group_obj->state;
    nmo_array_clear(&group_state->object_ids);
    if (nmo_array_reserve(&group_state->object_ids, 1) != NMO_OK) {
        goto cleanup;
    }
    nmo_ref_t *refs = NULL;
    if (nmo_array_extend(&group_state->object_ids, 1, (void **)&refs) != NMO_OK) {
        goto cleanup;
    }
    refs[0] = nmo_ref_from_raw(99999u);

    nmo_save_options_t save_opts = nmo_save_options_default();
    ok = (nmo_document_internal_save_file(document, path, &save_opts, NULL) == NMO_OK);

cleanup:
    nmo_document_release(document);
    nmo_context_release(ctx);
    return ok;
}

static bool create_typed_dangling_reference_fixture(const char *path) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    if (ctx == NULL) return false;
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        nmo_context_release(ctx);
        return false;
    }

    nmo_object_id_t behavior_id = 0;
    bool ok = false;
    if (nmo_document_internal_create_object(
            document, NMO_CID_BEHAVIOR, "typed-dangling-behavior",
            (nmo_guid_t){0, 0}, &behavior_id, NULL) != NMO_OK) {
        goto cleanup;
    }
    nmo_object_t *object = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(document), behavior_id);
    if (object == NULL || object->state == NULL) goto cleanup;

    nmo_behavior_state_t *behavior = (nmo_behavior_state_t *)object->state;
    nmo_behavior_ref_t unresolved = {
        .ref = nmo_ref_from_raw(987654u),
        .chunk = NULL
    };
    if (nmo_array_append(&behavior->inputs, &unresolved) != NMO_OK) {
        goto cleanup;
    }
    behavior->save_flags |= CK_STATESAVE_BEHAVIORINPUTS;
    behavior->has_save_flags = true;

    nmo_save_options_t save_opts = nmo_save_options_default();
    ok = nmo_document_internal_save_file(document, path, &save_opts, NULL) == NMO_OK;

cleanup:
    nmo_document_release(document);
    nmo_context_release(ctx);
    return ok;
}

static bool create_behavior_input_parameter_fixture(const char *path) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    if (ctx == NULL) return false;
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        nmo_context_release(ctx);
        return false;
    }

    nmo_object_id_t input_id = 0;
    nmo_object_id_t behavior_id = 0;
    bool ok = false;
    if (nmo_document_internal_create_object(
            document, NMO_CID_PARAMETERIN, "input",
            (nmo_guid_t){0, 0}, &input_id, NULL) != NMO_OK ||
        nmo_document_internal_create_object(
            document, NMO_CID_BEHAVIOR, "behavior",
            (nmo_guid_t){0, 0}, &behavior_id, NULL) != NMO_OK) {
        goto cleanup;
    }

    nmo_object_t *object = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(document), behavior_id);
    if (object == NULL || object->state == NULL) goto cleanup;

    nmo_behavior_state_t *behavior = (nmo_behavior_state_t *)object->state;
    nmo_behavior_ref_t input = nmo_behavior_ref_from_id(input_id);
    if (nmo_array_append(&behavior->in_parameters, &input) != NMO_OK) {
        goto cleanup;
    }
    behavior->save_flags |= CK_STATESAVE_BEHAVIORINPARAMS;
    behavior->has_save_flags = true;

    nmo_save_options_t save_opts = nmo_save_options_default();
    ok = nmo_document_internal_save_file(document, path, &save_opts, NULL) == NMO_OK;

cleanup:
    nmo_document_release(document);
    nmo_context_release(ctx);
    return ok;
}

static bool create_nested_dangling_reference_fixture(const char *path) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    if (ctx == NULL) return false;
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        nmo_context_release(ctx);
        return false;
    }

    nmo_object_id_t scene_id = 0;
    bool ok = false;
    if (nmo_document_internal_create_object(
            document, NMO_CID_SCENE, "nested-dangling-scene",
            (nmo_guid_t){0, 0}, &scene_id, NULL) != NMO_OK) {
        goto cleanup;
    }
    nmo_object_t *object = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(document), scene_id);
    if (object == NULL || object->state == NULL) goto cleanup;

    nmo_scene_object_desc_t desc = {0};
    desc.ref = nmo_ref_from_raw(876543u);
    if (nmo_array_append(
            &((nmo_scene_state_t *)object->state)->object_descs,
            &desc) != NMO_OK) {
        goto cleanup;
    }

    nmo_save_options_t save_opts = nmo_save_options_default();
    ok = nmo_document_internal_save_file(document, path, &save_opts, NULL) == NMO_OK;

cleanup:
    nmo_document_release(document);
    nmo_context_release(ctx);
    return ok;
}

static bool create_skin_dangling_reference_fixture(const char *path) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    if (ctx == NULL) return false;
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        nmo_context_release(ctx);
        return false;
    }

    nmo_object_id_t entity_id = 0;
    bool ok = false;
    if (nmo_document_internal_create_object(
            document, NMO_CID_3DENTITY, "skin-dangling-entity",
            (nmo_guid_t){0, 0}, &entity_id, NULL) != NMO_OK) {
        goto cleanup;
    }
    nmo_object_t *object = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(document), entity_id);
    if (object == NULL || object->state == NULL) goto cleanup;

    nmo_3dentity_skin_bone_t bone = {0};
    nmo_3dentity_skin_t skin = {0};
    bone.bone = nmo_ref_from_raw(765432u);
    skin.bone_count = 1;
    skin.bones = &bone;
    nmo_3dentity_state_t *state = (nmo_3dentity_state_t *)object->state;
    state->skin = &skin;

    nmo_save_options_t save_opts = nmo_save_options_default();
    ok = nmo_document_internal_save_file(document, path, &save_opts, NULL) == NMO_OK;
    state->skin = NULL;

cleanup:
    nmo_document_release(document);
    nmo_context_release(ctx);
    return ok;
}

static bool create_dataarray_dangling_reference_fixture(const char *path) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    if (ctx == NULL) return false;
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        nmo_context_release(ctx);
        return false;
    }

    nmo_object_id_t dataarray_id = 0;
    bool ok = false;
    if (nmo_document_internal_create_object(
            document, NMO_CID_DATAARRAY, "dataarray-dangling-object",
            (nmo_guid_t){0, 0}, &dataarray_id, NULL) != NMO_OK) {
        goto cleanup;
    }
    nmo_object_t *object = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(document), dataarray_id);
    if (object == NULL || object->state == NULL) goto cleanup;

    nmo_dataarray_column_format_t format = {
        .name = "object",
        .type = CKARRAYTYPE_OBJECT,
    };
    nmo_dataarray_cell_t cell = {0};
    cell.object_ref = nmo_ref_from_raw(654321u);
    nmo_dataarray_row_t row = {
        .column_count = 1,
        .cells = &cell,
    };
    nmo_dataarray_state_t *state = (nmo_dataarray_state_t *)object->state;
    state->column_count = 1;
    state->column_formats = &format;
    state->row_count = 1;
    state->rows = &row;

    nmo_save_options_t save_opts = nmo_save_options_default();
    ok = nmo_document_internal_save_file(document, path, &save_opts, NULL) == NMO_OK;

cleanup:
    nmo_document_release(document);
    nmo_context_release(ctx);
    return ok;
}

static bool create_class_mismatch_reference_fixture(const char *path) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    if (ctx == NULL) return false;
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        nmo_context_release(ctx);
        return false;
    }

    nmo_object_id_t entity_id = 0;
    nmo_object_id_t material_id = 0;
    bool ok = false;
    if (nmo_document_internal_create_object(
            document, NMO_CID_3DENTITY, "mismatched-entity",
            (nmo_guid_t){0, 0}, &entity_id, NULL) != NMO_OK ||
        nmo_document_internal_create_object(
            document, NMO_CID_MATERIAL, "not-a-mesh",
            (nmo_guid_t){0, 0}, &material_id, NULL) != NMO_OK) {
        goto cleanup;
    }
    nmo_object_t *entity = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(document), entity_id);
    if (entity == NULL || entity->state == NULL) goto cleanup;
    ((nmo_3dentity_state_t *)entity->state)->current_mesh =
        nmo_ref_from_id(material_id);

    nmo_save_options_t save_opts = nmo_save_options_default();
    ok = nmo_document_internal_save_file(document, path, &save_opts, NULL) == NMO_OK;

cleanup:
    nmo_document_release(document);
    nmo_context_release(ctx);
    return ok;
}

static bool create_typed_scalar_class_mismatch_fixture(const char *path) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    if (ctx == NULL) return false;
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        nmo_context_release(ctx);
        return false;
    }

    nmo_object_id_t material_id = 0;
    nmo_object_id_t camera_id = 0;
    bool ok = false;
    if (nmo_document_internal_create_object(
            document, NMO_CID_MATERIAL, "not-an-entity",
            (nmo_guid_t){0, 0}, &material_id, NULL) != NMO_OK ||
        nmo_document_internal_create_object(
            document, NMO_CID_TARGETCAMERA, "mismatched-target-camera",
            (nmo_guid_t){0, 0}, &camera_id, NULL) != NMO_OK) {
        goto cleanup;
    }

    nmo_object_t *camera = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(document), camera_id);
    if (camera == NULL || camera->state == NULL) goto cleanup;
    nmo_targetcamera_state_t *state =
        (nmo_targetcamera_state_t *)camera->state;
    state->has_target = 1;
    state->target = nmo_ref_from_id(material_id);

    nmo_save_options_t save_opts = nmo_save_options_default();
    ok = nmo_document_internal_save_file(document, path, &save_opts, NULL) == NMO_OK;

cleanup:
    nmo_document_release(document);
    nmo_context_release(ctx);
    return ok;
}

#endif
