/**
 * @file edit_plan_example.c
 * @brief Demonstrates transactional edit-plan execution via nmo::edit.
 *
 * This example uses nmo_behavior_execute_new() and nmo_edit_plan_t to create
 * an object, author a Behavior graph (CKBehavior), add input/output pins via
 * operation handles, validate, and commit or dry-run the edit plan.
 *
 * Edit-plan execution rewrites static documents/scripts; for stepping a
 * Behavior graph at runtime frame by frame, see behavior_engine_example.c.
 */

#include "nmo_edit.h"

#include <stdio.h>
#include <stdlib.h>

typedef struct edit_plan_example_ctx {
    size_t operation_count;
    nmo_object_id_t entity_id;
    nmo_object_id_t script_id;
} edit_plan_example_ctx_t;

static nmo_status_t apply_edit_plan(nmo_behavior_execution_t *execution, void *user_data) {
    edit_plan_example_ctx_t *state = (edit_plan_example_ctx_t *)user_data;
    nmo_script_edit_tx_t *tx = nmo_behavior_execution_transaction(execution);
    if (tx == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_document_edit_t *doc_edit = nmo_script_edit_document_edit(tx);
    if (doc_edit == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_object_create_desc_t entity_desc = {
        .class_id = NMO_CID_3DENTITY,
        .name = "DemoActor",
        .type_guid = NMO_GUID_NULL,
    };
    nmo_status_t status = nmo_object_edit_create(doc_edit, &entity_desc, &state->entity_id);
    if (status != NMO_OK) {
        return status;
    }

    nmo_edit_plan_t *plan = NULL;
    status = nmo_edit_plan_create(&plan);
    if (status != NMO_OK) {
        return status;
    }

    nmo_edit_handle_ref_t script_handle = {
        .has_ref = true,
        .operation_index = 0u,
        .handle_name = "node",
    };

    status = nmo_edit_plan_add_graph(plan, 0u, NULL, "DemoScript");
    if (status == NMO_OK) {
        status = nmo_edit_plan_add_io_ex(
            plan, 0u, &script_handle, NMO_SCRIPT_EDIT_IO_INPUT, "In");
    }
    if (status == NMO_OK) {
        status = nmo_edit_plan_add_io_ex(
            plan, 0u, &script_handle, NMO_SCRIPT_EDIT_IO_OUTPUT, "Out");
    }

    if (status == NMO_OK) {
        nmo_edit_executor_options_t exec_options = nmo_edit_executor_options_default();
        status = nmo_behavior_execution_execute_plan(execution, plan, &exec_options);
    }
    nmo_edit_plan_destroy(plan);
    if (status != NMO_OK) {
        return status;
    }

    const nmo_edit_report_t *report = nmo_behavior_execution_report(execution);
    if (report == NULL || !report->ok || report->operation_count < 3u) {
        return NMO_ERR_VALIDATION_FAILED;
    }

    state->operation_count = report->operation_count;
    state->script_id = report->operations[0].result_id;
    return nmo_object_edit_bind_script(doc_edit, state->entity_id, state->script_id);
}

int main(int argc, char *argv[]) {
    const char *output_path = argc > 1 ? argv[1] : NULL;

    nmo_context_desc_t ctx_desc = {
        .allocator = NULL,
        .logger = NULL,
        .thread_pool_size = 1,
    };
    nmo_context_t *ctx = nmo_context_create(&ctx_desc);
    if (ctx == NULL) {
        fprintf(stderr, "Error: Failed to create context\n");
        return 1;
    }

    edit_plan_example_ctx_t state = {0};
    nmo_behavior_execute_options_t options = nmo_behavior_execute_options_default();
    options.label = "edit_plan_example";
    options.dry_run = (output_path == NULL);

    nmo_status_t status = nmo_behavior_execute_new(
        ctx, output_path, &options, apply_edit_plan, &state);
    nmo_context_release(ctx);

    if (status != NMO_OK) {
        fprintf(stderr, "Error: Edit plan execution failed (%s)\n", nmo_error_string(status));
        return 1;
    }

    printf("Edit plan %s: ops=%zu entity=%u script=%u\n",
           output_path != NULL ? "committed" : "dry-run succeeded",
           state.operation_count,
           state.entity_id,
           state.script_id);
    return 0;
}
