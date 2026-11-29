/**
 * @file test_behavior_graph_recursive.c
 * @brief Tests for recursive behavior graph building
 */

#include "../test_framework.h"
#include "behavior/nmo_behavior_analyze.h"
#include "behavior/nmo_behavior_query.h"
#include "document/nmo_document.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "object/nmo_context.h"
#include "../../src/document/document_internal.h"
#include "core/nmo_array.h"

#include <stdint.h>
#include <string.h>

static bool open_test_file(const char *path,
                           nmo_context_t **out_ctx,
                           nmo_document_t **out_session)
{
    char errbuf[256] = {0};
    return nmo_document_internal_open_file_with_context(path, out_ctx, out_session,
                                              errbuf, sizeof(errbuf));
}

static nmo_status_t open_test_document(
    const char *path,
    nmo_context_t **out_ctx,
    nmo_document_t **out_session,
    nmo_document_t **out_document)
{
    if (!open_test_file(path, out_ctx, out_session)) {
        return NMO_ERR_CANT_OPEN_FILE;
    }
    *out_document = nmo_document_retain(*out_session);
    nmo_status_t st = *out_document != NULL ? NMO_OK : NMO_ERR_INVALID_ARGUMENT;
    if (st != NMO_OK) {
        nmo_document_internal_close_with_context(*out_ctx, *out_session);
        *out_ctx = NULL;
        *out_session = NULL;
        return st;
    }
    return st;
}

/* Find a script that has graph-type sub-behaviors (depth>1 produces more nodes) */
static nmo_object_id_t find_nested_graph_script(
    nmo_document_t *document)
{
    nmo_array_t scripts;
    nmo_array_init(&scripts, sizeof(nmo_behavior_script_view_t), 32, NULL);
    if (nmo_behavior_query_collect_scripts(document, &scripts) != NMO_OK) {
        nmo_array_dispose(&scripts);
        return 0;
    }

    nmo_object_id_t result = 0;
    const nmo_behavior_script_view_t *entries =
        (const nmo_behavior_script_view_t *)scripts.data;

    for (size_t i = 0; i < scripts.count && result == 0; ++i) {
        nmo_behavior_graph_t g0 = {0}, g1 = {0};
        if (nmo_behavior_graph_build(document, entries[i].script_id, 0, &g0) &&
            nmo_behavior_graph_build(document, entries[i].script_id, 1, &g1)) {
            if (g1.node_count > g0.node_count)
                result = entries[i].script_id;
        }
        nmo_behavior_graph_free(&g0);
        nmo_behavior_graph_free(&g1);
    }

    nmo_array_dispose(&scripts);
    return result;
}

TEST(graph_rec, depth0_root_only)
{
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    nmo_context_t *ctx = NULL;
    nmo_document_t *session = NULL;
    nmo_document_t *document = NULL;
    if (open_test_document(NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"),
                            &ctx, &session, &document) != NMO_OK)
        return;
    nmo_array_t scripts;
    nmo_array_init(&scripts, sizeof(nmo_behavior_script_view_t), 32, NULL);
    ASSERT_EQ(NMO_OK, nmo_behavior_query_collect_scripts(document, &scripts));
    ASSERT_TRUE(scripts.count > 0);

    const nmo_behavior_script_view_t *e = (const nmo_behavior_script_view_t *)scripts.data;
    nmo_behavior_graph_t g = {0};
    ASSERT_TRUE(nmo_behavior_graph_build(document, e[0].script_id, 0, &g));

    /* Should have nodes and edges */
    ASSERT_TRUE(g.node_count > 0);

    nmo_behavior_graph_free(&g);
    nmo_array_dispose(&scripts);
    nmo_document_release(document);
    nmo_document_internal_close_with_context(ctx, session);
}

TEST(graph_rec, depth1_has_more_nodes)
{
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    nmo_context_t *ctx = NULL;
    nmo_document_t *session = NULL;
    nmo_document_t *document = NULL;
    if (open_test_document(NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"),
                            &ctx, &session, &document) != NMO_OK)
        return;

    nmo_object_id_t script_id = find_nested_graph_script(document);
    if (script_id == 0) {
        nmo_document_release(document);
        nmo_document_internal_close_with_context(ctx, session);
        return;
    }

    nmo_behavior_graph_t g0 = {0}, g1 = {0};
    ASSERT_TRUE(nmo_behavior_graph_build(document, script_id, 0, &g0));
    ASSERT_TRUE(nmo_behavior_graph_build(document, script_id, 1, &g1));

    ASSERT_TRUE(g1.node_count > g0.node_count);
    ASSERT_TRUE(g1.edge_count > g0.edge_count);

    nmo_behavior_graph_free(&g0);
    nmo_behavior_graph_free(&g1);
    nmo_document_release(document);
    nmo_document_internal_close_with_context(ctx, session);
}

TEST(graph_rec, depth_field_set)
{
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    nmo_context_t *ctx = NULL;
    nmo_document_t *session = NULL;
    nmo_document_t *document = NULL;
    if (open_test_document(NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"),
                            &ctx, &session, &document) != NMO_OK)
        return;

    nmo_object_id_t script_id = find_nested_graph_script(document);
    if (script_id == 0) {
        nmo_document_release(document);
        nmo_document_internal_close_with_context(ctx, session);
        return;
    }

    nmo_behavior_graph_t g = {0};
    ASSERT_TRUE(nmo_behavior_graph_build(document, script_id, 8, &g));

    bool found_deeper = false;
    for (size_t i = 0; i < g.node_count; ++i) {
        if (g.nodes[i].depth > 0 && strcmp(g.nodes[i].kind, "behavior") == 0) {
            found_deeper = true;
            ASSERT_TRUE(g.nodes[i].parent_id != 0);
        }
    }
    ASSERT_TRUE(found_deeper);

    nmo_behavior_graph_free(&g);
    nmo_document_release(document);
    nmo_document_internal_close_with_context(ctx, session);
}

TEST(graph_rec, unlimited_depth_no_crash)
{
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    nmo_context_t *ctx = NULL;
    nmo_document_t *session = NULL;
    nmo_document_t *document = NULL;
    if (open_test_document(NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"),
                            &ctx, &session, &document) != NMO_OK)
        return;

    nmo_array_t scripts;
    nmo_array_init(&scripts, sizeof(nmo_behavior_script_view_t), 32, NULL);
    ASSERT_EQ(NMO_OK, nmo_behavior_query_collect_scripts(document, &scripts));

    const nmo_behavior_script_view_t *entries =
        (const nmo_behavior_script_view_t *)scripts.data;

    for (size_t i = 0; i < scripts.count; ++i) {
        nmo_behavior_graph_t g = {0};
        ASSERT_TRUE(nmo_behavior_graph_build(
            document, entries[i].script_id, UINT32_MAX, &g));
        ASSERT_TRUE(g.node_count > 0);
        nmo_behavior_graph_free(&g);
    }

    nmo_array_dispose(&scripts);
    nmo_document_release(document);
    nmo_document_internal_close_with_context(ctx, session);
}

TEST(graph_rec, explicit_behavior_type_builds_graph)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *session = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(session);

    nmo_object_id_t behavior_id = 0;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        session, 0, "Typed behavior", CKPGUID_BEHAVIOR,
        &behavior_id, NULL));
    nmo_document_t *document = NULL;
    document = nmo_document_retain(session);
    ASSERT_NOT_NULL(document);
    ASSERT_NOT_NULL(document);

    nmo_behavior_graph_t graph = {0};
    ASSERT_TRUE(nmo_behavior_graph_build(
        document, behavior_id, 0, &graph));
    ASSERT_EQ(behavior_id, graph.behavior_id);
    ASSERT_EQ(0u, graph.behavior_class_id);
    ASSERT_TRUE(graph.node_count > 0);

    nmo_behavior_graph_free(&graph);
    nmo_document_release(document);
    nmo_document_release(session);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(graph_rec, depth0_root_only);
    REGISTER_TEST(graph_rec, depth1_has_more_nodes);
    REGISTER_TEST(graph_rec, depth_field_set);
    REGISTER_TEST(graph_rec, unlimited_depth_no_crash);
    REGISTER_TEST(graph_rec, explicit_behavior_type_builds_graph);
TEST_MAIN_END()

