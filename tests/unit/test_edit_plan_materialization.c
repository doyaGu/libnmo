/**
 * @file test_edit_plan_materialization.c
 * @brief Edit plan node/building-block prototype materialization, golden shape
 *        comparison, symbolic message defaults, handle wiring, and exact
 *        structure JSON tests.
 */

#include "test_edit_plan_helpers.h"

static void assert_materialized_text_input_source(
    edit_plan_fixture_t *fixture,
    const nmo_edit_report_t *report,
    const void *expected_bytes,
    size_t expected_size)
{
    nmo_object_t *node_obj =
        nmo_object_repository_find_by_id(fixture->repo, report->operations[0].result_id);
    nmo_behavior_state_t *node_state = node_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(node_obj)
        : NULL;
    ASSERT_NOT_NULL(node_state);
    nmo_object_id_t text_in_id =
        find_named_parameter_in_ids(fixture->repo, &node_state->in_parameters, "Text");
    nmo_object_t *text_in_obj =
        nmo_object_repository_find_by_id(fixture->repo, text_in_id);
    nmo_parameterin_state_t *text_in_state = text_in_obj
        ? (nmo_parameterin_state_t *)nmo_object_get_state(text_in_obj)
        : NULL;
    ASSERT_NOT_NULL(text_in_state);
    ASSERT_EQ(report->operations[1].result_id, nmo_parameterin_source_id(text_in_state));

    nmo_object_t *source_obj =
        nmo_object_repository_find_by_id(fixture->repo, nmo_parameterin_source_id(text_in_state));
    nmo_parameter_state_t *source_state = source_obj
        ? nmo_parameter_get_mutable_state(source_obj)
        : NULL;
    ASSERT_NOT_NULL(source_state);
    ASSERT_EQ(CKPARAM_MODE_BUFFER, source_state->mode);
    ASSERT_TRUE(source_state->buffer_data.count >= expected_size);
    ASSERT_EQ(0, memcmp(source_state->buffer_data.data, expected_bytes, expected_size));
}

TEST(edit_plan, executor_adds_node_with_created_object_report) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_node(
        plan, root_id, nmo_guid_parse("055B29FE-662D5CA0"), "Plan 2D Text"));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_OK, report.operations[0].status);
    ASSERT_TRUE(report.operations[0].result_id != 0u);
    ASSERT_TRUE(report.operations[0].handle_count > 1u);
    ASSERT_STR_EQ("node", report.operations[0].handles[0].name);
    ASSERT_EQ(report.operations[0].result_id, report.operations[0].handles[0].id);
    ASSERT_TRUE(report.created_object_count > 1u);
    ASSERT_EQ(report.operations[0].result_id, report.created_objects[0].id);

    const nmo_object_id_t created_node_id = report.operations[0].result_id;
    nmo_object_t *node_obj = nmo_object_repository_find_by_id(fixture.repo, created_node_id);
    nmo_behavior_state_t *node_state = node_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(node_obj)
        : NULL;
    ASSERT_NOT_NULL(node_obj);
    ASSERT_NOT_NULL(node_state);
    ASSERT_EQ(NMO_CID_2DENTITY, node_state->compatible_class_id);

    const nmo_object_id_t target_parameter_id =
        nmo_behavior_target_parameter_id(node_state);
    ASSERT_TRUE(target_parameter_id != 0u);
    ASSERT_TRUE(report_contains_object_id(
        report.created_objects, report.created_object_count, target_parameter_id));
    ASSERT_EQ(target_parameter_id, edit_plan_test_report_handle(&report, 0u, "target"));
    ASSERT_TRUE(edit_plan_test_report_handle(&report, 0u, "input:On") != 0u);
    ASSERT_TRUE(edit_plan_test_report_handle(&report, 0u, "output:Exit On") != 0u);

    const nmo_object_id_t first_input_id = node_state->inputs.count > 0u
        ? nmo_behavior_ref_array_get_id(&node_state->inputs, 0)
        : 0u;
    ASSERT_TRUE(first_input_id != 0u);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_node(plan, root_id, created_node_id, 0u));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_REMOVE_NODE, report.operations[0].kind);
    ASSERT_TRUE(report_contains_object_id(
        report.deleted_objects, report.deleted_object_count, target_parameter_id));
    ASSERT_TRUE(report_contains_object_id(
        report.deleted_objects, report.deleted_object_count, first_input_id));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_materializes_building_block_defaults) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_node(
        plan, root_id, nmo_guid_parse("055B29FE-662D5CA0"), "Defaulted 2D Text"));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);

    nmo_object_t *node_obj =
        nmo_object_repository_find_by_id(fixture.repo, report.operations[0].result_id);
    nmo_behavior_state_t *node_state = node_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(node_obj)
        : NULL;
    ASSERT_NOT_NULL(node_state);

    nmo_object_id_t caret_id =
        find_named_parameter_in_ids(fixture.repo, &node_state->in_parameters, "Caret Size");
    nmo_object_t *caret_obj = nmo_object_repository_find_by_id(fixture.repo, caret_id);
    nmo_parameterin_state_t *caret_state = caret_obj
        ? (nmo_parameterin_state_t *)nmo_object_get_state(caret_obj)
        : NULL;
    ASSERT_NOT_NULL(caret_state);
    nmo_object_id_t source_id = nmo_parameterin_source_id(caret_state);
    ASSERT_TRUE(source_id != 0u);

    nmo_object_t *source_obj = nmo_object_repository_find_by_id(fixture.repo, source_id);
    nmo_parameter_state_t *source_state = source_obj
        ? nmo_parameter_get_mutable_state(source_obj)
        : NULL;
    ASSERT_NOT_NULL(source_state);
    ASSERT_EQ(CKPARAM_MODE_BUFFER, source_state->mode);
    ASSERT_TRUE(source_state->buffer_data.count >= sizeof(float));

    /* "10" in percent units, as CKPercentageStringFunc reads it: 0.1 */
    float caret_value = 0.0f;
    memcpy(&caret_value, source_state->buffer_data.data, sizeof(caret_value));
    ASSERT_TRUE(fabsf(caret_value - 0.1f) < 0.0001f);
    ASSERT_TRUE(report_contains_object_id(
        report.created_objects, report.created_object_count, source_id));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_materializes_targetable_beobject_target) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_node(
        plan, root_id, nmo_guid_parse("18655B3F-68291DC3"), "Plan Output To Console"));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);

    nmo_object_t *node_obj =
        nmo_object_repository_find_by_id(fixture.repo, report.operations[0].result_id);
    nmo_behavior_state_t *node_state = node_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(node_obj)
        : NULL;
    ASSERT_NOT_NULL(node_state);
    ASSERT_EQ(NMO_CID_BEOBJECT, node_state->compatible_class_id);
    ASSERT_TRUE((node_state->flags & CKBEHAVIOR_TARGETABLE) != 0u);
    nmo_object_id_t target_id = nmo_behavior_target_parameter_id(node_state);
    ASSERT_TRUE(target_id != 0u);

    nmo_object_t *target_obj = nmo_object_repository_find_by_id(fixture.repo, target_id);
    nmo_parameterin_state_t *target_state = target_obj
        ? (nmo_parameterin_state_t *)nmo_object_get_state(target_obj)
        : NULL;
    ASSERT_NOT_NULL(target_state);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_BEOBJECT, target_state->type_guid));
    ASSERT_TRUE(report_contains_object_id(
        report.created_objects, report.created_object_count, target_id));
    ASSERT_EQ(target_id, edit_plan_test_report_handle(&report, 0u, "target"));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_materializes_common_building_block_prototypes) {
    static const struct {
        const char *label;
        nmo_guid_t guid;
    } cases[] = {
        {"2D Text", NMO_GUID_INIT(0x055B29FEu, 0x662D5CA0u)},
        {"Output To Console", NMO_GUID_INIT(0x18655B3Fu, 0x68291DC3u)},
        {"Send Message", NMO_GUID_INIT(0xA20E8D5Bu, 0xDF002150u)},
        {"Wait Message", NMO_GUID_INIT(0x4587FFEEu, 0x4587FFDDu)},
        {"Add Row", NMO_GUID_INIT(0x1C7E5DC6u, 0x3F6423C2u)},
        {"Set Cell", NMO_GUID_INIT(0x30ED1C6Du, 0x4A3B7067u)},
        {"Get Cell", NMO_GUID_INIT(0x33B99F51u, 0x07D95C45u)},
        {"Remove Row", NMO_GUID_INIT(0x1FA57136u, 0x14310857u)},
        {"Sort Rows", NMO_GUID_INIT(0x6F623E68u, 0x62BB5A98u)},
        {"Get Current Scene", NMO_GUID_INIT(0x00DC125Fu, 0x592B00A8u)},
        {"Show", NMO_GUID_INIT(0xA85A213Au, 0xEF78D52Au)},
    };

    for (size_t c = 0u; c < sizeof(cases) / sizeof(cases[0]); ++c) {
        edit_plan_fixture_t fixture;
        edit_plan_fixture_init(&fixture);

        const nmo_behavior_proto_t *proto = nmo_behavior_registry_find(
            nmo_context_get_bb_registry(fixture.ctx), cases[c].guid);
        ASSERT_NOT_NULL(proto);
        ASSERT_STR_EQ(cases[c].label, proto->name);

        nmo_object_id_t root_id = 0;
        create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
        const char *const messages[] = {"", "Start", "OnClick"};
        install_message_manager_or_fail(
            fixture.document, messages, (uint32_t)(sizeof(messages) / sizeof(messages[0])));

        nmo_edit_plan_t *plan = NULL;
        nmo_edit_report_t report;
        ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_node(plan, root_id, cases[c].guid, proto->name));

        ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
        ASSERT_TRUE(report.ok);
        ASSERT_EQ(1u, report.operation_count);
        ASSERT_TRUE(report.operations[0].result_id != 0u);
        ASSERT_TRUE(report_contains_object_id(
            report.created_objects, report.created_object_count,
            report.operations[0].result_id));

        nmo_object_t *node_obj = nmo_object_repository_find_by_id(
            fixture.repo, report.operations[0].result_id);
        nmo_behavior_state_t *node_state = node_obj
            ? (nmo_behavior_state_t *)nmo_object_get_state(node_obj)
            : NULL;
        ASSERT_NOT_NULL(node_state);
        ASSERT_TRUE((node_state->flags & CKBEHAVIOR_BUILDINGBLOCK) != 0u);
        ASSERT_TRUE((node_state->flags & CKBEHAVIOR_USEFUNCTION) != 0u);
        ASSERT_TRUE(nmo_guid_equals(proto->guid, node_state->block_guid));
        ASSERT_EQ(proto->version != 0u ? proto->version : 65536u, node_state->block_version);
        ASSERT_EQ(proto->compatible_class_id, node_state->compatible_class_id);

        assert_named_ids_match_strings(
            fixture.repo, &node_state->inputs, proto->inputs, proto->input_count);
        assert_named_ids_match_strings(
            fixture.repo, &node_state->outputs, proto->outputs, proto->output_count);
        assert_param_ids_match_proto(
            &fixture, &node_state->in_parameters, proto->input_params,
            proto->input_param_count, NMO_CID_PARAMETERIN, false, &report);
        assert_param_ids_match_proto(
            &fixture, &node_state->out_parameters, proto->output_params,
            proto->output_param_count, NMO_CID_PARAMETEROUT, false, &report);

        ASSERT_EQ((size_t)(proto->local_param_count + proto->setting_count),
                  node_state->local_parameters.count);
        nmo_array_t local_ids = node_state->local_parameters;
        local_ids.count = proto->local_param_count;
        nmo_array_t setting_ids = node_state->local_parameters;
        setting_ids.data = (void *)(
            NMO_ARRAY_DATA(nmo_behavior_ref_t, &node_state->local_parameters) +
            proto->local_param_count);
        setting_ids.count = proto->setting_count;
        if (proto->local_param_count > 0u) {
            assert_param_ids_match_proto(
                &fixture, &local_ids, proto->local_params, proto->local_param_count,
                NMO_CID_PARAMETERLOCAL, false, &report);
        }
        if (proto->setting_count > 0u) {
            assert_param_ids_match_proto(
                &fixture, &setting_ids, proto->settings, proto->setting_count,
                NMO_CID_PARAMETERLOCAL, true, &report);
        }

        if ((proto->behavior_flags & CKBEHAVIOR_TARGETABLE) != 0u) {
            ASSERT_TRUE(nmo_behavior_target_parameter_id(node_state) != 0u);
            ASSERT_TRUE(report_contains_object_id(
                report.created_objects, report.created_object_count,
                nmo_behavior_target_parameter_id(node_state)));
        } else {
            ASSERT_EQ(0u, nmo_behavior_target_parameter_id(node_state));
        }

        nmo_edit_report_dispose(&report);
        nmo_edit_plan_destroy(plan);
        edit_plan_fixture_dispose(&fixture);
    }
}

TEST(edit_plan, executor_matches_authored_2d_text_golden_shape) {
    TEST_REQUIRE_FIXTURE("Ballance/2D Text.nmo");
    nmo_context_t *golden_ctx = NULL;
    nmo_document_t *golden_document = NULL;
    edit_plan_load_fixture_document(
        NMO_TEST_DATA_FILE("Ballance/2D Text.nmo"), true, &golden_ctx, &golden_document);
    nmo_object_repository_t *golden_repo =
        nmo_document_internal_repository(golden_document);
    ASSERT_NOT_NULL(golden_repo);

    const nmo_guid_t text_guid = NMO_GUID_INIT(0x055B29FEu, 0x662D5CA0u);
    nmo_behavior_state_t *golden_state =
        find_first_behavior_by_block_guid(golden_repo, text_guid, NULL);
    ASSERT_NOT_NULL(golden_state);

    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);
    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_node(plan, root_id, text_guid, "Golden 2D Text"));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);

    nmo_object_t *actual_obj = nmo_object_repository_find_by_id(
        fixture.repo, report.operations[0].result_id);
    nmo_behavior_state_t *actual_state = actual_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(actual_obj)
        : NULL;
    ASSERT_NOT_NULL(actual_state);

    const uint32_t behavior_flag_mask =
        CKBEHAVIOR_BUILDINGBLOCK | CKBEHAVIOR_USEFUNCTION | CKBEHAVIOR_TARGETABLE;
    ASSERT_EQ(golden_state->flags & behavior_flag_mask,
              actual_state->flags & behavior_flag_mask);
    ASSERT_TRUE(nmo_guid_equals(golden_state->block_guid, actual_state->block_guid));
    ASSERT_EQ(golden_state->block_version, actual_state->block_version);
    ASSERT_EQ(golden_state->compatible_class_id, actual_state->compatible_class_id);
    ASSERT_EQ(nmo_behavior_target_parameter_id(golden_state) != 0u ? 1u : 0u,
              nmo_behavior_target_parameter_id(actual_state) != 0u ? 1u : 0u);

    assert_named_object_arrays_match(
        golden_repo, &golden_state->inputs, fixture.repo, &actual_state->inputs);
    assert_named_object_arrays_match(
        golden_repo, &golden_state->outputs, fixture.repo, &actual_state->outputs);
    assert_parameter_shape_arrays_match(
        golden_repo, &golden_state->in_parameters, fixture.repo, &actual_state->in_parameters);
    assert_parameter_shape_arrays_match(
        golden_repo, &golden_state->out_parameters, fixture.repo, &actual_state->out_parameters);
    assert_parameter_shape_arrays_match(
        golden_repo, &golden_state->local_parameters, fixture.repo, &actual_state->local_parameters);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
    nmo_document_internal_close_with_context(golden_ctx, golden_document);
}

TEST(edit_plan, executor_resolves_symbolic_message_default_from_manager_data) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    const char *const messages[] = {"", "Start", "OnClick"};
    install_message_manager_or_fail(
        fixture.document, messages, (uint32_t)(sizeof(messages) / sizeof(messages[0])));
    uint32_t onclick_value = 0u;
    ASSERT_TRUE(find_message_manager_value(fixture.document, "OnClick", &onclick_value));
    ASSERT_TRUE(onclick_value != 0u);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    static const struct {
        const char *guid;
        const char *name;
    } cases[] = {
        {"A20E8D5B-DF002150", "Send Message Probe"},
        {"4587FFEE-4587FFDD", "Wait Message Probe"},
    };

    for (size_t i = 0u; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        nmo_edit_plan_t *plan = NULL;
        nmo_edit_report_t report;
        ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_node(
            plan, root_id, nmo_guid_parse(cases[i].guid), cases[i].name));

        ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
        ASSERT_TRUE(report.ok);

        nmo_object_t *node_obj =
            nmo_object_repository_find_by_id(fixture.repo, report.operations[0].result_id);
        nmo_behavior_state_t *node_state = node_obj
            ? (nmo_behavior_state_t *)nmo_object_get_state(node_obj)
            : NULL;
        ASSERT_NOT_NULL(node_state);
        nmo_object_id_t message_input_id =
            find_named_parameter_in_ids(fixture.repo, &node_state->in_parameters, "Message");
        ASSERT_TRUE(message_input_id != 0u);
        nmo_object_t *message_input_obj =
            nmo_object_repository_find_by_id(fixture.repo, message_input_id);
        nmo_parameterin_state_t *message_input = message_input_obj
            ? (nmo_parameterin_state_t *)nmo_object_get_state(message_input_obj)
            : NULL;
        ASSERT_NOT_NULL(message_input);
        ASSERT_TRUE(nmo_parameterin_source_id(message_input) != 0u);

        nmo_object_t *source_obj = nmo_object_repository_find_by_id(
            fixture.repo, nmo_parameterin_source_id(message_input));
        nmo_parameter_state_t *source_state = source_obj
            ? nmo_parameter_get_mutable_state(source_obj)
            : NULL;
        ASSERT_NOT_NULL(source_state);
        ASSERT_EQ(CKPARAM_MODE_MANAGER, source_state->mode);
        ASSERT_TRUE(nmo_guid_equals(NMO_MANAGER_GUID_MESSAGE, source_state->manager_guid));
        ASSERT_EQ(onclick_value, source_state->manager_value);

        nmo_edit_report_dispose(&report);
        nmo_edit_plan_destroy(plan);
    }
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_creates_missing_symbolic_message_default_when_opted_in) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "root", &root_id);

    nmo_edit_plan_t *strict_plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&strict_plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_node(
        strict_plan, root_id, nmo_guid_parse("A20E8D5B-DF002150"), "Strict Send Message"));

    nmo_edit_report_t strict_report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&strict_report));
    ASSERT_NE(NMO_OK, nmo_edit_executor_execute(
        fixture.document, strict_plan, &(nmo_edit_executor_options_t){0}, &strict_report));
    ASSERT_EQ(0u, strict_report.operations[0].result_id);
    uint32_t missing_value = 0u;
    ASSERT_FALSE(find_message_manager_value(fixture.document, "OnClick", &missing_value));
    nmo_edit_report_dispose(&strict_report);
    nmo_edit_plan_destroy(strict_plan);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_node_ex(
        plan, root_id, nmo_guid_parse("A20E8D5B-DF002150"), "Opt In Send Message",
        &(nmo_add_node_options_t){
            .manager_entry.policy = NMO_MANAGER_ENTRY_POLICY_CREATE_MISSING,
        }));

    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(
        fixture.document, plan, &(nmo_edit_executor_options_t){0}, &report));

    uint32_t onclick_value = UINT32_MAX;
    ASSERT_TRUE(find_message_manager_value(fixture.document, "OnClick", &onclick_value));
    ASSERT_EQ(0u, onclick_value);
    ASSERT_TRUE(report_contains_object_id(
        report.changed_objects, report.changed_object_count,
        NMO_EDIT_MANAGER_ENTRY_IMPACT_ID));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_resolves_parameter_value_from_prior_handle) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_node(
        plan, root_id, nmo_guid_parse("055B29FE-662D5CA0"), "Probe 2D Text"));
    nmo_edit_handle_ref_t alignment_ref =
        edit_plan_test_handle_ref(0u, "input_param_source:Alignment");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(
        plan, 0u, &alignment_ref, "Top-Left", NULL));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(2u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_SET_PARAMETER_VALUE, report.operations[1].kind);
    ASSERT_EQ(NMO_OK, report.operations[1].status);
    ASSERT_TRUE(report.operations[1].result_id != 0u);
    ASSERT_EQ(report.operations[1].result_id, report.changed_objects[1].id);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_materializes_input_source_for_handle_value) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_node(
        plan, root_id, nmo_guid_parse("055B29FE-662D5CA0"), "Probe 2D Text"));
    nmo_edit_handle_ref_t text_ref = edit_plan_test_handle_ref(0u, "input_param:Text");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(
        plan, 0u, &text_ref, "loading trace", NULL));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(NMO_OK, report.operations[1].status);
    ASSERT_TRUE(report.operations[1].result_id != 0u);
    ASSERT_TRUE(report_contains_object_id(
        report.created_objects, report.created_object_count,
        report.operations[1].result_id));
    assert_materialized_text_input_source(
        &fixture, &report, "loading trace", strlen("loading trace") + 1u);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_materializes_input_source_for_handle_bytes) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    static const uint8_t trace_bytes[] = {
        'r', 'a', 'w', ' ', 't', 'r', 'a', 'c', 'e', '\0',
    };
    const nmo_parameter_write_options_t options = {.resize = true};
    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_node(
        plan, root_id, nmo_guid_parse("055B29FE-662D5CA0"), "Probe 2D Text"));
    nmo_edit_handle_ref_t text_ref = edit_plan_test_handle_ref(0u, "input_param:Text");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_bytes(
        plan, 0u, &text_ref, trace_bytes, sizeof(trace_bytes), &options));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(NMO_OK, report.operations[1].status);
    ASSERT_TRUE(report.operations[1].result_id != 0u);
    assert_materialized_text_input_source(
        &fixture, &report, trace_bytes, sizeof(trace_bytes));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_connects_parameter_to_prior_node_handle) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    edit_plan_tree_t tree;
    edit_plan_seed_behavior_tree(&fixture, &tree, false, false);

    nmo_object_id_t source_parameter_id = 0u;
    nmo_script_edit_tx_t *seed_tx = NULL;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed source", &seed_tx));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(
        seed_tx, tree.root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
        CKPGUID_STRING, "Trace Source", &source_parameter_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_node(
        plan, tree.root_id, nmo_guid_parse("18655B3F-68291DC3"), "Parameter Logger"));
    nmo_edit_handle_ref_t target_ref = edit_plan_test_handle_ref(0u, "input_param:String");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_connect_parameter(
        plan, source_parameter_id, 0u, &target_ref));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(2u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_CONNECT_PARAMETER, report.operations[1].kind);
    ASSERT_EQ(NMO_OK, report.operations[1].status);
    ASSERT_TRUE(report.operations[1].result_id != 0u);

    nmo_object_t *target_obj =
        nmo_object_repository_find_by_id(fixture.repo, report.operations[1].result_id);
    nmo_parameterin_state_t *target_state = target_obj
        ? (nmo_parameterin_state_t *)nmo_object_get_state(target_obj)
        : NULL;
    ASSERT_NOT_NULL(target_state);
    ASSERT_EQ(source_parameter_id, nmo_parameterin_source_id(target_state));
    ASSERT_TRUE(report_has_impact(
        report.changed_objects, report.changed_object_count,
        source_parameter_id, "parameter_edge_source"));

    const nmo_object_id_t target_parameter_id = report.operations[1].result_id;
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_disconnect_parameter(plan, target_parameter_id));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_DISCONNECT_PARAMETER, report.operations[0].kind);
    ASSERT_TRUE(report_has_impact(
        report.changed_objects, report.changed_object_count,
        source_parameter_id, "parameter_edge_source"));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_wires_graph_through_handles_only) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    edit_plan_tree_t tree;
    edit_plan_seed_behavior_tree(&fixture, &tree, false, false);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    /* 0: an Activate Script; 1: an output added to it, named by its handle */
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_node(
        plan, tree.root_id, nmo_guid_parse("4C7E7BC3-0B693155"), "Start"));
    nmo_edit_handle_ref_t node_ref = edit_plan_test_handle_ref(0u, "node");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter_ex(
        plan, 0u, &node_ref, NMO_SCRIPT_EDIT_PARAM_OUT, CKPGUID_STRING, "Added Out"));
    /* 2, 3: a name and a Script local; 4: Get Object By Name on the name,
     * giving a Script (the local picks the signature) */
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(
        plan, tree.root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_STRING, "Name"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(
        plan, tree.root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_SCRIPT, "Result"));
    nmo_edit_handle_ref_t name_ref = edit_plan_test_handle_ref(2u, "parameter");
    nmo_edit_handle_ref_t result_ref = edit_plan_test_handle_ref(3u, "parameter");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_operation(
        plan, tree.root_id, nmo_guid_parse("599203F6-23B06096"),
        0u, &name_ref, 0u, NULL, 0u, &result_ref));
    /* 5: the Activate Script's Script reads the operation's output */
    nmo_edit_handle_ref_t out_ref = edit_plan_test_handle_ref(4u, "out");
    nmo_edit_handle_ref_t script_ref = edit_plan_test_handle_ref(0u, "input_param:Script");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_connect_parameter_ex(
        plan, 0u, &out_ref, 0u, &script_ref));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(6u, report.operation_count);

    nmo_object_id_t node_id = report.operations[0].result_id;
    nmo_behavior_state_t *node_state = (nmo_behavior_state_t *)nmo_object_get_state(
        nmo_object_repository_find_by_id(fixture.repo, node_id));
    ASSERT_NOT_NULL(node_state);
    ASSERT_TRUE(nmo_behavior_ref_array_find(
        &node_state->out_parameters, report.operations[1].result_id, NULL));

    nmo_object_id_t pout_id = edit_plan_test_report_handle(&report, 4u, "out");
    nmo_object_id_t pin_id = edit_plan_test_report_handle(&report, 0u, "input_param:Script");
    ASSERT_TRUE(pout_id != 0u);
    ASSERT_TRUE(edit_plan_test_report_handle(&report, 4u, "in1") != 0u);
    nmo_parameterin_state_t *pin_state = (nmo_parameterin_state_t *)nmo_object_get_state(
        nmo_object_repository_find_by_id(fixture.repo, pin_id));
    ASSERT_NOT_NULL(pin_state);
    ASSERT_EQ(pout_id, nmo_parameterin_source_id(pin_state));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_resolves_behavior_link_io_handles) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    edit_plan_tree_t tree;
    edit_plan_seed_behavior_tree(&fixture, &tree, true, false);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_io(
        plan, tree.root_id, NMO_SCRIPT_EDIT_IO_INPUT, "Enter"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_io(
        plan, tree.child_id, NMO_SCRIPT_EDIT_IO_INPUT, "Child In"));
    nmo_edit_handle_ref_t from_ref = edit_plan_test_handle_ref(0u, "io");
    nmo_edit_handle_ref_t to_ref = edit_plan_test_handle_ref(1u, "io");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_behavior_link(
        plan, tree.root_id, 0u, &from_ref, 0u, &to_ref, 0u));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(3u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_ADD_BEHAVIOR_LINK, report.operations[2].kind);
    ASSERT_EQ(NMO_OK, report.operations[2].status);
    ASSERT_TRUE(report.operations[2].result_id != 0u);

    const nmo_object_id_t from_io_id = report.operations[0].result_id;
    const nmo_object_id_t to_io_id = report.operations[1].result_id;
    const nmo_object_id_t link_id = report.operations[2].result_id;
    ASSERT_TRUE(report_contains_object_id(
        report.created_objects, report.created_object_count, link_id));
    ASSERT_TRUE(report_has_impact(
        report.changed_objects, report.changed_object_count,
        from_io_id, "control_link_endpoint"));
    ASSERT_TRUE(report_has_impact(
        report.changed_objects, report.changed_object_count,
        to_io_id, "control_link_endpoint"));
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_rewire_behavior_link(plan, link_id, from_io_id, to_io_id));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_REWIRE_BEHAVIOR_LINK, report.operations[0].kind);
    ASSERT_TRUE(report_has_impact(
        report.changed_objects, report.changed_object_count,
        from_io_id, "control_link_endpoint"));
    ASSERT_TRUE(report_has_impact(
        report.changed_objects, report.changed_object_count,
        to_io_id, "control_link_endpoint"));
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_behavior_link(plan, tree.root_id, link_id));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_REMOVE_BEHAVIOR_LINK, report.operations[0].kind);
    ASSERT_TRUE(report_has_impact(
        report.changed_objects, report.changed_object_count,
        from_io_id, "control_link_endpoint"));
    ASSERT_TRUE(report_has_impact(
        report.changed_objects, report.changed_object_count,
        to_io_id, "control_link_endpoint"));
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_behavior_link(
        plan, tree.root_id, from_io_id, NULL, to_io_id, NULL, 0u));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    const nmo_object_id_t detach_link_id = report.operations[0].result_id;
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_io(plan, from_io_id, true));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_REMOVE_IO, report.operations[0].kind);
    ASSERT_TRUE(report_has_impact(
        report.deleted_objects, report.deleted_object_count,
        detach_link_id, "detached_control_link"));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_exact_structure_custom_bb_target_and_object_array_json) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t host_id = 0u, target_obj_id = 0u, obj_a_id = 0u, obj_b_id = 0u;
    create_object_or_fail(fixture.document, NMO_CID_BEOBJECT, "Dispatcher", &host_id);
    create_object_or_fail(fixture.document, NMO_CID_3DOBJECT, "Platform", &target_obj_id);
    create_object_or_fail(fixture.document, NMO_CID_3DOBJECT, "ItemA", &obj_a_id);
    create_object_or_fail(fixture.document, NMO_CID_3DOBJECT, "ItemB", &obj_b_id);

    char json[4096];
    snprintf(
        json,
        sizeof(json),
        "{"
        "\"version\": 2,"
        "\"operations\": ["
        "  {\"op\": \"add_graph\", \"behavior_id\": %u, \"name\": \"CustomGraph\"},"
        "  {\"op\": \"add_node\", \"behavior_operation\": 1, \"behavior_handle\": \"node\","
        "   \"guid\": \"{11223344-55667788}\", \"name\": \"CustomPluginBB\", \"exact_structure\": true},"
        "  {\"op\": \"set_attributes\", \"target_operation\": 2, \"target_handle\": \"node\","
        "   \"kind\": \"behavior\", \"flags\": %u, \"compatible_class\": %u, \"block_version\": 131072},"
        "  {\"op\": \"add_io\", \"behavior_operation\": 2, \"behavior_handle\": \"node\","
        "   \"kind\": \"input\", \"name\": \"In\"},"
        "  {\"op\": \"add_parameter\", \"owner_operation\": 2, \"owner_handle\": \"node\","
        "   \"kind\": \"target\", \"type_guid\": \"{5B8A05D5-31EA28D4}\", \"name\": \"Target\"},"
        "  {\"op\": \"add_parameter\", \"owner_operation\": 1, \"owner_handle\": \"node\","
        "   \"kind\": \"local\", \"type_guid\": \"{5B8A05D5-31EA28D4}\", \"name\": \"TargetRef\"},"
        "  {\"op\": \"set_parameter_object\", \"parameter_operation\": 6, \"parameter_handle\": \"parameter\","
        "   \"object_id\": %u},"
        "  {\"op\": \"connect_parameter\", \"source_operation\": 6, \"source_handle\": \"parameter\","
        "   \"target_operation\": 5, \"target_handle\": \"parameter\"},"
        "  {\"op\": \"add_parameter\", \"owner_operation\": 1, \"owner_handle\": \"node\","
        "   \"kind\": \"local\", \"type_guid\": \"{71DF7142-C437133A}\", \"name\": \"Objects\"},"
        "  {\"op\": \"set_parameter_value\", \"parameter_operation\": 9, \"parameter_handle\": \"parameter\","
        "   \"value\": \"%u,%u\"}"
        "]"
        "}",
        (unsigned)host_id,
        (unsigned)(CKBEHAVIOR_BUILDINGBLOCK | CKBEHAVIOR_USEFUNCTION | CKBEHAVIOR_TARGETABLE),
        (unsigned)NMO_CID_3DOBJECT,
        (unsigned)target_obj_id,
        (unsigned)obj_a_id,
        (unsigned)obj_b_id);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_json_read(json, strlen(json), &plan));
    ASSERT_NOT_NULL(plan);

    /* Semantic validation must accept exact_structure unknown BB GUIDs and target inputs */
    nmo_behavior_semantic_risk_t *risks = NULL;
    size_t risk_count = 0u;
    ASSERT_EQ(NMO_OK, nmo_semantic_validate_edit_plan(fixture.document, plan, &risks, &risk_count));
    for (size_t i = 0u; i < risk_count; ++i) {
        ASSERT_NE(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, risks[i].severity);
    }
    nmo_semantic_risks_free(risks);

    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));

    /* Check custom BB node created with exact ports & target parameter */
    ASSERT_EQ(10u, report.operation_count);
    nmo_object_id_t bb_id = report.operations[1].result_id;
    nmo_object_id_t arr_param_id = report.operations[8].result_id;
    ASSERT_NE(0u, bb_id);
    ASSERT_NE(0u, arr_param_id);

    nmo_object_t *bb_obj = nmo_object_repository_find_by_id(fixture.repo, bb_id);
    ASSERT_NOT_NULL(bb_obj);
    const nmo_behavior_state_t *bb = (const nmo_behavior_state_t *)nmo_object_get_state(bb_obj);
    ASSERT_EQ(1u, bb->inputs.count);
    ASSERT_EQ(0u, bb->outputs.count);
    ASSERT_EQ(131072u, bb->block_version);
    ASSERT_NE(0u, nmo_behavior_target_parameter_id(bb));

    nmo_object_t *arr_obj = nmo_object_repository_find_by_id(fixture.repo, arr_param_id);
    ASSERT_NOT_NULL(arr_obj);
    const nmo_parameter_state_t *arr_param = nmo_parameter_get_state(arr_obj);
    ASSERT_EQ(CKPARAM_MODE_SUBCHUNK, arr_param->mode);
    ASSERT_NOT_NULL(arr_param->subchunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(arr_param->subchunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(arr_param->subchunk, CK_PARAM_OBJARRAY_ID));
    int32_t elem_count = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(arr_param->subchunk, &elem_count));
    ASSERT_EQ(2, elem_count);
    nmo_object_id_t first_id = 0u, second_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(arr_param->subchunk, &first_id));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(arr_param->subchunk, &second_id));
    ASSERT_EQ(obj_a_id, first_id);
    ASSERT_EQ(obj_b_id, second_id);

    /* Verify empty OBJECTARRAY, invalid token rejection, and full rollback restoration */
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(fixture.document, "objarray_rollback", &edit));
    const nmo_chunk_t *orig_subchunk = arr_param->subchunk;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_object_edit_set_parameter_value_ex(edit, arr_param_id, "not_an_id", NULL));
    ASSERT_EQ(orig_subchunk, arr_param->subchunk);
    ASSERT_EQ(NMO_OK, nmo_object_edit_set_parameter_value_ex(edit, arr_param_id, "", NULL));
    ASSERT_EQ(CKPARAM_MODE_SUBCHUNK, arr_param->mode);
    ASSERT_NE(orig_subchunk, arr_param->subchunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(arr_param->subchunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(arr_param->subchunk, CK_PARAM_OBJARRAY_ID));
    elem_count = -1;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(arr_param->subchunk, &elem_count));
    ASSERT_EQ(0, elem_count);
    nmo_document_edit_rollback(edit);
    ASSERT_EQ(orig_subchunk, arr_param->subchunk);
    ASSERT_EQ(CKPARAM_MODE_SUBCHUNK, arr_param->mode);

    /* Also verify semantic validator treats shared input params as CKParameterIn */
    const char *shared_json =
        "{"
        "\"version\": 2,"
        "\"operations\": ["
        "  {\"op\": \"add_graph\", \"name\": \"SharedRoot\"},"
        "  {\"op\": \"add_parameter\", \"owner_operation\": 1, \"owner_handle\": \"node\","
        "   \"kind\": \"in\", \"type_guid\": \"{47884C3F-432C2C20}\", \"name\": \"OuterIn\"},"
        "  {\"op\": \"add_node\", \"behavior_operation\": 1, \"behavior_handle\": \"node\","
        "   \"guid\": \"{99887766-55443322}\", \"name\": \"InnerBB\", \"exact_structure\": true},"
        "  {\"op\": \"add_parameter\", \"owner_operation\": 3, \"owner_handle\": \"node\","
        "   \"kind\": \"shared\", \"type_guid\": \"{47884C3F-432C2C20}\", \"name\": \"InnerIn\"},"
        "  {\"op\": \"connect_parameter\", \"source_operation\": 2, \"source_handle\": \"parameter\","
        "   \"target_operation\": 4, \"target_handle\": \"parameter\"}"
        "]"
        "}";
    nmo_edit_plan_t *shared_plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_json_read(shared_json, strlen(shared_json), &shared_plan));
    risks = NULL;
    risk_count = 0u;
    ASSERT_EQ(NMO_OK,
              nmo_semantic_validate_edit_plan(fixture.document, shared_plan, &risks, &risk_count));
    for (size_t i = 0u; i < risk_count; ++i) {
        ASSERT_NE(NMO_BEHAVIOR_SEMANTIC_RISK_REJECT, risks[i].severity);
    }
    nmo_semantic_risks_free(risks);
    nmo_edit_plan_destroy(shared_plan);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(edit_plan, executor_adds_node_with_created_object_report);
    REGISTER_TEST(edit_plan, executor_materializes_building_block_defaults);
    REGISTER_TEST(edit_plan, executor_materializes_targetable_beobject_target);
    REGISTER_TEST(edit_plan, executor_materializes_common_building_block_prototypes);
    REGISTER_TEST(edit_plan, executor_matches_authored_2d_text_golden_shape);
    REGISTER_TEST(edit_plan, executor_resolves_symbolic_message_default_from_manager_data);
    REGISTER_TEST(edit_plan, executor_creates_missing_symbolic_message_default_when_opted_in);
    REGISTER_TEST(edit_plan, executor_resolves_parameter_value_from_prior_handle);
    REGISTER_TEST(edit_plan, executor_materializes_input_source_for_handle_value);
    REGISTER_TEST(edit_plan, executor_materializes_input_source_for_handle_bytes);
    REGISTER_TEST(edit_plan, executor_connects_parameter_to_prior_node_handle);
    REGISTER_TEST(edit_plan, executor_wires_graph_through_handles_only);
    REGISTER_TEST(edit_plan, executor_resolves_behavior_link_io_handles);
    REGISTER_TEST(edit_plan, executor_exact_structure_custom_bb_target_and_object_array_json);
TEST_MAIN_END()
