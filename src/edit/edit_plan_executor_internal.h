/**
 * @file edit_plan_executor_internal.h
 * @brief Internal shared dispatch types and helpers for edit_plan_executor*.c.
 */

#ifndef NMO_EDIT_PLAN_EXECUTOR_INTERNAL_H
#define NMO_EDIT_PLAN_EXECUTOR_INTERNAL_H

#include "edit_plan_internal.h"

typedef struct edit_executor_handle_slot {
    const edit_plan_handle_ref_t *ref;
    nmo_object_id_t *id;
    const char *diagnostic_code;
    const char *diagnostic_message;
    bool resolve_input_parameter_source;
    bool source_requires_ref;
} edit_executor_handle_slot_t;

typedef struct edit_apply_env_t {
    nmo_script_edit_tx_t *tx;
    const nmo_edit_plan_t *plan; /* the plan the step is of, and its index in it */
    size_t op_index;
    const nmo_edit_op_t *op;
    nmo_object_id_t *out_result_id;
    bool dry_run;
    nmo_edit_report_t *report;
    const char **out_diagnostic_code;
    const char **out_diagnostic_message;
    nmo_document_edit_t *edit;
} edit_apply_env_t;

nmo_status_t edit_executor_resolve_handle_slots(
    nmo_script_edit_tx_t *tx,
    const nmo_edit_report_t *report,
    const edit_executor_handle_slot_t *slots,
    size_t slot_count,
    const char **out_diagnostic_code,
    const char **out_diagnostic_message);

nmo_status_t edit_apply_resolve_ref(
    const edit_apply_env_t *env,
    nmo_object_id_t id,
    const nmo_edit_handle_ref_t *ref,
    nmo_object_id_t *out_id);

nmo_status_t edit_executor_apply_graph_op(
    const edit_apply_env_t *env,
    bool *out_handled);

nmo_status_t edit_executor_apply_param_op(
    const edit_apply_env_t *env,
    bool *out_handled);

#endif /* NMO_EDIT_PLAN_EXECUTOR_INTERNAL_H */
