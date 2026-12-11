#include "test_framework.h"
#include <string.h>
#include "object/nmo_context.h"
#include "object/nmo_object_edit.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "document/nmo_behavior_link_edit.h"
#include "document/nmo_document_save.h"
#include "document/nmo_document_load.h"
#include "format/nmo_chunk.h"
#include "document/nmo_document_edit.h"
#include "../../src/document/document_internal.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_class_ids.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_animation_schemas.h"
#include "object/nmo_ref.h"
#include "type/nmo_type_system.h"
#include "type/nmo_type_runtime.h"

/* ── Hook probe state ─────────────────────────────────────────── */

static int g_remap_call_count = 0;
static int g_remap_fail_from = -1; /* fail every call from this count on */

static nmo_status_t remap_counting_hook(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)instance;
    (void)type;
    (void)context;
    g_remap_call_count++;
    if (g_remap_fail_from > 0 && g_remap_call_count >= g_remap_fail_from) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    return NMO_OK;
}

static int g_pre_delete_call_count = 0;
static int g_pre_delete_fail_at = -1; /* fail when call_count == this value */

static nmo_status_t pre_delete_counting_hook(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)instance;
    (void)type;
    (void)context;
    g_pre_delete_call_count++;
    if (g_pre_delete_call_count == g_pre_delete_fail_at) {
        return NMO_ERR_INVALID_STATE;
    }
    return NMO_OK;
}

/* ── Helpers ──────────────────────────────────────────────────── */

static nmo_type_vtable_t *get_mutable_vtable(nmo_context_t *ctx, nmo_class_id_t cid)
{
    nmo_type_registry_t *registry = nmo_context_get_type_registry(ctx);
    const nmo_type_descriptor_t *type =
        nmo_type_registry_find_by_class_id_inherited(registry, cid);
    if (type == NULL || type->vtable == NULL) return NULL;
    return (nmo_type_vtable_t *)(void *)type->vtable;
}

/* ── Tests ────────────────────────────────────────────────────── */

/**
 * When pre_delete hook fails on the 2nd object under STRICT mode,
 * no objects should be detached - all 3 must remain in the repository.
 */
TEST(delete_rollback, pre_delete_failure_strict_no_detach) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_type_vtable_t *vt = get_mutable_vtable(ctx, NMO_CID_OBJECT);
    ASSERT_NOT_NULL(vt);
    nmo_type_pre_delete_fn old_pre_delete = vt->pre_delete;
    vt->pre_delete = pre_delete_counting_hook;

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t ids[3] = {0};
    for (int i = 0; i < 3; i++) {
        ASSERT_EQ(NMO_OK,
            nmo_document_internal_create_object(document, NMO_CID_OBJECT, "obj",
                (nmo_guid_t){0, 0}, &ids[i], NULL));
    }

    /* Hook will fail on the 2nd call */
    g_pre_delete_call_count = 0;
    g_pre_delete_fail_at = 2;

    nmo_runtime_report_t report = {0};
    int result = nmo_document_internal_destroy_objects(
        document, ids, 3,
        NMO_RUNTIME_REQUEST_STRICT,
        &report);

    vt->pre_delete = old_pre_delete;

    /* Delete must have failed */
    ASSERT_NE(NMO_OK, result);

    /* All 3 objects must still be in the repository (no partial detach) */
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    for (int i = 0; i < 3; i++) {
        ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, ids[i]));
    }

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/**
 * Without STRICT, hook failure is tolerated and all objects are deleted.
 */
TEST(delete_rollback, pre_delete_failure_non_strict_proceeds) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_type_vtable_t *vt = get_mutable_vtable(ctx, NMO_CID_OBJECT);
    ASSERT_NOT_NULL(vt);
    nmo_type_pre_delete_fn old_pre_delete = vt->pre_delete;
    vt->pre_delete = pre_delete_counting_hook;

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t ids[3] = {0};
    for (int i = 0; i < 3; i++) {
        ASSERT_EQ(NMO_OK,
            nmo_document_internal_create_object(document, NMO_CID_OBJECT, "obj",
                (nmo_guid_t){0, 0}, &ids[i], NULL));
    }

    g_pre_delete_call_count = 0;
    g_pre_delete_fail_at = 2; /* still fails on 2nd, but non-STRICT */

    nmo_runtime_report_t report = {0};
    int result = nmo_document_internal_destroy_objects(
        document, ids, 3,
        NMO_RUNTIME_REQUEST_DEFAULT,
        &report);

    vt->pre_delete = old_pre_delete;

    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(3u, report.deleted_objects);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/**
 * When all hooks pass, normal deletion proceeds as expected.
 */
TEST(delete_rollback, all_hooks_pass) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_type_vtable_t *vt = get_mutable_vtable(ctx, NMO_CID_OBJECT);
    ASSERT_NOT_NULL(vt);
    nmo_type_pre_delete_fn old_pre_delete = vt->pre_delete;
    vt->pre_delete = pre_delete_counting_hook;

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t ids[3] = {0};
    for (int i = 0; i < 3; i++) {
        ASSERT_EQ(NMO_OK,
            nmo_document_internal_create_object(document, NMO_CID_OBJECT, "obj",
                (nmo_guid_t){0, 0}, &ids[i], NULL));
    }

    g_pre_delete_call_count = 0;
    g_pre_delete_fail_at = -1; /* never fail */

    nmo_runtime_report_t report = {0};
    int result = nmo_document_internal_destroy_objects(
        document, ids, 3,
        NMO_RUNTIME_REQUEST_STRICT,
        &report);

    vt->pre_delete = old_pre_delete;

    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(3u, report.deleted_objects);

    /* All objects should be gone */
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    for (int i = 0; i < 3; i++) {
        ASSERT_NULL(nmo_object_repository_find_by_id(repo, ids[i]));
    }

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/**
 * CASCADE delete should remove orphaned included files whose owners are all gone.
 */
TEST(delete_rollback, cascade_removes_orphaned_included_files) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    /* Create an object that will own an included file */
    nmo_object_id_t owner_id = 0;
    ASSERT_EQ(NMO_OK,
        nmo_document_internal_create_object(document, 1, "texture-owner",
            (nmo_guid_t){0, 0}, &owner_id, NULL));

    /* Add an included file owned by this object */
    const char payload[] = "fake-texture-data";
    nmo_included_file_metadata_t meta = {0};
    meta.owner_ids = &owner_id;
    meta.owner_count = 1;
    ASSERT_EQ(NMO_OK,
        nmo_document_internal_add_included_file_ex(document, "texture.bmp",
            payload, sizeof(payload), &meta));

    /* Verify the file exists */
    uint32_t file_count = 0;
    nmo_document_get_included_files(document, &file_count);
    ASSERT_EQ(1u, file_count);

    /* Delete the owner with CASCADE - should also remove the included file */
    nmo_runtime_report_t report = {0};
    ASSERT_EQ(NMO_OK,
        nmo_document_internal_destroy_objects(document, &owner_id, 1,
            NMO_RUNTIME_REQUEST_CASCADE, &report));
    ASSERT_EQ(1u, report.deleted_objects);

    /* Included file should be gone */
    nmo_document_get_included_files(document, &file_count);
    ASSERT_EQ(0u, file_count);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/**
 * Non-CASCADE delete should NOT remove included files (even if owner is deleted).
 */
TEST(delete_rollback, non_cascade_preserves_included_files) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t owner_id = 0;
    ASSERT_EQ(NMO_OK,
        nmo_document_internal_create_object(document, 1, "texture-owner",
            (nmo_guid_t){0, 0}, &owner_id, NULL));

    const char payload[] = "fake-texture-data";
    nmo_included_file_metadata_t meta = {0};
    meta.owner_ids = &owner_id;
    meta.owner_count = 1;
    ASSERT_EQ(NMO_OK,
        nmo_document_internal_add_included_file_ex(document, "texture.bmp",
            payload, sizeof(payload), &meta));

    /* Delete owner WITHOUT CASCADE */
    nmo_runtime_report_t report = {0};
    ASSERT_EQ(NMO_OK,
        nmo_document_internal_destroy_objects(document, &owner_id, 1,
            NMO_RUNTIME_REQUEST_DEFAULT, &report));

    /* Included file should still exist */
    uint32_t file_count = 0;
    nmo_document_get_included_files(document, &file_count);
    ASSERT_EQ(1u, file_count);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/**
 * The sharers of a deleted animation keep its keys, as the engine's reference
 * counted keyframe data does, and an animation whose owner is gone saves as an
 * empty CONTROLLERS animation.
 */
TEST(delete_rollback, deleting_the_owner_of_shared_keys_moves_them_to_the_sharers) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t sharer_id = 0;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        document, NMO_CID_OBJECTANIMATION, "owner", (nmo_guid_t){0, 0}, &owner_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        document, NMO_CID_OBJECTANIMATION, "sharer", (nmo_guid_t){0, 0}, &sharer_id, NULL));

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_objectanimation_state_t *owner = (nmo_objectanimation_state_t *)
        nmo_object_get_state(nmo_object_repository_find_by_id(repo, owner_id));
    nmo_objectanimation_state_t *sharer = (nmo_objectanimation_state_t *)
        nmo_object_get_state(nmo_object_repository_find_by_id(repo, sharer_id));
    ASSERT_NOT_NULL(owner);
    ASSERT_NOT_NULL(sharer);

    uint32_t keys[4] = {0x3f800000u, 1u, 2u, 3u};
    nmo_objanim_controller_t controller = {
        .type = 0x637c4301u, .key_count = 0, .data_size = sizeof(keys), .data = keys,
    };
    owner->format = CKOBJANIM_FORMAT_CONTROLLERS;
    owner->controller_count = 1;
    owner->controllers = &controller;
    owner->has_length = 1;
    owner->length = 42.0f;
    sharer->format = CKOBJANIM_FORMAT_SHARED;
    sharer->has_shared_anim = 1;
    sharer->shared_anim = nmo_ref_from_id(owner_id);

    nmo_runtime_report_t report = {0};
    ASSERT_EQ(NMO_OK, nmo_document_internal_destroy_objects(
        document, &owner_id, 1, NMO_RUNTIME_REQUEST_SAFE_DETACH, &report));

    sharer = (nmo_objectanimation_state_t *)
        nmo_object_get_state(nmo_object_repository_find_by_id(repo, sharer_id));
    ASSERT_NOT_NULL(sharer);
    ASSERT_EQ(CKOBJANIM_FORMAT_CONTROLLERS, sharer->format);
    ASSERT_EQ(1u, sharer->controller_count);
    ASSERT_EQ(sizeof(keys), sharer->controllers[0].data_size);
    ASSERT_NE((void *)keys, sharer->controllers[0].data);
    ASSERT_EQ(0, memcmp(keys, sharer->controllers[0].data, sizeof(keys)));
    ASSERT_EQ(42.0f, sharer->length);
    ASSERT_FALSE(sharer->has_shared_anim);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/**
 * A surviving object that fails its dependency check makes a STRICT safe-detach
 * delete fail before anything is detached or destroyed.
 */
TEST(delete_rollback, survivor_check_failure_strict_keeps_objects) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t doomed_id = 0;
    nmo_object_id_t survivor_id = 0;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        document, NMO_CID_OBJECT, "doomed", (nmo_guid_t){0, 0}, &doomed_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        document, NMO_CID_OBJECT, "survivor", (nmo_guid_t){0, 0}, &survivor_id, NULL));

    nmo_type_vtable_t *vt = get_mutable_vtable(ctx, NMO_CID_OBJECT);
    ASSERT_NOT_NULL(vt);
    nmo_type_remap_dependencies_fn old_remap = vt->remap_dependencies;
    vt->remap_dependencies = remap_counting_hook;
    g_remap_call_count = 0;
    g_remap_fail_from = 1;

    nmo_runtime_report_t report = {0};
    nmo_status_t result = nmo_document_internal_destroy_objects(
        document, &doomed_id, 1,
        NMO_RUNTIME_REQUEST_STRICT | NMO_RUNTIME_REQUEST_SAFE_DETACH, &report);

    vt->remap_dependencies = old_remap;

    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, result);
    ASSERT_EQ(0u, report.deleted_objects);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, doomed_id));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, survivor_id));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/**
 * Only the survivors are checked: an invalid object can still be deleted.
 */
TEST(delete_rollback, survivor_check_skips_deleted_objects) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t doomed_id = 0;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        document, NMO_CID_OBJECT, "doomed", (nmo_guid_t){0, 0}, &doomed_id, NULL));

    nmo_type_vtable_t *vt = get_mutable_vtable(ctx, NMO_CID_OBJECT);
    ASSERT_NOT_NULL(vt);
    nmo_type_remap_dependencies_fn old_remap = vt->remap_dependencies;
    vt->remap_dependencies = remap_counting_hook;
    g_remap_call_count = 0;
    g_remap_fail_from = 1;

    nmo_runtime_report_t report = {0};
    nmo_status_t result = nmo_document_internal_destroy_objects(
        document, &doomed_id, 1,
        NMO_RUNTIME_REQUEST_STRICT | NMO_RUNTIME_REQUEST_SAFE_DETACH, &report);

    vt->remap_dependencies = old_remap;

    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(0, g_remap_call_count);
    ASSERT_EQ(1u, report.deleted_objects);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/**
 * Once the objects are destroyed the delete has happened: a dependency check
 * that fails only afterwards must not report the delete as failed, or callers
 * would roll back into freed objects.
 */
TEST(delete_rollback, survivor_check_failure_after_destroy_keeps_delete) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t doomed_id = 0;
    nmo_object_id_t survivor_id = 0;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        document, NMO_CID_OBJECT, "doomed", (nmo_guid_t){0, 0}, &doomed_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        document, NMO_CID_OBJECT, "survivor", (nmo_guid_t){0, 0}, &survivor_id, NULL));

    nmo_type_vtable_t *vt = get_mutable_vtable(ctx, NMO_CID_OBJECT);
    ASSERT_NOT_NULL(vt);
    nmo_type_remap_dependencies_fn old_remap = vt->remap_dependencies;
    vt->remap_dependencies = remap_counting_hook;
    g_remap_call_count = 0;
    g_remap_fail_from = 2; /* the check before the destroy passes */

    nmo_runtime_report_t report = {0};
    nmo_status_t result = nmo_document_internal_destroy_objects(
        document, &doomed_id, 1,
        NMO_RUNTIME_REQUEST_STRICT | NMO_RUNTIME_REQUEST_SAFE_DETACH, &report);

    vt->remap_dependencies = old_remap;

    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(2, g_remap_call_count);
    ASSERT_EQ(1u, report.deleted_objects);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NULL(nmo_object_repository_find_by_id(repo, doomed_id));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, survivor_id));

    nmo_document_release(document);
    nmo_context_release(ctx);
}


TEST(delete_rollback, deferred_deletes_commit_as_one_batch)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(doc);
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    nmo_object_id_t a, b;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_OBJECT, "first", NMO_GUID_NULL, &a, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_OBJECT, "second", NMO_GUID_NULL, &b, NULL));
    nmo_document_edit_t *edit;
    const uint32_t strict = NMO_RUNTIME_REQUEST_STRICT;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "duplicate", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, a, "transient"));
    ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, &a, 1, strict, NULL));
    ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, &a, 1, strict, NULL));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_document_edit_commit(edit));
    ASSERT_EQ(2u, nmo_object_repository_get_count(repo));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, a));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_name(repo, "first"));
    ASSERT_NULL(nmo_object_repository_find_by_name(repo, "transient"));
    const char *path = NMO_TEST_SCRATCH_FILE("rollback-deletes.nmo");
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, path, NULL));
    nmo_document_t *loaded = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, path, NULL, &loaded));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_name(nmo_document_get_repository(loaded), "first"));
    nmo_document_release(loaded);
    remove(path);

    nmo_type_vtable_t *vt = get_mutable_vtable(ctx, NMO_CID_OBJECT);
    ASSERT_NOT_NULL(vt);
    nmo_type_pre_delete_fn saved = vt->pre_delete;
    for (int fail_at = 2; fail_at > 0; --fail_at) {
        ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "mixed flags", &edit));
        ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, &a, 1, 0, NULL));
        ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, &b, 1, strict, NULL));
        g_pre_delete_call_count = 0;
        g_pre_delete_fail_at = fail_at;
        vt->pre_delete = pre_delete_counting_hook;
        nmo_status_t status = nmo_document_edit_commit(edit);
        vt->pre_delete = saved;
        g_pre_delete_fail_at = -1;
        ASSERT_EQ(2, g_pre_delete_call_count);
        if (fail_at == 2) {
            ASSERT_EQ(NMO_ERR_INVALID_STATE, status);
            ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, a));
            ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, b));
        } else {
            ASSERT_EQ(NMO_OK, status);
            ASSERT_EQ(0u, nmo_object_repository_get_count(repo));
        }
    }
    nmo_document_release(doc);
    nmo_context_release(ctx);
}


TEST(delete_rollback, link_removal_shares_the_delete_batch)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    nmo_object_id_t parent, from, to, link;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_BEHAVIOR, "parent", NMO_GUID_NULL, &parent, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_BEHAVIORIO, "from", NMO_GUID_NULL, &from, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_BEHAVIORIO, "to", NMO_GUID_NULL, &to, NULL));
    nmo_document_edit_t *edit;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "create link", &edit));
    ASSERT_EQ(NMO_OK, nmo_behavior_edit_add_link(edit, parent, from, to, 1, &link));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    nmo_behavior_state_t *state = nmo_object_get_state(nmo_object_repository_find_by_id(repo, parent));
    nmo_array_t *links = &state->sub_behavior_links;
    uint32_t flags = state->save_flags;
    nmo_chunk_t *chunk = nmo_chunk_create(nmo_document_internal_arena(doc));
    ASSERT_NOT_NULL(chunk);
    NMO_ARRAY_DATA(nmo_behavior_ref_t, links)[0].chunk = chunk;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "remove twice", &edit));
    ASSERT_EQ(NMO_OK, nmo_behavior_edit_remove_link(edit, parent, link));
    ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, &link, 1, NMO_RUNTIME_REQUEST_STRICT, NULL));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_document_edit_commit(edit));
    ASSERT_EQ(flags, state->save_flags);
    ASSERT_TRUE(state->has_save_flags);
    ASSERT_EQ(1u, links->count);
    ASSERT_EQ(link, nmo_behavior_ref_array_get_id(links, 0));
    ASSERT_TRUE(chunk == NMO_ARRAY_DATA(nmo_behavior_ref_t, links)[0].chunk);
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, link));
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "retry", &edit));
    ASSERT_EQ(NMO_OK, nmo_behavior_edit_remove_link(edit, parent, link));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    ASSERT_EQ(0u, links->count);
    ASSERT_NULL(nmo_object_repository_find_by_id(repo, link));
    nmo_document_release(doc);
    nmo_context_release(ctx);
}


TEST(delete_rollback, cascade_and_safe_detach_keep_request_scope)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    nmo_object_id_t members[2], groups[2];
    nmo_document_edit_t *edit;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "groups", &edit));
    for (size_t i = 0; i < 2; i++) {
        ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit, &(nmo_object_create_desc_t){
            .class_id = NMO_CID_3DOBJECT, .name = "member"}, &members[i]));
        ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit, &(nmo_object_create_desc_t){
            .class_id = NMO_CID_GROUP, .name = "group"}, &groups[i]));
        ASSERT_EQ(NMO_OK, nmo_object_edit_add_group_member(edit, groups[i], members[i]));
    }
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    nmo_group_state_t *first = nmo_object_get_state(nmo_object_repository_find_by_id(repo, groups[0]));
    ASSERT_NOT_NULL(nmo_document_internal_ref_graph(doc));
    const size_t before = nmo_arena_bytes_used(nmo_document_internal_arena(doc));
    for (int i = 0; i < 8; ++i) {
        ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "overlap", &edit));
        ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, members, 1, NMO_RUNTIME_REQUEST_CASCADE, NULL));
        ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, groups, 1, NMO_RUNTIME_REQUEST_STRICT, NULL));
        ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_document_edit_commit(edit));
        ASSERT_EQ(before, nmo_arena_bytes_used(nmo_document_internal_arena(doc)));
    }
    ASSERT_EQ(4u, nmo_object_repository_get_count(repo));
    ASSERT_EQ(1u, first->object_ids.count);
    ASSERT_NOT_NULL(nmo_document_internal_ref_graph(doc));
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "mixed policies", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, members, 1, NMO_RUNTIME_REQUEST_SAFE_DETACH, NULL));
    ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, members + 1, 1, NMO_RUNTIME_REQUEST_CASCADE, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    ASSERT_EQ(1u, nmo_object_repository_get_count(repo));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, groups[0]));
    ASSERT_EQ(0u, first->object_ids.count);
    ASSERT_NULL(nmo_object_repository_find_by_id(repo, groups[1]));
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(delete_rollback, cascade_and_safe_detach_keep_request_scope);
    REGISTER_TEST(delete_rollback, link_removal_shares_the_delete_batch);
    REGISTER_TEST(delete_rollback, deferred_deletes_commit_as_one_batch);
    REGISTER_TEST(delete_rollback, pre_delete_failure_strict_no_detach);
    REGISTER_TEST(delete_rollback, pre_delete_failure_non_strict_proceeds);
    REGISTER_TEST(delete_rollback, all_hooks_pass);
    REGISTER_TEST(delete_rollback, survivor_check_failure_strict_keeps_objects);
    REGISTER_TEST(delete_rollback, survivor_check_skips_deleted_objects);
    REGISTER_TEST(delete_rollback, survivor_check_failure_after_destroy_keeps_delete);
    REGISTER_TEST(delete_rollback, cascade_removes_orphaned_included_files);
    REGISTER_TEST(delete_rollback, non_cascade_preserves_included_files);
    REGISTER_TEST(delete_rollback, deleting_the_owner_of_shared_keys_moves_them_to_the_sharers);
TEST_MAIN_END()

