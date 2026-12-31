#include "test_framework.h"

#include "document/nmo_document.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_save.h"
#include "object/nmo_object_query.h"
#include "object/nmo_context.h"
#include "../../src/document/document_internal.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_entity_edit.h"
#include "edit/nmo_behavior_edit.h"
#include "behavior/nmo_behavior_analyze.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_object_guids.h"
#include "object/nmo_object_enum_guids.h"
#include "object/nmo_manager_guids.h"
#include "object/nmo_object_index.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_ref_graph.h"
#include "object/builtin/nmo_object_schemas.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_behaviorlink_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "format/nmo_interface_chunk.h"
#include "format/nmo_data.h"
#include "document/nmo_document_file_state.h"
#include "document/nmo_document_objects.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_object.h"
#include "core/nmo_array.h"
#include "core/nmo_arena.h"
#include "core/nmo_color.h"
#include "core/nmo_math.h"
#include "type/nmo_type_system.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_guids.h"
#include "../../src/behavior/behavior_internal.h"

#include <string.h>

static int ref_graph_edge_count(nmo_document_t *document)
{
    nmo_ref_graph_t *graph = nmo_document_internal_ref_graph(document);
    if (graph == NULL) {
        return -1;
    }
    nmo_ref_graph_stats_t stats = {0};
    nmo_ref_graph_get_stats(graph, &stats);
    return (int)stats.total_edges;
}

static int behavior_has_link(nmo_object_t *behavior_obj, nmo_object_id_t link_id)
{
    if (behavior_obj == NULL) {
        return 0;
    }
    nmo_behavior_state_t *state = (nmo_behavior_state_t *)nmo_object_get_state(behavior_obj);
    if (state == NULL) {
        return 0;
    }
    size_t idx = 0;
    return nmo_behavior_ref_array_find(&state->sub_behavior_links, link_id, &idx) != 0;
}

static void create_object_or_fail(
    nmo_document_t *document,
    nmo_class_id_t class_id,
    const char *name,
    nmo_object_id_t *out_id)
{
    ASSERT_EQ(NMO_OK,
              nmo_document_internal_create_object(
                  document, class_id, name, (nmo_guid_t){0, 0}, out_id, NULL));
    ASSERT_TRUE(*out_id != 0);
}

static nmo_object_t *find_object_by_name_or_null(
    nmo_document_t *document,
    const char *name)
{
    nmo_object_t *object = NULL;
    nmo_status_t result = nmo_object_query_resolve_one(
        document,
        &(nmo_object_selector_t){.name = name},
        &object,
        NULL);
    return result == NMO_OK ? object : NULL;
}

typedef struct document_edit_scope {
    nmo_document_t *document;
    nmo_document_edit_t *edit;
} document_edit_scope_t;

static void document_edit_scope_destroy(document_edit_scope_t *scope)
{
    if (scope == NULL) {
        return;
    }
    if (scope->document != NULL) {
        nmo_document_release(scope->document);
    }
    memset(scope, 0, sizeof(*scope));
}

static nmo_status_t begin_edit_scope(
    nmo_context_t *ctx,
    nmo_document_t *document,
    const char *label,
    document_edit_scope_t *scope,
    nmo_document_edit_t **out_edit)
{
    nmo_status_t rc = NMO_OK;

    if (ctx == NULL || document == NULL || scope == NULL || out_edit == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_edit = NULL;
    memset(scope, 0, sizeof(*scope));

    scope->document = nmo_document_retain(document);
    rc = scope->document != NULL ? NMO_OK : NMO_ERR_INVALID_ARGUMENT;
    if (rc != NMO_OK) {
        document_edit_scope_destroy(scope);
        return rc;
    }
    rc = nmo_document_edit_begin(scope->document, label, &scope->edit);
    if (rc != NMO_OK) {
        document_edit_scope_destroy(scope);
        return rc;
    }

    *out_edit = scope->edit;
    return NMO_OK;
}

static void rollback_document_edit_scope(document_edit_scope_t *scope)
{
    if (scope == NULL) {
        return;
    }
    if (scope->edit != NULL) {
        nmo_document_edit_rollback(scope->edit);
        scope->edit = NULL;
    }
    document_edit_scope_destroy(scope);
}

static nmo_status_t commit_document_edit_scope(document_edit_scope_t *scope)
{
    nmo_status_t rc = NMO_OK;

    if (scope == NULL || scope->edit == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    rc = nmo_document_edit_commit(scope->edit);
    scope->edit = NULL;
    document_edit_scope_destroy(scope);
    return rc;
}

static int g_behaviorlink_post_delete_called = 0;

static void behaviorlink_post_delete_probe(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)instance;
    (void)type;
    (void)context;
    g_behaviorlink_post_delete_called++;
}

TEST(document_edit, begin_commit_roundtrip) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    ASSERT_NOT_NULL(document);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(document, "document edit", &edit));
    ASSERT_NOT_NULL(edit);
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/* A rollback is cleanup after a failure; the failure's error outlives it. */
TEST(document_edit, rollback_keeps_the_last_error) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(document, "failing edit", &edit));
    nmo_object_id_t id = 0;
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit,
        &(nmo_object_create_desc_t){.class_id = NMO_CID_MESH, .name = "Mesh"}, &id));
    NMO_SET_LAST_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "the cause");
    nmo_document_edit_rollback(edit);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_last_error_code());
    ASSERT_STR_EQ("the cause", nmo_last_error_message());

    nmo_last_error_clear();
    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, save_never_publishes_a_partly_applied_edit)
{
    const char *path = NMO_TEST_SCRATCH_FILE("document-edit-publish.nmo");
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(doc);
    nmo_document_edit_t *edit = NULL;
    nmo_object_id_t a = 0, b = 0;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "initial", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit,
        &(nmo_object_create_desc_t){.class_id = NMO_CID_MESH, .name = "A"}, &a));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit,
        &(nmo_object_create_desc_t){.class_id = NMO_CID_MESH, .name = "B"}, &b));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, path, NULL));

    for (int commit = 0; commit <= 1; ++commit) {
        ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "rename and delete", &edit));
        ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, a, "new-A"));
        ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, &b, 1, 0, NULL));
        ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_document_save_file(doc, path, NULL));
        if (commit) {
            ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
            ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, path, NULL));
        } else {
            nmo_document_edit_rollback(edit);
            ASSERT_STR_EQ("A", nmo_document_object_name(doc, a));
        }
        nmo_document_t *saved = NULL;
        ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, path, NULL, &saved));
        ASSERT_EQ(commit ? 1u : 2u, nmo_document_object_count(saved));
        ASSERT_STR_EQ(commit ? "new-A" : "A", nmo_document_object_name(saved, a));
        if (!commit) ASSERT_STR_EQ("B", nmo_document_object_name(saved, b));
        nmo_document_release(saved);
    }
    remove(path);
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

TEST(document_edit, set_reference_field_commit_invalidates_ref_graph) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t parent_id = 0;
    nmo_object_id_t child_id = 0;
    create_object_or_fail(document, NMO_CID_3DENTITY, "parent", &parent_id);
    create_object_or_fail(document, NMO_CID_3DENTITY, "child", &child_id);

    int before_edges = ref_graph_edge_count(document);

    char parent_text[32];
    snprintf(parent_text, sizeof(parent_text), "%u", parent_id);
    nmo_object_field_edit_t field = {"parent", parent_text};
    nmo_object_field_edit_result_t result = {0};
    document_edit_scope_t edit_scope = {0};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "set parent", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_fields(edit, child_id, &field, 1, &result));
    ASSERT_EQ(1u, result.applied);
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&edit_scope));

    nmo_object_t *child_obj = nmo_object_repository_find_by_id(repo, child_id);
    ASSERT_NOT_NULL(child_obj);
    nmo_3dentity_state_t *child_state =
        (nmo_3dentity_state_t *)nmo_object_get_state(child_obj);
    ASSERT_NOT_NULL(child_state);
    ASSERT_EQ(parent_id, nmo_ref_runtime_id(&child_state->parent));
    ASSERT_TRUE(ref_graph_edge_count(document) > before_edges);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, set_reference_field_rollback_restores_without_invalidating_cache) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t parent_id = 0;
    nmo_object_id_t child_id = 0;
    create_object_or_fail(document, NMO_CID_3DENTITY, "parent", &parent_id);
    create_object_or_fail(document, NMO_CID_3DENTITY, "child", &child_id);

    nmo_ref_graph_t *before_graph = nmo_document_internal_ref_graph(document);
    ASSERT_NOT_NULL(before_graph);

    char parent_text[32];
    snprintf(parent_text, sizeof(parent_text), "%u", parent_id);
    nmo_object_field_edit_t field = {"parent", parent_text};
    document_edit_scope_t edit_scope = {0};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "set parent rollback", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_fields(edit, child_id, &field, 1, NULL));
    rollback_document_edit_scope(&edit_scope);

    nmo_object_t *child_obj = nmo_object_repository_find_by_id(repo, child_id);
    ASSERT_NOT_NULL(child_obj);
    nmo_3dentity_state_t *child_state =
        (nmo_3dentity_state_t *)nmo_object_get_state(child_obj);
    ASSERT_NOT_NULL(child_state);
    ASSERT_EQ(NMO_REF_NONE, child_state->parent.state);
    ASSERT_TRUE(before_graph == nmo_document_internal_ref_graph(document));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, add_behavior_link_rollback_removes_created_link) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t behavior_id = 0;
    nmo_object_id_t from_io_id = 0;
    nmo_object_id_t to_io_id = 0;
    create_object_or_fail(document, NMO_CID_BEHAVIOR, "graph", &behavior_id);
    create_object_or_fail(document, NMO_CID_BEHAVIORIO, "out", &from_io_id);
    create_object_or_fail(document, NMO_CID_BEHAVIORIO, "in", &to_io_id);

    nmo_ref_graph_t *before_graph = nmo_document_internal_ref_graph(document);
    ASSERT_NOT_NULL(before_graph);

    document_edit_scope_t edit_scope = {0};

    nmo_document_edit_t *edit = NULL;
    nmo_object_id_t link_id = 0;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "add link rollback", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK,
              nmo_behavior_edit_add_link(
                  edit, behavior_id, from_io_id, to_io_id, 1, &link_id));
    ASSERT_TRUE(link_id != 0);
    rollback_document_edit_scope(&edit_scope);

    nmo_object_t *behavior_obj = nmo_object_repository_find_by_id(repo, behavior_id);
    ASSERT_NOT_NULL(behavior_obj);
    ASSERT_FALSE(behavior_has_link(behavior_obj, link_id));
    ASSERT_NULL(nmo_object_repository_find_by_id(repo, link_id));
    ASSERT_TRUE(before_graph == nmo_document_internal_ref_graph(document));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, add_behavior_link_commit_invalidates_ref_graph) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t behavior_id = 0;
    nmo_object_id_t from_io_id = 0;
    nmo_object_id_t to_io_id = 0;
    create_object_or_fail(document, NMO_CID_BEHAVIOR, "graph", &behavior_id);
    create_object_or_fail(document, NMO_CID_BEHAVIORIO, "out", &from_io_id);
    create_object_or_fail(document, NMO_CID_BEHAVIORIO, "in", &to_io_id);

    int before_edges = ref_graph_edge_count(document);
    document_edit_scope_t edit_scope = {0};
    nmo_document_edit_t *edit = NULL;
    nmo_object_id_t link_id = 0;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "add link commit", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK,
              nmo_behavior_edit_add_link(
                  edit, behavior_id, from_io_id, to_io_id, 1, &link_id));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&edit_scope));

    nmo_object_t *behavior_obj = nmo_object_repository_find_by_id(repo, behavior_id);
    ASSERT_NOT_NULL(behavior_obj);
    ASSERT_TRUE(behavior_has_link(behavior_obj, link_id));
    ASSERT_TRUE(ref_graph_edge_count(document) > before_edges);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, remove_behavior_link_rollback_restores_parent_array) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t behavior_id = 0;
    nmo_object_id_t from_io_id = 0;
    nmo_object_id_t to_io_id = 0;
    create_object_or_fail(document, NMO_CID_BEHAVIOR, "graph", &behavior_id);
    create_object_or_fail(document, NMO_CID_BEHAVIORIO, "out", &from_io_id);
    create_object_or_fail(document, NMO_CID_BEHAVIORIO, "in", &to_io_id);

    document_edit_scope_t add_edit_scope = {0};

    nmo_document_edit_t *add_edit = NULL;
    nmo_object_id_t link_id = 0;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "add link", &add_edit_scope, &add_edit));
    ASSERT_EQ(NMO_OK,
              nmo_behavior_edit_add_link(
                  add_edit, behavior_id, from_io_id, to_io_id, 1, &link_id));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&add_edit_scope));

    document_edit_scope_t remove_edit_scope = {0};

    nmo_document_edit_t *remove_edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "remove link rollback", &remove_edit_scope, &remove_edit));
    ASSERT_EQ(NMO_OK,
              nmo_behavior_edit_remove_link(remove_edit, behavior_id, link_id));
    rollback_document_edit_scope(&remove_edit_scope);

    nmo_object_t *behavior_obj = nmo_object_repository_find_by_id(repo, behavior_id);
    ASSERT_NOT_NULL(behavior_obj);
    ASSERT_TRUE(behavior_has_link(behavior_obj, link_id));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, link_id));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, remove_behavior_link_commit_destroys_link) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t behavior_id = 0;
    nmo_object_id_t from_io_id = 0;
    nmo_object_id_t to_io_id = 0;
    create_object_or_fail(document, NMO_CID_BEHAVIOR, "graph", &behavior_id);
    create_object_or_fail(document, NMO_CID_BEHAVIORIO, "out", &from_io_id);
    create_object_or_fail(document, NMO_CID_BEHAVIORIO, "in", &to_io_id);

    document_edit_scope_t add_edit_scope = {0};

    nmo_document_edit_t *add_edit = NULL;
    nmo_object_id_t link_id = 0;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "add link", &add_edit_scope, &add_edit));
    ASSERT_EQ(NMO_OK,
              nmo_behavior_edit_add_link(
                  add_edit, behavior_id, from_io_id, to_io_id, 1, &link_id));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&add_edit_scope));

    document_edit_scope_t remove_edit_scope = {0};

    nmo_document_edit_t *remove_edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "remove link commit", &remove_edit_scope, &remove_edit));
    ASSERT_EQ(NMO_OK,
              nmo_behavior_edit_remove_link(remove_edit, behavior_id, link_id));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&remove_edit_scope));

    nmo_object_t *behavior_obj = nmo_object_repository_find_by_id(repo, behavior_id);
    ASSERT_NOT_NULL(behavior_obj);
    ASSERT_FALSE(behavior_has_link(behavior_obj, link_id));
    ASSERT_NULL(nmo_object_repository_find_by_id(repo, link_id));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, remove_behavior_link_commit_runs_delete_hooks) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_type_registry_t *registry = nmo_context_get_type_registry(ctx);
    ASSERT_NOT_NULL(registry);
    const nmo_type_descriptor_t *link_type =
        nmo_type_registry_find_by_class_id_inherited(registry, NMO_CID_BEHAVIORLINK);
    ASSERT_NOT_NULL(link_type);
    ASSERT_NOT_NULL(link_type->vtable);
    nmo_type_vtable_t *mutable_vtable = (nmo_type_vtable_t *)(void *)link_type->vtable;
    nmo_type_post_delete_fn old_post_delete = mutable_vtable->post_delete;
    mutable_vtable->post_delete = behaviorlink_post_delete_probe;
    g_behaviorlink_post_delete_called = 0;

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t behavior_id = 0;
    nmo_object_id_t from_io_id = 0;
    nmo_object_id_t to_io_id = 0;
    create_object_or_fail(document, NMO_CID_BEHAVIOR, "graph", &behavior_id);
    create_object_or_fail(document, NMO_CID_BEHAVIORIO, "out", &from_io_id);
    create_object_or_fail(document, NMO_CID_BEHAVIORIO, "in", &to_io_id);

    document_edit_scope_t add_edit_scope = {0};

    nmo_document_edit_t *add_edit = NULL;
    nmo_object_id_t link_id = 0;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "add link", &add_edit_scope, &add_edit));
    ASSERT_EQ(NMO_OK,
              nmo_behavior_edit_add_link(
                  add_edit, behavior_id, from_io_id, to_io_id, 1, &link_id));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&add_edit_scope));

    document_edit_scope_t remove_edit_scope = {0};

    nmo_document_edit_t *remove_edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "remove link hook", &remove_edit_scope, &remove_edit));
    ASSERT_EQ(NMO_OK,
              nmo_behavior_edit_remove_link(remove_edit, behavior_id, link_id));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&remove_edit_scope));

    mutable_vtable->post_delete = old_post_delete;
    ASSERT_EQ(1, g_behaviorlink_post_delete_called);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, mark_behavior_interface_requires_interface_data) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);
    nmo_arena_t *arena = nmo_document_internal_arena(document);
    ASSERT_NOT_NULL(arena);

    nmo_object_id_t behavior_id = 0;
    create_object_or_fail(document, NMO_CID_BEHAVIOR, "interface-owner", &behavior_id);
    nmo_object_t *behavior_obj = nmo_object_repository_find_by_id(repo, behavior_id);
    ASSERT_NOT_NULL(behavior_obj);
    nmo_behavior_state_t *state =
        (nmo_behavior_state_t *)nmo_object_get_state(behavior_obj);
    ASSERT_NOT_NULL(state);

    document_edit_scope_t missing_edit_scope = {0};

    nmo_document_edit_t *missing_edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "missing interface", &missing_edit_scope, &missing_edit));
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
              nmo_behavior_edit_mark_interface(missing_edit, behavior_id));
    rollback_document_edit_scope(&missing_edit_scope);

    state->interface_data = (nmo_interface_data_t *)nmo_arena_alloc(
        arena, sizeof(nmo_interface_data_t), _Alignof(nmo_interface_data_t));
    ASSERT_NOT_NULL(state->interface_data);
    memset(state->interface_data, 0, sizeof(nmo_interface_data_t));
    state->interface_data->script.behavior_id = behavior_id;

    document_edit_scope_t edit_scope = {0};

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "mark interface", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_behavior_edit_mark_interface(edit, behavior_id));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&edit_scope));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, rename_object_commit_rebuilds_name_index) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t object_id = 0;
    create_object_or_fail(document, NMO_CID_OBJECT, "old-name", &object_id);
    ASSERT_EQ(NMO_OK, nmo_document_internal_rebuild_indexes(document, NMO_INDEX_BUILD_ALL));
    ASSERT_NOT_NULL(find_object_by_name_or_null(document, "old-name"));

    document_edit_scope_t edit_scope = {0};

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "rename commit", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, object_id, "new-name"));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&edit_scope));

    ASSERT_NULL(find_object_by_name_or_null(document, "old-name"));
    nmo_object_t *renamed = find_object_by_name_or_null(document, "new-name");
    ASSERT_NOT_NULL(renamed);
    ASSERT_EQ(object_id, nmo_object_get_id(renamed));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, rename_object_rollback_restores_name_without_rebuilding_index) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t object_id = 0;
    create_object_or_fail(document, NMO_CID_OBJECT, "old-name", &object_id);
    ASSERT_EQ(NMO_OK, nmo_document_internal_rebuild_indexes(document, NMO_INDEX_BUILD_ALL));
    nmo_object_index_t *before_index = nmo_document_internal_object_index(document);
    ASSERT_NOT_NULL(before_index);

    document_edit_scope_t edit_scope = {0};

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "rename rollback", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, object_id, "new-name"));
    rollback_document_edit_scope(&edit_scope);

    ASSERT_TRUE(before_index == nmo_document_internal_object_index(document));
    nmo_object_t *restored = find_object_by_name_or_null(document, "old-name");
    ASSERT_NOT_NULL(restored);
    ASSERT_EQ(object_id, nmo_object_get_id(restored));
    ASSERT_NULL(find_object_by_name_or_null(document, "new-name"));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, parameter_edit_rollback_restores_buffer) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t param_id = 0;
    create_object_or_fail(document, NMO_CID_PARAMETER, "param", &param_id);
    nmo_object_t *param_obj = nmo_object_repository_find_by_id(repo, param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_INT;
    state->mode = CKPARAM_MODE_BUFFER;
    state->has_state = true;
    ASSERT_EQ(NMO_OK, nmo_array_alloc(&state->buffer_data, sizeof(uint8_t), sizeof(int32_t), NULL));
    int32_t initial = 7;
    memcpy(state->buffer_data.data, &initial, sizeof(initial));

    document_edit_scope_t edit_scope = {0};

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "parameter rollback", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_set_parameter_value(edit, param_id, "42"));
    rollback_document_edit_scope(&edit_scope);

    int32_t restored = 0;
    memcpy(&restored, state->buffer_data.data, sizeof(restored));
    ASSERT_EQ(7, restored);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, parameter_write_resizes_string_parameter_and_nul_terminates) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t param_id = 0;
    create_object_or_fail(document, NMO_CID_PARAMETER, "string-param", &param_id);
    nmo_object_t *param_obj = nmo_object_repository_find_by_id(repo, param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_STRING;
    state->mode = CKPARAM_MODE_BUFFER;
    state->has_state = true;
    ASSERT_EQ(NMO_OK, nmo_array_alloc(&state->buffer_data, sizeof(uint8_t), 4, NULL));
    memset(state->buffer_data.data, 0xCC, state->buffer_data.count);

    const char *text = "LONGER TEXT";

    document_edit_scope_t edit_scope = {0};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "string resize", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value_ex(edit, param_id, text, NULL));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&edit_scope));

    ASSERT_EQ(strlen(text) + 1u, state->buffer_data.count);
    ASSERT_EQ(0, memcmp(state->buffer_data.data, text, strlen(text)));
    ASSERT_EQ(0, ((const uint8_t *)state->buffer_data.data)[strlen(text)]);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, parameter_write_raw_bytes_requires_explicit_resize) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t param_id = 0;
    create_object_or_fail(document, NMO_CID_PARAMETER, "raw-param", &param_id);
    nmo_object_t *param_obj = nmo_object_repository_find_by_id(repo, param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_VOIDBUF;
    state->mode = CKPARAM_MODE_BUFFER;
    state->has_state = true;
    ASSERT_EQ(NMO_OK, nmo_array_alloc(&state->buffer_data, sizeof(uint8_t), 2, NULL));
    uint8_t initial[2] = {0xAA, 0xBB};
    memcpy(state->buffer_data.data, initial, sizeof(initial));

    uint8_t bytes[4] = {1, 2, 3, 4};
    nmo_parameter_write_options_t options = {0};

    document_edit_scope_t rejected_scope = {0};
    nmo_document_edit_t *rejected_edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "raw no resize", &rejected_scope, &rejected_edit));
    ASSERT_EQ(NMO_ERR_OUT_OF_BOUNDS,
              nmo_object_edit_set_parameter_bytes_ex(
                  rejected_edit, param_id, bytes, sizeof(bytes), &options));
    rollback_document_edit_scope(&rejected_scope);
    ASSERT_EQ(2u, state->buffer_data.count);
    ASSERT_EQ(0, memcmp(state->buffer_data.data, initial, sizeof(initial)));

    options.resize = true;
    document_edit_scope_t resized_scope = {0};
    nmo_document_edit_t *resized_edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "raw resize", &resized_scope, &resized_edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_bytes_ex(
                  resized_edit, param_id, bytes, sizeof(bytes), &options));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&resized_scope));
    ASSERT_EQ(sizeof(bytes), state->buffer_data.count);
    ASSERT_EQ(0, memcmp(state->buffer_data.data, bytes, sizeof(bytes)));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, parameter_write_resize_rollback_restores_buffer_size) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t param_id = 0;
    create_object_or_fail(document, NMO_CID_PARAMETER, "rollback-string", &param_id);
    nmo_object_t *param_obj = nmo_object_repository_find_by_id(repo, param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_STRING;
    state->mode = CKPARAM_MODE_BUFFER;
    state->has_state = true;
    ASSERT_EQ(NMO_OK, nmo_array_alloc(&state->buffer_data, sizeof(uint8_t), 4, NULL));
    memcpy(state->buffer_data.data, "old", 4);

    document_edit_scope_t edit_scope = {0};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "string resize rollback", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value_ex(
                  edit, param_id, "much longer text", NULL));
    rollback_document_edit_scope(&edit_scope);

    ASSERT_EQ(4u, state->buffer_data.count);
    ASSERT_EQ(0, memcmp(state->buffer_data.data, "old", 4));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, parameter_write_writes_object_refs_and_rejects_invalid_text) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t param_id = 0;
    nmo_object_id_t target_id = 0;
    create_object_or_fail(document, NMO_CID_PARAMETER, "object-param", &param_id);
    create_object_or_fail(document, NMO_CID_BEOBJECT, "target-object", &target_id);

    nmo_object_t *param_obj = nmo_object_repository_find_by_id(repo, param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_OBJECT;
    state->mode = CKPARAM_MODE_OBJECT;
    state->has_state = true;
    state->object_ref = nmo_ref_from_id(77u);

    char text[64];
    document_edit_scope_t bare_scope = {0};
    nmo_document_edit_t *bare_edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "object ref bare", &bare_scope, &bare_edit));
    snprintf(text, sizeof(text), "%u", target_id);
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value_ex(
                  bare_edit, param_id, text, NULL));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&bare_scope));
    ASSERT_EQ(target_id, nmo_parameter_object_id(state));

    document_edit_scope_t prefixed_scope = {0};
    nmo_document_edit_t *prefixed_edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "object ref prefix", &prefixed_scope, &prefixed_edit));
    snprintf(text, sizeof(text), "object:%u", target_id + 1u);
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value_ex(
                  prefixed_edit, param_id, text, NULL));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&prefixed_scope));
    ASSERT_EQ(target_id + 1u, nmo_parameter_object_id(state));

    document_edit_scope_t hash_scope = {0};
    nmo_document_edit_t *hash_edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "object ref hash", &hash_scope, &hash_edit));
    snprintf(text, sizeof(text), "#%u", target_id);
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value_ex(
                  hash_edit, param_id, text, NULL));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&hash_scope));
    ASSERT_EQ(target_id, nmo_parameter_object_id(state));

    document_edit_scope_t invalid_scope = {0};
    nmo_document_edit_t *invalid_edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "object ref invalid", &invalid_scope, &invalid_edit));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_object_edit_set_parameter_value_ex(
                  invalid_edit, param_id, "object:not-a-number", NULL));
    rollback_document_edit_scope(&invalid_scope);
    ASSERT_EQ(target_id, nmo_parameter_object_id(state));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, parameter_write_writes_manager_refs_and_rejects_invalid_text) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t param_id = 0;
    create_object_or_fail(document, NMO_CID_PARAMETER, "manager-param", &param_id);

    nmo_object_t *param_obj = nmo_object_repository_find_by_id(repo, param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_INT;
    state->mode = CKPARAM_MODE_MANAGER;
    state->has_state = true;
    state->manager_guid = nmo_guid_parse("11111111-22222222");
    state->manager_value = 7u;

    document_edit_scope_t manager_scope = {0};
    nmo_document_edit_t *manager_edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "manager ref", &manager_scope, &manager_edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value_ex(
                  manager_edit,
                  param_id,
                  "manager{33333333-44444444}:99",
                  NULL));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&manager_scope));
    ASSERT_TRUE(nmo_guid_equals(
        nmo_guid_parse("33333333-44444444"), state->manager_guid));
    ASSERT_EQ(99u, state->manager_value);

    document_edit_scope_t equals_scope = {0};
    nmo_document_edit_t *equals_edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "manager ref equals", &equals_scope, &equals_edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value_ex(
                  equals_edit,
                  param_id,
                  "{55555555-66666666}=123",
                  NULL));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&equals_scope));
    ASSERT_TRUE(nmo_guid_equals(
        nmo_guid_parse("55555555-66666666"), state->manager_guid));
    ASSERT_EQ(123u, state->manager_value);

    document_edit_scope_t invalid_scope = {0};
    nmo_document_edit_t *invalid_edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "manager ref invalid", &invalid_scope, &invalid_edit));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_object_edit_set_parameter_value_ex(
                  invalid_edit,
                  param_id,
                  "{55555555-66666666}=not-a-number",
                  NULL));
    rollback_document_edit_scope(&invalid_scope);
    ASSERT_TRUE(nmo_guid_equals(
        nmo_guid_parse("55555555-66666666"), state->manager_guid));
    ASSERT_EQ(123u, state->manager_value);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, parameter_write_resolves_message_manager_names_with_policy) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t param_id = 0;
    create_object_or_fail(document, NMO_CID_PARAMETER, "message-param", &param_id);
    nmo_object_t *param_obj =
        nmo_object_repository_find_by_id(nmo_document_internal_repository(document), param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_MESSAGE;
    state->mode = CKPARAM_MODE_MANAGER;
    state->has_state = true;
    state->manager_guid = NMO_MANAGER_GUID_MESSAGE;
    state->manager_value = 1u;

    document_edit_scope_t missing_scope = {0};
    nmo_document_edit_t *missing_edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "message manager missing", &missing_scope,
                  &missing_edit));
    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_object_edit_set_parameter_value_ex(
                  missing_edit, param_id, "CreatedByPolicy", NULL));
    rollback_document_edit_scope(&missing_scope);
    ASSERT_EQ(1u, state->manager_value);

    nmo_parameter_write_options_t options = {
        .manager_entry.policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING,
    };
    document_edit_scope_t create_scope = {0};
    nmo_document_edit_t *create_edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "message manager create", &create_scope,
                  &create_edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value_ex(
                  create_edit, param_id, "CreatedByPolicy", &options));
    ASSERT_TRUE(nmo_guid_equals(NMO_MANAGER_GUID_MESSAGE, state->manager_guid));
    ASSERT_EQ(0u, state->manager_value);
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value_ex(
                  create_edit, param_id, "CreatedByPolicy", NULL));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&create_scope));
    ASSERT_EQ(0u, state->manager_value);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/* File info and included files change only inside an edit, and a rollback
 * puts back the info, the files, their owners and their payloads. */
TEST(document_edit, file_state_rolls_back_with_the_edit) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    const nmo_object_id_t owners[2] = {5u, 6u};
    const nmo_included_file_metadata_t meta = {.owner_ids = owners, .owner_count = 2u};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(document, "file state", &edit));
    ASSERT_EQ(NMO_OK, nmo_document_edit_set_file_info(edit, &(nmo_file_info_t){.file_version = 7u}));
    ASSERT_EQ(NMO_OK, nmo_document_edit_add_included_file(edit, "a.bin", "first", 5u, &meta));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    uint32_t count = 0;
    nmo_included_file_t *files = nmo_document_get_included_files(document, &count);
    ASSERT_EQ(1u, count);
    ASSERT_EQ(7u, nmo_document_get_file_info(document).file_version);
    ASSERT_EQ(2u, (uint32_t)files[0].owner_ids.count);

    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(document, "file state rollback", &edit));
    ASSERT_EQ(NMO_OK, nmo_document_edit_set_file_info(edit, &(nmo_file_info_t){.file_version = 9u}));
    const nmo_object_id_t other = 7u;
    ASSERT_EQ(NMO_OK, nmo_document_edit_set_included_file_owners(edit, 0u, &other, 1u));
    ASSERT_EQ(NMO_OK, nmo_document_edit_replace_included_file(edit, 0u, "second!", 7u));
    ASSERT_EQ(NMO_OK, nmo_document_edit_add_included_file(edit, "b.bin", "b", 1u, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_edit_remove_included_file(edit, 0u));
    files = nmo_document_get_included_files(document, &count);
    ASSERT_EQ(1u, count);
    ASSERT_STR_EQ("b.bin", files[0].name);
    nmo_document_edit_rollback(edit);

    files = nmo_document_get_included_files(document, &count);
    ASSERT_EQ(1u, count);
    ASSERT_EQ(7u, nmo_document_get_file_info(document).file_version);
    ASSERT_STR_EQ("a.bin", files[0].name);
    ASSERT_EQ(5u, files[0].size);
    ASSERT_EQ(0, memcmp(files[0].data, "first", 5u));
    ASSERT_EQ(2u, (uint32_t)files[0].owner_ids.count);
    const nmo_object_id_t *restored = (const nmo_object_id_t *)files[0].owner_ids.data;
    ASSERT_EQ(5u, restored[0]);
    ASSERT_EQ(6u, restored[1]);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/* Copies made in an edit go with its rollback; objects destroyed in an edit
 * stay until it commits, and a rollback keeps them. */
TEST(document_edit, copy_rolls_back_and_destroy_waits_for_commit) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    const nmo_object_repository_t *repo = nmo_document_get_repository(document);

    nmo_document_edit_t *edit = NULL;
    nmo_object_id_t source = 0;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(document, "source", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(
        edit, &(nmo_object_create_desc_t){.class_id = NMO_CID_3DENTITY, .name = "Source"}, &source));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    const size_t base = nmo_object_repository_get_count(repo);

    nmo_object_id_t copy = 0;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(document, "copy", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_copy(edit, &source, 1, NMO_RUNTIME_REQUEST_DEFAULT, &copy));
    ASSERT_TRUE(copy != 0u && copy != source);
    ASSERT_STR_EQ("Source", nmo_document_object_name(document, copy));
    nmo_document_edit_rollback(edit);
    ASSERT_NULL(nmo_object_repository_find_by_id(repo, copy));
    ASSERT_EQ(base, nmo_object_repository_get_count(repo));

    const nmo_object_id_t missing = 0x7fff0000u;
    nmo_object_id_t none = 1u;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(document, "missing", &edit));
    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_object_edit_copy(edit, &missing, 1, NMO_RUNTIME_REQUEST_STRICT, &none));
    ASSERT_EQ(NMO_OK, nmo_object_edit_copy(edit, &missing, 1, NMO_RUNTIME_REQUEST_DEFAULT, &none));
    ASSERT_EQ(0u, none);
    ASSERT_EQ(NMO_OK, nmo_object_edit_copy(edit, &source, 1, NMO_RUNTIME_REQUEST_DEFAULT, &copy));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, copy));

    size_t destroyed = 0;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(document, "destroy", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, &copy, 1, NMO_RUNTIME_REQUEST_DEFAULT, &destroyed));
    ASSERT_EQ(1u, destroyed);
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, copy));
    nmo_document_edit_rollback(edit);
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, copy));

    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(document, "destroy", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, &copy, 1, NMO_RUNTIME_REQUEST_DEFAULT, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    ASSERT_NULL(nmo_object_repository_find_by_id(repo, copy));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, source));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, rejects_overlapping_edits_for_same_document) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_document_edit_t *first_edit = NULL;
    nmo_document_edit_t *second_edit = NULL;

    ASSERT_EQ(NMO_OK,
              nmo_document_edit_begin(
                  document, "first edit", &first_edit));
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
              nmo_document_edit_begin(
                  document, "overlapping edit", &second_edit));
    ASSERT_NULL(second_edit);

    nmo_document_edit_rollback(first_edit);
    ASSERT_EQ(NMO_OK,
              nmo_document_edit_begin(
                  document, "second edit", &second_edit));
    nmo_document_edit_rollback(second_edit);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, set_fields_uses_explicit_object_type) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t object_id = 0;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        document, 0, "typed-object", CKPGUID_OBJECT, &object_id, NULL));

    nmo_object_field_edit_t field = {"visibility_flags", "123"};
    document_edit_scope_t edit_scope = {0};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(
        ctx, document, "set typed field", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_set_fields(
        edit, object_id, &field, 1, NULL));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&edit_scope));

    nmo_object_t *object = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(document), object_id);
    ASSERT_NOT_NULL(object);
    ASSERT_EQ(123u,
              ((nmo_object_state_t *)nmo_object_get_state(object))->visibility_flags);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, set_fields_failure_reclaims_transaction_allocations) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t object_id = 0;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        document, 0, "typed-object", CKPGUID_OBJECT, &object_id, NULL));
    nmo_object_t *object = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(document), object_id);
    ASSERT_NOT_NULL(object);
    uint32_t original_visibility =
        ((nmo_object_state_t *)nmo_object_get_state(object))->visibility_flags;

    document_edit_scope_t edit_scope = {0};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(
        ctx, document, "failed field batch", &edit_scope, &edit));
    uint8_t *before = (uint8_t *)nmo_document_edit_alloc(edit, 1u, 1u);
    ASSERT_NOT_NULL(before);

    nmo_object_field_edit_t fields[] = {
        {"visibility_flags", "123"},
        {"missing_field", "456"},
    };
    nmo_object_field_edit_result_t result = {0};
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_object_edit_set_fields(
        edit, object_id, fields, 2u, &result));
    ASSERT_EQ(1u, result.applied);
    ASSERT_EQ(1u, result.failed);

    ASSERT_EQ(original_visibility,
              ((nmo_object_state_t *)nmo_object_get_state(object))->visibility_flags);

    uint8_t *after = (uint8_t *)nmo_document_edit_alloc(edit, 1u, 1u);
    ASSERT_NOT_NULL(after);
    ASSERT_TRUE(after == before + 1u);

    rollback_document_edit_scope(&edit_scope);
    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, message_manager_edit_rejects_truncated_name) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_chunk_t *chunk = nmo_chunk_create(nmo_document_internal_arena(document));
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0x53u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 8u));
    nmo_chunk_close(chunk);

    nmo_manager_data_t manager = {
        .guid = NMO_MANAGER_GUID_MESSAGE,
        .data_size = (uint32_t)nmo_chunk_get_size(chunk),
        .chunk = chunk,
        .flags = 0u
    };
    nmo_document_internal_set_manager_data(document, &manager, 1u);

    document_edit_scope_t scope = {0};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(
        ctx, document, "truncated message manager", &scope, &edit));
    uint32_t value = UINT32_MAX;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,
              nmo_object_edit_ensure_message_manager_entry(
                  edit, "new-message", &value));
    ASSERT_EQ(UINT32_MAX, value);
    rollback_document_edit_scope(&scope);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, manager_edits_reject_invalid_identifier_links) {
    for (size_t attribute_manager = 0u; attribute_manager < 2u;
         ++attribute_manager) {
        nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
        ASSERT_NOT_NULL(ctx);
        nmo_document_t *document = nmo_document_create(ctx, NULL);
        ASSERT_NOT_NULL(document);

        nmo_chunk_t *chunk = nmo_chunk_create(nmo_document_internal_arena(document));
        ASSERT_NOT_NULL(chunk);
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            chunk, attribute_manager != 0u ? 0x52u : 0x53u));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
        if (attribute_manager != 0u) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
        }
        nmo_chunk_close(chunk);
        NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data)[1] =
            (uint32_t)chunk->data.count;

        nmo_manager_data_t manager = {
            .guid = attribute_manager != 0u
                ? NMO_MANAGER_GUID_ATTRIBUTE
                : NMO_MANAGER_GUID_MESSAGE,
            .data_size = (uint32_t)nmo_chunk_get_size(chunk),
            .chunk = chunk,
            .flags = 0u,
        };
        nmo_document_internal_set_manager_data(document, &manager, 1u);

        document_edit_scope_t scope = {0};
        nmo_document_edit_t *edit = NULL;
        ASSERT_EQ(NMO_OK, begin_edit_scope(
            ctx, document, "invalid manager identifier", &scope, &edit));
        uint32_t value = UINT32_MAX;
        nmo_status_t status = attribute_manager != 0u
            ? nmo_object_edit_ensure_attribute_manager_entry(
                  edit, "new-attribute", NULL, &value)
            : nmo_object_edit_ensure_message_manager_entry(
                  edit, "new-message", &value);
        ASSERT_EQ(NMO_ERR_INVALID_FORMAT, status);
        ASSERT_EQ(UINT32_MAX, value);
        rollback_document_edit_scope(&scope);

        nmo_document_release(document);
        nmo_context_release(ctx);
    }
}

TEST(document_edit, manager_edits_reject_cross_section_strings) {
    for (size_t attribute_manager = 0u; attribute_manager < 2u;
         ++attribute_manager) {
        nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
        ASSERT_NOT_NULL(ctx);
        nmo_document_t *document = nmo_document_create(ctx, NULL);
        ASSERT_NOT_NULL(document);

        nmo_chunk_t *chunk = nmo_chunk_create(nmo_document_internal_arena(document));
        ASSERT_NOT_NULL(chunk);
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            chunk, attribute_manager != 0u ? 0x52u : 0x53u));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
        if (attribute_manager != 0u) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
            ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
        }
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 8u));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            chunk, 0x44434241u));
        if (attribute_manager != 0u) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 17u));
        }
        nmo_chunk_close(chunk);

        nmo_manager_data_t manager = {
            .guid = attribute_manager != 0u
                ? NMO_MANAGER_GUID_ATTRIBUTE
                : NMO_MANAGER_GUID_MESSAGE,
            .data_size = (uint32_t)nmo_chunk_get_size(chunk),
            .chunk = chunk,
            .flags = 0u,
        };
        nmo_document_internal_set_manager_data(document, &manager, 1u);

        document_edit_scope_t scope = {0};
        nmo_document_edit_t *edit = NULL;
        ASSERT_EQ(NMO_OK, begin_edit_scope(
            ctx, document, "cross-section manager string", &scope, &edit));
        uint32_t value = UINT32_MAX;
        nmo_status_t status = attribute_manager != 0u
            ? nmo_object_edit_ensure_attribute_manager_entry(
                  edit, "new-attribute", NULL, &value)
            : nmo_object_edit_ensure_message_manager_entry(
                  edit, "new-message", &value);
        ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, status);
        ASSERT_EQ(UINT32_MAX, value);
        rollback_document_edit_scope(&scope);

        nmo_document_release(document);
        nmo_context_release(ctx);
    }
}

TEST(document_edit, manager_edits_classify_invalid_counts) {
    for (size_t case_index = 0u; case_index < 4u; ++case_index) {
        const bool attribute_manager = (case_index & 1u) != 0u;
        const bool negative_count = case_index >= 2u;
        nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
        ASSERT_NOT_NULL(ctx);
        nmo_document_t *document = nmo_document_create(ctx, NULL);
        ASSERT_NOT_NULL(document);

        nmo_chunk_t *chunk = nmo_chunk_create(nmo_document_internal_arena(document));
        ASSERT_NOT_NULL(chunk);
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
            chunk, attribute_manager ? 0x52u : 0x53u));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(
            chunk, negative_count ? -1 : 1));
        if (attribute_manager) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_int(
                chunk, negative_count ? 0 : 1));
        }
        nmo_chunk_close(chunk);

        nmo_manager_data_t manager = {
            .guid = attribute_manager
                ? NMO_MANAGER_GUID_ATTRIBUTE
                : NMO_MANAGER_GUID_MESSAGE,
            .data_size = (uint32_t)nmo_chunk_get_size(chunk),
            .chunk = chunk,
            .flags = 0u,
        };
        nmo_document_internal_set_manager_data(document, &manager, 1u);

        document_edit_scope_t scope = {0};
        nmo_document_edit_t *edit = NULL;
        ASSERT_EQ(NMO_OK, begin_edit_scope(
            ctx, document, "invalid manager count", &scope, &edit));
        uint32_t value = UINT32_MAX;
        nmo_status_t status = attribute_manager
            ? nmo_object_edit_ensure_attribute_manager_entry(
                  edit, "new-attribute", NULL, &value)
            : nmo_object_edit_ensure_message_manager_entry(
                  edit, "new-message", &value);
        ASSERT_EQ(negative_count
                      ? NMO_ERR_VALIDATION_FAILED
                      : NMO_ERR_TRUNCATED_CHUNK,
                  status);
        ASSERT_EQ(UINT32_MAX, value);
        rollback_document_edit_scope(&scope);

        nmo_document_release(document);
        nmo_context_release(ctx);
    }
}

TEST(document_edit, parameter_write_uses_manager_entry_key_for_lookup) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t param_id = 0;
    create_object_or_fail(document, NMO_CID_PARAMETER, "message-param", &param_id);
    nmo_object_t *param_obj =
        nmo_object_repository_find_by_id(nmo_document_internal_repository(document), param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_MESSAGE;
    state->mode = CKPARAM_MODE_MANAGER;
    state->has_state = true;
    state->manager_guid = NMO_MANAGER_GUID_MESSAGE;
    state->manager_value = 99u;

    nmo_parameter_write_options_t create_options = {
        .manager_entry = {
            .policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING,
            .schema = NMO_MANAGER_ENTRY_SCHEMA_MESSAGE,
            .key = "EntryKey",
        },
    };
    document_edit_scope_t create_scope = {0};
    nmo_document_edit_t *create_edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "message manager create by key", &create_scope,
                  &create_edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value_ex(
                  create_edit, param_id, "ValueText", &create_options));
    ASSERT_TRUE(nmo_guid_equals(NMO_MANAGER_GUID_MESSAGE, state->manager_guid));
    ASSERT_EQ(0u, state->manager_value);
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value_ex(
                  create_edit, param_id, "EntryKey", NULL));
    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_object_edit_set_parameter_value_ex(
                  create_edit, param_id, "ValueText", NULL));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&create_scope));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, parameter_write_rejects_unsupported_manager_entry_kind) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t param_id = 0;
    create_object_or_fail(document, NMO_CID_PARAMETER, "message-param", &param_id);
    nmo_object_t *param_obj =
        nmo_object_repository_find_by_id(nmo_document_internal_repository(document), param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_MESSAGE;
    state->mode = CKPARAM_MODE_MANAGER;
    state->has_state = true;
    state->manager_guid = NMO_MANAGER_GUID_MESSAGE;
    state->manager_value = 1u;

    nmo_parameter_write_options_t options = {
        .manager_entry = {
            .policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING,
            .schema = NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE,
        },
    };
    document_edit_scope_t scope = {0};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "unsupported manager", &scope, &edit));
    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED,
              nmo_object_edit_set_parameter_value_ex(
                  edit, param_id, "AttributeName", &options));
    rollback_document_edit_scope(&scope);
    ASSERT_EQ(1u, state->manager_value);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, parameter_write_accepts_message_manager_guid_option) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t param_id = 0;
    create_object_or_fail(document, NMO_CID_PARAMETER, "message-param", &param_id);
    nmo_object_t *param_obj =
        nmo_object_repository_find_by_id(nmo_document_internal_repository(document), param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_MESSAGE;
    state->mode = CKPARAM_MODE_MANAGER;
    state->has_state = true;
    state->manager_guid = NMO_MANAGER_GUID_MESSAGE;
    state->manager_value = 1u;

    nmo_parameter_write_options_t options = {
        .manager_entry = {
            .policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING,
            .schema = NMO_MANAGER_ENTRY_SCHEMA_MESSAGE,
            .manager_guid = NMO_MANAGER_GUID_MESSAGE,
            .key = "GuidMessage",
        },
    };
    document_edit_scope_t scope = {0};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "message manager guid", &scope, &edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value_ex(
                  edit, param_id, "IgnoredValue", &options));
    ASSERT_TRUE(nmo_guid_equals(NMO_MANAGER_GUID_MESSAGE, state->manager_guid));
    ASSERT_EQ(0u, state->manager_value);
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&scope));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, parameter_write_creates_attribute_manager_entry_transactionally) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t param_id = 0;
    create_object_or_fail(document, NMO_CID_PARAMETER, "attribute-param", &param_id);
    nmo_object_t *param_obj =
        nmo_object_repository_find_by_id(nmo_document_internal_repository(document), param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_ATTRIBUTE;
    state->mode = CKPARAM_MODE_MANAGER;
    state->has_state = true;
    state->manager_guid = NMO_MANAGER_GUID_ATTRIBUTE;
    state->manager_value = 77u;

    nmo_parameter_write_options_t options = {
        .manager_entry = {
            .policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING,
            .schema = NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE,
            .manager_guid = NMO_MANAGER_GUID_ATTRIBUTE,
            .key = "CustomAttr",
            .create = {
                .enabled = true,
                .attribute_type_guid = CKPGUID_FLOAT,
                .category = "Custom",
                .has_compatible_class_id = true,
                .compatible_class_id = 19u,
                .has_flags = true,
                .flags = 5u,
            },
        },
    };

    document_edit_scope_t create_scope = {0};
    nmo_document_edit_t *create_edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "attribute manager create", &create_scope,
                  &create_edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value_ex(
                  create_edit, param_id, "IgnoredValue", &options));
    ASSERT_TRUE(nmo_guid_equals(NMO_MANAGER_GUID_ATTRIBUTE, state->manager_guid));
    ASSERT_EQ(0u, state->manager_value);
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&create_scope));

    document_edit_scope_t lookup_scope = {0};
    nmo_document_edit_t *lookup_edit = NULL;
    nmo_parameter_write_options_t lookup_options = {
        .manager_entry = {
            .policy = NMO_MANAGER_ENTRY_POLICY_REQUIRE_EXISTING,
            .schema = NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE,
            .manager_guid = NMO_MANAGER_GUID_ATTRIBUTE,
            .key = "CustomAttr",
        },
    };
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "attribute manager lookup", &lookup_scope,
                  &lookup_edit));
    state->manager_value = 77u;
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value_ex(
                  lookup_edit, param_id, "IgnoredAgain", &lookup_options));
    ASSERT_EQ(0u, state->manager_value);
    rollback_document_edit_scope(&lookup_scope);
    ASSERT_EQ(77u, state->manager_value);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, parameter_write_writes_structured_parameter_values) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t vector_param_id = 0;
    nmo_object_id_t vector4_param_id = 0;
    nmo_object_id_t color_param_id = 0;
    nmo_object_id_t matrix_param_id = 0;
    create_object_or_fail(document, NMO_CID_PARAMETER, "vector-param", &vector_param_id);
    create_object_or_fail(document, NMO_CID_PARAMETER, "vector4-param", &vector4_param_id);
    create_object_or_fail(document, NMO_CID_PARAMETER, "color-param", &color_param_id);
    create_object_or_fail(document, NMO_CID_PARAMETER, "matrix-param", &matrix_param_id);

    nmo_object_t *vector_obj = nmo_object_repository_find_by_id(repo, vector_param_id);
    nmo_object_t *vector4_obj = nmo_object_repository_find_by_id(repo, vector4_param_id);
    nmo_object_t *color_obj = nmo_object_repository_find_by_id(repo, color_param_id);
    nmo_object_t *matrix_obj = nmo_object_repository_find_by_id(repo, matrix_param_id);
    ASSERT_NOT_NULL(vector_obj);
    ASSERT_NOT_NULL(vector4_obj);
    ASSERT_NOT_NULL(color_obj);
    ASSERT_NOT_NULL(matrix_obj);

    nmo_parameter_state_t *vector_state = nmo_parameter_get_mutable_state(vector_obj);
    nmo_parameter_state_t *vector4_state = nmo_parameter_get_mutable_state(vector4_obj);
    nmo_parameter_state_t *color_state = nmo_parameter_get_mutable_state(color_obj);
    nmo_parameter_state_t *matrix_state = nmo_parameter_get_mutable_state(matrix_obj);
    ASSERT_NOT_NULL(vector_state);
    ASSERT_NOT_NULL(vector4_state);
    ASSERT_NOT_NULL(color_state);
    ASSERT_NOT_NULL(matrix_state);

    vector_state->type_guid = CKPGUID_VECTOR;
    vector_state->mode = CKPARAM_MODE_BUFFER;
    vector_state->has_state = true;
    ASSERT_EQ(NMO_OK,
              nmo_array_alloc(&vector_state->buffer_data,
                              sizeof(uint8_t),
                              sizeof(nmo_vector_t),
                              NULL));
    memset(vector_state->buffer_data.data, 0, vector_state->buffer_data.count);

    vector4_state->type_guid = CKPGUID_VECTOR4;
    vector4_state->mode = CKPARAM_MODE_BUFFER;
    vector4_state->has_state = true;
    ASSERT_EQ(NMO_OK,
              nmo_array_alloc(&vector4_state->buffer_data,
                              sizeof(uint8_t),
                              sizeof(nmo_vector4_t),
                              NULL));
    memset(vector4_state->buffer_data.data, 0, vector4_state->buffer_data.count);

    color_state->type_guid = CKPGUID_COLOR;
    color_state->mode = CKPARAM_MODE_BUFFER;
    color_state->has_state = true;
    ASSERT_EQ(NMO_OK,
              nmo_array_alloc(&color_state->buffer_data,
                              sizeof(uint8_t),
                              sizeof(nmo_color_t),
                              NULL));
    memset(color_state->buffer_data.data, 0, color_state->buffer_data.count);

    matrix_state->type_guid = CKPGUID_MATRIX;
    matrix_state->mode = CKPARAM_MODE_BUFFER;
    matrix_state->has_state = true;
    ASSERT_EQ(NMO_OK,
              nmo_array_alloc(&matrix_state->buffer_data,
                              sizeof(uint8_t),
                              sizeof(nmo_matrix_t),
                              NULL));
    memset(matrix_state->buffer_data.data, 0, matrix_state->buffer_data.count);

    document_edit_scope_t commit_scope = {0};
    nmo_document_edit_t *commit_edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "structured values", &commit_scope, &commit_edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value(
                  commit_edit, vector_param_id, "(1.5, 2.5, 3.5)"));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value(
                  commit_edit, vector4_param_id, "(4.5, 5.5, 6.5, 7.5)"));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value(
                  commit_edit, color_param_id, "(0.25, 0.5, 0.75, 1)"));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value(
                  commit_edit,
                  matrix_param_id,
                  "(1, 2, 3, 4; 5, 6, 7, 8; 9, 10, 11, 12; 13, 14, 15, 16)"));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&commit_scope));

    const nmo_vector_t *vector_value =
        (const nmo_vector_t *)vector_state->buffer_data.data;
    const nmo_vector4_t *vector4_value =
        (const nmo_vector4_t *)vector4_state->buffer_data.data;
    const nmo_color_t *color_value =
        (const nmo_color_t *)color_state->buffer_data.data;
    const nmo_matrix_t *matrix_value =
        (const nmo_matrix_t *)matrix_state->buffer_data.data;
    ASSERT_FLOAT_EQ(1.5f, vector_value->x, 0.001f);
    ASSERT_FLOAT_EQ(2.5f, vector_value->y, 0.001f);
    ASSERT_FLOAT_EQ(3.5f, vector_value->z, 0.001f);
    ASSERT_FLOAT_EQ(4.5f, vector4_value->x, 0.001f);
    ASSERT_FLOAT_EQ(5.5f, vector4_value->y, 0.001f);
    ASSERT_FLOAT_EQ(6.5f, vector4_value->z, 0.001f);
    ASSERT_FLOAT_EQ(7.5f, vector4_value->w, 0.001f);
    ASSERT_FLOAT_EQ(0.25f, color_value->r, 0.001f);
    ASSERT_FLOAT_EQ(0.5f, color_value->g, 0.001f);
    ASSERT_FLOAT_EQ(0.75f, color_value->b, 0.001f);
    ASSERT_FLOAT_EQ(1.0f, color_value->a, 0.001f);
    ASSERT_FLOAT_EQ(1.0f, matrix_value->m[0][0], 0.001f);
    ASSERT_FLOAT_EQ(16.0f, matrix_value->m[3][3], 0.001f);

    nmo_vector_t before_invalid = *vector_value;
    document_edit_scope_t invalid_scope = {0};
    nmo_document_edit_t *invalid_edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "invalid structured value", &invalid_scope, &invalid_edit));
    ASSERT_NE(NMO_OK,
              nmo_object_edit_set_parameter_value(
                  invalid_edit, vector_param_id, "(1, 2)"));
    rollback_document_edit_scope(&invalid_scope);
    vector_value = (const nmo_vector_t *)vector_state->buffer_data.data;
    ASSERT_FLOAT_EQ(before_invalid.x, vector_value->x, 0.001f);
    ASSERT_FLOAT_EQ(before_invalid.y, vector_value->y, 0.001f);
    ASSERT_FLOAT_EQ(before_invalid.z, vector_value->z, 0.001f);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, parameter_write_writes_enum_and_flag_parameter_values) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);
    nmo_guid_t enum_guid = NMO_GUID_ENUM_CK_BEHAVIOR_TYPE;
    nmo_guid_t flags_guid = NMO_GUID_ENUM_CK_BEHAVIOR_FLAGS;

    nmo_object_id_t enum_param_id = 0;
    nmo_object_id_t flags_param_id = 0;
    create_object_or_fail(document, NMO_CID_PARAMETER, "enum-param", &enum_param_id);
    create_object_or_fail(document, NMO_CID_PARAMETER, "flags-param", &flags_param_id);

    nmo_object_t *enum_obj = nmo_object_repository_find_by_id(repo, enum_param_id);
    nmo_object_t *flags_obj = nmo_object_repository_find_by_id(repo, flags_param_id);
    ASSERT_NOT_NULL(enum_obj);
    ASSERT_NOT_NULL(flags_obj);

    nmo_parameter_state_t *enum_state = nmo_parameter_get_mutable_state(enum_obj);
    nmo_parameter_state_t *flags_state = nmo_parameter_get_mutable_state(flags_obj);
    ASSERT_NOT_NULL(enum_state);
    ASSERT_NOT_NULL(flags_state);

    enum_state->type_guid = enum_guid;
    enum_state->mode = CKPARAM_MODE_BUFFER;
    enum_state->has_state = true;
    ASSERT_EQ(NMO_OK,
              nmo_array_alloc(&enum_state->buffer_data,
                              sizeof(uint8_t),
                              sizeof(int32_t),
                              NULL));
    memset(enum_state->buffer_data.data, 0, enum_state->buffer_data.count);

    flags_state->type_guid = flags_guid;
    flags_state->mode = CKPARAM_MODE_BUFFER;
    flags_state->has_state = true;
    ASSERT_EQ(NMO_OK,
              nmo_array_alloc(&flags_state->buffer_data,
                              sizeof(uint8_t),
                              sizeof(uint32_t),
                              NULL));
    memset(flags_state->buffer_data.data, 0, flags_state->buffer_data.count);

    document_edit_scope_t commit_scope = {0};
    nmo_document_edit_t *commit_edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "enum flag values", &commit_scope, &commit_edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value(
                  commit_edit, enum_param_id, "CKBEHAVIORTYPE_BEHAVIOR"));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value(
                  commit_edit, flags_param_id, "CKBEHAVIOR_ACTIVE|CKBEHAVIOR_TARGETABLE"));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&commit_scope));

    ASSERT_EQ(4, *(const int32_t *)enum_state->buffer_data.data);
    ASSERT_EQ(0x00040001u, *(const uint32_t *)flags_state->buffer_data.data);

    document_edit_scope_t numeric_scope = {0};
    nmo_document_edit_t *numeric_edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "numeric enum flag values", &numeric_scope, &numeric_edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value(
                  numeric_edit, enum_param_id, "1"));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value(
                  numeric_edit, flags_param_id, "0x3"));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&numeric_scope));

    ASSERT_EQ(1, *(const int32_t *)enum_state->buffer_data.data);
    ASSERT_EQ(3u, *(const uint32_t *)flags_state->buffer_data.data);

    document_edit_scope_t invalid_scope = {0};
    nmo_document_edit_t *invalid_edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "invalid enum value", &invalid_scope, &invalid_edit));
    ASSERT_NE(NMO_OK,
              nmo_object_edit_set_parameter_value(
                  invalid_edit, enum_param_id, "MissingName"));
    rollback_document_edit_scope(&invalid_scope);
    ASSERT_EQ(1, *(const int32_t *)enum_state->buffer_data.data);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, parameter_bytes_commit_zero_fills_and_rollback_restores) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t param_id = 0;
    create_object_or_fail(document, NMO_CID_PARAMETER, "param-bytes", &param_id);
    nmo_object_t *param_obj = nmo_object_repository_find_by_id(repo, param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_INT;
    state->mode = CKPARAM_MODE_BUFFER;
    state->has_state = true;
    ASSERT_EQ(NMO_OK, nmo_array_alloc(&state->buffer_data, sizeof(uint8_t), 4, NULL));
    uint8_t initial[4] = {0xAA, 0xBB, 0xCC, 0xDD};
    memcpy(state->buffer_data.data, initial, sizeof(initial));

    uint8_t first_write[2] = {0x01, 0x02};
    document_edit_scope_t commit_edit_scope = {0};
    nmo_document_edit_t *commit_edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "parameter bytes commit", &commit_edit_scope, &commit_edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_bytes(
                  commit_edit, param_id, first_write, sizeof(first_write)));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&commit_edit_scope));
    uint8_t expected_commit[4] = {0x01, 0x02, 0x00, 0x00};
    ASSERT_EQ(0, memcmp(state->buffer_data.data, expected_commit, sizeof(expected_commit)));

    uint8_t rollback_write[4] = {0x10, 0x20, 0x30, 0x40};
    document_edit_scope_t rollback_edit_scope = {0};
    nmo_document_edit_t *rollback_edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "parameter bytes rollback", &rollback_edit_scope, &rollback_edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_bytes(
                  rollback_edit, param_id, rollback_write, sizeof(rollback_write)));
    rollback_document_edit_scope(&rollback_edit_scope);
    ASSERT_EQ(0, memcmp(state->buffer_data.data, expected_commit, sizeof(expected_commit)));

    uint8_t oversize_write[5] = {0, 1, 2, 3, 4};
    document_edit_scope_t oversize_edit_scope = {0};
    nmo_document_edit_t *oversize_edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "parameter bytes oversize", &oversize_edit_scope, &oversize_edit));
    ASSERT_EQ(NMO_ERR_OUT_OF_BOUNDS,
              nmo_object_edit_set_parameter_bytes(
                  oversize_edit, param_id, oversize_write, sizeof(oversize_write)));
    rollback_document_edit_scope(&oversize_edit_scope);
    ASSERT_EQ(0, memcmp(state->buffer_data.data, expected_commit, sizeof(expected_commit)));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/* A strict delete checks every surviving object before it destroys anything. When one
   fails that check (here a mesh with vertices but no vertex colors), the commit has to
   fail while the deleted parameter still exists, so rolling back its value edit writes
   into a live object instead of a freed one. */
TEST(document_edit, deferred_destroy_failure_rolls_back_into_live_objects) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t param_id = 0;
    create_object_or_fail(document, NMO_CID_PARAMETER, "param", &param_id);
    nmo_parameter_state_t *state =
        nmo_parameter_get_mutable_state(nmo_object_repository_find_by_id(repo, param_id));
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_INT;
    state->mode = CKPARAM_MODE_BUFFER;
    state->has_state = true;
    ASSERT_EQ(NMO_OK, nmo_array_alloc(&state->buffer_data, sizeof(uint8_t), sizeof(int32_t), NULL));
    int32_t initial = 7;
    memcpy(state->buffer_data.data, &initial, sizeof(initial));

    nmo_object_id_t mesh_id = 0;
    create_object_or_fail(document, NMO_CID_MESH, "colorless mesh", &mesh_id);
    nmo_mesh_state_t *mesh = (nmo_mesh_state_t *)nmo_object_get_state(
        nmo_object_repository_find_by_id(repo, mesh_id));
    ASSERT_NOT_NULL(mesh);
    mesh->vertices = (nmo_vertex_t *)nmo_arena_alloc(
        nmo_document_internal_arena(document), sizeof(nmo_vertex_t), _Alignof(nmo_vertex_t));
    ASSERT_NOT_NULL(mesh->vertices);
    memset(mesh->vertices, 0, sizeof(nmo_vertex_t));
    mesh->vertex_count = 1;
    mesh->vertex_colors = NULL;
    mesh->vertex_specular = NULL;

    document_edit_scope_t edit_scope = {0};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(
        ctx, document, "destroy edited parameter", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_set_parameter_value(edit, param_id, "42"));
    ASSERT_EQ(NMO_OK, nmo_document_edit_defer_destroy_objects(
        edit, &param_id, 1,
        NMO_RUNTIME_REQUEST_STRICT | NMO_RUNTIME_REQUEST_SAFE_DETACH));
    ASSERT_NE(NMO_OK, commit_document_edit_scope(&edit_scope));

    nmo_object_t *param_obj = nmo_object_repository_find_by_id(repo, param_id);
    ASSERT_NOT_NULL(param_obj);
    state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    int32_t restored = 0;
    memcpy(&restored, state->buffer_data.data, sizeof(restored));
    ASSERT_EQ(7, restored);
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, mesh_id));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, parameterout_object_mode_commit_sets_reference) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t target_id = 0;
    nmo_object_id_t param_id = 0;
    create_object_or_fail(document, NMO_CID_OBJECT, "target", &target_id);
    create_object_or_fail(document, NMO_CID_PARAMETEROUT, "param-out", &param_id);

    nmo_object_t *param_obj = nmo_object_repository_find_by_id(repo, param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->mode = CKPARAM_MODE_OBJECT;
    state->object_ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);

    int before_edges = ref_graph_edge_count(document);

    char target_text[32];
    snprintf(target_text, sizeof(target_text), "#%u", target_id);
    document_edit_scope_t edit_scope = {0};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "parameterout object", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_parameter_value(edit, param_id, target_text));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&edit_scope));
    ASSERT_EQ(target_id, nmo_parameter_object_id(state));
    ASSERT_TRUE(ref_graph_edge_count(document) > before_edges);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, dataarray_ref_graph_handles_missing_row_metadata) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t dataarray_id = 0;
    create_object_or_fail(document, NMO_CID_DATAARRAY, "partial-data", &dataarray_id);
    nmo_object_t *data_obj = nmo_object_repository_find_by_id(repo, dataarray_id);
    ASSERT_NOT_NULL(data_obj);
    nmo_dataarray_state_t *state = (nmo_dataarray_state_t *)nmo_object_get_state(data_obj);
    ASSERT_NOT_NULL(state);
    state->column_count = 1;
    state->row_count = 1;
    state->column_formats = NULL;
    state->rows = NULL;

    nmo_document_internal_invalidate_ref_graph(document);
    ASSERT_NOT_NULL(nmo_document_internal_ref_graph(document));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, dataarray_object_cell_commit_and_rollback) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);
    nmo_arena_t *arena = nmo_document_internal_arena(document);
    ASSERT_NOT_NULL(arena);

    nmo_object_id_t target_id = 0;
    nmo_object_id_t dataarray_id = 0;
    create_object_or_fail(document, NMO_CID_OBJECT, "target", &target_id);
    create_object_or_fail(document, NMO_CID_DATAARRAY, "data", &dataarray_id);
    nmo_object_t *data_obj = nmo_object_repository_find_by_id(repo, dataarray_id);
    ASSERT_NOT_NULL(data_obj);
    nmo_dataarray_state_t *state = (nmo_dataarray_state_t *)nmo_object_get_state(data_obj);
    ASSERT_NOT_NULL(state);
    state->column_count = 1;
    state->row_count = 1;
    state->column_formats = (nmo_dataarray_column_format_t *)nmo_arena_alloc(
        arena, sizeof(nmo_dataarray_column_format_t), _Alignof(nmo_dataarray_column_format_t));
    ASSERT_NOT_NULL(state->column_formats);
    state->column_formats[0].name = "object";
    state->column_formats[0].type = CKARRAYTYPE_OBJECT;
    state->column_formats[0].parameter_type_guid = NMO_GUID_NULL;
    state->rows = (nmo_dataarray_row_t *)nmo_arena_alloc(
        arena, sizeof(nmo_dataarray_row_t), _Alignof(nmo_dataarray_row_t));
    ASSERT_NOT_NULL(state->rows);
    state->rows[0].column_count = 1;
    state->rows[0].cells = (nmo_dataarray_cell_t *)nmo_arena_alloc(
        arena, sizeof(nmo_dataarray_cell_t), _Alignof(nmo_dataarray_cell_t));
    ASSERT_NOT_NULL(state->rows[0].cells);
    memset(state->rows[0].cells, 0, sizeof(nmo_dataarray_cell_t));

    int before_edges = ref_graph_edge_count(document);
    char target_text[32];
    snprintf(target_text, sizeof(target_text), "object:%u", target_id);

    document_edit_scope_t commit_edit_scope = {0};

    nmo_document_edit_t *commit_edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "dataarray commit", &commit_edit_scope, &commit_edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_dataarray_cell(commit_edit, dataarray_id, 0, 0, target_text));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&commit_edit_scope));
    ASSERT_EQ(target_id, nmo_ref_runtime_id(
        &state->rows[0].cells[0].object_ref));
    ASSERT_TRUE(ref_graph_edge_count(document) > before_edges);

    document_edit_scope_t rollback_edit_scope = {0};

    nmo_document_edit_t *rollback_edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "dataarray rollback", &rollback_edit_scope, &rollback_edit));
    ASSERT_EQ(NMO_OK,
              nmo_object_edit_set_dataarray_cell(rollback_edit, dataarray_id, 0, 0, "#0"));
    rollback_document_edit_scope(&rollback_edit_scope);
    ASSERT_EQ(target_id, nmo_ref_runtime_id(
        &state->rows[0].cells[0].object_ref));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, dataarray_columns_rows_and_parameter_cells) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t dataarray_id = 0;
    create_object_or_fail(document, NMO_CID_DATAARRAY, "table", &dataarray_id);
    nmo_dataarray_state_t *state = (nmo_dataarray_state_t *)nmo_object_get_state(
        nmo_object_repository_find_by_id(repo, dataarray_id));
    ASSERT_NOT_NULL(state);

    document_edit_scope_t scope = {0};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "table", &scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_dataarray_column(
        edit, dataarray_id, "Level", CKARRAYTYPE_INT, NMO_GUID_NULL));
    uint32_t row = 99u;
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_dataarray_row(edit, dataarray_id, &row));
    ASSERT_EQ(0u, row);
    /* A column added to a table with rows reaches every row */
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_dataarray_column(
        edit, dataarray_id, "On?", CKARRAYTYPE_PARAMETER, CKPGUID_BOOL));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_object_edit_add_dataarray_column(
        edit, dataarray_id, "Typeless", CKARRAYTYPE_PARAMETER, NMO_GUID_NULL));
    ASSERT_EQ(NMO_OK, nmo_object_edit_set_dataarray_cell(edit, dataarray_id, 0, 0, "7"));
    nmo_object_id_t on_id = 0;
    ASSERT_EQ(NMO_OK, nmo_object_edit_create_parameter(edit, "On?", CKPGUID_BOOL, &on_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_set_parameter_value(edit, on_id, "TRUE"));
    char on_text[32];
    snprintf(on_text, sizeof(on_text), "object:%u", on_id);
    ASSERT_EQ(NMO_OK, nmo_object_edit_set_dataarray_cell(edit, dataarray_id, 0, 1, on_text));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&scope));

    ASSERT_EQ(2u, state->column_count);
    ASSERT_EQ(1u, state->row_count);
    ASSERT_EQ(2u, state->rows[0].column_count);
    ASSERT_STR_EQ("On?", state->column_formats[1].name);
    ASSERT_EQ(CKARRAYTYPE_PARAMETER, state->column_formats[1].type);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_BOOL, state->column_formats[1].parameter_type_guid));
    ASSERT_EQ(7, state->rows[0].cells[0].int_value);
    ASSERT_EQ(on_id, nmo_ref_runtime_id(&state->rows[0].cells[1].parameter.ref));
    const nmo_parameter_state_t *on = (const nmo_parameter_state_t *)nmo_object_get_state(
        nmo_object_repository_find_by_id(repo, on_id));
    ASSERT_NOT_NULL(on);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_BOOL, on->type_guid));
    ASSERT_TRUE(on->buffer_data.count > 0u);
    ASSERT_EQ(1u, ((const uint8_t *)on->buffer_data.data)[0]);

    /* A rolled back edit leaves the layout as it was */
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "undone", &scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_dataarray_row(edit, dataarray_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_dataarray_column(
        edit, dataarray_id, "Name", CKARRAYTYPE_STRING, NMO_GUID_NULL));
    rollback_document_edit_scope(&scope);
    ASSERT_EQ(2u, state->column_count);
    ASSERT_EQ(1u, state->row_count);
    ASSERT_EQ(7, state->rows[0].cells[0].int_value);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, behavior_graph_flag_rebuilds_behavior_index) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t parent_id = 0;
    nmo_object_id_t child_id = 0;
    create_object_or_fail(document, NMO_CID_BEOBJECT, "script-owner", &owner_id);
    create_object_or_fail(document, NMO_CID_BEHAVIOR, "parent-behavior", &parent_id);
    create_object_or_fail(document, NMO_CID_BEHAVIOR, "child-behavior", &child_id);

    nmo_object_t *owner_obj = nmo_object_repository_find_by_id(repo, owner_id);
    ASSERT_NOT_NULL(owner_obj);
    nmo_beobject_state_t *owner_state =
        (nmo_beobject_state_t *)nmo_object_get_state(owner_obj);
    ASSERT_NOT_NULL(owner_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(
        &owner_state->scripts, parent_id));

    nmo_behavior_index_t *before_index = nmo_document_internal_behavior_index(document);
    ASSERT_NOT_NULL(before_index);
    size_t before_count = nmo_behavior_index_count(before_index);

    nmo_object_t *parent_obj = nmo_object_repository_find_by_id(repo, parent_id);
    ASSERT_NOT_NULL(parent_obj);
    nmo_behavior_state_t *parent_state =
        (nmo_behavior_state_t *)nmo_object_get_state(parent_obj);
    ASSERT_NOT_NULL(parent_state);
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&parent_state->sub_behaviors, child_id, NULL));

    ASSERT_EQ(before_count, nmo_behavior_index_count(nmo_document_internal_behavior_index(document)));
    ASSERT_EQ(NMO_OK,
              nmo_document_apply_edit_flags(document, NMO_DOCUMENT_EDIT_BEHAVIOR_GRAPH));
    nmo_behavior_index_t *after_index = nmo_document_internal_behavior_index(document);
    ASSERT_NOT_NULL(after_index);
    ASSERT_TRUE(nmo_behavior_index_count(after_index) > before_count);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, dataarray_parameter_cell_requires_matching_parameter_type) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_arena_t *arena = nmo_document_internal_arena(document);
    ASSERT_NOT_NULL(repo);
    ASSERT_NOT_NULL(arena);

    nmo_object_id_t dataarray_id = 0;
    nmo_object_id_t output_id = 0;
    nmo_object_id_t local_id = 0;
    nmo_object_id_t wrong_type_id = 0;
    nmo_object_id_t input_id = 0;
    create_object_or_fail(document, NMO_CID_DATAARRAY, "data", &dataarray_id);
    create_object_or_fail(document, NMO_CID_PARAMETEROUT, "float output", &output_id);
    create_object_or_fail(document, NMO_CID_PARAMETERLOCAL, "float local", &local_id);
    create_object_or_fail(document, NMO_CID_PARAMETEROUT, "bool output", &wrong_type_id);
    create_object_or_fail(document, NMO_CID_PARAMETERIN, "input", &input_id);

    nmo_parameterout_state_t *output = (nmo_parameterout_state_t *)nmo_object_get_state(
        nmo_object_repository_find_by_id(repo, output_id));
    nmo_parameterout_state_t *wrong_type = (nmo_parameterout_state_t *)nmo_object_get_state(
        nmo_object_repository_find_by_id(repo, wrong_type_id));
    nmo_parameter_state_t *local = (nmo_parameter_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            nmo_context_get_type_registry(ctx),
            nmo_object_repository_find_by_id(repo, local_id), CKPGUID_PARAMETER);
    ASSERT_NOT_NULL(output);
    ASSERT_NOT_NULL(wrong_type);
    ASSERT_NOT_NULL(local);
    output->base.type_guid = CKPGUID_FLOAT;
    local->type_guid = CKPGUID_FLOAT;
    wrong_type->base.type_guid = CKPGUID_BOOL;

    nmo_dataarray_state_t *state = (nmo_dataarray_state_t *)nmo_object_get_state(
        nmo_object_repository_find_by_id(repo, dataarray_id));
    ASSERT_NOT_NULL(state);
    state->column_count = 1;
    state->row_count = 1;
    state->column_formats = (nmo_dataarray_column_format_t *)nmo_arena_alloc(
        arena, sizeof(*state->column_formats), _Alignof(nmo_dataarray_column_format_t));
    state->rows = (nmo_dataarray_row_t *)nmo_arena_alloc(
        arena, sizeof(*state->rows), _Alignof(nmo_dataarray_row_t));
    ASSERT_NOT_NULL(state->column_formats);
    ASSERT_NOT_NULL(state->rows);
    state->column_formats[0] = (nmo_dataarray_column_format_t){
        .name = "value", .type = CKARRAYTYPE_PARAMETER,
        .parameter_type_guid = CKPGUID_FLOAT,
    };
    state->rows[0].column_count = 1;
    state->rows[0].cells = (nmo_dataarray_cell_t *)nmo_arena_alloc(
        arena, sizeof(*state->rows[0].cells), _Alignof(nmo_dataarray_cell_t));
    ASSERT_NOT_NULL(state->rows[0].cells);
    memset(state->rows[0].cells, 0, sizeof(*state->rows[0].cells));

    document_edit_scope_t scope = {0};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(
        ctx, document, "parameter cell", &scope, &edit));
    char id_text[32];
    snprintf(id_text, sizeof(id_text), "%u", output_id);
    ASSERT_EQ(NMO_OK, nmo_object_edit_set_dataarray_cell(
        edit, dataarray_id, 0, 0, id_text));
    snprintf(id_text, sizeof(id_text), "%u", local_id);
    ASSERT_EQ(NMO_OK, nmo_object_edit_set_dataarray_cell(
        edit, dataarray_id, 0, 0, id_text));
    snprintf(id_text, sizeof(id_text), "%u", wrong_type_id);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_object_edit_set_dataarray_cell(
        edit, dataarray_id, 0, 0, id_text));
    snprintf(id_text, sizeof(id_text), "%u", input_id);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_object_edit_set_dataarray_cell(
        edit, dataarray_id, 0, 0, id_text));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&scope));
    ASSERT_EQ(local_id, nmo_ref_runtime_id(
        &state->rows[0].cells[0].parameter.ref));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, bind_script_uses_explicit_object_types) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t behavior_id = 0;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        document, 0, "Typed owner", CKPGUID_GROUP, &owner_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        document, 0, "Typed behavior", CKPGUID_BEHAVIOR,
        &behavior_id, NULL));

    document_edit_scope_t edit_scope = {0};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(
        ctx, document, "bind typed script", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_bind_script(
        edit, owner_id, behavior_id));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&edit_scope));

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    const nmo_type_registry_t *registry = nmo_context_get_type_registry(ctx);
    nmo_object_t *owner = nmo_object_repository_find_by_id(repo, owner_id);
    nmo_object_t *behavior =
        nmo_object_repository_find_by_id(repo, behavior_id);
    ASSERT_NOT_NULL(owner);
    ASSERT_NOT_NULL(behavior);
    nmo_beobject_state_t *owner_state = (nmo_beobject_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, owner, CKPGUID_BEOBJECT);
    nmo_behavior_state_t *behavior_state = (nmo_behavior_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, behavior, CKPGUID_BEHAVIOR);
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(behavior_state);
    ASSERT_EQ(1u, owner_state->scripts.count);
    ASSERT_EQ(behavior_id, nmo_beobject_script_array_get_id(
        &owner_state->scripts, 0));
    ASSERT_EQ(owner_id, nmo_behavior_owner_id(behavior_state));
    ASSERT_EQ(NMO_CID_GROUP, behavior_state->compatible_class_id);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

/* A whole-state undo of an object (here its world matrix) and a script bound
 * to it in the same edit: rolling back leaves its script list whole, though
 * the bind moved the list's storage. */
TEST(document_edit, rollback_of_state_and_bound_script_keeps_script_list) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t owner_id = 0;
    nmo_object_id_t behavior_ids[9] = {0};
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        document, 0, "Owner", CKPGUID_3DENTITY, &owner_id, NULL));
    for (size_t i = 0; i < sizeof(behavior_ids) / sizeof(behavior_ids[0]); ++i) {
        ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
            document, 0, "Script", CKPGUID_BEHAVIOR, &behavior_ids[i], NULL));
    }

    /* one script already: the list has storage a bind can move */
    document_edit_scope_t edit_scope = {0};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(
        ctx, document, "first script", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_bind_script(edit, owner_id, behavior_ids[0]));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&edit_scope));

    static const float moved[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 5, 6, 7, 1};
    ASSERT_EQ(NMO_OK, begin_edit_scope(
        ctx, document, "matrix then scripts", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_entity_edit_set_world_matrix(edit, owner_id, moved));
    for (size_t i = 1; i < sizeof(behavior_ids) / sizeof(behavior_ids[0]); ++i) {
        ASSERT_EQ(NMO_OK, nmo_object_edit_bind_script(edit, owner_id, behavior_ids[i]));
    }
    rollback_document_edit_scope(&edit_scope);

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    const nmo_type_registry_t *registry = nmo_context_get_type_registry(ctx);
    nmo_object_t *owner = nmo_object_repository_find_by_id(repo, owner_id);
    ASSERT_NOT_NULL(owner);
    nmo_beobject_state_t *owner_state = (nmo_beobject_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(registry, owner, CKPGUID_BEOBJECT);
    ASSERT_NOT_NULL(owner_state);
    ASSERT_EQ(1u, owner_state->scripts.count);
    ASSERT_EQ(behavior_ids[0], nmo_beobject_script_array_get_id(&owner_state->scripts, 0));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, add_group_member_commits_and_rolls_back) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_object_id_t group_id = 0;
    nmo_object_id_t floor_id = 0;
    nmo_object_id_t plain_id = 0;
    create_object_or_fail(document, NMO_CID_GROUP, "Phys_Floors", &group_id);
    create_object_or_fail(document, NMO_CID_3DOBJECT, "A01_Floor_01", &floor_id);
    create_object_or_fail(document, NMO_CID_OBJECT, "Not a BeObject", &plain_id);
    nmo_object_t *group = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(document), group_id);
    ASSERT_NOT_NULL(group);
    const nmo_group_state_t *state =
        (const nmo_group_state_t *)nmo_object_get_state(group);
    ASSERT_NOT_NULL(state);

    document_edit_scope_t edit_scope = {0};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(
        ctx, document, "group rollback", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_group_member(edit, group_id, floor_id));
    ASSERT_EQ(1u, state->object_ids.count);
    ASSERT_EQ(1u, state->has_group_data);
    rollback_document_edit_scope(&edit_scope);
    ASSERT_EQ(0u, state->object_ids.count);
    ASSERT_EQ(0u, state->has_group_data);

    ASSERT_EQ(NMO_OK, begin_edit_scope(
        ctx, document, "group commit", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_group_member(edit, group_id, floor_id));
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_group_member(edit, group_id, floor_id));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_object_edit_add_group_member(edit, group_id, plain_id));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_object_edit_add_group_member(edit, floor_id, group_id));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&edit_scope));

    ASSERT_EQ(1u, state->object_ids.count);
    ASSERT_EQ(1u, state->has_group_data);
    ASSERT_EQ(floor_id, nmo_ref_runtime_id(
        (const nmo_ref_t *)nmo_array_get(&state->object_ids, 0)));

    /* Removing puts the member back where it was on rollback. */
    nmo_object_id_t rail_id = 0;
    create_object_or_fail(document, NMO_CID_3DOBJECT, "A01_Rail_01", &rail_id);
    ASSERT_EQ(NMO_OK, begin_edit_scope(
        ctx, document, "group add rail", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_add_group_member(edit, group_id, rail_id));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&edit_scope));
    ASSERT_EQ(NMO_OK, begin_edit_scope(
        ctx, document, "group remove rollback", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_remove_group_member(edit, group_id, floor_id));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_object_edit_remove_group_member(edit, group_id, floor_id));
    ASSERT_EQ(1u, state->object_ids.count);
    rollback_document_edit_scope(&edit_scope);
    ASSERT_EQ(2u, state->object_ids.count);
    ASSERT_EQ(floor_id, nmo_ref_runtime_id(
        (const nmo_ref_t *)nmo_array_get(&state->object_ids, 0)));
    ASSERT_EQ(rail_id, nmo_ref_runtime_id(
        (const nmo_ref_t *)nmo_array_get(&state->object_ids, 1)));

    ASSERT_EQ(NMO_OK, begin_edit_scope(
        ctx, document, "group remove", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_remove_group_member(edit, group_id, floor_id));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&edit_scope));
    ASSERT_EQ(1u, state->object_ids.count);
    ASSERT_EQ(rail_id, nmo_ref_runtime_id(
        (const nmo_ref_t *)nmo_array_get(&state->object_ids, 0)));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, apply_edit_flags_accepts_known_flags_and_rejects_unknown) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_ref_graph_t *initial_graph = nmo_document_internal_ref_graph(document);
    ASSERT_NOT_NULL(initial_graph);
    ASSERT_EQ(NMO_OK,
              nmo_document_apply_edit_flags(document, NMO_DOCUMENT_EDIT_REFERENCES));
    nmo_ref_graph_t *after_reference_graph = nmo_document_internal_ref_graph(document);
    ASSERT_NOT_NULL(after_reference_graph);

    ASSERT_EQ(NMO_OK,
              nmo_document_apply_edit_flags(document, NMO_DOCUMENT_EDIT_BEHAVIOR_GRAPH));
    ASSERT_NOT_NULL(nmo_document_internal_ref_graph(document));

    ASSERT_EQ(NMO_OK,
              nmo_document_apply_edit_flags(document, NMO_DOCUMENT_EDIT_NAMES));
    ASSERT_EQ(NMO_OK,
              nmo_document_apply_edit_flags(document, NMO_DOCUMENT_EDIT_RESOURCES));

    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_document_apply_edit_flags(document, 1u << 31));
    ASSERT_NOT_NULL(after_reference_graph);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, failed_commit_rolls_back_mutation) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    uint32_t direct_state = 0x11111111u;
    document_edit_scope_t edit_scope = {0};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK,
              begin_edit_scope(
                  ctx, document, "failed commit", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK,
              nmo_document_edit_snapshot_bytes(
                  edit, &direct_state, sizeof(direct_state)));

    direct_state = 0x22222222u;
    nmo_document_edit_mark(edit, 1u << 31);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              commit_document_edit_scope(&edit_scope));
    ASSERT_EQ(0x11111111u, direct_state);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, snapshot_bytes_rollback_restores_direct_state) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    uint32_t direct_state[3] = {0x11111111u, 0x22222222u, 0x33333333u};
    document_edit_scope_t edit_scope = {0};
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "direct snapshot", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK,
              nmo_document_edit_snapshot_bytes(edit, direct_state, sizeof(direct_state)));

    direct_state[0] = 0xaaaaaaaau;
    direct_state[1] = 0xbbbbbbbbu;
    direct_state[2] = 0xccccccccu;
    rollback_document_edit_scope(&edit_scope);

    ASSERT_EQ(0x11111111u, direct_state[0]);
    ASSERT_EQ(0x22222222u, direct_state[1]);
    ASSERT_EQ(0x33333333u, direct_state[2]);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, track_created_object_rollback_removes_and_commit_keeps) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    document_edit_scope_t rollback_edit_scope = {0};

    nmo_document_edit_t *rollback_edit = NULL;
    nmo_object_id_t rollback_id = 0;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "created rollback", &rollback_edit_scope, &rollback_edit));
    ASSERT_EQ(NMO_OK,
              nmo_document_internal_create_object(
                  document, NMO_CID_3DENTITY, "created-rollback",
                  (nmo_guid_t){0, 0}, &rollback_id, NULL));
    ASSERT_TRUE(rollback_id != 0);
    ASSERT_EQ(NMO_OK, nmo_document_edit_track_created_object(rollback_edit, rollback_id));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, rollback_id));
    rollback_document_edit_scope(&rollback_edit_scope);
    ASSERT_NULL(nmo_object_repository_find_by_id(repo, rollback_id));

    document_edit_scope_t commit_edit_scope = {0};

    nmo_document_edit_t *commit_edit = NULL;
    nmo_object_id_t commit_id = 0;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "created commit", &commit_edit_scope, &commit_edit));
    ASSERT_EQ(NMO_OK,
              nmo_document_internal_create_object(
                  document, NMO_CID_3DENTITY, "created-commit",
                  (nmo_guid_t){0, 0}, &commit_id, NULL));
    ASSERT_TRUE(commit_id != 0);
    ASSERT_EQ(NMO_OK, nmo_document_edit_track_created_object(commit_edit, commit_id));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&commit_edit_scope));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, commit_id));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, snapshot_object_chunk_rollback_restores_previous_chunk) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t object_id = 0;
    create_object_or_fail(document, NMO_CID_MESH, "mesh", &object_id);
    nmo_object_t *object = nmo_object_repository_find_by_id(repo, object_id);
    ASSERT_NOT_NULL(object);

    nmo_arena_t *arena = nmo_document_internal_arena(document);
    nmo_chunk_t *old_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(old_chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(old_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(old_chunk, 0x11111111u));
    nmo_chunk_close(old_chunk);
    ASSERT_EQ(NMO_OK, nmo_object_set_chunk(object, old_chunk));

    document_edit_scope_t edit_scope = {0};

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "chunk rollback", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_document_edit_snapshot_object_chunk(edit, object_id));

    nmo_chunk_t *new_chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(new_chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(new_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(new_chunk, 0x22222222u));
    nmo_chunk_close(new_chunk);
    ASSERT_EQ(NMO_OK, nmo_object_set_chunk(object, new_chunk));
    rollback_document_edit_scope(&edit_scope);

    nmo_chunk_t *restored = nmo_object_get_chunk(object);
    ASSERT_NOT_NULL(restored);
    size_t data_size = 0;
    const uint32_t *data = (const uint32_t *)nmo_chunk_get_data(restored, &data_size);
    ASSERT_NOT_NULL(data);
    ASSERT_EQ(sizeof(uint32_t), data_size);
    ASSERT_EQ(0x11111111u, data[0]);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, snapshot_object_chunk_rollback_restores_null_chunk) {
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t object_id = 0;
    create_object_or_fail(document, NMO_CID_MESH, "mesh", &object_id);
    nmo_object_t *object = nmo_object_repository_find_by_id(repo, object_id);
    ASSERT_NOT_NULL(object);
    ASSERT_NULL(nmo_object_get_chunk(object));

    document_edit_scope_t edit_scope = {0};

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "chunk null rollback", &edit_scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_document_edit_snapshot_object_chunk(edit, object_id));

    nmo_chunk_t *new_chunk = nmo_chunk_create(nmo_document_internal_arena(document));
    ASSERT_NOT_NULL(new_chunk);
    ASSERT_EQ(NMO_OK, nmo_object_set_chunk(object, new_chunk));
    rollback_document_edit_scope(&edit_scope);

    ASSERT_NULL(nmo_object_get_chunk(object));

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(document_edit, borrowed_pointers_and_generations_across_edit_lifecycle)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    const nmo_object_repository_t *repo = nmo_document_get_repository(document);
    ASSERT_NOT_NULL(repo);

    document_edit_scope_t scope = {0};
    nmo_document_edit_t *edit = NULL;
    nmo_object_id_t id_a = 0u;
    nmo_object_create_desc_t desc_a = {
        .class_id = NMO_CID_3DENTITY,
        .name = "OrigName",
        .type_guid = NMO_GUID_NULL,
    };
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "create A", &scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit, &desc_a, &id_a));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&scope));

    uint64_t gen_a = 0u;
    nmo_object_t *ptr_a = nmo_object_repository_lookup_instance(repo, id_a, &gen_a);
    ASSERT_NOT_NULL(ptr_a);
    ASSERT_NE(0u, gen_a);
    ASSERT_TRUE(ptr_a == nmo_object_repository_find_by_id(repo, id_a));
    ASSERT_TRUE(ptr_a == nmo_object_repository_find_by_name(repo, "OrigName"));

    /* Unrelated committed create leaves A's pointer and generation intact. */
    nmo_object_id_t id_b = 0u;
    nmo_object_create_desc_t desc_b = {
        .class_id = NMO_CID_3DENTITY,
        .name = "SiblingB",
        .type_guid = NMO_GUID_NULL,
    };
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "create B", &scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit, &desc_b, &id_b));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&scope));

    uint64_t gen_after_b = 0u;
    ASSERT_TRUE(ptr_a == nmo_object_repository_lookup_instance(repo, id_a, &gen_after_b));
    ASSERT_EQ(gen_a, gen_after_b);

    /* Rolled-back rename keeps name lookup, pointer, and generation valid. */
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "rename rollback", &scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, id_a, "TempName"));
    ASSERT_TRUE(ptr_a == nmo_object_repository_find_by_name(repo, "TempName"));
    rollback_document_edit_scope(&scope);

    uint64_t gen_after_rename_rb = 0u;
    ASSERT_TRUE(ptr_a == nmo_object_repository_find_by_name(repo, "OrigName"));
    ASSERT_NULL(nmo_object_repository_find_by_name(repo, "TempName"));
    ASSERT_TRUE(ptr_a == nmo_object_repository_lookup_instance(repo, id_a, &gen_after_rename_rb));
    ASSERT_EQ(gen_a, gen_after_rename_rb);

    /* Deferred deletion keeps A alive while uncommitted and after rollback. */
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "delete rollback", &scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, &id_a, 1u, NMO_RUNTIME_REQUEST_DEFAULT, NULL));
    uint64_t gen_pending_del = 0u;
    ASSERT_TRUE(ptr_a == nmo_object_repository_lookup_instance(repo, id_a, &gen_pending_del));
    ASSERT_EQ(gen_a, gen_pending_del);
    rollback_document_edit_scope(&scope);

    uint64_t gen_after_del_rb = 0u;
    ASSERT_TRUE(ptr_a == nmo_object_repository_lookup_instance(repo, id_a, &gen_after_del_rb));
    ASSERT_EQ(gen_a, gen_after_del_rb);

    /* Committed deletion invalidates find_by_id, find_by_name, and lookup_instance generation. */
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "delete commit", &scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_destroy(edit, &id_a, 1u, NMO_RUNTIME_REQUEST_DEFAULT, NULL));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&scope));

    uint64_t gen_deleted = 999u;
    ASSERT_NULL(nmo_object_repository_find_by_id(repo, id_a));
    ASSERT_NULL(nmo_object_repository_find_by_name(repo, "OrigName"));
    ASSERT_NULL(nmo_object_repository_lookup_instance(repo, id_a, &gen_deleted));
    ASSERT_EQ(0u, gen_deleted);

    /* Rolled-back creation invalidates transient ID and generation; next create gets a fresh ID. */
    nmo_object_id_t id_c = 0u;
    nmo_object_create_desc_t desc_c = {
        .class_id = NMO_CID_3DENTITY,
        .name = "TransientC",
        .type_guid = NMO_GUID_NULL,
    };
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "create C rollback", &scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit, &desc_c, &id_c));
    uint64_t gen_c = 0u;
    ASSERT_NOT_NULL(nmo_object_repository_lookup_instance(repo, id_c, &gen_c));
    ASSERT_NE(0u, gen_c);
    rollback_document_edit_scope(&scope);

    uint64_t gen_c_after_rb = 999u;
    ASSERT_NULL(nmo_object_repository_lookup_instance(repo, id_c, &gen_c_after_rb));
    ASSERT_EQ(0u, gen_c_after_rb);

    nmo_object_id_t id_d = 0u;
    nmo_object_create_desc_t desc_d = {
        .class_id = NMO_CID_3DENTITY,
        .name = "FreshD",
        .type_guid = NMO_GUID_NULL,
    };
    ASSERT_EQ(NMO_OK, begin_edit_scope(ctx, document, "create D", &scope, &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit, &desc_d, &id_d));
    ASSERT_EQ(NMO_OK, commit_document_edit_scope(&scope));
    ASSERT_NE(id_c, id_d);
    uint64_t gen_d = 0u;
    ASSERT_NOT_NULL(nmo_object_repository_lookup_instance(repo, id_d, &gen_d));
    ASSERT_NE(0u, gen_d);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(document_edit, begin_commit_roundtrip);
REGISTER_TEST(document_edit, rollback_keeps_the_last_error);
REGISTER_TEST(document_edit, file_state_rolls_back_with_the_edit);
REGISTER_TEST(document_edit, copy_rolls_back_and_destroy_waits_for_commit);
REGISTER_TEST(document_edit, rejects_overlapping_edits_for_same_document);
REGISTER_TEST(document_edit, save_never_publishes_a_partly_applied_edit);
REGISTER_TEST(document_edit, set_reference_field_commit_invalidates_ref_graph);
REGISTER_TEST(document_edit, set_fields_uses_explicit_object_type);
REGISTER_TEST(document_edit, set_fields_failure_reclaims_transaction_allocations);
REGISTER_TEST(document_edit, set_reference_field_rollback_restores_without_invalidating_cache);
REGISTER_TEST(document_edit, add_behavior_link_rollback_removes_created_link);
REGISTER_TEST(document_edit, add_behavior_link_commit_invalidates_ref_graph);
REGISTER_TEST(document_edit, remove_behavior_link_rollback_restores_parent_array);
REGISTER_TEST(document_edit, remove_behavior_link_commit_destroys_link);
REGISTER_TEST(document_edit, remove_behavior_link_commit_runs_delete_hooks);
REGISTER_TEST(document_edit, mark_behavior_interface_requires_interface_data);
REGISTER_TEST(document_edit, rename_object_commit_rebuilds_name_index);
REGISTER_TEST(document_edit, rename_object_rollback_restores_name_without_rebuilding_index);
REGISTER_TEST(document_edit, parameter_edit_rollback_restores_buffer);
REGISTER_TEST(document_edit, parameter_write_resizes_string_parameter_and_nul_terminates);
REGISTER_TEST(document_edit, parameter_write_raw_bytes_requires_explicit_resize);
REGISTER_TEST(document_edit, parameter_write_resize_rollback_restores_buffer_size);
REGISTER_TEST(document_edit, parameter_write_writes_object_refs_and_rejects_invalid_text);
REGISTER_TEST(document_edit, parameter_write_writes_manager_refs_and_rejects_invalid_text);
REGISTER_TEST(document_edit, parameter_write_resolves_message_manager_names_with_policy);
REGISTER_TEST(document_edit, message_manager_edit_rejects_truncated_name);
REGISTER_TEST(document_edit, manager_edits_reject_invalid_identifier_links);
REGISTER_TEST(document_edit, manager_edits_reject_cross_section_strings);
REGISTER_TEST(document_edit, manager_edits_classify_invalid_counts);
REGISTER_TEST(document_edit, parameter_write_uses_manager_entry_key_for_lookup);
REGISTER_TEST(document_edit, parameter_write_rejects_unsupported_manager_entry_kind);
REGISTER_TEST(document_edit, parameter_write_accepts_message_manager_guid_option);
REGISTER_TEST(document_edit, parameter_write_creates_attribute_manager_entry_transactionally);
REGISTER_TEST(document_edit, parameter_write_writes_structured_parameter_values);
REGISTER_TEST(document_edit, parameter_write_writes_enum_and_flag_parameter_values);
REGISTER_TEST(document_edit, parameter_bytes_commit_zero_fills_and_rollback_restores);
REGISTER_TEST(document_edit, deferred_destroy_failure_rolls_back_into_live_objects);
REGISTER_TEST(document_edit, parameterout_object_mode_commit_sets_reference);
REGISTER_TEST(document_edit, dataarray_object_cell_commit_and_rollback);
REGISTER_TEST(document_edit, dataarray_parameter_cell_requires_matching_parameter_type);
REGISTER_TEST(document_edit, dataarray_ref_graph_handles_missing_row_metadata);
REGISTER_TEST(document_edit, dataarray_columns_rows_and_parameter_cells);
REGISTER_TEST(document_edit, behavior_graph_flag_rebuilds_behavior_index);
REGISTER_TEST(document_edit, bind_script_uses_explicit_object_types);
REGISTER_TEST(document_edit, rollback_of_state_and_bound_script_keeps_script_list);
REGISTER_TEST(document_edit, add_group_member_commits_and_rolls_back);
REGISTER_TEST(document_edit, apply_edit_flags_accepts_known_flags_and_rejects_unknown);
REGISTER_TEST(document_edit, failed_commit_rolls_back_mutation);
REGISTER_TEST(document_edit, snapshot_bytes_rollback_restores_direct_state);
REGISTER_TEST(document_edit, track_created_object_rollback_removes_and_commit_keeps);
REGISTER_TEST(document_edit, snapshot_object_chunk_rollback_restores_previous_chunk);
REGISTER_TEST(document_edit, snapshot_object_chunk_rollback_restores_null_chunk);
REGISTER_TEST(document_edit, borrowed_pointers_and_generations_across_edit_lifecycle);
TEST_MAIN_END()






