/**
 * @file nmo_document_edit.h
 * @brief Journaled edit transactions on a document: the write path for tools
 *        and editors, which can roll back. An executor writes a document
 *        through nmo_document_live.h instead; the two exclude each other.
 */

#ifndef NMO_RUNTIME_DOCUMENT_EDIT_H
#define NMO_RUNTIME_DOCUMENT_EDIT_H

#include "nmo_types.h"
#include "core/nmo_error.h"
#include "object/nmo_edit_flags.h"
#include "document/nmo_document.h"
#include "format/nmo_file_state.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NMO_DOCUMENT_EDIT_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_DOCUMENT_EDIT_API_TIER NMO_API_TIER_STABLE_CONSUMER

typedef struct nmo_document_edit nmo_document_edit_t;

/** Open an edit transaction on the document; one at a time, never while it is live. */
NMO_API nmo_status_t nmo_document_edit_begin(
    nmo_document_t *document,
    const char *label,
    nmo_document_edit_t **out_edit);

NMO_API nmo_status_t nmo_document_edit_commit(nmo_document_edit_t *edit);
NMO_API void nmo_document_edit_rollback(nmo_document_edit_t *edit);
NMO_API void *nmo_document_edit_alloc(
    nmo_document_edit_t *edit,
    size_t size,
    size_t align);
NMO_API nmo_status_t nmo_document_edit_snapshot_bytes(
    nmo_document_edit_t *edit,
    void *target,
    size_t size);
NMO_API nmo_status_t nmo_document_edit_track_created_object(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id);
NMO_API nmo_status_t nmo_document_edit_snapshot_object_chunk(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id);
NMO_API void nmo_document_edit_mark(
    nmo_document_edit_t *edit,
    uint32_t flags);

/*
 * File state: the file info and the included files the document saves.
 * Rolling the edit back restores all of it as the edit found it.
 */
NMO_API nmo_status_t nmo_document_edit_set_file_info(
    nmo_document_edit_t *edit,
    const nmo_file_info_t *info);
/** Add a copy of `data` as an included file; `meta` (owners, attributes) may be NULL. */
NMO_API nmo_status_t nmo_document_edit_add_included_file(
    nmo_document_edit_t *edit,
    const char *name,
    const void *data,
    uint32_t size,
    const nmo_included_file_metadata_t *meta);
NMO_API nmo_status_t nmo_document_edit_set_included_file_owners(
    nmo_document_edit_t *edit,
    uint32_t index,
    const nmo_object_id_t *owner_ids,
    uint32_t owner_count);
NMO_API nmo_status_t nmo_document_edit_replace_included_file(
    nmo_document_edit_t *edit,
    uint32_t index,
    const void *data,
    uint32_t size);
NMO_API nmo_status_t nmo_document_edit_remove_included_file(
    nmo_document_edit_t *edit,
    uint32_t index);

/** Invalidate what an edit outside a transaction changed (NMO_DOCUMENT_EDIT_* flags). */
NMO_API nmo_status_t nmo_document_apply_edit_flags(
    nmo_document_t *document,
    uint32_t flags);

#ifdef __cplusplus
}
#endif

#endif /* NMO_RUNTIME_DOCUMENT_EDIT_H */
