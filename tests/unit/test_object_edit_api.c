#include "test_framework.h"

#include "document/nmo_document.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_object_query.h"
#include "format/nmo_object.h"
#include "object/nmo_context.h"
#include "document/nmo_document_objects.h"
#include "object/nmo_scene_edit.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_save.h"
#include "core/nmo_arena.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "../../src/document/document_internal.h"
#include <stdio.h>

TEST(object_edit_api, rename_through_document_owner) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t object_id = 0;
    ASSERT_EQ(NMO_OK,
              nmo_document_internal_create_object(
                  document, NMO_CID_OBJECT, "old-name", (nmo_guid_t){0, 0}, &object_id, NULL));

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(document, "rename object", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, object_id, "new-name"));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_object_t *renamed = NULL;
    nmo_object_selector_t selector = {
        .name = "new-name"
    };
    ASSERT_EQ(NMO_OK,
              nmo_object_query_resolve_one(document, &selector, &renamed, NULL));
    ASSERT_NOT_NULL(renamed);
    ASSERT_EQ(object_id, nmo_object_get_id(renamed));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

typedef struct rename_allocator {
    nmo_allocator_t base;
    bool deny;
    size_t attempts;
} rename_allocator_t;

static void *rename_alloc(void *user, size_t size, size_t alignment) {
    rename_allocator_t *state = user;
    if (state->deny) {
        ++state->attempts;
        return NULL;
    }
    return state->base.alloc(state->base.user_data, size, alignment);
}

static void rename_free(void *user, void *ptr) {
    rename_allocator_t *state = user;
    state->base.free(state->base.user_data, ptr);
}

TEST(object_edit_api, rename_rollback_needs_no_allocation) {
    rename_allocator_t state = {.base = nmo_allocator_default()};
    nmo_allocator_t allocator = {rename_alloc, rename_free, &state};
    nmo_context_t *ctx = nmo_context_create(NULL);
    nmo_document_t *doc = nmo_document_create(ctx, &(nmo_document_desc_t){.allocator = &allocator});
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    nmo_object_id_t first, second;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_OBJECT, "shared", (nmo_guid_t){0}, &first, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_OBJECT, "shared", (nmo_guid_t){0}, &second, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_rebuild_indexes(doc, NMO_INDEX_BUILD_ALL));
    nmo_object_t *a = nmo_object_repository_find_by_id(repo, first);
    nmo_object_t *b = nmo_object_repository_find_by_id(repo, second);
    nmo_document_edit_t *edit;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "rename twice", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, first, "temporary"));
    ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, first, "other"));
    ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, second, NULL));
    ASSERT_TRUE(a == nmo_object_repository_find_by_name(repo, "other"));
    state.deny = true;
    nmo_document_edit_rollback(edit);
    state.deny = false;
    ASSERT_STR_EQ("shared", nmo_object_get_name(a));
    ASSERT_STR_EQ("shared", nmo_object_get_name(b));
    ASSERT_EQ(0u, state.attempts);
    ASSERT_TRUE(b == nmo_object_repository_find_by_name(repo, "shared"));
    ASSERT_NULL(nmo_object_repository_find_by_name(repo, "other"));
    ASSERT_NULL(nmo_object_repository_find_by_name(repo, "temporary"));
    size_t count = 0;
    nmo_object_t **matches = nmo_object_index_get_by_name_all(
        nmo_document_internal_object_index(doc), "shared", 0, &count);
    ASSERT_EQ(2u, count);
    ASSERT_TRUE(matches[0] == a && matches[1] == b);

    /* A failed index rebuild must give the journal back its original slots. */
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "reject rebuild", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, first, "temporary"));
    state.deny = true;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_document_edit_commit(edit));
    state.deny = false;
    ASSERT_EQ(NMO_INDEX_BUILD_ALL,
              nmo_object_index_get_active_flags(nmo_document_internal_object_index(doc)));
    ASSERT_TRUE(b == nmo_object_repository_find_by_name(repo, "shared"));
    matches = nmo_object_index_get_by_name_all(
        nmo_document_internal_object_index(doc), "shared", 0, &count);
    ASSERT_EQ(2u, count);
    ASSERT_TRUE(matches[0] == a && matches[1] == b);

    /* Commit cleanup must not dereference the deleted object. */
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "rename then delete", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, first, "deleted"));
    ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, &first, 1, NMO_RUNTIME_REQUEST_STRICT, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    ASSERT_NULL(nmo_object_repository_find_by_name(repo, "deleted"));
    ASSERT_TRUE(b == nmo_object_repository_find_by_name(repo, "shared"));
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

TEST(object_edit_api, large_duplicate_rename_restores_order_on_failed_commit) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    nmo_object_id_t ids[80];
    for (size_t i = 0; i < 80; ++i) {
        ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
            doc, NMO_CID_OBJECT, "group", (nmo_guid_t){0}, &ids[i], NULL));
    }
    ASSERT_EQ(NMO_OK, nmo_document_internal_rebuild_indexes(doc, NMO_INDEX_BUILD_ALL));
    nmo_document_edit_t *edit;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "split duplicates", &edit));
    for (size_t i = 0; i < 80; ++i) {
        if (i == 16 || i == 76) {
            /* Script validation can refresh the tables before the edit ends. */
            ASSERT_EQ(NMO_OK, nmo_document_apply_edit_flags(doc, NMO_DOCUMENT_EDIT_NAMES));
        }
        char name[24];
        snprintf(name, sizeof(name), "item-%u", (unsigned)i);
        ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, ids[(i * 13) % 80], name));
    }
    ASSERT_NULL(nmo_object_repository_find_by_name(repo, "group"));
    for (int i = 0; i < 2; ++i) {
        ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, ids, 1, NMO_RUNTIME_REQUEST_STRICT, NULL));
    }
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_document_edit_commit(edit));
    size_t count = 0;
    nmo_object_t **matches = nmo_object_index_get_by_name_all(
        nmo_document_internal_object_index(doc), "group", 0, &count);
    ASSERT_EQ(80u, count);
    ASSERT_TRUE(matches[79] == nmo_object_repository_find_by_name(repo, "group"));
    for (size_t i = 0; i < count; ++i) {
        ASSERT_EQ(ids[i], nmo_object_get_id(matches[i]));
        ASSERT_STR_EQ("group", nmo_object_get_name(matches[i]));
    }
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

static size_t group_members(nmo_document_t *doc, nmo_object_id_t group, nmo_object_id_t *ids) {
    size_t count = 0;
    return nmo_document_group_members(doc, group, ids, 4, &count) == NMO_OK ? count : SIZE_MAX;
}

TEST(object_edit_api, redirect_points_references_at_the_replacement) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    nmo_object_id_t stub, real, other, first, second, members[4];
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_3DENTITY, "stub", (nmo_guid_t){0}, &stub, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_3DOBJECT, "real", (nmo_guid_t){0}, &real, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_3DENTITY, "other", (nmo_guid_t){0}, &other, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_GROUP, "first", (nmo_guid_t){0}, &first, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_GROUP, "second", (nmo_guid_t){0}, &second, NULL));
    nmo_document_edit_t *edit;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "members", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_group_member(edit, first, other));
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_group_member(edit, first, stub));
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_group_member(edit, second, stub));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    /* A replacement must derive from the replaced object's class; no chains. */
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "rejected", &edit));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_object_edit_redirect(edit, &stub, &first, 1));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_object_edit_redirect(edit, &real, &stub, 1));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_object_edit_redirect(edit, &stub, &stub, 1));
    nmo_object_id_t from[2] = {stub, real}, to[2] = {real, other};
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_object_edit_redirect(edit, from, to, 2));
    ASSERT_EQ(NMO_OK, nmo_object_edit_redirect(edit, &stub, &real, 1));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_object_edit_redirect(edit, &real, &other, 1));
    /* Deferred: nothing changes until the commit, and a rollback keeps it all. */
    ASSERT_EQ(2u, group_members(doc, first, members));
    ASSERT_EQ(stub, members[1]);
    nmo_document_edit_rollback(edit);
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, stub));
    ASSERT_EQ(1u, group_members(doc, second, members));
    ASSERT_EQ(stub, members[0]);

    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "redirect", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_redirect(edit, &stub, &real, 1));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    ASSERT_NULL(nmo_object_repository_find_by_id(repo, stub));
    ASSERT_EQ(2u, group_members(doc, first, members));
    ASSERT_EQ(other, members[0]);
    ASSERT_EQ(real, members[1]);
    ASSERT_EQ(1u, group_members(doc, second, members));
    ASSERT_EQ(real, members[0]);
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

static nmo_parameter_state_t *local_parameter(nmo_document_t *doc, nmo_object_id_t id)
{
    nmo_object_t *object = nmo_object_repository_find_by_id(nmo_document_internal_repository(doc), id);
    nmo_parameterlocal_state_t *state = object ? nmo_object_get_state(object) : NULL;
    return state ? &state->base : NULL;
}

/* A struct parameter whose first member is `target` */
static void set_struct_target(nmo_document_t *doc, nmo_object_id_t param, nmo_object_id_t target)
{
    static const uint32_t effect = 3u;
    const nmo_parameter_struct_member_t members[2] = {
        {.type_guid = CKPGUID_3DENTITY, .mode = CKPARAM_MODE_OBJECT, .object_id = target},
        {.type_guid = CKPGUID_TEXGENEFFECT, .mode = CKPARAM_MODE_BUFFER,
         .buffer_data = &effect, .buffer_size = sizeof(effect)},
    };
    nmo_parameter_state_t *state = local_parameter(doc, param);
    ASSERT_NOT_NULL(state);
    ASSERT_EQ(NMO_OK, nmo_parameter_set_struct(state, nmo_document_internal_arena(doc),
                                               CKPGUID_TEXGENEFFECT, members, 2u));
}

/* The first member of a struct parameter as stored, or NMO_OBJECT_ID_INVALID */
static nmo_object_id_t struct_target(nmo_document_t *doc, nmo_object_id_t param)
{
    nmo_parameter_state_t *state = local_parameter(doc, param);
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096u);
    nmo_parameter_struct_member_t *members = NULL;
    size_t count = 0u;
    nmo_object_id_t target = NMO_OBJECT_ID_INVALID;
    if (state && arena && nmo_parameter_read_struct(state, arena, &members, &count) == NMO_OK && count == 2u &&
        members[0].mode == CKPARAM_MODE_OBJECT) {
        target = members[0].object_id;
    }
    nmo_arena_destroy(arena);
    return target;
}

static void make_struct_targets(nmo_context_t *ctx, nmo_document_t **out)
{
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(doc);
    nmo_object_id_t stub, real, other, holds, keeps;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_3DENTITY, "stub", (nmo_guid_t){0}, &stub, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_3DOBJECT, "real", (nmo_guid_t){0}, &real, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_3DENTITY, "other", (nmo_guid_t){0}, &other, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_PARAMETERLOCAL, "holds", (nmo_guid_t){0}, &holds, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_PARAMETERLOCAL, "keeps", (nmo_guid_t){0}, &keeps, NULL));
    set_struct_target(doc, holds, stub);
    set_struct_target(doc, keeps, other);
    *out = doc;
}

static nmo_object_id_t named(nmo_document_t *doc, const char *name)
{
    nmo_object_t *object = nmo_object_repository_find_by_name(nmo_document_internal_repository(doc), name);
    return object ? object->id : NMO_OBJECT_ID_NONE;
}

static void redirect_named(nmo_document_t *doc, const char *from, const char *to)
{
    nmo_object_id_t stub = named(doc, from), real = named(doc, to);
    nmo_document_edit_t *edit;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "redirect", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_redirect(edit, &stub, &real, 1));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
}

/* A struct parameter's member follows the redirect, whether the document made
 * the parameter or loaded it from a file. A parameter that refers to none is
 * left as it was, its sub-chunk too. */
TEST(object_edit_api, redirect_follows_struct_parameter_members) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    nmo_document_t *doc = NULL;
    make_struct_targets(ctx, &doc);
    ASSERT_NOT_NULL(doc);
    const nmo_chunk_t *kept = local_parameter(doc, named(doc, "keeps"))->subchunk;
    redirect_named(doc, "stub", "real");
    ASSERT_EQ(named(doc, "real"), struct_target(doc, named(doc, "holds")));
    ASSERT_EQ(named(doc, "other"), struct_target(doc, named(doc, "keeps")));
    ASSERT_TRUE(kept == local_parameter(doc, named(doc, "keeps"))->subchunk);
    nmo_document_release(doc);

    make_struct_targets(ctx, &doc);
    ASSERT_NOT_NULL(doc);
    const char *path = NMO_TEST_SCRATCH_FILE("redirect-struct-members.nmo");
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, path, NULL));
    nmo_document_release(doc);
    nmo_document_t *loaded = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, path, NULL, &loaded));
    ASSERT_EQ(named(loaded, "stub"), struct_target(loaded, named(loaded, "holds")));
    kept = local_parameter(loaded, named(loaded, "keeps"))->subchunk;
    redirect_named(loaded, "stub", "real");
    ASSERT_EQ(named(loaded, "real"), struct_target(loaded, named(loaded, "holds")));
    ASSERT_TRUE(kept == local_parameter(loaded, named(loaded, "keeps"))->subchunk);

    /* Saved again, both the redirected and untouched members follow their objects. */
    ASSERT_EQ(NMO_OK, nmo_document_save_file(loaded, path, NULL));
    nmo_document_release(loaded);
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, path, NULL, &loaded));
    ASSERT_EQ(named(loaded, "real"), struct_target(loaded, named(loaded, "holds")));
    ASSERT_EQ(named(loaded, "other"), struct_target(loaded, named(loaded, "keeps")));
    nmo_document_release(loaded);
    remove(path);
    nmo_context_release(ctx);
}

/* A reference held where its class is not expected keeps the index it was
 * read with, so it cannot follow a redirect: the commit fails and keeps it. */
TEST(object_edit_api, redirect_refuses_a_mismatched_reference) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    nmo_object_id_t stub, real, param;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_3DENTITY, "stub", (nmo_guid_t){0}, &stub, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_3DOBJECT, "real", (nmo_guid_t){0}, &real, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_PARAMETERLOCAL, "material", (nmo_guid_t){0}, &param, NULL));
    nmo_parameter_state_t *state = local_parameter(doc, param);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_MATERIAL;
    state->mode = CKPARAM_MODE_OBJECT;
    state->object_ref = (nmo_ref_t){.raw_id = 7u, .id = stub, .state = NMO_REF_CLASS_MISMATCH};
    nmo_document_edit_t *edit;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "redirect", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_redirect(edit, &stub, &real, 1));
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_document_edit_commit(edit));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(nmo_document_internal_repository(doc), stub));
    state = local_parameter(doc, param);
    ASSERT_EQ(stub, state->object_ref.id);
    ASSERT_EQ(7u, state->object_ref.raw_id);
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

/* In a scene the replacement takes the replaced object's entry, its place and
 * flags, and an entry of its own goes. */
TEST(object_edit_api, redirect_gives_the_replacement_the_scene_entry) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    nmo_object_id_t scene, stub, real, other;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_SCENE, "scene", (nmo_guid_t){0}, &scene, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_3DENTITY, "stub", (nmo_guid_t){0}, &stub, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_3DOBJECT, "real", (nmo_guid_t){0}, &real, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_3DENTITY, "other", (nmo_guid_t){0}, &other, NULL));
    nmo_document_edit_t *edit;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "scene", &edit));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_add_object(edit, scene, other, NMO_SCENE_MEMBERSHIP_START_ACTIVE));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_add_object(edit, scene, stub, NMO_SCENE_MEMBERSHIP_ACTIVE));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_add_object(edit, scene, real, 0u));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    const nmo_scene_state_t *state = nmo_object_get_state(nmo_object_repository_find_by_id(repo, scene));
    ASSERT_NOT_NULL(state);
    ASSERT_EQ(3u, state->object_descs.count);
    const uint32_t other_flags = ((const nmo_scene_object_desc_t *)state->object_descs.data)[0].flags;
    const uint32_t stub_flags = ((const nmo_scene_object_desc_t *)state->object_descs.data)[1].flags;
    ASSERT_NE(other_flags, stub_flags);

    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "redirect", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_redirect(edit, &stub, &real, 1));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    ASSERT_NULL(nmo_object_repository_find_by_id(repo, stub));
    state = nmo_object_get_state(nmo_object_repository_find_by_id(repo, scene));
    const nmo_scene_object_desc_t *descs = (const nmo_scene_object_desc_t *)state->object_descs.data;
    ASSERT_EQ(2u, state->object_descs.count);
    ASSERT_EQ(other, nmo_ref_runtime_id(&descs[0].ref));
    ASSERT_EQ(other_flags, descs[0].flags);
    ASSERT_EQ(real, nmo_ref_runtime_id(&descs[1].ref));
    ASSERT_EQ(stub_flags, descs[1].flags);
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

/* A mismatched reference in a mutable_refs lane (CKScene::object_descs) stops
 * the redirect commit and rolls back cleanly. */
TEST(object_edit_api, redirect_refuses_mismatched_mutable_lane_reference) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    nmo_object_id_t scene, stub, real;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_SCENE, "scene", (nmo_guid_t){0}, &scene, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_3DENTITY, "stub", (nmo_guid_t){0}, &stub, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_3DOBJECT, "real", (nmo_guid_t){0}, &real, NULL));
    nmo_document_edit_t *edit;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "scene", &edit));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_add_object(edit, scene, stub, NMO_SCENE_MEMBERSHIP_ACTIVE));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    nmo_scene_state_t *state = nmo_object_get_state(nmo_object_repository_find_by_id(repo, scene));
    ASSERT_NOT_NULL(state);
    nmo_scene_object_desc_t *descs = (nmo_scene_object_desc_t *)state->object_descs.data;
    descs[0].ref = (nmo_ref_t){.raw_id = 9u, .id = stub, .state = NMO_REF_CLASS_MISMATCH};

    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "redirect", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_redirect(edit, &stub, &real, 1));
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_document_edit_commit(edit));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, stub));
    state = nmo_object_get_state(nmo_object_repository_find_by_id(repo, scene));
    descs = (nmo_scene_object_desc_t *)state->object_descs.data;
    ASSERT_EQ(1u, state->object_descs.count);
    ASSERT_EQ(stub, descs[0].ref.id);
    ASSERT_EQ(9u, descs[0].ref.raw_id);
    ASSERT_EQ(NMO_REF_CLASS_MISMATCH, descs[0].ref.state);
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

/* Many-to-one redirects deduplicate CKScene and CKLevel entries consistently,
 * and CKLevel redirects starting_camera as well as object_descs. */
TEST(object_edit_api, redirect_many_to_one_scenes_and_level_camera) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    nmo_arena_t *arena = nmo_document_internal_arena(doc);
    nmo_object_id_t scene, level, a, b, c, cam_old, cam_new;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_SCENE, "scene", (nmo_guid_t){0}, &scene, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_LEVEL, "level", (nmo_guid_t){0}, &level, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_3DENTITY, "a", (nmo_guid_t){0}, &a, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_3DENTITY, "b", (nmo_guid_t){0}, &b, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_3DOBJECT, "c", (nmo_guid_t){0}, &c, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_CAMERA, "cam_old", (nmo_guid_t){0}, &cam_old, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_CAMERA, "cam_new", (nmo_guid_t){0}, &cam_new, NULL));

    nmo_document_edit_t *edit;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "scene", &edit));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_add_object(edit, scene, a, NMO_SCENE_MEMBERSHIP_START_ACTIVE));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_add_object(edit, scene, b, NMO_SCENE_MEMBERSHIP_ACTIVE));
    ASSERT_EQ(NMO_OK, nmo_scene_edit_add_object(edit, scene, c, 0u));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_scene_state_t *scene_state =
        nmo_object_get_state(nmo_object_repository_find_by_id(repo, scene));
    scene_state->starting_camera = nmo_ref_from_id(cam_old);
    nmo_level_state_t *level_state =
        nmo_object_get_state(nmo_object_repository_find_by_id(repo, level));
    ASSERT_EQ(NMO_OK, nmo_level_scene_set(level_state, arena, scene_state));
    const uint32_t a_flags = ((const nmo_scene_object_desc_t *)scene_state->object_descs.data)[0].flags;

    const nmo_object_id_t from[3] = {a, b, cam_old};
    const nmo_object_id_t to[3] = {c, c, cam_new};
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "redirect", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_redirect(edit, from, to, 3u));
    /* Destroying a redirect target in the same edit is rejected. */
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_object_edit_destroy(edit, &c, 1u, NMO_RUNTIME_REQUEST_DEFAULT, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    scene_state = nmo_object_get_state(nmo_object_repository_find_by_id(repo, scene));
    ASSERT_EQ(1u, scene_state->object_descs.count);
    const nmo_scene_object_desc_t *descs =
        (const nmo_scene_object_desc_t *)scene_state->object_descs.data;
    ASSERT_EQ(c, nmo_ref_runtime_id(&descs[0].ref));
    ASSERT_EQ(a_flags, descs[0].flags);
    ASSERT_EQ(cam_new, nmo_ref_runtime_id(&scene_state->starting_camera));

    level_state = nmo_object_get_state(nmo_object_repository_find_by_id(repo, level));
    ASSERT_TRUE(nmo_level_scene_contains(level_state, c));
    ASSERT_TRUE(nmo_level_scene_contains(level_state, cam_new));
    ASSERT_FALSE(nmo_level_scene_contains(level_state, a));
    ASSERT_FALSE(nmo_level_scene_contains(level_state, b));
    ASSERT_FALSE(nmo_level_scene_contains(level_state, cam_old));

    /* Redirecting into an object already queued for destroy is rejected. */
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "destroy_then_redirect", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, &cam_new, 1u, NMO_RUNTIME_REQUEST_DEFAULT, NULL));
    nmo_object_id_t d = 0u;
    const nmo_object_create_desc_t d_desc = {.class_id = NMO_CID_CAMERA, .name = "d"};
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit, &d_desc, &d));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_object_edit_redirect(edit, &d, &cam_new, 1u));
    nmo_document_edit_rollback(edit);

    nmo_document_release(doc);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(object_edit_api, redirect_gives_the_replacement_the_scene_entry);
REGISTER_TEST(object_edit_api, redirect_refuses_mismatched_mutable_lane_reference);
REGISTER_TEST(object_edit_api, redirect_many_to_one_scenes_and_level_camera);
REGISTER_TEST(object_edit_api, redirect_points_references_at_the_replacement);
REGISTER_TEST(object_edit_api, redirect_follows_struct_parameter_members);
REGISTER_TEST(object_edit_api, redirect_refuses_a_mismatched_reference);
REGISTER_TEST(object_edit_api, large_duplicate_rename_restores_order_on_failed_commit);
REGISTER_TEST(object_edit_api, rename_rollback_needs_no_allocation);
REGISTER_TEST(object_edit_api, rename_through_document_owner);
TEST_MAIN_END()



