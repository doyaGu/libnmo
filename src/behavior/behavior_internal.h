#ifndef NMO_BEHAVIOR_INTERNAL_H
#define NMO_BEHAVIOR_INTERNAL_H

/*
 * The behavior acceleration of a document (behavior_acceleration.c): the cached
 * behavior index, the parsed interfaces and the interface views of a
 * document. Implemented in the behavior layer; the layers above use it.
 */

#include "../document/document_internal.h"
#include "format/nmo_interface_view.h"
#include "behavior/nmo_script_model.h"


nmo_behavior_index_t *nmo_document_internal_behavior_index(
    nmo_document_t *document);
nmo_status_t nmo_document_internal_ensure_behavior_acceleration(
    nmo_document_t *document);
nmo_behavior_index_t *nmo_document_internal_behavior_index(
    nmo_document_t *document);
nmo_status_t nmo_document_internal_ensure_behavior_acceleration(
    nmo_document_t *document);

#endif /* NMO_BEHAVIOR_INTERNAL_H */
