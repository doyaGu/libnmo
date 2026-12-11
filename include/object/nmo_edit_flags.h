/**
 * @file nmo_edit_flags.h
 * @brief What an edit changed, which decides the caches it invalidates
 *
 * Document edits (runtime/nmo_document_edit.h) report these flags, and the document
 * drops its behavior index, reference graph and query caches by them.
 */

#ifndef NMO_EDIT_FLAGS_H
#define NMO_EDIT_FLAGS_H

#include "nmo_types.h"

#define NMO_EDIT_FLAGS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_EDIT_FLAGS_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef enum nmo_document_edit_flags {
    NMO_DOCUMENT_EDIT_OBJECT_STATE   = 1u << 0,
    NMO_DOCUMENT_EDIT_REFERENCES     = 1u << 1,
    NMO_DOCUMENT_EDIT_BEHAVIOR_GRAPH = 1u << 2,
    NMO_DOCUMENT_EDIT_NAMES          = 1u << 3,
    NMO_DOCUMENT_EDIT_RESOURCES      = 1u << 4
} nmo_document_edit_flags_t;

#ifdef __cplusplus
}
#endif

#endif /* NMO_EDIT_FLAGS_H */
