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

#include <string.h>
#include "../../src/document/document_internal.h"
#include "../../src/document/nmo_deserializer.h"

#define CLONE_FIXTURE "data/Ballance/Camera.nmo"

static void load(nmo_context_t *ctx, nmo_document_t **out)
{
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, CLONE_FIXTURE, NULL, NULL, out));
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
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, CLONE_FIXTURE, &options, NULL, &source));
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

TEST_MAIN_BEGIN()
    REGISTER_TEST(document_clone, copies_every_object_in_order);
    REGISTER_TEST(document_clone, is_independent_of_its_source);
    REGISTER_TEST(document_clone, uses_its_context_and_allocator_without_file_state);
    REGISTER_TEST(document_clone, rejects_missing_arguments);
    REGISTER_TEST(document_clone, isolates_deferred_object_states_from_released_source);
    REGISTER_TEST(document_clone, isolates_embedded_state_subchunks_from_released_source);
TEST_MAIN_END()
