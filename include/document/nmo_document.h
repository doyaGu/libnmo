#ifndef NMO_DOCUMENT_H
#define NMO_DOCUMENT_H

#include "nmo_types.h"
#include "core/nmo_error.h"

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Creating, cloning, holding and reading a document is Tier 1; the manager
 * data views return schema structs and are Tier 2. */
#define NMO_DOCUMENT_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_MIXED_TIER
#define NMO_DOCUMENT_LIFECYCLE_API_TIER NMO_API_TIER_STABLE_CONSUMER
#define NMO_DOCUMENT_MANAGER_DATA_API_TIER NMO_API_TIER_ADVANCED_C

typedef struct nmo_context nmo_context_t;
typedef struct nmo_document nmo_document_t;
typedef struct nmo_object_repository nmo_object_repository_t;
typedef struct nmo_allocator nmo_allocator_t;
typedef struct nmo_file_info nmo_file_info_t;
typedef struct nmo_arena nmo_arena_t;
struct nmo_attributemanager_state;

/** How a copy or destroy request treats the objects it names. */
typedef enum nmo_runtime_request_flags {
    NMO_RUNTIME_REQUEST_DEFAULT = 0,
    /* Fail when a named object is missing, instead of skipping it. */
    NMO_RUNTIME_REQUEST_STRICT = 0x0001,
    /* Destroy what depends on the named objects too. */
    NMO_RUNTIME_REQUEST_CASCADE = 0x0002,
    /* Detach the references other objects hold to the destroyed ones. */
    NMO_RUNTIME_REQUEST_SAFE_DETACH = 0x0004
} nmo_runtime_request_flags_t;

/** How a document is made. A zeroed descriptor, or NULL, gives the defaults. */
typedef struct nmo_document_desc {
    /* The allocator for the document and everything it holds, copies included.
       NULL: the context's. */
    const nmo_allocator_t *allocator;
    /* Size of the document arena's blocks. 0: the default (1 MiB). */
    size_t arena_block_size;
    /* Do not take a reference on the context: the caller keeps it alive for the
       document's lifetime. Required when `allocator` is a runtime world's region,
       whose memory a checkpoint restore rolls back. */
    bool borrow_context;
    /* The document's initial file info; NULL for none. */
    const nmo_file_info_t *file_info;
} nmo_document_desc_t;

/** A new empty document with one holder. NULL on failure. */
NMO_API nmo_document_t *nmo_document_create(nmo_context_t *ctx, const nmo_document_desc_t *desc);
/**
 * A new document holding a copy of every object of `source`, in its order:
 * the same IDs, file IDs and file indices, names, flags, chunks and states
 * (deep-copied through each type's copy). The file state (header, included
 * files, manager data) is not copied. `ctx` may differ from the source's; the
 * types are looked up in `ctx`. `source` is only read.
 */
NMO_API nmo_status_t nmo_document_clone(nmo_context_t *ctx, const nmo_document_t *source,
                                        const nmo_document_desc_t *desc, nmo_document_t **out_document);
/**
 * Add a holder. The reference count is atomic. Use the owning thread for
 * document operations and final release when the allocator requires it.
 */
NMO_API nmo_document_t *nmo_document_retain(nmo_document_t *document);
/** Drop a holder; the last one frees the document. NULL is ignored. */
NMO_API void nmo_document_release(nmo_document_t *document);

/** Pin the document and exclude edits and serialization until the matching
 * release. Multiple readers may coexist. Returns NMO_ERR_INVALID_STATE if a
 * write is active. This does not make lazy document queries thread-safe. */
NMO_API nmo_status_t nmo_document_acquire_read(nmo_document_t *document);
NMO_API void nmo_document_release_read(nmo_document_t *document);

/**
 * The names of the file's message types (Message Manager data), by type,
 * allocated in `arena`. NMO_ERR_NOT_FOUND when the file has no such data.
 */
NMO_API nmo_status_t nmo_document_message_names(const nmo_document_t *document, nmo_arena_t *arena,
                                                const char ***out_names, uint32_t *out_count);
/**
 * The file's attribute types (Attribute Manager data), by type, allocated in
 * `arena`; none when the file has no such data. The document is only read.
 */
NMO_API nmo_status_t nmo_document_attribute_types(const nmo_document_t *document, nmo_arena_t *arena,
                                                  struct nmo_attributemanager_state *out_state);

NMO_API nmo_context_t *nmo_document_get_context(const nmo_document_t *document);
NMO_API const nmo_object_repository_t *nmo_document_get_repository(
    const nmo_document_t *document);

#ifdef __cplusplus
}
#endif

#endif /* NMO_DOCUMENT_H */
