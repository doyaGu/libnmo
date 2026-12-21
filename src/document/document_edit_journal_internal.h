/**
 * @file document_edit_journal_internal.h
 * @brief Private journal Interface for document edit transactions.
 */

#ifndef NMO_RUNTIME_DOCUMENT_EDIT_JOURNAL_INTERNAL_H
#define NMO_RUNTIME_DOCUMENT_EDIT_JOURNAL_INTERNAL_H

#include "core/nmo_arena.h"
#include "document/nmo_document_edit.h"

#include <stdbool.h>
#include <stddef.h>

typedef nmo_status_t (*nmo_document_edit_action_fn)(
    nmo_document_edit_t *edit,
    void *payload);

typedef enum nmo_document_edit_action_phase {
    NMO_DOCUMENT_EDIT_ACTION_ROLLBACK = 0,
    NMO_DOCUMENT_EDIT_ACTION_CLEANUP
} nmo_document_edit_action_phase_t;

typedef struct nmo_document_edit_action {
    nmo_document_edit_action_fn fn;
    void *payload;
} nmo_document_edit_action_t;

typedef struct nmo_document_edit_action_list {
    nmo_document_edit_action_t *items;
    size_t count;
    size_t capacity;
} nmo_document_edit_action_list_t;

/* References redirected when the edit commits (nmo_object_edit_redirect). */
typedef struct nmo_document_edit_redirect {
    const nmo_object_id_t *from;
    const nmo_object_id_t *to;
    size_t count;
    struct nmo_document_edit_redirect *next;
} nmo_document_edit_redirect_t;

typedef struct nmo_document_edit_journal {
    nmo_arena_t *arena;
    nmo_document_edit_action_list_t rollback;
    nmo_document_edit_redirect_t *redirect_head;
    nmo_document_edit_redirect_t *redirect_tail;
    struct nmo_runtime_request *delete_head;
    struct nmo_runtime_request *delete_tail;
    nmo_document_edit_action_list_t cleanup;
} nmo_document_edit_journal_t;

typedef struct nmo_document_edit_journal_checkpoint {
    size_t rollback_count;
    nmo_document_edit_redirect_t *redirect_tail;
    struct nmo_runtime_request *delete_tail;
    size_t cleanup_count;
    nmo_arena_mark_t arena_mark;
    bool arena_mark_active;
} nmo_document_edit_journal_checkpoint_t;

nmo_status_t nmo_document_edit_journal_init(
    nmo_document_edit_journal_t *journal);
void nmo_document_edit_journal_dispose(
    nmo_document_edit_journal_t *journal);
void *nmo_document_edit_journal_alloc(
    nmo_document_edit_journal_t *journal,
    size_t size,
    size_t align);

nmo_status_t nmo_document_edit_journal_push(
    nmo_document_edit_journal_t *journal,
    nmo_document_edit_action_phase_t phase,
    nmo_document_edit_action_fn fn,
    void *payload);
nmo_status_t nmo_document_edit_journal_push_rollback_cleanup(
    nmo_document_edit_journal_t *journal,
    nmo_document_edit_t *edit,
    nmo_document_edit_action_fn rollback_fn,
    nmo_document_edit_action_fn cleanup_fn,
    void *payload);

nmo_document_edit_journal_checkpoint_t nmo_document_edit_journal_checkpoint(
    const nmo_document_edit_journal_t *journal);
nmo_status_t nmo_document_edit_journal_mark_arena(
    nmo_document_edit_journal_t *journal,
    nmo_document_edit_journal_checkpoint_t *checkpoint);
nmo_status_t nmo_document_edit_journal_release_arena(
    nmo_document_edit_journal_t *journal,
    const nmo_document_edit_journal_checkpoint_t *checkpoint);
nmo_status_t nmo_document_edit_journal_rewind_arena(
    nmo_document_edit_journal_t *journal,
    const nmo_document_edit_journal_checkpoint_t *checkpoint);

void nmo_document_edit_journal_abort(
    nmo_document_edit_journal_t *journal,
    nmo_document_edit_t *edit,
    nmo_document_edit_journal_checkpoint_t checkpoint);
void nmo_document_edit_journal_rollback_all(
    nmo_document_edit_journal_t *journal,
    nmo_document_edit_t *edit);
void nmo_document_edit_journal_cleanup_all(
    nmo_document_edit_journal_t *journal,
    nmo_document_edit_t *edit);

nmo_status_t nmo_document_edit_journal_snapshot_bytes(
    nmo_document_edit_journal_t *journal,
    nmo_document_edit_t *edit,
    void *target,
    size_t size);

#endif /* NMO_RUNTIME_DOCUMENT_EDIT_JOURNAL_INTERNAL_H */
