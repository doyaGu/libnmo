/**
 * @file object_state_copy.c
 * @brief One object's state copied out of its document with its references
 *        mapped: the type's own deep copy, then the copy remap's walk of every
 *        reference, through the caller's function instead of a copy's ID table.
 */

#include "document/nmo_object_state_copy.h"

#include "nmo_runtime_kernel.h"
#include "format/nmo_object.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_system.h"

#include <string.h>

nmo_status_t nmo_object_state_copy(const nmo_type_registry_t *types,
                                   const nmo_object_t *source, nmo_arena_t *arena,
                                   nmo_object_id_map_fn map, void *user,
                                   void *out_state, size_t capacity)
{
    if (types == NULL || source == NULL || arena == NULL || map == NULL || out_state == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (source->state == NULL || source->state_size == 0) return NMO_ERR_NOT_FOUND;
    if (source->state_size > capacity) return NMO_ERR_INVALID_ARGUMENT;
    const nmo_type_descriptor_t *type = nmo_type_query_find_for_object(types, source);
    if (type == NULL) return NMO_ERR_NOT_FOUND;
    /* A type without a copy of its own owns no allocation: its bytes are the whole state */
    nmo_status_t status = NMO_OK;
    if (type->vtable != NULL && type->vtable->copy != NULL) {
        status = type->vtable->copy(source->state, out_state, type, arena);
    } else {
        memcpy(out_state, source->state, source->state_size);
    }
    return status == NMO_OK ? nmo_runtime_map_refs(type, out_state, map, user) : status;
}
