#include "test_framework.h"

#include "edit/nmo_semantic_validator.h"
#include "edit/nmo_edit_plan.h"
#include "edit/nmo_script_edit.h"
#include "runtime/nmo_document.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_data.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_manager_guids.h"
#include "type/nmo_param_guids.h"
#include "object/nmo_statesave_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_behaviorlink_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/nmo_object_repository.h"
#include "type/nmo_operations.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_guids.h"
#include "object/nmo_context.h"
#include "runtime/nmo_workspace.h"
#include "session/nmo_session.h"

#include <string.h>

typedef struct semantic_fixture {
    nmo_context_t *ctx;
    nmo_session_t *session;
    nmo_document_t *document;
    nmo_workspace_t *workspace;
} semantic_fixture_t;

static nmo_edit_handle_ref_t semantic_test_handle_ref(
    size_t operation_index,
    const char *handle_name)
{
    return (nmo_edit_handle_ref_t){
        .has_ref = true,
        .operation_index = operation_index,
        .handle_name = handle_name,
    };
}

static void semantic_fixture_init(semantic_fixture_t *fixture)
{
    memset(fixture, 0, sizeof(*fixture));
    fixture->ctx = nmo_context_create(
        &(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(fixture->ctx);
    fixture->session =
        nmo_session_load(fixture->ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    ASSERT_NOT_NULL(fixture->session);
    ASSERT_EQ(NMO_OK, nmo_session_borrow_document(fixture->session,
                                                  &fixture->document));
    ASSERT_EQ(NMO_OK, nmo_workspace_create(fixture->ctx, fixture->document,
                                           &fixture->workspace));
}

static void semantic_fixture_init_path(semantic_fixture_t *fixture,
                                       const char *path)
{
    memset(fixture, 0, sizeof(*fixture));
    fixture->ctx = nmo_context_create(
        &(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(fixture->ctx);
    fixture->session = nmo_session_load(fixture->ctx, path);
    ASSERT_NOT_NULL(fixture->session);
    ASSERT_EQ(NMO_OK, nmo_session_borrow_document(fixture->session,
                                                  &fixture->document));
    ASSERT_EQ(NMO_OK, nmo_workspace_create(fixture->ctx, fixture->document,
                                           &fixture->workspace));
}

static void semantic_fixture_init_empty(semantic_fixture_t *fixture)
{
    memset(fixture, 0, sizeof(*fixture));
    fixture->ctx = nmo_context_create(
        &(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(fixture->ctx);
    fixture->session = nmo_session_create(fixture->ctx);
    ASSERT_NOT_NULL(fixture->session);
    ASSERT_EQ(NMO_OK, nmo_session_borrow_document(fixture->session,
                                                  &fixture->document));
    ASSERT_EQ(NMO_OK, nmo_workspace_create(fixture->ctx, fixture->document,
                                           &fixture->workspace));
}

static void semantic_fixture_dispose(semantic_fixture_t *fixture)
{
    if (fixture->workspace) {
        nmo_workspace_destroy(fixture->workspace);
    }
    if (fixture->document) {
        nmo_document_release(fixture->document);
    }
    if (fixture->session) {
        nmo_session_close_with_context(fixture->ctx, fixture->session);
        fixture->ctx = NULL;
    }
    if (fixture->ctx) {
        nmo_context_release(fixture->ctx);
    }
    memset(fixture, 0, sizeof(*fixture));
}

static void semantic_create_object(
    semantic_fixture_t *fixture,
    nmo_class_id_t class_id,
    const char *name,
    nmo_object_id_t *out_id)
{
    ASSERT_NOT_NULL(out_id);
    *out_id = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_session_create_object(
                  fixture->session,
                  class_id,
                  name,
                  NMO_GUID_NULL,
                  out_id,
                  NULL));
    ASSERT_TRUE(*out_id != 0u);
}

static void semantic_install_message_manager(
    nmo_session_t *session,
    const char *const *names,
    uint32_t name_count)
{
    nmo_arena_t *arena = nmo_session_get_arena(session);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0x53u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, (int32_t)name_count));
    for (uint32_t i = 0; i < name_count; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_string(chunk, names[i]));
    }
    nmo_chunk_close(chunk);

    nmo_manager_data_t *manager_data =
        (nmo_manager_data_t *)nmo_arena_alloc(
            arena, sizeof(*manager_data), _Alignof(nmo_manager_data_t));
    ASSERT_NOT_NULL(manager_data);
    memset(manager_data, 0, sizeof(*manager_data));
    manager_data->guid = NMO_MANAGER_GUID_MESSAGE;
    manager_data->chunk = chunk;
    manager_data->data_size = (uint32_t)nmo_chunk_get_size(chunk);
    nmo_session_set_manager_data(session, manager_data, 1u);
}

static void semantic_install_attribute_manager(
    nmo_session_t *session,
    const char *category_name,
    const char *attribute_name,
    nmo_guid_t attribute_type_guid,
    uint32_t compatible_class_id,
    uint32_t flags)
{
    nmo_arena_t *arena = nmo_session_get_arena(session);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0x52u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(chunk, category_name));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(chunk, attribute_name));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(chunk, attribute_type_guid));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, (int32_t)compatible_class_id));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, flags));
    nmo_chunk_close(chunk);

    nmo_manager_data_t *manager_data =
        (nmo_manager_data_t *)nmo_arena_alloc(
            arena, sizeof(*manager_data), _Alignof(nmo_manager_data_t));
    ASSERT_NOT_NULL(manager_data);
    memset(manager_data, 0, sizeof(*manager_data));
    manager_data->guid = NMO_MANAGER_GUID_ATTRIBUTE;
    manager_data->chunk = chunk;
    manager_data->data_size = (uint32_t)nmo_chunk_get_size(chunk);
    nmo_session_set_manager_data(session, manager_data, 1u);
}

static void semantic_install_cross_section_manager(
    nmo_session_t *session,
    bool attribute_manager)
{
    nmo_arena_t *arena = nmo_session_get_arena(session);
    ASSERT_NOT_NULL(arena);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        chunk, attribute_manager ? 0x52u : 0x53u));
    if (attribute_manager) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    if (attribute_manager) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 1));
    }
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 8u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(
        chunk, 0x44434241u));
    if (attribute_manager) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(chunk, CKPGUID_FLOAT));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 19));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 5u));
    }
    nmo_chunk_close(chunk);

    nmo_manager_data_t *manager_data =
        (nmo_manager_data_t *)nmo_arena_alloc(
            arena, sizeof(*manager_data), _Alignof(nmo_manager_data_t));
    ASSERT_NOT_NULL(manager_data);
    memset(manager_data, 0, sizeof(*manager_data));
    manager_data->guid = attribute_manager
        ? NMO_MANAGER_GUID_ATTRIBUTE
        : NMO_MANAGER_GUID_MESSAGE;
    manager_data->chunk = chunk;
    manager_data->data_size = (uint32_t)nmo_chunk_get_size(chunk);
    nmo_session_set_manager_data(session, manager_data, 1u);
}

static const nmo_behavior_semantic_risk_t *find_risk(
    const nmo_behavior_semantic_risk_t *risks,
    size_t risk_count,
    const char *code)
{
    for (size_t i = 0; i < risk_count; ++i) {
        if (risks[i].code && strcmp(risks[i].code, code) == 0) {
            return &risks[i];
        }
    }
    return NULL;
}

TEST(semantic_validator, boundary_reports_dangling_delay_and_shared_risks)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_behavior_boundary_control_edge_t control_edge = {
        .link_id = 1001u,
        .activation_delay = 2,
    };
    nmo_behavior_boundary_parameter_edge_t parameter_edge = {
        .source_parameter_id = 2001u,
        .target_parameter_id = 2002u,
        .shared = true,
    };
    nmo_behavior_boundary_t boundary = {
        .behavior_id = 3001u,
        .broken_links = 1u,
        .control_in = &control_edge,
        .control_in_count = 1u,
        .parameter_out = &parameter_edge,
        .parameter_out_count = 1u,
    };

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_boundary(
                  nmo_workspace_get_document(fixture.workspace), &boundary, NULL, 0u, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *dangling =
        find_risk(risks, risk_count, "dangling_boundary");
    ASSERT_NOT_NULL(dangling);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, dangling->severity);
    ASSERT_EQ(3001u, dangling->object_id);

    const nmo_behavior_semantic_risk_t *delay =
        find_risk(risks, risk_count, "activation_delay");
    ASSERT_NOT_NULL(delay);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_WARN, delay->severity);
    ASSERT_EQ(1001u, delay->object_id);

    const nmo_behavior_semantic_risk_t *shared =
        find_risk(risks, risk_count, "shared_parameter");
    ASSERT_NOT_NULL(shared);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_WARN, shared->severity);
    ASSERT_EQ(2002u, shared->object_id);

    nmo_semantic_risks_free(risks);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, detects_message_flow_by_signature_metadata)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_behavior_boundary_t boundary = {
        .behavior_id = 2364u,
    };
    nmo_object_id_t selected_nodes[] = {2233u};
    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_boundary(
                  nmo_workspace_get_document(fixture.workspace),
                  &boundary,
                  selected_nodes,
                  sizeof(selected_nodes) / sizeof(selected_nodes[0]),
                  &risks,
                  &risk_count));

    const nmo_behavior_semantic_risk_t *message =
        find_risk(risks, risk_count, "message_flow");
    ASSERT_NOT_NULL(message);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_WARN, message->severity);
    ASSERT_EQ(2233u, message->object_id);

    nmo_semantic_risks_free(risks);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, detects_missing_symbolic_message_manager_entry)
{
    semantic_fixture_t fixture;
    semantic_fixture_init_empty(&fixture);

    nmo_object_id_t root_id = 0u;
    semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Root", &root_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_node(
                  plan,
                  root_id,
                  nmo_guid_parse("A20E8D5B-DF002150"),
                  "Send Message"));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *risk =
        find_risk(risks, risk_count, "missing_manager_entry");
    ASSERT_NOT_NULL(risk);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, risk->severity);
    ASSERT_EQ(root_id, risk->object_id);
    const nmo_behavior_semantic_risk_t *message_risk =
        find_risk(risks, risk_count, "message_entry_missing");
    ASSERT_NOT_NULL(message_risk);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, message_risk->severity);
    ASSERT_EQ(root_id, message_risk->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, detects_missing_symbolic_message_parameter_value)
{
    semantic_fixture_t fixture;
    semantic_fixture_init_empty(&fixture);

    nmo_object_id_t param_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Message Param",
                           &param_id);
    nmo_object_t *param_obj = nmo_object_repository_find_by_id(
        nmo_session_get_repository(fixture.session), param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_MESSAGE;
    state->mode = CKPARAM_MODE_MANAGER;
    state->has_state = true;
    state->manager_guid = NMO_MANAGER_GUID_MESSAGE;
    state->manager_value = 1u;

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan, param_id, NULL, "MissingLuaMessage", NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *risk =
        find_risk(risks, risk_count, "missing_manager_entry");
    ASSERT_NOT_NULL(risk);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, risk->severity);
    ASSERT_EQ(param_id, risk->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);

    nmo_parameter_write_options_t create_options = {
        .manager_entry.policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING,
    };
    nmo_edit_plan_t *create_plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&create_plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  create_plan, param_id, NULL, "MissingLuaMessage",
                  &create_options));

    risks = NULL;
    risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), create_plan, &risks, &risk_count));
    ASSERT_TRUE(find_risk(risks, risk_count, "missing_manager_entry") == NULL);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(create_plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, rejects_manager_entry_schema_type_mismatch)
{
    semantic_fixture_t fixture;
    semantic_fixture_init_empty(&fixture);

    nmo_object_id_t param_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Message Param",
                           &param_id);
    nmo_object_t *param_obj = nmo_object_repository_find_by_id(
        nmo_session_get_repository(fixture.session), param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_MESSAGE;
    state->mode = CKPARAM_MODE_MANAGER;
    state->has_state = true;
    state->manager_guid = NMO_MANAGER_GUID_MESSAGE;

    nmo_parameter_write_options_t options = {
        .manager_entry = {
            .policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING,
            .schema = NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE,
        },
    };

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan, param_id, NULL, "MissingAttribute", &options));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *risk =
        find_risk(risks, risk_count, "manager_type_mismatch");
    ASSERT_NOT_NULL(risk);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, risk->severity);
    ASSERT_EQ(param_id, risk->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, accepts_attribute_manager_create_schema)
{
    semantic_fixture_t fixture;
    semantic_fixture_init_empty(&fixture);

    nmo_object_id_t param_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Attribute Param",
                           &param_id);
    nmo_object_t *param_obj = nmo_object_repository_find_by_id(
        nmo_session_get_repository(fixture.session), param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_ATTRIBUTE;
    state->mode = CKPARAM_MODE_MANAGER;
    state->has_state = true;
    state->manager_guid = NMO_MANAGER_GUID_ATTRIBUTE;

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

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan, param_id, NULL, "IgnoredValue", &options));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    ASSERT_TRUE(find_risk(risks, risk_count, "unsupported_manager_entry") == NULL);
    ASSERT_TRUE(find_risk(risks, risk_count, "manager_type_mismatch") == NULL);
    ASSERT_TRUE(find_risk(risks, risk_count, "invalid_manager_entry_schema") == NULL);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, rejects_incomplete_attribute_manager_create_schema)
{
    semantic_fixture_t fixture;
    semantic_fixture_init_empty(&fixture);

    nmo_object_id_t param_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Attribute Param",
                           &param_id);
    nmo_object_t *param_obj = nmo_object_repository_find_by_id(
        nmo_session_get_repository(fixture.session), param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_ATTRIBUTE;
    state->mode = CKPARAM_MODE_MANAGER;
    state->has_state = true;
    state->manager_guid = NMO_MANAGER_GUID_ATTRIBUTE;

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
            },
        },
    };

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan, param_id, NULL, "IgnoredValue", &options));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *risk =
        find_risk(risks, risk_count, "invalid_manager_entry_schema");
    ASSERT_NOT_NULL(risk);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, risk->severity);
    ASSERT_EQ(param_id, risk->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, manager_entry_key_drives_attribute_lookup)
{
    semantic_fixture_t fixture;
    semantic_fixture_init_empty(&fixture);
    semantic_install_attribute_manager(
        fixture.session, "Custom", "ExistingAttr", CKPGUID_FLOAT, 19u, 5u);

    nmo_object_id_t param_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Attribute Param",
                           &param_id);
    nmo_object_t *param_obj = nmo_object_repository_find_by_id(
        nmo_session_get_repository(fixture.session), param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_ATTRIBUTE;
    state->mode = CKPARAM_MODE_MANAGER;
    state->has_state = true;
    state->manager_guid = NMO_MANAGER_GUID_ATTRIBUTE;

    nmo_parameter_write_options_t options = {
        .manager_entry = {
            .policy = NMO_MANAGER_ENTRY_POLICY_REQUIRE_EXISTING,
            .schema = NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE,
            .manager_guid = NMO_MANAGER_GUID_ATTRIBUTE,
            .key = "ExistingAttr",
        },
    };
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan, param_id, NULL, "MissingValueButKeyExists", &options));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    ASSERT_TRUE(find_risk(risks, risk_count, "missing_manager_entry") == NULL);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, rejects_manager_entry_schema_guid_mismatch)
{
    semantic_fixture_t fixture;
    semantic_fixture_init_empty(&fixture);

    nmo_object_id_t param_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Message Param",
                           &param_id);
    nmo_object_t *param_obj = nmo_object_repository_find_by_id(
        nmo_session_get_repository(fixture.session), param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_MESSAGE;
    state->mode = CKPARAM_MODE_MANAGER;
    state->has_state = true;
    state->manager_guid = NMO_MANAGER_GUID_MESSAGE;

    nmo_parameter_write_options_t options = {
        .manager_entry = {
            .policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING,
            .schema = NMO_MANAGER_ENTRY_SCHEMA_MESSAGE,
            .manager_guid = NMO_MANAGER_GUID_ATTRIBUTE,
        },
    };
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan, param_id, NULL, "MissingGuidMessage", &options));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *risk =
        find_risk(risks, risk_count, "manager_type_mismatch");
    ASSERT_NOT_NULL(risk);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, risk->severity);
    ASSERT_EQ(param_id, risk->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, rejects_unknown_guid_manager_entry_creation)
{
    semantic_fixture_t fixture;
    semantic_fixture_init_empty(&fixture);

    nmo_object_id_t param_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Message Param",
                           &param_id);
    nmo_object_t *param_obj = nmo_object_repository_find_by_id(
        nmo_session_get_repository(fixture.session), param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_MESSAGE;
    state->mode = CKPARAM_MODE_MANAGER;
    state->has_state = true;
    state->manager_guid = NMO_MANAGER_GUID_MESSAGE;

    nmo_parameter_write_options_t options = {
        .manager_entry = {
            .policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING,
            .schema = NMO_MANAGER_ENTRY_SCHEMA_AUTO,
            .manager_guid = NMO_GUID(0x12345678u, 0x90abcdefu),
        },
    };
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan, param_id, NULL, "MissingUnknownMessage", &options));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *risk =
        find_risk(risks, risk_count, "unknown_manager_create_forbidden");
    ASSERT_NOT_NULL(risk);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, risk->severity);
    ASSERT_EQ(param_id, risk->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, manager_entry_key_drives_message_lookup)
{
    semantic_fixture_t fixture;
    semantic_fixture_init_empty(&fixture);
    const char *messages[] = {"ExistingMessage"};
    semantic_install_message_manager(fixture.session, messages, 1u);

    nmo_object_id_t param_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Message Param",
                           &param_id);
    nmo_object_t *param_obj = nmo_object_repository_find_by_id(
        nmo_session_get_repository(fixture.session), param_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = CKPGUID_MESSAGE;
    state->mode = CKPARAM_MODE_MANAGER;
    state->has_state = true;
    state->manager_guid = NMO_MANAGER_GUID_MESSAGE;

    nmo_parameter_write_options_t options = {
        .manager_entry = {
            .policy = NMO_MANAGER_ENTRY_POLICY_REQUIRE_EXISTING,
            .schema = NMO_MANAGER_ENTRY_SCHEMA_MESSAGE,
            .manager_guid = NMO_MANAGER_GUID_MESSAGE,
            .key = "ExistingMessage",
        },
    };
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan, param_id, NULL, "MissingValueButKeyExists", &options));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    ASSERT_TRUE(find_risk(risks, risk_count, "missing_manager_entry") == NULL);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, detects_missing_symbolic_message_handle_value)
{
    semantic_fixture_t fixture;
    semantic_fixture_init_empty(&fixture);

    nmo_object_id_t root_id = 0u;
    semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Root", &root_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_node_ex(
                  plan,
                  root_id,
                  nmo_guid_parse("A20E8D5B-DF002150"),
                  "Send Message",
                  &(nmo_add_node_options_t){
                      .manager_entry.policy =
                          NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING,
                  }));
    nmo_edit_handle_ref_t message_ref =
        semantic_test_handle_ref(0u, "input_param:Message");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan, 0u, &message_ref,
                  "MissingHandleMessage", NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *risk =
        find_risk(risks, risk_count, "missing_manager_entry");
    ASSERT_NOT_NULL(risk);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, risk->severity);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_rejects_missing_replace_target)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));

    nmo_behavior_replace_bb_desc_t replace = {
        .behavior_id = 0x00FFFFFFu,
        .block_guid = nmo_guid_parse("42414C02-10000002"),
        .name = "Missing Replace Target",
        .block_version = 65536u,
    };
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_replace_bb(plan, &replace));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_NE(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));
    ASSERT_EQ(0u, risk_count);
    ASSERT_TRUE(risks == NULL);

    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_generic_op_risks)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_behavior_link(
                  plan, 6u, 5u, NULL, 2u, NULL, 5u));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_connect_parameter(
                  plan, 0x00FFFFFEu, 0x00FFFFFFu, NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    ASSERT_NOT_NULL(find_risk(risks, risk_count, "activation_delay"));
    const nmo_behavior_semantic_risk_t *dangling =
        find_risk(risks, risk_count, "dangling_reference");
    ASSERT_NOT_NULL(dangling);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, dangling->severity);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_invalid_handle_reference)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_io(
                  plan,
                  6u,
                  NMO_SCRIPT_EDIT_IO_INPUT,
                  "Entry"));
    nmo_edit_handle_ref_t missing_ref =
        semantic_test_handle_ref(0u, "missing_io");
    nmo_edit_handle_ref_t io_ref = semantic_test_handle_ref(0u, "io");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_behavior_link(
                  plan,
                  6u,
                  0u,
                  &missing_ref,
                  0u,
                  &io_ref,
                  0u));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *invalid =
        find_risk(risks, risk_count, "invalid_handle_reference");
    ASSERT_NOT_NULL(invalid);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, invalid->severity);
    ASSERT_EQ(6u, invalid->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_rejects_missing_add_node_child_handle)
{
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init_path(&fixture, NMO_TEST_DATA_FILE("Nop.cmo"));

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_node(
                  plan,
                  6u,
                  nmo_guid_parse("055B29FE-662D5CA0"),
                  "Handle Checked 2D Text"));
    nmo_edit_handle_ref_t missing_ref =
        semantic_test_handle_ref(0u, "input_param:Missing");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan,
                  0u,
                  &missing_ref,
                  "trace",
                  NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *invalid =
        find_risk(risks, risk_count, "invalid_handle_reference");
    ASSERT_NOT_NULL(invalid);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, invalid->severity);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_rejects_parameter_handle_as_control_endpoint)
{
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init_path(&fixture, NMO_TEST_DATA_FILE("Nop.cmo"));

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_node(
                  plan,
                  6u,
                  nmo_guid_parse("055B29FE-662D5CA0"),
                  "Control Handle 2D Text"));
    nmo_edit_handle_ref_t from_ref =
        semantic_test_handle_ref(0u, "input_param:Text");
    nmo_edit_handle_ref_t to_ref =
        semantic_test_handle_ref(0u, "input:On");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_behavior_link(
                  plan,
                  6u,
                  0u,
                  &from_ref,
                  0u,
                  &to_ref,
                  0u));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "control_endpoint_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_rejects_control_handle_as_parameter_reference)
{
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init_path(&fixture, NMO_TEST_DATA_FILE("Nop.cmo"));

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_node(
                  plan,
                  6u,
                  nmo_guid_parse("055B29FE-662D5CA0"),
                  "Parameter Handle 2D Text"));
    nmo_edit_handle_ref_t control_ref =
        semantic_test_handle_ref(0u, "input:On");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan,
                  0u,
                  &control_ref,
                  "trace",
                  NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "parameter_object_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_behavior_owner_type_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_id_t parameter_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Not Behavior", &parameter_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_io(
                  plan,
                  parameter_id,
                  NMO_SCRIPT_EDIT_IO_INPUT,
                  "Entry"));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "behavior_owner_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(parameter_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_behavior_io_type_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_id_t parameter_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Not Behavior IO", &parameter_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_rename_io(plan, parameter_id, "Renamed"));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "behavior_io_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(parameter_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_behavior_node_type_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_id_t root_id = 0u;
    nmo_object_id_t parameter_id = 0u;
    semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Root", &root_id);
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Not Behavior Node", &parameter_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_remove_node(plan, root_id, parameter_id, 0u));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "behavior_node_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(parameter_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_control_endpoint_type_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_id_t root_id = 0u;
    nmo_object_id_t parameter_id = 0u;
    semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Root", &root_id);
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Not IO", &parameter_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_behavior_link(
                  plan,
                  root_id,
                  parameter_id,
                  NULL,
                  parameter_id,
                  NULL,
                  0u));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "control_endpoint_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(parameter_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_control_link_type_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_id_t parameter_id = 0u;
    nmo_object_id_t io_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Not Link", &parameter_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIORIO, "Endpoint", &io_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_rewire_behavior_link(
                  plan,
                  parameter_id,
                  io_id,
                  0u));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "control_link_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(parameter_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_nested_control_endpoint_scope)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_id_t root_id = 0u;
    nmo_object_id_t child_id = 0u;
    nmo_object_id_t grandchild_id = 0u;
    nmo_object_id_t root_io_id = 0u;
    nmo_object_id_t nested_io_id = 0u;
    semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Root", &root_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Child", &child_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Grandchild", &grandchild_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIORIO, "Root IO", &root_io_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIORIO, "Nested IO", &nested_io_id);

    nmo_object_repository_t *repo = nmo_session_get_repository(fixture.session);
    nmo_object_t *root_obj = nmo_object_repository_find_by_id(repo, root_id);
    nmo_object_t *child_obj = nmo_object_repository_find_by_id(repo, child_id);
    nmo_object_t *grandchild_obj = nmo_object_repository_find_by_id(repo, grandchild_id);
    ASSERT_NOT_NULL(root_obj);
    ASSERT_NOT_NULL(child_obj);
    ASSERT_NOT_NULL(grandchild_obj);
    nmo_behavior_state_t *root_state = (nmo_behavior_state_t *)nmo_object_get_state(root_obj);
    nmo_behavior_state_t *child_state = (nmo_behavior_state_t *)nmo_object_get_state(child_obj);
    nmo_behavior_state_t *grandchild_state = (nmo_behavior_state_t *)nmo_object_get_state(grandchild_obj);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(child_state);
    ASSERT_NOT_NULL(grandchild_state);
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_state->sub_behaviors, child_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&child_state->sub_behaviors, grandchild_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_state->inputs, root_io_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&grandchild_state->inputs, nested_io_id, NULL));

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_behavior_link(
                  plan,
                  root_id,
                  root_io_id,
                  NULL,
                  nested_io_id,
                  NULL,
                  0u));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *scope =
        find_risk(risks, risk_count, "control_endpoint_scope_mismatch");
    ASSERT_NOT_NULL(scope);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, scope->severity);
    ASSERT_EQ(nested_io_id, scope->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_unowned_control_endpoint)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_id_t root_id = 0u;
    nmo_object_id_t root_io_id = 0u;
    nmo_object_id_t unowned_io_id = 0u;
    semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Root", &root_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIORIO, "Root IO", &root_io_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIORIO, "Unowned IO", &unowned_io_id);

    nmo_object_repository_t *repo = nmo_session_get_repository(fixture.session);
    nmo_object_t *root_obj = nmo_object_repository_find_by_id(repo, root_id);
    ASSERT_NOT_NULL(root_obj);
    nmo_behavior_state_t *root_state = (nmo_behavior_state_t *)nmo_object_get_state(root_obj);
    ASSERT_NOT_NULL(root_state);
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_state->inputs, root_io_id, NULL));

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_behavior_link(
                  plan,
                  root_id,
                  root_io_id,
                  NULL,
                  unowned_io_id,
                  NULL,
                  0u));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *dangling =
        find_risk(risks, risk_count, "dangling_control_link");
    ASSERT_NOT_NULL(dangling);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, dangling->severity);
    ASSERT_EQ(unowned_io_id, dangling->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_rewire_control_endpoint_scope)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_id_t root_id = 0u;
    nmo_object_id_t child_id = 0u;
    nmo_object_id_t grandchild_id = 0u;
    nmo_object_id_t root_io_id = 0u;
    nmo_object_id_t child_io_id = 0u;
    nmo_object_id_t nested_io_id = 0u;
    nmo_object_id_t link_id = 0u;
    semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Root", &root_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Child", &child_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Grandchild", &grandchild_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIORIO, "Root IO", &root_io_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIORIO, "Child IO", &child_io_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIORIO, "Nested IO", &nested_io_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIORLINK, "Link", &link_id);

    nmo_object_repository_t *repo = nmo_session_get_repository(fixture.session);
    nmo_object_t *root_obj = nmo_object_repository_find_by_id(repo, root_id);
    nmo_object_t *child_obj = nmo_object_repository_find_by_id(repo, child_id);
    nmo_object_t *grandchild_obj = nmo_object_repository_find_by_id(repo, grandchild_id);
    nmo_object_t *link_obj = nmo_object_repository_find_by_id(repo, link_id);
    ASSERT_NOT_NULL(root_obj);
    ASSERT_NOT_NULL(child_obj);
    ASSERT_NOT_NULL(grandchild_obj);
    ASSERT_NOT_NULL(link_obj);
    nmo_behavior_state_t *root_state = (nmo_behavior_state_t *)nmo_object_get_state(root_obj);
    nmo_behavior_state_t *child_state = (nmo_behavior_state_t *)nmo_object_get_state(child_obj);
    nmo_behavior_state_t *grandchild_state = (nmo_behavior_state_t *)nmo_object_get_state(grandchild_obj);
    nmo_behaviorlink_state_t *link_state = (nmo_behaviorlink_state_t *)nmo_object_get_state(link_obj);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(child_state);
    ASSERT_NOT_NULL(grandchild_state);
    ASSERT_NOT_NULL(link_state);
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_state->sub_behaviors, child_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&child_state->sub_behaviors, grandchild_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_state->inputs, root_io_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&child_state->inputs, child_io_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&grandchild_state->inputs, nested_io_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_state->sub_behavior_links, link_id, NULL));
    nmo_behaviorlink_set_in_io_id(link_state, child_io_id);
    nmo_behaviorlink_set_out_io_id(link_state, root_io_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_rewire_behavior_link(
                  plan,
                  link_id,
                  root_io_id,
                  nested_io_id));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *scope =
        find_risk(risks, risk_count, "control_endpoint_scope_mismatch");
    ASSERT_NOT_NULL(scope);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, scope->severity);
    ASSERT_EQ(nested_io_id, scope->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_parameter_type_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_connect_parameter(plan, 13u, 7u, NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "parameter_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(7u, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, cross_section_manager_names_are_missing)
{
    for (size_t attribute_manager = 0u; attribute_manager < 2u;
         ++attribute_manager) {
        semantic_fixture_t fixture;
        semantic_fixture_init_empty(&fixture);
        semantic_install_cross_section_manager(
            fixture.session, attribute_manager != 0u);

        nmo_object_id_t param_id = 0u;
        semantic_create_object(
            &fixture, NMO_CID_PARAMETER, "Manager Param", &param_id);
        nmo_object_t *param_obj = nmo_object_repository_find_by_id(
            nmo_session_get_repository(fixture.session), param_id);
        ASSERT_NOT_NULL(param_obj);
        nmo_parameter_state_t *state =
            nmo_parameter_get_mutable_state(param_obj);
        ASSERT_NOT_NULL(state);
        state->type_guid = attribute_manager != 0u
            ? CKPGUID_ATTRIBUTE
            : CKPGUID_MESSAGE;
        state->mode = CKPARAM_MODE_MANAGER;
        state->has_state = true;
        state->manager_guid = attribute_manager != 0u
            ? NMO_MANAGER_GUID_ATTRIBUTE
            : NMO_MANAGER_GUID_MESSAGE;

        nmo_parameter_write_options_t options = {
            .manager_entry = {
                .policy = NMO_MANAGER_ENTRY_POLICY_REQUIRE_EXISTING,
                .schema = attribute_manager != 0u
                    ? NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE
                    : NMO_MANAGER_ENTRY_SCHEMA_MESSAGE,
                .manager_guid = attribute_manager != 0u
                    ? NMO_MANAGER_GUID_ATTRIBUTE
                    : NMO_MANAGER_GUID_MESSAGE,
                .key = "ABCD",
            },
        };
        nmo_edit_plan_t *plan = NULL;
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(
            plan, param_id, NULL, "ignored", &options));

        nmo_behavior_semantic_risk_t *risks = NULL;
        size_t risk_count = 0u;
        ASSERT_EQ(NMO_OK, nmo_semantic_validate_edit_plan(
            nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));
        ASSERT_NOT_NULL(find_risk(
            risks, risk_count, "missing_manager_entry"));

        nmo_semantic_risks_free(risks);
        nmo_edit_plan_destroy(plan);
        semantic_fixture_dispose(&fixture);
    }
}

TEST(semantic_validator, edit_plan_accepts_explicit_behavior_control_scope)
{
    semantic_fixture_t fixture;
    semantic_fixture_init_empty(&fixture);

    nmo_object_id_t root_id = 0u;
    nmo_object_id_t child_id = 0u;
    nmo_object_id_t root_io_id = 0u;
    nmo_object_id_t child_io_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_session_create_object(
        fixture.session, 0, "Typed root", CKPGUID_BEHAVIOR,
        &root_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_session_create_object(
        fixture.session, 0, "Typed child", CKPGUID_BEHAVIOR,
        &child_id, NULL));
    semantic_create_object(
        &fixture, NMO_CID_BEHAVIORIO, "Root IO", &root_io_id);
    semantic_create_object(
        &fixture, NMO_CID_BEHAVIORIO, "Child IO", &child_io_id);

    nmo_object_repository_t *repo =
        nmo_session_get_repository(fixture.session);
    const nmo_type_registry_t *registry =
        nmo_context_get_type_registry(fixture.ctx);
    nmo_object_t *root_object =
        nmo_object_repository_find_by_id(repo, root_id);
    nmo_object_t *child_object =
        nmo_object_repository_find_by_id(repo, child_id);
    nmo_behavior_state_t *root_state = (nmo_behavior_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, root_object, CKPGUID_BEHAVIOR);
    nmo_behavior_state_t *child_state = (nmo_behavior_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, child_object, CKPGUID_BEHAVIOR);
    ASSERT_NOT_NULL(root_state);
    ASSERT_NOT_NULL(child_state);
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(
        &root_state->sub_behaviors, child_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(
        &root_state->inputs, root_io_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(
        &child_state->outputs, child_io_id, NULL));

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_behavior_link(
                  plan,
                  root_id,
                  child_io_id,
                  NULL,
                  root_io_id,
                  NULL,
                  0u));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));
    ASSERT_NULL(find_risk(
        risks, risk_count, "dangling_control_link"));
    ASSERT_NULL(find_risk(
        risks, risk_count, "control_endpoint_scope_mismatch"));
    ASSERT_NULL(find_risk(
        risks, risk_count, "behavior_owner_type_mismatch"));

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_accepts_explicit_parameter_types)
{
    semantic_fixture_t fixture;
    semantic_fixture_init_empty(&fixture);

    nmo_object_id_t source_id = 0u;
    nmo_object_id_t target_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_session_create_object(
        fixture.session, 0, "Typed source", CKPGUID_PARAMETEROUT,
        &source_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_session_create_object(
        fixture.session, 0, "Typed target", CKPGUID_PARAMETERIN,
        &target_id, NULL));

    nmo_object_repository_t *repo =
        nmo_session_get_repository(fixture.session);
    const nmo_type_registry_t *registry =
        nmo_context_get_type_registry(fixture.ctx);
    nmo_object_t *source_object =
        nmo_object_repository_find_by_id(repo, source_id);
    nmo_object_t *target_object =
        nmo_object_repository_find_by_id(repo, target_id);
    nmo_parameterout_state_t *source_state = (nmo_parameterout_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, source_object, CKPGUID_PARAMETEROUT);
    nmo_parameterin_state_t *target_state = (nmo_parameterin_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, target_object, CKPGUID_PARAMETERIN);
    ASSERT_NOT_NULL(source_state);
    ASSERT_NOT_NULL(target_state);
    source_state->base.type_guid = CKPGUID_INT;
    target_state->type_guid = CKPGUID_INT;

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_connect_parameter(
                  plan, source_id, target_id, NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));
    ASSERT_NULL(find_risk(
        risks, risk_count, "parameter_object_type_mismatch"));
    ASSERT_NULL(find_risk(
        risks, risk_count, "parameter_target_type_mismatch"));
    ASSERT_NULL(find_risk(
        risks, risk_count, "parameter_type_mismatch"));

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_honors_explicit_parameter_type_precedence)
{
    semantic_fixture_t fixture;
    semantic_fixture_init_empty(&fixture);

    nmo_object_id_t object_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_session_create_object(
        fixture.session,
        NMO_CID_PARAMETER,
        "Conflicting parameter type",
        CKPGUID_BEHAVIORIO,
        &object_id,
        NULL));

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_disconnect_parameter(plan, object_id));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));
    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "parameter_object_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(object_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_parameter_type_mismatch_with_target_handle)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_node(
                  plan,
                  6u,
                  nmo_guid_parse("055B29FE-662D5CA0"),
                  "Parameter Target 2D Text"));
    nmo_edit_handle_ref_t target_ref =
        semantic_test_handle_ref(0u, "input_param:Text");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_connect_parameter(
                  plan,
                  13u,
                  0u,
                  &target_ref));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "parameter_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_parameter_object_type_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_id_t behavior_id = 0u;
    semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Not Parameter", &behavior_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_disconnect_parameter(plan, behavior_id));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "parameter_object_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(behavior_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_parameter_target_type_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_id_t source_id = 0u;
    nmo_object_id_t target_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Source", &source_id);
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Not ParameterIn", &target_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_connect_parameter(plan, source_id, target_id, NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "parameter_target_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(target_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_disconnect_parameter_target_type_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_id_t target_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Not ParameterIn", &target_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_disconnect_parameter(plan, target_id));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "parameter_target_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(target_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_value_parameter_type_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_id_t behavior_id = 0u;
    semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Not Value Parameter", &behavior_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan,
                  behavior_id,
                  NULL,
                  "value",
                  NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "parameter_object_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(behavior_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_scene_sensitive_parameter_ref)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_id_t scene_parameter_id = 0u;
    semantic_create_object(
        &fixture, NMO_CID_PARAMETER, "Scene Sensitive Parameter",
        &scene_parameter_id);

    nmo_object_repository_t *repo =
        nmo_session_get_repository(fixture.session);
    ASSERT_NOT_NULL(repo);
    nmo_object_t *parameter_obj =
        nmo_object_repository_find_by_id(repo, scene_parameter_id);
    ASSERT_NOT_NULL(parameter_obj);
    nmo_parameter_state_t *parameter_state =
        (nmo_parameter_state_t *)nmo_object_get_state(parameter_obj);
    ASSERT_NOT_NULL(parameter_state);
    parameter_state->type_guid = CKPGUID_SCENE;

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan,
                  scene_parameter_id,
                  NULL,
                  "Current Scene",
                  NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *scene =
        find_risk(risks, risk_count, "scene_sensitive_reference");
    ASSERT_NOT_NULL(scene);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_WARN, scene->severity);
    ASSERT_EQ(scene_parameter_id, scene->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_operation_type_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_operation(
                  plan,
                  6u,
                  nmo_guid_parse("33CC6B49-3589282B"),
                  13u,
                  NULL,
                  0u,
                  NULL,
                  7u,
                  NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "operation_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(6u, mismatch->object_id);
    const nmo_behavior_semantic_risk_t *signature =
        find_risk(risks, risk_count, "operation_signature_mismatch");
    ASSERT_NOT_NULL(signature);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, signature->severity);
    ASSERT_EQ(6u, signature->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_validates_explicit_operation_state)
{
    semantic_fixture_t fixture;
    semantic_fixture_init_empty(&fixture);

    nmo_object_id_t parameter_id = 0u;
    nmo_object_id_t operation_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_session_create_object(
        fixture.session, 0, "Typed string", CKPGUID_PARAMETER,
        &parameter_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_session_create_object(
        fixture.session, 0, "Typed operation", CKPGUID_PARAMETEROPERATION,
        &operation_id, NULL));

    nmo_object_repository_t *repo =
        nmo_session_get_repository(fixture.session);
    const nmo_type_registry_t *registry =
        nmo_context_get_type_registry(fixture.ctx);
    nmo_object_t *parameter_object =
        nmo_object_repository_find_by_id(repo, parameter_id);
    nmo_object_t *operation_object =
        nmo_object_repository_find_by_id(repo, operation_id);
    nmo_parameter_state_t *parameter_state = (nmo_parameter_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, parameter_object, CKPGUID_PARAMETER);
    nmo_parameteroperation_state_t *operation_state =
        (nmo_parameteroperation_state_t *)
            nmo_type_query_object_get_ancestor_state_by_guid(
                registry, operation_object, CKPGUID_PARAMETEROPERATION);
    ASSERT_NOT_NULL(parameter_state);
    ASSERT_NOT_NULL(operation_state);
    parameter_state->type_guid = CKPGUID_STRING;
    operation_state->operation_guid = NMO_OP_GUID_ADD;

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_rewire_operation(
                  plan,
                  operation_id,
                  NMO_SCRIPT_EDIT_OP_SLOT_IN1,
                  parameter_id,
                  NULL,
                  0u,
                  NULL,
                  0u,
                  NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));
    ASSERT_NULL(find_risk(
        risks, risk_count, "operation_object_type_mismatch"));
    ASSERT_NOT_NULL(find_risk(
        risks, risk_count, "operation_type_mismatch"));

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_operation_type_mismatch_with_handle_refs)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_parameter(
                  plan,
                  6u,
                  NMO_SCRIPT_EDIT_PARAM_IN,
                  CKPGUID_FLOAT,
                  "Handle Float"));
    nmo_edit_handle_ref_t in1_ref =
        semantic_test_handle_ref(0u, "parameter");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_operation(
                  plan,
                  6u,
                  nmo_guid_parse("33CC6B49-3589282B"),
                  0u,
                  &in1_ref,
                  0u,
                  NULL,
                  7u,
                  NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "operation_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(6u, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_operation_type_mismatch_with_node_param_handle)
{
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init_path(&fixture, NMO_TEST_DATA_FILE("Nop.cmo"));

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_node(
                  plan,
                  6u,
                  nmo_guid_parse("055B29FE-662D5CA0"),
                  "Operation Source 2D Text"));
    nmo_edit_handle_ref_t in1_ref =
        semantic_test_handle_ref(0u, "input_param:Text");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_operation(
                  plan,
                  6u,
                  nmo_guid_parse("33CC6B49-3589282B"),
                  0u,
                  &in1_ref,
                  0u,
                  NULL,
                  0u,
                  NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "operation_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_operation_parent_type_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_id_t parameter_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Not Operation Parent", &parameter_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_operation(
                  plan,
                  parameter_id,
                  nmo_guid_parse("33CC6B49-3589282B"),
                  0u,
                  NULL,
                  0u,
                  NULL,
                  0u,
                  NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "behavior_owner_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(parameter_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_operation_object_type_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_id_t parameter_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Not Operation", &parameter_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_operation(plan, parameter_id));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "operation_object_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(parameter_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_rewire_operation_type_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_repository_t *repo =
        nmo_session_get_repository(fixture.session);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t string_parameter_id = 0u;
    nmo_object_id_t operation_id = 0u;
    semantic_create_object(
        &fixture, NMO_CID_PARAMETER, "String Operand", &string_parameter_id);
    semantic_create_object(
        &fixture, NMO_CID_PARAMETEROPERATION, "Add Operation", &operation_id);

    nmo_object_t *parameter_obj =
        nmo_object_repository_find_by_id(repo, string_parameter_id);
    nmo_object_t *operation_obj =
        nmo_object_repository_find_by_id(repo, operation_id);
    ASSERT_NOT_NULL(parameter_obj);
    ASSERT_NOT_NULL(operation_obj);
    nmo_parameter_state_t *parameter_state =
        (nmo_parameter_state_t *)nmo_object_get_state(parameter_obj);
    nmo_parameteroperation_state_t *operation_state =
        (nmo_parameteroperation_state_t *)nmo_object_get_state(operation_obj);
    ASSERT_NOT_NULL(parameter_state);
    ASSERT_NOT_NULL(operation_state);
    parameter_state->type_guid = CKPGUID_STRING;
    operation_state->operation_guid = NMO_OP_GUID_ADD;

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_rewire_operation(
                  plan,
                  operation_id,
                  NMO_SCRIPT_EDIT_OP_SLOT_IN1,
                  string_parameter_id,
                  NULL,
                  0u,
                  NULL,
                  0u,
                  NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "operation_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(operation_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_rewire_operation_existing_slot_dangling)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_repository_t *repo =
        nmo_session_get_repository(fixture.session);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t operation_id = 0u;
    semantic_create_object(
        &fixture, NMO_CID_PARAMETEROPERATION, "Dangling Slot Operation",
        &operation_id);
    nmo_object_t *operation_obj =
        nmo_object_repository_find_by_id(repo, operation_id);
    ASSERT_NOT_NULL(operation_obj);
    nmo_parameteroperation_state_t *operation_state =
        (nmo_parameteroperation_state_t *)nmo_object_get_state(operation_obj);
    ASSERT_NOT_NULL(operation_state);
    operation_state->operation_guid = NMO_OP_GUID_ADD;
    operation_state->has_in1 = 1u;
    nmo_parameteroperation_set_in1_id(operation_state, 999999u);

    nmo_object_id_t out_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Out", &out_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_rewire_operation(
                  plan,
                  operation_id,
                  NMO_SCRIPT_EDIT_OP_SLOT_OUT,
                  0u,
                  NULL,
                  0u,
                  NULL,
                  out_id,
                  NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *dangling =
        find_risk(risks, risk_count, "operation_slot_dangling_reference");
    ASSERT_NOT_NULL(dangling);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, dangling->severity);
    ASSERT_EQ(999999u, dangling->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_rewire_operation_type_mismatch_with_handle_refs)
{
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init_path(&fixture, NMO_TEST_DATA_FILE("Nop.cmo"));

    nmo_object_repository_t *repo =
        nmo_session_get_repository(fixture.session);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t operation_id = 0u;
    semantic_create_object(
        &fixture, NMO_CID_PARAMETEROPERATION, "Add Operation", &operation_id);
    nmo_object_t *operation_obj =
        nmo_object_repository_find_by_id(repo, operation_id);
    ASSERT_NOT_NULL(operation_obj);
    nmo_parameteroperation_state_t *operation_state =
        (nmo_parameteroperation_state_t *)nmo_object_get_state(operation_obj);
    ASSERT_NOT_NULL(operation_state);
    operation_state->operation_guid = NMO_OP_GUID_ADD;

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_parameter(
                  plan,
                  6u,
                  NMO_SCRIPT_EDIT_PARAM_LOCAL,
                  CKPGUID_STRING,
                  "Handle String"));
    nmo_edit_handle_ref_t in1_ref =
        semantic_test_handle_ref(0u, "parameter");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_rewire_operation(
                  plan,
                  operation_id,
                  NMO_SCRIPT_EDIT_OP_SLOT_IN1,
                  0u,
                  &in1_ref,
                  0u,
                  NULL,
                  0u,
                  NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "operation_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(operation_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_data_cell_bounds)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_data_cell(plan, 6093u, 999999u, 1u, "x"));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *bounds =
        find_risk(risks, risk_count, "data_cell_bounds");
    ASSERT_NOT_NULL(bounds);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, bounds->severity);
    ASSERT_EQ(6093u, bounds->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_data_cell_type_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/Balls.nmo");
    semantic_fixture_t fixture;
    semantic_fixture_init_path(&fixture, NMO_TEST_DATA_FILE("Ballance/Balls.nmo"));

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_data_cell(plan, 2261u, 0u, 1u, "not-a-float"));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "data_cell_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(2261u, mismatch->object_id);
    const nmo_behavior_semantic_risk_t *write_site =
        find_risk(risks, risk_count, "write_site_column_type_mismatch");
    ASSERT_NOT_NULL(write_site);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, write_site->severity);
    ASSERT_EQ(2261u, write_site->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_write_site_dataarray_mismatch)
{
    semantic_fixture_t fixture;
    semantic_fixture_init_empty(&fixture);

    nmo_object_id_t behavior_id = 0u;
    semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Not DataArray",
                           &behavior_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_data_cell(plan, behavior_id, 0u, 0u, "x"));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "write_site_dataarray_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(behavior_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_dangling_data_cell_reference)
{
    semantic_fixture_t fixture;
    semantic_fixture_init_empty(&fixture);

    nmo_object_id_t dataarray_id = 0u;
    semantic_create_object(&fixture, NMO_CID_DATAARRAY, "Object Cells", &dataarray_id);

    nmo_object_repository_t *repo =
        nmo_session_get_repository(fixture.session);
    nmo_arena_t *arena = nmo_session_get_arena(fixture.session);
    ASSERT_NOT_NULL(repo);
    ASSERT_NOT_NULL(arena);
    nmo_object_t *data_obj =
        nmo_object_repository_find_by_id(repo, dataarray_id);
    ASSERT_NOT_NULL(data_obj);
    nmo_dataarray_state_t *state =
        (nmo_dataarray_state_t *)nmo_object_get_state(data_obj);
    ASSERT_NOT_NULL(state);
    state->column_count = 1u;
    state->row_count = 1u;
    state->column_formats =
        (nmo_dataarray_column_format_t *)nmo_arena_alloc(
            arena,
            sizeof(nmo_dataarray_column_format_t),
            _Alignof(nmo_dataarray_column_format_t));
    ASSERT_NOT_NULL(state->column_formats);
    state->column_formats[0].name = "object";
    state->column_formats[0].type = CKARRAYTYPE_OBJECT;
    state->column_formats[0].parameter_type_guid = NMO_GUID_NULL;
    state->rows = (nmo_dataarray_row_t *)nmo_arena_alloc(
        arena, sizeof(nmo_dataarray_row_t), _Alignof(nmo_dataarray_row_t));
    ASSERT_NOT_NULL(state->rows);
    state->rows[0].column_count = 1u;
    state->rows[0].cells = (nmo_dataarray_cell_t *)nmo_arena_alloc(
        arena, sizeof(nmo_dataarray_cell_t), _Alignof(nmo_dataarray_cell_t));
    ASSERT_NOT_NULL(state->rows[0].cells);
    memset(state->rows[0].cells, 0, sizeof(nmo_dataarray_cell_t));

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_data_cell(plan, dataarray_id, 0u, 0u, "999999"));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *dangling =
        find_risk(risks, risk_count, "dangling_data_cell_reference");
    ASSERT_NOT_NULL(dangling);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, dangling->severity);
    ASSERT_EQ(dataarray_id, dangling->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_unknown_building_block)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_node(
                  plan,
                  6u,
                  nmo_guid_parse("DEADBEEF-10000000"),
                  "Unknown BB"));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *unknown =
        find_risk(risks, risk_count, "unknown_bb_signature");
    ASSERT_NOT_NULL(unknown);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, unknown->severity);
    ASSERT_EQ(6u, unknown->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_unknown_replace_building_block)
{
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init_path(&fixture, NMO_TEST_DATA_FILE("Nop.cmo"));

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    nmo_behavior_replace_bb_desc_t replace = {
        .behavior_id = 6u,
        .block_guid = nmo_guid_parse("4E4D4F00-00BAD0BB"),
        .name = "Unknown Replace BB",
        .block_version = 65536u,
    };
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_replace_bb(plan, &replace));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *unknown =
        find_risk(risks, risk_count, "unknown_bb_signature");
    ASSERT_NOT_NULL(unknown);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, unknown->severity);
    ASSERT_EQ(6u, unknown->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_targetable_behavior_missing_target)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_repository_t *repo =
        nmo_session_get_repository(fixture.session);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t behavior_id = 0u;
    semantic_create_object(
        &fixture, NMO_CID_BEHAVIOR, "Targetable Without Target", &behavior_id);
    nmo_object_t *behavior_obj =
        nmo_object_repository_find_by_id(repo, behavior_id);
    ASSERT_NOT_NULL(behavior_obj);
    nmo_behavior_state_t *behavior_state =
        (nmo_behavior_state_t *)nmo_object_get_state(behavior_obj);
    ASSERT_NOT_NULL(behavior_state);
    behavior_state->flags |= CKBEHAVIOR_TARGETABLE;
    nmo_behavior_set_target_parameter_id(behavior_state, 0u);

    nmo_behavior_replace_bb_desc_t replace = {
        .behavior_id = behavior_id,
        .block_guid = nmo_guid_parse("055B29FE-662D5CA0"),
        .name = "Replacement 2D Text",
        .block_version = 65536u,
    };

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_replace_bb(plan, &replace));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *missing =
        find_risk(risks, risk_count, "target_parameter_missing");
    ASSERT_NOT_NULL(missing);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, missing->severity);
    ASSERT_EQ(behavior_id, missing->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_target_parameter_class_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_repository_t *repo =
        nmo_session_get_repository(fixture.session);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t behavior_id = 0u;
    nmo_object_id_t target_id = 0u;
    semantic_create_object(
        &fixture, NMO_CID_BEHAVIOR, "Targetable Wrong Target Type",
        &behavior_id);
    semantic_create_object(
        &fixture, NMO_CID_PARAMETERIN, "Wrong Target", &target_id);

    nmo_object_t *behavior_obj =
        nmo_object_repository_find_by_id(repo, behavior_id);
    nmo_object_t *target_obj =
        nmo_object_repository_find_by_id(repo, target_id);
    ASSERT_NOT_NULL(behavior_obj);
    ASSERT_NOT_NULL(target_obj);

    nmo_behavior_state_t *behavior_state =
        (nmo_behavior_state_t *)nmo_object_get_state(behavior_obj);
    nmo_parameterin_state_t *target_state =
        (nmo_parameterin_state_t *)nmo_object_get_state(target_obj);
    ASSERT_NOT_NULL(behavior_state);
    ASSERT_NOT_NULL(target_state);

    behavior_state->flags |= CKBEHAVIOR_TARGETABLE;
    behavior_state->compatible_class_id = NMO_CID_2DENTITY;
    nmo_behavior_set_target_parameter_id(behavior_state, target_id);
    target_state->type_guid = CKPGUID_STRING;

    nmo_behavior_replace_bb_desc_t replace = {
        .behavior_id = behavior_id,
        .block_guid = nmo_guid_parse("055B29FE-662D5CA0"),
        .name = "Replacement 2D Text",
        .block_version = 65536u,
    };

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_replace_bb(plan, &replace));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "target_parameter_class_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(target_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_prototype_save_flags_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_repository_t *repo =
        nmo_session_get_repository(fixture.session);
    ASSERT_NOT_NULL(repo);

    nmo_object_id_t behavior_id = 0u;
    semantic_create_object(
        &fixture, NMO_CID_BEHAVIOR, "BB Save Flags Mismatch",
        &behavior_id);
    nmo_object_t *behavior_obj =
        nmo_object_repository_find_by_id(repo, behavior_id);
    ASSERT_NOT_NULL(behavior_obj);
    nmo_behavior_state_t *behavior_state =
        (nmo_behavior_state_t *)nmo_object_get_state(behavior_obj);
    ASSERT_NOT_NULL(behavior_state);
    behavior_state->flags |= CKBEHAVIOR_BUILDINGBLOCK;
    behavior_state->block_guid = nmo_guid_parse("055B29FE-662D5CA0");
    behavior_state->has_save_flags = true;
    behavior_state->save_flags = CK_STATESAVE_BEHAVIORFLAGS;

    nmo_behavior_replace_bb_desc_t replace = {
        .behavior_id = behavior_id,
        .block_guid = nmo_guid_parse("055B29FE-662D5CA0"),
        .name = "Replacement 2D Text",
        .block_version = 65536u,
    };

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_replace_bb(plan, &replace));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "prototype_save_flags_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_WARN, mismatch->severity);
    ASSERT_EQ(behavior_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_checks_explicit_behavior_prototype)
{
    semantic_fixture_t fixture;
    semantic_fixture_init_empty(&fixture);

    nmo_object_id_t behavior_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_session_create_object(
        fixture.session, 0, "Typed BB", CKPGUID_BEHAVIOR,
        &behavior_id, NULL));

    nmo_object_repository_t *repo =
        nmo_session_get_repository(fixture.session);
    const nmo_type_registry_t *registry =
        nmo_context_get_type_registry(fixture.ctx);
    nmo_object_t *behavior_object =
        nmo_object_repository_find_by_id(repo, behavior_id);
    nmo_behavior_state_t *behavior_state = (nmo_behavior_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, behavior_object, CKPGUID_BEHAVIOR);
    ASSERT_NOT_NULL(behavior_state);
    behavior_state->flags |= CKBEHAVIOR_BUILDINGBLOCK;
    behavior_state->block_guid = nmo_guid_parse("055B29FE-662D5CA0");
    behavior_state->has_save_flags = true;
    behavior_state->save_flags = CK_STATESAVE_BEHAVIORFLAGS;

    nmo_behavior_replace_bb_desc_t replace = {
        .behavior_id = behavior_id,
        .block_guid = nmo_guid_parse("055B29FE-662D5CA0"),
        .name = "Typed replacement",
        .block_version = 65536u,
    };
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_replace_bb(plan, &replace));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));
    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "prototype_save_flags_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(behavior_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_replace_target_type_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_id_t parameter_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Not Replace Target", &parameter_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    nmo_behavior_replace_bb_desc_t replace = {
        .behavior_id = parameter_id,
        .block_guid = nmo_guid_parse("055B29FE-662D5CA0"),
        .name = "Replace Non Behavior",
        .block_version = 65536u,
    };
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_replace_bb(plan, &replace));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *mismatch =
        find_risk(risks, risk_count, "behavior_owner_type_mismatch");
    ASSERT_NOT_NULL(mismatch);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, mismatch->severity);
    ASSERT_EQ(parameter_id, mismatch->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_interface_policy_risk)
{
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init_path(
        &fixture,
        NMO_TEST_DATA_FILE("BBSamples/Collisions/Prevent Collision.cmo"));

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_interface_policy(
                  plan,
                  253u,
                  NMO_SCRIPT_EDIT_INTERFACE_CANONICALIZE));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *interface_risk =
        find_risk(risks, risk_count, "interface_chunk_policy");
    ASSERT_NOT_NULL(interface_risk);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_WARN, interface_risk->severity);
    ASSERT_EQ(253u, interface_risk->object_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_probe_analysis_safety_risk)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));

    nmo_probe_selector_result_t analysis;
    nmo_probe_selector_result_init(&analysis);
    analysis.mode = NMO_PROBE_SELECTOR_MODE_EXPLICIT_LINK;
    analysis.status = NMO_PROBE_SELECTOR_STATUS_UNSAFE;
    snprintf(analysis.rejection_code,
             sizeof(analysis.rejection_code),
             "%s",
             "unsafe_probe_insertion");
    analysis.selected_link_id = 3874u;
    ASSERT_EQ(NMO_OK,
              nmo_probe_selector_result_add_candidate(
                  &analysis,
                  &(nmo_probe_selector_candidate_t){
                      .link_id = 3874u,
                      .boundary_behavior_id = 3880u,
                      .rejection_code = "cross_boundary",
                      .role = NMO_PROBE_CANDIDATE_DATA_WRITE_LINK,
                  }));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_set_probe_selector_analysis(plan, &analysis));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));
    const nmo_behavior_semantic_risk_t *risk =
        find_risk(risks, risk_count, "probe_insertion_unsafe");
    ASSERT_NOT_NULL(risk);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, risk->severity);
    ASSERT_EQ(3874u, risk->object_id);

    nmo_semantic_risks_free(risks);
    nmo_probe_analysis_dispose(&analysis);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_probe_analysis_type_mismatch)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));

    nmo_probe_selector_result_t analysis;
    nmo_probe_selector_result_init(&analysis);
    analysis.mode = NMO_PROBE_SELECTOR_MODE_EXPLICIT_OPERATION;
    analysis.status = NMO_PROBE_SELECTOR_STATUS_UNSAFE;
    snprintf(analysis.rejection_code,
             sizeof(analysis.rejection_code),
             "%s",
             "type_mismatch");
    analysis.selected_operation_id = 3791u;
    ASSERT_EQ(NMO_OK,
              nmo_probe_selector_result_add_candidate(
                  &analysis,
                  &(nmo_probe_selector_candidate_t){
                      .operation_id = 3791u,
                      .value_parameter_id = 3717u,
                      .dataarray_id = 6067u,
                      .column_type_guid = CKPGUID_INT,
                      .rejection_code = "type_mismatch",
                      .role = NMO_PROBE_CANDIDATE_DATA_WRITE_OPERATION,
                  }));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_set_probe_selector_analysis(plan, &analysis));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count));

    const nmo_behavior_semantic_risk_t *risk =
        find_risk(risks, risk_count, "write_site_column_type_mismatch");
    ASSERT_NOT_NULL(risk);
    ASSERT_EQ(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, risk->severity);
    ASSERT_EQ(3791u, risk->object_id);

    nmo_semantic_risks_free(risks);
    nmo_probe_analysis_dispose(&analysis);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_rejects_conflicting_probe_safe_insertion)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));

    nmo_probe_selector_result_t analysis;
    nmo_probe_selector_result_init(&analysis);
    analysis.mode = NMO_PROBE_SELECTOR_MODE_AUTO;
    analysis.status = NMO_PROBE_SELECTOR_STATUS_SELECTED;
    analysis.selected_node_id = 1667u;
    analysis.safe_insertion.selected = true;
    analysis.safe_insertion.selected_node_id = 1668u;
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_set_probe_selector_analysis(plan, &analysis));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_TRUE(nmo_semantic_validate_edit_plan(
                    nmo_workspace_get_document(fixture.workspace), plan, &risks, &risk_count) != NMO_OK);
    ASSERT_NULL(risks);
    ASSERT_EQ(0u, risk_count);

    nmo_probe_analysis_dispose(&analysis);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(semantic_validator, boundary_reports_dangling_delay_and_shared_risks);
    REGISTER_TEST(semantic_validator, detects_message_flow_by_signature_metadata);
REGISTER_TEST(semantic_validator, detects_missing_symbolic_message_manager_entry);
REGISTER_TEST(semantic_validator, detects_missing_symbolic_message_parameter_value);
REGISTER_TEST(semantic_validator, rejects_manager_entry_schema_type_mismatch);
REGISTER_TEST(semantic_validator, accepts_attribute_manager_create_schema);
REGISTER_TEST(semantic_validator, rejects_incomplete_attribute_manager_create_schema);
REGISTER_TEST(semantic_validator, manager_entry_key_drives_attribute_lookup);
REGISTER_TEST(semantic_validator, rejects_manager_entry_schema_guid_mismatch);
REGISTER_TEST(semantic_validator, rejects_unknown_guid_manager_entry_creation);
REGISTER_TEST(semantic_validator, manager_entry_key_drives_message_lookup);
REGISTER_TEST(semantic_validator, cross_section_manager_names_are_missing);
REGISTER_TEST(semantic_validator, detects_missing_symbolic_message_handle_value);
    REGISTER_TEST(semantic_validator, edit_plan_rejects_missing_replace_target);
    REGISTER_TEST(semantic_validator, edit_plan_reports_generic_op_risks);
    REGISTER_TEST(semantic_validator, edit_plan_reports_invalid_handle_reference);
    REGISTER_TEST(semantic_validator, edit_plan_rejects_missing_add_node_child_handle);
    REGISTER_TEST(semantic_validator, edit_plan_rejects_parameter_handle_as_control_endpoint);
    REGISTER_TEST(semantic_validator, edit_plan_rejects_control_handle_as_parameter_reference);
    REGISTER_TEST(semantic_validator, edit_plan_reports_behavior_owner_type_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_reports_behavior_io_type_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_reports_behavior_node_type_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_reports_control_endpoint_type_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_reports_control_link_type_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_reports_nested_control_endpoint_scope);
    REGISTER_TEST(semantic_validator, edit_plan_accepts_explicit_behavior_control_scope);
    REGISTER_TEST(semantic_validator, edit_plan_reports_unowned_control_endpoint);
    REGISTER_TEST(semantic_validator, edit_plan_reports_rewire_control_endpoint_scope);
    REGISTER_TEST(semantic_validator, edit_plan_reports_parameter_type_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_accepts_explicit_parameter_types);
    REGISTER_TEST(semantic_validator, edit_plan_honors_explicit_parameter_type_precedence);
    REGISTER_TEST(semantic_validator, edit_plan_reports_parameter_type_mismatch_with_target_handle);
    REGISTER_TEST(semantic_validator, edit_plan_reports_parameter_object_type_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_reports_parameter_target_type_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_reports_disconnect_parameter_target_type_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_reports_value_parameter_type_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_reports_scene_sensitive_parameter_ref);
    REGISTER_TEST(semantic_validator, edit_plan_reports_operation_type_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_validates_explicit_operation_state);
    REGISTER_TEST(semantic_validator, edit_plan_reports_operation_type_mismatch_with_handle_refs);
    REGISTER_TEST(semantic_validator, edit_plan_reports_operation_type_mismatch_with_node_param_handle);
    REGISTER_TEST(semantic_validator, edit_plan_reports_operation_parent_type_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_reports_operation_object_type_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_reports_rewire_operation_type_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_reports_rewire_operation_existing_slot_dangling);
    REGISTER_TEST(semantic_validator, edit_plan_reports_rewire_operation_type_mismatch_with_handle_refs);
    REGISTER_TEST(semantic_validator, edit_plan_reports_data_cell_bounds);
    REGISTER_TEST(semantic_validator, edit_plan_reports_data_cell_type_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_reports_write_site_dataarray_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_reports_dangling_data_cell_reference);
    REGISTER_TEST(semantic_validator, edit_plan_reports_unknown_building_block);
    REGISTER_TEST(semantic_validator, edit_plan_reports_unknown_replace_building_block);
    REGISTER_TEST(semantic_validator, edit_plan_reports_targetable_behavior_missing_target);
    REGISTER_TEST(semantic_validator, edit_plan_reports_target_parameter_class_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_reports_prototype_save_flags_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_checks_explicit_behavior_prototype);
    REGISTER_TEST(semantic_validator, edit_plan_reports_replace_target_type_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_reports_interface_policy_risk);
    REGISTER_TEST(semantic_validator, edit_plan_reports_probe_analysis_safety_risk);
    REGISTER_TEST(semantic_validator, edit_plan_reports_probe_analysis_type_mismatch);
    REGISTER_TEST(semantic_validator, edit_plan_rejects_conflicting_probe_safe_insertion);
TEST_MAIN_END()
