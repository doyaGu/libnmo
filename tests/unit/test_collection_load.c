/**
 * @file test_collection_load.c
 * @brief A Collection loaded from a file holds its objects, not their places
 *        in the file's object table.
 */

#include "../test_framework.h"
#include "core/nmo_arena.h"
#include "document/nmo_document.h"
#include "document/nmo_document_build.h"
#include "document/nmo_document_edit.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_save.h"
#include "format/nmo_chunk_api.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_context.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_object_repository.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "../../src/document/document_internal.h"

#include <stdio.h>

/* The objects the Collection "Held" of `doc` holds, as the names given. */
static void assert_held(nmo_document_t *doc, const char *const *names, size_t count)
{
    nmo_arena_t *scratch = nmo_arena_create(NULL, 4096u);
    ASSERT_NOT_NULL(scratch);
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    nmo_object_t *held = nmo_object_repository_find_by_name(repo, "Held");
    ASSERT_NOT_NULL(held);
    const nmo_parameter_state_t *state = nmo_parameter_get_state(held);
    ASSERT_NOT_NULL(state);
    ASSERT_EQ(CKPARAM_MODE_SUBCHUNK, state->mode);
    nmo_chunk_t *c = nmo_chunk_clone(state->subchunk, scratch);
    ASSERT_NOT_NULL(c);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(c, CK_PARAM_OBJARRAY_ID));
    nmo_object_id_t *ids = NULL;
    size_t read = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id_array(c, &ids, &read, scratch));
    ASSERT_EQ(count, read);
    for (size_t i = 0; i < count; i++) {
        const nmo_object_t *o = nmo_object_repository_find_by_name(repo, names[i]);
        ASSERT_NOT_NULL(o);
        ASSERT_EQ(o->id, ids[i]);
    }
    nmo_arena_destroy(scratch);
}

/* Destroy `name` in `*doc` with `flags`, save the document and replace it
 * with the reloaded file. */
static void destroy_and_reload(nmo_context_t *ctx, nmo_document_t **docp, const char *name, uint32_t flags,
                               const char *path)
{
    nmo_document_t *doc = *docp;
    nmo_object_t *victim = nmo_object_repository_find_by_name(nmo_document_internal_repository(doc), name);
    ASSERT_NOT_NULL(victim);
    nmo_object_id_t id = victim->id;
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "destroy", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, &id, 1u, flags, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    remove(path);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, path, NULL));
    nmo_document_release(doc);
    *docp = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, path, NULL, docp));
    remove(path);
}

/* A file keeps a Collection as places in its object table. A loaded document
 * holds the objects themselves, so deleting an object, which moves the last
 * one into its place, neither moves the Collection onto another object nor
 * leaves it holding the deleted one. */
TEST(collection_load, follows_objects_across_deletes)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_builder_t *builder = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_create(ctx, NULL, 0u, &builder));
    nmo_arena_t *arena = nmo_document_builder_get_arena(builder);
    const nmo_document_build_object_desc_t first = {.id = 1u, .class_id = NMO_CID_3DENTITY, .name = "First"};
    const nmo_document_build_object_desc_t second = {.id = 2u, .class_id = NMO_CID_3DENTITY, .name = "Second"};
    const nmo_document_build_object_desc_t held = {.id = 3u, .class_id = NMO_CID_PARAMETERLOCAL, .name = "Held"};
    const nmo_document_build_object_desc_t last = {.id = 4u, .class_id = NMO_CID_3DENTITY, .name = "Last"};
    void *state = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &first, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &second, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &held, &state, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &last, NULL, NULL));
    const nmo_object_id_t ids[3] = {4u, 2u, 4u};
    ASSERT_EQ(NMO_OK, nmo_parameter_set_object_array(&((nmo_parameterlocal_state_t *)state)->base, arena, ids, 3u));
    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_finish(builder, &doc, NULL));
    nmo_document_builder_destroy(builder);

    const char *path = NMO_TEST_SCRATCH_FILE("test_doc_build_collection_delete.nmo");
    remove(path);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, path, NULL));
    nmo_document_release(doc);
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, path, NULL, &doc));
    const char *const before[] = {"Last", "Second", "Last"};
    assert_held(doc, before, 3u);

    /* "Last" takes the place of "First". */
    destroy_and_reload(ctx, &doc, "First", NMO_RUNTIME_REQUEST_DEFAULT, path);
    assert_held(doc, before, 3u);

    /* A deleted object leaves the Collection, as CK2's XObjectArray::Check
     * removes it, when the delete detaches what refers to it. */
    destroy_and_reload(ctx, &doc, "Second", NMO_RUNTIME_REQUEST_SAFE_DETACH, path);
    const char *const after[] = {"Last", "Last"};
    assert_held(doc, after, 2u);

    nmo_document_release(doc);
    nmo_context_release(ctx);
}

/* Safe-detach removes deleted objects from loaded Struct object members and
 * Collections nested inside Structs. */
TEST(collection_load, detaches_deleted_objects_in_struct_members)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_builder_t *builder = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_create(ctx, NULL, 0u, &builder));
    nmo_arena_t *arena = nmo_document_builder_get_arena(builder);
    const nmo_document_build_object_desc_t a = {.id = 1u, .class_id = NMO_CID_3DENTITY, .name = "A"};
    const nmo_document_build_object_desc_t b = {.id = 2u, .class_id = NMO_CID_3DENTITY, .name = "B"};
    const nmo_document_build_object_desc_t p = {.id = 3u, .class_id = NMO_CID_PARAMETERLOCAL, .name = "S"};
    const nmo_document_build_object_desc_t c = {.id = 4u, .class_id = NMO_CID_3DENTITY, .name = "C"};
    void *state = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &a, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &b, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &p, &state, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &c, NULL, NULL));
    nmo_parameter_state_t nested_param;
    memset(&nested_param, 0, sizeof(nested_param));
    const nmo_object_id_t nested_ids[2] = {2u, 4u};
    ASSERT_EQ(NMO_OK, nmo_parameter_set_object_array(&nested_param, arena, nested_ids, 2u));
    const nmo_parameter_struct_member_t members[2] = {
        {.type_guid = CKPGUID_3DENTITY, .mode = CKPARAM_MODE_OBJECT, .object_id = 2u},
        {.type_guid = CKPGUID_OBJECTARRAY, .mode = CKPARAM_MODE_SUBCHUNK, .subchunk = nested_param.subchunk},
    };
    const nmo_guid_t struct_guid = {0x12345678u, 0x87654321u};
    ASSERT_EQ(NMO_OK, nmo_parameter_set_struct(
        &((nmo_parameterlocal_state_t *)state)->base, arena, struct_guid, members, 2u));
    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_finish(builder, &doc, NULL));
    nmo_document_builder_destroy(builder);

    const char *path = NMO_TEST_SCRATCH_FILE("test_doc_build_struct_detach.nmo");
    remove(path);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, path, NULL));
    nmo_document_release(doc);
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, path, NULL, &doc));

    /* Delete "A" (shifts "C") then safe-detach "B" (referenced in Struct + nested Collection). */
    destroy_and_reload(ctx, &doc, "A", NMO_RUNTIME_REQUEST_DEFAULT, path);
    destroy_and_reload(ctx, &doc, "B", NMO_RUNTIME_REQUEST_SAFE_DETACH, path);

    nmo_arena_t *scratch = nmo_arena_create(NULL, 4096u);
    ASSERT_NOT_NULL(scratch);
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    nmo_object_t *s_obj = nmo_object_repository_find_by_name(repo, "S");
    nmo_object_t *c_obj = nmo_object_repository_find_by_name(repo, "C");
    ASSERT_NOT_NULL(s_obj);
    ASSERT_NOT_NULL(c_obj);
    nmo_parameter_struct_member_t *decoded = NULL;
    size_t decoded_count = 0u;
    ASSERT_EQ(NMO_OK, nmo_parameter_read_struct(
        nmo_parameter_get_state(s_obj), scratch, &decoded, &decoded_count));
    ASSERT_EQ(2u, decoded_count);
    ASSERT_EQ(CKPARAM_MODE_OBJECT, decoded[0].mode);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, decoded[0].object_id);
    ASSERT_EQ(CKPARAM_MODE_SUBCHUNK, decoded[1].mode);
    ASSERT_NOT_NULL(decoded[1].subchunk);
    nmo_chunk_t *col = nmo_chunk_clone(decoded[1].subchunk, scratch);
    ASSERT_NOT_NULL(col);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(col));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(col, CK_PARAM_OBJARRAY_ID));
    nmo_object_id_t *ids = NULL;
    size_t id_count = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id_array(col, &ids, &id_count, scratch));
    ASSERT_EQ(1u, id_count);
    ASSERT_EQ(c_obj->id, ids[0]);

    nmo_arena_destroy(scratch);
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(collection_load, follows_objects_across_deletes);
    REGISTER_TEST(collection_load, detaches_deleted_objects_in_struct_members);
TEST_MAIN_END()
