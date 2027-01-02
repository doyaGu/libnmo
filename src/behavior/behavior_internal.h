#ifndef NMO_BEHAVIOR_INTERNAL_H
#define NMO_BEHAVIOR_INTERNAL_H

/*
 * The behavior acceleration of a document (behavior_acceleration.c): the cached
 * behavior index, the parsed interfaces and the interface views of a
 * document. Implemented in the behavior layer; the layers above use it.
 */

#include "../document/document_internal.h"
#include "format/nmo_interface_view.h"
#include "behavior/nmo_behavior_analyze.h"
#include "behavior/nmo_script_model.h"

nmo_behavior_index_t *nmo_document_internal_behavior_index(
    nmo_document_t *document);
nmo_status_t nmo_document_internal_ensure_behavior_acceleration(
    nmo_document_t *document);
void nmo_document_internal_get_behavior_interface_diagnostics(
    const nmo_document_t *document,
    nmo_behavior_interface_diagnostics_t *out_diag);

/* The analyses below read objects through a source (document/nmo_object_source.h); the
   document versions of the public API build the document's source and call them. */
#include "document/nmo_object_source.h"
#include "object/builtin/nmo_parameter_schemas.h"

/* nmo_behavior_op_block_operation_guid over a source */
nmo_status_t nmo_behavior_op_block_operation_guid_from(const nmo_object_source_t *source,
                                                       nmo_object_id_t behavior_id,
                                                       nmo_guid_t *out_guid);
/* nmo_behavior_param_value_to_string with object and message names from a source (NULL for
   none) */
nmo_status_t nmo_behavior_param_value_to_string_from(const nmo_parameter_state_t *param,
                                                     const nmo_type_registry_t *registry,
                                                     const nmo_object_source_t *source,
                                                     char *buffer, size_t buffer_size);

#endif /* NMO_BEHAVIOR_INTERNAL_H */
