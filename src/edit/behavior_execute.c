#include "edit/nmo_behavior_execute.h"
#include "script_edit_internal.h"
#include "core/nmo_allocator_util.h"
#include "document/nmo_document_file_state.h"
#include "document/nmo_document_load.h"

#include "../document/document_internal.h"
#include "../behavior/behavior_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct behavior_execute_attachment {
    const void *key;
    void *data;
    nmo_behavior_execution_attachment_dispose_fn dispose;
} behavior_execute_attachment_t;

struct nmo_behavior_execution {
    nmo_context_t *ctx;
    nmo_allocator_t *allocator;
    nmo_document_t *document;
    behavior_execute_attachment_t *attachments;
    size_t attachment_count;
    size_t attachment_capacity;
    nmo_script_edit_tx_t *tx;
    nmo_behavior_execute_options_t options;
    nmo_edit_report_t edit_report;
    bool edit_report_ready;
};

typedef struct behavior_execute_error_snapshot {
    nmo_error_code_t code;
    nmo_severity_t severity;
    const char *file;
    int line;
    char message[1024];
} behavior_execute_error_snapshot_t;

static nmo_status_t nmo_behavior_execute_internal(
    nmo_context_t *ctx,
    const char *input_path,
    bool create_empty,
    const char *output_path,
    const nmo_behavior_execute_options_t *options,
    nmo_behavior_execute_action_fn action,
    void *user_data,
    nmo_edit_report_t *out_report);

static void behavior_execute_set_final_status(
    nmo_edit_report_t *report,
    nmo_status_t status);

static void behavior_execute_dispose_plan_report(
    nmo_behavior_execution_t *execution)
{
    if (execution != NULL && execution->edit_report_ready) {
        nmo_edit_report_dispose(&execution->edit_report);
        execution->edit_report_ready = false;
    }
}

static nmo_status_t behavior_execute_move_plan_report(
    nmo_behavior_execution_t *execution,
    const char *output_path,
    nmo_status_t status,
    nmo_edit_report_t *out_report)
{
    if (execution == NULL || !execution->edit_report_ready ||
        out_report == NULL) {
        return NMO_OK;
    }

    nmo_edit_report_dispose(out_report);
    *out_report = execution->edit_report;
    memset(&execution->edit_report, 0, sizeof(execution->edit_report));
    execution->edit_report_ready = false;

    behavior_execute_set_final_status(out_report, status);
    out_report->dry_run = execution->options.dry_run;
    if (status == NMO_OK && output_path != NULL && !out_report->dry_run) {
        NMO_RETURN_IF_ERROR(nmo_edit_report_set_output_path(
            out_report, output_path));
    }
    return NMO_OK;
}

static nmo_status_t behavior_execute_copy_report(
    const nmo_behavior_execution_t *execution,
    const char *output_path,
    nmo_status_t status,
    nmo_edit_report_t *out_report)
{
    const nmo_script_edit_report_t *tx_report = NULL;

    if (out_report == NULL) {
        return NMO_OK;
    }

    if (execution != NULL && execution->edit_report_ready) {
        return behavior_execute_move_plan_report(
            (nmo_behavior_execution_t *)execution, output_path, status,
            out_report);
    }

    out_report->ok = status == NMO_OK;
    out_report->status = status;
    out_report->dry_run = execution != NULL && execution->options.dry_run;
    out_report->validation.final_status = status;
    if (status == NMO_OK && output_path != NULL && !out_report->dry_run) {
        NMO_RETURN_IF_ERROR(nmo_edit_report_set_output_path(
            out_report, output_path));
    }

    if (execution == NULL || execution->tx == NULL) {
        return NMO_OK;
    }

    tx_report = nmo_script_edit_report(execution->tx);
    if (tx_report == NULL) {
        return NMO_OK;
    }

    for (size_t i = 0; i < tx_report->created_object_id_count; ++i) {
        NMO_RETURN_IF_ERROR(nmo_edit_report_add_created_object(
            out_report,
            tx_report->created_object_ids[i],
            0,
            "created"));
    }
    for (size_t i = 0; i < tx_report->changed_object_id_count; ++i) {
        NMO_RETURN_IF_ERROR(nmo_edit_report_add_changed_object(
            out_report,
            tx_report->changed_object_ids[i],
            0,
            "changed"));
    }
    return NMO_OK;
}

static void behavior_execute_set_final_status(
    nmo_edit_report_t *report,
    nmo_status_t status)
{
    if (report == NULL) {
        return;
    }

    report->ok = status == NMO_OK;
    report->status = status;
    if (status != NMO_OK) {
        free(report->output_path);
        report->output_path = NULL;
    }
}

static nmo_allocator_t *behavior_execute_allocator(
    const nmo_behavior_execution_t *execution,
    nmo_allocator_t *fallback)
{
    if (execution != NULL && execution->allocator != NULL) {
        return execution->allocator;
    }
    if (execution != NULL && execution->ctx != NULL) {
        nmo_allocator_t *ctx_alloc = nmo_context_get_allocator(execution->ctx);
        if (ctx_alloc != NULL) {
            return ctx_alloc;
        }
    }
    *fallback = nmo_allocator_default();
    return fallback;
}

static void behavior_execute_dispose_attachments(nmo_behavior_execution_t *execution)
{
    nmo_allocator_t fallback;
    nmo_allocator_t *alloc = behavior_execute_allocator(execution, &fallback);
    while (execution->attachment_count > 0) {
        behavior_execute_attachment_t *attachment =
            &execution->attachments[--execution->attachment_count];
        if (attachment->dispose != NULL) {
            attachment->dispose(attachment->data);
        }
    }
    nmo_free(alloc, execution->attachments);
    execution->attachments = NULL;
    execution->attachment_capacity = 0;
}

static void behavior_execute_destroy(nmo_behavior_execution_t *execution)
{
    if (execution == NULL) {
        return;
    }

    nmo_allocator_t fallback;
    nmo_allocator_t *alloc = behavior_execute_allocator(execution, &fallback);
    if (execution->tx != NULL) {
        nmo_script_edit_rollback(execution->tx);
        execution->tx = NULL;
    }
    behavior_execute_dispose_plan_report(execution);
    behavior_execute_dispose_attachments(execution);
    if (execution->document != NULL) {
        nmo_document_release(execution->document);
        execution->document = NULL;
    }

    nmo_free(alloc, execution);
}

static behavior_execute_error_snapshot_t behavior_execute_capture_error(
    nmo_status_t status)
{
    behavior_execute_error_snapshot_t snapshot;
    memset(&snapshot, 0, sizeof(snapshot));
    snapshot.code = nmo_last_error_code();
    snapshot.severity = nmo_last_error_severity();
    snapshot.file = nmo_last_error_file();
    snapshot.line = nmo_last_error_line();
    (void)nmo_last_error_message_copy(
        snapshot.message, sizeof(snapshot.message));

    if (snapshot.code == NMO_OK) {
        snapshot.code = (nmo_error_code_t)status;
        snapshot.severity = NMO_SEVERITY_ERROR;
    }
    if (snapshot.message[0] == '\0') {
        const char *fallback = nmo_error_string(status);
        if (fallback != NULL) {
            (void)snprintf(
                snapshot.message, sizeof(snapshot.message), "%s", fallback);
        }
    }
    return snapshot;
}

static void behavior_execute_restore_error(
    const behavior_execute_error_snapshot_t *snapshot)
{
    if (snapshot == NULL) {
        return;
    }
    nmo_last_error_setf(
        snapshot->code,
        snapshot->severity,
        snapshot->file,
        snapshot->line,
        "%s",
        snapshot->message);
}

static nmo_status_t behavior_execute_destroy_preserving_error(
    nmo_behavior_execution_t *execution,
    nmo_status_t status)
{
    behavior_execute_error_snapshot_t snapshot =
        behavior_execute_capture_error(status);
    behavior_execute_destroy(execution);
    behavior_execute_restore_error(&snapshot);
    return status;
}

static nmo_status_t behavior_execute_validate(
    nmo_behavior_execution_t *execution,
    uint32_t validation_flags)
{
    static const uint32_t ordered_flags[] = {
        NMO_SCRIPT_EDIT_VALIDATE_ROUNDTRIP_READY,
        NMO_SCRIPT_EDIT_VALIDATE_REFERENCES,
        NMO_SCRIPT_EDIT_VALIDATE_BEHAVIOR_INDEX,
        NMO_SCRIPT_EDIT_VALIDATE_INTERFACE
    };

    if (execution == NULL || execution->tx == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Behavior execution has no active transaction");
    }

    for (size_t i = 0; i < sizeof(ordered_flags) / sizeof(ordered_flags[0]); ++i) {
        if ((validation_flags & ordered_flags[i]) == 0u) {
            continue;
        }

        nmo_status_t status = nmo_script_edit_validate(execution->tx, ordered_flags[i]);
        if (status != NMO_OK) {
            return status;
        }
    }

    NMO_RETURN_OK();
}

NMO_API nmo_behavior_execute_options_t nmo_behavior_execute_options_default(void)
{
    nmo_behavior_execute_options_t options;
    memset(&options, 0, sizeof(options));
    options.label = "behavior-execute";
    options.validation_flags =
        NMO_SCRIPT_EDIT_VALIDATE_REFERENCES |
        NMO_SCRIPT_EDIT_VALIDATE_BEHAVIOR_INDEX |
        NMO_SCRIPT_EDIT_VALIDATE_INTERFACE |
        NMO_SCRIPT_EDIT_VALIDATE_ROUNDTRIP_READY;
    return options;
}

NMO_API nmo_context_t *nmo_behavior_execution_context(
    nmo_behavior_execution_t *execution)
{
    return execution != NULL ? execution->ctx : NULL;
}

NMO_API nmo_document_t *nmo_behavior_execution_document(
    nmo_behavior_execution_t *execution)
{
    return execution != NULL ? execution->document : NULL;
}

NMO_API void *nmo_behavior_execution_get_attachment(
    nmo_behavior_execution_t *execution,
    const void *key)
{
    if (execution == NULL || key == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < execution->attachment_count; i++) {
        if (execution->attachments[i].key == key) {
            return execution->attachments[i].data;
        }
    }
    return NULL;
}

NMO_API nmo_status_t nmo_behavior_execution_set_attachment(
    nmo_behavior_execution_t *execution,
    const void *key,
    void *data,
    nmo_behavior_execution_attachment_dispose_fn dispose)
{
    if (execution == NULL || key == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    for (size_t i = 0; i < execution->attachment_count; i++) {
        if (execution->attachments[i].key == key) {
            return NMO_ERR_INVALID_STATE;
        }
    }
    if (execution->attachment_count == execution->attachment_capacity) {
        nmo_allocator_t fallback;
        nmo_allocator_t *alloc = behavior_execute_allocator(execution, &fallback);
        size_t old_capacity = execution->attachment_capacity;
        size_t capacity = old_capacity == 0 ? 2u : old_capacity * 2u;
        behavior_execute_attachment_t *grown = (behavior_execute_attachment_t *)nmo_realloc_copy(
            alloc,
            execution->attachments,
            old_capacity * sizeof(*grown),
            capacity * sizeof(*grown),
            0u);
        if (grown == NULL) {
            return NMO_ERR_NOMEM;
        }
        execution->attachments = grown;
        execution->attachment_capacity = capacity;
    }
    behavior_execute_attachment_t *attachment =
        &execution->attachments[execution->attachment_count++];
    attachment->key = key;
    attachment->data = data;
    attachment->dispose = dispose;
    return NMO_OK;
}

NMO_API nmo_script_edit_tx_t *nmo_behavior_execution_transaction(
    nmo_behavior_execution_t *execution)
{
    return execution != NULL ? execution->tx : NULL;
}

NMO_API nmo_status_t nmo_behavior_execution_execute_plan(
    nmo_behavior_execution_t *execution,
    nmo_edit_plan_t *plan,
    const nmo_edit_executor_options_t *options)
{
    nmo_edit_executor_options_t resolved_options =
        options != NULL ? *options : nmo_edit_executor_options_default();
    nmo_status_t status = NMO_OK;

    if (execution == NULL || execution->tx == NULL || plan == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Behavior execution requires an active transaction and edit plan");
    }

    behavior_execute_dispose_plan_report(execution);
    status = nmo_edit_report_init(&execution->edit_report);
    if (status != NMO_OK) {
        return status;
    }
    execution->edit_report_ready = true;

    resolved_options.dry_run =
        resolved_options.dry_run || execution->options.dry_run;
    if (options == NULL) {
        resolved_options.validation_flags = execution->options.validation_flags;
    }

    status = nmo_edit_executor_execute_transaction(
        execution->tx, plan, &resolved_options, &execution->edit_report);
    if (status != NMO_OK) {
        execution->edit_report.ok = false;
        execution->edit_report.status = status;
        if (execution->edit_report.validation.final_status == NMO_OK) {
            execution->edit_report.validation.final_status = status;
        }
    }
    return status;
}

NMO_API const nmo_edit_report_t *nmo_behavior_execution_report(
    nmo_behavior_execution_t *execution)
{
    return execution != NULL && execution->edit_report_ready
        ? &execution->edit_report
        : NULL;
}

NMO_API nmo_status_t nmo_behavior_execute(
    nmo_context_t *ctx,
    const char *input_path,
    const char *output_path,
    const nmo_behavior_execute_options_t *options,
    nmo_behavior_execute_action_fn action,
    void *user_data,
    nmo_edit_report_t *out_report)
{
    return nmo_behavior_execute_internal(
        ctx, input_path, false, output_path, options, action, user_data, out_report);
}

NMO_API nmo_status_t nmo_behavior_execute_new(
    nmo_context_t *ctx,
    const char *output_path,
    const nmo_behavior_execute_options_t *options,
    nmo_behavior_execute_action_fn action,
    void *user_data)
{
    return nmo_behavior_execute_internal(
        ctx, NULL, true, output_path, options, action, user_data, NULL);
}

static nmo_status_t nmo_behavior_execute_internal(
    nmo_context_t *ctx,
    const char *input_path,
    bool create_empty,
    const char *output_path,
    const nmo_behavior_execute_options_t *options,
    nmo_behavior_execute_action_fn action,
    void *user_data,
    nmo_edit_report_t *out_report)
{
    nmo_behavior_execution_t *execution = NULL;
    nmo_behavior_execute_options_t resolved_options =
        nmo_behavior_execute_options_default();
    nmo_status_t status = NMO_OK;

    if (out_report != NULL) {
        nmo_edit_report_dispose(out_report);
        NMO_RETURN_IF_ERROR(nmo_edit_report_init(out_report));
    }

    if (ctx == NULL || (!create_empty && input_path == NULL) || action == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Behavior execute requires context, input path, and action");
    }
    if (options != NULL) {
        resolved_options = *options;
        if (resolved_options.label == NULL) {
            resolved_options.label = "behavior-execute";
        }
    }
    if (!resolved_options.dry_run && output_path == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Behavior execute requires output_path unless dry_run is enabled");
    }

    nmo_allocator_t fallback;
    nmo_allocator_t *alloc = nmo_context_get_allocator(ctx);
    if (alloc == NULL) {
        fallback = nmo_allocator_default();
        alloc = &fallback;
    }
    execution = (nmo_behavior_execution_t *)nmo_alloc_zeroed_array(alloc, 1u, sizeof(*execution), 0u);
    if (execution == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "Failed to allocate behavior execution");
    }

    execution->ctx = ctx;
    execution->allocator = nmo_context_get_allocator(ctx);
    execution->options = resolved_options;

    if (create_empty) {
        const nmo_document_desc_t desc = {
            .file_info = &(nmo_file_info_t){.file_version = 9u, .ck_version = 0x13022002u},
        };
        execution->document = nmo_document_create(ctx, &desc);
        status = execution->document != NULL ? NMO_OK : NMO_ERR_NOMEM;
    } else {
        status = nmo_document_load_file(ctx, input_path, resolved_options.load_options,
                                        &execution->document);
    }
    if (status != NMO_OK) {
        return behavior_execute_destroy_preserving_error(execution, status);
    }

    status = nmo_document_internal_ensure_behavior_acceleration(execution->document);
    if (status != NMO_OK) {
        return behavior_execute_destroy_preserving_error(execution, status);
    }

    status = nmo_script_edit_begin(
        execution->document, resolved_options.label, &execution->tx);
    if (status != NMO_OK) {
        return behavior_execute_destroy_preserving_error(execution, status);
    }

    if (resolved_options.validation_flags & NMO_BEHAVIOR_EXECUTE_PRESERVE_SHARED_CYCLES) {
        status = script_edit_capture_shared_sources(execution->tx);
        if (status != NMO_OK) {
            return behavior_execute_destroy_preserving_error(execution, status);
        }
    }
    status = action(execution, user_data);
    if (status != NMO_OK) {
        behavior_execute_error_snapshot_t error =
            behavior_execute_capture_error(status);
        (void)behavior_execute_copy_report(
            execution, output_path, status, out_report);
        behavior_execute_destroy(execution);
        behavior_execute_restore_error(&error);
        return status;
    }

    status = behavior_execute_validate(execution, resolved_options.validation_flags);
    if (status != NMO_OK) {
        behavior_execute_error_snapshot_t error =
            behavior_execute_capture_error(status);
        (void)behavior_execute_copy_report(
            execution, output_path, status, out_report);
        behavior_execute_destroy(execution);
        behavior_execute_restore_error(&error);
        return status;
    }

    status = behavior_execute_copy_report(
        execution, output_path, NMO_OK, out_report);
    if (status != NMO_OK) {
        return behavior_execute_destroy_preserving_error(execution, status);
    }

    if (resolved_options.dry_run) {
        nmo_script_edit_rollback(execution->tx);
        execution->tx = NULL;
        behavior_execute_destroy(execution);
        nmo_last_error_clear();
        return NMO_OK;
    }

    status = nmo_script_edit_commit(execution->tx);
    execution->tx = NULL;
    if (status != NMO_OK) {
        return behavior_execute_destroy_preserving_error(execution, status);
    }

    status = nmo_document_save_file(
        execution->document, output_path, resolved_options.save_options);
    behavior_execute_set_final_status(out_report, status);
    if (status != NMO_OK) {
        return behavior_execute_destroy_preserving_error(execution, status);
    }
    behavior_execute_destroy(execution);
    nmo_last_error_clear();
    return status;
}
