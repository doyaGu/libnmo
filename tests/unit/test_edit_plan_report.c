#include "test_framework.h"
#include "../../src/core/array_size.h"
#include "../../src/edit/edit_plan_internal.h"
#include "edit/nmo_edit_plan.h"

#include <stdlib.h>
#include <string.h>

TEST(edit_plan, array_sizing_checks_counts_and_growth_before_allocation)
{
    const size_t width = sizeof(nmo_edit_op_t);
    const size_t limit = SIZE_MAX / width;
    size_t total;
    ASSERT_TRUE(nmo_array_checked_count(0, 0, width, &total));
    ASSERT_EQ(0u, total);
    ASSERT_TRUE(nmo_array_checked_count(limit - 1u, 1u, width, &total));
    ASSERT_EQ(limit, total);
    ASSERT_TRUE(!nmo_array_checked_count(limit, 1u, width, &total));
    ASSERT_TRUE(!nmo_array_checked_count(SIZE_MAX, 1u, width, &total));
    ASSERT_EQ(limit, total);
    ASSERT_EQ(8u, nmo_array_growth_capacity(0u, 1u, width));
    ASSERT_EQ(32u, nmo_array_growth_capacity(8u, 17u, width));
    ASSERT_EQ(limit, nmo_array_growth_capacity(limit - 1u, limit, width));
}

TEST(edit_plan, append_and_clone_preserve_plan_on_size_rejection)
{
    nmo_edit_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_operation(plan, 42u));
    nmo_edit_op_t *original = plan->ops;
    size_t capacity = plan->capacity;
    size_t limit = SIZE_MAX / sizeof(*original);

    /* Supply only the boundary count. Rejection must precede any array access. */
    plan->count = limit;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_edit_plan_add_remove_operation(plan, 43u));
    ASSERT_EQ(limit, plan->count);
    plan->count = limit + 1u;
    nmo_edit_plan_t *clone = NULL;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_edit_plan_clone(plan, &clone));
    ASSERT_NULL(clone);
    ASSERT_EQ(limit + 1u, plan->count);
    ASSERT_TRUE(original == plan->ops);
    ASSERT_EQ(capacity, plan->capacity);
    ASSERT_EQ(42u, original[0].primary_id);

    plan->count = 1u;
    ASSERT_EQ(NMO_OK, nmo_edit_plan_add_remove_operation(plan, 43u));
    ASSERT_EQ(NMO_OK, nmo_edit_plan_clone(plan, &clone));
    ASSERT_EQ(43u, clone->ops[1].primary_id);
    nmo_edit_plan_destroy(clone);
    nmo_edit_plan_destroy(plan);
}

TEST(edit_plan, report_rejects_unrepresentable_operation_indices)
{
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_operation_handle(&report, 0, "first", 11u));
    nmo_edit_operation_result_t *original = report.operations;
    const size_t indices[] = {SIZE_MAX / sizeof(*original), SIZE_MAX};
    for (size_t i = 0; i < sizeof(indices) / sizeof(indices[0]); ++i) {
        ASSERT_EQ(NMO_ERR_NOMEM, nmo_edit_report_add_operation_handle(&report, indices[i],
                                                                      "later", 22u));
        ASSERT_TRUE(report.operations == original);
        ASSERT_EQ(1u, report.operation_count);
        ASSERT_EQ(1u, original->handle_count);
        ASSERT_STR_EQ("first", original->handles[0].name);
    }
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_operation_handle(&report, 1u, "later", 22u));
    ASSERT_EQ(22u, report.operations[1].handles[0].id);
    nmo_edit_report_dispose(&report);
}

static size_t merge_allocations_left;

static void *merge_alloc_until_failure(size_t size)
{
    if (merge_allocations_left == 0u) {
        return NULL;
    }
    --merge_allocations_left;
    return malloc(size);
}

static void fill_merge_report(nmo_edit_report_t *report, nmo_object_id_t id, const char *name)
{
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(report));
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_operation_handle(report, 0, name, id));
    ASSERT_EQ(NMO_OK, edit_report_set_operation_diagnostic(report, 0, "code", name));
    nmo_edit_op_kind_t kind = NMO_EDIT_OP_ADD_NODE;
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_changed_object(report, id, kind, "changed"));
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_created_object(report, id, kind, "created"));
    ASSERT_EQ(NMO_OK, nmo_edit_report_add_deleted_object(report, id, kind, "deleted"));
    nmo_behavior_semantic_risk_t risk = {.object_id = id, .code = "risk"};
    ASSERT_EQ(NMO_OK, nmo_edit_report_merge_semantic_risks(report, &risk, 1));
    ASSERT_EQ(NMO_OK, nmo_edit_report_set_output_path(report, name));
}

static void check_merge_record(const nmo_edit_report_t *report, size_t index,
                               nmo_object_id_t id, const char *name)
{
    const nmo_edit_operation_result_t *op = &report->operations[index];
    ASSERT_EQ(1u, op->handle_count);
    ASSERT_EQ(id, op->handles[0].id);
    ASSERT_STR_EQ(name, op->handles[0].name);
    ASSERT_STR_EQ("code", op->diagnostic_code);
    ASSERT_STR_EQ(name, op->diagnostic_message);
    ASSERT_EQ(id, report->changed_objects[index].id);
    ASSERT_EQ(id, report->created_objects[index].id);
    ASSERT_EQ(id, report->deleted_objects[index].id);
    ASSERT_EQ(id, report->semantic_risks[index].object_id);
}

static void check_failed_merge(size_t failure_index, bool retry)
{
    nmo_edit_report_t into, from;
    fill_merge_report(&into, 11u, "first");
    fill_merge_report(&from, 22u, "second");
    into.ok = true;
    from.status = NMO_ERR_INVALID_ARGUMENT;
    from.validation.final_status = NMO_ERR_INVALID_STATE;
    from.dry_run = true;
    nmo_probe_selector_candidate_t candidate = {.node_id = 22u};
    ASSERT_EQ(NMO_OK, nmo_probe_selector_result_add_candidate(&from.probe_selector_analysis,
                                                              &candidate));
    from.has_probe_selector_analysis = true;

    unsigned char saved_into[sizeof(into)], saved_from[sizeof(from)];
    memcpy(saved_into, &into, sizeof(into));
    memcpy(saved_from, &from, sizeof(from));
    merge_allocations_left = failure_index;
    ASSERT_EQ(NMO_ERR_NOMEM, edit_report_merge_with_alloc(&into, &from, merge_alloc_until_failure));
    ASSERT_EQ(0u, merge_allocations_left);
    ASSERT_EQ(0, memcmp(saved_into, &into, sizeof(into)));
    ASSERT_EQ(0, memcmp(saved_from, &from, sizeof(from)));
    check_merge_record(&into, 0, 11u, "first");
    check_merge_record(&from, 0, 22u, "second");
    ASSERT_STR_EQ("second", from.output_path);
    ASSERT_EQ(22u, from.probe_selector_analysis.candidates[0].node_id);

    if (retry) {
        ASSERT_EQ(NMO_OK, nmo_edit_report_merge(&into, &from));
        nmo_edit_report_t empty;
        ASSERT_EQ(NMO_OK, nmo_edit_report_init(&empty));
        ASSERT_EQ(0, memcmp(&empty, &from, sizeof(from)));
    }
    /* The script runner disposes the later pass immediately, including on failure. */
    nmo_edit_report_dispose(&from);
    check_merge_record(&into, 0, 11u, "first");
    ASSERT_STR_EQ("first", into.output_path);
    if (retry) {
        ASSERT_EQ(2u, into.operation_count);
        ASSERT_EQ(2u, into.changed_object_count);
        ASSERT_EQ(2u, into.created_object_count);
        ASSERT_EQ(2u, into.deleted_object_count);
        ASSERT_EQ(2u, into.semantic_risk_count);
        check_merge_record(&into, 1, 22u, "second");
        ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, into.status);
        ASSERT_EQ(NMO_ERR_INVALID_STATE, into.validation.final_status);
        ASSERT_TRUE(!into.ok && into.dry_run);
        ASSERT_TRUE(into.has_probe_selector_analysis);
        ASSERT_EQ(22u, into.probe_selector_analysis.candidates[0].node_id);
    }
    nmo_edit_report_dispose(&into);
}

TEST(edit_plan, report_merge_is_atomic_at_each_allocation)
{
    for (size_t i = 0; i < 5u; ++i) {
        check_failed_merge(i, false);
        check_failed_merge(i, true);
    }
}

TEST(edit_plan, report_merge_rejects_alias_and_unrepresentable_sizes)
{
    nmo_edit_report_t into, from;
    fill_merge_report(&into, 1u, "first");
    fill_merge_report(&from, 2u, "second");
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_edit_report_merge(&into, &into));
    /* Synthetic counts exercise both byte and count overflow before the copy. */
    const size_t counts[] = {SIZE_MAX / sizeof(*from.semantic_risks), SIZE_MAX};
    for (size_t i = 0; i < sizeof(counts) / sizeof(counts[0]); ++i) {
        from.semantic_risk_count = counts[i];
        ASSERT_EQ(NMO_ERR_NOMEM, nmo_edit_report_merge(&into, &from));
        ASSERT_EQ(counts[i], from.semantic_risk_count);
        ASSERT_EQ(1u, into.semantic_risk_count);
        check_merge_record(&into, 0, 1u, "first");
        check_merge_record(&from, 0, 2u, "second");
    }
    from.semantic_risk_count = 1u;
    nmo_edit_report_dispose(&from);
    nmo_edit_report_dispose(&into);
}

TEST(edit_plan, report_semantic_risk_merge_deduplicates) {
    nmo_edit_report_t report;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));

    nmo_behavior_semantic_risk_t risks[] = {
        {
            .severity = NMO_BEHAVIOR_SEMANTIC_RISK_WARN,
            .code = "message_flow",
            .message = "Selected behavior participates in message send/wait flow",
            .object_id = 2233u,
        },
        {
            .severity = NMO_BEHAVIOR_SEMANTIC_RISK_WARN,
            .code = "message_flow",
            .message = "Selected behavior participates in message send/wait flow",
            .object_id = 2233u,
        },
        {
            .severity = NMO_BEHAVIOR_SEMANTIC_RISK_WARN,
            .code = "activation_delay",
            .message = "Boundary control link preserves activation delay",
            .object_id = 1001u,
        },
    };

    ASSERT_EQ(NMO_OK, nmo_edit_report_merge_semantic_risks(
                          &report, risks, sizeof(risks) / sizeof(risks[0])));
    ASSERT_EQ(NMO_OK, nmo_edit_report_merge_semantic_risks(
                          &report, risks, sizeof(risks) / sizeof(risks[0])));

    ASSERT_EQ(2u, report.semantic_risk_count);
    ASSERT_STR_EQ("message_flow", report.semantic_risks[0].code);
    ASSERT_STR_EQ("activation_delay", report.semantic_risks[1].code);

    nmo_edit_report_dispose(&report);
}

TEST(edit_plan, report_preserves_changed_object_capacity_across_appends_and_merges) {
    nmo_edit_report_t report;
    nmo_edit_report_t merged;
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&report));
    ASSERT_EQ(NMO_OK, nmo_edit_report_init(&merged));

    for (uint32_t i = 1u; i <= 2000u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_edit_report_add_changed_object(
                              &report, (nmo_object_id_t)i, NMO_EDIT_OP_SET_PARAMETER_VALUE,
                              "parameter"));
    }
    ASSERT_EQ(2000u, report.changed_object_count);
    ASSERT_TRUE(report.changed_object_capacity_shift >= 11u);
    ASSERT_EQ(2000u, report.changed_objects[1999].id);

    for (uint32_t i = 2001u; i <= 2010u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_edit_report_add_changed_object(
                              &merged, (nmo_object_id_t)i, NMO_EDIT_OP_SET_PARAMETER_VALUE,
                              "parameter"));
    }
    ASSERT_EQ(NMO_OK, nmo_edit_report_merge(&report, &merged));
    ASSERT_EQ(2010u, report.changed_object_count);
    ASSERT_EQ(0u, report.changed_object_capacity_shift);

    ASSERT_EQ(NMO_OK, nmo_edit_report_add_changed_object(
                          &report, 2011u, NMO_EDIT_OP_SET_PARAMETER_VALUE, "parameter"));
    ASSERT_EQ(2011u, report.changed_object_count);
    ASSERT_TRUE(report.changed_object_capacity_shift >= 11u);
    ASSERT_EQ(2011u, report.changed_objects[2010].id);

    nmo_edit_report_dispose(&report);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(edit_plan, array_sizing_checks_counts_and_growth_before_allocation);
REGISTER_TEST(edit_plan, append_and_clone_preserve_plan_on_size_rejection);
REGISTER_TEST(edit_plan, report_rejects_unrepresentable_operation_indices);
REGISTER_TEST(edit_plan, report_merge_is_atomic_at_each_allocation);
REGISTER_TEST(edit_plan, report_merge_rejects_alias_and_unrepresentable_sizes);
REGISTER_TEST(edit_plan, report_semantic_risk_merge_deduplicates);
REGISTER_TEST(edit_plan, report_preserves_changed_object_capacity_across_appends_and_merges);
TEST_MAIN_END()
