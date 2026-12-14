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

/* Plain buffers a layered copy points at in its source instead of copying: counted arrays
   without records, byte buffers and strings whose members sit at `offsets` (sorted) from the
   start of `state`, the state being copied. nmo_object_layout_share sets the policy for the
   copies this thread makes next and returns the one it replaces; NULL shares nothing. */
/* A nested counted field whose payload is immutable for the lifetime of the
   document. This never shares the record or any of its mutable metadata. */
#define NMO_OBJECT_STATE_MEMBER_IMMUTABLE_BYTES 0x4u

typedef struct nmo_object_layout_share {
    const void *state;
    const size_t *offsets;
    size_t count;
} nmo_object_layout_share_t;

const nmo_object_layout_share_t *nmo_object_layout_share(const nmo_object_layout_share_t *policy);

#endif
