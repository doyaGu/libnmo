/**
 * @file test_edit_plan.c
 * @brief Core edit plan storage, report ownership, executor commit/rollback,
 *        script management, parameter writes, manager chunk validation, and
 *        probe selector metadata tests.
 */

#include "test_edit_plan_helpers.h"

static void assert_malformed_manager_rejected(
    void (*installer)(nmo_document_t *, bool),
    nmo_status_t expected_status)
{
    for (size_t attribute_manager = 0u; attribute_manager < 2u; ++attribute_manager) {
        edit_plan_fixture_t fixture;
        edit_plan_fixture_init(&fixture);
        installer(fixture.document, attribute_manager != 0u);

        nmo_object_id_t param_id = 0u;
        nmo_parameter_state_t *state = NULL;
        create_string_parameter(&fixture, "old", &param_id, &state);

        nmo_edit_plan_t *plan = NULL;
        nmo_edit_report_t report;
        ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(
            plan, param_id, NULL, "new value", NULL));

        ASSERT_EQ(expected_status, nmo_edit_executor_execute(
            fixture.document, plan, NULL, &report));
        ASSERT_FALSE(report.ok);
        ASSERT_EQ(expected_status, report.status);
        ASSERT_EQ(0, memcmp(state->buffer_data.data, "old", strlen("old") + 1u));

        nmo_edit_report_dispose(&report);
        nmo_edit_plan_destroy(plan);
        edit_plan_fixture_dispose(&fixture);
    }
}

TEST(edit_plan, stores_parameter_value_ops) {
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(0u, nmo_edit_plan_count(plan));

    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(plan, 42, NULL, "value", NULL));
    ASSERT_EQ(1u, nmo_edit_plan_count(plan));
    const nmo_edit_op_t *op = nmo_edit_plan_get(plan, 0);
    ASSERT_NOT_NULL(op);
    ASSERT_EQ(NMO_EDIT_OP_SET_PARAMETER_VALUE, op->kind);
    ASSERT_EQ(42u, op->primary_id);
    ASSERT_STR_EQ("value", op->data.set_value.value);

    nmo_edit_plan_destroy(plan);
}

TEST(edit_plan, stores_full_script_edit_ops_and_clones_plan) {
    nmo_edit_plan_t *plan = NULL;
    nmo_edit_plan_t *clone = NULL;
    nmo_behavior_fold_map_t map = {
        .kind = NMO_BEHAVIOR_FOLD_MAP_INPUT,
        .old_index = 0,
        .new_index = 1,
        .old_id = 11,
        .new_id = 22,
        .label = "In",
    };
    nmo_object_id_t fold_nodes[] = {101, 102};
    nmo_behavior_fold_desc_t fold = {
        .parent_id = 500,
        .node_ids = fold_nodes,
        .node_count = 2,
        .anchor_id = 101,
        .block_guid = nmo_guid_parse("11111111-22222222"),
        .name = "Folded",
        .preserve_boundary = true,
        .input_maps = &map,
        .input_map_count = 1,
    };
    nmo_behavior_replace_bb_desc_t replace = {
        .behavior_id = 600,
        .block_guid = nmo_guid_parse("33333333-44444444"),
        .name = "Replacement",
        .preserve_links = true,
        .preserve_params = true,
    };

    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_node(plan, 1, 2, 3));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_io(
        plan, 4, NMO_SCRIPT_EDIT_IO_INPUT, "Input"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_rename_io(plan, 5, "Renamed"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_io(plan, 6, true));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_behavior_link(plan, 7, 8, NULL, 9, NULL, 10));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_rewire_behavior_link(plan, 11, 12, 13));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_behavior_link_delay(plan, 14, 15));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_behavior_link(plan, 16, 17));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(
        plan, 18, NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_STRING, "Param"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_connect_parameter(plan, 19, 20, NULL));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_disconnect_parameter(plan, 21));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_parameter(plan, 22, true));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_operation(
        plan, 23, nmo_guid_parse("55555555-66666666"), 24, NULL, 25, NULL, 26, NULL));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_rewire_operation(
        plan, 27, NMO_SCRIPT_EDIT_OP_SLOT_IN1, 28, NULL, 29, NULL, 30, NULL));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_operation(plan, 31));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_interface_policy(
        plan, 32, NMO_SCRIPT_EDIT_INTERFACE_CANONICALIZE));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_data_cell(plan, 33, 1, 2, "cell"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_fold(plan, &fold));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_replace_bb(plan, &replace));

    ASSERT_EQ(19u, nmo_edit_plan_count(plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_clone(plan, &clone));
    ASSERT_EQ(nmo_edit_plan_count(plan), nmo_edit_plan_count(clone));

    const nmo_edit_op_t *op = nmo_edit_plan_get(clone, 17);
    ASSERT_NOT_NULL(op);
    ASSERT_EQ(NMO_EDIT_OP_FOLD, op->kind);
    ASSERT_EQ(500u, op->primary_id);
    ASSERT_EQ(2u, op->data.fold.desc.node_count);
    ASSERT_EQ(101u, op->data.fold.node_ids[0]);
    ASSERT_EQ(102u, op->data.fold.node_ids[1]);
    ASSERT_EQ(1u, op->data.fold.input_maps[0].new_index);
    ASSERT_STR_EQ("Folded", op->data.fold.desc.name);

    op = nmo_edit_plan_get(clone, 18);
    ASSERT_NOT_NULL(op);
    ASSERT_EQ(NMO_EDIT_OP_REPLACE_BB, op->kind);
    ASSERT_STR_EQ("Replacement", op->data.replace_bb.desc.name);

    nmo_edit_plan_destroy(clone);
    nmo_edit_plan_destroy(plan);
}

TEST(edit_plan, report_dispose_releases_schema_v2_arrays) {
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));

    ASSERT_EQ(NMO_OK, nmo_edit_report_add_operation_handle(&report, 0, "node", 42));
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_created_object(
        &report, 42, NMO_EDIT_OP_ADD_NODE, "behavior"));
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_deleted_object(
        &report, 43, NMO_EDIT_OP_REMOVE_NODE, "behavior"));
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_changed_object(
        &report, 44, NMO_EDIT_OP_SET_PARAMETER_VALUE, "parameter"));

    ASSERT_EQ(1u, report.created_object_count);
    ASSERT_EQ(42u, report.created_objects[0].id);
    ASSERT_STR_EQ("behavior", report.created_objects[0].role);
    ASSERT_EQ(1u, report.deleted_object_count);
    ASSERT_EQ(43u, report.deleted_objects[0].id);
    ASSERT_EQ(1u, report.changed_object_count);
    ASSERT_EQ(44u, report.changed_objects[0].id);

    nmo_edit_report_dispose(&report);
    ASSERT_EQ(0u, report.created_object_count);
    ASSERT_EQ(NULL, report.created_objects);
    ASSERT_EQ(NULL, report.deleted_objects);
    ASSERT_EQ(NULL, report.changed_objects);
}

TEST(edit_plan, report_preserves_distinct_impact_roles) {
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));

    ASSERT_EQ(NMO_OK, nmo_edit_report_add_changed_object(
        &report, 44, NMO_EDIT_OP_CONNECT_PARAMETER, "primary"));
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_changed_object(
        &report, 44, NMO_EDIT_OP_CONNECT_PARAMETER, "parameter_edge_target"));
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_changed_object(
        &report, 44, NMO_EDIT_OP_CONNECT_PARAMETER, "parameter_edge_target"));

    ASSERT_EQ(2u, report.changed_object_count);
    ASSERT_EQ(44u, report.changed_objects[0].id);
    ASSERT_STR_EQ("primary", report.changed_objects[0].role);
    ASSERT_EQ(44u, report.changed_objects[1].id);
    ASSERT_STR_EQ("parameter_edge_target", report.changed_objects[1].role);

    nmo_edit_report_dispose(&report);
}

TEST(edit_plan, report_owns_schema_v2_output_path) {
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));

    ASSERT_EQ(NMO_OK, nmo_edit_report_set_output_path(&report, "first.cmo"));
    ASSERT_STR_EQ("first.cmo", report.output_path);
    ASSERT_EQ(NMO_OK, nmo_edit_report_set_output_path(&report, "second.cmo"));
    ASSERT_STR_EQ("second.cmo", report.output_path);
    ASSERT_EQ(NMO_OK, nmo_edit_report_set_output_path(&report, NULL));
    ASSERT_EQ(NULL, report.output_path);

    nmo_edit_report_dispose(&report);
}

TEST(edit_plan, executor_commits_parameter_value_plan) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t param_id = 0;
    nmo_parameter_state_t *state = NULL;
    create_string_parameter(&fixture, "old", &param_id, &state);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(plan, param_id, NULL, "new value", NULL));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_FALSE(report.dry_run);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_OK, report.operations[0].status);
    ASSERT_EQ(1u, report.changed_object_count);
    ASSERT_EQ(param_id, report.changed_objects[0].id);
    ASSERT_EQ(0, memcmp(state->buffer_data.data, "new value", strlen("new value") + 1u));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_rejects_truncated_manager_counts) {
    assert_malformed_manager_rejected(
        install_truncated_manager_or_fail, NMO_ERR_TRUNCATED_CHUNK);
}

TEST(edit_plan, executor_rejects_invalid_manager_identifier_links) {
    assert_malformed_manager_rejected(
        install_invalid_identifier_manager_or_fail, NMO_ERR_INVALID_FORMAT);
}

TEST(edit_plan, executor_rejects_cross_section_manager_strings) {
    assert_malformed_manager_rejected(
        install_cross_section_manager_or_fail, NMO_ERR_TRUNCATED_CHUNK);
}

TEST(edit_plan, executor_report_carries_probe_selector_analysis) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t param_id = 0;
    nmo_parameter_state_t *state = NULL;
    create_string_parameter(&fixture, "old", &param_id, &state);

    nmo_probe_selector_result_t analysis;
    nmo_probe_selector_result_init(&analysis);
    analysis.mode = NMO_PROBE_SELECTOR_MODE_AUTO;
    analysis.status = NMO_PROBE_SELECTOR_STATUS_SELECTED;
    analysis.selected_node_id = 1667u;
    analysis.selected_link_id = 2152u;
    analysis.safe_insertion.selected = true;
    analysis.safe_insertion.selected_node_id = 1667u;
    analysis.safe_insertion.remove_link_id = 2152u;
    ASSERT_EQ(NMO_OK,
              nmo_probe_selector_result_add_candidate(
                  &analysis,
                  &(nmo_probe_selector_candidate_t){
                      .node_id = 1667u,
                      .parent_id = 2172u,
                      .boundary_behavior_id = 2172u,
                      .link_id = 2152u,
                      .confidence = 1.0,
                      .role = NMO_PROBE_CANDIDATE_MESSAGE_SENDER,
                  }));

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(plan, param_id, NULL, "new value", NULL));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_set_probe_selector_analysis(plan, &analysis));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_TRUE(report.has_probe_selector_analysis);
    ASSERT_EQ(NMO_PROBE_SELECTOR_MODE_AUTO, report.probe_selector_analysis.mode);
    ASSERT_EQ(NMO_PROBE_SELECTOR_STATUS_SELECTED, report.probe_selector_analysis.status);
    ASSERT_EQ(1u, report.probe_selector_analysis.candidate_count);
    ASSERT_EQ(1667u, report.probe_selector_analysis.candidates[0].node_id);
    ASSERT_TRUE(report.probe_selector_analysis.safe_insertion.selected);

    nmo_edit_report_dispose(&report);
    nmo_probe_analysis_dispose(&analysis);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_rolls_back_failed_plan) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t param_id = 0;
    nmo_parameter_state_t *state = NULL;
    create_string_parameter(&fixture, "old", &param_id, &state);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(plan, param_id, NULL, "new value", NULL));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(plan, 999999u, NULL, "bad", NULL));

    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_FALSE(report.ok);
    ASSERT_EQ(2u, report.operation_count);
    ASSERT_EQ(NMO_OK, report.operations[0].status);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, report.operations[1].status);
    ASSERT_EQ(0, memcmp(state->buffer_data.data, "old", 4));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_rolls_back_created_handle_chain_failure) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(
        plan, root_id, NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_STRING, "Created Before Failure"));
    nmo_edit_handle_ref_t missing_ref =
        edit_plan_test_handle_ref(0u, "missing-parameter-handle");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(
        plan, 0u, &missing_ref, "bad", NULL));

    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_FALSE(report.ok);
    ASSERT_EQ(2u, report.operation_count);
    ASSERT_EQ(NMO_OK, report.operations[0].status);
    ASSERT_TRUE(report.operations[0].result_id != 0u);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, report.operations[1].status);
    ASSERT_STR_EQ("handle_not_found", report.operations[1].diagnostic_code);
    ASSERT_TRUE(nmo_object_repository_find_by_id(
                    fixture.repo, report.operations[0].result_id) == NULL);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

/* An output given a destination, then a value that outgrows its buffer, then
 * a step that fails: the rollback frees that buffer once (the destination's
 * undo leaves the value alone). */
TEST(edit_plan, executor_rolls_back_output_destination_and_grown_value) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    const nmo_parameter_write_options_t resize = {
        .resize = true, .manager_entry = nmo_manager_entry_options_default()};
    nmo_edit_handle_ref_t output = edit_plan_test_handle_ref(0u, "parameter");
    nmo_edit_handle_ref_t local = edit_plan_test_handle_ref(2u, "parameter");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(plan, root_id, NMO_SCRIPT_EDIT_PARAM_OUT,
                                                  CKPGUID_STRING, "S"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(plan, 0u, &output, "a", &resize));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(plan, root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                  CKPGUID_STRING, "L"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_connect_parameter_ex(plan, 0u, &output, 0u, &local));
    char grown[4001];
    memset(grown, 'x', sizeof(grown) - 1u);
    grown[sizeof(grown) - 1u] = '\0';
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(plan, 0u, &output, grown, &resize));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(plan, 999999u, NULL, "bad", NULL));

    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_FALSE(report.ok);
    ASSERT_EQ(6u, report.operation_count);
    for (size_t i = 0; i < 5u; ++i) {
        ASSERT_EQ(NMO_OK, report.operations[i].status);
    }

    nmo_object_t *root = nmo_object_repository_find_by_id(fixture.repo, root_id);
    ASSERT_NOT_NULL(root);
    const nmo_behavior_state_t *root_state =
        (const nmo_behavior_state_t *)nmo_object_get_state(root);
    ASSERT_NOT_NULL(root_state);
    ASSERT_EQ(0u, root_state->out_parameters.count);
    ASSERT_EQ(0u, root_state->local_parameters.count);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

/* A graph added to an object with scripts is a script of it; scripts move
 * among their owner's scripts and are removed from them. */
TEST(edit_plan, executor_adds_moves_and_removes_scripts) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t group_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_GROUP, "Owner", &group_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    nmo_edit_handle_ref_t first = edit_plan_test_handle_ref(0u, "node");
    nmo_edit_handle_ref_t second = edit_plan_test_handle_ref(1u, "node");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_graph(plan, group_id, NULL, "First"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_graph(plan, group_id, NULL, "Second"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_move_node(plan, 0u, &second, 0u, &first));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    nmo_object_id_t first_id = report.operations[0].result_id;
    nmo_object_id_t second_id = report.operations[1].result_id;
    ASSERT_TRUE(first_id != 0u && second_id != 0u);

    const nmo_array_t *scripts = edit_plan_test_scripts_of(&fixture, group_id);
    ASSERT_NOT_NULL(scripts);
    ASSERT_EQ(2u, scripts->count);
    ASSERT_EQ(second_id, nmo_beobject_script_array_get_id(scripts, 0));
    ASSERT_EQ(first_id, nmo_beobject_script_array_get_id(scripts, 1));
    nmo_object_t *script = nmo_object_repository_find_by_id(fixture.repo, first_id);
    ASSERT_NOT_NULL(script);
    const nmo_behavior_state_t *state =
        (const nmo_behavior_state_t *)nmo_object_get_state(script);
    ASSERT_TRUE((state->flags & CKBEHAVIOR_SCRIPT) != 0u);
    ASSERT_EQ((int32_t)NMO_CID_GROUP, state->compatible_class_id);
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    /* a removal that a later failing step rolls back leaves the script */
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_node(plan, group_id, first_id, 0u));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(plan, 999999u, NULL, "bad", NULL));
    ASSERT_EQ(NMO_ERR_NOT_FOUND,
              nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_EQ(2u, scripts->count);
    ASSERT_EQ(first_id, nmo_beobject_script_array_get_id(scripts, 1));
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_node(plan, group_id, first_id, 0u));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_EQ(1u, scripts->count);
    ASSERT_EQ(second_id, nmo_beobject_script_array_get_id(scripts, 0));
    ASSERT_TRUE(nmo_object_repository_find_by_id(fixture.repo, first_id) == NULL);
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    /* a graph without a parent is a script of no object, as a behavior file
       holds one; it is removed without a parent */
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_graph(plan, 0u, NULL, "Free"));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    nmo_object_id_t free_id = report.operations[0].result_id;
    nmo_object_t *free_script = nmo_object_repository_find_by_id(fixture.repo, free_id);
    ASSERT_NOT_NULL(free_script);
    const nmo_behavior_state_t *free_state =
        (const nmo_behavior_state_t *)nmo_object_get_state(free_script);
    ASSERT_TRUE((free_state->flags & CKBEHAVIOR_SCRIPT) != 0u);
    ASSERT_EQ(1u, scripts->count);
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_node(plan, 0u, free_id, 0u));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(nmo_object_repository_find_by_id(fixture.repo, free_id) == NULL);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_dry_run_reports_without_persisting) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t param_id = 0;
    nmo_parameter_state_t *state = NULL;
    create_string_parameter(&fixture, "old", &param_id, &state);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK,
              nmo_edit_plan_add_set_parameter_value(plan, param_id, NULL, "new value", NULL));
    nmo_edit_executor_options_t options = nmo_edit_executor_options_default();
    options.dry_run = true;

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, &options, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_TRUE(report.dry_run);
    ASSERT_EQ(1u, report.changed_object_count);
    ASSERT_EQ(0, memcmp(state->buffer_data.data, "old", 4));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

static void assert_manager_value_write(const char *encoded_value,
                                       uint32_t expected_value,
                                       bool check_changed_impact)
{
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t param_id = 0;
    nmo_parameter_state_t *state = NULL;
    create_manager_parameter(&fixture, &param_id, &state);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(
        plan, param_id, NULL, encoded_value, NULL));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(NMO_OK, report.operations[0].status);
    ASSERT_TRUE(nmo_guid_equals(nmo_guid_parse("12345678-9ABCDEF0"), state->manager_guid));
    ASSERT_EQ(expected_value, state->manager_value);
    if (check_changed_impact) {
        ASSERT_EQ(1u, report.changed_object_count);
        ASSERT_EQ(param_id, report.changed_objects[0].id);
    }

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_writes_manager_parameter_values) {
    assert_manager_value_write("12345678-9ABCDEF0:77", 77u, true);
}

TEST(edit_plan, executor_writes_display_formatted_manager_parameter_values) {
    assert_manager_value_write("manager{12345678-9ABCDEF0} = 99", 99u, false);
}

TEST(edit_plan, executor_resizes_typed_parameter_values_when_requested) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t param_id = 0;
    nmo_parameter_state_t *state = NULL;
    create_int_parameter_with_buffer_size(&fixture, 1u, &param_id, &state);

    nmo_parameter_write_options_t options = {.resize = true};
    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    int32_t value = 0;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(
        plan, param_id, NULL, "123", &options));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_TRUE(state->buffer_data.count >= sizeof(value));
    memcpy(&value, state->buffer_data.data, sizeof(value));
    ASSERT_EQ(123, value);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_rejects_truncated_typed_parameter_values_without_resize) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t param_id = 0;
    nmo_parameter_state_t *state = NULL;
    create_int_parameter_with_buffer_size(&fixture, 1u, &param_id, &state);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(
        plan, param_id, NULL, "123", NULL));

    ASSERT_EQ(NMO_ERR_OUT_OF_BOUNDS,
              nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_FALSE(report.ok);
    ASSERT_EQ(1u, state->buffer_data.count);
    ASSERT_EQ(0, ((uint8_t *)state->buffer_data.data)[0]);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_writes_object_reference_display_values) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t target_id = 0;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR,
                          "Referenced Object", &target_id);

    nmo_object_id_t param_id = 0;
    nmo_parameter_state_t *state = NULL;
    create_object_reference_parameter(&fixture, 0u, &param_id, &state);

    static const char *const formats[] = {"object:%u", "#%u"};
    for (size_t i = 0u; i < 2u; ++i) {
        char ref_str[64];
        snprintf(ref_str, sizeof(ref_str), formats[i], target_id);

        nmo_edit_plan_t *plan = NULL;
        nmo_edit_report_t report;
        ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_parameter_value(
            plan, param_id, NULL, ref_str, NULL));

        ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
        ASSERT_TRUE(report.ok);
        ASSERT_EQ(target_id, nmo_parameter_object_id(state));

        nmo_edit_report_dispose(&report);
        nmo_edit_plan_destroy(plan);
    }

    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, stores_probe_selector_analysis_metadata) {
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));

    nmo_probe_selector_result_t analysis;
    nmo_probe_selector_result_init(&analysis);
    analysis.mode = NMO_PROBE_SELECTOR_MODE_EXPLICIT_OPERATION;
    analysis.status = NMO_PROBE_SELECTOR_STATUS_SELECTED;
    analysis.selected_operation_id = 3791u;
    analysis.selected_link_id = 3780u;
    analysis.safe_insertion.selected = true;
    analysis.safe_insertion.selected_operation_id = 3791u;
    analysis.safe_insertion.remove_link_id = 3780u;
    analysis.safe_insertion.insert_from_io_id = 3779u;
    analysis.safe_insertion.insert_to_io_id = 3781u;
    analysis.safe_insertion.has_preserved_delay = true;
    analysis.safe_insertion.preserved_delay = 3u;
    ASSERT_EQ(NMO_OK,
              nmo_probe_selector_result_add_candidate(
                  &analysis,
                  &(nmo_probe_selector_candidate_t){
                      .operation_id = 3791u,
                      .link_id = 3780u,
                      .boundary_behavior_id = 3798u,
                      .source_parameter_id = 3789u,
                      .value_parameter_id = 3790u,
                      .dataarray_id = 6067u,
                      .column_type_guid = CKPGUID_STRING,
                      .confidence = 0.85,
                      .role = NMO_PROBE_CANDIDATE_DATA_WRITE_OPERATION,
                  }));

    ASSERT_EQ(NMO_OK, nmo_edit_plan_set_probe_selector_analysis(plan, &analysis));

    const nmo_probe_selector_result_t *stored =
        nmo_edit_plan_get_probe_selector_analysis(plan);
    ASSERT_NOT_NULL(stored);
    ASSERT_EQ(NMO_PROBE_SELECTOR_MODE_EXPLICIT_OPERATION, stored->mode);
    ASSERT_EQ(NMO_PROBE_SELECTOR_STATUS_SELECTED, stored->status);
    ASSERT_EQ(1u, stored->candidate_count);
    ASSERT_EQ(3791u, stored->candidates[0].operation_id);
    ASSERT_EQ(6067u, stored->candidates[0].dataarray_id);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_STRING, stored->candidates[0].column_type_guid));
    ASSERT_TRUE(stored->safe_insertion.selected);
    ASSERT_EQ(3u, stored->safe_insertion.preserved_delay);

    nmo_edit_plan_t *clone = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_clone(plan, &clone));
    const nmo_probe_selector_result_t *cloned =
        nmo_edit_plan_get_probe_selector_analysis(clone);
    ASSERT_NOT_NULL(cloned);
    ASSERT_EQ(1u, cloned->candidate_count);
    ASSERT_EQ(3789u, cloned->candidates[0].source_parameter_id);
    ASSERT_EQ(3790u, cloned->candidates[0].value_parameter_id);

    nmo_edit_plan_destroy(clone);
    nmo_probe_analysis_dispose(&analysis);
    nmo_edit_plan_destroy(plan);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(edit_plan, stores_parameter_value_ops);
    REGISTER_TEST(edit_plan, stores_full_script_edit_ops_and_clones_plan);
    REGISTER_TEST(edit_plan, report_dispose_releases_schema_v2_arrays);
    REGISTER_TEST(edit_plan, report_preserves_distinct_impact_roles);
    REGISTER_TEST(edit_plan, report_owns_schema_v2_output_path);
    REGISTER_TEST(edit_plan, executor_commits_parameter_value_plan);
    REGISTER_TEST(edit_plan, executor_rejects_truncated_manager_counts);
    REGISTER_TEST(edit_plan, executor_rejects_invalid_manager_identifier_links);
    REGISTER_TEST(edit_plan, executor_rejects_cross_section_manager_strings);
    REGISTER_TEST(edit_plan, executor_report_carries_probe_selector_analysis);
    REGISTER_TEST(edit_plan, executor_rolls_back_failed_plan);
    REGISTER_TEST(edit_plan, executor_rolls_back_created_handle_chain_failure);
    REGISTER_TEST(edit_plan, executor_rolls_back_output_destination_and_grown_value);
    REGISTER_TEST(edit_plan, executor_adds_moves_and_removes_scripts);
    REGISTER_TEST(edit_plan, executor_dry_run_reports_without_persisting);
    REGISTER_TEST(edit_plan, executor_writes_manager_parameter_values);
    REGISTER_TEST(edit_plan, executor_writes_display_formatted_manager_parameter_values);
    REGISTER_TEST(edit_plan, executor_resizes_typed_parameter_values_when_requested);
    REGISTER_TEST(edit_plan, executor_rejects_truncated_typed_parameter_values_without_resize);
    REGISTER_TEST(edit_plan, executor_writes_object_reference_display_values);
    REGISTER_TEST(edit_plan, stores_probe_selector_analysis_metadata);
TEST_MAIN_END()
