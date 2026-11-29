/**
 * @file document.c
 * @brief The document: lifecycle, live access and runtime requests
 */

#include "document_internal.h"
#include "nmo_document_pipeline.h"
#include "object/nmo_context.h"
#include "document/nmo_document.h"
#include "document/nmo_document_live.h"
#include "document/nmo_document_edit.h"
#include "nmo_runtime_kernel.h"
#include "extension/nmo_extension_registry.h"
#include "../core/arena_internal.h"
#include "core/nmo_arena_array.h"
#include "core/nmo_allocator.h"
#include "core/nmo_utils.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_object_index.h"
#include "object/nmo_object_query.h"
#include "nmo_reference_resolver.h"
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

static void document_post_load(nmo_document_t *document);

static nmo_allocator_t owner_allocator_from_context(nmo_context_t *ctx)
{
    nmo_allocator_t *ctx_allocator = nmo_context_get_allocator(ctx);
    return (ctx_allocator != NULL) ? *ctx_allocator : nmo_allocator_default();
}

static nmo_document_t *document_alloc(nmo_context_t *ctx, nmo_allocator_t allocator, size_t initial_arena_size);
static void document_destroy(nmo_document_t *document);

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

    if (!borrow_context) nmo_context_retain(ctx);
    nmo_document_t *document = document_alloc(ctx, allocator, arena_size);
    if (document == NULL) {
        if (!borrow_context) nmo_context_release(ctx);
        return NULL;
    }
    document->owns_context_reference = !borrow_context;
    /* A document with its own allocator keeps what it copies in it. */
    if (own_allocator) nmo_arena_use_destination_allocator_for_copies(document->arena);
    if (desc != NULL && desc->file_info != NULL &&
        nmo_document_internal_set_file_info(document, desc->file_info) != NMO_OK) {
        nmo_document_release(document);
        return NULL;
    }
    return document;
}

/* One object of a clone: the same identity, name, flags, chunk and state. */
static nmo_status_t clone_object(nmo_document_t *document, const nmo_type_registry_t *types,
                                 const nmo_object_t *source)
{
    nmo_object_t *copy = nmo_object_create(&document->allocator, source->id, source->class_id);
    if (copy == NULL) return NMO_ERR_NOMEM;
    copy->flags = source->flags;
    copy->creation_flags = source->creation_flags;
    copy->save_flags = source->save_flags;
    copy->type_guid = source->type_guid;
    copy->file_id = source->file_id;
    copy->file_index = source->file_index;
    nmo_status_t status = source->name != NULL ? nmo_object_set_name(copy, source->name) : NMO_OK;
    if (status == NMO_OK && source->chunk != NULL) {
        copy->chunk = nmo_chunk_clone(source->chunk, document->arena);
        if (copy->chunk == NULL) status = NMO_ERR_NOMEM;
    }
    const nmo_type_descriptor_t *type = nmo_type_query_find_for_object(types, source);
    bool copied = false;
    if (status == NMO_OK && source->state != NULL && source->state_size > 0) {
        status = nmo_object_alloc_state(copy, source->state_size);
        if (status == NMO_OK) {
            if (type != NULL && type->vtable != NULL && type->vtable->copy != NULL) {
                status = type->vtable->copy(source->state, copy->state, type, document->arena);
                copied = status == NMO_OK;
            } else {
                memcpy(copy->state, source->state, source->state_size);
            }
        }
    }
    if (status == NMO_OK) status = nmo_object_repository_add(document->repository, &copy);
    if (copy != NULL) {
        if (copied && type->vtable->destroy != NULL) type->vtable->destroy(copy->state, type, document);
        nmo_object_destroy(copy);
    }
    return status;
}

nmo_status_t nmo_document_clone(nmo_context_t *ctx, const nmo_document_t *source,
                                const nmo_document_desc_t *desc, nmo_document_t **out_document)
{
    if (out_document == NULL) return NMO_ERR_INVALID_ARGUMENT;
    *out_document = NULL;
    if (ctx == NULL || source == NULL) return NMO_ERR_INVALID_ARGUMENT;

    nmo_document_t *document = nmo_document_create(ctx, desc);
    if (document == NULL) return NMO_ERR_NOMEM;
    const nmo_object_repository_t *from = source->repository;
    const nmo_type_registry_t *types = nmo_context_get_type_registry(ctx);
    nmo_status_t status = NMO_OK;
    const size_t count = nmo_object_repository_get_count(from);
    for (size_t i = 0; i < count && status == NMO_OK; i++) {
        const nmo_object_t *object = nmo_object_repository_get_by_index(from, i);
        if (object != NULL) status = clone_object(document, types, object);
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

static void drop_derived_caches(nmo_document_t *document)
{
    (void)nmo_runtime_apply_edit_flags(
        document, NMO_DOCUMENT_EDIT_BEHAVIOR_GRAPH | NMO_DOCUMENT_EDIT_REFERENCES);
}

nmo_status_t nmo_document_live_begin(nmo_document_t *document, nmo_document_live_t **out_live)
{
    if (out_live == NULL) return NMO_ERR_INVALID_ARGUMENT;
    *out_live = NULL;
    if (document == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (document->live || document->edit_active || document->partial_load) return NMO_ERR_INVALID_STATE;

    nmo_document_live_t *live = (nmo_document_live_t *)nmo_alloc(
        &document->allocator, sizeof(*live), _Alignof(nmo_document_live_t));
    if (live == NULL) return NMO_ERR_NOMEM;
    live->document = document;
    drop_derived_caches(document);
    document->live = true;
    *out_live = live;
    return NMO_OK;
}

void nmo_document_live_end(nmo_document_live_t *live)
{
    if (live == NULL) return;
    nmo_document_t *document = live->document;
    document->live = false;
    drop_derived_caches(document);
    nmo_free(&document->allocator, live);
}

nmo_object_repository_t *nmo_document_live_repository(nmo_document_live_t *live)
{
    return live != NULL ? live->document->repository : NULL;
}

nmo_arena_t *nmo_document_live_arena(nmo_document_live_t *live)
{
    return live != NULL ? live->document->arena : NULL;
}

nmo_status_t nmo_document_live_create_object(nmo_document_live_t *live, nmo_class_id_t class_id,
                                             const char *name, nmo_guid_t type_guid,
                                             nmo_object_id_t *out_id)
{
    if (live == NULL) return NMO_ERR_INVALID_ARGUMENT;
    return nmo_document_internal_create_object(live->document, class_id, name, type_guid, out_id, NULL);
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
    return nmo_document_internal_execute_runtime_request(live->document, &request, NULL);
}

nmo_status_t nmo_document_live_discard_object(nmo_document_live_t *live, nmo_object_id_t id)
{
    if (live == NULL) return NMO_ERR_INVALID_ARGUMENT;
    nmo_document_t *document = live->document;
    if (nmo_object_repository_find_by_id(document->repository, id) == NULL) return NMO_ERR_NOT_FOUND;
    nmo_object_t *object = NULL;
    nmo_status_t status = nmo_object_repository_take(document->repository, id, &object);
    if (status != NMO_OK) return status;
    nmo_runtime_destroy_object_state(document, object);
    nmo_object_destroy(object);
    return NMO_OK;
}

nmo_document_t *nmo_document_retain(nmo_document_t *document)
{
    if (document != NULL) document->refs++;
    return document;
}

void nmo_document_release(nmo_document_t *document)
{
    if (document == NULL || --document->refs != 0) {
        return;
    }
    document_destroy(document);
}

const nmo_object_repository_t *nmo_document_get_repository(const nmo_document_t *document)
{
    return nmo_document_internal_repository(document);
}

nmo_status_t nmo_document_internal_init_object_query_context(
    nmo_document_t *document,
    nmo_object_query_context_t *out_query_ctx)
{
    if (document == NULL || out_query_ctx == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (document->repository == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    if (document->object_query_index == NULL) {
        const nmo_type_registry_t *registry =
            document->context != NULL
                ? nmo_context_get_type_registry(document->context)
                : NULL;
        nmo_object_query_index_t *index = nmo_object_query_index_create(
            document->repository,
            registry,
            &document->allocator);
        if (index != NULL) {
            if (nmo_object_query_index_attach_repository_observer(index) == NMO_OK) {
                document->object_query_index = index;
            } else {
                nmo_object_query_index_destroy(index);
            }
        }
    }

    out_query_ctx->repository = document->repository;
    out_query_ctx->index = document->object_query_index;
    out_query_ctx->registry = document->context != NULL
        ? nmo_context_get_type_registry(document->context)
        : NULL;
    return NMO_OK;
}

nmo_status_t nmo_document_internal_acquire_edit(nmo_document_t *document)
{
    if (document == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    if (document->edit_active || document->live) {
        return NMO_ERR_INVALID_STATE;
    }
    document->edit_active = true;
    return NMO_OK;
}

void nmo_document_internal_release_edit(nmo_document_t *document)
{
    if (document != NULL) {
        document->edit_active = false;
    }
}

const nmo_type_registry_t *nmo_document_internal_type_registry(
    const nmo_document_t *document)
{
    nmo_context_t *ctx = nmo_document_get_context(document);
    return ctx != NULL ? nmo_context_get_type_registry(ctx) : NULL;
}

nmo_status_t nmo_document_internal_apply_edit_flags(
    nmo_document_t *document,
    uint32_t flags)
{
    return document != NULL
        ? nmo_runtime_apply_edit_flags(document, flags)
        : NMO_ERR_INVALID_STATE;
}

static nmo_document_t *document_alloc(nmo_context_t *ctx, nmo_allocator_t allocator, size_t initial_arena_size)
{
    nmo_document_t *document = (nmo_document_t *) nmo_alloc(&allocator, sizeof(nmo_document_t), _Alignof(nmo_document_t));
    if (document == NULL) {
        return NULL;
    }

    memset(document, 0, sizeof(*document));

    /* The caller keeps a borrowed context alive. */
    document->context = ctx;

    /* Snapshot allocator for consistent frees */
    document->allocator = allocator;
    document->refs = 1;

    /* Create arena for document-local allocations */
    document->arena = nmo_arena_create(&document->allocator, initial_arena_size);
    if (document->arena == NULL) {
        nmo_free(&document->allocator, document);
        return NULL;
    }

    /* Create object repository */
    document->repository = nmo_object_repository_create(&document->allocator);
    if (document->repository == NULL) {
        nmo_arena_destroy(document->arena);
        nmo_free(&document->allocator, document);
        return NULL;
    }
    if (nmo_arena_array_init(&document->included_files, sizeof(nmo_included_file_t), 0, document->arena) != NMO_OK) {
        nmo_object_repository_destroy(document->repository);
        nmo_arena_destroy(document->arena);
        nmo_free(&document->allocator, document);
        return NULL;
    }

    if (nmo_arena_array_init(&document->plugin_diag_entries,
                            sizeof(nmo_plugin_dependency_status_t),
                            0,
                            document->arena) != NMO_OK) {
        nmo_object_repository_destroy(document->repository);
        nmo_arena_destroy(document->arena);
        nmo_free(&document->allocator, document);
        return NULL;
    }

    /* file_state zeroed by memset(document, 0, ...) above */
    document->chunk_pool = NULL;
    document->chunk_pool_capacity = 0;

    memset(&document->finish_stats, 0, sizeof(document->finish_stats));
    document->finish_stats_valid = 0;
    document->finish_references_counted = 0;
    memset(&document->plugin_diag, 0, sizeof(document->plugin_diag));
    document->plugin_diag_valid = 0;

    /* Initialize object index */
    document->object_index = NULL;
    document->object_query_index = NULL;

    /* Initialize reference resolver */
    document->reference_resolver = NULL;
    document->reference_resolver_arena = NULL;

    /* Initialize shadow storage */
    document->shadow_storage = nmo_shadow_storage_create(document->arena);
    if (document->shadow_storage == NULL) {
        nmo_object_repository_destroy(document->repository);
        nmo_arena_destroy(document->arena);
        nmo_free(&document->allocator, document);
        return NULL;
    }
    
    /* Initialize file header */
    document->file_header = NULL;
    document->file_header_size = 0;

    /* Set runtime operation callbacks (app-layer implementations) */
    document->runtime_ops.load_file = nmo_load_file;
    document->runtime_ops.save_file = nmo_save_file;
    document->runtime_ops.post_load = document_post_load;

    return document;
}

static void document_destroy(nmo_document_t *document) {
    if (document != NULL) {
        if (document->object_index != NULL) {
            if (document->repository != NULL) {
                nmo_object_repository_set_index(document->repository, NULL);
            }
            nmo_object_index_destroy(document->object_index);
            document->object_index = NULL;
        }

        if (document->object_query_index != NULL) {
            nmo_object_query_index_destroy(document->object_query_index);
            document->object_query_index = NULL;
        }

        /* Destroy owned resources */
        if (document->repository != NULL) {
            size_t object_count =
                nmo_object_repository_get_count(document->repository);
            for (size_t i = 0; i < object_count; ++i) {
                nmo_runtime_destroy_object_state(
                    document,
                    nmo_object_repository_get_by_index(document->repository, i));
            }
            nmo_object_repository_destroy(document->repository);
        }

        if (document->reference_resolver != NULL) {
            nmo_reference_resolver_destroy(document->reference_resolver);
            document->reference_resolver = NULL;
        }
        if (document->reference_resolver_arena != NULL) {
            nmo_arena_destroy(document->reference_resolver_arena);
            document->reference_resolver_arena = NULL;
        }

        if (document->shadow_storage != NULL) {
            nmo_shadow_storage_destroy(document->shadow_storage);
            document->shadow_storage = NULL;
        }

        if (document->chunk_pool != NULL) {
            nmo_chunk_pool_destroy(document->chunk_pool);
            document->chunk_pool = NULL;
            document->chunk_pool_capacity = 0;
        }

        if (document->behavior_index != NULL &&
            document->behavior_index_destroy != NULL) {
            document->behavior_index_destroy(document->behavior_index);
        }
        document->behavior_index = NULL;

        /* Destroy cached ref graph and its dedicated arena */
        if (document->cached_ref_graph != NULL) {
            nmo_ref_graph_destroy(document->cached_ref_graph);
            document->cached_ref_graph = NULL;
        }
        if (document->ref_graph_arena != NULL) {
            nmo_arena_destroy(document->ref_graph_arena);
            document->ref_graph_arena = NULL;
        }

        if (document->arena != NULL) {
            nmo_arena_destroy(document->arena);
        }

        if (document->owns_context_reference) {
            nmo_context_release(document->context);
            document->context = NULL;
        }

        nmo_free(&document->allocator, document);
    }
}

void nmo_document_internal_get_behavior_interface_diagnostics(
    const nmo_document_t *document,
    nmo_behavior_interface_diagnostics_t *out_diag)
{
    if (!out_diag) {
        return;
    }
    memset(out_diag, 0, sizeof(*out_diag));
    if (!document) {
        out_diag->status = NMO_ERR_INVALID_ARGUMENT;
        return;
    }

    const nmo_behavior_interface_parse_stats_t *stats =
        &document->behavior_interface_parse_stats;
    out_diag->attempted = document->behavior_interface_parse_attempted;
    out_diag->status = stats->first_error;
    out_diag->available = document->behavior_interface_parse_attempted &&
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

static void document_post_load(nmo_document_t *document) {
    if (document != NULL) {
        document->behavior_accel_built = 0;
        document->behavior_accel_dirty = 1;
        document->behavior_interface_dirty = 1;
        document->behavior_interface_parse_attempted = 0;
        memset(&document->behavior_interface_parse_stats, 0,
               sizeof(document->behavior_interface_parse_stats));
    }
}

/* High-level convenience API */

/**
 * Load NMO file into document
 */
nmo_document_t *nmo_document_internal_load(nmo_context_t *ctx, const char *filename) {
    if (ctx == NULL || filename == NULL) {
        return NULL;
    }

    /* Create document */
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        return NULL;
    }

    /* Load file using high-level API */
    nmo_status_t result = nmo_document_internal_load_file(document, filename, NULL, NULL);
    if (result != NMO_OK) {
        nmo_document_release(document);
        return NULL;
    }

    return document;
}

nmo_status_t nmo_document_internal_execute_runtime_request(
    nmo_document_t *document,
    const nmo_runtime_request_t *request,
    nmo_runtime_report_t *out_report
) {
    if (document == NULL || request == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (document->partial_load && request->kind != NMO_RUNTIME_OP_LOAD) {
        if (out_report != NULL) {
            memset(out_report, 0, sizeof(*out_report));
            out_report->status = NMO_ERR_INVALID_STATE;
        }
        return NMO_ERR_INVALID_STATE;
    }
    return nmo_runtime_kernel_execute(document, request, out_report);
}

nmo_status_t nmo_document_internal_load_file(
    nmo_document_t *document,
    const char *filename,
    const nmo_load_options_t *options,
    nmo_runtime_report_t *out_report
) {
    if (document == NULL || filename == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_runtime_request_t request;
    memset(&request, 0, sizeof(request));
    request.kind = NMO_RUNTIME_OP_LOAD;
    request.flags = NMO_RUNTIME_REQUEST_DEFAULT;
    request.payload.load.path = filename;
    request.payload.load.options = options;
    return nmo_document_internal_execute_runtime_request(document, &request, out_report);
}

nmo_status_t nmo_document_internal_save_file(
    nmo_document_t *document,
    const char *filename,
    const nmo_save_options_t *options,
    nmo_runtime_report_t *out_report
) {
    if (document == NULL || filename == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_runtime_request_t request;
    memset(&request, 0, sizeof(request));
    request.kind = NMO_RUNTIME_OP_SAVE;
    request.flags = NMO_RUNTIME_REQUEST_DEFAULT;
    request.payload.save.path = filename;
    request.payload.save.options = options;
    return nmo_document_internal_execute_runtime_request(document, &request, out_report);
}

nmo_status_t nmo_document_internal_create_object(
    nmo_document_t *document,
    nmo_class_id_t class_id,
    const char *name,
    nmo_guid_t type_guid,
    nmo_object_id_t *out_created_id,
    nmo_runtime_report_t *out_report
) {
    if (document == NULL || class_id == NMO_CLASS_ID_INVALID) {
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
    return nmo_document_internal_execute_runtime_request(document, &request, out_report);
}

nmo_status_t nmo_document_internal_copy_objects(
    nmo_document_t *document,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_runtime_report_t *out_report
) {
    if (document == NULL || object_ids == NULL || object_count == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_runtime_request_t request;
    memset(&request, 0, sizeof(request));
    request.kind = NMO_RUNTIME_OP_COPY;
    request.flags = flags;
    request.payload.copy.ids = object_ids;
    request.payload.copy.count = object_count;
    return nmo_document_internal_execute_runtime_request(document, &request, out_report);
}

nmo_status_t nmo_document_internal_destroy_objects(
    nmo_document_t *document,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_runtime_report_t *out_report
) {
    if (document == NULL || object_ids == NULL || object_count == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_runtime_request_t request;
    memset(&request, 0, sizeof(request));
    request.kind = NMO_RUNTIME_OP_DELETE;
    request.flags = flags;
    request.payload.destroy.ids = object_ids;
    request.payload.destroy.count = object_count;
    return nmo_document_internal_execute_runtime_request(document, &request, out_report);
}

nmo_status_t nmo_document_internal_preview_destroy(
    nmo_document_t *document,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_arena_t *arena,
    nmo_object_id_t **out_expanded_ids,
    size_t *out_expanded_count)
{
    if (document == NULL || object_ids == NULL || object_count == 0 ||
        out_expanded_ids == NULL || out_expanded_count == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (document->partial_load) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    if (repo == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_context_t *ctx = nmo_document_get_context(document);
    const nmo_type_runtime_t *type_rt =
        (ctx != NULL) ? nmo_context_get_type_runtime(ctx) : NULL;

    if (arena == NULL) {
        arena = nmo_document_internal_arena(document);
    }
    if (arena == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    return nmo_runtime_preview_delete(
        repo, type_rt, arena,
        object_ids, object_count, flags,
        out_expanded_ids, out_expanded_count);
}


