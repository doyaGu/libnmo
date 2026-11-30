/**
 * @file nmo_object_source.h
 * @brief Objects to analyze read by ID, from a document or from anything else
 *        that holds them (the engine's world): what libnmo's script models read
 *        objects through.
 *
 * A source's objects reference each other by its own IDs: a document's are
 * its local IDs, a world's are world IDs. Not part of the umbrella header.
 */

#ifndef NMO_OBJECT_SOURCE_H
#define NMO_OBJECT_SOURCE_H

#include "nmo_types.h"
#include "core/nmo_error.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NMO_OBJECT_SOURCE_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_OBJECT_SOURCE_API_TIER NMO_API_TIER_ADVANCED_C

typedef struct nmo_bb_registry nmo_behavior_registry_t;
typedef struct nmo_document nmo_document_t;
typedef struct nmo_type_registry nmo_type_registry_t;

/** Objects read by ID; every function gets `user`. */
typedef struct nmo_object_source {
    void *user;
    /** The objects' types */
    const nmo_type_registry_t *types;
    /** Building block names; NULL for none */
    const nmo_behavior_registry_t *behaviors;
    /** The object's class; 0 for no object */
    nmo_class_id_t (*class_of)(void *user, nmo_object_id_t id);
    /** The object's state, its class's struct (which starts with its ancestors'); NULL for
        none */
    const void *(*state)(void *user, nmo_object_id_t id);
    /** The object's name; NULL for none */
    const char *(*name)(void *user, nmo_object_id_t id);
    /** The next object in the source's order into *out_id: *cursor starts at 0 and is the
        source's own; false at the end */
    bool (*next)(void *user, size_t *cursor, nmo_object_id_t *out_id);
    /** Message type `index`'s name written into `buffer` (`size` bytes, NUL-terminated);
        NMO_ERR_NOT_FOUND for none. NULL for a source without message names */
    nmo_status_t (*message_name)(void *user, uint32_t index, char *buffer, size_t size);
} nmo_object_source_t;

/**
 * @brief A source over a document's objects, in its repository's order.
 *
 * @param document The document; the source reads it, so it must outlive every
 *        use of the source (and of a script model built from it)
 * @param out Receives the source; its message names are the document's
 */
NMO_API void nmo_document_object_source(nmo_document_t *document, nmo_object_source_t *out);

#ifdef __cplusplus
}
#endif

#endif /* NMO_OBJECT_SOURCE_H */
