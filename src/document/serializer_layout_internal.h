#ifndef NMO_SERIALIZER_LAYOUT_INTERNAL_H
#define NMO_SERIALIZER_LAYOUT_INTERNAL_H

#include "core/nmo_arena.h"
#include "document/nmo_document.h"
#include "format/nmo_object.h"

nmo_status_t nmo_save_validate_included_files(
    const nmo_document_t *document, uint32_t flags);
nmo_status_t nmo_save_cluster_mesh_objects(
    nmo_arena_t *arena, nmo_object_t **objects, size_t object_count,
    nmo_object_t ***out_ordered);

#endif
