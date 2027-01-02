/**
 * @file test_edit_plan_transactions.c
 * @brief Fixture-backed edit plan transaction tests for replace-BB, graph fold,
 *        dry-run rollback, semantic risk reporting, and operation diagnostics.
 */

#include "test_edit_plan_helpers.h"

static void run_replace_bb_transaction_case(bool dry_run)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_context_t *ctx = NULL;
    nmo_document_t *document = NULL;
    edit_plan_load_fixture_document(
        NMO_TEST_DATA_FILE("Ballance/base.cmo"), true, &ctx, &document);

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_object_t *object = nmo_object_repository_find_by_id(repo, 343u);
    nmo_behavior_state_t *state = object
        ? (nmo_behavior_state_t *)nmo_object_get_state(object)
        : NULL;
    ASSERT_NOT_NULL(state);
    nmo_guid_t original_guid = state->block_guid;

    nmo_guid_t replacement_guid = nmo_guid_parse("D0B7ADF3-D3FF3CF6");
    nmo_behavior_replace_bb_desc_t replace = {
        .behavior_id = 343u,
        .block_guid = replacement_guid,
        .name = dry_run ? "Plan Dry Replace" : "Plan Replaced BB",
        .block_version = 65536u,
        .preserve_links = true,
        .preserve_params = true,
    };

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_replace_bb(plan, &replace));

    nmo_edit_executor_options_t options = nmo_edit_executor_options_default();
    options.dry_run = dry_run;
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(
        document, plan, dry_run ? &options : NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(dry_run, report.dry_run);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_OK, report.operations[0].status);
    ASSERT_EQ(343u, report.operations[0].result_id);
    if (!dry_run) {
        ASSERT_EQ(1u, report.changed_object_count);
        ASSERT_EQ(343u, report.changed_objects[0].id);
        ASSERT_TRUE(nmo_guid_equals(replacement_guid, state->block_guid));
    } else {
        ASSERT_TRUE(nmo_guid_equals(original_guid, state->block_guid));
    }

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    nmo_document_internal_close_with_context(ctx, document);
}

static void run_closed_fold_transaction_case(bool dry_run)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_context_t *ctx = NULL;
    nmo_document_t *document = NULL;
    edit_plan_load_fixture_document(
        NMO_TEST_DATA_FILE("Ballance/base.cmo"), true, &ctx, &document);

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_object_t *anchor = nmo_object_repository_find_by_id(repo, 4166u);
    nmo_behavior_state_t *anchor_state = anchor
        ? (nmo_behavior_state_t *)nmo_object_get_state(anchor)
        : NULL;
    ASSERT_NOT_NULL(anchor_state);
    nmo_guid_t original_guid = anchor_state->block_guid;

    nmo_object_id_t fold_nodes[] = {
        4166u, 4140u, 4147u, 4157u, 4165u,
        4153u, 4151u, 4155u, 4143u, 4145u,
    };
    nmo_guid_t fold_guid = nmo_guid_parse("42414C07-10000007");
    nmo_behavior_fold_desc_t fold = {
        .parent_id = 4692u,
        .node_ids = fold_nodes,
        .node_count = sizeof(fold_nodes) / sizeof(fold_nodes[0]),
        .anchor_id = 4166u,
        .block_guid = fold_guid,
        .name = dry_run ? "Plan Fold Dry Run" : "Plan Fold Small Graph",
        .block_version = 65536u,
        .preserve_boundary = true,
        .interface_mode = NMO_BEHAVIOR_FOLD_INTERFACE_PRESERVE,
    };

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_fold(plan, &fold));

    nmo_edit_executor_options_t options = nmo_edit_executor_options_default();
    options.dry_run = dry_run;
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(
        document, plan, dry_run ? &options : NULL, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_EQ(dry_run, report.dry_run);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_EQ(NMO_OK, report.operations[0].status);
    ASSERT_EQ(4166u, report.operations[0].result_id);
    if (!dry_run) {
        ASSERT_TRUE(nmo_guid_equals(fold_guid, anchor_state->block_guid));
        ASSERT_NULL(nmo_object_repository_find_by_id(repo, 4140u));
    } else {
        ASSERT_TRUE(nmo_guid_equals(original_guid, anchor_state->block_guid));
        ASSERT_NOT_NULL(nmo_object_repository_find_by_id(repo, 4140u));
    }

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    nmo_document_internal_close_with_context(ctx, document);
}

TEST(edit_plan, executor_replaces_leaf_bb_in_transaction) {
    run_replace_bb_transaction_case(false);
}

TEST(edit_plan, executor_replace_bb_dry_run_rolls_back) {
    run_replace_bb_transaction_case(true);
}

TEST(edit_plan, executor_folds_closed_graph_in_transaction) {
    run_closed_fold_transaction_case(false);
}

TEST(edit_plan, executor_fold_dry_run_rolls_back) {
    run_closed_fold_transaction_case(true);
}

TEST(edit_plan, executor_fold_dry_run_reports_semantic_risks) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_context_t *ctx = NULL;
    nmo_document_t *document = NULL;
    edit_plan_load_fixture_document(
        NMO_TEST_DATA_FILE("Ballance/base.cmo"), true, &ctx, &document);

    nmo_object_id_t fold_nodes[] = {237u, 358u};
    nmo_behavior_fold_desc_t fold = {
        .parent_id = 363u,
        .node_ids = fold_nodes,
        .node_count = sizeof(fold_nodes) / sizeof(fold_nodes[0]),
        .anchor_id = 358u,
        .block_guid = nmo_guid_parse("42414C02-10000002"),
        .name = "Plan Risky Fold",
        .block_version = 65536u,
        .preserve_boundary = false,
        .interface_mode = NMO_BEHAVIOR_FOLD_INTERFACE_PRESERVE,
    };
    nmo_edit_executor_options_t options = nmo_edit_executor_options_default();
    options.dry_run = true;

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_fold(plan, &fold));

    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(document, plan, &options, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_TRUE(report.semantic_risk_count > 0u);
    ASSERT_TRUE(report_has_semantic_risk(&report, "shared_parameter", 0u));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    nmo_document_internal_close_with_context(ctx, document);
}

TEST(edit_plan, executor_merges_edit_plan_semantic_validation) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_context_t *ctx = NULL;
    nmo_document_t *document = NULL;
    edit_plan_load_fixture_document(
        NMO_TEST_DATA_FILE("Ballance/base.cmo"), true, &ctx, &document);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    nmo_behavior_replace_bb_desc_t replace = {
        .behavior_id = 2233u,
        .block_guid = nmo_guid_parse("42414C07-10000007"),
        .name = "Semantic Validator Replace",
        .block_version = 65536u,
        .preserve_links = true,
        .preserve_params = true,
    };
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_replace_bb(plan, &replace));

    nmo_edit_executor_options_t options = nmo_edit_executor_options_default();
    options.dry_run = true;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(document, plan, &options, &report));
    ASSERT_TRUE(report_has_semantic_risk(&report, "message_flow", 2233u));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    nmo_document_internal_close_with_context(ctx, document);
}

TEST(edit_plan, executor_reports_generic_activation_delay_risk) {
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    nmo_context_t *ctx = NULL;
    nmo_document_t *document = NULL;
    edit_plan_load_fixture_document(
        NMO_TEST_DATA_FILE("Nop.cmo"), false, &ctx, &document);

    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_behavior_link(plan, 6u, 5u, NULL, 2u, NULL, 7u));

    nmo_edit_executor_options_t options = nmo_edit_executor_options_default();
    options.dry_run = true;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_executor_execute(document, plan, &options, &report));
    ASSERT_TRUE(report_has_semantic_risk(&report, "activation_delay", 0u));

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    nmo_document_internal_close_with_context(ctx, document);
}

TEST(edit_plan, executor_fold_failure_reports_operation_diagnostic) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_context_t *ctx = NULL;
    nmo_document_t *document = NULL;
    edit_plan_load_fixture_document(
        NMO_TEST_DATA_FILE("Ballance/base.cmo"), true, &ctx, &document);

    nmo_object_id_t fold_nodes[] = {2364u, 2208u};
    nmo_behavior_fold_map_t input_maps[] = {
        {.kind = NMO_BEHAVIOR_FOLD_MAP_INPUT, .old_index = 0u, .new_index = 0u},
        {.kind = NMO_BEHAVIOR_FOLD_MAP_INPUT, .old_index = 1u, .new_index = 1u},
    };
    nmo_behavior_fold_desc_t fold = {
        .parent_id = 4692u,
        .node_ids = fold_nodes,
        .node_count = sizeof(fold_nodes) / sizeof(fold_nodes[0]),
        .anchor_id = 2364u,
        .block_guid = nmo_guid_parse("42414C07-10000007"),
        .name = "Plan Unclosed Fold",
        .block_version = 65536u,
        .preserve_boundary = true,
        .input_maps = input_maps,
        .input_map_count = sizeof(input_maps) / sizeof(input_maps[0]),
        .interface_mode = NMO_BEHAVIOR_FOLD_INTERFACE_PRESERVE,
    };

    nmo_edit_plan_t *plan = NULL;
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_fold(plan, &fold));

    ASSERT_NE(NMO_OK, nmo_edit_executor_execute(document, plan, NULL, &report));
    ASSERT_FALSE(report.ok);
    ASSERT_EQ(1u, report.operation_count);
    ASSERT_STR_EQ("selection_not_closed", report.operations[0].diagnostic_code);
    ASSERT_STR_CONTAINS(report.operations[0].diagnostic_message,
                        "must include child behavior");

    nmo_edit_report_dispose(&report);
    nmo_edit_plan_destroy(plan);
    nmo_document_internal_close_with_context(ctx, document);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(edit_plan, executor_replaces_leaf_bb_in_transaction);
    REGISTER_TEST(edit_plan, executor_replace_bb_dry_run_rolls_back);
    REGISTER_TEST(edit_plan, executor_folds_closed_graph_in_transaction);
    REGISTER_TEST(edit_plan, executor_fold_dry_run_rolls_back);
    REGISTER_TEST(edit_plan, executor_fold_dry_run_reports_semantic_risks);
    REGISTER_TEST(edit_plan, executor_merges_edit_plan_semantic_validation);
    REGISTER_TEST(edit_plan, executor_reports_generic_activation_delay_risk);
    REGISTER_TEST(edit_plan, executor_fold_failure_reports_operation_diagnostic);
TEST_MAIN_END()
