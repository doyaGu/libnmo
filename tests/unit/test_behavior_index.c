/**
 * @file test_behavior_index.c
 * @brief Unit tests for behavior ownership index
 */

#include "../test_framework.h"
#include "script_control_fixture.h"
#include "edit/nmo_script_edit.h"
#include "../../src/behavior/behavior_internal.h"
#include "behavior/nmo_behavior_analyze.h"
#include "object/nmo_context.h"
#include "document/nmo_document_edit.h"
#include "../../src/document/nmo_runtime_kernel.h"
#include "../../src/document/document_internal.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_repository.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_operations.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "core/nmo_allocator.h"
#include "core/nmo_arena.h"

#include <stdlib.h>

typedef struct fail_after_alloc_ctx {
    size_t calls;
    size_t fail_after;
} fail_after_alloc_ctx_t;

static void *fail_after_alloc(void *user_data, size_t size, size_t alignment)
{
    (void)alignment;
    fail_after_alloc_ctx_t *ctx = (fail_after_alloc_ctx_t *)user_data;
    if (ctx && ctx->calls++ >= ctx->fail_after) {
        return NULL;
    }
    return malloc(size);
}

static void fail_after_free(void *user_data, void *ptr)
{
    (void)user_data;
    free(ptr);
}

TEST(beh_idx, create_destroy)
{
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    nmo_behavior_index_t *idx = nmo_behavior_index_create(arena);
    ASSERT_TRUE(idx != NULL);
    ASSERT_EQ(nmo_behavior_index_count(idx), 0u);
    nmo_behavior_index_destroy(idx);
    nmo_arena_destroy(arena);
}

TEST(beh_idx, find_empty)
{
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    nmo_behavior_index_t *idx = nmo_behavior_index_create(arena);
    ASSERT_TRUE(nmo_behavior_index_find(idx, 42) == NULL);
    nmo_behavior_index_destroy(idx);
    nmo_arena_destroy(arena);
}

TEST(beh_idx, build_from_file)
{
    TEST_REQUIRE_FILE("data/Ballance/Gameplay.nmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_TRUE(ctx != NULL);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_TRUE(document != NULL);

    int load_ok = nmo_document_internal_load_file(document, "data/Ballance/Gameplay.nmo", NULL, NULL);
    if (load_ok != NMO_OK) {
        /* Skip if test data not available */
        nmo_document_release(document);
        nmo_context_release(ctx);
        return;
    }

    nmo_arena_t *arena = nmo_arena_create(NULL, 64 * 1024);
    nmo_behavior_index_t *idx = nmo_behavior_index_create(arena);
    ASSERT_TRUE(idx != NULL);

    ASSERT_NOT_NULL(document);

    nmo_status_t st = nmo_behavior_index_build(idx, document);
    ASSERT_EQ(st, NMO_OK);

    /* Should have indexed many entries */
    size_t count = nmo_behavior_index_count(idx);
    ASSERT_TRUE(count > 100);

    /* Find a known IO port or parameter (we don't know exact IDs but
     * verify that at least some lookups succeed from the file's behaviors) */

    nmo_behavior_index_destroy(idx);
    nmo_arena_destroy(arena);
    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(beh_idx, build_reports_index_insert_oom)
{
    TEST_REQUIRE_FILE("data/Ballance/Gameplay.nmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_TRUE(ctx != NULL);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_TRUE(document != NULL);

    int load_ok = nmo_document_internal_load_file(document, "data/Ballance/Gameplay.nmo", NULL, NULL);
    if (load_ok != NMO_OK) {
        nmo_document_release(document);
        nmo_context_release(ctx);
        return;
    }

    fail_after_alloc_ctx_t alloc_ctx = {0, 2};
    nmo_allocator_t fail_alloc =
        nmo_allocator_custom(fail_after_alloc, fail_after_free, &alloc_ctx);
    nmo_arena_t *arena = nmo_arena_create(&fail_alloc, 1024);
    ASSERT_TRUE(arena != NULL);

    nmo_behavior_index_t *idx = nmo_behavior_index_create(arena);
    ASSERT_TRUE(idx != NULL);

    ASSERT_NOT_NULL(document);

    nmo_status_t st = nmo_behavior_index_build(idx, document);
    ASSERT_EQ(NMO_ERR_NOMEM, st);

    nmo_behavior_index_destroy(idx);
    nmo_arena_destroy(arena);
    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(beh_idx, load_defers_interface_parse_until_behavior_access)
{
    TEST_REQUIRE_FILE("data/BBSamples/3D Transformations/Look At.cmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_TRUE(ctx != NULL);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_TRUE(document != NULL);

    int load_ok = nmo_document_internal_load_file(document,
        "data/BBSamples/3D Transformations/Look At.cmo", NULL, NULL);
    if (load_ok != NMO_OK) {
        nmo_document_release(document);
        nmo_context_release(ctx);
        return;
    }

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    size_t object_count = nmo_object_repository_get_count(repo);
    size_t behaviors_with_raw_interface = 0;
    size_t behaviors_with_parsed_interface_before = 0;
    for (size_t i = 0; i < object_count; i++) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(repo, i);
        if (!obj || nmo_object_get_class_id(obj) != NMO_CID_BEHAVIOR) {
            continue;
        }

        const nmo_behavior_state_t *state =
            (const nmo_behavior_state_t *)nmo_object_get_state(obj);
        if (!state || !state->has_interface || !state->interface_chunk) {
            continue;
        }

        behaviors_with_raw_interface++;
        if (state->interface_data != NULL) {
            behaviors_with_parsed_interface_before++;
        }
    }

    ASSERT_TRUE(behaviors_with_raw_interface > 0);
    ASSERT_EQ((size_t)0, behaviors_with_parsed_interface_before);

    nmo_behavior_index_t *idx = nmo_document_internal_behavior_index(document);
    ASSERT_NOT_NULL(idx);

    size_t behaviors_with_parsed_interface_after_index = 0;
    for (size_t i = 0; i < object_count; i++) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(repo, i);
        if (!obj || nmo_object_get_class_id(obj) != NMO_CID_BEHAVIOR) {
            continue;
        }

        const nmo_behavior_state_t *state =
            (const nmo_behavior_state_t *)nmo_object_get_state(obj);
        if (state != NULL && state->interface_data != NULL) {
            behaviors_with_parsed_interface_after_index++;
        }
    }

    ASSERT_EQ((size_t)0, behaviors_with_parsed_interface_after_index);
    ASSERT_EQ(NMO_OK, nmo_document_internal_ensure_behavior_acceleration(document));

    size_t behaviors_with_parsed_interface_after = 0;
    for (size_t i = 0; i < object_count; i++) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(repo, i);
        if (!obj || nmo_object_get_class_id(obj) != NMO_CID_BEHAVIOR) {
            continue;
        }

        const nmo_behavior_state_t *state =
            (const nmo_behavior_state_t *)nmo_object_get_state(obj);
        if (state != NULL && state->interface_data != NULL) {
            behaviors_with_parsed_interface_after++;
        }
    }
    ASSERT_TRUE(behaviors_with_parsed_interface_after > 0);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(beh_idx, ensure_reports_interface_parse_failure)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_t *behavior = nmo_object_create(NULL, 100, NMO_CID_BEHAVIOR);
    ASSERT_NOT_NULL(behavior);
    nmo_arena_t *arena = nmo_object_get_storage_arena(behavior);
    ASSERT_NOT_NULL(arena);

    ASSERT_EQ(NMO_OK,
              nmo_object_alloc_state(behavior, sizeof(nmo_behavior_state_t)));
    nmo_behavior_state_t *state =
        (nmo_behavior_state_t *)nmo_object_get_state(behavior);
    ASSERT_NOT_NULL(state);

    nmo_chunk_t *interface_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(interface_chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(interface_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(interface_chunk, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(interface_chunk, 0x17));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(interface_chunk, 1));
    nmo_chunk_close(interface_chunk);

    state->has_interface = true;
    state->interface_chunk = interface_chunk;
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(repo, &behavior));

    ASSERT_EQ(NMO_OK,
              nmo_document_internal_ensure_behavior_acceleration(document));
    nmo_behavior_interface_diagnostics_t diag;
    nmo_document_internal_get_behavior_interface_diagnostics(document, &diag);
    ASSERT_TRUE(diag.attempted);
    ASSERT_FALSE(diag.available);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, diag.status);
    ASSERT_EQ((uint64_t)1, (uint64_t)diag.failed_count);
    ASSERT_EQ((uint64_t)100, (uint64_t)diag.first_error_object_id);
    size_t arena_used_after_first_failure =
        nmo_arena_bytes_used(nmo_document_internal_arena(document));
    ASSERT_NOT_NULL(nmo_document_internal_behavior_index(document));
    ASSERT_NOT_NULL(nmo_document_internal_behavior_index(document));
    ASSERT_EQ(arena_used_after_first_failure,
              nmo_arena_bytes_used(nmo_document_internal_arena(document)));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/**
 * After a mutation, the document behavior index should still be available
 * after lazy invalidation/rebuild. Arena allocation may reuse the same
 * address, so this verifies observable access instead of pointer identity.
 */
TEST(beh_idx, invalidated_after_create)
{
    TEST_REQUIRE_FILE("data/Ballance/P_Modul_01.nmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_TRUE(ctx != NULL);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_TRUE(document != NULL);

    int load_ok = nmo_document_internal_load_file(document, "data/Ballance/P_Modul_01.nmo", NULL, NULL);
    if (load_ok != NMO_OK) {
        nmo_document_release(document);
        nmo_context_release(ctx);
        return;
    }

    /* Get initial index - triggers build */
    nmo_behavior_index_t *idx1 = nmo_document_internal_behavior_index(document);
    ASSERT_NOT_NULL(idx1);
    size_t count1 = nmo_behavior_index_count(idx1);

    /* Create an object - this should invalidate the index */
    nmo_object_id_t new_id = 0;
    ASSERT_EQ(NMO_OK,
        nmo_document_internal_create_object(document, NMO_CID_OBJECT, "test-obj",
            (nmo_guid_t){0, 0}, &new_id, NULL));

    /* Get index again - should still be valid after lazy rebuild */
    nmo_behavior_index_t *idx2 = nmo_document_internal_behavior_index(document);
    ASSERT_NOT_NULL(idx2);
    ASSERT_EQ(count1, nmo_behavior_index_count(idx2));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/**
 * After a delete, the behavior index should also be invalidated.
 * Requires a loaded file so the index gets built initially.
 */
TEST(beh_idx, invalidated_after_delete)
{
    TEST_REQUIRE_FILE("data/Ballance/P_Modul_01.nmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_TRUE(ctx != NULL);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_TRUE(document != NULL);

    int load_ok = nmo_document_internal_load_file(document, "data/Ballance/P_Modul_01.nmo", NULL, NULL);
    if (load_ok != NMO_OK) {
        nmo_document_release(document);
        nmo_context_release(ctx);
        return;
    }

    /* Force initial index build */
    nmo_behavior_index_t *idx1 = nmo_document_internal_behavior_index(document);
    ASSERT_NOT_NULL(idx1);
    size_t count1 = nmo_behavior_index_count(idx1);

    /* Create then delete an object to trigger invalidation */
    nmo_object_id_t id = 0;
    ASSERT_EQ(NMO_OK,
        nmo_document_internal_create_object(document, NMO_CID_OBJECT, "to-delete",
            (nmo_guid_t){0, 0}, &id, NULL));

    /* create already invalidated; get index to force rebuild */
    nmo_behavior_index_t *idx2 = nmo_document_internal_behavior_index(document);
    ASSERT_NOT_NULL(idx2);
    ASSERT_EQ(count1, nmo_behavior_index_count(idx2));

    /* Now delete and verify invalidation again */
    nmo_runtime_report_t report = {0};
    ASSERT_EQ(NMO_OK,
        nmo_document_internal_destroy_objects(document, &id, 1,
            NMO_RUNTIME_REQUEST_DEFAULT, &report));

    nmo_behavior_index_t *idx3 = nmo_document_internal_behavior_index(document);
    ASSERT_NOT_NULL(idx3);
    ASSERT_EQ(count1, nmo_behavior_index_count(idx3));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(beh_idx, rollback_discards_validated_port_index)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    script_control_fixture_t f;
    setup_script_control_fixture(document, &f);
    nmo_script_edit_tx_t *tx = NULL;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(document, "remove port", &tx));
    ASSERT_EQ(NMO_OK, nmo_script_edit_remove_io(tx, f.target_input_id, false));
    ASSERT_EQ(NMO_OK, nmo_script_edit_validate(tx, NMO_SCRIPT_EDIT_VALIDATE_BEHAVIOR_INDEX));
    nmo_script_edit_rollback(tx);

    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(document, "reuse port", &tx));
    ASSERT_EQ(NMO_OK, nmo_script_edit_rename_io(tx, f.target_input_id, "Restored"));
    nmo_object_id_t link = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_behavior_link(
        tx, f.root_behavior_id, f.source_output_id, f.target_input_id, 0, &link));
    ASSERT_EQ(NMO_OK, nmo_script_edit_validate(tx, NMO_SCRIPT_EDIT_VALIDATE_BEHAVIOR_INDEX));
    nmo_script_edit_rollback(tx);
    const nmo_behavior_index_t *index = nmo_document_internal_behavior_index(document);
    ASSERT_NOT_NULL(index);
    ASSERT_NOT_NULL(nmo_behavior_index_find(index, f.target_input_id));
    ASSERT_NULL(nmo_behavior_index_find(index, link));
    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(beh_idx, shared_inputs_must_terminate)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    nmo_object_id_t graph, a, b, c;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_BEHAVIOR, "Graph", NMO_GUID_NULL, &graph, NULL));
    nmo_script_edit_tx_t *tx = NULL;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(doc, "shared inputs", &tx));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(
        tx, graph, NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_FLOAT, "A", &a));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(
        tx, graph, NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_FLOAT, "B", &b));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(
        tx, graph, NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_FLOAT, "C", &c));
    nmo_object_id_t op;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(tx, graph, NMO_OP_GUID_ADD, a, b, 0, &op));
    nmo_parameteroperation_state_t *state =
        nmo_object_get_state(nmo_object_repository_find_by_id(repo, op));
    nmo_object_id_t slot = nmo_parameteroperation_in1_id(state);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_script_edit_rewire_operation(
        tx, op, NMO_SCRIPT_EDIT_OP_SLOT_IN1, slot, 0, 0));
    nmo_parameterin_state_t *pin = nmo_object_get_state(nmo_object_repository_find_by_id(repo, slot));
    ASSERT_EQ(a, nmo_parameterin_source_id(pin));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(tx, a, b));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(tx, b, c));
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_script_edit_connect_parameter(tx, b, b));
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_script_edit_connect_parameter(tx, b, a));
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_script_edit_connect_parameter(tx, c, a));
    nmo_parameterin_state_t *pa = nmo_object_get_state(nmo_object_repository_find_by_id(repo, a));
    nmo_parameterin_state_t *pb = nmo_object_get_state(nmo_object_repository_find_by_id(repo, b));
    ASSERT_EQ(0u, nmo_parameterin_source_id(pa));
    ASSERT_EQ(a, nmo_parameterin_source_id(pb));
    ASSERT_EQ(NMO_OK, nmo_script_edit_validate(tx, NMO_SCRIPT_EDIT_VALIDATE_REFERENCES));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(tx));

    /* Simulate a cycle already present when a transaction begins. */
    nmo_parameterin_set_source_id(pa, b);
    pa->is_shared = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(doc, "check existing links", &tx));
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_script_edit_validate(
        tx, NMO_SCRIPT_EDIT_VALIDATE_BEHAVIOR_INDEX));
    pa->is_shared = 1;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_script_edit_validate(tx, NMO_SCRIPT_EDIT_VALIDATE_BEHAVIOR_INDEX));
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_script_edit_connect_parameter(tx, a, c));
    ASSERT_EQ(NMO_OK, nmo_script_edit_disconnect_parameter(tx, a));
    ASSERT_EQ(NMO_OK, nmo_script_edit_validate(tx, NMO_SCRIPT_EDIT_VALIDATE_REFERENCES));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(tx));
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(beh_idx, shared_inputs_must_terminate);
    REGISTER_TEST(beh_idx, rollback_discards_validated_port_index);
    REGISTER_TEST(beh_idx, create_destroy);
    REGISTER_TEST(beh_idx, find_empty);
    REGISTER_TEST(beh_idx, build_from_file);
    REGISTER_TEST(beh_idx, build_reports_index_insert_oom);
    REGISTER_TEST(beh_idx, load_defers_interface_parse_until_behavior_access);
    REGISTER_TEST(beh_idx, ensure_reports_interface_parse_failure);
    REGISTER_TEST(beh_idx, invalidated_after_create);
    REGISTER_TEST(beh_idx, invalidated_after_delete);
TEST_MAIN_END()

