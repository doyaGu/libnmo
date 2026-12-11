#ifndef NMO_OBJECT_RENAME_INTERNAL_H
#define NMO_OBJECT_RENAME_INTERNAL_H

#include "object/nmo_object_repository.h"
#include "object/nmo_object_index.h"
#include "core/nmo_hash_table.h"

/* Reverse in journal order. Keep storage that unlinking the old name would
 * normally release. Commit can destroy the object before cleanup runs. */
typedef struct nmo_name_change {
    nmo_object_t *object;
    nmo_allocator_t allocator;
    const char *old_name;
    size_t extra_slot;  /* SIZE_MAX for the primary object */
    nmo_object_t **extras;
    size_t extra_capacity;
    size_t index_slot;
    struct object_array *index_entry;
} nmo_name_change_t;

nmo_status_t nmo_repository_change_name(
    nmo_object_repository_t *repo, nmo_object_t *object, const char *name, nmo_name_change_t *change);
void nmo_repository_undo_name(nmo_object_repository_t *repo, nmo_name_change_t *change);
void nmo_repository_dispose_name(nmo_object_repository_t *repo, nmo_name_change_t *change);

void nmo_index_take_name(nmo_object_index_t *index, nmo_name_change_t *change);
void nmo_index_restore_name(nmo_object_index_t *index, nmo_name_change_t *change);
void nmo_index_dispose_name(nmo_object_index_t *index, nmo_name_change_t *change);

typedef struct nmo_index_tables {
    nmo_hash_table_t *classes;
    nmo_hash_table_t *names;
    nmo_hash_table_t *guids;
    uint32_t flags;
} nmo_index_tables_t;

nmo_index_tables_t nmo_index_detach_tables(nmo_object_index_t *index);
void nmo_index_finish_rebuild(
    nmo_object_index_t *index, nmo_index_tables_t saved, bool commit);

#endif
