/**
 * @file session.c
 * @brief Session implementation (Phase 8.2)
 */

#include "session/nmo_session.h"
#include "session/nmo_session_pipeline.h"
#include "object/nmo_context.h"
#include "runtime/nmo_document.h"
#include "runtime/nmo_document_live.h"
#include "runtime/nmo_workspace.h"
#include "runtime_internal.h"
#include "session/nmo_runtime_kernel.h"
#include "extension/nmo_extension_registry.h"
#include "../core/arena_internal.h"
#include "core/nmo_arena_array.h"
#include "core/nmo_allocator.h"
#include "core/nmo_utils.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_object_index.h"
#include "object/nmo_object_query.h"
#include "session/nmo_reference_resolver.h"
#include "object/nmo_shadow_storage.h"
#include "format/nmo_data.h"
#include "format/nmo_chunk_pool.h"
#include "format/nmo_header1.h"
#include "extension/nmo_behavior_registry.h"
#include "object/nmo_ref_graph.h"
#include "object/nmo_manager_guids.h"
#include "type/nmo_type_runtime.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include <stddef.h>
#include <string.h>

#define DEFAULT_ARENA_SIZE (1024 * 1024)  /* 1 MB */

struct nmo_document {
    nmo_allocator_t allocator;
    nmo_session_t *session;
    bool owns_session;
    /* Holders of this document. Kept in its own allocator, so a document in a
     * runtime world's region rolls back with it. Not thread-safe. */
    uint32_t refs;
};

struct nmo_workspace {
    nmo_allocator_t allocator;
    nmo_document_t *document;
};


/**
 * Create session
 */
static void nmo_session_post_load(nmo_session_t *session);

static nmo_allocator_t owner_allocator_from_context(nmo_context_t *ctx)
{
    nmo_allocator_t *ctx_allocator = nmo_context_get_allocator(ctx);
    return (ctx_allocator != NULL) ? *ctx_allocator : nmo_allocator_default();
}

static nmo_session_t *session_create(nmo_context_t *ctx, nmo_allocator_t allocator, size_t initial_arena_size);

nmo_document_t *nmo_document_create(nmo_context_t *ctx, const nmo_document_desc_t *desc)
{
    if (ctx == NULL) {
        return NULL;
    }

    const bool own_allocator = desc != NULL && desc->allocator != NULL;
    nmo_allocator_t allocator = own_allocator ? *desc->allocator : owner_allocator_from_context(ctx);
    const size_t arena_size =
        desc != NULL && desc->arena_block_size != 0 ? desc->arena_block_size : DEFAULT_ARENA_SIZE;
    const bool borrow_context = desc != NULL && desc->borrow_context;

    nmo_document_t *document = (nmo_document_t *)nmo_alloc(
        &allocator, sizeof(*document), _Alignof(nmo_document_t));
    if (document == NULL) {
        return NULL;
    }
    memset(document, 0, sizeof(*document));
    document->allocator = allocator;

    if (!borrow_context) nmo_context_retain(ctx);
    nmo_session_t *session = session_create(ctx, allocator, arena_size);
    if (session == NULL) {
        if (!borrow_context) nmo_context_release(ctx);
        nmo_free(&allocator, document);
        return NULL;
    }
    session->owns_context_reference = !borrow_context;
    /* A document with its own allocator keeps what it copies in it. */
    if (own_allocator) nmo_arena_use_destination_allocator_for_copies(session->arena);
    if (desc != NULL && desc->file_info != NULL &&
        nmo_session_set_file_info(session, desc->file_info) != NMO_OK) {
        nmo_session_destroy(session);
        nmo_free(&allocator, document);
        return NULL;
    }
    document->session = session;
    document->owns_session = true;
    document->refs = 1;
    return document;
}

/* One object of a clone: the same identity, name, flags, chunk and state. */
static nmo_status_t clone_object(nmo_session_t *session, const nmo_type_registry_t *types,
                                 const nmo_object_t *source)
{
    nmo_object_t *copy = nmo_object_create(&session->allocator, source->id, source->class_id);
    if (copy == NULL) return NMO_ERR_NOMEM;
    copy->flags = source->flags;
    copy->creation_flags = source->creation_flags;
    copy->save_flags = source->save_flags;
    copy->type_guid = source->type_guid;
    copy->file_id = source->file_id;
    copy->file_index = source->file_index;
    nmo_status_t status = source->name != NULL ? nmo_object_set_name(copy, source->name) : NMO_OK;
    if (status == NMO_OK && source->chunk != NULL) {
        copy->chunk = nmo_chunk_clone(source->chunk, session->arena);
        if (copy->chunk == NULL) status = NMO_ERR_NOMEM;
    }
    const nmo_type_descriptor_t *type = nmo_type_query_find_for_object(types, source);
    bool copied = false;
    if (status == NMO_OK && source->state != NULL && source->state_size > 0) {
        status = nmo_object_alloc_state(copy, source->state_size);
        if (status == NMO_OK) {
            if (type != NULL && type->vtable != NULL && type->vtable->copy != NULL) {
                status = type->vtable->copy(source->state, copy->state, type, session->arena);
                copied = status == NMO_OK;
            } else {
                memcpy(copy->state, source->state, source->state_size);
            }
        }
    }
    if (status == NMO_OK) status = nmo_object_repository_add(session->repository, &copy);
    if (copy != NULL) {
        if (copied && type->vtable->destroy != NULL) type->vtable->destroy(copy->state, type, session);
        nmo_object_destroy(copy);
    }
    return status;
}

nmo_status_t nmo_document_clone(nmo_context_t *ctx, const nmo_document_t *source,
                                const nmo_document_desc_t *desc, nmo_document_t **out_document)
{
    if (out_document == NULL) return NMO_ERR_INVALID_ARGUMENT;
    *out_document = NULL;
    if (ctx == NULL || source == NULL || source->session == NULL) return NMO_ERR_INVALID_ARGUMENT;

    nmo_document_t *document = nmo_document_create(ctx, desc);
    if (document == NULL) return NMO_ERR_NOMEM;
    const nmo_object_repository_t *from = source->session->repository;
    const nmo_type_registry_t *types = nmo_context_get_type_registry(ctx);
    nmo_status_t status = NMO_OK;
    const size_t count = nmo_object_repository_get_count(from);
    for (size_t i = 0; i < count && status == NMO_OK; i++) {
        const nmo_object_t *object = nmo_object_repository_get_by_index(from, i);
        if (object != NULL) status = clone_object(document->session, types, object);
    }
    if (status != NMO_OK) {
        nmo_document_release(document);
        return status;
    }
    *out_document = document;
    return NMO_OK;
}

/* ── Executor live access (nmo_document_live.h) ────────────────── */

struct nmo_document_live {
    nmo_document_t *document;
};

static void drop_derived_caches(nmo_session_t *session)
{
    (void)nmo_runtime_apply_edit_flags(
        session, NMO_WORKSPACE_EDIT_BEHAVIOR_GRAPH | NMO_WORKSPACE_EDIT_REFERENCES);
}

nmo_status_t nmo_document_live_begin(nmo_document_t *document, nmo_document_live_t **out_live)
{
    if (out_live == NULL) return NMO_ERR_INVALID_ARGUMENT;
    *out_live = NULL;
    if (document == NULL || document->session == NULL) return NMO_ERR_INVALID_ARGUMENT;
    nmo_session_t *session = document->session;
    if (session->live || session->edit_active || session->partial_load) return NMO_ERR_INVALID_STATE;

    nmo_document_live_t *live = (nmo_document_live_t *)nmo_alloc(
        &document->allocator, sizeof(*live), _Alignof(nmo_document_live_t));
    if (live == NULL) return NMO_ERR_NOMEM;
    live->document = document;
    drop_derived_caches(session);
    session->live = true;
    *out_live = live;
    return NMO_OK;
}

void nmo_document_live_end(nmo_document_live_t *live)
{
    if (live == NULL) return;
    nmo_document_t *document = live->document;
    document->session->live = false;
    drop_derived_caches(document->session);
    nmo_free(&document->allocator, live);
}

nmo_object_repository_t *nmo_document_live_repository(nmo_document_live_t *live)
{
    return live != NULL ? live->document->session->repository : NULL;
}

nmo_arena_t *nmo_document_live_arena(nmo_document_live_t *live)
{
    return live != NULL ? live->document->session->arena : NULL;
}

nmo_status_t nmo_document_live_create_object(nmo_document_live_t *live, nmo_class_id_t class_id,
                                             const char *name, nmo_guid_t type_guid,
                                             nmo_object_id_t *out_id)
{
    if (live == NULL) return NMO_ERR_INVALID_ARGUMENT;
    return nmo_session_create_object(live->document->session, class_id, name, type_guid, out_id, NULL);
}

nmo_status_t nmo_document_live_copy_objects(nmo_document_live_t *live, const nmo_object_id_t *ids,
                                            size_t count, uint32_t flags, nmo_object_id_t *out_ids)
{
    if (live == NULL || ids == NULL || count == 0) return NMO_ERR_INVALID_ARGUMENT;
    nmo_runtime_request_t request;
    memset(&request, 0, sizeof(request));
    request.kind = NMO_RUNTIME_OP_COPY;
    request.flags = flags;
    request.payload.copy.ids = ids;
    request.payload.copy.count = count;
    request.payload.copy.out_ids = out_ids;
    return nmo_session_execute(live->document->session, &request, NULL);
}

nmo_status_t nmo_document_live_discard_object(nmo_document_live_t *live, nmo_object_id_t id)
{
    if (live == NULL) return NMO_ERR_INVALID_ARGUMENT;
    nmo_session_t *session = live->document->session;
    if (nmo_object_repository_find_by_id(session->repository, id) == NULL) return NMO_ERR_NOT_FOUND;
    nmo_object_t *object = NULL;
    nmo_status_t status = nmo_object_repository_take(session->repository, id, &object);
    if (status != NMO_OK) return status;
    nmo_runtime_destroy_object_state(session, object);
    nmo_object_destroy(object);
    return NMO_OK;
}

nmo_document_t *nmo_document_retain(nmo_document_t *document)
{
    if (document != NULL) document->refs++;
    return document;
}

nmo_status_t nmo_session_borrow_document(
    nmo_session_t *session,
    nmo_document_t **out_document)
{
    nmo_context_t *ctx = NULL;
    nmo_allocator_t allocator;
    nmo_document_t *document = NULL;

    if (session == NULL || out_document == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_document = NULL;

    ctx = nmo_session_get_context(session);
    if (ctx == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    allocator = session->allocator;
    document = (nmo_document_t *)nmo_alloc(
        &allocator, sizeof(*document), _Alignof(nmo_document_t));
    if (document == NULL) {
        return NMO_ERR_NOMEM;
    }

    memset(document, 0, sizeof(*document));
    document->allocator = allocator;
    document->session = session;
    document->owns_session = false;
    document->refs = 1;
    *out_document = document;
    return NMO_OK;
}

void nmo_document_release(nmo_document_t *document)
{
    if (document == NULL || --document->refs != 0) {
        return;
    }

    if (document->owns_session && document->session != NULL) {
        nmo_session_destroy(document->session);
    }
    document->session = NULL;
    nmo_free(&document->allocator, document);
}

nmo_context_t *nmo_document_get_context(const nmo_document_t *document)
{
    return document != NULL ? nmo_session_get_context(document->session) : NULL;
}

nmo_object_repository_t *nmo_document_get_repository(const nmo_document_t *document)
{
    return document != NULL ? nmo_session_get_repository(document->session) : NULL;
}

nmo_session_t *nmo_document_internal_session(nmo_document_t *document)
{
    return document != NULL ? document->session : NULL;
}

const nmo_session_t *nmo_document_internal_session_const(const nmo_document_t *document)
{
    return document != NULL ? document->session : NULL;
}

nmo_status_t nmo_document_internal_init_object_query_context(
    nmo_document_t *document,
    nmo_object_query_context_t *out_query_ctx)
{
    if (document == NULL || out_query_ctx == NULL || document->session == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_session_t *session = document->session;
    if (session->repository == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    if (session->object_query_index == NULL) {
        const nmo_type_registry_t *registry =
            session->context != NULL
                ? nmo_context_get_type_registry(session->context)
                : NULL;
        nmo_object_query_index_t *index = nmo_object_query_index_create(
            session->repository,
            registry,
            &session->allocator);
        if (index != NULL) {
            if (nmo_object_query_index_attach_repository_observer(index) == NMO_OK) {
                session->object_query_index = index;
            } else {
                nmo_object_query_index_destroy(index);
            }
        }
    }

    out_query_ctx->repository = session->repository;
    out_query_ctx->index = session->object_query_index;
    out_query_ctx->registry = session->context != NULL
        ? nmo_context_get_type_registry(session->context)
        : NULL;
    return NMO_OK;
}

nmo_status_t nmo_workspace_create(
    nmo_context_t *ctx,
    nmo_document_t *document,
    nmo_workspace_t **out_workspace)
{
    nmo_workspace_t *workspace = NULL;
    nmo_context_t *document_ctx = NULL;
    nmo_allocator_t allocator;

    if (ctx == NULL || document == NULL || out_workspace == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_workspace = NULL;

    document_ctx = nmo_document_get_context(document);
    if (document_ctx == NULL || document_ctx != ctx) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    allocator = document->allocator;
    workspace = (nmo_workspace_t *)nmo_alloc(
        &allocator, sizeof(*workspace), _Alignof(nmo_workspace_t));
    if (workspace == NULL) {
        return NMO_ERR_NOMEM;
    }

    memset(workspace, 0, sizeof(*workspace));
    workspace->allocator = allocator;
    workspace->document = document;
    *out_workspace = workspace;
    return NMO_OK;
}

void nmo_workspace_destroy(nmo_workspace_t *workspace)
{
    if (workspace == NULL) {
        return;
    }
    nmo_free(&workspace->allocator, workspace);
}

nmo_document_t *nmo_workspace_get_document(const nmo_workspace_t *workspace)
{
    return workspace != NULL ? workspace->document : NULL;
}

nmo_status_t nmo_workspace_internal_acquire_edit(nmo_workspace_t *workspace)
{
    if (workspace == NULL || workspace->document == NULL ||
        workspace->document->session == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_session_t *session = workspace->document->session;
    if (session->edit_active || session->live) {
        return NMO_ERR_INVALID_STATE;
    }
    session->edit_active = true;
    return NMO_OK;
}

void nmo_workspace_internal_release_edit(nmo_workspace_t *workspace)
{
    if (workspace == NULL || workspace->document == NULL ||
        workspace->document->session == NULL) {
        return;
    }
    workspace->document->session->edit_active = false;
}

nmo_context_t *nmo_document_internal_context(const nmo_document_t *document)
{
    return nmo_document_get_context(document);
}

nmo_object_repository_t *nmo_document_internal_repository(const nmo_document_t *document)
{
    return nmo_document_get_repository(document);
}

const nmo_type_registry_t *nmo_document_internal_type_registry(
    const nmo_document_t *document)
{
    nmo_context_t *ctx = nmo_document_get_context(document);
    return ctx != NULL ? nmo_context_get_type_registry(ctx) : NULL;
}

nmo_arena_t *nmo_document_internal_arena(const nmo_document_t *document)
{
    const nmo_session_t *session = nmo_document_internal_session_const(document);
    return session != NULL ? nmo_session_get_arena(session) : NULL;
}

nmo_shadow_storage_t *nmo_document_internal_get_shadow_storage(
    const nmo_document_t *document)
{
    nmo_session_t *session = nmo_document_internal_session((nmo_document_t *)document);
    return session != NULL ? nmo_session_get_shadow_storage(session) : NULL;
}

const nmo_file_state_t *nmo_document_internal_file_state(
    const nmo_document_t *document)
{
    const nmo_session_t *session = nmo_document_internal_session_const(document);
    return session != NULL ? nmo_session_get_file_state(session) : NULL;
}

const nmo_header_t *nmo_document_internal_header(
    const nmo_document_t *document)
{
    const nmo_session_t *session = nmo_document_internal_session_const(document);
    return session != NULL ? nmo_session_get_header(session) : NULL;
}

nmo_status_t nmo_document_internal_get_objects(
    nmo_document_t *document,
    nmo_object_t ***out_objects,
    size_t *out_count)
{
    nmo_session_t *session = nmo_document_internal_session(document);
    return session != NULL
        ? nmo_session_get_objects(session, out_objects, out_count)
        : NMO_ERR_INVALID_STATE;
}

nmo_status_t nmo_document_internal_get_runtime_load_stats(
    const nmo_document_t *document,
    nmo_runtime_load_stats_t *out_stats)
{
    const nmo_session_t *session = nmo_document_internal_session_const(document);
    return session != NULL
        ? nmo_session_get_runtime_load_stats(session, out_stats)
        : NMO_ERR_INVALID_STATE;
}

int nmo_document_internal_is_partial_load(const nmo_document_t *document)
{
    const nmo_session_t *session = nmo_document_internal_session_const(document);
    return session != NULL ? nmo_session_is_partial_load(session) : 0;
}

int nmo_document_internal_has_materialized_load_state(const nmo_document_t *document)
{
    const nmo_session_t *session = nmo_document_internal_session_const(document);
    return session != NULL ? nmo_session_has_materialized_load_state(session) : 0;
}

const nmo_session_plugin_diagnostics_t *nmo_document_internal_plugin_diagnostics(
    const nmo_document_t *document)
{
    const nmo_session_t *session = nmo_document_internal_session_const(document);
    return session != NULL ? nmo_session_get_plugin_diagnostics(session) : NULL;
}

nmo_status_t nmo_document_internal_load_file(
    nmo_document_t *document,
    const char *path,
    const nmo_load_options_t *opts)
{
    nmo_session_t *session = nmo_document_internal_session(document);
    return session != NULL ? nmo_session_load_file(session, path, opts, NULL) : NMO_ERR_INVALID_STATE;
}

nmo_status_t nmo_document_internal_save_file(
    nmo_document_t *document,
    const char *path,
    const nmo_save_options_t *opts)
{
    nmo_session_t *session = nmo_document_internal_session(document);
    return session != NULL ? nmo_session_save_file(session, path, opts, NULL) : NMO_ERR_INVALID_STATE;
}

nmo_ref_graph_t *nmo_document_internal_ref_graph(nmo_document_t *document)
{
    nmo_session_t *session = nmo_document_internal_session(document);
    return session != NULL ? nmo_session_get_ref_graph(session) : NULL;
}

void nmo_document_internal_get_behavior_interface_diagnostics(
    nmo_document_t *document,
    nmo_session_behavior_interface_diagnostics_t *out_diag)
{
    nmo_session_t *session = nmo_document_internal_session(document);
    if (out_diag != NULL) {
        memset(out_diag, 0, sizeof(*out_diag));
    }
    if (session != NULL && out_diag != NULL) {
        nmo_session_get_behavior_interface_diagnostics(session, out_diag);
    }
}

nmo_status_t nmo_document_internal_apply_edit_flags(
    nmo_document_t *document,
    uint32_t flags)
{
    nmo_session_t *session = nmo_document_internal_session(document);
    return session != NULL
        ? nmo_runtime_apply_edit_flags(session, flags)
        : NMO_ERR_INVALID_STATE;
}

nmo_status_t nmo_document_internal_create_object(
    nmo_document_t *document,
    nmo_class_id_t class_id,
    const char *name,
    nmo_guid_t type_guid,
    nmo_object_id_t *out_created_id)
{
    nmo_session_t *session = nmo_document_internal_session(document);
    return session != NULL
        ? nmo_session_create_object(session, class_id, name, type_guid, out_created_id, NULL)
        : NMO_ERR_INVALID_STATE;
}

nmo_status_t nmo_document_internal_preview_destroy(
    nmo_document_t *document,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_arena_t *arena,
    nmo_object_id_t **out_destroy_ids,
    size_t *out_destroy_count)
{
    nmo_session_t *session = nmo_document_internal_session(document);
    return session != NULL
        ? nmo_session_preview_destroy(
              session,
              object_ids,
              object_count,
              flags,
              arena,
              out_destroy_ids,
              out_destroy_count)
        : NMO_ERR_INVALID_STATE;
}

nmo_status_t nmo_document_internal_destroy_objects(
    nmo_document_t *document,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags)
{
    nmo_session_t *session = nmo_document_internal_session(document);
    return session != NULL
        ? nmo_session_destroy_objects(session, object_ids, object_count, flags, NULL)
        : NMO_ERR_INVALID_STATE;
}

nmo_status_t nmo_document_internal_execute_runtime_request(
    nmo_document_t *document,
    const nmo_runtime_request_t *request,
    nmo_runtime_report_t *out_report)
{
    nmo_session_t *session = nmo_document_internal_session(document);
    return session != NULL
        ? nmo_session_execute(session, request, out_report)
        : NMO_ERR_INVALID_STATE;
}

nmo_context_t *nmo_workspace_internal_context(const nmo_workspace_t *workspace)
{
    return workspace != NULL ? nmo_document_get_context(workspace->document) : NULL;
}

nmo_object_repository_t *nmo_workspace_internal_repository(const nmo_workspace_t *workspace)
{
    return workspace != NULL ? nmo_document_get_repository(workspace->document) : NULL;
}

const nmo_type_registry_t *nmo_workspace_internal_type_registry(
    const nmo_workspace_t *workspace)
{
    nmo_context_t *ctx = nmo_workspace_internal_context(workspace);
    return ctx != NULL ? nmo_context_get_type_registry(ctx) : NULL;
}

nmo_arena_t *nmo_workspace_internal_document_arena(const nmo_workspace_t *workspace)
{
    return workspace != NULL ? nmo_document_internal_arena(workspace->document) : NULL;
}

nmo_ref_graph_t *nmo_workspace_internal_ref_graph(nmo_workspace_t *workspace)
{
    return workspace != NULL
        ? nmo_document_internal_ref_graph(workspace->document)
        : NULL;
}

void nmo_workspace_internal_get_behavior_interface_diagnostics(
    nmo_workspace_t *workspace,
    nmo_session_behavior_interface_diagnostics_t *out_diag)
{
    if (workspace != NULL) {
        nmo_document_internal_get_behavior_interface_diagnostics(
            workspace->document,
            out_diag);
    } else if (out_diag != NULL) {
        memset(out_diag, 0, sizeof(*out_diag));
    }
}

nmo_status_t nmo_workspace_internal_create_object(
    nmo_workspace_t *workspace,
    nmo_class_id_t class_id,
    const char *name,
    nmo_guid_t type_guid,
    nmo_object_id_t *out_created_id)
{
    return workspace != NULL
        ? nmo_document_internal_create_object(
              workspace->document,
              class_id,
              name,
              type_guid,
              out_created_id)
        : NMO_ERR_INVALID_STATE;
}

nmo_status_t nmo_workspace_internal_preview_destroy(
    nmo_workspace_t *workspace,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_arena_t *arena,
    nmo_object_id_t **out_destroy_ids,
    size_t *out_destroy_count)
{
    return workspace != NULL
        ? nmo_document_internal_preview_destroy(
              workspace->document,
              object_ids,
              object_count,
              flags,
              arena,
              out_destroy_ids,
              out_destroy_count)
        : NMO_ERR_INVALID_STATE;
}

nmo_status_t nmo_workspace_internal_destroy_objects(
    nmo_workspace_t *workspace,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags)
{
    return workspace != NULL
        ? nmo_document_internal_destroy_objects(
              workspace->document,
              object_ids,
              object_count,
              flags)
        : NMO_ERR_INVALID_STATE;
}

nmo_status_t nmo_workspace_internal_execute_runtime_request(
    nmo_workspace_t *workspace,
    const nmo_runtime_request_t *request,
    nmo_runtime_report_t *out_report)
{
    return workspace != NULL
        ? nmo_document_internal_execute_runtime_request(
              workspace->document,
              request,
              out_report)
        : NMO_ERR_INVALID_STATE;
}

nmo_session_t *nmo_workspace_internal_session(nmo_workspace_t *workspace)
{
    return workspace != NULL ? nmo_document_internal_session(workspace->document) : NULL;
}

static nmo_session_t *session_create(nmo_context_t *ctx, nmo_allocator_t allocator, size_t initial_arena_size)
{
    nmo_session_t *session = (nmo_session_t *) nmo_alloc(&allocator, sizeof(nmo_session_t), _Alignof(nmo_session_t));
    if (session == NULL) {
        return NULL;
    }

    memset(session, 0, sizeof(*session));

    /* The owning workspace keeps a borrowed context alive. */
    session->context = ctx;

    /* Snapshot allocator for consistent frees */
    session->allocator = allocator;

    /* Create arena for session-local allocations */
    session->arena = nmo_arena_create(&session->allocator, initial_arena_size);
    if (session->arena == NULL) {
        nmo_free(&session->allocator, session);
        return NULL;
    }

    /* Create object repository */
    session->repository = nmo_object_repository_create(&session->allocator);
    if (session->repository == NULL) {
        nmo_arena_destroy(session->arena);
        nmo_free(&session->allocator, session);
        return NULL;
    }
    if (nmo_arena_array_init(&session->included_files, sizeof(nmo_included_file_t), 0, session->arena) != NMO_OK) {
        nmo_object_repository_destroy(session->repository);
        nmo_arena_destroy(session->arena);
        nmo_free(&session->allocator, session);
        return NULL;
    }

    if (nmo_arena_array_init(&session->plugin_diag_entries,
                            sizeof(nmo_session_plugin_dependency_status_t),
                            0,
                            session->arena) != NMO_OK) {
        nmo_object_repository_destroy(session->repository);
        nmo_arena_destroy(session->arena);
        nmo_free(&session->allocator, session);
        return NULL;
    }

    /* file_state zeroed by memset(session, 0, ...) above */
    session->chunk_pool = NULL;
    session->chunk_pool_capacity = 0;

    memset(&session->finish_stats, 0, sizeof(session->finish_stats));
    session->finish_stats_valid = 0;
    session->finish_references_counted = 0;
    memset(&session->plugin_diag, 0, sizeof(session->plugin_diag));
    session->plugin_diag_valid = 0;

    /* Initialize object index */
    session->object_index = NULL;
    session->object_query_index = NULL;

    /* Initialize reference resolver */
    session->reference_resolver = NULL;
    session->reference_resolver_arena = NULL;

    /* Initialize shadow storage */
    session->shadow_storage = nmo_shadow_storage_create(session->arena);
    if (session->shadow_storage == NULL) {
        nmo_object_repository_destroy(session->repository);
        nmo_arena_destroy(session->arena);
        nmo_free(&session->allocator, session);
        return NULL;
    }
    
    /* Initialize file header */
    session->file_header = NULL;
    session->file_header_size = 0;

    /* Set runtime operation callbacks (app-layer implementations) */
    session->runtime_ops.load_file = nmo_load_file;
    session->runtime_ops.save_file = nmo_save_file;
    session->runtime_ops.post_load = nmo_session_post_load;

    return session;
}

nmo_session_t *nmo_session_create(nmo_context_t *ctx)
{
    if (ctx == NULL) return NULL;
    nmo_context_retain(ctx);
    nmo_session_t *session = session_create(ctx, owner_allocator_from_context(ctx), DEFAULT_ARENA_SIZE);
    if (session != NULL) session->owns_context_reference = true;
    else nmo_context_release(ctx);
    return session;
}

nmo_session_t *nmo_session_create_borrowing_context(nmo_context_t *ctx, nmo_allocator_t *allocator)
{
    if (ctx == NULL || allocator == NULL) return NULL;
    /* Private runtime modules share a bounded world region. Grow their arena
     * with their content so a small module does not consume a full MiB. */
    nmo_session_t *session = session_create(ctx, *allocator, 16384);
    if (session != NULL) nmo_arena_use_destination_allocator_for_copies(session->arena);
    return session;
}

/**
 * Destroy session
 */
void nmo_session_destroy(nmo_session_t *session) {
    if (session != NULL) {
        if (session->object_index != NULL) {
            if (session->repository != NULL) {
                nmo_object_repository_set_index(session->repository, NULL);
            }
            nmo_object_index_destroy(session->object_index);
            session->object_index = NULL;
        }

        if (session->object_query_index != NULL) {
            nmo_object_query_index_destroy(session->object_query_index);
            session->object_query_index = NULL;
        }

        /* Destroy owned resources */
        if (session->repository != NULL) {
            size_t object_count =
                nmo_object_repository_get_count(session->repository);
            for (size_t i = 0; i < object_count; ++i) {
                nmo_runtime_destroy_object_state(
                    session,
                    nmo_object_repository_get_by_index(session->repository, i));
            }
            nmo_object_repository_destroy(session->repository);
        }

        if (session->reference_resolver != NULL) {
            nmo_reference_resolver_destroy(session->reference_resolver);
            session->reference_resolver = NULL;
        }
        if (session->reference_resolver_arena != NULL) {
            nmo_arena_destroy(session->reference_resolver_arena);
            session->reference_resolver_arena = NULL;
        }

        if (session->shadow_storage != NULL) {
            nmo_shadow_storage_destroy(session->shadow_storage);
            session->shadow_storage = NULL;
        }

        if (session->chunk_pool != NULL) {
            nmo_chunk_pool_destroy(session->chunk_pool);
            session->chunk_pool = NULL;
            session->chunk_pool_capacity = 0;
        }

        if (session->behavior_index != NULL &&
            session->behavior_index_destroy != NULL) {
            session->behavior_index_destroy(session->behavior_index);
        }
        session->behavior_index = NULL;

        /* Destroy cached ref graph and its dedicated arena */
        if (session->cached_ref_graph != NULL) {
            nmo_ref_graph_destroy(session->cached_ref_graph);
            session->cached_ref_graph = NULL;
        }
        if (session->ref_graph_arena != NULL) {
            nmo_arena_destroy(session->ref_graph_arena);
            session->ref_graph_arena = NULL;
        }

        if (session->arena != NULL) {
            nmo_arena_destroy(session->arena);
        }

        if (session->owns_context_reference) {
            nmo_context_release(session->context);
            session->context = NULL;
        }

        nmo_free(&session->allocator, session);
    }
}

void nmo_session_get_behavior_interface_diagnostics(
    const nmo_session_t *session,
    nmo_session_behavior_interface_diagnostics_t *out_diag)
{
    if (!out_diag) {
        return;
    }
    memset(out_diag, 0, sizeof(*out_diag));
    if (!session) {
        out_diag->status = NMO_ERR_INVALID_ARGUMENT;
        return;
    }

    const nmo_behavior_interface_parse_stats_t *stats =
        &session->behavior_interface_parse_stats;
    out_diag->attempted = session->behavior_interface_parse_attempted;
    out_diag->status = stats->first_error;
    out_diag->available = session->behavior_interface_parse_attempted &&
                          stats->first_error == NMO_OK &&
                          stats->parsed_count > 0;
    out_diag->attempted_count = stats->attempted_count;
    out_diag->parsed_count = stats->parsed_count;
    out_diag->failed_count = stats->failed_count;
    out_diag->skipped_no_arena_count = stats->skipped_no_arena_count;
    out_diag->allocation_failure_count = stats->allocation_failure_count;
    out_diag->first_error_object_id = stats->first_error_object_id;
    out_diag->first_error_file_id = stats->first_error_file_id;
    out_diag->first_error_chunk_version = stats->first_error_chunk_version;
    out_diag->first_error_data_version = stats->first_error_data_version;
    out_diag->first_error_reader_offset = stats->first_error_reader_offset;
    out_diag->first_error_chunk_dwords = stats->first_error_chunk_dwords;
}

static void nmo_session_post_load(nmo_session_t *session) {
    if (session != NULL) {
        session->behavior_accel_built = 0;
        session->behavior_accel_dirty = 1;
        session->behavior_interface_dirty = 1;
        session->behavior_interface_parse_attempted = 0;
        memset(&session->behavior_interface_parse_stats, 0,
               sizeof(session->behavior_interface_parse_stats));
    }
}

/* High-level convenience API */

/**
 * Load NMO file into session
 */
nmo_session_t *nmo_session_load(nmo_context_t *ctx, const char *filename) {
    if (ctx == NULL || filename == NULL) {
        return NULL;
    }

    /* Create session */
    nmo_session_t *session = nmo_session_create(ctx);
    if (session == NULL) {
        return NULL;
    }

    /* Load file using high-level API */
    nmo_status_t result = nmo_session_load_file(session, filename, NULL, NULL);
    if (result != NMO_OK) {
        nmo_session_destroy(session);
        return NULL;
    }

    return session;
}

nmo_status_t nmo_session_execute(
    nmo_session_t *session,
    const nmo_runtime_request_t *request,
    nmo_runtime_report_t *out_report
) {
    if (session == NULL || request == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (session->partial_load && request->kind != NMO_RUNTIME_OP_LOAD) {
        if (out_report != NULL) {
            memset(out_report, 0, sizeof(*out_report));
            out_report->status = NMO_ERR_INVALID_STATE;
        }
        return NMO_ERR_INVALID_STATE;
    }
    return nmo_runtime_kernel_execute(session, request, out_report);
}

nmo_status_t nmo_session_load_file(
    nmo_session_t *session,
    const char *filename,
    const nmo_load_options_t *options,
    nmo_runtime_report_t *out_report
) {
    if (session == NULL || filename == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_runtime_request_t request;
    memset(&request, 0, sizeof(request));
    request.kind = NMO_RUNTIME_OP_LOAD;
    request.flags = NMO_RUNTIME_REQUEST_DEFAULT;
    request.payload.load.path = filename;
    request.payload.load.options = options;
    return nmo_session_execute(session, &request, out_report);
}

nmo_status_t nmo_session_save_file(
    nmo_session_t *session,
    const char *filename,
    const nmo_save_options_t *options,
    nmo_runtime_report_t *out_report
) {
    if (session == NULL || filename == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_runtime_request_t request;
    memset(&request, 0, sizeof(request));
    request.kind = NMO_RUNTIME_OP_SAVE;
    request.flags = NMO_RUNTIME_REQUEST_DEFAULT;
    request.payload.save.path = filename;
    request.payload.save.options = options;
    return nmo_session_execute(session, &request, out_report);
}

nmo_status_t nmo_session_create_object(
    nmo_session_t *session,
    nmo_class_id_t class_id,
    const char *name,
    nmo_guid_t type_guid,
    nmo_object_id_t *out_created_id,
    nmo_runtime_report_t *out_report
) {
    if (session == NULL || class_id == NMO_CLASS_ID_INVALID) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_runtime_request_t request;
    memset(&request, 0, sizeof(request));
    request.kind = NMO_RUNTIME_OP_CREATE;
    request.flags = NMO_RUNTIME_REQUEST_DEFAULT;
    request.payload.create.class_id = class_id;
    request.payload.create.name = name;
    request.payload.create.type_guid = type_guid;
    request.payload.create.out_created_id = out_created_id;
    return nmo_session_execute(session, &request, out_report);
}

nmo_status_t nmo_session_copy_objects(
    nmo_session_t *session,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_runtime_report_t *out_report
) {
    if (session == NULL || object_ids == NULL || object_count == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_runtime_request_t request;
    memset(&request, 0, sizeof(request));
    request.kind = NMO_RUNTIME_OP_COPY;
    request.flags = flags;
    request.payload.copy.ids = object_ids;
    request.payload.copy.count = object_count;
    return nmo_session_execute(session, &request, out_report);
}

nmo_status_t nmo_session_destroy_objects(
    nmo_session_t *session,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_runtime_report_t *out_report
) {
    if (session == NULL || object_ids == NULL || object_count == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_runtime_request_t request;
    memset(&request, 0, sizeof(request));
    request.kind = NMO_RUNTIME_OP_DELETE;
    request.flags = flags;
    request.payload.destroy.ids = object_ids;
    request.payload.destroy.count = object_count;
    return nmo_session_execute(session, &request, out_report);
}

nmo_status_t nmo_session_preview_destroy(
    nmo_session_t *session,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_arena_t *arena,
    nmo_object_id_t **out_expanded_ids,
    size_t *out_expanded_count)
{
    if (session == NULL || object_ids == NULL || object_count == 0 ||
        out_expanded_ids == NULL || out_expanded_count == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (session->partial_load) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_object_repository_t *repo = nmo_session_get_repository(session);
    if (repo == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_context_t *ctx = nmo_session_get_context(session);
    const nmo_type_runtime_t *type_rt =
        (ctx != NULL) ? nmo_context_get_type_runtime(ctx) : NULL;

    if (arena == NULL) {
        arena = nmo_session_get_arena(session);
    }
    if (arena == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    return nmo_runtime_preview_delete(
        repo, type_rt, arena,
        object_ids, object_count, flags,
        out_expanded_ids, out_expanded_count);
}


