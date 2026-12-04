/**
 * @file test_document_clone.c
 * @brief nmo_document_clone: a document's objects copied into a new document.
 */

#include "../test_framework.h"
#include "core/nmo_allocator.h"
#include "document/nmo_document_edit.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_objects.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_chunk_context.h"
#include "format/nmo_id_remap.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_context.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_object_repository.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "document/nmo_document.h"
#include "document/nmo_document_build.h"
#include "document/nmo_document_file_state.h"
#include "document/nmo_document_save.h"
#include "format/nmo_data.h"
#include "type/nmo_type_system.h"

#include <string.h>
#include "../../src/document/document_internal.h"
#include "../../src/document/nmo_deserializer.h"

#define CLONE_FIXTURE "data/Ballance/Camera.nmo"

static void load(nmo_context_t *ctx, nmo_document_t **out)
{
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, CLONE_FIXTURE, NULL, out));
    ASSERT_TRUE(nmo_document_object_count(*out) > 0);
}

/* Every object comes over with its ID, class, name and state, in order */
static void assert_same_objects(nmo_document_t *expected, nmo_document_t *actual)
{
    const size_t count = nmo_document_object_count(expected);
    ASSERT_EQ(count, nmo_document_object_count(actual));
    for (size_t i = 0; i < count; i++) {
        const nmo_object_id_t id = nmo_document_object_at(expected, i);
        ASSERT_EQ(id, nmo_document_object_at(actual, i));
        ASSERT_EQ(nmo_document_object_class(expected, id), nmo_document_object_class(actual, id));
        const char *name = nmo_document_object_name(expected, id);
        const char *copied = nmo_document_object_name(actual, id);
        ASSERT_TRUE((name == NULL) == (copied == NULL));
        if (name != NULL) ASSERT_STR_EQ(name, copied);
        char *expected_json = NULL, *actual_json = NULL;
        ASSERT_EQ(NMO_OK, nmo_document_object_json(expected, id, &expected_json, NULL));
        ASSERT_EQ(NMO_OK, nmo_document_object_json(actual, id, &actual_json, NULL));
        ASSERT_STR_EQ(expected_json, actual_json);
        nmo_document_free_json(expected_json);
        nmo_document_free_json(actual_json);
    }
}

TEST(document_clone, copies_every_object_in_order)
{
    TEST_REQUIRE_FILE(CLONE_FIXTURE);
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *source = NULL, *clone = NULL;
    load(ctx, &source);

    ASSERT_EQ(NMO_OK, nmo_document_clone(ctx, source, NULL, &clone));
    ASSERT_NOT_NULL(clone);
    assert_same_objects(source, clone);

    nmo_document_release(clone);
    nmo_document_release(source);
    nmo_context_release(ctx);
}

/* The clone shares nothing with its source: changing or freeing one leaves the other */
TEST(document_clone, is_independent_of_its_source)
{
    TEST_REQUIRE_FILE(CLONE_FIXTURE);
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *source = NULL, *clone = NULL, *reference = NULL;
    load(ctx, &source);
    load(ctx, &reference);
    ASSERT_EQ(NMO_OK, nmo_document_clone(ctx, source, NULL, &clone));

    nmo_object_id_t id = 0;
    for (size_t i = 0; id == 0 && i < nmo_document_object_count(source); i++) {
        const nmo_object_id_t candidate = nmo_document_object_at(source, i);
        if (nmo_document_object_name(source, candidate) != NULL) id = candidate;
    }
    ASSERT_TRUE(id != 0);
    ASSERT_EQ(NMO_OK, nmo_object_repository_rename(nmo_document_internal_repository(clone), id, "Renamed In Clone"));
    ASSERT_STR_EQ("Renamed In Clone", nmo_document_object_name(clone, id));
    ASSERT_TRUE(strcmp("Renamed In Clone", nmo_document_object_name(source, id)) != 0);

    nmo_document_release(source);
    ASSERT_EQ(NMO_OK, nmo_object_repository_rename(nmo_document_internal_repository(clone), id,
                                                   nmo_document_object_name(reference, id)));
    assert_same_objects(reference, clone);

    nmo_document_release(clone);
    nmo_document_release(reference);
    nmo_context_release(ctx);
}

/* A clone can live in another context and allocator, and leaves the file state behind */
TEST(document_clone, uses_its_context_and_allocator_without_file_state)
{
    TEST_REQUIRE_FILE(CLONE_FIXTURE);
    nmo_context_t *ctx = nmo_context_create(NULL);
    nmo_context_t *other = nmo_context_create(NULL);
    ASSERT_TRUE(ctx != NULL && other != NULL);
    nmo_document_t *source = NULL, *clone = NULL;
    load(ctx, &source);
    ASSERT_TRUE(nmo_document_get_file_info(source).file_version != 0);

    nmo_allocator_stats_t stats = {0};
    nmo_allocator_tracking_t tracking;
    nmo_allocator_t allocator = nmo_allocator_tracking_init(&tracking, nmo_allocator_default(), &stats);
    ASSERT_EQ(NMO_OK, nmo_document_clone(other, source, &(nmo_document_desc_t){.allocator = &allocator}, &clone));
    ASSERT_EQ(other, nmo_document_get_context(clone));
    ASSERT_EQ(0u, nmo_document_get_file_info(clone).file_version);
    assert_same_objects(source, clone);
    ASSERT_TRUE(stats.current_bytes > 0);

    nmo_document_release(clone);
    ASSERT_EQ(0u, stats.current_bytes);
    nmo_document_release(source);
    nmo_context_release(other);
    nmo_context_release(ctx);
}

TEST(document_clone, rejects_missing_arguments)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *source = nmo_document_create(ctx, NULL);
    nmo_document_t *clone = (nmo_document_t *)source;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_clone(NULL, source, NULL, &clone));
    ASSERT_NULL(clone);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_clone(ctx, NULL, NULL, &clone));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_clone(ctx, source, NULL, NULL));

    ASSERT_EQ(NMO_OK, nmo_document_clone(ctx, source, NULL, &clone));
    ASSERT_EQ(0u, nmo_document_object_count(clone));
    nmo_document_release(clone);
    nmo_document_release(source);
    nmo_context_release(ctx);
}

TEST(document_clone, isolates_deferred_object_states_from_released_source)
{
    TEST_REQUIRE_FILE(CLONE_FIXTURE);
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);

    nmo_load_options_t options = nmo_load_options_default();
    options.profile = NMO_LOAD_PROFILE_OBJECTS;
    nmo_document_t *source = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, CLONE_FIXTURE, &options, &source));
    ASSERT_TRUE(nmo_document_is_partial_load(source));

    nmo_document_t *clone = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_clone(ctx, source, NULL, &clone));
    nmo_document_release(source);
    ASSERT_TRUE(nmo_document_is_partial_load(clone));

    const size_t count = nmo_document_object_count(clone);
    ASSERT_TRUE(count > 0u);
    for (size_t i = 0; i < count; ++i) {
        nmo_object_id_t id = nmo_document_object_at(clone, i);
        ASSERT_EQ(NMO_OK, nmo_document_load_object_state(clone, id));
    }

    nmo_document_release(clone);
    nmo_context_release(ctx);
}

TEST(document_clone, isolates_embedded_state_subchunks_from_released_source)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *source = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(source);
    nmo_arena_t *src_arena = nmo_document_internal_arena(source);
    nmo_object_repository_t *src_repo = nmo_document_internal_repository(source);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(source, "subchunk clone test", &edit));
    nmo_object_id_t target_id = 0;
    nmo_object_id_t param_id = 0;
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_3DENTITY, .name = "Target"},
        &target_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_PARAMETERLOCAL, .name = "Param"},
        &param_id));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_id_remap_t *src_remap = nmo_id_remap_create(src_arena);
    ASSERT_NOT_NULL(src_remap);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(src_remap, 0u, target_id));
    nmo_chunk_file_context_t *src_file_ctx = (nmo_chunk_file_context_t *)nmo_arena_alloc(
        src_arena, sizeof(nmo_chunk_file_context_t), _Alignof(nmo_chunk_file_context_t));
    ASSERT_NOT_NULL(src_file_ctx);
    *src_file_ctx = (nmo_chunk_file_context_t){
        .file_to_runtime = src_remap,
        .runtime_to_file = NULL,
        .ref_tokens = nmo_object_repository_ref_tokens(src_repo),
    };

    nmo_object_t *param_obj = nmo_object_repository_find_by_id(src_repo, param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *param_state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(param_state);
    nmo_chunk_t *sub = nmo_chunk_create(src_arena);
    ASSERT_NOT_NULL(sub);
    sub->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(sub, src_file_ctx);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(sub));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(sub, 0u));
    nmo_chunk_close(sub);
    param_state->mode = CKPARAM_MODE_SUBCHUNK;
    param_state->subchunk = sub;

    nmo_document_t *clone = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_clone(ctx, source, NULL, &clone));
    nmo_document_release(source);

    nmo_object_t *cloned_param = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(clone), param_id);
    ASSERT_NOT_NULL(cloned_param);
    const nmo_parameter_state_t *cloned_state = nmo_parameter_get_state(cloned_param);
    ASSERT_NOT_NULL(cloned_state);
    ASSERT_NOT_NULL(cloned_state->subchunk);

    nmo_arena_t *read_arena = nmo_arena_create(NULL, 4096u);
    ASSERT_NOT_NULL(read_arena);
    nmo_chunk_t *read_sub = nmo_chunk_clone(cloned_state->subchunk, read_arena);
    ASSERT_NOT_NULL(read_sub);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(read_sub));
    nmo_object_id_t read_id = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(read_sub, &read_id));
    ASSERT_EQ(target_id, read_id);

    nmo_arena_destroy(read_arena);
    nmo_document_release(clone);
    nmo_context_release(ctx);
}

static nmo_object_id_t remap_ten_to_101_drop_others(void *user, nmo_object_id_t id)
{
    (void)user;
    return id == 10u ? 101u : NMO_OBJECT_ID_NONE;
}

TEST(document_clone, parameter_remap_file_mode_nulls_embedded_subchunks_and_drop)
{
    nmo_arena_t *arena = nmo_arena_create(NULL, 16u * 1024u);
    ASSERT_NOT_NULL(arena);

    nmo_id_remap_t *f2rt = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(f2rt);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(f2rt, 0u, 10u));
    const nmo_chunk_file_context_t fctx = {.file_to_runtime = f2rt};

    /* 1. Outer file-mode chunk with valid file index 0 and tracked 0xFFFFFFFF null ref. */
    nmo_chunk_t *file_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(file_chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(file_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(file_chunk, 1u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(file_chunk, NMO_OBJECT_ID_INVALID));
    nmo_chunk_close(file_chunk);
    ((uint32_t *)file_chunk->data.data)[0] = 0u; /* file index 0 */
    file_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(file_chunk, &fctx);

    nmo_parameter_state_t p = {
        .has_state = true,
        .mode = CKPARAM_MODE_SUBCHUNK,
        .type_guid = (nmo_guid_t){0x11223344u, 0x55667788u},
        .subchunk = file_chunk,
    };
    ASSERT_EQ(NMO_OK, nmo_parameter_remap_subchunk(
        &p, arena, remap_ten_to_101_drop_others, NULL));
    ASSERT_EQ(0u, p.subchunk->chunk_options & NMO_CHUNK_OPTION_FILE);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(p.subchunk));
    nmo_object_id_t a = 99u, b = 99u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(p.subchunk, &a));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(p.subchunk, &b));
    ASSERT_EQ(101u, a);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, b);

    /* 2. File-mode chunk with ONLY a tracked 0xFFFFFFFF null ref (empty file_table). */
    nmo_chunk_t *null_only = nmo_chunk_create(arena);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(null_only));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(null_only, NMO_OBJECT_ID_INVALID));
    nmo_chunk_close(null_only);
    null_only->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(null_only, &fctx);
    p.subchunk = null_only;
    ASSERT_EQ(NMO_OK, nmo_parameter_remap_subchunk(&p, arena, NULL, NULL));
    ASSERT_EQ(0u, p.subchunk->chunk_options & NMO_CHUNK_OPTION_FILE);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(p.subchunk));
    a = 99u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(p.subchunk, &a));
    ASSERT_EQ(NMO_OBJECT_ID_NONE, a);

    /* 3. Non-file outer chunk embedding a file-mode subchunk [0, 0xFFFFFFFF]. */
    nmo_chunk_t *outer_nonfile = nmo_chunk_create(arena);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(outer_nonfile));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk(outer_nonfile, file_chunk));
    nmo_chunk_close(outer_nonfile);
    nmo_chunk_set_file_context(outer_nonfile, &fctx);
    p.subchunk = outer_nonfile;
    ASSERT_EQ(NMO_OK, nmo_parameter_remap_subchunk(&p, arena, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(p.subchunk));
    nmo_chunk_t *got_sub = NULL;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_sub_chunk(p.subchunk, &got_sub));
    ASSERT_NOT_NULL(got_sub);
    ASSERT_EQ(0u, got_sub->chunk_options & NMO_CHUNK_OPTION_FILE);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(got_sub));
    a = 99u;
    b = 99u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(got_sub, &a));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(got_sub, &b));
    ASSERT_EQ(10u, a);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, b);

    /* 4. Non-file outer chunk where id_map drops an unexported ID to 0. */
    nmo_chunk_t *drop_chunk = nmo_chunk_create(arena);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(drop_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(drop_chunk, 10u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(drop_chunk, 99u));
    nmo_chunk_close(drop_chunk);
    p.subchunk = drop_chunk;
    ASSERT_EQ(NMO_OK, nmo_parameter_remap_subchunk(
        &p, arena, remap_ten_to_101_drop_others, NULL));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(p.subchunk));
    a = 99u;
    b = 99u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(p.subchunk, &a));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(p.subchunk, &b));
    ASSERT_EQ(101u, a);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, b);

    nmo_arena_destroy(arena);
}

typedef struct test_mgr_pair_state {
    nmo_object_id_t first;
    nmo_object_id_t second;
} test_mgr_pair_state_t;

static nmo_status_t test_mgr_pair_serialize(
    const void *state,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *ctx)
{
    (void)type;
    (void)ctx;
    const test_mgr_pair_state_t *s = (const test_mgr_pair_state_t *)state;
    NMO_RETURN_IF_ERROR(nmo_chunk_write_identifier(chunk, 0x77112233u));
    NMO_RETURN_IF_ERROR(nmo_chunk_write_object_id(chunk, s->first));
    return nmo_chunk_write_object_id(chunk, s->second);
}

TEST(document_clone, builder_manager_state_and_begin_chunk_encode_file_nulls)
{
    const nmo_guid_t state_mgr_guid = NMO_GUID(0x77112233u, 0x44556677u);
    const nmo_guid_t chunk_mgr_guid = NMO_GUID(0x77112234u, 0x44556678u);

    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    static const nmo_type_vtable_t vtable = {.serialize = test_mgr_pair_serialize};
    nmo_type_descriptor_t desc = {
        .name = "TestMgrPair",
        .guid = state_mgr_guid,
        .id = NMO_TYPE_ID_INVALID,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
        .category = NMO_TYPE_CATEGORY_STRUCT,
        .flags = NMO_TYPE_FLAG_SERIALIZABLE,
        .size = sizeof(test_mgr_pair_state_t),
        .alignment = _Alignof(test_mgr_pair_state_t),
        .vtable = &vtable,
    };
    nmo_type_registry_t *reg = nmo_context_get_type_registry(ctx);
    ASSERT_EQ(NMO_OK, nmo_type_registry_begin_update(reg));
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(reg, &desc));
    ASSERT_EQ(NMO_OK, nmo_type_registry_finalize(reg));

    nmo_document_builder_t *builder = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_create(ctx, NULL, 0u, &builder));
    const nmo_document_build_object_desc_t o1 = {
        .id = 1u, .class_id = NMO_CID_3DENTITY, .name = "ObjOne", .file_id = 1u,
    };
    const nmo_document_build_object_desc_t o2 = {
        .id = 2u, .class_id = NMO_CID_3DENTITY, .name = "ObjTwo", .file_id = 2u,
    };
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &o1, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &o2, NULL, NULL));

    const test_mgr_pair_state_t mst = {.first = 1u, .second = NMO_OBJECT_ID_NONE};
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_manager_state(
        builder, state_mgr_guid, &mst, 0u, NMO_DOCUMENT_BUILD_MANAGER_REPLACE));

    nmo_arena_t *scratch = nmo_arena_create(NULL, 8192u);
    ASSERT_NOT_NULL(scratch);
    nmo_chunk_t *mchunk = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_begin_manager_chunk(builder, scratch, &mchunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(mchunk, 0x77112234u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(mchunk, 2u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(mchunk, NMO_OBJECT_ID_NONE));
    nmo_chunk_close(mchunk);
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_manager_chunk(
        builder, chunk_mgr_guid, mchunk, 0u, NMO_DOCUMENT_BUILD_MANAGER_REPLACE,
        NMO_DOCUMENT_BUILD_CHUNK_SELF_CONTAINED, NULL));

    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_finish(builder, &doc, NULL));
    nmo_document_builder_destroy(builder);

    const char *path = NMO_TEST_SCRATCH_FILE("test_builder_mgr_file_nulls.nmo");
    remove(path);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, path, NULL));
    nmo_document_t *reloaded = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, path, NULL, &reloaded));
    remove(path);

    nmo_document_t *docs[2] = {doc, reloaded};
    for (int d = 0; d < 2; ++d) {
        const nmo_file_state_t *fs = nmo_document_get_file_state(docs[d]);
        ASSERT_NOT_NULL(fs);
        ASSERT_EQ(2u, fs->manager_data_count);
        for (uint32_t i = 0u; i < fs->manager_data_count; ++i) {
            nmo_chunk_t *c = nmo_chunk_clone(fs->manager_data[i].chunk, scratch);
            ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
            const bool is_state = nmo_guid_equals(fs->manager_data[i].guid, state_mgr_guid);
            ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(c, is_state ? 0x77112233u : 0x77112234u));
            nmo_object_id_t got0 = 99u, got1 = 99u;
            ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(c, &got0));
            ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(c, &got1));
            ASSERT_EQ(is_state ? 1u : 2u, got0);
            ASSERT_EQ(NMO_OBJECT_ID_NONE, got1);
        }
    }

    nmo_arena_destroy(scratch);
    nmo_document_release(reloaded);
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(document_clone, copies_every_object_in_order);
    REGISTER_TEST(document_clone, is_independent_of_its_source);
    REGISTER_TEST(document_clone, uses_its_context_and_allocator_without_file_state);
    REGISTER_TEST(document_clone, rejects_missing_arguments);
    REGISTER_TEST(document_clone, isolates_deferred_object_states_from_released_source);
    REGISTER_TEST(document_clone, isolates_embedded_state_subchunks_from_released_source);
    REGISTER_TEST(document_clone, parameter_remap_file_mode_nulls_embedded_subchunks_and_drop);
    REGISTER_TEST(document_clone, builder_manager_state_and_begin_chunk_encode_file_nulls);
TEST_MAIN_END()
