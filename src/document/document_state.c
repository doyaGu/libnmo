/**
 * @file document_state.c
 * @brief The document's state: what one loaded file holds (repository, file
 *        state, included files, indexes, caches) and the accessors of that state
 *
 * Creating and releasing a document, and the operations that run through the
 * runtime kernel, are in src/document/document.c; the behavior acceleration is
 * in src/behavior/behavior_acceleration.c.
 */

#include "document_edit_internal.h"
#include "../object/object_rename_internal.h"
#include "extension/nmo_behavior_registry.h"
#include "extension/nmo_extension_registry.h"
#include "core/nmo_utils.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_object_query.h"
#include "object/nmo_shadow_storage.h"
#include "object/nmo_ref_graph.h"
#include "object/nmo_manager_guids.h"
#include "format/nmo_data.h"
#include "format/nmo_chunk_pool.h"
#include "format/nmo_header1.h"
#include "object/nmo_edit_flags.h"

#include <stdlib.h>
#include <string.h>

#define DEFAULT_CHUNK_POOL_CAPACITY 128
#define REF_GRAPH_ARENA_SIZE (64 * 1024)

static nmo_status_t nmo_document_internal_build_plugin_diagnostics(
    nmo_document_t *document,
    const nmo_plugin_dep_t *deps,
    size_t dep_count,
    size_t *out_missing,
    size_t *out_outdated);

/**
 * Get context
 */
nmo_context_t *nmo_document_get_context(const nmo_document_t *document) {
    return document ? document->context : NULL;
}

nmo_extension_registry_t *nmo_document_internal_extension_registry(const nmo_document_t *document) {
    if (document == NULL) {
        return NULL;
    }
    return nmo_context_get_extension_registry(document->context);
}

/**
 * Get arena
 */
nmo_arena_t *nmo_document_internal_arena(const nmo_document_t *document) {
    return document ? document->arena : NULL;
}

/**
 * Get object repository
 */
nmo_object_repository_t *nmo_document_internal_repository(const nmo_document_t *document) {
    return document ? document->repository : NULL;
}

nmo_ref_graph_t *nmo_document_get_ref_graph(nmo_document_t *document) {
    return nmo_document_internal_ref_graph(document);
}

nmo_ref_graph_t *nmo_document_internal_ref_graph(nmo_document_t *document) {
    if (document == NULL) return NULL;
    if (document->active_edit && document->active_edit->ref_graph_dirty) {
        nmo_document_internal_invalidate_ref_graph(document);
    }
    if (document->cached_ref_graph != NULL) {
        return document->cached_ref_graph;
    }

    /* Lazy build: need repository + type registry */
    if (document->repository == NULL || document->context == NULL) {
        return NULL;
    }
    const nmo_type_runtime_t *type_rt = nmo_context_get_type_runtime(document->context);
    if (type_rt == NULL || type_rt->types == NULL) {
        return NULL;
    }

    /* Create dedicated arena if needed */
    if (document->ref_graph_arena == NULL) {
        document->ref_graph_arena = nmo_arena_create(&document->allocator, REF_GRAPH_ARENA_SIZE);
        if (document->ref_graph_arena == NULL) {
            return NULL;
        }
    }

    document->cached_ref_graph = nmo_ref_graph_create(
        document->repository, type_rt->types, document->ref_graph_arena);
    if (document->cached_ref_graph == NULL) {
        nmo_arena_reset(document->ref_graph_arena);
    } else if (document->active_edit) {
        document->active_edit->built_ref_graph = true;
    }
    return document->cached_ref_graph;
}

void nmo_document_internal_invalidate_ref_graph(nmo_document_t *document) {
    if (document == NULL) return;
    if (document->active_edit) {
        document->active_edit->ref_graph_dirty = false;
        document->active_edit->built_ref_graph = false;
    }
    if (document->cached_ref_graph != NULL) {
        nmo_ref_graph_destroy(document->cached_ref_graph);
        document->cached_ref_graph = NULL;
    }
    /* Reset arena rather than destroy - avoids alloc/free churn and pointer
     * reuse issues.  The arena is destroyed in nmo_document_release(). */
    if (document->ref_graph_arena != NULL) {
        nmo_arena_reset(document->ref_graph_arena);
    }
}

nmo_chunk_pool_t *nmo_document_internal_chunk_pool(const nmo_document_t *document) {
    return document ? document->chunk_pool : NULL;
}

uint32_t nmo_id_sanitize(uint32_t raw_id) {
    return raw_id & ~NMO_OBJECT_REFERENCE_FLAG;
}

nmo_shadow_storage_t *nmo_document_internal_shadow_storage(const nmo_document_t *document) {
    return document ? document->shadow_storage : NULL;
}

nmo_chunk_pool_t *nmo_document_internal_ensure_chunk_pool(
    nmo_document_t *document,
    size_t initial_capacity_hint
) {
    if (document == NULL || document->arena == NULL) {
        return NULL;
    }

    if (document->chunk_pool != NULL) {
        return document->chunk_pool;
    }

    size_t capacity = initial_capacity_hint > 0 ? initial_capacity_hint : DEFAULT_CHUNK_POOL_CAPACITY;
    document->chunk_pool = nmo_chunk_pool_create(capacity, document->arena);
    document->chunk_pool_capacity = (document->chunk_pool != NULL) ? capacity : 0;
    return document->chunk_pool;
}

/**
 * Get consolidated file state
 */
const nmo_file_state_t *nmo_document_get_file_state(const nmo_document_t *document) {
    if (document == NULL) {
        return NULL;
    }
    return &document->file_state;
}

nmo_file_info_t nmo_document_get_file_info(const nmo_document_t *document) {
    if (document) {
        return document->file_state.info;
    }
    nmo_file_info_t empty;
    memset(&empty, 0, sizeof(empty));
    return empty;
}

nmo_status_t nmo_document_internal_set_file_info(nmo_document_t *document, const nmo_file_info_t *info) {
    if (document == NULL || info == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    document->file_state.info = *info;
    return NMO_OK;
}

/**
 * Set manager data
 */
void nmo_document_internal_set_manager_data(nmo_document_t *document, nmo_manager_data_t *data, uint32_t count) {
    if (document != NULL) {
        document->file_state.manager_data = data;
        document->file_state.manager_data_count = count;
    }
}

nmo_status_t nmo_document_internal_set_plugin_dependencies(
    nmo_document_t *document,
    nmo_plugin_dep_t *deps,
    uint32_t count
) {
    if (document == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (count > 0 && deps == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_status_t result = nmo_document_internal_build_plugin_diagnostics(
        document, deps, count, NULL, NULL);
    if (result != NMO_OK) {
        return result;
    }

    document->file_state.plugin_deps = count > 0 ? deps : NULL;
    document->file_state.plugin_dep_count = count;
    return NMO_OK;
}

static nmo_status_t nmo_document_internal_copy_owner_ids(
    nmo_document_t *document,
    nmo_included_file_t *entry,
    const nmo_object_id_t *owner_ids,
    uint32_t owner_count
) {
    if (entry == NULL || document == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (owner_ids == NULL || owner_count == 0) {
        nmo_arena_array_clear(&entry->owner_ids);
        return NMO_OK;
    }

    nmo_arena_array_clear(&entry->owner_ids);
    if (nmo_arena_array_append_array(&entry->owner_ids, owner_ids, owner_count) != NMO_OK) {
        return NMO_ERR_NOMEM;
    }
    return NMO_OK;
}

static nmo_status_t nmo_document_internal_store_included_file(
    nmo_document_t *document,
    const char *name,
    const void *data,
    uint32_t size,
    int copy_payload,
    const nmo_included_file_metadata_t *meta
) {
    uint32_t meta_attrs = (meta != NULL) ? meta->attributes : 0u;
    const int metadata_only = (meta_attrs & NMO_INCLUDED_FILE_ATTR_METADATA_ONLY) != 0;

    if (document == NULL || name == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (size > 0 && data == NULL && !metadata_only) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_included_file_t *entry = NULL;
    if (nmo_arena_array_extend(&document->included_files, 1, (void **)&entry) != NMO_OK || entry == NULL) {
        return NMO_ERR_NOMEM;
    }

    memset(entry, 0, sizeof(*entry));
    if (nmo_arena_array_init(&entry->owner_ids, sizeof(nmo_object_id_t), 0, document->arena) != NMO_OK) {
        (void)nmo_arena_array_pop(&document->included_files, NULL);
        return NMO_ERR_NOMEM;
    }

    size_t name_len = strlen(name);
    char *name_copy = (char *) nmo_arena_alloc(document->arena, name_len + 1, 1);
    if (name_copy == NULL) {
        (void)nmo_arena_array_pop(&document->included_files, NULL);
        return NMO_ERR_NOMEM;
    }
    memcpy(name_copy, name, name_len + 1);

    const void *payload_src = data;
    void *payload = NULL;
    if (size > 0 && !metadata_only && payload_src != NULL) {
        if (copy_payload) {
            payload = nmo_arena_alloc(document->arena, size, 1);
            if (payload == NULL) {
                (void)nmo_arena_array_pop(&document->included_files, NULL);
                return NMO_ERR_NOMEM;
            }
            memcpy(payload, payload_src, size);
        } else {
            payload = (void *) payload_src;
        }
    }

    entry->name = name_copy;
    entry->data = payload;
    entry->size = size;
    uint32_t entry_attributes = copy_payload ? 0u : NMO_INCLUDED_FILE_ATTR_BORROWED;
    if (meta_attrs != 0u) {
        entry_attributes |= meta_attrs;
    }
    entry->attributes = entry_attributes;

    if (meta != NULL) {
        nmo_status_t owner_result = nmo_document_internal_copy_owner_ids(
            document,
            entry,
            meta->owner_ids,
            meta->owner_count);
        if (owner_result != NMO_OK) {
            (void)nmo_arena_array_pop(&document->included_files, NULL);
            return owner_result;
        }
    }

    return NMO_OK;
}

nmo_status_t nmo_document_internal_add_included_file(
    nmo_document_t *document,
    const char *name,
    const void *data,
    uint32_t size
) {
    return nmo_document_internal_store_included_file(document, name, data, size, 1, NULL);
}

nmo_status_t nmo_document_internal_add_included_file_ex(
    nmo_document_t *document,
    const char *name,
    const void *data,
    uint32_t size,
    const nmo_included_file_metadata_t *meta
) {
    return nmo_document_internal_store_included_file(document, name, data, size, 1, meta);
}

nmo_status_t nmo_document_internal_add_included_file_borrowed(
    nmo_document_t *document,
    const char *name,
    const void *data,
    uint32_t size
) {
    return nmo_document_internal_store_included_file(document, name, data, size, 0, NULL);
}

nmo_status_t nmo_document_internal_add_included_file_borrowed_ex(
    nmo_document_t *document,
    const char *name,
    const void *data,
    uint32_t size,
    const nmo_included_file_metadata_t *meta
) {
    return nmo_document_internal_store_included_file(document, name, data, size, 0, meta);
}

nmo_status_t nmo_document_internal_set_included_file_owners(
    nmo_document_t *document,
    uint32_t index,
    const nmo_object_id_t *owner_ids,
    uint32_t owner_count
) {
    if (document == NULL || index >= document->included_files.count) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_included_file_t *entry = (nmo_included_file_t *)nmo_arena_array_get(&document->included_files, index);
    if (entry == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (owner_ids == NULL || owner_count == 0) {
        nmo_arena_array_clear(&entry->owner_ids);
        return NMO_OK;
    }

    return nmo_document_internal_copy_owner_ids(document, entry, owner_ids, owner_count);
}

nmo_included_file_t *nmo_document_get_included_files(
    const nmo_document_t *document,
    uint32_t *out_count
) {
    if (document == NULL) {
        if (out_count != NULL) {
            *out_count = 0;
        }
        return NULL;
    }

    if (out_count != NULL) {
        *out_count = (uint32_t) document->included_files.count;
    }

    return (nmo_included_file_t *) document->included_files.data;
}

nmo_status_t nmo_document_internal_replace_included_file(
    nmo_document_t *document,
    uint32_t index,
    const void *new_data,
    uint32_t new_size
) {
    if (document == NULL || index >= document->included_files.count) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (new_size > 0 && new_data == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_included_file_t *entry = (nmo_included_file_t *)nmo_arena_array_get(
        &document->included_files, index);
    if (entry == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    /* Arena-allocate new payload (old data leaks into arena, freed on destroy) */
    void *payload = NULL;
    if (new_size > 0) {
        payload = nmo_arena_alloc(document->arena, new_size, 1);
        if (payload == NULL) {
            return NMO_ERR_NOMEM;
        }
        memcpy(payload, new_data, new_size);
    }

    entry->data = payload;
    entry->size = new_size;
    /* Clear BORROWED flag so save pipeline serializes individually */
    entry->attributes &= ~NMO_INCLUDED_FILE_ATTR_BORROWED;
    return NMO_OK;
}

nmo_status_t nmo_document_internal_remove_included_file(
    nmo_document_t *document,
    uint32_t index
) {
    if (document == NULL || index >= document->included_files.count) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_status_t rc = nmo_arena_array_remove(&document->included_files, index, NULL);
    if (rc != NMO_OK) {
        return rc;
    }

    /* Invalidate shadow blob -- it still contains the removed file's data.
     * Without this, the save pipeline's all_borrowed check would pass
     * and write the stale shadow blob verbatim. */
    if (document->shadow_storage != NULL) {
        nmo_shadow_capture_included_files(document->shadow_storage, NULL, 0);
    }

    return NMO_OK;
}

struct nmo_document_file_state_snapshot {
    nmo_file_info_t info;
    uint32_t count;
    nmo_included_file_t *entries;
    nmo_object_id_t **owner_ids;
    uint32_t *owner_counts;
    void *shadow;
    size_t shadow_size;
};

void nmo_document_internal_file_state_snapshot_free(nmo_document_file_state_snapshot_t *snapshot)
{
    if (snapshot == NULL) {
        return;
    }
    for (uint32_t i = 0; snapshot->owner_ids != NULL && i < snapshot->count; ++i) {
        free(snapshot->owner_ids[i]);
    }
    free(snapshot->owner_ids);
    free(snapshot->owner_counts);
    free(snapshot->entries);
    free(snapshot->shadow);
    free(snapshot);
}

nmo_document_file_state_snapshot_t *nmo_document_internal_snapshot_file_state(const nmo_document_t *document)
{
    if (document == NULL) {
        return NULL;
    }
    nmo_document_file_state_snapshot_t *snapshot =
        (nmo_document_file_state_snapshot_t *)calloc(1, sizeof(*snapshot));
    if (snapshot == NULL) {
        return NULL;
    }
    snapshot->info = document->file_state.info;
    snapshot->count = (uint32_t)document->included_files.count;
    if (snapshot->count > 0) {
        snapshot->entries = (nmo_included_file_t *)calloc(snapshot->count, sizeof(*snapshot->entries));
        snapshot->owner_ids = (nmo_object_id_t **)calloc(snapshot->count, sizeof(*snapshot->owner_ids));
        snapshot->owner_counts = (uint32_t *)calloc(snapshot->count, sizeof(*snapshot->owner_counts));
        if (snapshot->entries == NULL || snapshot->owner_ids == NULL || snapshot->owner_counts == NULL) {
            nmo_document_internal_file_state_snapshot_free(snapshot);
            return NULL;
        }
        memcpy(snapshot->entries, document->included_files.data,
               snapshot->count * sizeof(*snapshot->entries));
    }
    for (uint32_t i = 0; i < snapshot->count; ++i) {
        const nmo_arena_array_t *owners = &snapshot->entries[i].owner_ids;
        if (owners->count == 0) {
            continue;
        }
        snapshot->owner_ids[i] = (nmo_object_id_t *)malloc(owners->count * sizeof(nmo_object_id_t));
        if (snapshot->owner_ids[i] == NULL) {
            nmo_document_internal_file_state_snapshot_free(snapshot);
            return NULL;
        }
        memcpy(snapshot->owner_ids[i], owners->data, owners->count * sizeof(nmo_object_id_t));
        snapshot->owner_counts[i] = (uint32_t)owners->count;
    }
    size_t shadow_size = 0;
    const void *shadow = nmo_shadow_get_included_files(document->shadow_storage, &shadow_size);
    if (shadow != NULL && shadow_size > 0) {
        snapshot->shadow = malloc(shadow_size);
        if (snapshot->shadow == NULL) {
            nmo_document_internal_file_state_snapshot_free(snapshot);
            return NULL;
        }
        memcpy(snapshot->shadow, shadow, shadow_size);
        snapshot->shadow_size = shadow_size;
    }
    return snapshot;
}

nmo_status_t nmo_document_internal_restore_file_state(
    nmo_document_t *document,
    const nmo_document_file_state_snapshot_t *snapshot)
{
    if (document == NULL || snapshot == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    document->file_state.info = snapshot->info;
    nmo_arena_array_clear(&document->included_files);
    for (uint32_t i = 0; i < snapshot->count; ++i) {
        nmo_included_file_t *entry = NULL;
        if (nmo_arena_array_extend(&document->included_files, 1, (void **)&entry) != NMO_OK || entry == NULL) {
            return NMO_ERR_NOMEM;
        }
        *entry = snapshot->entries[i];
        if (nmo_arena_array_init(&entry->owner_ids, sizeof(nmo_object_id_t), 0, document->arena) != NMO_OK) {
            return NMO_ERR_NOMEM;
        }
        if (snapshot->owner_counts[i] > 0 &&
            nmo_arena_array_append_array(&entry->owner_ids, snapshot->owner_ids[i],
                                         snapshot->owner_counts[i]) != NMO_OK) {
            return NMO_ERR_NOMEM;
        }
    }
    if (document->shadow_storage != NULL) {
        return nmo_shadow_capture_included_files(document->shadow_storage, snapshot->shadow,
                                                 snapshot->shadow_size);
    }
    return NMO_OK;
}

/**
 * Get all objects from document
 */
nmo_status_t nmo_document_internal_get_objects(
    nmo_document_t *document,
    nmo_object_t ***out_objects,
    size_t *out_count
) {
    if (document == NULL || out_objects == NULL || out_count == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_object_repository_t *repo = document->repository;
    if (repo == NULL) {
        *out_objects = NULL;
        *out_count = 0;
        return NMO_OK;
    }

    return nmo_object_repository_get_all_checked(repo, out_objects, out_count);
}

/**
 * Set object index
 */
void nmo_document_internal_set_object_index(nmo_document_t *document, nmo_object_index_t *index) {
    if (document != NULL) {
        if (document->object_index != NULL && document->object_index != index) {
            nmo_object_index_destroy(document->object_index);
        }
        document->object_index = index;
        nmo_object_repository_set_index(document->repository, index);
    }
}

/**
 * Get object index
 */
nmo_object_index_t *nmo_document_internal_object_index(const nmo_document_t *document) {
    return (document != NULL) ? document->object_index : NULL;
}

/* Only the first rebuild after a rename needs a journal entry. On rollback,
 * discard later name tables and resume slot-by-slot undo at this swap. */
static nmo_status_t rollback_indexes(nmo_document_edit_t *edit, void *payload)
{
    nmo_index_tables_t *saved = payload;
    nmo_index_finish_rebuild(edit->document->object_index, *saved, false);
    *saved = (nmo_index_tables_t){0};
    edit->renamed_since_rebuild = true;
    edit->saved_indexes = false;
    return NMO_OK;
}

static nmo_status_t cleanup_indexes(nmo_document_edit_t *edit, void *payload)
{
    nmo_index_finish_rebuild(edit->document->object_index, *(nmo_index_tables_t *)payload, true);
    return NMO_OK;
}

static nmo_status_t rebuild_edit_indexes(nmo_document_edit_t *edit, uint32_t flags)
{
    nmo_object_index_t *index = edit->document->object_index;
    if (edit->saved_indexes) {
        /* Keep the current view usable even if a validation runs out of memory. */
        nmo_index_tables_t previous = nmo_index_detach_tables(index);
        nmo_status_t result = nmo_object_index_rebuild(index, flags | previous.flags);
        nmo_index_finish_rebuild(index, previous, result == NMO_OK);
        if (result == NMO_OK) edit->renamed_since_rebuild = false;
        return result;
    }
    nmo_document_edit_journal_t *journal = &edit->journal;
    nmo_document_edit_journal_checkpoint_t checkpoint = nmo_document_edit_journal_checkpoint(journal);
    nmo_index_tables_t *saved = nmo_document_edit_journal_alloc(
        journal, sizeof(*saved), _Alignof(nmo_index_tables_t));
    if (!saved) return NMO_ERR_NOMEM;
    *saved = (nmo_index_tables_t){0};
    NMO_RETURN_IF_ERROR(nmo_document_edit_journal_push_rollback_cleanup(
        journal, edit, rollback_indexes, cleanup_indexes, saved));
    *saved = nmo_index_detach_tables(index);
    nmo_status_t result = nmo_object_index_rebuild(index, flags | saved->flags);
    if (result != NMO_OK) {
        nmo_document_edit_journal_abort(journal, edit, checkpoint);
        return result;
    }
    edit->renamed_since_rebuild = false;
    edit->saved_indexes = true;
    return NMO_OK;
}

/**
 * Rebuild object indexes
 */
nmo_status_t nmo_document_internal_rebuild_indexes(nmo_document_t *document, uint32_t flags) {
    if (document == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    
    if (document->object_index == NULL) {
        /* Create index if it doesn't exist */
        document->object_index = nmo_object_index_create(document->repository, document->arena, &document->allocator);
        if (document->object_index == NULL) {
            return NMO_ERR_NOMEM;
        }
        nmo_object_repository_set_index(document->repository, document->object_index);
    }

    if (flags == 0) {
        flags = nmo_object_index_get_active_flags(document->object_index);
        if (flags == 0) {
            flags = NMO_INDEX_BUILD_ALL;
        }
    }
    
    /* Rebuild object index */
    nmo_document_edit_t *edit = document->active_edit;
    nmo_status_t result = edit && (edit->renamed_since_rebuild || edit->saved_indexes) &&
        (flags & NMO_INDEX_BUILD_NAME)
        ? rebuild_edit_indexes(edit, flags)
        : nmo_object_index_rebuild(document->object_index, flags);
    if (result != NMO_OK) {
        return result;
    }

    if (document->object_query_index != NULL) {
        nmo_object_query_index_invalidate(
            document->object_query_index,
            NMO_OBJECT_QUERY_INDEX_ALL);
    }
    return NMO_OK;
}

nmo_status_t nmo_document_internal_get_object_index_stats(
    const nmo_document_t *document,
    nmo_index_stats_t *stats
) {
    if (document == NULL || stats == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (document->object_index == NULL) {
        memset(stats, 0, sizeof(*stats));
        return NMO_ERR_NOT_FOUND;
    }

    return nmo_object_index_get_stats(document->object_index, stats);
}

void nmo_document_internal_invalidate_object_query(
    nmo_document_t *document,
    uint32_t flags)
{
    if (document == NULL || document->object_query_index == NULL) {
        return;
    }
    nmo_object_query_index_invalidate(document->object_query_index, flags);
}

nmo_status_t nmo_document_get_runtime_load_stats(
    const nmo_document_t *document,
    nmo_runtime_load_stats_t *out_stats
) {
    if (document == NULL || out_stats == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (!document->finish_stats_valid) {
        memset(out_stats, 0, sizeof(*out_stats));
        return NMO_ERR_NOT_FOUND;
    }

    *out_stats = document->finish_stats;
    if (!document->finish_references_counted) {
        /* A load counts references only when it is strict; count them now,
         * in the objects as they are. */
        return nmo_document_internal_count_references(document, out_stats);
    }
    return NMO_OK;
}

void nmo_document_internal_set_load_stats(
    nmo_document_t *document,
    const nmo_runtime_load_stats_t *stats,
    int references_counted
) {
    if (document == NULL || stats == NULL) {
        return;
    }

    document->finish_stats = *stats;
    document->finish_stats_valid = 1;
    document->finish_references_counted = references_counted ? 1 : 0;
}

void nmo_document_internal_set_runtime_load_stats(
    nmo_document_t *document,
    const nmo_runtime_load_stats_t *stats
) {
    nmo_document_internal_set_load_stats(document, stats, 1);
}

void nmo_document_internal_set_plugin_diagnostics(
    nmo_document_t *document,
    const nmo_plugin_dependency_status_t *entries,
    size_t entry_count,
    size_t missing_count,
    size_t outdated_count,
    int plugin_manager_available
) {
    if (document == NULL) {
        return;
    }

    document->plugin_diag.entries = entries;
    document->plugin_diag.entry_count = entry_count;
    document->plugin_diag.missing_count = missing_count;
    document->plugin_diag.outdated_count = outdated_count;
    document->plugin_diag.extension_registry_available = plugin_manager_available ? 1 : 0;
    document->plugin_diag_valid = 1;
}

static bool nmo_document_internal_plugin_category_matches(
    nmo_plugin_category_t required,
    nmo_plugin_category_t registered)
{
    return required == NMO_PLUGIN_CUSTOM_DLL || required == registered;
}

const nmo_plugin_diagnostics_t *nmo_document_get_plugin_diagnostics(
    const nmo_document_t *document
) {
    if (document == NULL || !document->plugin_diag_valid) {
        return NULL;
    }

    return &document->plugin_diag;
}

static nmo_status_t nmo_document_internal_build_plugin_diagnostics(
    nmo_document_t *document,
    const nmo_plugin_dep_t *deps,
    size_t dep_count,
    size_t *out_missing,
    size_t *out_outdated
) {
    if (document == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (dep_count > 0 && deps == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_arena_t *arena = nmo_document_internal_arena(document);
    nmo_context_t *ctx = nmo_document_get_context(document);
    nmo_extension_registry_t *ext_registry = ctx != NULL
        ? nmo_context_get_extension_registry(ctx)
        : NULL;
    nmo_behavior_registry_t *bb_registry = ctx != NULL
        ? nmo_context_get_bb_registry(ctx)
        : NULL;

    size_t missing = 0;
    size_t outdated = 0;
    size_t entry_count = 0;
    for (size_t i = 0; i < dep_count; i++) {
        if (!nmo_guid_is_null(deps[i].guid)) {
            entry_count++;
        }
    }

    size_t entries_size = 0;
    nmo_plugin_dependency_status_t *entries = NULL;
    if (entry_count > 0) {
        if (!nmo_safe_mul_size(
                entry_count, sizeof(*entries), &entries_size)) {
            return NMO_ERR_NOMEM;
        }
        entries = nmo_alloc(
            &document->allocator,
            entries_size,
            alignof(nmo_plugin_dependency_status_t));
        if (entries == NULL) {
            return NMO_ERR_NOMEM;
        }
        memset(entries, 0, entries_size);
    }

    size_t entry_index = 0;
    for (size_t i = 0; i < dep_count; i++) {
        const nmo_plugin_dep_t *dep = &deps[i];
        if (nmo_guid_is_null(dep->guid)) {
            continue;
        }

        nmo_plugin_dependency_status_t *entry = &entries[entry_index++];

        entry->guid = dep->guid;
        entry->category = (nmo_plugin_category_t) dep->category;
        entry->required_version = dep->version;

        const nmo_extension_plugin_info_t *registered = ext_registry
            ? nmo_extension_registry_find(ext_registry, dep->guid)
            : NULL;
        const nmo_behavior_proto_t *bb_proto = bb_registry
            ? nmo_behavior_registry_find(bb_registry, dep->guid)
            : NULL;
        bool registered_matches =
            registered != NULL &&
            nmo_document_internal_plugin_category_matches(
                (nmo_plugin_category_t)dep->category,
                registered->category);
        bool behavior_matches =
            bb_proto != NULL &&
            nmo_document_internal_plugin_category_matches(
                (nmo_plugin_category_t)dep->category,
                NMO_PLUGIN_BEHAVIOR_DLL);

        if (!registered_matches && !behavior_matches) {
            missing++;
            entry->status_flags |= NMO_PLUGIN_DEP_STATUS_MISSING;
            if (ext_registry == NULL) {
                entry->status_flags |= NMO_PLUGIN_DEP_STATUS_MANAGER_UNAVAILABLE;
            }
            continue;
        }

        entry->resolved_version = registered_matches
            ? registered->version
            : bb_proto->version;
        if (registered_matches && registered->name != NULL) {
            entry->resolved_name = registered->name;
        } else if (behavior_matches && bb_proto->name != NULL) {
            entry->resolved_name = bb_proto->name;
        }

        uint32_t resolved_version = registered_matches
            ? registered->version
            : bb_proto->version;
        if (resolved_version < dep->version) {
            outdated++;
            entry->status_flags |= NMO_PLUGIN_DEP_STATUS_VERSION_TOO_OLD;
        }
    }

    nmo_status_t reserve_result = nmo_arena_array_reserve(
        &document->plugin_diag_entries, entry_count);
    if (reserve_result != NMO_OK) {
        nmo_free(&document->allocator, entries);
        return reserve_result;
    }

    for (size_t i = 0; i < entry_count; i++) {
        if (entries[i].resolved_name != NULL) {
            const char *stored_name = nmo_arena_strdup(
                arena, entries[i].resolved_name);
            if (stored_name == NULL) {
                nmo_free(&document->allocator, entries);
                return NMO_ERR_NOMEM;
            }
            entries[i].resolved_name = stored_name;
        }
    }

    if (entry_count > 0) {
        memcpy(document->plugin_diag_entries.data, entries, entries_size);
    }
    document->plugin_diag_entries.count = entry_count;
    nmo_free(&document->allocator, entries);

    const nmo_plugin_dependency_status_t *published_entries =
        entry_count > 0
            ? (const nmo_plugin_dependency_status_t *)
                  document->plugin_diag_entries.data
            : NULL;
    nmo_document_internal_set_plugin_diagnostics(
        document,
        published_entries,
        entry_count,
        missing,
        outdated,
        ext_registry != NULL ? 1 : 0);

    if (out_missing != NULL) {
        *out_missing = missing;
    }
    if (out_outdated != NULL) {
        *out_outdated = outdated;
    }

    return NMO_OK;
}

nmo_status_t nmo_document_internal_refresh_plugin_diagnostics(nmo_document_t *document) {
    if (document == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    return nmo_document_internal_build_plugin_diagnostics(
        document,
        document->file_state.plugin_deps,
        document->file_state.plugin_dep_count,
        NULL,
        NULL);
}

/**
 * Get file header from document
 */
const nmo_header_t *nmo_document_get_header(const nmo_document_t *document) {
    if (document == NULL) {
        return NULL;
    }

    /* Return stored file header (opaque pointer, caller knows the type) */
    return (const nmo_header_t *)document->file_header;
}

/**
 * Set file header (internal use by parser)
 */
nmo_status_t nmo_document_internal_set_file_header(
    nmo_document_t *document,
    const void *header,
    size_t header_size) {
    if (document == NULL || header == NULL || document->arena == NULL || header_size == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    
    /* Allocate header in document arena */
    void *stored_header = nmo_arena_alloc(
        document->arena,
        header_size,
        NMO_MAX_ALIGN
    );
    
    if (stored_header == NULL) {
        return NMO_ERR_NOMEM;
    }

    /* Publish only after the complete header has been copied. */
    memcpy(stored_header, header, header_size);
    document->file_header = stored_header;
    document->file_header_size = header_size;
    return NMO_OK;
}

nmo_reference_resolver_t *nmo_document_internal_reference_resolver(
    const nmo_document_t *document
) {
    return (document != NULL) ? document->reference_resolver : NULL;
}

nmo_reference_resolver_t *nmo_document_internal_ensure_reference_resolver(
    nmo_document_t *document
) {
    if (document == NULL) {
        return NULL;
    }

    if (document->reference_resolver != NULL) {
        return document->reference_resolver;
    }

    if (document->repository == NULL || document->arena == NULL) {
        return NULL;
    }

    if (document->reference_resolver_arena == NULL) {
        document->reference_resolver_arena = nmo_arena_create(&document->allocator, 4096);
        if (document->reference_resolver_arena == NULL) {
            return NULL;
        }
    }

    nmo_reference_resolver_t *resolver = nmo_reference_resolver_create(
        document->repository,
        document->reference_resolver_arena
    );

    if (resolver != NULL) {
        document->reference_resolver = resolver;
    }

    return resolver;
}

void nmo_document_internal_reset_reference_resolver(nmo_document_t *document) {
    if (document != NULL) {
        if (document->reference_resolver != NULL) {
            nmo_reference_resolver_destroy(document->reference_resolver);
            document->reference_resolver = NULL;
        }
        if (document->reference_resolver_arena != NULL) {
            nmo_arena_destroy(document->reference_resolver_arena);
            document->reference_resolver_arena = NULL;
        }
    }
}

void nmo_document_internal_set_runtime_ops(nmo_document_t *document,
                                 const nmo_runtime_ops_t *ops) {
    if (document && ops) document->runtime_ops = *ops;
}

const nmo_runtime_ops_t *nmo_document_internal_runtime_ops(
    const nmo_document_t *document) {
    return document ? &document->runtime_ops : NULL;
}

void nmo_document_internal_set_partial_load(nmo_document_t *document, int partial) {
    if (document != NULL) {
        document->partial_load = partial ? 1 : 0;
    }
}

void nmo_document_internal_set_chunks_discarded(nmo_document_t *document) {
    if (document != NULL) {
        document->chunks_discarded = 1;
    }
}

int nmo_document_has_source_chunks(const nmo_document_t *document) {
    return document != NULL && !document->chunks_discarded;
}

void nmo_document_internal_set_deferred_object_states(nmo_document_t *document, int deferred) {
    if (document != NULL) {
        document->deferred_object_states = deferred ? 1 : 0;
    }
}

int nmo_document_has_materialized_load_state(const nmo_document_t *document) {
    if (document == NULL) {
        return 0;
    }
    if (document->partial_load) {
        return 1;
    }
    if (document->file_header != NULL || document->file_header_size != 0) {
        return 1;
    }
    if (document->file_state.info.file_version != 0 ||
        document->file_state.info.file_version2 != 0 ||
        document->file_state.info.ck_version != 0 ||
        document->file_state.info.product_version != 0 ||
        document->file_state.info.product_build != 0 ||
        document->file_state.info.file_size != 0 ||
        document->file_state.info.object_count != 0 ||
        document->file_state.info.manager_count != 0 ||
        document->file_state.info.write_mode != 0) {
        return 1;
    }
    if (document->file_state.manager_data != NULL ||
        document->file_state.manager_data_count != 0 ||
        document->file_state.plugin_deps != NULL ||
        document->file_state.plugin_dep_count != 0) {
        return 1;
    }
    if (document->repository != NULL &&
        nmo_object_repository_get_count(document->repository) > 0) {
        return 1;
    }
    if (document->included_files.count > 0 ||
        document->finish_stats_valid ||
        document->plugin_diag_valid ||
        document->chunk_pool != NULL ||
        (document->shadow_storage != NULL &&
         nmo_shadow_has_included_files(document->shadow_storage))) {
        return 1;
    }
    return 0;
}

int nmo_document_is_partial_load(const nmo_document_t *document) {
    return (document != NULL) ? document->partial_load : 0;
}

void nmo_document_internal_invalidate_behavior_index(nmo_document_t *document) {
    if (document != NULL) {
        document->behavior_accel_dirty = 1;
        document->behavior_interface_dirty = 1;
        document->behavior_accel_built = 0;
        document->behavior_interface_parse_attempted = 0;
        memset(&document->behavior_interface_parse_stats, 0,
               sizeof(document->behavior_interface_parse_stats));
    }
}

nmo_status_t nmo_document_internal_apply_edit_flags(nmo_document_t *document, uint32_t flags)
{
    if (document == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if ((flags & ~NMO_DOCUMENT_EDIT_KNOWN_FLAGS) != 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (nmo_document_is_partial_load(document)) {
        return NMO_ERR_INVALID_STATE;
    }
    if ((flags & NMO_DOCUMENT_EDIT_BEHAVIOR_GRAPH) != 0u) {
        nmo_document_internal_invalidate_behavior_index(document);
        nmo_document_internal_invalidate_ref_graph(document);
    } else if ((flags & NMO_DOCUMENT_EDIT_REFERENCES) != 0u) {
        nmo_document_internal_invalidate_ref_graph(document);
    }
    if ((flags & NMO_DOCUMENT_EDIT_NAMES) != 0u) {
        nmo_document_internal_invalidate_object_query(document, NMO_OBJECT_QUERY_INDEX_NAMES);
        return nmo_document_internal_rebuild_indexes(document, NMO_INDEX_BUILD_ALL);
    }
    if ((flags & NMO_DOCUMENT_EDIT_BEHAVIOR_GRAPH) != 0u) {
        nmo_document_internal_invalidate_object_query(
            document,
            NMO_OBJECT_QUERY_INDEX_MEMBERSHIP);
    }
    if ((flags & NMO_DOCUMENT_EDIT_RESOURCES) != 0u) {
        /* Resource edits affect save output. No resource-derived query cache exists yet. */
    }
    return NMO_OK;
}
