/**
 * @file document_internal.h
 * @brief The document's private layout and internal accessors.
 *
 * Internal header, not part of the public API.
 */

#ifndef NMO_DOCUMENT_INTERNAL_H
#define NMO_DOCUMENT_INTERNAL_H

#include "core/nmo_error.h"
#include "document/nmo_document.h"
#include "document/nmo_document_edit.h"
#include "document/nmo_document_file_state.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_save.h"
#include "object/nmo_context.h"
#include "nmo_deserializer.h"
#include "nmo_runtime_kernel.h"
#include "nmo_document_pipeline.h"
#include "nmo_serializer.h"
#include "type/nmo_type_runtime.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_system.h"
#include "format/nmo_object.h"
#include "format/nmo_interface_view.h"
#include "object/nmo_object_index.h"
#include "object/nmo_object_query.h"

#include <stddef.h>
#include <stdint.h>
#include "nmo_reference_resolver.h"
#include "core/nmo_allocator.h"
#include "core/nmo_arena.h"
#include "core/nmo_arena_array.h"
#include "format/nmo_file_state.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/nmo_edit_flags.h"
#include <stdbool.h>

#if defined(_MSC_VER) && !defined(__clang__)
typedef volatile long nmo_document_counter_t;
#else
#include <stdatomic.h>
typedef _Atomic int32_t nmo_document_counter_t;
#endif

typedef struct nmo_document nmo_document_t;
typedef struct nmo_object nmo_object_t;
typedef struct nmo_arena nmo_arena_t;
typedef struct nmo_chunk_pool nmo_chunk_pool_t;
typedef struct nmo_shadow_storage nmo_shadow_storage_t;
typedef struct nmo_object_repository nmo_object_repository_t;
typedef struct nmo_type_registry nmo_type_registry_t;
typedef struct nmo_ref_graph nmo_ref_graph_t;
typedef struct nmo_behavior_index nmo_behavior_index_t;
struct nmo_behavior_state;

typedef struct nmo_object_repository nmo_object_repository_t;
typedef struct nmo_object_query_index nmo_object_query_index_t;
typedef struct nmo_shadow_storage nmo_shadow_storage_t;
typedef struct nmo_chunk_pool nmo_chunk_pool_t;
typedef struct nmo_behavior_index nmo_behavior_index_t;
typedef struct nmo_ref_graph nmo_ref_graph_t;
typedef struct nmo_extension_registry nmo_extension_registry_t;
typedef struct nmo_header nmo_header_t;

#define NMO_RUNTIME_REQUEST_DEFER_CACHE_INVALIDATION 0x40000000u

bool nmo_document_begin_write(nmo_document_t *document);
void nmo_document_end_write(nmo_document_t *document);

#define NMO_DOCUMENT_EDIT_KNOWN_FLAGS \
    ((uint32_t)(NMO_DOCUMENT_EDIT_OBJECT_STATE | NMO_DOCUMENT_EDIT_REFERENCES | \
                NMO_DOCUMENT_EDIT_BEHAVIOR_GRAPH | NMO_DOCUMENT_EDIT_NAMES | \
                NMO_DOCUMENT_EDIT_RESOURCES))

/**
 * The document. One allocation in the document's own allocator holds the
 * objects, the file round-trip state and the derived caches.
 */
struct nmo_document {
    /* Workers may finish concurrently. Both counters roll back with a
     * region-owned document. Access is -1 while editing/saving, else readers. */
    nmo_document_counter_t refs, access;

    nmo_context_t *context;
    bool owns_context_reference;

    /* Allocator snapshot used to allocate/free the document and its arena */
    nmo_allocator_t allocator;

    /* Owned resources */
    nmo_arena_t *arena;
    nmo_object_repository_t *repository;

    /* Object index (Phase 5) */
    nmo_object_index_t *object_index;
    nmo_object_query_index_t *object_query_index;
    nmo_document_edit_t *active_edit;

    /* Reference resolver (initialised on demand) */
    nmo_reference_resolver_t *reference_resolver;
    nmo_arena_t *reference_resolver_arena;

    /* Shadow storage (included files + chunk tails) */
    nmo_shadow_storage_t *shadow_storage;


    /* Consolidated file round-trip state */
    nmo_file_state_t file_state;

    /* File header (stored opaquely in arena to avoid format layer dependency) */
    void *file_header;
    size_t file_header_size;

    /* Included files */
    nmo_arena_array_t included_files;

    /* Chunk pool for chunk allocations */
    nmo_chunk_pool_t *chunk_pool;
    size_t chunk_pool_capacity;

    /* Finish loading diagnostics */
    nmo_runtime_load_stats_t finish_stats;
    int finish_stats_valid;
    int finish_references_counted; /* finish_stats.references holds counts */

    /* Plugin dependency diagnostics */
    nmo_plugin_diagnostics_t plugin_diag;
    int plugin_diag_valid;

    /* Backing store for plugin diagnostics entries (arena-backed) */
    nmo_arena_array_t plugin_diag_entries;

    /* Behavior acceleration (lazy after load, lazy-rebuilt when dirty) */
    nmo_behavior_index_t *behavior_index;
    void (*behavior_index_destroy)(nmo_behavior_index_t *index); /* set by its builder */
    int behavior_accel_dirty;
    int behavior_accel_built;
    int behavior_interface_dirty;
    int behavior_interface_parse_attempted;
    nmo_behavior_interface_parse_stats_t behavior_interface_parse_stats;

    /* Partial loads contain only metadata/header state and cannot be mutated. */
    int partial_load;
    /* Loaded with NMO_LOAD_PROFILE_OBJECTS: object states are parsed on request. */
    int deferred_object_states;
    /* Loaded with NMO_LOAD_DISCARD_CHUNKS: its objects have no source chunks. */
    int chunks_discarded;

    /* Cached reference graph (lazy-built, invalidated on mutation) */
    nmo_ref_graph_t *cached_ref_graph;
    nmo_arena_t *ref_graph_arena;

    /* Runtime operation callbacks (set by app layer, used by runtime kernel) */
    nmo_runtime_ops_t runtime_ops;
};

nmo_extension_registry_t *nmo_document_internal_extension_registry(
    const nmo_document_t *document);
nmo_object_repository_t *nmo_document_internal_repository(
    const nmo_document_t *document);
nmo_status_t nmo_document_internal_set_file_header(
    nmo_document_t *document,
    const void *header,
    size_t header_size);
nmo_status_t nmo_document_internal_set_file_info(
    nmo_document_t *document,
    const nmo_file_info_t *info);
void nmo_document_internal_set_manager_data(
    nmo_document_t *document,
    nmo_manager_data_t *data,
    uint32_t count);
/* Stores the stats of a finished load; references_counted says whether their
 * reference counts were taken (else they are counted when asked for). */
void nmo_document_internal_set_load_stats(
    nmo_document_t *document,
    const nmo_runtime_load_stats_t *stats,
    int references_counted);

/* Counts the references of the document's objects into stats->references. */
nmo_status_t nmo_document_internal_count_references(
    const nmo_document_t *document,
    nmo_runtime_load_stats_t *stats);

/* Registers the references every object's state holds in the resolver. */
nmo_status_t nmo_object_system_capture_references(
    nmo_object_repository_t *repo,
    const nmo_type_runtime_t *type_rt,
    nmo_reference_resolver_t *resolver,
    nmo_logger_t *logger);

void nmo_document_internal_set_runtime_load_stats(
    nmo_document_t *document,
    const nmo_runtime_load_stats_t *stats);
void nmo_document_internal_set_plugin_diagnostics(
    nmo_document_t *document,
    const nmo_plugin_dependency_status_t *entries,
    size_t entry_count,
    size_t missing_count,
    size_t outdated_count,
    int extension_registry_available);
void nmo_document_internal_set_object_index(
    nmo_document_t *document,
    nmo_object_index_t *index);
nmo_status_t nmo_document_internal_set_plugin_dependencies(
    nmo_document_t *document,
    nmo_plugin_dep_t *deps,
    uint32_t count);
nmo_status_t nmo_document_internal_refresh_plugin_diagnostics(
    nmo_document_t *document);
nmo_ref_graph_t *nmo_document_internal_ref_graph(nmo_document_t *document);
void nmo_document_internal_invalidate_ref_graph(nmo_document_t *document);
nmo_status_t nmo_document_internal_get_objects(
    nmo_document_t *document,
    nmo_object_t ***out_objects,
    size_t *out_count);
nmo_status_t nmo_document_internal_rebuild_indexes(
    nmo_document_t *document,
    uint32_t flags);
void nmo_document_internal_invalidate_object_query(
    nmo_document_t *document,
    uint32_t flags);
nmo_status_t nmo_document_internal_add_included_file(
    nmo_document_t *document,
    const char *name,
    const void *data,
    uint32_t size);
nmo_status_t nmo_document_internal_add_included_file_ex(
    nmo_document_t *document,
    const char *name,
    const void *data,
    uint32_t size,
    const nmo_included_file_metadata_t *meta);
nmo_status_t nmo_document_internal_add_included_file_borrowed(
    nmo_document_t *document,
    const char *name,
    const void *data,
    uint32_t size);
nmo_status_t nmo_document_internal_add_included_file_borrowed_ex(
    nmo_document_t *document,
    const char *name,
    const void *data,
    uint32_t size,
    const nmo_included_file_metadata_t *meta);
nmo_status_t nmo_document_internal_set_included_file_owners(
    nmo_document_t *document,
    uint32_t index,
    const nmo_object_id_t *owner_ids,
    uint32_t owner_count);
nmo_status_t nmo_document_internal_replace_included_file(
    nmo_document_t *document,
    uint32_t index,
    const void *new_data,
    uint32_t new_size);
nmo_status_t nmo_document_internal_remove_included_file(
    nmo_document_t *document,
    uint32_t index);
/* A copy of the file info, the included files with their owners and the
 * shadow copy of the included-file blob, for restoring after a rolled-back
 * edit. Names and payloads stay in the document arena, which an edit never
 * rewinds below what it found. */
typedef struct nmo_document_file_state_snapshot nmo_document_file_state_snapshot_t;
nmo_document_file_state_snapshot_t *nmo_document_internal_snapshot_file_state(
    const nmo_document_t *document);
nmo_status_t nmo_document_internal_restore_file_state(
    nmo_document_t *document,
    const nmo_document_file_state_snapshot_t *snapshot);
void nmo_document_internal_file_state_snapshot_free(
    nmo_document_file_state_snapshot_t *snapshot);
/* The load and save pipelines (load_file.c, serializer.c); the document
   reaches them through its runtime ops. */
nmo_status_t nmo_load_file(
    nmo_document_t *document,
    const char *path,
    const nmo_load_options_t *opts);
nmo_status_t nmo_load_memory(
    nmo_document_t *document,
    const void *data,
    size_t size,
    const nmo_load_options_t *opts);
nmo_status_t nmo_save_file(
    nmo_document_t *document,
    const char *path,
    const nmo_save_options_t *opts);
void nmo_document_internal_set_partial_load(nmo_document_t *document, int partial);
void nmo_document_internal_set_chunks_discarded(nmo_document_t *document);
void nmo_document_internal_set_deferred_object_states(nmo_document_t *document, int deferred);
/**
 * Parses the state of one object of a document loaded with
 * NMO_LOAD_PROFILE_OBJECTS (see nmo_document_load_object_state()).
 */
void nmo_document_internal_invalidate_behavior_index(nmo_document_t *document);
/** Drop the caches an edit with these flags made stale (nmo_edit_flags.h). */
nmo_status_t nmo_document_internal_apply_edit_flags(nmo_document_t *document, uint32_t flags);
void nmo_runtime_destroy_object_state(
    nmo_document_t *document,
    nmo_object_t *object);

/**
 * @brief Find the effective registered type descriptor for an object.
 */
static inline const nmo_type_descriptor_t *runtime_find_type_for_object(
    const nmo_type_runtime_t *type_rt,
    const nmo_object_t *object)
{
    if (type_rt == NULL || type_rt->types == NULL || object == NULL) {
        return NULL;
    }
    return nmo_type_query_find_for_object(type_rt->types, object);
}


nmo_status_t nmo_document_internal_init_object_query_context(
    nmo_document_t *document,
    nmo_object_query_context_t *out_query_ctx);
/* Name of message type `index` in the file's Message Manager data. */
nmo_status_t nmo_document_internal_message_name(
    const nmo_document_t *document,
    uint32_t index,
    char *buffer,
    size_t buffer_size);

bool nmo_document_internal_open_file_with_context(
    const char *path,
    nmo_context_t **out_ctx,
    nmo_document_t **out_document,
    char *errbuf,
    size_t errbuf_size);
void nmo_document_internal_close_with_context(
    nmo_context_t *ctx,
    nmo_document_t *document);

nmo_document_t *nmo_document_internal_load(nmo_context_t *ctx, const char *filename);
nmo_status_t nmo_document_internal_load_file(
    nmo_document_t *document,
    const char *filename,
    const nmo_load_options_t *options,
    nmo_runtime_report_t *out_report);
nmo_status_t nmo_document_internal_save_file(
    nmo_document_t *document,
    const char *filename,
    const nmo_save_options_t *options,
    nmo_runtime_report_t *out_report);
nmo_status_t nmo_document_internal_create_object(
    nmo_document_t *document,
    nmo_class_id_t class_id,
    const char *name,
    nmo_guid_t type_guid,
    nmo_object_id_t *out_created_id,
    nmo_runtime_report_t *out_report);
nmo_status_t nmo_document_internal_copy_objects(
    nmo_document_t *document,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_runtime_report_t *out_report);
nmo_status_t nmo_document_internal_destroy_objects(
    nmo_document_t *document,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_runtime_report_t *out_report);
nmo_status_t nmo_document_internal_preview_destroy(
    nmo_document_t *document,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_arena_t *arena,
    nmo_object_id_t **out_expanded_ids,
    size_t *out_expanded_count);
void nmo_document_internal_get_behavior_interface_diagnostics(
    const nmo_document_t *document,
    nmo_behavior_interface_diagnostics_t *out_diag);

nmo_object_repository_t *nmo_document_internal_repository(
    const nmo_document_t *document);
const nmo_type_registry_t *nmo_document_internal_type_registry(
    const nmo_document_t *document);
nmo_arena_t *nmo_document_internal_arena(const nmo_document_t *document);
nmo_shadow_storage_t *nmo_document_internal_shadow_storage(
    const nmo_document_t *document);
nmo_status_t nmo_document_internal_get_objects(
    nmo_document_t *document,
    nmo_object_t ***out_objects,
    size_t *out_count);
nmo_ref_graph_t *nmo_document_internal_ref_graph(nmo_document_t *document);

nmo_status_t nmo_document_edit_defer_destroy_objects(
    nmo_document_edit_t *edit,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags);
nmo_status_t nmo_document_edit_snapshot_behavior_state(
    nmo_document_edit_t *edit,
    struct nmo_behavior_state *state);

#endif /* NMO_DOCUMENT_INTERNAL_H */

