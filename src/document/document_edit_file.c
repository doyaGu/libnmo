/**
 * @file document_edit_file.c
 * @brief File info and included-file edits.
 */

#include "document/nmo_document_edit.h"
#include "document_internal.h"
#include "document_edit_journal_internal.h"
#include "document_edit_internal.h"

static nmo_status_t rollback_file_state(nmo_document_edit_t *edit, void *payload)
{
    edit->file_state_saved = false;
    return nmo_document_internal_restore_file_state(
        edit->document,
        (const nmo_document_file_state_snapshot_t *)payload);
}

static nmo_status_t cleanup_file_state(nmo_document_edit_t *edit, void *payload)
{
    (void)edit;
    nmo_document_internal_file_state_snapshot_free((nmo_document_file_state_snapshot_t *)payload);
    return NMO_OK;
}

/* The document of an open edit, its file state saved for rollback once. */
static nmo_document_t *file_state_session(nmo_document_edit_t *edit, nmo_status_t *out_status)
{
    *out_status = NMO_ERR_INVALID_ARGUMENT;
    if (edit == NULL || edit->finished) {
        return NULL;
    }
    nmo_document_t *document = edit->document;
    if (document == NULL) {
        *out_status = NMO_ERR_INVALID_STATE;
        return NULL;
    }
    if (!edit->file_state_saved) {
        nmo_document_file_state_snapshot_t *snapshot = nmo_document_internal_snapshot_file_state(document);
        if (snapshot == NULL) {
            *out_status = NMO_ERR_NOMEM;
            return NULL;
        }
        nmo_status_t status = nmo_document_edit_journal_push_rollback_cleanup(
            &edit->journal, edit, rollback_file_state, cleanup_file_state, snapshot);
        if (status != NMO_OK) {
            *out_status = status;
            return NULL;
        }
        edit->file_state_saved = true;
    }
    *out_status = NMO_OK;
    return document;
}

nmo_status_t nmo_document_edit_set_file_info(
    nmo_document_edit_t *edit,
    const nmo_file_info_t *info)
{
    if (info == NULL) return NMO_ERR_INVALID_ARGUMENT;
    nmo_status_t status;
    nmo_document_t *document = file_state_session(edit, &status);
    return document != NULL ? nmo_document_internal_set_file_info(document, info) : status;
}

nmo_status_t nmo_document_edit_add_included_file(
    nmo_document_edit_t *edit,
    const char *name,
    const void *data,
    uint32_t size,
    const nmo_included_file_metadata_t *meta)
{
    if (name == NULL) return NMO_ERR_INVALID_ARGUMENT;
    nmo_status_t status;
    nmo_document_t *document = file_state_session(edit, &status);
    return document != NULL
        ? nmo_document_internal_add_included_file_ex(document, name, data, size, meta)
        : status;
}

nmo_status_t nmo_document_edit_set_included_file_owners(
    nmo_document_edit_t *edit,
    uint32_t index,
    const nmo_object_id_t *owner_ids,
    uint32_t owner_count)
{
    nmo_status_t status;
    nmo_document_t *document = file_state_session(edit, &status);
    return document != NULL
        ? nmo_document_internal_set_included_file_owners(document, index, owner_ids, owner_count)
        : status;
}

nmo_status_t nmo_document_edit_replace_included_file(
    nmo_document_edit_t *edit,
    uint32_t index,
    const void *data,
    uint32_t size)
{
    nmo_status_t status;
    nmo_document_t *document = file_state_session(edit, &status);
    return document != NULL
        ? nmo_document_internal_replace_included_file(document, index, data, size)
        : status;
}

nmo_status_t nmo_document_edit_remove_included_file(
    nmo_document_edit_t *edit,
    uint32_t index)
{
    nmo_status_t status;
    nmo_document_t *document = file_state_session(edit, &status);
    return document != NULL ? nmo_document_internal_remove_included_file(document, index) : status;
}
