#ifndef NMO_OBJECT_STORAGE_INTERNAL_H
#define NMO_OBJECT_STORAGE_INTERNAL_H

#include "object/nmo_deserialize_context.h"
#include "type/nmo_type_system.h"

/* Preserve each vtable's caller-supplied context while constructing the
 * resizable members of a particular object, including staged decoder state. */
nmo_status_t nmo_object_create_state_layer(void *state, const nmo_type_descriptor_t *type,
                                           void *context, const nmo_allocator_t *storage);
nmo_status_t nmo_object_decode_state(void *state, nmo_chunk_t *chunk,
                                     const nmo_type_descriptor_t *type,
                                     nmo_deserialize_context_t *context);

#endif
