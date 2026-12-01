/**
 * @file test_load_options.c
 * @brief Load profile tests
 */

#include "../test_framework.h"

#include "document/nmo_document_load.h"
#include "document/nmo_document.h"
#include "document/nmo_document_save.h"
#include "document/nmo_document_compare.h"
#include "io/nmo_io_file.h"
#include "io/nmo_io_memory.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_repository.h"
#include "object/builtin/nmo_object_schemas.h"
#include "object/builtin/nmo_attributemanager_schemas.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_header.h"
#include "format/nmo_header1.h"
#include "format/nmo_id_remap.h"
#include "format/nmo_data.h"
#include "format/nmo_object.h"
#include "object/nmo_context.h"
#include "../../src/document/nmo_deserializer.h"
#include "../../src/document/nmo_serializer.h"
#include "../../src/document/document_internal.h"
#include "../../src/document/nmo_document_pipeline.h"
#include "object/nmo_shadow_storage.h"
#include "type/nmo_type_system.h"
#include "core/nmo_allocator.h"
#include "core/nmo_utils.h"
#include "object/nmo_object_system.h"
#include "../../src/document/load_diagnostics_internal.h"

#include <stdio.h>

static void destroy_ctx_document(nmo_context_t *ctx, nmo_document_t *document) {
    if (document != NULL) {
        nmo_document_release(document);
    }
    if (ctx != NULL) {
        nmo_context_release(ctx);
    }
}

static int load_fixture_with_profile(
    const char *path,
    nmo_load_profile_t profile,
    nmo_context_t **out_ctx,
    nmo_document_t **out_document,
    nmo_load_perf_stats_t *out_stats
) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    if (ctx == NULL) {
        return NMO_ERR_NOMEM;
    }
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        nmo_context_release(ctx);
        return NMO_ERR_NOMEM;
    }

    nmo_load_options_t opts = nmo_load_options_default();
    opts.profile = profile;
    opts.collect_perf_stats = true;
    opts.perf_stats = out_stats;

    int st = nmo_document_internal_load_file(document, path, &opts, NULL);
    if (st != NMO_OK) {
        destroy_ctx_document(ctx, document);
        return st;
    }

    *out_ctx = ctx;
    *out_document = document;
    return NMO_OK;
}

TEST(load_options, metadata_profile_stops_after_header_and_rejects_mutation)
{
    TEST_REQUIRE_FILE("data/Ballance/Gameplay.nmo");
    nmo_load_perf_stats_t stats = {0};
    nmo_context_t *ctx = NULL;
    nmo_document_t *document = NULL;

    int st = load_fixture_with_profile(
        "data/Ballance/Gameplay.nmo",
        NMO_LOAD_PROFILE_METADATA,
        &ctx,
        &document,
        &stats);
    if (st != NMO_OK) {
        return;
    }

    nmo_file_info_t info = nmo_document_get_file_info(document);
    ASSERT_TRUE(info.object_count > 0);
    ASSERT_TRUE(stats.phases[NMO_LOAD_PERF_HEADER1_READ].calls > 0);
    ASSERT_TRUE(stats.phases[NMO_LOAD_PERF_HEADER1_PARSE].calls > 0);
    ASSERT_TRUE(nmo_document_get_file_state(document)->plugin_dep_count > 0u);
    ASSERT_EQ((uint64_t)0, stats.phases[NMO_LOAD_PERF_DATA_READ].calls);
    ASSERT_EQ((uint64_t)0, stats.phases[NMO_LOAD_PERF_DATA_PARSE].calls);
    ASSERT_EQ((uint64_t)0, stats.phases[NMO_LOAD_PERF_OBJECT_CREATE].calls);
    ASSERT_EQ((uint64_t)0, stats.phases[NMO_LOAD_PERF_OBJECT_DESERIALIZE].calls);
    ASSERT_TRUE(nmo_document_is_partial_load(document));

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);
    ASSERT_EQ((size_t)0, nmo_object_repository_get_count(repo));

    const char *document_save_path =
        NMO_TEST_SCRATCH_FILE("test_metadata_profile_should_not_save.nmo");
    const char *direct_save_path =
        NMO_TEST_SCRATCH_FILE("test_metadata_profile_direct_save_should_not_save.nmo");
    remove(document_save_path);
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
              nmo_document_internal_save_file(document,
                                    document_save_path,
                                    NULL,
                                    NULL));
    remove(direct_save_path);
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
              nmo_save_file(document,
                            direct_save_path,
                            NULL));

    nmo_object_id_t created_id = 0;
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
              nmo_document_internal_create_object(document,
                                        NMO_CID_OBJECT,
                                        "blocked",
                                        (nmo_guid_t){0, 0},
                                        &created_id,
                                        NULL));

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
              nmo_document_edit_begin(document, "blocked", &edit));
    ASSERT_NULL(edit);

    destroy_ctx_document(ctx, document);
}

TEST(load_options, partial_profile_rejects_non_empty_document)
{
    TEST_REQUIRE_FILE("data/Ballance/Camera.nmo");
    TEST_REQUIRE_FILE("data/Ballance/Gameplay.nmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    int st = nmo_load_file(document, "data/Ballance/Gameplay.nmo", NULL);
    if (st != NMO_OK) {
        destroy_ctx_document(ctx, document);
        return;
    }

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);
    size_t original_count = nmo_object_repository_get_count(repo);
    ASSERT_TRUE(original_count > 0);
    ASSERT_FALSE(nmo_document_is_partial_load(document));

    nmo_load_options_t opts = nmo_load_options_default();
    opts.profile = NMO_LOAD_PROFILE_METADATA;
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
              nmo_load_file(document, "data/Ballance/Camera.nmo", &opts));
    ASSERT_FALSE(nmo_document_is_partial_load(document));
    ASSERT_EQ(original_count, nmo_object_repository_get_count(repo));

    destroy_ctx_document(ctx, document);
}

TEST(load_options, partial_profile_rejects_non_object_document_state)
{
    TEST_REQUIRE_FILE("data/Ballance/Camera.nmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    const char payload[] = "stale";
    ASSERT_EQ(NMO_OK,
              nmo_document_internal_add_included_file(document,
                                            "stale.bin",
                                            payload,
                                            (uint32_t)sizeof(payload)));
    uint32_t included_count = 0;
    ASSERT_NOT_NULL(nmo_document_get_included_files(document, &included_count));
    ASSERT_EQ((uint32_t)1, included_count);

    nmo_load_options_t opts = nmo_load_options_default();
    opts.profile = NMO_LOAD_PROFILE_METADATA;
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
              nmo_load_file(document, "data/Ballance/Camera.nmo", &opts));
    ASSERT_FALSE(nmo_document_is_partial_load(document));
    included_count = 0;
    ASSERT_NOT_NULL(nmo_document_get_included_files(document, &included_count));
    ASSERT_EQ((uint32_t)1, included_count);

    destroy_ctx_document(ctx, document);
}

TEST(load_options, phased_partial_profile_rejects_non_empty_document)
{
    TEST_REQUIRE_FILE("data/Ballance/Camera.nmo");
    TEST_REQUIRE_FILE("data/Ballance/Gameplay.nmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    int st = nmo_load_file(document, "data/Ballance/Gameplay.nmo", NULL);
    if (st != NMO_OK) {
        destroy_ctx_document(ctx, document);
        return;
    }

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);
    size_t original_count = nmo_object_repository_get_count(repo);
    ASSERT_TRUE(original_count > 0);
    ASSERT_FALSE(nmo_document_is_partial_load(document));

    nmo_load_options_t opts = nmo_load_options_default();
    opts.profile = NMO_LOAD_PROFILE_METADATA;
    nmo_io_interface_t *io = nmo_file_io_open("data/Ballance/Camera.nmo", NMO_IO_READ);
    ASSERT_NOT_NULL(io);
    nmo_deserializer_t *ds = nmo_deserializer_create(document, io, &opts);
    ASSERT_NOT_NULL(ds);

    nmo_status_t parse_result = nmo_deserializer_parse_header(ds);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, parse_result);
    ASSERT_FALSE(nmo_document_is_partial_load(document));
    ASSERT_EQ(original_count, nmo_object_repository_get_count(repo));

    nmo_deserializer_destroy(ds);
    destroy_ctx_document(ctx, document);
}

TEST(load_options, phased_partial_profile_rejects_non_object_document_state)
{
    TEST_REQUIRE_FILE("data/Ballance/Camera.nmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    const char payload[] = "stale";
    ASSERT_EQ(NMO_OK,
              nmo_document_internal_add_included_file(document,
                                            "stale.bin",
                                            payload,
                                            (uint32_t)sizeof(payload)));
    uint32_t included_count = 0;
    ASSERT_NOT_NULL(nmo_document_get_included_files(document, &included_count));
    ASSERT_EQ((uint32_t)1, included_count);

    nmo_load_options_t opts = nmo_load_options_default();
    opts.profile = NMO_LOAD_PROFILE_METADATA;
    nmo_io_interface_t *io = nmo_file_io_open("data/Ballance/Camera.nmo", NMO_IO_READ);
    ASSERT_NOT_NULL(io);
    nmo_deserializer_t *ds = nmo_deserializer_create(document, io, &opts);
    ASSERT_NOT_NULL(ds);

    nmo_status_t parse_result = nmo_deserializer_parse_header(ds);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, parse_result);
    ASSERT_FALSE(nmo_document_is_partial_load(document));
    included_count = 0;
    ASSERT_NOT_NULL(nmo_document_get_included_files(document, &included_count));
    ASSERT_EQ((uint32_t)1, included_count);

    nmo_deserializer_destroy(ds);
    destroy_ctx_document(ctx, document);
}

TEST(load_options, two_phase_serializer_rejects_partial_document)
{
    TEST_REQUIRE_FILE("data/Ballance/Gameplay.nmo");
    nmo_load_perf_stats_t stats = {0};
    nmo_context_t *ctx = NULL;
    nmo_document_t *document = NULL;

    int st = load_fixture_with_profile(
        "data/Ballance/Gameplay.nmo",
        NMO_LOAD_PROFILE_METADATA,
        &ctx,
        &document,
        &stats);
    if (st != NMO_OK) {
        return;
    }

    ASSERT_TRUE(nmo_document_is_partial_load(document));
    nmo_save_options_t save_opts = nmo_save_options_default();
    nmo_serializer_t *serializer = nmo_serializer_create(document, &save_opts);
    ASSERT_NOT_NULL(serializer);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_serializer_layout(serializer));

    nmo_serializer_destroy(serializer);
    destroy_ctx_document(ctx, document);
}

TEST(load_options, header_only_profile_stops_after_header)
{
    TEST_REQUIRE_FILE("data/Ballance/Gameplay.nmo");
    nmo_load_perf_stats_t stats = {0};
    nmo_context_t *ctx = NULL;
    nmo_document_t *document = NULL;

    int st = load_fixture_with_profile(
        "data/Ballance/Gameplay.nmo",
        NMO_LOAD_PROFILE_HEADER_ONLY,
        &ctx,
        &document,
        &stats);
    if (st != NMO_OK) {
        return;
    }

    nmo_file_info_t info = nmo_document_get_file_info(document);
    ASSERT_TRUE(info.object_count > 0);
    ASSERT_TRUE(nmo_document_get_header(document) != NULL);
    ASSERT_EQ((uint64_t)0, stats.phases[NMO_LOAD_PERF_HEADER1_READ].calls);
    ASSERT_EQ((uint64_t)0, stats.phases[NMO_LOAD_PERF_HEADER1_PARSE].calls);
    ASSERT_EQ(0u, nmo_document_get_file_state(document)->plugin_dep_count);
    ASSERT_EQ((uint64_t)0, stats.phases[NMO_LOAD_PERF_DATA_READ].calls);
    ASSERT_EQ((uint64_t)0, stats.phases[NMO_LOAD_PERF_OBJECT_CREATE].calls);
    ASSERT_TRUE(nmo_document_is_partial_load(document));

    destroy_ctx_document(ctx, document);
}

TEST(load_options, objects_profile_builds_the_table_and_parses_states_on_request)
{
    const char *path = "data/Ballance/Gameplay.nmo";
    TEST_REQUIRE_FILE(path);
    nmo_load_perf_stats_t stats = {0};
    nmo_context_t *ctx = NULL;
    nmo_document_t *document = NULL;
    ASSERT_EQ(NMO_OK, load_fixture_with_profile(
        path, NMO_LOAD_PROFILE_OBJECTS, &ctx, &document, &stats));
    ASSERT_TRUE(stats.phases[NMO_LOAD_PERF_DATA_PARSE].calls > 0);
    ASSERT_TRUE(stats.phases[NMO_LOAD_PERF_OBJECT_CREATE].calls > 0);
    ASSERT_EQ((uint64_t)0, stats.phases[NMO_LOAD_PERF_OBJECT_DESERIALIZE].calls);
    ASSERT_EQ((uint64_t)0, stats.phases[NMO_LOAD_PERF_INDEX_REBUILD].calls);
    ASSERT_TRUE(nmo_document_is_partial_load(document));

    nmo_document_t *full = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(full);
    ASSERT_EQ(NMO_OK, nmo_document_internal_load_file(full, path, NULL, NULL));
    nmo_document_t *full_document = NULL;
    full_document = nmo_document_retain(full);

    /* Each object is there as a full load has it, without a state until one
     * is asked for; that state then serializes as the full load's does. */
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_object_repository_t *full_repo = nmo_document_internal_repository(full);
    const size_t count = nmo_object_repository_get_count(full_repo);
    ASSERT_TRUE(count > 0u);
    ASSERT_EQ(count, nmo_object_repository_get_count(repo));
    const nmo_type_runtime_t *types = nmo_context_get_type_runtime(ctx);
    nmo_arena_t *arena = nmo_arena_create(NULL, 1u << 16);
    ASSERT_NOT_NULL(arena);
    size_t with_state = 0u;
    for (size_t i = 0u; i < count; ++i) {
        nmo_object_t *expected = nmo_object_repository_get_by_index(full_repo, i);
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        ASSERT_EQ(expected->id, object->id);
        ASSERT_EQ(expected->class_id, object->class_id);
        ASSERT_STR_EQ(expected->name ? expected->name : "", object->name ? object->name : "");
        ASSERT_EQ(nmo_chunk_get_data_size(expected->chunk), nmo_chunk_get_data_size(object->chunk));
        ASSERT_NULL(object->state);

        ASSERT_EQ(NMO_OK, nmo_document_load_object_state(document, object->id));
        ASSERT_EQ(expected->state != NULL, object->state != NULL);
        if (object->state == NULL) {
            continue;
        }
        with_state++;
        nmo_status_t expected_status = NMO_OK;
        nmo_status_t status = NMO_OK;
        nmo_chunk_t *expected_chunk = nmo_object_system_serialize_object_state(
            expected, types, arena, arena, full_repo, NULL, &expected_status);
        nmo_chunk_t *chunk = nmo_object_system_serialize_object_state(
            object, types, arena, arena, repo, NULL, &status);
        ASSERT_EQ(expected_status, status);
        size_t expected_size = 0u;
        size_t size = 0u;
        const void *expected_bytes = expected_chunk != NULL
            ? nmo_chunk_get_data(expected_chunk, &expected_size) : NULL;
        const void *bytes = chunk != NULL ? nmo_chunk_get_data(chunk, &size) : NULL;
        ASSERT_EQ(expected_size, size);
        ASSERT_TRUE(size == 0u || memcmp(expected_bytes, bytes, size) == 0);
    }
    ASSERT_TRUE(with_state > 0u);
    nmo_arena_destroy(arena);

    /* A parsed state stays; only a document loaded for its objects parses */
    const nmo_object_t *first = nmo_object_repository_get_by_index(repo, 0u);
    const void *first_state = first->state;
    ASSERT_EQ(NMO_OK, nmo_document_load_object_state(document, first->id));
    ASSERT_TRUE(first->state == first_state);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_document_load_object_state(document, NMO_OBJECT_ID_INVALID));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_document_load_object_state(full_document, first->id));

    /* The table is read only */
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
              nmo_save_file(document, NMO_TEST_SCRATCH_FILE("objects_profile_should_not_save.nmo"),
                            NULL));
    nmo_object_id_t created_id = 0u;
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
              nmo_document_internal_create_object(document, NMO_CID_OBJECT, "blocked",
                                        (nmo_guid_t){0, 0}, &created_id, NULL));

    nmo_document_release(full_document);
    nmo_document_release(full);
    destroy_ctx_document(ctx, document);
}

TEST(load_options, full_profile_is_default)
{
    TEST_REQUIRE_FILE("data/Ballance/Gameplay.nmo");
    nmo_load_perf_stats_t stats = {0};
    nmo_context_t *ctx = NULL;
    nmo_document_t *document = NULL;

    int st = load_fixture_with_profile(
        "data/Ballance/Gameplay.nmo",
        NMO_LOAD_PROFILE_FULL,
        &ctx,
        &document,
        &stats);
    if (st != NMO_OK) {
        return;
    }

    ASSERT_TRUE(stats.phases[NMO_LOAD_PERF_DATA_READ].calls > 0);
    ASSERT_TRUE(stats.phases[NMO_LOAD_PERF_OBJECT_CREATE].calls > 0);
    ASSERT_TRUE(stats.phases[NMO_LOAD_PERF_OBJECT_DESERIALIZE].calls > 0);
    ASSERT_FALSE(nmo_document_is_partial_load(document));

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);
    ASSERT_TRUE(nmo_object_repository_get_count(repo) > 0);

    destroy_ctx_document(ctx, document);
}

static nmo_status_t parse_memory_header(const void *data,
                                        size_t size,
                                        int *out_materialized)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    if (ctx == NULL) {
        return NMO_ERR_NOMEM;
    }
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        nmo_context_release(ctx);
        return NMO_ERR_NOMEM;
    }
    nmo_io_interface_t *io = nmo_memory_io_open_read(data, size);
    if (io == NULL) {
        destroy_ctx_document(ctx, document);
        return NMO_ERR_NOMEM;
    }
    nmo_deserializer_t *ds = nmo_deserializer_create(document, io, NULL);
    if (ds == NULL) {
        nmo_io_close(io);
        destroy_ctx_document(ctx, document);
        return NMO_ERR_NOMEM;
    }

    nmo_status_t result = nmo_deserializer_parse_header(ds);
    if (out_materialized != NULL) {
        *out_materialized = nmo_document_has_materialized_load_state(document);
    }
    nmo_deserializer_destroy(ds);
    destroy_ctx_document(ctx, document);
    return result;
}

static nmo_status_t parse_header1_payload(const void *payload,
                                          size_t payload_size,
                                          uint32_t packed_size,
                                          uint32_t unpacked_size,
                                          int *out_materialized)
{
    nmo_file_header_t header = {0};
    memcpy(header.signature, "Nemo Fi\0", sizeof(header.signature));
    header.file_version = 8;
    header.hdr1_pack_size = packed_size;
    header.hdr1_unpack_size = unpacked_size;

    nmo_io_interface_t *write_io = nmo_memory_io_open_write(64 + payload_size);
    if (write_io == NULL) {
        return NMO_ERR_NOMEM;
    }
    nmo_status_t result = nmo_file_header_serialize(&header, write_io);
    if (result == NMO_OK && payload_size > 0) {
        result = nmo_io_write(write_io, payload, payload_size);
    }
    if (result == NMO_OK) {
        size_t size = 0;
        const void *data = nmo_memory_io_get_data(write_io, &size);
        result = data != NULL
            ? parse_memory_header(data, size, out_materialized)
            : NMO_ERR_INTERNAL;
    }
    nmo_io_close(write_io);
    return result;
}

static nmo_status_t parse_data_payload(const void *payload,
                                       size_t payload_size,
                                       uint32_t packed_size,
                                       uint32_t unpacked_size)
{
    nmo_file_header_t header = {0};
    memcpy(header.signature, "Nemo Fi\0", sizeof(header.signature));
    header.file_version = 8;
    header.hdr1_pack_size = sizeof(uint32_t);
    header.hdr1_unpack_size = sizeof(uint32_t);
    header.data_pack_size = packed_size;
    header.data_unpack_size = unpacked_size;

    nmo_io_interface_t *write_io = nmo_memory_io_open_write(
        64 + sizeof(uint32_t) + payload_size);
    if (write_io == NULL) {
        return NMO_ERR_NOMEM;
    }
    nmo_status_t result = nmo_file_header_serialize(&header, write_io);
    if (result == NMO_OK) {
        result = nmo_io_write_u32(write_io, 0);
    }
    if (result == NMO_OK && payload_size > 0) {
        result = nmo_io_write(write_io, payload, payload_size);
    }

    size_t size = 0;
    const void *data = nmo_memory_io_get_data(write_io, &size);
    if (result != NMO_OK || data == NULL) {
        nmo_io_close(write_io);
        return result != NMO_OK ? result : NMO_ERR_INTERNAL;
    }

    nmo_context_t *ctx = nmo_context_create(NULL);
    nmo_document_t *document = ctx != NULL ? nmo_document_create(ctx, NULL) : NULL;
    nmo_io_interface_t *read_io = document != NULL
        ? nmo_memory_io_open_read(data, size)
        : NULL;
    nmo_deserializer_t *ds = read_io != NULL
        ? nmo_deserializer_create(document, read_io, NULL)
        : NULL;
    if (ds == NULL) {
        if (read_io != NULL) {
            nmo_io_close(read_io);
        }
        destroy_ctx_document(ctx, document);
        nmo_io_close(write_io);
        return NMO_ERR_NOMEM;
    }

    result = nmo_deserializer_parse_header(ds);
    if (result == NMO_OK) {
        result = nmo_deserializer_parse_objects(ds);
    }
    nmo_deserializer_destroy(ds);
    destroy_ctx_document(ctx, document);
    nmo_io_close(write_io);
    return result;
}

typedef struct bounded_allocator_context {
    nmo_allocator_t base;
    size_t large_requests;
} bounded_allocator_context_t;

static void *bounded_alloc(void *user_data, size_t size, size_t alignment)
{
    bounded_allocator_context_t *state = (bounded_allocator_context_t *)user_data;
    if (size > 64u * 1024u * 1024u) {
        state->large_requests++;
        return NULL;
    }
    return state->base.alloc(state->base.user_data, size, alignment);
}

static void bounded_free(void *user_data, void *ptr)
{
    bounded_allocator_context_t *state = (bounded_allocator_context_t *)user_data;
    state->base.free(state->base.user_data, ptr);
}

static nmo_status_t parse_included_payload_with_options(const void *payload,
                                           size_t payload_size,
                                           uint32_t included_count,
                                           uint32_t *out_loaded_count,
                                           const nmo_load_options_t *options,
                                           size_t *out_large_requests)
{
    nmo_file_header_t header = {0};
    memcpy(header.signature, "Nemo Fi\0", sizeof(header.signature));
    header.file_version = 8;
    header.hdr1_pack_size = 3u * sizeof(uint32_t);
    header.hdr1_unpack_size = 3u * sizeof(uint32_t);

    nmo_io_interface_t *write_io = nmo_memory_io_open_write(
        64 + header.hdr1_pack_size + payload_size);
    if (write_io == NULL) {
        return NMO_ERR_NOMEM;
    }
    nmo_status_t result = nmo_file_header_serialize(&header, write_io);
    if (result == NMO_OK) {
        result = nmo_io_write_u32(write_io, 0);
    }
    if (result == NMO_OK) {
        result = nmo_io_write_u32(write_io, sizeof(uint32_t));
    }
    if (result == NMO_OK) {
        result = nmo_io_write_u32(write_io, included_count);
    }
    if (result == NMO_OK && payload_size > 0) {
        result = nmo_io_write(write_io, payload, payload_size);
    }

    size_t size = 0;
    const void *data = nmo_memory_io_get_data(write_io, &size);
    if (result != NMO_OK || data == NULL) {
        nmo_io_close(write_io);
        return result != NMO_OK ? result : NMO_ERR_INTERNAL;
    }

    bounded_allocator_context_t allocation = {nmo_allocator_default(), 0u};
    nmo_allocator_t allocator = nmo_allocator_custom(bounded_alloc, bounded_free, &allocation);
    const nmo_context_desc_t desc = {.allocator = &allocator};
    nmo_context_t *ctx = nmo_context_create(&desc);
    nmo_document_t *document = ctx != NULL ? nmo_document_create(ctx, NULL) : NULL;
    nmo_io_interface_t *read_io = document != NULL
        ? nmo_memory_io_open_read(data, size)
        : NULL;
    nmo_deserializer_t *ds = read_io != NULL
        ? nmo_deserializer_create(document, read_io, options)
        : NULL;
    if (ds == NULL) {
        if (read_io != NULL) {
            nmo_io_close(read_io);
        }
        destroy_ctx_document(ctx, document);
        nmo_io_close(write_io);
        return NMO_ERR_NOMEM;
    }

    result = nmo_deserializer_parse_header(ds);
    if (result == NMO_OK) {
        result = nmo_deserializer_parse_objects(ds);
    }
    if (out_loaded_count != NULL) {
        (void)nmo_document_get_included_files(document, out_loaded_count);
    }
    nmo_deserializer_destroy(ds);
    destroy_ctx_document(ctx, document);
    nmo_io_close(write_io);
    if (out_large_requests != NULL) *out_large_requests = allocation.large_requests;
    return result;
}

static nmo_status_t parse_included_payload(const void *payload,
                                           size_t payload_size,
                                           uint32_t included_count,
                                           uint32_t *out_loaded_count)
{
    return parse_included_payload_with_options(payload, payload_size, included_count,
                                               out_loaded_count, NULL, NULL);
}

typedef struct rejecting_allocator_context {
    size_t allocation_calls;
} rejecting_allocator_context_t;

static void *rejecting_alloc(void *user_data, size_t size, size_t alignment) {
    rejecting_allocator_context_t *ctx =
        (rejecting_allocator_context_t *)user_data;
    (void)size;
    (void)alignment;
    ctx->allocation_calls++;
    return NULL;
}

static void rejecting_free(void *user_data, void *ptr) {
    (void)user_data;
    (void)ptr;
}

TEST(load_options, diagnostics_lifecycle_is_caller_owned)
{
    nmo_load_diagnostics_t diagnostics;
    nmo_load_diagnostics_init(&diagnostics);
    ASSERT_NULL(diagnostics.issues);
    ASSERT_EQ((size_t)0, diagnostics.count);
    ASSERT_EQ((size_t)0, diagnostics.capacity);

    nmo_load_options_t options = nmo_load_options_default();
    options.diagnostics = &diagnostics;
    ASSERT_EQ(&diagnostics, options.diagnostics);

    nmo_load_diagnostics_reset(&diagnostics);
    nmo_load_diagnostics_destroy(&diagnostics);
    ASSERT_NULL(diagnostics.issues);
    ASSERT_EQ((size_t)0, diagnostics.count);
}

TEST(load_options, diagnostics_capture_current_chunk_section)
{
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0x1234u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0xDEADBEEFu));
    nmo_chunk_close(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(chunk, 0x1234u));

    nmo_object_t *object = nmo_object_create(NULL, 77u, NMO_CID_OBJECT);
    ASSERT_NOT_NULL(object);
    object->file_id = 88u;
    nmo_type_descriptor_t schema = {0};
    schema.name = "CKObject";

    nmo_load_diagnostics_t diagnostics;
    nmo_load_diagnostics_init(&diagnostics);
    ASSERT_EQ(NMO_OK, nmo_load_diagnostics_append(
        &diagnostics, object, &schema, chunk, 0u,
        NMO_ERR_TRUNCATED_CHUNK, "truncated"));
    ASSERT_EQ((size_t)1, diagnostics.count);
    ASSERT_EQ(0x1234u, diagnostics.issues[0].section_id);
    ASSERT_EQ((size_t)2, diagnostics.issues[0].dword_offset);
    ASSERT_EQ(77u, diagnostics.issues[0].object_id);
    ASSERT_EQ(88u, diagnostics.issues[0].file_id);

    nmo_load_diagnostics_destroy(&diagnostics);
    nmo_object_destroy(object);
    nmo_arena_destroy(arena);
}

TEST(load_options, manager_data_views_only_read_the_document)
{
    TEST_REQUIRE_FILE("data/Ballance/Gameplay.nmo");
    nmo_allocator_stats_t doc_stats = {0};
    nmo_allocator_tracking_t doc_tracking;
    nmo_allocator_t doc_allocator =
        nmo_allocator_tracking_init(&doc_tracking, nmo_allocator_default(), &doc_stats);
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file_ex(ctx, "data/Ballance/Gameplay.nmo", NULL,
                                                &(nmo_document_desc_t){.allocator = &doc_allocator},
                                                &document));
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096u);
    ASSERT_NOT_NULL(arena);
    const size_t held = doc_stats.current_bytes;
    const size_t allocations = doc_stats.total_allocations;

    const char **names = NULL;
    uint32_t name_count = 0;
    ASSERT_EQ(NMO_OK, nmo_document_message_names(document, arena, &names, &name_count));
    ASSERT_TRUE(name_count > 0 && names != NULL);
    nmo_attributemanager_state_t types;
    ASSERT_EQ(NMO_OK, nmo_document_attribute_types(document, arena, &types));
    ASSERT_TRUE(types.attribute_count > 0);
    ASSERT_EQ(NMO_OK, nmo_document_attribute_types(document, arena, &types));
    /* Everything went into the caller's arena */
    ASSERT_EQ(held, doc_stats.current_bytes);
    ASSERT_EQ(allocations, doc_stats.total_allocations);

    nmo_document_t *empty = nmo_document_create(ctx, NULL);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_document_message_names(empty, arena, &names, &name_count));
    ASSERT_EQ(NMO_OK, nmo_document_attribute_types(empty, arena, &types));
    ASSERT_EQ(0u, types.attribute_count);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_attribute_types(empty, NULL, &types));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_message_names(empty, NULL, &names, &name_count));

    nmo_document_release(empty);
    nmo_arena_destroy(arena);
    nmo_document_release(document);
    nmo_context_release(ctx);
}

/* A load that discards chunks keeps every state, as the full load decodes it, and the managers'
   data, in less memory; the document then refuses what needs the chunks */
TEST(load_options, discarded_chunks_keep_states_and_refuse_saves)
{
    const char *path = "data/Ballance/Gameplay.nmo";
    TEST_REQUIRE_FILE(path);
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_allocator_stats_t full_stats = {0}, lean_stats = {0};
    nmo_allocator_tracking_t full_tracking, lean_tracking;
    nmo_allocator_t full_allocator =
        nmo_allocator_tracking_init(&full_tracking, nmo_allocator_default(), &full_stats);
    nmo_allocator_t lean_allocator =
        nmo_allocator_tracking_init(&lean_tracking, nmo_allocator_default(), &lean_stats);
    nmo_document_t *full = NULL, *lean = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file_ex(ctx, path, NULL,
                                                &(nmo_document_desc_t){.allocator = &full_allocator},
                                                &full));
    nmo_load_options_t options = nmo_load_options_default();
    options.flags |= NMO_LOAD_DISCARD_CHUNKS;
    ASSERT_EQ(NMO_OK, nmo_document_load_file_ex(ctx, path, &options,
                                                &(nmo_document_desc_t){.allocator = &lean_allocator},
                                                &lean));
    ASSERT_TRUE(nmo_document_has_source_chunks(full));
    ASSERT_FALSE(nmo_document_has_source_chunks(lean));
    ASSERT_TRUE(lean_stats.current_bytes < full_stats.current_bytes * 3u / 4u);

    nmo_object_repository_t *full_repo = nmo_document_internal_repository(full);
    nmo_object_repository_t *repo = nmo_document_internal_repository(lean);
    const size_t count = nmo_object_repository_get_count(full_repo);
    ASSERT_TRUE(count > 0u);
    ASSERT_EQ(count, nmo_object_repository_get_count(repo));
    const nmo_type_runtime_t *types = nmo_context_get_type_runtime(ctx);
    nmo_arena_t *arena = nmo_arena_create(NULL, 1u << 16);
    ASSERT_NOT_NULL(arena);
    size_t with_state = 0u;
    for (size_t i = 0u; i < count; ++i) {
        nmo_object_t *expected = nmo_object_repository_get_by_index(full_repo, i);
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        ASSERT_EQ(expected->id, object->id);
        ASSERT_EQ(expected->class_id, object->class_id);
        ASSERT_EQ(expected->file_id, object->file_id);
        ASSERT_STR_EQ(expected->name ? expected->name : "", object->name ? object->name : "");
        ASSERT_NOT_NULL(expected->chunk);
        ASSERT_NULL(object->chunk);
        ASSERT_EQ(expected->state != NULL, object->state != NULL);
        if (object->state == NULL) continue;
        with_state++;
        nmo_status_t expected_status = NMO_OK, status = NMO_OK;
        nmo_chunk_t *expected_chunk = nmo_object_system_serialize_object_state(
            expected, types, arena, arena, full_repo, NULL, &expected_status);
        nmo_chunk_t *chunk = nmo_object_system_serialize_object_state(
            object, types, arena, arena, repo, NULL, &status);
        ASSERT_EQ(expected_status, status);
        size_t expected_size = 0u, size = 0u;
        const void *expected_bytes = expected_chunk != NULL
            ? nmo_chunk_get_data(expected_chunk, &expected_size) : NULL;
        const void *bytes = chunk != NULL ? nmo_chunk_get_data(chunk, &size) : NULL;
        ASSERT_EQ(expected_size, size);
        ASSERT_TRUE(size == 0u || memcmp(expected_bytes, bytes, size) == 0);
    }
    ASSERT_TRUE(with_state > 0u);

    /* The managers' data stays, in the document's own memory */
    const nmo_file_state_t *full_file = nmo_document_get_file_state(full);
    const nmo_file_state_t *file = nmo_document_get_file_state(lean);
    ASSERT_TRUE(full_file->manager_data_count > 0u);
    ASSERT_EQ(full_file->manager_data_count, file->manager_data_count);
    for (uint32_t i = 0; i < file->manager_data_count; i++) {
        const nmo_manager_data_t *expected = &full_file->manager_data[i];
        const nmo_manager_data_t *manager = &file->manager_data[i];
        ASSERT_TRUE(nmo_guid_equals(expected->guid, manager->guid));
        ASSERT_EQ(expected->chunk != NULL, manager->chunk != NULL);
        if (manager->chunk == NULL) continue;
        size_t expected_size = 0u, size = 0u;
        const void *expected_bytes = nmo_chunk_get_data(expected->chunk, &expected_size);
        const void *bytes = nmo_chunk_get_data(manager->chunk, &size);
        ASSERT_EQ(expected_size, size);
        ASSERT_TRUE(size == 0u || memcmp(expected_bytes, bytes, size) == 0);
    }
    const char **names = NULL;
    uint32_t name_count = 0;
    ASSERT_EQ(NMO_OK, nmo_document_message_names(lean, arena, &names, &name_count));
    ASSERT_TRUE(name_count > 0u);
    nmo_arena_destroy(arena);

    /* Nothing that needs the chunks: no save, no chunk comparison; a clone has none either */
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
              nmo_save_file(lean, NMO_TEST_SCRATCH_FILE("discarded_chunks_should_not_save.nmo"), NULL));
    static nmo_comparison_result_t result;
    nmo_comparison_result_init(&result);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_document_compare(full, lean, NMO_COMPARE_CHUNKS, &result));
    nmo_comparison_result_init(&result);
    ASSERT_EQ(NMO_OK, nmo_document_compare(full, lean, NMO_COMPARE_STRUCTURE | NMO_COMPARE_NAMES |
                                                         NMO_COMPARE_CLASS_IDS, &result));
    ASSERT_TRUE(result.match);
    nmo_document_t *clone = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_clone(ctx, lean, NULL, &clone));
    ASSERT_FALSE(nmo_document_has_source_chunks(clone));
    nmo_document_release(clone);

    /* Only a full load, without the shadow, discards */
    nmo_document_t *refused = NULL;
    options.profile = NMO_LOAD_PROFILE_OBJECTS;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_load_file(ctx, path, &options, &refused));
    ASSERT_NULL(refused);
    options.profile = NMO_LOAD_PROFILE_FULL;
    options.flags |= NMO_LOAD_PRESERVE_SHADOW;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_load_file(ctx, path, &options, &refused));
    ASSERT_NULL(refused);

    nmo_document_release(lean);
    nmo_document_release(full);
    nmo_context_release(ctx);
}

TEST(load_options, failing_document_allocator_fails_the_load)
{
    TEST_REQUIRE_FILE("data/Ballance/Gameplay.nmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    rejecting_allocator_context_t reject_ctx = {0};
    nmo_allocator_t rejecting = nmo_allocator_custom(rejecting_alloc, rejecting_free, &reject_ctx);

    nmo_document_t *document = NULL;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_document_load_file_ex(ctx, "data/Ballance/Gameplay.nmo", NULL,
                                                       &(nmo_document_desc_t){.allocator = &rejecting},
                                                       &document));
    ASSERT_NULL(document);
    ASSERT_TRUE(reject_ctx.allocation_calls > 0);
    nmo_context_release(ctx);
}

TEST(load_options, document_allocator_holds_loaded_objects)
{
    TEST_REQUIRE_FILE("data/Ballance/Gameplay.nmo");
    nmo_allocator_stats_t ctx_stats = {0}, doc_stats = {0};
    nmo_allocator_tracking_t ctx_tracking, doc_tracking;
    nmo_allocator_t ctx_allocator =
        nmo_allocator_tracking_init(&ctx_tracking, nmo_allocator_default(), &ctx_stats);
    nmo_allocator_t doc_allocator =
        nmo_allocator_tracking_init(&doc_tracking, nmo_allocator_default(), &doc_stats);
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){.allocator = &ctx_allocator});
    ASSERT_NOT_NULL(ctx);
    const size_t ctx_before = ctx_stats.current_bytes;

    nmo_document_t *document = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file_ex(ctx, "data/Ballance/Gameplay.nmo", NULL,
                                                &(nmo_document_desc_t){.allocator = &doc_allocator},
                                                &document));
    ASSERT_TRUE(nmo_object_repository_get_count(nmo_document_get_repository(document)) > 0);
    const size_t ctx_kept = ctx_stats.current_bytes - ctx_before;
    /* The objects are the document's: the context keeps next to nothing from the load. */
    ASSERT_TRUE(doc_stats.current_bytes > 1024u * 1024u);
    ASSERT_TRUE(ctx_kept < doc_stats.current_bytes / 100u);

    nmo_document_release(document);
    ASSERT_EQ((size_t)0, doc_stats.current_bytes);
    nmo_context_release(ctx);
}

TEST(load_options, changed_object_save_preserves_unlisted_chunks)
{
    TEST_REQUIRE_FILE("data/Ballance/Camera.nmo");
    const char *preserved_path = NMO_TEST_SCRATCH_FILE("test_changed_only_preserved.nmo");
    const char *default_path = NMO_TEST_SCRATCH_FILE("test_changed_only_default.nmo");
    remove(preserved_path);
    remove(default_path);

    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    ASSERT_EQ(NMO_OK, nmo_load_file(
        document, "data/Ballance/Camera.nmo", NULL));

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);
    nmo_object_t *object = NULL;
    const size_t count = nmo_object_repository_get_count(repo);
    for (size_t i = 0; i < count; ++i) {
        nmo_object_t *candidate = nmo_object_repository_get_by_index(repo, i);
        if (candidate != NULL && candidate->state != NULL &&
            candidate->chunk != NULL) {
            object = candidate;
            break;
        }
    }
    ASSERT_NOT_NULL(object);
    const nmo_object_id_t file_id = object->file_id;
    nmo_object_state_t *state = (nmo_object_state_t *)object->state;
    const uint32_t original_visibility = state->visibility_flags;
    state->visibility_flags ^= NMO_CKOBJECT_VISIBLE;
    const uint32_t changed_visibility = state->visibility_flags;
    ASSERT_NE(original_visibility, changed_visibility);

    nmo_save_options_t changed_only = nmo_save_options_default();
    changed_only.flags |= NMO_SAVE_CHANGED_OBJECTS_ONLY;
    ASSERT_EQ(NMO_OK, nmo_save_file(
        document, preserved_path, &changed_only));

    nmo_save_options_t defaults = nmo_save_options_default();
    ASSERT_EQ(NMO_OK, nmo_save_file(document, default_path, &defaults));
    destroy_ctx_document(ctx, document);

    nmo_context_t *preserved_ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(preserved_ctx);
    nmo_document_t *preserved_document = nmo_document_create(preserved_ctx, NULL);
    ASSERT_NOT_NULL(preserved_document);
    ASSERT_EQ(NMO_OK, nmo_load_file(
        preserved_document, preserved_path, NULL));
    nmo_object_t *preserved_object = nmo_object_repository_find_by_file_id(
        nmo_document_internal_repository(preserved_document), file_id);
    ASSERT_NOT_NULL(preserved_object);
    ASSERT_EQ(original_visibility,
              ((nmo_object_state_t *)preserved_object->state)->visibility_flags);
    destroy_ctx_document(preserved_ctx, preserved_document);

    nmo_context_t *default_ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(default_ctx);
    nmo_document_t *default_document = nmo_document_create(default_ctx, NULL);
    ASSERT_NOT_NULL(default_document);
    ASSERT_EQ(NMO_OK, nmo_load_file(default_document, default_path, NULL));
    nmo_object_t *default_object = nmo_object_repository_find_by_file_id(
        nmo_document_internal_repository(default_document), file_id);
    ASSERT_NOT_NULL(default_object);
    ASSERT_EQ(changed_visibility,
              ((nmo_object_state_t *)default_object->state)->visibility_flags);
    destroy_ctx_document(default_ctx, default_document);

    ASSERT_EQ(0, remove(preserved_path));
    ASSERT_EQ(0, remove(default_path));
}

TEST(load_options, phased_header_parse_preserves_format_errors)
{
    static const uint8_t truncated[] = { 'N', 'e', 'm', 'o' };
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,
              parse_memory_header(truncated, sizeof(truncated), NULL));

    static const uint8_t invalid_signature[8] = {
        'N', 'o', 't', ' ', 'N', 'M', 'O', '\0'
    };
    ASSERT_EQ(NMO_ERR_INVALID_SIGNATURE,
              parse_memory_header(invalid_signature,
                                  sizeof(invalid_signature),
                                  NULL));

    const uint8_t incomplete_header1 = 0;
    int materialized = 1;
    ASSERT_EQ(NMO_ERR_BUFFER_OVERRUN,
              parse_header1_payload(&incomplete_header1, 1, 1, 1,
                                    &materialized));
    ASSERT_FALSE(materialized);
}

TEST(load_options, phased_header1_classifies_payload_failures)
{
    const uint8_t short_payload = 0;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,
              parse_header1_payload(&short_payload, 1, 4, 4, NULL));

    static const uint8_t corrupt_compressed_payload[4] = {
        0xDE, 0xAD, 0xBE, 0xEF
    };
    ASSERT_EQ(NMO_ERR_DECOMPRESSION_FAILED,
              parse_header1_payload(corrupt_compressed_payload,
                                    sizeof(corrupt_compressed_payload),
                                    sizeof(corrupt_compressed_payload),
                                    8,
                                    NULL));
}

TEST(load_options, section_extents_are_checked_before_header_publication)
{
    static const uint32_t sizes[] = {4u, 0x7FFFFFFFu, 0x80000000u, UINT32_MAX};
    for (uint32_t version = 5u; version <= 9u; ++version) {
        for (size_t field = 0; field < 2u; ++field) {
            for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
                uint8_t bytes[64] = {0};
                memcpy(bytes, "Nemo Fi\0", 8u);
                nmo_write_u32_le(bytes + 16u, version);
                nmo_write_u32_le(bytes + 32u, field == 0u ? sizes[i] : 4u);
                nmo_write_u32_le(bytes + 36u, field == 1u ? sizes[i] : 4u);
                int materialized = 1;
                const nmo_status_t status = parse_memory_header(bytes, sizeof(bytes), &materialized);
                ASSERT_EQ(sizes[i] > INT32_MAX ? NMO_ERR_INVALID_FORMAT : NMO_ERR_TRUNCATED_CHUNK,
                          status);
                ASSERT_FALSE(materialized);
            }
        }
    }
    /* Versions below 7 ignore the Header1 size field, not bytes from data. */
    for (uint32_t version = 5u; version <= 9u; ++version) {
        uint8_t bytes[68] = {0};
        memcpy(bytes, "Nemo Fi\0", 8u);
        nmo_write_u32_le(bytes + 16u, version);
        nmo_write_u32_le(bytes + 28u, 4u);
        nmo_write_u32_le(bytes + 32u, 4u);
        nmo_write_u32_le(bytes + 36u, 4u);
        nmo_write_u32_le(bytes + 60u, 4u);
        int materialized = 1;
        const nmo_status_t status = parse_memory_header(bytes, sizeof(bytes), &materialized);
        ASSERT_EQ(version < 7u ? NMO_OK : NMO_ERR_TRUNCATED_CHUNK, status);
        ASSERT_EQ(version < 7u, materialized != 0);
    }
}

TEST(load_options, section_preflight_preserves_the_cursor_and_streaming_support)
{
    for (uint32_t streaming = 0u; streaming <= 1u; ++streaming) {
        uint8_t bytes[76] = {0};
        memcpy(bytes, "Nemo Fi\0", 8u);
        nmo_write_u32_le(bytes + 16u, 8u);
        nmo_write_u32_le(bytes + 28u, 4u);
        nmo_write_u32_le(bytes + 32u, 8u);
        nmo_write_u32_le(bytes + 36u, 8u);
        nmo_write_u32_le(bytes + 60u, 4u);
        nmo_context_t *ctx = nmo_context_create(NULL);
        ASSERT_NOT_NULL(ctx);
        nmo_document_t *document = nmo_document_create(ctx, NULL);
        ASSERT_NOT_NULL(document);
        nmo_io_interface_t *io = nmo_memory_io_open_read(bytes, sizeof(bytes));
        ASSERT_NOT_NULL(io);
        if (streaming) {
            io->seek = NULL;
            io->tell = NULL;
        }
        nmo_deserializer_t *ds = nmo_deserializer_create(document, io, NULL);
        ASSERT_NOT_NULL(ds);
        const nmo_status_t header_status = nmo_deserializer_parse_header(ds);
        ASSERT_EQ(NMO_OK, header_status);
        if (!streaming) ASSERT_EQ(68, nmo_io_tell(io));
        const nmo_status_t object_status = nmo_deserializer_parse_objects(ds);
        ASSERT_EQ(NMO_OK, object_status);
        nmo_deserializer_destroy(ds);
        destroy_ctx_document(ctx, document);
    }
}

TEST(load_options, load_file_preserves_header_errors)
{
    const char *path = NMO_TEST_SCRATCH_FILE("test_load_options_invalid_header.nmo");
    FILE *file = fopen(path, "wb");
    ASSERT_NOT_NULL(file);
    static const uint8_t invalid_signature[8] = {
        'N', 'o', 't', ' ', 'N', 'M', 'O', '\0'
    };
    ASSERT_EQ(sizeof(invalid_signature),
              fwrite(invalid_signature, 1, sizeof(invalid_signature), file));
    /* Assertion macros re-evaluate their operands when reporting a
     * failure, so never put fclose() inside one. */
    int close_rc = fclose(file);
    ASSERT_EQ(0, close_rc);

    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    ASSERT_EQ(NMO_ERR_INVALID_SIGNATURE,
              nmo_load_file(document, path, NULL));

    file = fopen(path, "wb");
    ASSERT_NOT_NULL(file);
    static const uint8_t truncated[] = { 'N', 'e', 'm', 'o' };
    ASSERT_EQ(sizeof(truncated),
              fwrite(truncated, 1, sizeof(truncated), file));
    close_rc = fclose(file);
    ASSERT_EQ(0, close_rc);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,
              nmo_load_file(document, path, NULL));

    destroy_ctx_document(ctx, document);
    ASSERT_EQ(0, remove(path));
}

TEST(load_options, phased_data_classifies_payload_failures)
{
    const uint8_t short_payload = 0;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,
              parse_data_payload(&short_payload, 1, 4, 4));

    static const uint8_t corrupt_compressed_payload[4] = {
        0xDE, 0xAD, 0xBE, 0xEF
    };
    ASSERT_EQ(NMO_ERR_DECOMPRESSION_FAILED,
              parse_data_payload(corrupt_compressed_payload,
                                 sizeof(corrupt_compressed_payload),
                                 sizeof(corrupt_compressed_payload),
                                 8));
}

TEST(load_options, included_file_failure_does_not_publish_prefix)
{
    static const uint8_t one_of_two_payload[] = {
        1, 0, 0, 0, 'a',
        1, 0, 0, 0, 'x'
    };
    uint32_t loaded_count = UINT32_MAX;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,
              parse_included_payload(one_of_two_payload,
                                     sizeof(one_of_two_payload),
                                     2,
                                     &loaded_count));
    ASSERT_EQ(0u, loaded_count);
}

TEST(load_options, included_file_loading_stops_at_header_count)
{
    static const uint8_t two_file_payload[] = {
        1, 0, 0, 0, 'a',
        1, 0, 0, 0, 'x',
        1, 0, 0, 0, 'b',
        1, 0, 0, 0, 'y'
    };
    uint32_t loaded_count = UINT32_MAX;
    ASSERT_EQ(NMO_OK,
              parse_included_payload(two_file_payload,
                                     sizeof(two_file_payload),
                                     1,
                                     &loaded_count));
    ASSERT_EQ(1u, loaded_count);
}

TEST(load_options, included_lengths_remain_signed_when_limits_are_raised)
{
    const uint32_t lengths[] = {INT32_MAX, 0x80000000u, UINT32_MAX};
    nmo_load_options_t options = nmo_load_options_default();
    options.max_included_name_len = UINT32_MAX;
    options.max_included_file_size = UINT32_MAX;
    for (size_t field = 0u; field < 2u; ++field) {
        for (size_t i = 0u; i < sizeof(lengths) / sizeof(lengths[0]); ++i) {
            uint8_t payload[8] = {0};
            nmo_write_u32_le(payload + field * 4u, lengths[i]);
            uint32_t loaded_count = UINT32_MAX;
            size_t large_requests = SIZE_MAX;
            const nmo_status_t status = parse_included_payload_with_options(
                payload, sizeof(payload), 1u, &loaded_count, &options, &large_requests);
            ASSERT_EQ(lengths[i] > INT32_MAX ? NMO_ERR_INVALID_FORMAT : NMO_ERR_TRUNCATED_CHUNK,
                      status);
            ASSERT_EQ(0u, loaded_count);
            ASSERT_EQ(0u, large_requests);
        }
    }
}



typedef struct save_layout_capture {
    nmo_save_object_layout_t objects[3];
    size_t count;
    unsigned calls;
    nmo_status_t status;
} save_layout_capture_t;

static nmo_status_t capture_save_layout(void *user_data, const nmo_save_object_layout_t *objects,
                                       size_t count)
{
    save_layout_capture_t *capture = user_data;
    if (count > sizeof(capture->objects) / sizeof(capture->objects[0])) {
        return NMO_ERR_LIMIT_EXCEEDED;
    }
    memcpy(capture->objects, objects, count * sizeof(*objects));
    capture->count = count;
    capture->calls++;
    return capture->status;
}

TEST(load_options, public_two_phase_serializer_can_save_a_full_document)
{
    const char *path = NMO_TEST_SCRATCH_FILE("two_phase_serializer.nmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_id_t id = 0u;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(document, NMO_CID_OBJECT, "two phase",
                                               (nmo_guid_t){0, 0}, &id, NULL));
    save_layout_capture_t layout = {0};
    nmo_save_options_t save = nmo_save_options_default();
    save.layout_fn = capture_save_layout;
    save.layout_user_data = &layout;
    nmo_serializer_t *serializer = nmo_serializer_create(document, &save);
    ASSERT_NOT_NULL(serializer);
    const nmo_status_t layout_status = nmo_serializer_layout(serializer);
    ASSERT_EQ(NMO_OK, layout_status);
    ASSERT_EQ(1u, layout.calls);
    ASSERT_EQ(1u, layout.count);
    ASSERT_EQ(id, layout.objects[0].runtime_id);
    ASSERT_TRUE(layout.objects[0].file_id != 0u);
    ASSERT_EQ(0u, layout.objects[0].file_object_index);
    ASSERT_FALSE(layout.objects[0].reference_only);
    ASSERT_EQ(NMO_SAVE_CHUNK_SERIALIZED, layout.objects[0].chunk_source);
    const nmo_status_t commit_status = nmo_serializer_commit(serializer, path);
    ASSERT_EQ(NMO_OK, commit_status);
    nmo_serializer_destroy(serializer);
    nmo_document_release(document);

    document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    const nmo_status_t load_status = nmo_load_file(document, path, NULL);
    ASSERT_EQ(NMO_OK, load_status);
    ASSERT_EQ(1u, nmo_object_repository_get_count(nmo_document_internal_repository(document)));
    const nmo_object_t *loaded = nmo_object_repository_get_by_index(
        nmo_document_internal_repository(document), 0u);
    ASSERT_NOT_NULL(loaded);
    ASSERT_EQ(layout.objects[0].file_id, loaded->file_id);
    ASSERT_STR_EQ("two phase", loaded->name);
    destroy_ctx_document(ctx, document);
    const int remove_status = remove(path);
    ASSERT_EQ(0, remove_status);
}

TEST(load_options, edit_delta_reports_fixed_ids_and_reused_chunks)
{
    const char *base_path = NMO_TEST_SCRATCH_FILE("save_layout_base.nmo");
    const char *output_path = NMO_TEST_SCRATCH_FILE("save_layout_edited.nmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_id_t order[3] = {0};
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(document, NMO_CID_OBJECT, "first",
                                               (nmo_guid_t){0, 0}, &order[0], NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(document, NMO_CID_OBJECT, "second",
                                               (nmo_guid_t){0, 0}, &order[1], NULL));
    ASSERT_EQ(NMO_OK, nmo_save_file(document, base_path, NULL));
    nmo_document_release(document);

    document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    ASSERT_EQ(NMO_OK, nmo_load_file(document, base_path, NULL));
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_object_id_t file_ids[3] = {0, 0, 90001u};
    for (size_t i = 0; i < 2; ++i) {
        const nmo_object_t *original = nmo_object_repository_get_by_index(repo, i);
        ASSERT_NOT_NULL(original);
        ASSERT_NOT_NULL(original->chunk);
        order[i] = original->id;
        file_ids[i] = original->file_id;
    }
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(document, NMO_CID_OBJECT, "inserted",
                                               (nmo_guid_t){0, 0}, &order[2], NULL));
    nmo_id_remap_t *fixed = nmo_id_remap_create(nmo_document_internal_arena(document));
    ASSERT_NOT_NULL(fixed);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(fixed, order[2], file_ids[2]));

    save_layout_capture_t layout = {0};
    nmo_save_options_t save = nmo_save_options_default();
    save.flags |= NMO_SAVE_EDIT_DELTA;
    save.include_ids = order;
    save.include_count = 3;
    save.changed_object_ids = &order[2];
    save.changed_object_count = 1;
    save.new_object_file_ids = fixed;
    save.layout_fn = capture_save_layout;
    save.layout_user_data = &layout;
    ASSERT_EQ(NMO_OK, nmo_save_file(document, output_path, &save));
    ASSERT_EQ(1u, layout.calls);
    ASSERT_EQ(3u, layout.count);
    nmo_document_release(document);

    document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    ASSERT_EQ(NMO_OK, nmo_load_file(document, output_path, NULL));
    repo = nmo_document_internal_repository(document);
    ASSERT_EQ(3u, nmo_object_repository_get_count(repo));
    for (size_t i = 0; i < 3; ++i) {
        const nmo_object_t *loaded = nmo_object_repository_get_by_index(repo, i);
        ASSERT_NOT_NULL(loaded);
        ASSERT_EQ(order[i], layout.objects[i].runtime_id);
        ASSERT_EQ(file_ids[i], layout.objects[i].file_id);
        ASSERT_EQ(file_ids[i], loaded->file_id);
        ASSERT_EQ(i, layout.objects[i].file_object_index);
        ASSERT_EQ(i < 2 ? NMO_SAVE_CHUNK_REUSED : NMO_SAVE_CHUNK_SERIALIZED,
                  layout.objects[i].chunk_source);
        ASSERT_FALSE(layout.objects[i].reference_only);
    }
    destroy_ctx_document(ctx, document);
    ASSERT_EQ(0, remove(output_path));
    ASSERT_EQ(0, remove(base_path));
}

TEST(load_options, save_layout_rejection_preserves_destination)
{
    const char *path = NMO_TEST_SCRATCH_FILE("save_layout_rejected.nmo");
    FILE *file = fopen(path, "wb");
    ASSERT_NOT_NULL(file);
    const char original[] = "original output";
    ASSERT_EQ(sizeof(original), fwrite(original, 1, sizeof(original), file));
    ASSERT_EQ(0, fclose(file));

    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_id_t id = 0;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(document, NMO_CID_OBJECT, "candidate",
                                               (nmo_guid_t){0, 0}, &id, NULL));

    save_layout_capture_t layout = {0};
    nmo_save_options_t save = nmo_save_options_default();
    save.layout_fn = capture_save_layout;
    save.layout_user_data = &layout;
    nmo_serializer_t *serializer = nmo_serializer_create(document, &save);
    ASSERT_NOT_NULL(serializer);
    ASSERT_EQ(NMO_OK, nmo_serializer_layout(serializer));
    layout.status = NMO_ERR_VALIDATION_FAILED;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_serializer_layout(serializer));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_serializer_commit(serializer, path));
    nmo_serializer_destroy(serializer);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_save_file(document, path, &save));
    ASSERT_EQ(3u, layout.calls);
    destroy_ctx_document(ctx, document);

    file = fopen(path, "rb");
    ASSERT_NOT_NULL(file);
    char observed[sizeof(original)];
    ASSERT_EQ(sizeof(observed), fread(observed, 1, sizeof(observed), file));
    ASSERT_EQ(0, memcmp(original, observed, sizeof(original)));
    ASSERT_EQ(EOF, fgetc(file));
    ASSERT_EQ(0, fclose(file));
    ASSERT_EQ(0, remove(path));
}

TEST(load_options, limits_refuse_files_that_exceed_them)
{
    const char *path = NMO_TEST_SCRATCH_FILE("load_limits.nmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    static const char *const names[] = {"first", "second", "third"};
    for (size_t i = 0u; i < 3u; ++i) {
        nmo_object_id_t id = 0u;
        ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(document, NMO_CID_OBJECT, names[i],
                                                   (nmo_guid_t){0, 0}, &id, NULL));
    }
    nmo_serializer_t *serializer = nmo_serializer_create(document, NULL);
    ASSERT_NOT_NULL(serializer);
    ASSERT_EQ(NMO_OK, nmo_serializer_layout(serializer));
    ASSERT_EQ(NMO_OK, nmo_serializer_commit(serializer, path));
    nmo_serializer_destroy(serializer);
    nmo_document_release(document);

    nmo_load_perf_stats_t stats = {0};
    nmo_load_options_t options = nmo_load_options_default();
    options.collect_perf_stats = true;
    options.perf_stats = &stats;
    document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    ASSERT_EQ(NMO_OK, nmo_load_file(document, path, &options));
    ASSERT_EQ(3u, nmo_object_repository_get_count(nmo_document_internal_repository(document)));
    nmo_document_release(document);
    const uint64_t unpacked = (uint64_t)stats.unpacked_header1_bytes + stats.unpacked_data_bytes;
    ASSERT_GT(unpacked, 0u);

    const struct {
        uint64_t max_unpacked_size;
        uint32_t max_object_count;
        nmo_status_t expected;
    } cases[] = {
        {unpacked - 1u, 0u, NMO_ERR_LIMIT_EXCEEDED},
        {unpacked, 0u, NMO_OK},
        {0u, 2u, NMO_ERR_LIMIT_EXCEEDED},
        {0u, 3u, NMO_OK},
        {0u, 0u, NMO_OK},
    };
    for (size_t i = 0u; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        options = nmo_load_options_default();
        options.max_unpacked_size = cases[i].max_unpacked_size;
        options.max_object_count = cases[i].max_object_count;
        document = nmo_document_create(ctx, NULL);
        ASSERT_NOT_NULL(document);
        ASSERT_EQ(cases[i].expected, nmo_load_file(document, path, &options));
        if (cases[i].expected != NMO_OK) {
            ASSERT_FALSE(nmo_document_has_materialized_load_state(document));
            ASSERT_EQ(0u, nmo_object_repository_get_count(nmo_document_internal_repository(document)));
        }
        nmo_document_release(document);
    }
    ASSERT_STR_EQ("Limit exceeded", nmo_error_string(NMO_ERR_LIMIT_EXCEEDED));

    nmo_context_release(ctx);
    ASSERT_EQ(0, remove(path));
}

TEST(load_options, save_lists_the_plugin_of_a_manager_that_saves_data)
{
    const char *path = NMO_TEST_SCRATCH_FILE("manager_plugin_dependency.nmo");
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){ .data_dir = NMO_TEST_DATA_DIR });
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_id_t id = 0u;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(document, NMO_CID_OBJECT, "owner",
                                               (nmo_guid_t){0, 0}, &id, NULL));

    /* The Floor Manager of Collisions.dll is a plugin: a file with its data
       lists it, as CK2 does for each manager that saves data */
    const nmo_guid_t floor_manager = {0x420936F9u, 0u};
    nmo_arena_t *arena = nmo_document_internal_arena(document);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 1u));
    nmo_chunk_close(chunk);
    nmo_manager_data_t *managers = (nmo_manager_data_t *)nmo_arena_alloc(
        arena, sizeof(*managers), _Alignof(nmo_manager_data_t));
    ASSERT_NOT_NULL(managers);
    memset(managers, 0, sizeof(*managers));
    managers[0].guid = floor_manager;
    managers[0].chunk = chunk;
    nmo_document_internal_set_manager_data(document, managers, 1u);

    nmo_serializer_t *serializer = nmo_serializer_create(document, NULL);
    ASSERT_NOT_NULL(serializer);
    ASSERT_EQ(NMO_OK, nmo_serializer_layout(serializer));
    ASSERT_EQ(NMO_OK, nmo_serializer_commit(serializer, path));
    nmo_serializer_destroy(serializer);
    nmo_document_release(document);

    document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    ASSERT_EQ(NMO_OK, nmo_document_internal_load_file(document, path, NULL, NULL));
    const nmo_file_state_t *state = nmo_document_get_file_state(document);
    size_t listed = 0u;
    for (uint32_t i = 0u; i < state->plugin_dep_count; ++i) {
        if (nmo_guid_equals(state->plugin_deps[i].guid, floor_manager)) {
            ASSERT_EQ((uint32_t)NMO_PLUGIN_MANAGER_DLL, state->plugin_deps[i].category);
            listed++;
        }
    }
    ASSERT_EQ(1u, listed);
    destroy_ctx_document(ctx, document);
    ASSERT_EQ(0, remove(path));
}

TEST(load_options, included_payload_sizes_are_validated_during_save_layout)
{
    const uint32_t sizes[] = {INT32_MAX, 0x80000000u, UINT32_MAX};
    static const uint8_t borrowed_byte = 7u;
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_id_t object_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(document, NMO_CID_OBJECT, "included owner",
                                               (nmo_guid_t){0, 0}, &object_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_add_included_file_borrowed(
        document, "payload.bin", &borrowed_byte, 1u));
    uint32_t count = 0u;
    nmo_included_file_t *files = nmo_document_get_included_files(document, &count);
    ASSERT_EQ(1u, count);
    ASSERT_NOT_NULL(files);
    for (size_t i = 0u; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
        for (uint32_t mode = 0u; mode < 3u; ++mode) {
            files[0].size = sizes[i];
            files[0].attributes = NMO_INCLUDED_FILE_ATTR_BORROWED |
                (mode == 1u ? NMO_INCLUDED_FILE_ATTR_METADATA_ONLY : 0u);
            nmo_save_options_t options = nmo_save_options_default();
            if (mode == 2u) options.flags |= NMO_SAVE_STRIP_INCLUDED_FILES;
            nmo_serializer_t *serializer = nmo_serializer_create(document, &options);
            ASSERT_NOT_NULL(serializer);
            /* Layout never dereferences the borrowed payload. A high-bit wire
             * length must be rejected before commit can try to read it. */
            const nmo_status_t status = nmo_serializer_layout(serializer);
            ASSERT_EQ(mode != 0u || sizes[i] <= INT32_MAX ? NMO_OK : NMO_ERR_INVALID_ARGUMENT,
                      status);
            nmo_serializer_destroy(serializer);
        }
    }
    /* The caller may edit included metadata between the two public phases.
     * A rejected commit must leave an existing destination untouched. */
    files[0].size = 1u;
    files[0].attributes = NMO_INCLUDED_FILE_ATTR_BORROWED;
    nmo_serializer_t *serializer = nmo_serializer_create(document, NULL);
    ASSERT_NOT_NULL(serializer);
    const nmo_status_t layout_status = nmo_serializer_layout(serializer);
    ASSERT_EQ(NMO_OK, layout_status);
    files[0].size = UINT32_MAX;
    const char *path = NMO_TEST_SCRATCH_FILE("included_save_rejected.nmo");
    static const char marker[] = "original";
    FILE *file = fopen(path, "wb");
    ASSERT_NOT_NULL(file);
    const size_t written = fwrite(marker, 1u, sizeof(marker), file);
    const int write_close = fclose(file);
    ASSERT_EQ(sizeof(marker), written);
    ASSERT_EQ(0, write_close);
    const nmo_status_t commit_status = nmo_serializer_commit(serializer, path);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, commit_status);
    file = fopen(path, "rb");
    ASSERT_NOT_NULL(file);
    char actual[sizeof(marker) + 1u] = {0};
    const size_t read_size = fread(actual, 1u, sizeof(actual), file);
    const int read_close = fclose(file);
    ASSERT_EQ(sizeof(marker), read_size);
    ASSERT_EQ(0, read_close);
    ASSERT_EQ(0, memcmp(marker, actual, sizeof(marker)));
    nmo_serializer_destroy(serializer);
    destroy_ctx_document(ctx, document);
    const int remove_status = remove(path);
    ASSERT_EQ(0, remove_status);
}

TEST(load_options, save_statistics_include_every_written_byte)
{
    const char *path = NMO_TEST_SCRATCH_FILE("save_complete_size.nmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_id_t id = 0u;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(document, NMO_CID_OBJECT,
        "size owner", NMO_NULL_GUID, &id, NULL));
    const uint8_t payload[] = {1u, 2u, 3u, 4u, 5u};
    ASSERT_EQ(NMO_OK, nmo_document_internal_add_included_file_borrowed(
        document, "folder/payload.bin", payload, sizeof(payload)));
    uint32_t count = 0u;
    nmo_included_file_t *files = nmo_document_get_included_files(document, &count);
    ASSERT_EQ(1u, count);
    for (int mode = 0; mode < 4; ++mode) {
        files[0].attributes = NMO_INCLUDED_FILE_ATTR_BORROWED |
            (mode == 1 ? NMO_INCLUDED_FILE_ATTR_METADATA_ONLY : 0u);
        nmo_save_options_t options = nmo_save_options_default();
        options.compress_header = mode != 3;
        options.compress_data = mode != 3;
        if (mode == 2) options.flags |= NMO_SAVE_STRIP_INCLUDED_FILES;
        nmo_serializer_t *serializer = nmo_serializer_create(document, &options);
        ASSERT_NOT_NULL(serializer);
        ASSERT_EQ(NMO_OK, nmo_serializer_layout(serializer));
        ASSERT_EQ(NMO_OK, nmo_serializer_commit(serializer, path));
        nmo_save_stats_t stats = nmo_serializer_get_stats(serializer);
        FILE *file = fopen(path, "rb");
        ASSERT_NOT_NULL(file);
        const int seek_result = fseek(file, 0, SEEK_END);
        const long actual = ftell(file);
        const int close_result = fclose(file);
        ASSERT_EQ(0, seek_result);
        ASSERT_EQ(0, close_result);
        ASSERT_TRUE(actual > 0);
        ASSERT_EQ((size_t)actual, stats.total_file_size);
        const size_t included_bytes = mode == 2 ? 0u
            : 8u + strlen("payload.bin") + (mode == 1 ? 0u : sizeof(payload));
        ASSERT_EQ(sizeof(nmo_file_header_t) + stats.header1_pack_size +
                  stats.data_pack_size + included_bytes, stats.total_file_size);
        nmo_serializer_destroy(serializer);
    }
    /* Loading with shadow preservation exercises the separate verbatim-tail
       write path rather than rebuilding included entries. */
    nmo_document_release(document);
    document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_load_options_t load_options = nmo_load_options_default();
    load_options.flags |= NMO_LOAD_PRESERVE_SHADOW;
    ASSERT_EQ(NMO_OK, nmo_load_file(document, path, &load_options));
    nmo_shadow_storage_t *shadow = nmo_document_internal_shadow_storage(document);
    ASSERT_TRUE(nmo_shadow_has_included_files(shadow));
    files = nmo_document_get_included_files(document, &count);
    ASSERT_EQ(1u, count);
    ASSERT_TRUE((files[0].attributes & NMO_INCLUDED_FILE_ATTR_BORROWED) != 0u);
    size_t shadow_bytes = 0u;
    ASSERT_NOT_NULL(nmo_shadow_get_included_files(shadow, &shadow_bytes));
    nmo_serializer_t *preserved = nmo_serializer_create(document, NULL);
    ASSERT_NOT_NULL(preserved);
    ASSERT_EQ(NMO_OK, nmo_serializer_layout(preserved));
    ASSERT_EQ(NMO_OK, nmo_serializer_commit(preserved, path));
    nmo_save_stats_t preserved_stats = nmo_serializer_get_stats(preserved);
    ASSERT_EQ(sizeof(nmo_file_header_t) + preserved_stats.header1_pack_size +
              preserved_stats.data_pack_size + shadow_bytes, preserved_stats.total_file_size);
    FILE *preserved_file = fopen(path, "rb");
    ASSERT_NOT_NULL(preserved_file);
    const int preserved_seek = fseek(preserved_file, 0, SEEK_END);
    const long preserved_size = ftell(preserved_file);
    const int preserved_close = fclose(preserved_file);
    ASSERT_EQ(0, preserved_seek);
    ASSERT_EQ(0, preserved_close);
    ASSERT_EQ((size_t)preserved_size, preserved_stats.total_file_size);
    nmo_serializer_destroy(preserved);
    destroy_ctx_document(ctx, document);
    const int remove_result = remove(path);
    ASSERT_EQ(0, remove_result);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(load_options, save_statistics_include_every_written_byte);
    REGISTER_TEST(load_options, included_payload_sizes_are_validated_during_save_layout);
    REGISTER_TEST(load_options, public_two_phase_serializer_can_save_a_full_document);
    REGISTER_TEST(load_options, edit_delta_reports_fixed_ids_and_reused_chunks);
    REGISTER_TEST(load_options, save_layout_rejection_preserves_destination);
    REGISTER_TEST(load_options, metadata_profile_stops_after_header_and_rejects_mutation);
    REGISTER_TEST(load_options, partial_profile_rejects_non_empty_document);
    REGISTER_TEST(load_options, partial_profile_rejects_non_object_document_state);
    REGISTER_TEST(load_options, phased_partial_profile_rejects_non_empty_document);
    REGISTER_TEST(load_options, phased_partial_profile_rejects_non_object_document_state);
    REGISTER_TEST(load_options, two_phase_serializer_rejects_partial_document);
    REGISTER_TEST(load_options, changed_object_save_preserves_unlisted_chunks);
    REGISTER_TEST(load_options, header_only_profile_stops_after_header);
    REGISTER_TEST(load_options, full_profile_is_default);
    REGISTER_TEST(load_options, objects_profile_builds_the_table_and_parses_states_on_request);
    REGISTER_TEST(load_options, diagnostics_lifecycle_is_caller_owned);
    REGISTER_TEST(load_options, diagnostics_capture_current_chunk_section);
    REGISTER_TEST(load_options, manager_data_views_only_read_the_document);
    REGISTER_TEST(load_options, discarded_chunks_keep_states_and_refuse_saves);
    REGISTER_TEST(load_options, failing_document_allocator_fails_the_load);
    REGISTER_TEST(load_options, document_allocator_holds_loaded_objects);
    REGISTER_TEST(load_options, phased_header_parse_preserves_format_errors);
    REGISTER_TEST(load_options, phased_header1_classifies_payload_failures);
    REGISTER_TEST(load_options, section_extents_are_checked_before_header_publication);
    REGISTER_TEST(load_options, section_preflight_preserves_the_cursor_and_streaming_support);
    REGISTER_TEST(load_options, load_file_preserves_header_errors);
    REGISTER_TEST(load_options, phased_data_classifies_payload_failures);
    REGISTER_TEST(load_options, included_file_failure_does_not_publish_prefix);
    REGISTER_TEST(load_options, included_file_loading_stops_at_header_count);
    REGISTER_TEST(load_options, included_lengths_remain_signed_when_limits_are_raised);
    REGISTER_TEST(load_options, limits_refuse_files_that_exceed_them);
    REGISTER_TEST(load_options, save_lists_the_plugin_of_a_manager_that_saves_data);
TEST_MAIN_END()


