/**
 * @file test_edit_plan_impact.c
 * @brief Edit plan impact reporting tests for node/operation/parameter/link
 *        removals, rewires, script validation, and explicit typed-object edits.
 */

#include "test_edit_plan_helpers.h"

static void execute_remove_node_plan(
    nmo_document_t *document,
    nmo_object_id_t parent_id,
    nmo_object_id_t node_id,
    nmo_edit_report_t *report)
{
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_node(plan, parent_id, node_id, 0u));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(document, plan, NULL, report));
    ASSERT_TRUE(report->ok);
    nmo_edit_plan_destroy(plan);
}

static void assert_removed_node_deletes_operation_and_slots(bool nested_grandchild)
{
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    edit_plan_tree_t tree;
    edit_plan_seed_behavior_tree(&fixture, &tree, true, nested_grandchild);

    nmo_object_id_t op_owner = nested_grandchild ? tree.grandchild_id : tree.child_id;
    nmo_object_id_t operation_id = 0u;
    edit_plan_seed_add_int_operation(
        fixture.document, op_owner, NULL, NULL, NULL, &operation_id);

    nmo_object_id_t in1_slot = 0u, in2_slot = 0u, out_slot = 0u;
    edit_plan_get_operation_slots(
        fixture.repo, operation_id, &in1_slot, &in2_slot, &out_slot);

    nmo_edit_report_t report;
    execute_remove_node_plan(fixture.document, tree.root_id, tree.child_id, &report);
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, operation_id));
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, in1_slot));
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, in2_slot));
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, out_slot));

    ASSERT_TRUE(report_has_impact(
        report.deleted_objects, report.deleted_object_count,
        operation_id, "owned_operation"));
    ASSERT_TRUE(report_has_impact(
        report.deleted_objects, report.deleted_object_count,
        in1_slot, "operation_slot"));
    ASSERT_TRUE(report_has_impact(
        report.deleted_objects, report.deleted_object_count,
        in2_slot, "operation_slot"));
    ASSERT_TRUE(report_has_impact(
        report.deleted_objects, report.deleted_object_count,
        out_slot, "operation_slot"));

    nmo_edit_report_dispose(&report);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_remove_node_detached_link_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    edit_plan_tree_t tree;
    edit_plan_seed_behavior_tree(&fixture, &tree, true, false);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_io(plan, tree.root_id, NMO_SCRIPT_EDIT_IO_INPUT, "Enter"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_io(plan, tree.child_id, NMO_SCRIPT_EDIT_IO_INPUT, "Child In"));
    nmo_edit_handle_ref_t from_ref = edit_plan_test_handle_ref(0u, "io");
    nmo_edit_handle_ref_t to_ref = edit_plan_test_handle_ref(1u, "io");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_behavior_link(
        plan, tree.root_id, 0u, &from_ref, 0u, &to_ref, 0u));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(3u, report.operation_count);
    const nmo_object_id_t linked_child_io_id = report.operations[1].result_id;
    const nmo_object_id_t link_id = report.operations[2].result_id;
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    execute_remove_node_plan(fixture.document, tree.root_id, tree.child_id, &report);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_REMOVE_NODE, report.operations[0].kind);
    ASSERT_TRUE(report_has_impact(
        report.deleted_objects, report.deleted_object_count,
        link_id, "detached_control_link"));
    ASSERT_TRUE(report_contains_object_id(
        report.deleted_objects, report.deleted_object_count, linked_child_io_id));

    nmo_edit_report_dispose(&report);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_remove_node_parameter_edge_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    edit_plan_tree_t tree;
    edit_plan_seed_behavior_tree(&fixture, &tree, true, false);

    nmo_script_edit_tx_t *seed_tx = NULL;
    nmo_object_id_t source_id = 0u, target_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed param edge", &seed_tx));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(
        seed_tx, tree.root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_INT, "Source", &source_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(
        seed_tx, tree.child_id, NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_INT, "Target", &target_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(seed_tx, source_id, target_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    nmo_edit_report_t report;
    execute_remove_node_plan(fixture.document, tree.root_id, tree.child_id, &report);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_REMOVE_NODE, report.operations[0].kind);
    ASSERT_TRUE(report_has_impact(
        report.changed_objects, report.changed_object_count,
        source_id, "parameter_edge_source"));
    ASSERT_TRUE(report_contains_object_id(
        report.deleted_objects, report.deleted_object_count, target_id));

    nmo_edit_report_dispose(&report);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_detaches_removed_node_parameter_edges) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    edit_plan_tree_t tree;
    edit_plan_seed_behavior_tree(&fixture, &tree, true, false);

    nmo_script_edit_tx_t *seed_tx = NULL;
    nmo_object_id_t source_id = 0u, target_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed param edge", &seed_tx));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(
        seed_tx, tree.root_id, NMO_SCRIPT_EDIT_PARAM_OUT, CKPGUID_INT, "Source", &source_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(
        seed_tx, tree.child_id, NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_INT, "Target", &target_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(seed_tx, source_id, target_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    nmo_object_t *source_obj = nmo_object_repository_find_by_id(fixture.repo, source_id);
    nmo_parameterout_state_t *source_state = source_obj
        ? (nmo_parameterout_state_t *)nmo_object_get_state(source_obj)
        : NULL;
    ASSERT_NOT_NULL(source_state);
    ASSERT_EQ(0u, source_state->destination_count);
    ASSERT_NULL(source_state->destination_ids);

    nmo_edit_report_t report;
    execute_remove_node_plan(fixture.document, tree.root_id, tree.child_id, &report);

    source_obj = nmo_object_repository_find_by_id(fixture.repo, source_id);
    source_state = source_obj
        ? (nmo_parameterout_state_t *)nmo_object_get_state(source_obj)
        : NULL;
    ASSERT_NOT_NULL(source_state);
    ASSERT_EQ(0u, source_state->destination_count);
    ASSERT_NULL(source_state->destination_ids);
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, target_id));

    nmo_edit_report_dispose(&report);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_nested_removed_node_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    edit_plan_tree_t tree;
    edit_plan_seed_behavior_tree(&fixture, &tree, true, true);

    nmo_script_edit_tx_t *seed_tx = NULL;
    nmo_object_id_t grandchild_param_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed nested param", &seed_tx));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(
        seed_tx, tree.grandchild_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
        CKPGUID_INT, "Nested", &grandchild_param_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    nmo_edit_report_t report;
    execute_remove_node_plan(fixture.document, tree.root_id, tree.child_id, &report);
    ASSERT_TRUE(report_contains_object_id(
        report.deleted_objects, report.deleted_object_count, tree.grandchild_id));
    ASSERT_TRUE(report_contains_object_id(
        report.deleted_objects, report.deleted_object_count, grandchild_param_id));

    nmo_edit_report_dispose(&report);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_nested_removed_node_parameter_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    edit_plan_tree_t tree;
    edit_plan_seed_behavior_tree(&fixture, &tree, true, true);

    nmo_script_edit_tx_t *seed_tx = NULL;
    nmo_object_id_t source_id = 0u, target_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed nested edge", &seed_tx));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(
        seed_tx, tree.child_id, NMO_SCRIPT_EDIT_PARAM_OUT, CKPGUID_INT, "Source", &source_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(
        seed_tx, tree.grandchild_id, NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_INT, "Target", &target_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(seed_tx, source_id, target_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    nmo_edit_report_t report;
    execute_remove_node_plan(fixture.document, tree.root_id, tree.child_id, &report);
    ASSERT_TRUE(report_has_impact(
        report.changed_objects, report.changed_object_count,
        target_id, "parameter_edge_target"));

    nmo_edit_report_dispose(&report);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_removed_node_operation_impact) {
    assert_removed_node_deletes_operation_and_slots(false);
}

TEST(edit_plan, executor_reports_removed_node_control_link_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    edit_plan_tree_t tree;
    edit_plan_seed_behavior_tree(&fixture, &tree, true, true);

    nmo_script_edit_tx_t *seed_tx = NULL;
    nmo_object_id_t out_io_id = 0u, in_io_id = 0u, link_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed nested link", &seed_tx));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(
        seed_tx, tree.grandchild_id, NMO_SCRIPT_EDIT_IO_OUTPUT, "Out", &out_io_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(
        seed_tx, tree.grandchild_id, NMO_SCRIPT_EDIT_IO_INPUT, "In", &in_io_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_behavior_link(
        seed_tx, tree.child_id, out_io_id, in_io_id, 0u, &link_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    nmo_edit_report_t report;
    execute_remove_node_plan(fixture.document, tree.root_id, tree.child_id, &report);
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, link_id));
    ASSERT_TRUE(report_has_impact(
        report.deleted_objects, report.deleted_object_count, link_id, "owned_link"));

    nmo_edit_report_dispose(&report);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_deletes_nested_removed_node_operations) {
    assert_removed_node_deletes_operation_and_slots(true);
}

TEST(edit_plan, executor_detaches_nested_removed_node_control_links) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    edit_plan_tree_t tree;
    edit_plan_seed_behavior_tree(&fixture, &tree, true, true);

    nmo_script_edit_tx_t *seed_tx = NULL;
    nmo_object_id_t root_io_id = 0u, grandchild_io_id = 0u, link_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_script_edit_begin(
        fixture.document, "seed nested external link", &seed_tx));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(
        seed_tx, tree.root_id, NMO_SCRIPT_EDIT_IO_INPUT, "Enter", &root_io_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(
        seed_tx, tree.grandchild_id, NMO_SCRIPT_EDIT_IO_INPUT, "Nested In", &grandchild_io_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

    nmo_document_edit_t *raw_edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(
        fixture.document, "seed external nested link", &raw_edit));
    ASSERT_EQ(NMO_OK, nmo_behavior_edit_add_link(
        raw_edit, tree.root_id, root_io_id, grandchild_io_id, 0, &link_id));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(raw_edit));

    nmo_edit_report_t report;
    execute_remove_node_plan(fixture.document, tree.root_id, tree.child_id, &report);

    nmo_object_t *root_obj = nmo_object_repository_find_by_id(fixture.repo, tree.root_id);
    nmo_behavior_state_t *root_state = root_obj
        ? (nmo_behavior_state_t *)nmo_object_get_state(root_obj)
        : NULL;
    ASSERT_NOT_NULL(root_state);
    for (size_t i = 0u; i < root_state->sub_behavior_links.count; ++i) {
        ASSERT_NE(link_id, nmo_behavior_ref_array_get_id(&root_state->sub_behavior_links, i));
    }
    nmo_edit_report_dispose(&report);

    nmo_object_id_t follow_operation = 0u;
    edit_plan_seed_add_int_operation(
        fixture.document, tree.root_id, NULL, NULL, NULL, &follow_operation);
    ASSERT_TRUE(follow_operation != 0u);

    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_rewire_operation_slot_parameter_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    edit_plan_tree_t tree;
    edit_plan_seed_behavior_tree(&fixture, &tree, false, false);

    nmo_object_id_t operation_id = 0u;
    edit_plan_seed_add_int_operation(
        fixture.document, tree.root_id, NULL, NULL, NULL, &operation_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(
        plan, tree.root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_INT, "Replacement A"));
    nmo_edit_handle_ref_t in1_ref = edit_plan_test_handle_ref(0u, "parameter");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_rewire_operation(
        plan, operation_id, NMO_SCRIPT_EDIT_OP_SLOT_IN1,
        0u, &in1_ref, 0u, NULL, 0u, NULL));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(NMO_OK, report.operations[1].status);
    ASSERT_TRUE(report.operations[0].result_id != 0u);
    ASSERT_TRUE(report_has_impact(
        report.changed_objects, report.changed_object_count,
        report.operations[0].result_id, "operation_slot_parameter"));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_add_operation_slot_parameter_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    edit_plan_tree_t tree;
    edit_plan_seed_behavior_tree(&fixture, &tree, false, false);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(
        plan, tree.root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_INT, "A"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(
        plan, tree.root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_INT, "B"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(
        plan, tree.root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_INT, "Out"));
    nmo_edit_handle_ref_t in1_ref = edit_plan_test_handle_ref(0u, "parameter");
    nmo_edit_handle_ref_t in2_ref = edit_plan_test_handle_ref(1u, "parameter");
    nmo_edit_handle_ref_t out_ref = edit_plan_test_handle_ref(2u, "parameter");
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_operation(
        plan, tree.root_id, nmo_guid_parse("33CC6B49-3589282B"),
        0u, &in1_ref, 0u, &in2_ref, 0u, &out_ref));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(NMO_OK, report.operations[3].status);

    const nmo_object_id_t in1_id = report.operations[0].result_id;
    const nmo_object_id_t in2_id = report.operations[1].result_id;
    const nmo_object_id_t out_id = report.operations[2].result_id;
    const nmo_object_id_t operation_id = report.operations[3].result_id;
    ASSERT_TRUE(report_has_impact(
        report.changed_objects, report.changed_object_count,
        in1_id, "operation_slot_parameter"));
    ASSERT_TRUE(report_has_impact(
        report.changed_objects, report.changed_object_count,
        in2_id, "operation_slot_parameter"));
    ASSERT_TRUE(report_has_impact(
        report.changed_objects, report.changed_object_count,
        out_id, "operation_slot_parameter"));

    nmo_object_id_t in1_slot_id = 0u, in2_slot_id = 0u, out_slot_id = 0u;
    edit_plan_get_operation_slots(
        fixture.repo, operation_id, &in1_slot_id, &in2_slot_id, &out_slot_id);
    ASSERT_NE(0u, in1_slot_id);
    ASSERT_NE(0u, in2_slot_id);
    ASSERT_NE(0u, out_slot_id);
    ASSERT_NE(in1_id, in1_slot_id);
    ASSERT_NE(in2_id, in2_slot_id);
    ASSERT_NE(out_id, out_slot_id);

    nmo_object_t *in1_slot_obj = nmo_object_repository_find_by_id(fixture.repo, in1_slot_id);
    nmo_object_t *in2_slot_obj = nmo_object_repository_find_by_id(fixture.repo, in2_slot_id);
    nmo_object_t *out_slot_obj = nmo_object_repository_find_by_id(fixture.repo, out_slot_id);
    ASSERT_NOT_NULL(in1_slot_obj);
    ASSERT_NOT_NULL(in2_slot_obj);
    ASSERT_NOT_NULL(out_slot_obj);
    ASSERT_EQ(NMO_CID_PARAMETERIN, nmo_object_get_class_id(in1_slot_obj));
    ASSERT_EQ(NMO_CID_PARAMETERIN, nmo_object_get_class_id(in2_slot_obj));
    ASSERT_EQ(NMO_CID_PARAMETEROUT, nmo_object_get_class_id(out_slot_obj));

    const nmo_parameterin_state_t *in1_slot_state =
        (const nmo_parameterin_state_t *)nmo_object_get_state(in1_slot_obj);
    const nmo_parameterin_state_t *in2_slot_state =
        (const nmo_parameterin_state_t *)nmo_object_get_state(in2_slot_obj);
    const nmo_parameterout_state_t *out_slot_state =
        (const nmo_parameterout_state_t *)nmo_object_get_state(out_slot_obj);
    ASSERT_NOT_NULL(in1_slot_state);
    ASSERT_NOT_NULL(in2_slot_state);
    ASSERT_NOT_NULL(out_slot_state);
    ASSERT_EQ(in1_id, nmo_parameterin_source_id(in1_slot_state));
    ASSERT_EQ(in2_id, nmo_parameterin_source_id(in2_slot_state));
    ASSERT_EQ(1u, out_slot_state->destination_count);
    ASSERT_EQ(out_id, nmo_parameterout_destination_id(out_slot_state, 0u));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_operation(plan, operation_id));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_REMOVE_OPERATION, report.operations[0].kind);
    ASSERT_TRUE(report_has_impact(
        report.deleted_objects, report.deleted_object_count, in1_slot_id, "operation_slot"));
    ASSERT_TRUE(report_has_impact(
        report.deleted_objects, report.deleted_object_count, in2_slot_id, "operation_slot"));
    ASSERT_TRUE(report_has_impact(
        report.deleted_objects, report.deleted_object_count, out_slot_id, "operation_slot"));
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, in1_slot_id));
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, in2_slot_id));
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, out_slot_id));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_remove_parameter_operation_slot_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    edit_plan_tree_t tree;
    edit_plan_seed_behavior_tree(&fixture, &tree, false, false);

    nmo_object_id_t in1_id = 0u, operation_id = 0u;
    edit_plan_seed_add_int_operation(
        fixture.document, tree.root_id, &in1_id, NULL, NULL, &operation_id);

    nmo_object_id_t in1_slot_id = 0u;
    edit_plan_get_operation_slots(fixture.repo, operation_id, &in1_slot_id, NULL, NULL);
    nmo_object_t *op_obj = nmo_object_repository_find_by_id(fixture.repo, operation_id);
    nmo_parameteroperation_state_t *op_state =
        (nmo_parameteroperation_state_t *)nmo_object_get_state(op_obj);
    nmo_object_t *in1_slot_obj = nmo_object_repository_find_by_id(fixture.repo, in1_slot_id);
    nmo_parameterin_state_t *in1_slot_state = in1_slot_obj
        ? (nmo_parameterin_state_t *)nmo_object_get_state(in1_slot_obj)
        : NULL;
    ASSERT_NOT_NULL(in1_slot_state);
    ASSERT_EQ(in1_id, nmo_parameterin_source_id(in1_slot_state));

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_parameter(plan, in1_id, true));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_EDIT_OP_REMOVE_PARAMETER, report.operations[0].kind);
    ASSERT_TRUE(report_has_impact(
        report.changed_objects, report.changed_object_count,
        in1_slot_id, "parameter_edge_target"));
    ASSERT_EQ(in1_slot_id, nmo_parameteroperation_in1_id(op_state));
    ASSERT_EQ(0u, nmo_parameterin_source_id(in1_slot_state));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_remove_parameter_edge_impact) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    edit_plan_tree_t tree;
    edit_plan_seed_behavior_tree(&fixture, &tree, false, false);

    static const struct {
        bool remove_source;
        const char *expected_role;
    } cases[] = {
        {true, "parameter_edge_target"},
        {false, "parameter_edge_source"},
    };

    for (size_t i = 0u; i < 2u; ++i) {
        nmo_script_edit_tx_t *seed_tx = NULL;
        nmo_object_id_t source_id = 0u, target_id = 0u;
        ASSERT_EQ(NMO_OK, nmo_script_edit_begin(fixture.document, "seed edge", &seed_tx));
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(
            seed_tx, tree.root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
            CKPGUID_INT, i == 0u ? "Source" : "Source2", &source_id));
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(
            seed_tx, tree.root_id, NMO_SCRIPT_EDIT_PARAM_IN,
            CKPGUID_INT, i == 0u ? "Target" : "Target2", &target_id));
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(seed_tx, source_id, target_id));
        ASSERT_EQ(NMO_OK, nmo_script_edit_commit(seed_tx));

        nmo_edit_plan_t *plan = NULL;
        nmo_edit_report_t report;
        ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
        ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_parameter(
            plan, cases[i].remove_source ? source_id : target_id, true));

        ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
        ASSERT_TRUE(report.ok);
        ASSERT_EQ(1u, report.operation_count);
        ASSERT_EQ(NMO_EDIT_OP_REMOVE_PARAMETER, report.operations[0].kind);
        ASSERT_TRUE(report_has_impact(
            report.changed_objects, report.changed_object_count,
            cases[i].remove_source ? target_id : source_id,
            cases[i].expected_role));

        nmo_edit_report_dispose(&report);
        nmo_edit_plan_destroy(plan);
    }

    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_runs_script_ops_and_records_validation) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t root_id = 0u;
    create_object_or_fail(fixture.document, NMO_CID_BEHAVIOR, "Root", &root_id);

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_io(plan, root_id, NMO_SCRIPT_EDIT_IO_INPUT, "In"));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_parameter(
        plan, root_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_STRING, "Local"));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(fixture.document, plan, NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(NMO_OK, report.validation.final_status);
    ASSERT_EQ(NMO_OK, report.validation.reference_status);
    ASSERT_EQ(NMO_OK, report.validation.behavior_index_status);
    ASSERT_EQ(NMO_OK, report.validation.interface_status);
    ASSERT_EQ(2u, report.operation_count);
    ASSERT_EQ(NMO_OK, report.operations[0].status);
    ASSERT_EQ(NMO_OK, report.operations[1].status);
    ASSERT_TRUE(report.operations[0].result_id != 0u);
    ASSERT_TRUE(report.operations[1].result_id != 0u);
    ASSERT_EQ(1u, report.operations[0].handle_count);
    ASSERT_STR_EQ("io", report.operations[0].handles[0].name);
    ASSERT_EQ(report.operations[0].result_id, report.operations[0].handles[0].id);
    ASSERT_EQ(1u, report.operations[1].handle_count);
    ASSERT_STR_EQ("parameter", report.operations[1].handles[0].name);
    ASSERT_EQ(report.operations[1].result_id, report.operations[1].handles[0].id);
    ASSERT_TRUE(report.created_object_count >= 2u);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_explicit_dataarray_cell_values) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t dataarray_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        fixture.document, 0, "Typed data array", CKPGUID_DATAARRAY, &dataarray_id, NULL));

    nmo_object_t *object = nmo_object_repository_find_by_id(fixture.repo, dataarray_id);
    nmo_dataarray_state_t *state = (nmo_dataarray_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            nmo_context_get_type_registry(fixture.ctx), object, CKPGUID_DATAARRAY);
    nmo_arena_t *arena = nmo_document_internal_arena(fixture.document);
    ASSERT_NOT_NULL(state);
    ASSERT_NOT_NULL(arena);

    state->column_count = 1u;
    state->row_count = 1u;
    state->column_formats = (nmo_dataarray_column_format_t *)nmo_arena_alloc(
        arena, sizeof(*state->column_formats), _Alignof(nmo_dataarray_column_format_t));
    state->rows = (nmo_dataarray_row_t *)nmo_arena_alloc(
        arena, sizeof(*state->rows), _Alignof(nmo_dataarray_row_t));
    ASSERT_NOT_NULL(state->column_formats);
    ASSERT_NOT_NULL(state->rows);
    memset(state->column_formats, 0, sizeof(*state->column_formats));
    memset(state->rows, 0, sizeof(*state->rows));
    state->column_formats[0].type = CKARRAYTYPE_INT;
    state->rows[0].column_count = 1u;
    state->rows[0].cells = (nmo_dataarray_cell_t *)nmo_arena_alloc(
        arena, sizeof(*state->rows[0].cells), _Alignof(nmo_dataarray_cell_t));
    ASSERT_NOT_NULL(state->rows[0].cells);
    memset(state->rows[0].cells, 0, sizeof(*state->rows[0].cells));
    state->rows[0].cells[0].int_value = 7;

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_data_cell(plan, dataarray_id, 0u, 0u, "11"));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(
        fixture.document, plan, &(nmo_edit_executor_options_t){0}, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(11, state->rows[0].cells[0].int_value);

    const nmo_edit_object_impact_t *impact = report_find_impact(
        report.changed_objects, report.changed_object_count, dataarray_id, "data_cell");
    ASSERT_NOT_NULL(impact);
    ASSERT_TRUE(impact->has_data_cell_before);
    ASSERT_EQ(CKARRAYTYPE_INT, impact->before_data_cell_type);
    ASSERT_STR_EQ("7", impact->before_data_cell_value);
    ASSERT_TRUE(impact->has_data_cell_after);
    ASSERT_EQ(CKARRAYTYPE_INT, impact->after_data_cell_type);
    ASSERT_STR_EQ("11", impact->after_data_cell_value);
    ASSERT_EQ(0, nmo_object_get_class_id(object));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_explicit_behavior_interface_policy) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t behavior_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        fixture.document, 0, "Typed behavior", CKPGUID_BEHAVIOR, &behavior_id, NULL));
    nmo_object_t *object = nmo_object_repository_find_by_id(fixture.repo, behavior_id);
    nmo_behavior_state_t *state = (nmo_behavior_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            nmo_context_get_type_registry(fixture.ctx), object, CKPGUID_BEHAVIOR);
    ASSERT_NOT_NULL(state);
    state->has_interface = true;

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_interface_policy(
        plan, behavior_id, NMO_SCRIPT_EDIT_INTERFACE_REMOVE));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(
        fixture.document, plan, &(nmo_edit_executor_options_t){0}, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_FALSE(state->has_interface);

    const nmo_edit_object_impact_t *impact = report_find_impact(
        report.changed_objects, report.changed_object_count, behavior_id, "primary");
    ASSERT_NOT_NULL(impact);
    ASSERT_TRUE(impact->has_interface_before);
    ASSERT_TRUE(impact->before_has_interface);
    ASSERT_TRUE(impact->has_interface_after);
    ASSERT_FALSE(impact->after_has_interface);
    ASSERT_EQ(0, nmo_object_get_class_id(object));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_explicit_behavior_link_delay) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t link_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        fixture.document, 0, "Typed behavior link", CKPGUID_BEHAVIORLINK, &link_id, NULL));
    nmo_object_t *object = nmo_object_repository_find_by_id(fixture.repo, link_id);
    nmo_behaviorlink_state_t *state = (nmo_behaviorlink_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            nmo_context_get_type_registry(fixture.ctx), object, CKPGUID_BEHAVIORLINK);
    ASSERT_NOT_NULL(state);
    state->activation_delay = 2;
    state->initial_activation_delay = 2;

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_set_behavior_link_delay(plan, link_id, 5u));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(
        fixture.document, plan, &(nmo_edit_executor_options_t){0}, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(5, state->activation_delay);
    ASSERT_EQ(5, state->initial_activation_delay);

    const nmo_edit_object_impact_t *impact = report_find_impact(
        report.changed_objects, report.changed_object_count, link_id, "primary");
    ASSERT_NOT_NULL(impact);
    ASSERT_TRUE(impact->has_control_link_before);
    ASSERT_EQ(2u, impact->before_activation_delay);
    ASSERT_TRUE(impact->has_control_link_after);
    ASSERT_EQ(5u, impact->after_activation_delay);
    ASSERT_EQ(0, nmo_object_get_class_id(object));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_reports_explicit_parameter_operation_removal) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    nmo_object_id_t owner_id = 0u, behavior_id = 0u, operation_id = 0u;
    create_object_or_fail(fixture.document, NMO_CID_3DENTITY, "Owner", &owner_id);
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        fixture.document, 0, "Typed behavior", CKPGUID_BEHAVIOR, &behavior_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        fixture.document, 0, "Typed parameter operation",
        CKPGUID_PARAMETEROPERATION, &operation_id, NULL));

    const nmo_type_registry_t *registry = nmo_context_get_type_registry(fixture.ctx);
    nmo_object_t *owner_object = nmo_object_repository_find_by_id(fixture.repo, owner_id);
    nmo_object_t *behavior_object = nmo_object_repository_find_by_id(fixture.repo, behavior_id);
    nmo_object_t *operation_object = nmo_object_repository_find_by_id(fixture.repo, operation_id);
    nmo_behavior_state_t *behavior_state = (nmo_behavior_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(registry, behavior_object, CKPGUID_BEHAVIOR);
    nmo_parameteroperation_state_t *operation_state = (nmo_parameteroperation_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, operation_object, CKPGUID_PARAMETEROPERATION);
    nmo_beobject_state_t *owner_state = owner_object
        ? (nmo_beobject_state_t *)nmo_object_get_state(owner_object)
        : NULL;
    ASSERT_NOT_NULL(owner_state);
    ASSERT_NOT_NULL(behavior_state);
    ASSERT_NOT_NULL(operation_state);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(&owner_state->scripts, behavior_id));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&behavior_state->operations, operation_id, NULL));
    const nmo_guid_t operation_guid = nmo_guid_parse("33CC6B49-3589282B");
    operation_state->operation_guid = operation_guid;
    behavior_state->flags |= 0x00000002u;
    nmo_behavior_set_owner_id(behavior_state, owner_id);
    nmo_parameteroperation_set_owner_id(operation_state, behavior_id);
    operation_state->has_owner = 1u;
    ASSERT_EQ(0, nmo_object_get_class_id(behavior_object));
    ASSERT_EQ(0, nmo_object_get_class_id(operation_object));

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_operation(plan, operation_id));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(
        fixture.document, plan, &(nmo_edit_executor_options_t){0}, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, operation_id));

    const nmo_edit_object_impact_t *impact = report_find_impact(
        report.deleted_objects, report.deleted_object_count, operation_id, "primary");
    ASSERT_NOT_NULL(impact);
    ASSERT_TRUE(impact->has_operation_slot_before);
    ASSERT_TRUE(nmo_guid_equals(operation_guid, impact->before_operation_guid));
    ASSERT_FALSE(impact->before_has_in1_parameter);
    ASSERT_FALSE(impact->before_has_in2_parameter);
    ASSERT_FALSE(impact->before_has_out_parameter);

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST(edit_plan, executor_detaches_explicit_parameter_connections) {
    edit_plan_fixture_t fixture;
    edit_plan_fixture_init(&fixture);

    edit_plan_tree_t tree;
    edit_plan_seed_behavior_tree(&fixture, &tree, false, false);

    nmo_object_id_t source_id = 0u, target_id = 0u, operation_id = 0u;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        fixture.document, 0, "Typed output", CKPGUID_PARAMETEROUT, &source_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        fixture.document, 0, "Typed input", CKPGUID_PARAMETERIN, &target_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        fixture.document, 0, "Typed operation", CKPGUID_PARAMETEROPERATION, &operation_id, NULL));

    const nmo_type_registry_t *registry = nmo_context_get_type_registry(fixture.ctx);
    nmo_object_t *behavior_object = nmo_object_repository_find_by_id(fixture.repo, tree.root_id);
    nmo_object_t *source_object = nmo_object_repository_find_by_id(fixture.repo, source_id);
    nmo_object_t *target_object = nmo_object_repository_find_by_id(fixture.repo, target_id);
    nmo_object_t *operation_object = nmo_object_repository_find_by_id(fixture.repo, operation_id);
    nmo_behavior_state_t *behavior_state =
        (nmo_behavior_state_t *)nmo_object_get_state(behavior_object);
    nmo_parameterout_state_t *source_state = (nmo_parameterout_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, source_object, CKPGUID_PARAMETEROUT);
    nmo_parameterin_state_t *target_state = (nmo_parameterin_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, target_object, CKPGUID_PARAMETERIN);
    nmo_parameteroperation_state_t *operation_state = (nmo_parameteroperation_state_t *)
        nmo_type_query_object_get_ancestor_state_by_guid(
            registry, operation_object, CKPGUID_PARAMETEROPERATION);
    ASSERT_NOT_NULL(behavior_state);
    ASSERT_NOT_NULL(source_state);
    ASSERT_NOT_NULL(target_state);
    ASSERT_NOT_NULL(operation_state);

    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&behavior_state->out_parameters, source_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&behavior_state->in_parameters, target_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&behavior_state->operations, operation_id, NULL));
    source_state->base.type_guid = CKPGUID_INT;
    nmo_parameterout_set_owner_id(source_state, tree.root_id);
    target_state->type_guid = CKPGUID_INT;
    nmo_parameterin_set_owner_id(target_state, tree.root_id);
    operation_state->operation_guid = nmo_guid_parse("33CC6B49-3589282B");
    nmo_parameteroperation_set_owner_id(operation_state, tree.root_id);
    operation_state->has_owner = 1u;
    nmo_parameteroperation_set_in1_id(operation_state, source_id);
    operation_state->has_in1 = 1u;
    ASSERT_EQ(0, nmo_object_get_class_id(source_object));
    ASSERT_EQ(0, nmo_object_get_class_id(target_object));
    ASSERT_EQ(0, nmo_object_get_class_id(operation_object));

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_connect_parameter(plan, source_id, target_id, NULL));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(
        fixture.document, plan, &(nmo_edit_executor_options_t){0}, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(source_id, nmo_parameterin_source_id(target_state));
    ASSERT_EQ(0u, source_state->destination_count);
    ASSERT_NULL(source_state->destination_ids);
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_parameter(plan, source_id, false));
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_edit_executor_execute(
        fixture.document, plan, &(nmo_edit_executor_options_t){0}, &report));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(fixture.repo, source_id));
    ASSERT_EQ(source_id, nmo_parameterin_source_id(target_state));
    ASSERT_TRUE(operation_state->has_in1);
    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);

    plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_parameter(plan, source_id, true));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(
        fixture.document, plan, &(nmo_edit_executor_options_t){0}, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_NULL(nmo_object_repository_find_by_id(fixture.repo, source_id));
    ASSERT_EQ(0u, nmo_parameterin_source_id(target_state));
    ASSERT_FALSE(operation_state->has_in1);
    ASSERT_EQ(0u, nmo_parameteroperation_in1_id(operation_state));
    ASSERT_TRUE(report_has_impact(
        report.changed_objects, report.changed_object_count,
        target_id, "parameter_edge_target"));
    ASSERT_TRUE(report_has_impact(
        report.changed_objects, report.changed_object_count,
        operation_id, "operation_slot_owner"));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    edit_plan_fixture_dispose(&fixture);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(edit_plan, executor_reports_remove_node_detached_link_impact);
    REGISTER_TEST(edit_plan, executor_reports_remove_node_parameter_edge_impact);
    REGISTER_TEST(edit_plan, executor_detaches_removed_node_parameter_edges);
    REGISTER_TEST(edit_plan, executor_reports_nested_removed_node_impact);
    REGISTER_TEST(edit_plan, executor_reports_nested_removed_node_parameter_impact);
    REGISTER_TEST(edit_plan, executor_reports_removed_node_operation_impact);
    REGISTER_TEST(edit_plan, executor_reports_removed_node_control_link_impact);
    REGISTER_TEST(edit_plan, executor_deletes_nested_removed_node_operations);
    REGISTER_TEST(edit_plan, executor_detaches_nested_removed_node_control_links);
    REGISTER_TEST(edit_plan, executor_reports_add_operation_slot_parameter_impact);
    REGISTER_TEST(edit_plan, executor_reports_rewire_operation_slot_parameter_impact);
    REGISTER_TEST(edit_plan, executor_reports_remove_parameter_operation_slot_impact);
    REGISTER_TEST(edit_plan, executor_reports_remove_parameter_edge_impact);
    REGISTER_TEST(edit_plan, executor_runs_script_ops_and_records_validation);
    REGISTER_TEST(edit_plan, executor_reports_explicit_dataarray_cell_values);
    REGISTER_TEST(edit_plan, executor_reports_explicit_behavior_interface_policy);
    REGISTER_TEST(edit_plan, executor_reports_explicit_behavior_link_delay);
    REGISTER_TEST(edit_plan, executor_reports_explicit_parameter_operation_removal);
    REGISTER_TEST(edit_plan, executor_detaches_explicit_parameter_connections);
TEST_MAIN_END()
