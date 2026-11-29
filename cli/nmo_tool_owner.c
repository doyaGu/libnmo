#include "nmo_tool_owner.h"

#include "../src/runtime/runtime_internal.h"
#include "../src/behavior/behavior_internal.h"

nmo_object_repository_t *nmo_tool_owner_repository(nmo_document_t *document) {
    return nmo_document_internal_repository(document);
}

nmo_arena_t *nmo_tool_owner_arena(nmo_document_t *document) {
    return nmo_document_internal_arena(document);
}

nmo_ref_graph_t *nmo_tool_owner_ref_graph(nmo_document_t *document) {
    return nmo_document_internal_ref_graph(document);
}

nmo_behavior_index_t *nmo_tool_owner_behavior_index(nmo_document_t *document) {
    return nmo_document_internal_behavior_index(document);
}

nmo_status_t nmo_tool_owner_ensure_behavior_acceleration(nmo_document_t *document) {
    return nmo_document_internal_ensure_behavior_acceleration(document);
}

void nmo_tool_owner_behavior_interface_diagnostics(
    nmo_document_t *document,
    nmo_tool_behavior_interface_diagnostics_t *out_diag)
{
    nmo_document_internal_get_behavior_interface_diagnostics(document, out_diag);
}

nmo_status_t nmo_tool_owner_copy_objects(
    nmo_document_t *document,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_runtime_report_t *out_report)
{
    nmo_session_t *session = nmo_document_internal_session(document);
    return nmo_session_copy_objects(session, object_ids, object_count, flags, out_report);
}

nmo_status_t nmo_tool_owner_destroy_objects(
    nmo_document_t *document,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_runtime_report_t *out_report)
{
    nmo_session_t *session = nmo_document_internal_session(document);
    return nmo_session_destroy_objects(session, object_ids, object_count, flags, out_report);
}

nmo_status_t nmo_tool_owner_preview_destroy(
    nmo_document_t *document,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_arena_t *arena,
    nmo_object_id_t **out_expanded_ids,
    size_t *out_expanded_count)
{
    return nmo_document_internal_preview_destroy(
        document, object_ids, object_count, flags, arena,
        out_expanded_ids, out_expanded_count);
}

bool nmo_tool_owner_build_hierarchy(
    nmo_context_t *ctx,
    nmo_document_t *document,
    nmo_object_hierarchy_t *out_hierarchy)
{
    return nmo_object_hierarchy_build(
        ctx, nmo_document_internal_session(document), out_hierarchy);
}

nmo_status_t nmo_tool_owner_stats_collect(
    nmo_document_t *document,
    nmo_file_stats_t *out_stats)
{
    return nmo_document_stats_collect(document, out_stats);
}

bool nmo_tool_owner_chunk_entries(
    nmo_document_t *document,
    nmo_chunk_index_entry_t **out_entries,
    size_t *out_count,
    size_t *out_object_count)
{
    nmo_session_t *session = nmo_document_internal_session(document);
    return nmo_chunk_index_collect_entries(
        session, out_entries, out_count, out_object_count);
}

void nmo_tool_owner_summary_output_bind(
    nmo_summary_output_t *output,
    nmo_document_t *document)
{
    if (output != NULL) {
        output->session = nmo_document_internal_session(document);
    }
}

nmo_save_options_t nmo_tool_owner_save_options_default(void) {
    return nmo_save_options_default();
}

void nmo_tool_owner_save_options_enable_compressed(nmo_save_options_t *options) {
    if (options != NULL) {
        options->flags |= NMO_SAVE_COMPRESSED;
    }
}

void nmo_tool_owner_save_options_enable_sequential_ids(nmo_save_options_t *options) {
    if (options != NULL) {
        options->flags |= NMO_SAVE_SEQUENTIAL_IDS;
    }
}
