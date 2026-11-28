/**
 * @file runtime_internal.h
 * @brief Shared internal runtime helpers and owner-layer accessors.
 *
 * Internal header, not part of the public API.
 */

#ifndef NMO_SESSION_RUNTIME_INTERNAL_H
#define NMO_SESSION_RUNTIME_INTERNAL_H

#include "core/nmo_error.h"
#include "runtime/nmo_document.h"
#include "runtime/nmo_workspace.h"
#include "../session/session_internal.h"
#include "object/nmo_context.h"
#include "session/nmo_deserializer.h"
#include "session/nmo_runtime_kernel.h"
#include "session/nmo_session_pipeline.h"
#include "session/nmo_serializer.h"
#include "session/nmo_session.h"
#include "type/nmo_type_runtime.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_system.h"
#include "format/nmo_object.h"
#include "format/nmo_interface_view.h"
#include "object/nmo_object_index.h"
#include "object/nmo_object_query.h"

#include <stddef.h>
#include <stdint.h>

typedef struct nmo_session nmo_session_t;
typedef struct nmo_object nmo_object_t;
typedef struct nmo_arena nmo_arena_t;
typedef struct nmo_chunk_pool nmo_chunk_pool_t;
typedef struct nmo_shadow_storage nmo_shadow_storage_t;
typedef struct nmo_object_repository nmo_object_repository_t;
typedef struct nmo_type_registry nmo_type_registry_t;
typedef struct nmo_ref_graph nmo_ref_graph_t;
typedef struct nmo_behavior_index nmo_behavior_index_t;
struct nmo_behavior_state;

/* For a runtime world whose parent workspace already pins the context. All
 * session-owned objects, documents and workspaces inherit the supplied allocator. */
nmo_session_t *nmo_session_create_borrowing_context(nmo_context_t *ctx, nmo_allocator_t *allocator);
nmo_session_t *nmo_document_internal_session(nmo_document_t *document);
const nmo_session_t *nmo_document_internal_session_const(
    const nmo_document_t *document);
nmo_status_t nmo_document_internal_init_object_query_context(
    nmo_document_t *document,
    nmo_object_query_context_t *out_query_ctx);
nmo_session_t *nmo_workspace_internal_session(nmo_workspace_t *workspace);
/* The names of the file's message types, by type, allocated in `arena`. */
nmo_status_t nmo_workspace_internal_message_names(
    nmo_workspace_t *workspace,
    nmo_arena_t *arena,
    const char ***out_names,
    uint32_t *out_count);
/*
 * The file's attribute types, by type (the Attribute Manager data), in the
 * session's arena; none when the file has no such data.
 */
struct nmo_attributemanager_state;
nmo_status_t nmo_workspace_internal_attribute_types(
    nmo_workspace_t *workspace,
    struct nmo_attributemanager_state *out_state);
/* Name of message type `index` in the file's Message Manager data. */
nmo_status_t nmo_workspace_internal_message_name(
    nmo_workspace_t *workspace,
    uint32_t index,
    char *buffer,
    size_t buffer_size);

bool nmo_session_open_file_with_context(
    const char *path,
    nmo_context_t **out_ctx,
    nmo_session_t **out_session,
    char *errbuf,
    size_t errbuf_size);
void nmo_session_close_with_context(
    nmo_context_t *ctx,
    nmo_session_t *session);

nmo_status_t nmo_session_borrow_document(
    nmo_session_t *session,
    nmo_document_t **out_document);
nmo_session_t *nmo_session_load(nmo_context_t *ctx, const char *filename);
nmo_status_t nmo_session_load_file(
    nmo_session_t *session,
    const char *filename,
    const nmo_load_options_t *options,
    nmo_runtime_report_t *out_report);
nmo_status_t nmo_session_save_file(
    nmo_session_t *session,
    const char *filename,
    const nmo_save_options_t *options,
    nmo_runtime_report_t *out_report);
nmo_status_t nmo_session_create_object(
    nmo_session_t *session,
    nmo_class_id_t class_id,
    const char *name,
    nmo_guid_t type_guid,
    nmo_object_id_t *out_created_id,
    nmo_runtime_report_t *out_report);
nmo_status_t nmo_session_copy_objects(
    nmo_session_t *session,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_runtime_report_t *out_report);
nmo_status_t nmo_session_destroy_objects(
    nmo_session_t *session,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_runtime_report_t *out_report);
nmo_status_t nmo_session_preview_destroy(
    nmo_session_t *session,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_arena_t *arena,
    nmo_object_id_t **out_expanded_ids,
    size_t *out_expanded_count);
void nmo_session_get_behavior_interface_diagnostics(
    const nmo_session_t *session,
    nmo_session_behavior_interface_diagnostics_t *out_diag);

nmo_context_t *nmo_document_internal_context(const nmo_document_t *document);
nmo_object_repository_t *nmo_document_internal_repository(
    const nmo_document_t *document);
const nmo_type_registry_t *nmo_document_internal_type_registry(
    const nmo_document_t *document);
nmo_arena_t *nmo_document_internal_arena(const nmo_document_t *document);
nmo_shadow_storage_t *nmo_document_internal_get_shadow_storage(
    const nmo_document_t *document);
const nmo_file_state_t *nmo_document_internal_file_state(
    const nmo_document_t *document);
const nmo_header_t *nmo_document_internal_header(
    const nmo_document_t *document);
nmo_status_t nmo_document_internal_get_objects(
    nmo_document_t *document,
    nmo_object_t ***out_objects,
    size_t *out_count);
nmo_status_t nmo_document_internal_get_runtime_load_stats(
    const nmo_document_t *document,
    nmo_runtime_load_stats_t *out_stats);
int nmo_document_internal_is_partial_load(const nmo_document_t *document);
int nmo_document_internal_has_materialized_load_state(
    const nmo_document_t *document);
const nmo_session_plugin_diagnostics_t *nmo_document_internal_plugin_diagnostics(
    const nmo_document_t *document);
nmo_status_t nmo_document_internal_load_file(
    nmo_document_t *document,
    const char *path,
    const nmo_load_options_t *opts);
nmo_status_t nmo_document_internal_save_file(
    nmo_document_t *document,
    const char *path,
    const nmo_save_options_t *opts);
nmo_ref_graph_t *nmo_document_internal_ref_graph(nmo_document_t *document);
void nmo_document_internal_get_behavior_interface_diagnostics(
    nmo_document_t *document,
    nmo_session_behavior_interface_diagnostics_t *out_diag);
nmo_status_t nmo_document_internal_apply_edit_flags(
    nmo_document_t *document,
    uint32_t flags);
nmo_status_t nmo_document_internal_create_object(
    nmo_document_t *document,
    nmo_class_id_t class_id,
    const char *name,
    nmo_guid_t type_guid,
    nmo_object_id_t *out_created_id);
nmo_status_t nmo_document_internal_preview_destroy(
    nmo_document_t *document,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_arena_t *arena,
    nmo_object_id_t **out_destroy_ids,
    size_t *out_destroy_count);
nmo_status_t nmo_document_internal_destroy_objects(
    nmo_document_t *document,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags);
nmo_status_t nmo_document_internal_execute_runtime_request(
    nmo_document_t *document,
    const nmo_runtime_request_t *request,
    nmo_runtime_report_t *out_report);

nmo_context_t *nmo_workspace_internal_context(const nmo_workspace_t *workspace);
nmo_object_repository_t *nmo_workspace_internal_repository(
    const nmo_workspace_t *workspace);
const nmo_type_registry_t *nmo_workspace_internal_type_registry(
    const nmo_workspace_t *workspace);
nmo_arena_t *nmo_workspace_internal_document_arena(
    const nmo_workspace_t *workspace);
nmo_ref_graph_t *nmo_workspace_internal_ref_graph(nmo_workspace_t *workspace);
void nmo_workspace_internal_get_behavior_interface_diagnostics(
    nmo_workspace_t *workspace,
    nmo_session_behavior_interface_diagnostics_t *out_diag);
nmo_status_t nmo_workspace_internal_create_object(
    nmo_workspace_t *workspace,
    nmo_class_id_t class_id,
    const char *name,
    nmo_guid_t type_guid,
    nmo_object_id_t *out_created_id);
nmo_status_t nmo_workspace_internal_preview_destroy(
    nmo_workspace_t *workspace,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_arena_t *arena,
    nmo_object_id_t **out_destroy_ids,
    size_t *out_destroy_count);
nmo_status_t nmo_workspace_internal_acquire_edit(
    nmo_workspace_t *workspace);
void nmo_workspace_internal_release_edit(
    nmo_workspace_t *workspace);
nmo_status_t nmo_workspace_edit_defer_destroy_objects(
    nmo_workspace_edit_t *edit,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags);
nmo_status_t nmo_workspace_internal_destroy_objects(
    nmo_workspace_t *workspace,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags);
nmo_status_t nmo_workspace_internal_execute_runtime_request(
    nmo_workspace_t *workspace,
    const nmo_runtime_request_t *request,
    nmo_runtime_report_t *out_report);

nmo_status_t nmo_workspace_edit_snapshot_behavior_state(
    nmo_workspace_edit_t *edit,
    struct nmo_behavior_state *state);

#endif /* NMO_SESSION_RUNTIME_INTERNAL_H */

