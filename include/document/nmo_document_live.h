/**
 * @file nmo_document_live.h
 * @brief Executor access to a document: an interpreter such as nmo_engine
 *        changes the objects of a document it runs in place, without a journal.
 *
 * libnmo writes a document in exactly two ways. Tools and editors use journaled
 * edit transactions (nmo_document_edit_begin), which can roll back. An
 * executor holds the document live: it reads and writes object states in
 * place and makes, copies and discards objects, and any rollback is its own
 * (checkpoints of its runtime region). The two exclude each other.
 *
 * While a document is live its derived caches (behavior index, reference
 * graph) are stale: accessors that would build them fail instead of building
 * from half-changed states. They are rebuilt on demand after live_end.
 * Not part of the umbrella header.
 */

#ifndef NMO_DOCUMENT_LIVE_H
#define NMO_DOCUMENT_LIVE_H

#include "nmo_types.h"
#include "core/nmo_error.h"
#include "core/nmo_guid.h"
#include "document/nmo_document.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NMO_DOCUMENT_LIVE_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_DOCUMENT_LIVE_API_TIER NMO_API_TIER_ADVANCED_C

typedef struct nmo_document_live nmo_document_live_t;
typedef struct nmo_arena nmo_arena_t;

/**
 * Hold the document live. NMO_ERR_INVALID_STATE when it already is, when an
 * edit transaction is open on it, or when it was loaded with a partial profile.
 * The handle is the executor's: every write below goes through it.
 */
NMO_API nmo_status_t nmo_document_live_begin(nmo_document_t *document, nmo_document_live_t **out_live);
/** Let go: the caches built before are dropped and edits may open again. NULL is ignored. */
NMO_API void nmo_document_live_end(nmo_document_live_t *live);

/** The repository to read and write objects in place (states, names, membership). */
NMO_API nmo_object_repository_t *nmo_document_live_repository(nmo_document_live_t *live);
/** The document's arena, for memory that lives as long as the document. */
NMO_API nmo_arena_t *nmo_document_live_arena(nmo_document_live_t *live);

/** Make an object of `class_id` named `name` (a null `type_guid` for none). */
NMO_API nmo_status_t nmo_document_live_create_object(nmo_document_live_t *live, nmo_class_id_t class_id,
                                                     const char *name, nmo_guid_t type_guid,
                                                     nmo_object_id_t *out_id);
/**
 * Copy objects `ids` into the document, as CKContext::CopyObjects does, with
 * the references among them remapped to the copies. `flags` are
 * NMO_RUNTIME_REQUEST_* flags. When `out_ids` is not NULL it receives each
 * copy's ID in request order, 0 for an ID that was not found.
 */
NMO_API nmo_status_t nmo_document_live_copy_objects(nmo_document_live_t *live, const nmo_object_id_t *ids,
                                                    size_t count, uint32_t flags, nmo_object_id_t *out_ids);
/**
 * Take object `id` out of the document and free it with its state. References
 * to it elsewhere are left as they are: the executor already dropped them.
 * NMO_ERR_NOT_FOUND when there is no such object.
 */
NMO_API nmo_status_t nmo_document_live_discard_object(nmo_document_live_t *live, nmo_object_id_t id);

#ifdef __cplusplus
}
#endif

#endif /* NMO_DOCUMENT_LIVE_H */
