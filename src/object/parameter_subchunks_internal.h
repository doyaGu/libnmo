#ifndef NMO_PARAMETER_SUBCHUNKS_INTERNAL_H
#define NMO_PARAMETER_SUBCHUNKS_INTERNAL_H

#include "format/nmo_chunk_context.h"
#include "object/builtin/nmo_parameter_schemas.h"

nmo_status_t nmo_parameter_encode_runtime_subchunk_for_file(
    nmo_guid_t type_guid,
    const nmo_chunk_t *src,
    const nmo_chunk_file_context_t *file_ctx,
    nmo_arena_t *out_arena,
    nmo_arena_t *temp_arena,
    nmo_chunk_t **out_sub);

#endif /* NMO_PARAMETER_SUBCHUNKS_INTERNAL_H */
