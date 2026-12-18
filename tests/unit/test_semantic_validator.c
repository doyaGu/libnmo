#include "test_framework.h"

#include "edit/nmo_semantic_validator.h"
#include "edit/nmo_edit_plan.h"
#include "edit/nmo_script_edit.h"
#include "document/nmo_document.h"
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
#include "../../src/document/document_internal.h"

#include <string.h>

typedef struct semantic_fixture {
    nmo_context_t *ctx;
    nmo_document_t *document;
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

static void semantic_fixture_init_path(semantic_fixture_t *fixture,
                                       const char *path)
{
    memset(fixture, 0, sizeof(*fixture));
    fixture->ctx = nmo_context_create(
        &(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(fixture->ctx);
    fixture->document = path
        ? nmo_document_internal_load(fixture->ctx, path)
        : nmo_document_create(fixture->ctx, NULL);
    ASSERT_NOT_NULL(fixture->document);
}

static void semantic_fixture_init(semantic_fixture_t *fixture)
{
    semantic_fixture_init_path(fixture, NMO_TEST_DATA_FILE("Ballance/base.cmo"));
}

static void semantic_fixture_init_empty(semantic_fixture_t *fixture)
{
    semantic_fixture_init_path(fixture, NULL);
}

static void semantic_fixture_dispose(semantic_fixture_t *fixture)
{
    if (fixture->document) {
        nmo_document_internal_close_with_context(fixture->ctx, fixture->document);
        fixture->ctx = NULL;
    }
    if (fixture->ctx) {
        nmo_context_release(fixture->ctx);
    }
    memset(fixture, 0, sizeof(*fixture));
}

static void semantic_create_object_typed(
    semantic_fixture_t *fixture,
    nmo_class_id_t class_id,
    const char *name,
    nmo_guid_t type_guid,
    nmo_object_id_t *out_id)
{
    ASSERT_NOT_NULL(out_id);
    *out_id = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_document_internal_create_object(
                  fixture->document, class_id, name, type_guid, out_id, NULL));
    ASSERT_TRUE(*out_id != 0u);
}

static void semantic_create_object(
    semantic_fixture_t *fixture,
    nmo_class_id_t class_id,
    const char *name,
    nmo_object_id_t *out_id)
{
    semantic_create_object_typed(fixture, class_id, name, NMO_GUID_NULL, out_id);
}

static void *semantic_object_state(
    semantic_fixture_t *fixture,
    nmo_object_id_t id)
{
    nmo_object_repository_t *repo = nmo_document_internal_repository(fixture->document);
    nmo_object_t *obj = repo ? nmo_object_repository_find_by_id(repo, id) : NULL;
    return obj ? nmo_object_get_state(obj) : NULL;
}

static void *semantic_ancestor_state(
    semantic_fixture_t *fixture,
    nmo_object_id_t id,
    nmo_guid_t guid)
{
    nmo_object_repository_t *repo = nmo_document_internal_repository(fixture->document);
    const nmo_type_registry_t *registry = nmo_context_get_type_registry(fixture->ctx);
    nmo_object_t *obj = repo ? nmo_object_repository_find_by_id(repo, id) : NULL;
    return obj ? nmo_type_query_object_get_ancestor_state_by_guid(registry, obj, guid) : NULL;
}

static void semantic_attach_manager_chunk(
    nmo_document_t *document,
    nmo_guid_t manager_guid,
    nmo_chunk_t *chunk)
{
    nmo_arena_t *arena = nmo_document_internal_arena(document);
    ASSERT_NOT_NULL(arena);
    nmo_manager_data_t *manager_data =
        (nmo_manager_data_t *)nmo_arena_alloc(
            arena, sizeof(*manager_data), _Alignof(nmo_manager_data_t));
    ASSERT_NOT_NULL(manager_data);
    memset(manager_data, 0, sizeof(*manager_data));
    manager_data->guid = manager_guid;
    manager_data->chunk = chunk;
    manager_data->data_size = (uint32_t)nmo_chunk_get_size(chunk);
    nmo_document_internal_set_manager_data(document, manager_data, 1u);
}

static void semantic_install_message_manager(
    nmo_document_t *document,
    const char *const *names,
    uint32_t name_count)
{
    nmo_arena_t *arena = nmo_document_internal_arena(document);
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
    semantic_attach_manager_chunk(document, NMO_MANAGER_GUID_MESSAGE, chunk);
}

static void semantic_install_attribute_manager(
    nmo_document_t *document,
    const char *category_name,
    const char *attribute_name,
    nmo_guid_t attribute_type_guid,
    uint32_t compatible_class_id,
    uint32_t flags)
{
    nmo_arena_t *arena = nmo_document_internal_arena(document);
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
    semantic_attach_manager_chunk(document, NMO_MANAGER_GUID_ATTRIBUTE, chunk);
}

static void semantic_install_cross_section_manager(
    nmo_document_t *document,
    bool attribute_manager)
{
    nmo_arena_t *arena = nmo_document_internal_arena(document);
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
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0x44434241u));
    if (attribute_manager) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(chunk, CKPGUID_FLOAT));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 19));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 5u));
    }
    nmo_chunk_close(chunk);
    semantic_attach_manager_chunk(
        document,
        attribute_manager ? NMO_MANAGER_GUID_ATTRIBUTE : NMO_MANAGER_GUID_MESSAGE,
        chunk);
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

static void assert_risk_present(
    const nmo_behavior_semantic_risk_t *risks,
    size_t risk_count,
    const char *code,
    nmo_behavior_semantic_risk_severity_t severity,
    bool check_object_id,
    nmo_object_id_t expected_object_id)
{
    const nmo_behavior_semantic_risk_t *risk = find_risk(risks, risk_count, code);
    ASSERT_NOT_NULL(risk);
    ASSERT_EQ(severity, risk->severity);
    if (check_object_id) {
        ASSERT_EQ(expected_object_id, risk->object_id);
    }
}

static void validate_plan_expect_risk(
    semantic_fixture_t *fixture,
    nmo_edit_plan_t *plan,
    const char *expected_code,
    nmo_behavior_semantic_risk_severity_t severity,
    bool check_object_id,
    nmo_object_id_t expected_object_id)
{
    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  fixture->document, plan, &risks, &risk_count));
    assert_risk_present(risks, risk_count, expected_code, severity,
                        check_object_id, expected_object_id);
    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
}

static void semantic_create_manager_param(
    semantic_fixture_t *fixture,
    const char *name,
    nmo_guid_t type_guid,
    nmo_guid_t manager_guid,
    uint32_t manager_value,
    nmo_object_id_t *out_id)
{
    semantic_create_object(fixture, NMO_CID_PARAMETER, name, out_id);
    nmo_object_t *param_obj = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(fixture->document), *out_id);
    ASSERT_NOT_NULL(param_obj);
    nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(param_obj);
    ASSERT_NOT_NULL(state);
    state->type_guid = type_guid;
    state->mode = CKPARAM_MODE_MANAGER;
    state->has_state = true;
    state->manager_guid = manager_guid;
    state->manager_value = manager_value;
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
                  fixture.document, &boundary, NULL, 0u, &risks, &risk_count));
    assert_risk_present(risks, risk_count, "dangling_boundary",
                        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, 3001u);
    assert_risk_present(risks, risk_count, "activation_delay",
                        NMO_BEHAVIOR_SEMANTIC_RISK_WARN, true, 1001u);
    assert_risk_present(risks, risk_count, "shared_parameter",
                        NMO_BEHAVIOR_SEMANTIC_RISK_WARN, true, 2002u);

    nmo_semantic_risks_free(risks);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, detects_message_flow_by_signature_metadata)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_behavior_boundary_t boundary = {.behavior_id = 2364u};
    nmo_object_id_t selected_nodes[] = {2233u};
    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_boundary(
                  fixture.document, &boundary, selected_nodes, 1u,
                  &risks, &risk_count));
    assert_risk_present(risks, risk_count, "message_flow",
                        NMO_BEHAVIOR_SEMANTIC_RISK_WARN, true, 2233u);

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
                  plan, root_id, nmo_guid_parse("A20E8D5B-DF002150"),
                  "Send Message"));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  fixture.document, plan, &risks, &risk_count));
    assert_risk_present(risks, risk_count, "missing_manager_entry",
                        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, root_id);
    assert_risk_present(risks, risk_count, "message_entry_missing",
                        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, root_id);

    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

typedef enum manager_setup_kind {
    MGR_SETUP_NONE = 0,
    MGR_SETUP_MESSAGE_EXISTING,
    MGR_SETUP_ATTRIBUTE_EXISTING,
    MGR_SETUP_CROSS_SECTION_MESSAGE,
    MGR_SETUP_CROSS_SECTION_ATTRIBUTE,
} manager_setup_kind_t;

typedef struct manager_param_case {
    manager_setup_kind_t setup;
    bool is_attribute_param;
    uint32_t initial_manager_value;
    const char *value;
    bool use_options;
    nmo_parameter_write_options_t options;
    const char *expected_reject_code;
    const char *absent_codes[3];
} manager_param_case_t;

TEST(semantic_validator, manager_entry_parameter_validation_matrix)
{
    const manager_param_case_t cases[] = {
        /* 1. Missing message value rejected by default */
        {MGR_SETUP_NONE, false, 1u, "MissingLuaMessage", false, {0},
         "missing_manager_entry", {NULL}},
        /* 2. CREATE_MISSING accepts missing message value */
        {MGR_SETUP_NONE, false, 1u, "MissingLuaMessage", true,
         {.manager_entry.policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING},
         NULL, {"missing_manager_entry"}},
        /* 3. Schema type mismatch (attribute schema on message param) */
        {MGR_SETUP_NONE, false, 0u, "MissingAttribute", true,
         {.manager_entry = {
              .policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING,
              .schema = NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE}},
         "manager_type_mismatch", {NULL}},
        /* 4. Complete attribute create schema accepted */
        {MGR_SETUP_NONE, true, 0u, "IgnoredValue", true,
         {.manager_entry = {
              .policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING,
              .schema = NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE,
              .manager_guid = NMO_MANAGER_GUID_ATTRIBUTE,
              .key = "CustomAttr",
              .create = {
                  .enabled = true, .attribute_type_guid = CKPGUID_FLOAT,
                  .category = "Custom", .has_compatible_class_id = true,
                  .compatible_class_id = 19u, .has_flags = true, .flags = 5u}}},
         NULL, {"unsupported_manager_entry", "manager_type_mismatch",
                "invalid_manager_entry_schema"}},
        /* 5. Incomplete attribute create schema rejected */
        {MGR_SETUP_NONE, true, 0u, "IgnoredValue", true,
         {.manager_entry = {
              .policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING,
              .schema = NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE,
              .manager_guid = NMO_MANAGER_GUID_ATTRIBUTE,
              .key = "CustomAttr",
              .create = {.enabled = true, .attribute_type_guid = CKPGUID_FLOAT,
                         .category = "Custom"}}},
         "invalid_manager_entry_schema", {NULL}},
        /* 6. Manager entry key drives attribute lookup */
        {MGR_SETUP_ATTRIBUTE_EXISTING, true, 0u, "MissingValueButKeyExists", true,
         {.manager_entry = {
              .policy = NMO_MANAGER_ENTRY_POLICY_REQUIRE_EXISTING,
              .schema = NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE,
              .manager_guid = NMO_MANAGER_GUID_ATTRIBUTE,
              .key = "ExistingAttr"}},
         NULL, {"missing_manager_entry"}},
        /* 7. Schema GUID mismatch (attribute GUID with message schema) */
        {MGR_SETUP_NONE, false, 0u, "MissingGuidMessage", true,
         {.manager_entry = {
              .policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING,
              .schema = NMO_MANAGER_ENTRY_SCHEMA_MESSAGE,
              .manager_guid = NMO_MANAGER_GUID_ATTRIBUTE}},
         "manager_type_mismatch", {NULL}},
        /* 8. Unknown manager GUID creation forbidden */
        {MGR_SETUP_NONE, false, 0u, "MissingUnknownMessage", true,
         {.manager_entry = {
              .policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING,
              .schema = NMO_MANAGER_ENTRY_SCHEMA_AUTO,
              .manager_guid = NMO_GUID(0x12345678u, 0x90abcdefu)}},
         "unknown_manager_create_forbidden", {NULL}},
        /* 9. Manager entry key drives message lookup */
        {MGR_SETUP_MESSAGE_EXISTING, false, 0u, "MissingValueButKeyExists", true,
         {.manager_entry = {
              .policy = NMO_MANAGER_ENTRY_POLICY_REQUIRE_EXISTING,
              .schema = NMO_MANAGER_ENTRY_SCHEMA_MESSAGE,
              .manager_guid = NMO_MANAGER_GUID_MESSAGE,
              .key = "ExistingMessage"}},
         NULL, {"missing_manager_entry"}},
        /* 10. Cross-section message manager name treated as missing */
        {MGR_SETUP_CROSS_SECTION_MESSAGE, false, 0u, "ignored", true,
         {.manager_entry = {
              .policy = NMO_MANAGER_ENTRY_POLICY_REQUIRE_EXISTING,
              .schema = NMO_MANAGER_ENTRY_SCHEMA_MESSAGE,
              .manager_guid = NMO_MANAGER_GUID_MESSAGE, .key = "ABCD"}},
         "missing_manager_entry", {NULL}},
        /* 11. Cross-section attribute manager name treated as missing */
        {MGR_SETUP_CROSS_SECTION_ATTRIBUTE, true, 0u, "ignored", true,
         {.manager_entry = {
              .policy = NMO_MANAGER_ENTRY_POLICY_REQUIRE_EXISTING,
              .schema = NMO_MANAGER_ENTRY_SCHEMA_ATTRIBUTE,
              .manager_guid = NMO_MANAGER_GUID_ATTRIBUTE, .key = "ABCD"}},
         "missing_manager_entry", {NULL}},
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const manager_param_case_t *tc = &cases[i];
        semantic_fixture_t fixture;
        semantic_fixture_init_empty(&fixture);

        if (tc->setup == MGR_SETUP_MESSAGE_EXISTING) {
            const char *messages[] = {"ExistingMessage"};
            semantic_install_message_manager(fixture.document, messages, 1u);
        } else if (tc->setup == MGR_SETUP_ATTRIBUTE_EXISTING) {
            semantic_install_attribute_manager(
                fixture.document, "Custom", "ExistingAttr", CKPGUID_FLOAT, 19u, 5u);
        } else if (tc->setup == MGR_SETUP_CROSS_SECTION_MESSAGE) {
            semantic_install_cross_section_manager(fixture.document, false);
        } else if (tc->setup == MGR_SETUP_CROSS_SECTION_ATTRIBUTE) {
            semantic_install_cross_section_manager(fixture.document, true);
        }

        nmo_object_id_t param_id = 0u;
        semantic_create_manager_param(
            &fixture,
            tc->is_attribute_param ? "Attribute Param" : "Message Param",
            tc->is_attribute_param ? CKPGUID_ATTRIBUTE : CKPGUID_MESSAGE,
            tc->is_attribute_param ? NMO_MANAGER_GUID_ATTRIBUTE : NMO_MANAGER_GUID_MESSAGE,
            tc->initial_manager_value,
            &param_id);

        nmo_edit_plan_t *plan = NULL;
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK,
                  nmo_edit_plan_add_set_parameter_value(
                      plan, param_id, NULL, tc->value,
                      tc->use_options ? &tc->options : NULL));

        nmo_behavior_semantic_risk_t *risks = NULL;
        size_t risk_count = 0u;
        ASSERT_EQ(NMO_OK,
                  nmo_semantic_validate_edit_plan(
                      fixture.document, plan, &risks, &risk_count));
        if (tc->expected_reject_code) {
            assert_risk_present(risks, risk_count, tc->expected_reject_code,
                                NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
                                true, param_id);
        }
        for (size_t j = 0; j < 3u && tc->absent_codes[j]; ++j) {
            ASSERT_NULL(find_risk(risks, risk_count, tc->absent_codes[j]));
        }

        nmo_semantic_risks_free(risks);
        nmo_edit_plan_destroy(plan);
        semantic_fixture_dispose(&fixture);
    }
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
                  plan, root_id, nmo_guid_parse("A20E8D5B-DF002150"),
                  "Send Message",
                  &(nmo_add_node_options_t){
                      .manager_entry.policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING,
                  }));
    nmo_edit_handle_ref_t message_ref =
        semantic_test_handle_ref(0u, "input_param:Message");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(
                  plan, 0u, &message_ref, "MissingHandleMessage", NULL));

    validate_plan_expect_risk(&fixture, plan, "missing_manager_entry",
                              NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, false, 0u);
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
                  fixture.document, plan, &risks, &risk_count));
    ASSERT_EQ(0u, risk_count);
    ASSERT_NULL(risks);

    nmo_edit_plan_destroy(plan);
    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_generic_and_invalid_handle_risks)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    /* Generic op risks: activation delay + dangling parameter reference */
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_behavior_link(plan, 6u, 5u, NULL, 2u, NULL, 5u));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_connect_parameter(plan, 0x00FFFFFEu, 0x00FFFFFFu, NULL));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(
                  fixture.document, plan, &risks, &risk_count));
    ASSERT_NOT_NULL(find_risk(risks, risk_count, "activation_delay"));
    assert_risk_present(risks, risk_count, "dangling_reference",
                        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, false, 0u);
    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(plan);

    /* Invalid handle reference on behavior link */
    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_io(plan, 6u, NMO_SCRIPT_EDIT_IO_INPUT, "Entry"));
    nmo_edit_handle_ref_t missing_ref = semantic_test_handle_ref(0u, "missing_io");
    nmo_edit_handle_ref_t io_ref = semantic_test_handle_ref(0u, "io");
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_behavior_link(
                  plan, 6u, 0u, &missing_ref, 0u, &io_ref, 0u));
    validate_plan_expect_risk(&fixture, plan, "invalid_handle_reference",
                              NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, 6u);

    semantic_fixture_dispose(&fixture);
}

typedef enum nop_handle_op_kind {
    NOP_OP_SET_PARAM = 0,
    NOP_OP_BEHAVIOR_LINK,
    NOP_OP_ADD_OPERATION,
} nop_handle_op_kind_t;

TEST(semantic_validator, edit_plan_nop_node_handle_validation_matrix)
{
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init_path(&fixture, NMO_TEST_DATA_FILE("Nop.cmo"));

    static const struct {
        nop_handle_op_kind_t kind;
        const char *node_name;
        const char *handle_a;
        const char *handle_b;
        const char *expected_code;
    } cases[] = {
        {
            NOP_OP_SET_PARAM, "Handle Checked 2D Text",
            "input_param:Missing", NULL, "invalid_handle_reference",
        },
        {
            NOP_OP_BEHAVIOR_LINK, "Control Handle 2D Text",
            "input_param:Text", "input:On", "control_endpoint_type_mismatch",
        },
        {
            NOP_OP_SET_PARAM, "Parameter Handle 2D Text",
            "input:On", NULL, "parameter_object_type_mismatch",
        },
        {
            NOP_OP_ADD_OPERATION, "Operation Source 2D Text",
            "input_param:Text", NULL, "operation_type_mismatch",
        },
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        nmo_edit_plan_t *plan = NULL;
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK,
                  nmo_edit_plan_add_node(
                      plan, 6u, nmo_guid_parse("055B29FE-662D5CA0"),
                      cases[i].node_name));
        nmo_edit_handle_ref_t ref_a = semantic_test_handle_ref(0u, cases[i].handle_a);
        if (cases[i].kind == NOP_OP_SET_PARAM) {
            ASSERT_EQ(NMO_OK,
                      nmo_edit_plan_add_set_parameter_value(
                          plan, 0u, &ref_a, "trace", NULL));
        } else if (cases[i].kind == NOP_OP_BEHAVIOR_LINK) {
            nmo_edit_handle_ref_t ref_b = semantic_test_handle_ref(0u, cases[i].handle_b);
            ASSERT_EQ(NMO_OK,
                      nmo_edit_plan_add_behavior_link(
                          plan, 6u, 0u, &ref_a, 0u, &ref_b, 0u));
        } else {
            ASSERT_EQ(NMO_OK,
                      nmo_edit_plan_add_operation(
                          plan, 6u, nmo_guid_parse("33CC6B49-3589282B"),
                          0u, &ref_a, 0u, NULL, 0u, NULL));
        }
        validate_plan_expect_risk(&fixture, plan, cases[i].expected_code,
                                  NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, false, 0u);
    }

    semantic_fixture_dispose(&fixture);
}

typedef enum type_mismatch_op_kind {
    TM_ADD_IO = 0,
    TM_RENAME_IO,
    TM_REMOVE_NODE,
    TM_ADD_LINK,
    TM_REWIRE_LINK,
    TM_DISCONNECT_PARAM_NON_PARAM,
    TM_CONNECT_PARAM_NON_PARAMIN,
    TM_DISCONNECT_PARAM_NON_PARAMIN,
    TM_SET_PARAM_VALUE_NON_PARAM,
    TM_ADD_OPERATION_NON_BEHAVIOR,
    TM_REMOVE_OPERATION_NON_OP,
    TM_REPLACE_BB_NON_BEHAVIOR,
} type_mismatch_op_kind_t;

TEST(semantic_validator, edit_plan_object_type_mismatch_matrix)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_id_t behavior_id = 0u;
    nmo_object_id_t param_a_id = 0u;
    nmo_object_id_t param_b_id = 0u;
    nmo_object_id_t io_id = 0u;
    semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Mismatch Behavior", &behavior_id);
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Mismatch Param A", &param_a_id);
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Mismatch Param B", &param_b_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIORIO, "Mismatch IO", &io_id);

    const struct {
        type_mismatch_op_kind_t kind;
        const char *expected_code;
        nmo_object_id_t expected_object_id;
    } cases[] = {
        {TM_ADD_IO, "behavior_owner_type_mismatch", param_a_id},
        {TM_RENAME_IO, "behavior_io_type_mismatch", param_a_id},
        {TM_REMOVE_NODE, "behavior_node_type_mismatch", param_a_id},
        {TM_ADD_LINK, "control_endpoint_type_mismatch", param_a_id},
        {TM_REWIRE_LINK, "control_link_type_mismatch", param_a_id},
        {TM_DISCONNECT_PARAM_NON_PARAM, "parameter_object_type_mismatch", behavior_id},
        {TM_CONNECT_PARAM_NON_PARAMIN, "parameter_target_type_mismatch", param_b_id},
        {TM_DISCONNECT_PARAM_NON_PARAMIN, "parameter_target_type_mismatch", param_a_id},
        {TM_SET_PARAM_VALUE_NON_PARAM, "parameter_object_type_mismatch", behavior_id},
        {TM_ADD_OPERATION_NON_BEHAVIOR, "behavior_owner_type_mismatch", param_a_id},
        {TM_REMOVE_OPERATION_NON_OP, "operation_object_type_mismatch", param_a_id},
        {TM_REPLACE_BB_NON_BEHAVIOR, "behavior_owner_type_mismatch", param_a_id},
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        nmo_edit_plan_t *plan = NULL;
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        switch (cases[i].kind) {
            case TM_ADD_IO:
                ASSERT_EQ(NMO_OK, nmo_edit_plan_add_io(
                    plan, param_a_id, NMO_SCRIPT_EDIT_IO_INPUT, "Entry"));
                break;
            case TM_RENAME_IO:
                ASSERT_EQ(NMO_OK, nmo_edit_plan_add_rename_io(plan, param_a_id, "Renamed"));
                break;
            case TM_REMOVE_NODE:
                ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_node(plan, behavior_id, param_a_id, 0u));
                break;
            case TM_ADD_LINK:
                ASSERT_EQ(NMO_OK, nmo_edit_plan_add_behavior_link(
                    plan, behavior_id, param_a_id, NULL, param_a_id, NULL, 0u));
                break;
            case TM_REWIRE_LINK:
                ASSERT_EQ(NMO_OK, nmo_edit_plan_add_rewire_behavior_link(
                    plan, param_a_id, io_id, 0u));
                break;
            case TM_DISCONNECT_PARAM_NON_PARAM:
                ASSERT_EQ(NMO_OK, nmo_edit_plan_add_disconnect_parameter(plan, behavior_id));
                break;
            case TM_CONNECT_PARAM_NON_PARAMIN:
                ASSERT_EQ(NMO_OK, nmo_edit_plan_add_connect_parameter(
                    plan, param_a_id, param_b_id, NULL));
                break;
            case TM_DISCONNECT_PARAM_NON_PARAMIN:
                ASSERT_EQ(NMO_OK, nmo_edit_plan_add_disconnect_parameter(plan, param_a_id));
                break;
            case TM_SET_PARAM_VALUE_NON_PARAM:
                ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(
                    plan, behavior_id, NULL, "value", NULL));
                break;
            case TM_ADD_OPERATION_NON_BEHAVIOR:
                ASSERT_EQ(NMO_OK, nmo_edit_plan_add_operation(
                    plan, param_a_id, nmo_guid_parse("33CC6B49-3589282B"),
                    0u, NULL, 0u, NULL, 0u, NULL));
                break;
            case TM_REMOVE_OPERATION_NON_OP:
                ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_operation(plan, param_a_id));
                break;
            case TM_REPLACE_BB_NON_BEHAVIOR: {
                nmo_behavior_replace_bb_desc_t replace = {
                    .behavior_id = param_a_id,
                    .block_guid = nmo_guid_parse("055B29FE-662D5CA0"),
                    .name = "Replace Non Behavior",
                    .block_version = 65536u,
                };
                ASSERT_EQ(NMO_OK, nmo_edit_plan_add_replace_bb(plan, &replace));
                break;
            }
        }
        validate_plan_expect_risk(&fixture, plan, cases[i].expected_code,
                                  NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
                                  true, cases[i].expected_object_id);
    }

    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_control_endpoint_scope_and_ownership)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    nmo_object_id_t root_id = 0u, child_id = 0u, grandchild_id = 0u;
    nmo_object_id_t root_io_id = 0u, child_io_id = 0u, nested_io_id = 0u;
    nmo_object_id_t unowned_io_id = 0u, link_id = 0u;
    semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Root", &root_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Child", &child_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Grandchild", &grandchild_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIORIO, "Root IO", &root_io_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIORIO, "Child IO", &child_io_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIORIO, "Nested IO", &nested_io_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIORIO, "Unowned IO", &unowned_io_id);
    semantic_create_object(&fixture, NMO_CID_BEHAVIORLINK, "Link", &link_id);

    nmo_behavior_state_t *root_st =
        (nmo_behavior_state_t *)semantic_object_state(&fixture, root_id);
    nmo_behavior_state_t *child_st =
        (nmo_behavior_state_t *)semantic_object_state(&fixture, child_id);
    nmo_behavior_state_t *grandchild_st =
        (nmo_behavior_state_t *)semantic_object_state(&fixture, grandchild_id);
    nmo_behaviorlink_state_t *link_st =
        (nmo_behaviorlink_state_t *)semantic_object_state(&fixture, link_id);
    ASSERT_NOT_NULL(root_st);
    ASSERT_NOT_NULL(child_st);
    ASSERT_NOT_NULL(grandchild_st);
    ASSERT_NOT_NULL(link_st);

    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_st->sub_behaviors, child_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&child_st->sub_behaviors, grandchild_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_st->inputs, root_io_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&child_st->inputs, child_io_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&grandchild_st->inputs, nested_io_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_st->sub_behavior_links, link_id, NULL));
    nmo_behaviorlink_set_in_io_id(link_st, child_io_id);
    nmo_behaviorlink_set_out_io_id(link_st, root_io_id);

    /* 1. Nested control endpoint scope mismatch on add_behavior_link */
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_behavior_link(
        plan, root_id, root_io_id, NULL, nested_io_id, NULL, 0u));
    validate_plan_expect_risk(&fixture, plan, "control_endpoint_scope_mismatch",
                              NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, nested_io_id);

    /* 2. Unowned control endpoint reported as dangling_control_link */
    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_behavior_link(
        plan, root_id, root_io_id, NULL, unowned_io_id, NULL, 0u));
    validate_plan_expect_risk(&fixture, plan, "dangling_control_link",
                              NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, unowned_io_id);

    /* 3. Rewire control endpoint into nested grandchild scope */
    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_rewire_behavior_link(
        plan, link_id, root_io_id, nested_io_id));
    validate_plan_expect_risk(&fixture, plan, "control_endpoint_scope_mismatch",
                              NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, nested_io_id);

    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_explicit_type_guid_resolution)
{
    semantic_fixture_t fixture;
    semantic_fixture_init_empty(&fixture);

    /* 1. Accepts explicit CKPGUID_BEHAVIOR control scope */
    {
        nmo_object_id_t root_id = 0u, child_id = 0u, root_io_id = 0u, child_io_id = 0u;
        semantic_create_object_typed(&fixture, 0, "Typed root", CKPGUID_BEHAVIOR, &root_id);
        semantic_create_object_typed(&fixture, 0, "Typed child", CKPGUID_BEHAVIOR, &child_id);
        semantic_create_object(&fixture, NMO_CID_BEHAVIORIO, "Root IO", &root_io_id);
        semantic_create_object(&fixture, NMO_CID_BEHAVIORIO, "Child IO", &child_io_id);

        nmo_behavior_state_t *root_st = (nmo_behavior_state_t *)
            semantic_ancestor_state(&fixture, root_id, CKPGUID_BEHAVIOR);
        nmo_behavior_state_t *child_st = (nmo_behavior_state_t *)
            semantic_ancestor_state(&fixture, child_id, CKPGUID_BEHAVIOR);
        ASSERT_NOT_NULL(root_st);
        ASSERT_NOT_NULL(child_st);
        ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_st->sub_behaviors, child_id, NULL));
        ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&root_st->inputs, root_io_id, NULL));
        ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&child_st->outputs, child_io_id, NULL));

        nmo_edit_plan_t *plan = NULL;
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_behavior_link(
            plan, root_id, child_io_id, NULL, root_io_id, NULL, 0u));

        nmo_behavior_semantic_risk_t *risks = NULL;
        size_t risk_count = 0u;
        ASSERT_EQ(NMO_OK, nmo_semantic_validate_edit_plan(
            fixture.document, plan, &risks, &risk_count));
        ASSERT_NULL(find_risk(risks, risk_count, "dangling_control_link"));
        ASSERT_NULL(find_risk(risks, risk_count, "control_endpoint_scope_mismatch"));
        ASSERT_NULL(find_risk(risks, risk_count, "behavior_owner_type_mismatch"));
        nmo_semantic_risks_free(risks);
        nmo_edit_plan_destroy(plan);
    }

    /* 2. Accepts explicit CKPGUID_PARAMETEROUT -> CKPGUID_PARAMETERIN */
    {
        nmo_object_id_t source_id = 0u, target_id = 0u;
        semantic_create_object_typed(&fixture, 0, "Typed source", CKPGUID_PARAMETEROUT, &source_id);
        semantic_create_object_typed(&fixture, 0, "Typed target", CKPGUID_PARAMETERIN, &target_id);
        nmo_parameterout_state_t *src_st = (nmo_parameterout_state_t *)
            semantic_ancestor_state(&fixture, source_id, CKPGUID_PARAMETEROUT);
        nmo_parameterin_state_t *tgt_st = (nmo_parameterin_state_t *)
            semantic_ancestor_state(&fixture, target_id, CKPGUID_PARAMETERIN);
        ASSERT_NOT_NULL(src_st);
        ASSERT_NOT_NULL(tgt_st);
        src_st->base.type_guid = CKPGUID_INT;
        tgt_st->type_guid = CKPGUID_INT;

        nmo_edit_plan_t *plan = NULL;
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_connect_parameter(plan, source_id, target_id, NULL));

        nmo_behavior_semantic_risk_t *risks = NULL;
        size_t risk_count = 0u;
        ASSERT_EQ(NMO_OK, nmo_semantic_validate_edit_plan(
            fixture.document, plan, &risks, &risk_count));
        ASSERT_NULL(find_risk(risks, risk_count, "parameter_object_type_mismatch"));
        ASSERT_NULL(find_risk(risks, risk_count, "parameter_target_type_mismatch"));
        ASSERT_NULL(find_risk(risks, risk_count, "parameter_type_mismatch"));
        nmo_semantic_risks_free(risks);
        nmo_edit_plan_destroy(plan);
    }

    /* 3. Honors explicit type GUID precedence over class_id */
    {
        nmo_object_id_t object_id = 0u;
        semantic_create_object_typed(&fixture, NMO_CID_PARAMETER,
                                     "Conflicting parameter type",
                                     CKPGUID_BEHAVIORIO, &object_id);
        nmo_edit_plan_t *plan = NULL;
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_disconnect_parameter(plan, object_id));
        validate_plan_expect_risk(&fixture, plan, "parameter_object_type_mismatch",
                                  NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, object_id);
    }

    /* 4. Validates explicit CKPGUID_PARAMETEROPERATION state */
    {
        nmo_object_id_t param_id = 0u, op_id = 0u;
        semantic_create_object_typed(&fixture, 0, "Typed string", CKPGUID_PARAMETER, &param_id);
        semantic_create_object_typed(&fixture, 0, "Typed operation", CKPGUID_PARAMETEROPERATION, &op_id);
        nmo_parameter_state_t *param_st = (nmo_parameter_state_t *)
            semantic_ancestor_state(&fixture, param_id, CKPGUID_PARAMETER);
        nmo_parameteroperation_state_t *op_st = (nmo_parameteroperation_state_t *)
            semantic_ancestor_state(&fixture, op_id, CKPGUID_PARAMETEROPERATION);
        ASSERT_NOT_NULL(param_st);
        ASSERT_NOT_NULL(op_st);
        param_st->type_guid = CKPGUID_STRING;
        op_st->operation_guid = NMO_OP_GUID_ADD;

        nmo_edit_plan_t *plan = NULL;
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_rewire_operation(
            plan, op_id, NMO_SCRIPT_EDIT_OP_SLOT_IN1,
            param_id, NULL, 0u, NULL, 0u, NULL));

        nmo_behavior_semantic_risk_t *risks = NULL;
        size_t risk_count = 0u;
        ASSERT_EQ(NMO_OK, nmo_semantic_validate_edit_plan(
            fixture.document, plan, &risks, &risk_count));
        ASSERT_NULL(find_risk(risks, risk_count, "operation_object_type_mismatch"));
        ASSERT_NOT_NULL(find_risk(risks, risk_count, "operation_type_mismatch"));
        nmo_semantic_risks_free(risks);
        nmo_edit_plan_destroy(plan);
    }

    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_parameter_and_scene_risks)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    /* Direct parameter type mismatch */
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_connect_parameter(plan, 13u, 7u, NULL));
    validate_plan_expect_risk(&fixture, plan, "parameter_type_mismatch",
                              NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, 7u);

    /* Parameter type mismatch with target handle */
    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_node(
        plan, 6u, nmo_guid_parse("055B29FE-662D5CA0"), "Parameter Target 2D Text"));
    nmo_edit_handle_ref_t target_ref = semantic_test_handle_ref(0u, "input_param:Text");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_connect_parameter(plan, 13u, 0u, &target_ref));
    validate_plan_expect_risk(&fixture, plan, "parameter_type_mismatch",
                              NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, false, 0u);

    /* Scene-sensitive parameter reference */
    nmo_object_id_t scene_param_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETER, "Scene Sensitive Parameter",
                           &scene_param_id);
    nmo_parameter_state_t *param_st =
        (nmo_parameter_state_t *)semantic_object_state(&fixture, scene_param_id);
    ASSERT_NOT_NULL(param_st);
    param_st->type_guid = CKPGUID_SCENE;

    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(
        plan, scene_param_id, NULL, "Current Scene", NULL));
    validate_plan_expect_risk(&fixture, plan, "scene_sensitive_reference",
                              NMO_BEHAVIOR_SEMANTIC_RISK_WARN, true, scene_param_id);

    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_operation_signature_and_rewire_risks)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    /* 1. Direct operation type & signature mismatch */
    {
        nmo_edit_plan_t *plan = NULL;
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_operation(
            plan, 6u, nmo_guid_parse("33CC6B49-3589282B"),
            13u, NULL, 0u, NULL, 7u, NULL));
        nmo_behavior_semantic_risk_t *risks = NULL;
        size_t risk_count = 0u;
        ASSERT_EQ(NMO_OK, nmo_semantic_validate_edit_plan(
            fixture.document, plan, &risks, &risk_count));
        assert_risk_present(risks, risk_count, "operation_type_mismatch",
                            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, 6u);
        assert_risk_present(risks, risk_count, "operation_signature_mismatch",
                            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, 6u);
        nmo_semantic_risks_free(risks);
        nmo_edit_plan_destroy(plan);
    }

    /* 2. Operation type mismatch with handle refs */
    {
        nmo_edit_plan_t *plan = NULL;
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(
            plan, 6u, NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_FLOAT, "Handle Float"));
        nmo_edit_handle_ref_t in1_ref = semantic_test_handle_ref(0u, "parameter");
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_operation(
            plan, 6u, nmo_guid_parse("33CC6B49-3589282B"),
            0u, &in1_ref, 0u, NULL, 7u, NULL));
        validate_plan_expect_risk(&fixture, plan, "operation_type_mismatch",
                                  NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, 6u);
    }

    /* 3. Rewire operation type mismatch */
    {
        nmo_object_id_t str_param_id = 0u, op_id = 0u;
        semantic_create_object(&fixture, NMO_CID_PARAMETER, "String Operand", &str_param_id);
        semantic_create_object(&fixture, NMO_CID_PARAMETEROPERATION, "Add Operation", &op_id);
        nmo_parameter_state_t *param_st =
            (nmo_parameter_state_t *)semantic_object_state(&fixture, str_param_id);
        nmo_parameteroperation_state_t *op_st =
            (nmo_parameteroperation_state_t *)semantic_object_state(&fixture, op_id);
        ASSERT_NOT_NULL(param_st);
        ASSERT_NOT_NULL(op_st);
        param_st->type_guid = CKPGUID_STRING;
        op_st->operation_guid = NMO_OP_GUID_ADD;

        nmo_edit_plan_t *plan = NULL;
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_rewire_operation(
            plan, op_id, NMO_SCRIPT_EDIT_OP_SLOT_IN1,
            str_param_id, NULL, 0u, NULL, 0u, NULL));
        validate_plan_expect_risk(&fixture, plan, "operation_type_mismatch",
                                  NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, op_id);
    }

    /* 4. Rewire operation existing slot dangling reference */
    {
        nmo_object_id_t op_id = 0u, out_id = 0u;
        semantic_create_object(&fixture, NMO_CID_PARAMETEROPERATION,
                               "Dangling Slot Operation", &op_id);
        semantic_create_object(&fixture, NMO_CID_PARAMETER, "Out", &out_id);
        nmo_parameteroperation_state_t *op_st =
            (nmo_parameteroperation_state_t *)semantic_object_state(&fixture, op_id);
        ASSERT_NOT_NULL(op_st);
        op_st->operation_guid = NMO_OP_GUID_ADD;
        op_st->has_in1 = 1u;
        nmo_parameteroperation_set_in1_id(op_st, 999999u);

        nmo_edit_plan_t *plan = NULL;
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_rewire_operation(
            plan, op_id, NMO_SCRIPT_EDIT_OP_SLOT_OUT,
            0u, NULL, 0u, NULL, out_id, NULL));
        validate_plan_expect_risk(&fixture, plan, "operation_slot_dangling_reference",
                                  NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, 999999u);
    }

    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_rewire_operation_type_mismatch_with_handle_refs)
{
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init_path(&fixture, NMO_TEST_DATA_FILE("Nop.cmo"));

    nmo_object_id_t op_id = 0u;
    semantic_create_object(&fixture, NMO_CID_PARAMETEROPERATION, "Add Operation", &op_id);
    nmo_parameteroperation_state_t *op_st =
        (nmo_parameteroperation_state_t *)semantic_object_state(&fixture, op_id);
    ASSERT_NOT_NULL(op_st);
    op_st->operation_guid = NMO_OP_GUID_ADD;

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(
        plan, 6u, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_STRING, "Handle String"));
    nmo_edit_handle_ref_t in1_ref = semantic_test_handle_ref(0u, "parameter");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_rewire_operation(
        plan, op_id, NMO_SCRIPT_EDIT_OP_SLOT_IN1,
        0u, &in1_ref, 0u, NULL, 0u, NULL));
    validate_plan_expect_risk(&fixture, plan, "operation_type_mismatch",
                              NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, op_id);

    semantic_fixture_dispose(&fixture);
}

TEST(semantic_validator, edit_plan_reports_data_cell_risks)
{
    /* 1. Out-of-bounds cell on Ballance/base.cmo */
    {
        TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
        semantic_fixture_t fixture;
        semantic_fixture_init(&fixture);
        nmo_edit_plan_t *plan = NULL;
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_data_cell(plan, 6093u, 999999u, 1u, "x"));
        validate_plan_expect_risk(&fixture, plan, "data_cell_bounds",
                                  NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, 6093u);
        semantic_fixture_dispose(&fixture);
    }

    /* 2. Cell value type mismatch + write-site column type mismatch on Balls.nmo */
    {
        TEST_REQUIRE_FIXTURE("Ballance/Balls.nmo");
        semantic_fixture_t fixture;
        semantic_fixture_init_path(&fixture, NMO_TEST_DATA_FILE("Ballance/Balls.nmo"));
        nmo_edit_plan_t *plan = NULL;
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_data_cell(plan, 2261u, 0u, 1u, "not-a-float"));
        nmo_behavior_semantic_risk_t *risks = NULL;
        size_t risk_count = 0u;
        ASSERT_EQ(NMO_OK, nmo_semantic_validate_edit_plan(
            fixture.document, plan, &risks, &risk_count));
        assert_risk_present(risks, risk_count, "data_cell_type_mismatch",
                            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, 2261u);
        assert_risk_present(risks, risk_count, "write_site_column_type_mismatch",
                            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, 2261u);
        nmo_semantic_risks_free(risks);
        nmo_edit_plan_destroy(plan);
        semantic_fixture_dispose(&fixture);
    }

    /* 3. Non-DataArray target + dangling object cell reference on empty doc */
    {
        semantic_fixture_t fixture;
        semantic_fixture_init_empty(&fixture);

        nmo_object_id_t behavior_id = 0u;
        semantic_create_object(&fixture, NMO_CID_BEHAVIOR, "Not DataArray", &behavior_id);
        nmo_edit_plan_t *plan = NULL;
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_data_cell(plan, behavior_id, 0u, 0u, "x"));
        validate_plan_expect_risk(&fixture, plan, "write_site_dataarray_mismatch",
                                  NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, behavior_id);

        nmo_object_id_t dataarray_id = 0u;
        semantic_create_object(&fixture, NMO_CID_DATAARRAY, "Object Cells", &dataarray_id);
        nmo_arena_t *arena = nmo_document_internal_arena(fixture.document);
        nmo_dataarray_state_t *state =
            (nmo_dataarray_state_t *)semantic_object_state(&fixture, dataarray_id);
        ASSERT_NOT_NULL(arena);
        ASSERT_NOT_NULL(state);
        state->column_count = 1u;
        state->row_count = 1u;
        state->column_formats = (nmo_dataarray_column_format_t *)nmo_arena_alloc(
            arena, sizeof(nmo_dataarray_column_format_t),
            _Alignof(nmo_dataarray_column_format_t));
        ASSERT_NOT_NULL(state->column_formats);
        state->column_formats[0] = (nmo_dataarray_column_format_t){
            .name = "object",
            .type = CKARRAYTYPE_OBJECT,
            .parameter_type_guid = NMO_GUID_NULL,
        };
        state->rows = (nmo_dataarray_row_t *)nmo_arena_alloc(
            arena, sizeof(nmo_dataarray_row_t), _Alignof(nmo_dataarray_row_t));
        ASSERT_NOT_NULL(state->rows);
        state->rows[0].column_count = 1u;
        state->rows[0].cells = (nmo_dataarray_cell_t *)nmo_arena_alloc(
            arena, sizeof(nmo_dataarray_cell_t), _Alignof(nmo_dataarray_cell_t));
        ASSERT_NOT_NULL(state->rows[0].cells);
        memset(state->rows[0].cells, 0, sizeof(nmo_dataarray_cell_t));

        plan = NULL;
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_data_cell(plan, dataarray_id, 0u, 0u, "999999"));
        validate_plan_expect_risk(&fixture, plan, "dangling_data_cell_reference",
                                  NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, dataarray_id);
        semantic_fixture_dispose(&fixture);
    }
}

static void validate_replace_bb_expect_risk(
    semantic_fixture_t *fixture,
    nmo_object_id_t behavior_id,
    const char *block_guid_str,
    const char *name,
    const char *expected_code,
    nmo_behavior_semantic_risk_severity_t severity,
    nmo_object_id_t expected_object_id)
{
    nmo_behavior_replace_bb_desc_t replace = {
        .behavior_id = behavior_id,
        .block_guid = nmo_guid_parse(block_guid_str),
        .name = name,
        .block_version = 65536u,
    };
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_replace_bb(plan, &replace));
    validate_plan_expect_risk(fixture, plan, expected_code, severity,
                              true, expected_object_id);
}

TEST(semantic_validator, edit_plan_reports_unknown_building_blocks)
{
    {
        TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
        semantic_fixture_t fixture;
        semantic_fixture_init(&fixture);
        nmo_edit_plan_t *plan = NULL;
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_node(
            plan, 6u, nmo_guid_parse("DEADBEEF-10000000"), "Unknown BB"));
        validate_plan_expect_risk(&fixture, plan, "unknown_bb_signature",
                                  NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, 6u);
        semantic_fixture_dispose(&fixture);
    }

    {
        TEST_REQUIRE_FIXTURE("Nop.cmo");
        semantic_fixture_t fixture;
        semantic_fixture_init_path(&fixture, NMO_TEST_DATA_FILE("Nop.cmo"));
        validate_replace_bb_expect_risk(
            &fixture, 6u, "4E4D4F00-00BAD0BB", "Unknown Replace BB",
            "unknown_bb_signature", NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, 6u);
        semantic_fixture_dispose(&fixture);
    }
}

TEST(semantic_validator, edit_plan_replace_bb_prototype_and_target_matrix)
{
    {
        TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
        semantic_fixture_t fixture;
        semantic_fixture_init(&fixture);

        /* Targetable missing target parameter */
        nmo_object_id_t missing_tgt_id = 0u;
        semantic_create_object(&fixture, NMO_CID_BEHAVIOR,
                               "Targetable Without Target", &missing_tgt_id);
        nmo_behavior_state_t *st =
            (nmo_behavior_state_t *)semantic_object_state(&fixture, missing_tgt_id);
        ASSERT_NOT_NULL(st);
        st->flags |= CKBEHAVIOR_TARGETABLE;
        nmo_behavior_set_target_parameter_id(st, 0u);
        validate_replace_bb_expect_risk(
            &fixture, missing_tgt_id, "055B29FE-662D5CA0", "Replacement 2D Text",
            "target_parameter_missing", NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            missing_tgt_id);

        /* Target parameter class mismatch */
        nmo_object_id_t wrong_tgt_bhv_id = 0u, wrong_tgt_id = 0u;
        semantic_create_object(&fixture, NMO_CID_BEHAVIOR,
                               "Targetable Wrong Target Type", &wrong_tgt_bhv_id);
        semantic_create_object(&fixture, NMO_CID_PARAMETERIN, "Wrong Target", &wrong_tgt_id);
        st = (nmo_behavior_state_t *)semantic_object_state(&fixture, wrong_tgt_bhv_id);
        nmo_parameterin_state_t *tgt_st =
            (nmo_parameterin_state_t *)semantic_object_state(&fixture, wrong_tgt_id);
        ASSERT_NOT_NULL(st);
        ASSERT_NOT_NULL(tgt_st);
        st->flags |= CKBEHAVIOR_TARGETABLE;
        st->compatible_class_id = NMO_CID_2DENTITY;
        nmo_behavior_set_target_parameter_id(st, wrong_tgt_id);
        tgt_st->type_guid = CKPGUID_STRING;
        validate_replace_bb_expect_risk(
            &fixture, wrong_tgt_bhv_id, "055B29FE-662D5CA0", "Replacement 2D Text",
            "target_parameter_class_mismatch", NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            wrong_tgt_id);

        /* Prototype save_flags mismatch */
        nmo_object_id_t save_flags_id = 0u;
        semantic_create_object(&fixture, NMO_CID_BEHAVIOR,
                               "BB Save Flags Mismatch", &save_flags_id);
        st = (nmo_behavior_state_t *)semantic_object_state(&fixture, save_flags_id);
        ASSERT_NOT_NULL(st);
        st->flags |= CKBEHAVIOR_BUILDINGBLOCK;
        st->block_guid = nmo_guid_parse("055B29FE-662D5CA0");
        st->has_save_flags = true;
        st->save_flags = CK_STATESAVE_BEHAVIORFLAGS;
        validate_replace_bb_expect_risk(
            &fixture, save_flags_id, "055B29FE-662D5CA0", "Replacement 2D Text",
            "prototype_save_flags_mismatch", NMO_BEHAVIOR_SEMANTIC_RISK_WARN,
            save_flags_id);

        semantic_fixture_dispose(&fixture);
    }

    /* Explicit CKPGUID_BEHAVIOR prototype save_flags check */
    {
        semantic_fixture_t fixture;
        semantic_fixture_init_empty(&fixture);
        nmo_object_id_t behavior_id = 0u;
        semantic_create_object_typed(&fixture, 0, "Typed BB", CKPGUID_BEHAVIOR, &behavior_id);
        nmo_behavior_state_t *st = (nmo_behavior_state_t *)
            semantic_ancestor_state(&fixture, behavior_id, CKPGUID_BEHAVIOR);
        ASSERT_NOT_NULL(st);
        st->flags |= CKBEHAVIOR_BUILDINGBLOCK;
        st->block_guid = nmo_guid_parse("055B29FE-662D5CA0");
        st->has_save_flags = true;
        st->save_flags = CK_STATESAVE_BEHAVIORFLAGS;
        validate_replace_bb_expect_risk(
            &fixture, behavior_id, "055B29FE-662D5CA0", "Typed replacement",
            "prototype_save_flags_mismatch", NMO_BEHAVIOR_SEMANTIC_RISK_WARN,
            behavior_id);
        semantic_fixture_dispose(&fixture);
    }
}

TEST(semantic_validator, edit_plan_reports_interface_policy_risk)
{
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init_path(
        &fixture, NMO_TEST_DATA_FILE("BBSamples/Collisions/Prevent Collision.cmo"));

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_interface_policy(
                  plan, 253u, NMO_SCRIPT_EDIT_INTERFACE_CANONICALIZE));
    validate_plan_expect_risk(&fixture, plan, "interface_chunk_policy",
                              NMO_BEHAVIOR_SEMANTIC_RISK_WARN, true, 253u);

    semantic_fixture_dispose(&fixture);
}

static void validate_unsafe_probe_candidate(
    semantic_fixture_t *fixture,
    nmo_probe_selector_mode_t mode,
    const char *rejection_code,
    nmo_object_id_t selected_link_id,
    nmo_object_id_t selected_op_id,
    const nmo_probe_selector_candidate_t *candidate,
    const char *expected_risk_code,
    nmo_object_id_t expected_object_id)
{
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    nmo_probe_selector_result_t analysis;
    nmo_probe_selector_result_init(&analysis);
    analysis.mode = mode;
    analysis.status = NMO_PROBE_SELECTOR_STATUS_UNSAFE;
    snprintf(analysis.rejection_code, sizeof(analysis.rejection_code), "%s", rejection_code);
    analysis.selected_link_id = selected_link_id;
    analysis.selected_operation_id = selected_op_id;
    ASSERT_EQ(NMO_OK, nmo_probe_selector_result_add_candidate(&analysis, candidate));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_set_probe_selector_analysis(plan, &analysis));
    validate_plan_expect_risk(fixture, plan, expected_risk_code,
                              NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, true, expected_object_id);
    nmo_probe_analysis_dispose(&analysis);
}

TEST(semantic_validator, edit_plan_reports_probe_analysis_risks)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    semantic_fixture_t fixture;
    semantic_fixture_init(&fixture);

    const nmo_probe_selector_candidate_t link_cand = {
        .link_id = 3874u, .boundary_behavior_id = 3880u,
        .rejection_code = "cross_boundary", .role = NMO_PROBE_CANDIDATE_DATA_WRITE_LINK,
    };
    validate_unsafe_probe_candidate(
        &fixture, NMO_PROBE_SELECTOR_MODE_EXPLICIT_LINK, "unsafe_probe_insertion",
        3874u, 0u, &link_cand, "probe_insertion_unsafe", 3874u);

    const nmo_probe_selector_candidate_t op_cand = {
        .operation_id = 3791u, .value_parameter_id = 3717u, .dataarray_id = 6067u,
        .column_type_guid = CKPGUID_INT, .rejection_code = "type_mismatch",
        .role = NMO_PROBE_CANDIDATE_DATA_WRITE_OPERATION,
    };
    validate_unsafe_probe_candidate(
        &fixture, NMO_PROBE_SELECTOR_MODE_EXPLICIT_OPERATION, "type_mismatch",
        0u, 3791u, &op_cand, "write_site_column_type_mismatch", 3791u);

    /* Conflicting safe_insertion selected node returns validation error */
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    nmo_probe_selector_result_t analysis;
    nmo_probe_selector_result_init(&analysis);
    analysis.mode = NMO_PROBE_SELECTOR_MODE_AUTO;
    analysis.status = NMO_PROBE_SELECTOR_STATUS_SELECTED;
    analysis.selected_node_id = 1667u;
    analysis.safe_insertion.selected = true;
    analysis.safe_insertion.selected_node_id = 1668u;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_set_probe_selector_analysis(plan, &analysis));

    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_NE(NMO_OK, nmo_semantic_validate_edit_plan(
        fixture.document, plan, &risks, &risk_count));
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
    REGISTER_TEST(semantic_validator, manager_entry_parameter_validation_matrix);
    REGISTER_TEST(semantic_validator, detects_missing_symbolic_message_handle_value);
    REGISTER_TEST(semantic_validator, edit_plan_rejects_missing_replace_target);
    REGISTER_TEST(semantic_validator, edit_plan_reports_generic_and_invalid_handle_risks);
    REGISTER_TEST(semantic_validator, edit_plan_nop_node_handle_validation_matrix);
    REGISTER_TEST(semantic_validator, edit_plan_object_type_mismatch_matrix);
    REGISTER_TEST(semantic_validator, edit_plan_reports_control_endpoint_scope_and_ownership);
    REGISTER_TEST(semantic_validator, edit_plan_explicit_type_guid_resolution);
    REGISTER_TEST(semantic_validator, edit_plan_reports_parameter_and_scene_risks);
    REGISTER_TEST(semantic_validator, edit_plan_reports_operation_signature_and_rewire_risks);
    REGISTER_TEST(semantic_validator, edit_plan_reports_rewire_operation_type_mismatch_with_handle_refs);
    REGISTER_TEST(semantic_validator, edit_plan_reports_data_cell_risks);
    REGISTER_TEST(semantic_validator, edit_plan_reports_unknown_building_blocks);
    REGISTER_TEST(semantic_validator, edit_plan_replace_bb_prototype_and_target_matrix);
    REGISTER_TEST(semantic_validator, edit_plan_reports_interface_policy_risk);
    REGISTER_TEST(semantic_validator, edit_plan_reports_probe_analysis_risks);
TEST_MAIN_END()
