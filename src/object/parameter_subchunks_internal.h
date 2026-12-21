#ifndef NMO_PARAMETER_SUBCHUNKS_INTERNAL_H
#define NMO_PARAMETER_SUBCHUNKS_INTERNAL_H

#include "format/nmo_chunk_context.h"
#include <stdbool.h>
#include "object/builtin/nmo_parameter_schemas.h"

nmo_status_t nmo_parameter_encode_runtime_subchunk_for_file(
    nmo_guid_t type_guid,
    const nmo_chunk_t *src,
    const nmo_chunk_file_context_t *file_ctx,
    nmo_arena_t *out_arena,
    nmo_arena_t *temp_arena,
    nmo_chunk_t **out_sub);

/* Re-encode a loaded file-mode Struct sub-chunk whose members hold object or
 * Collection references into `file_ctx` so untouched Structs follow moved
 * file table indices after edits. Sets `*out_sub = NULL` when `src` is not a
 * file-mode Struct with object references (caller keeps `src` as-is). */
nmo_status_t nmo_parameter_reencode_loaded_struct_for_file(
    nmo_guid_t type_guid,
    const nmo_chunk_t *src,
    const nmo_chunk_file_context_t *file_ctx,
    nmo_arena_t *out_arena,
    nmo_arena_t *temp_arena,
    nmo_chunk_t **out_sub);

/* A Collection a file holds, read with the load's file context: its sequence
 * holds places in the file's object table, which `out_sub` holds as the
 * runtime IDs of those objects, so edits and saves follow the objects and
 * not the places. A chunk with no such places (no file context, an older
 * chunk, an empty array) is kept: `out_sub` is `loaded`. */
nmo_status_t nmo_parameter_load_object_array(nmo_chunk_t *loaded, nmo_chunk_t **out_sub);

/* Pre-validate that `nmo_parameter_drop_objects` can inspect `state` without
 * encountering malformed sub-chunk structure before unjournaled detach begins. */
nmo_status_t nmo_parameter_validate_drop_objects(const nmo_parameter_state_t *state);

/* Remove from a Collection (or Struct with object/Collection members) the
 * objects `gone` names, keeping the order of the rest for Collections and
 * clearing removed Struct object members to NMO_OBJECT_ID_NONE. */
nmo_status_t nmo_parameter_drop_objects(nmo_parameter_state_t *state,
                                       bool (*gone)(const void *user, nmo_object_id_t id),
                                       const void *user);

#endif /* NMO_PARAMETER_SUBCHUNKS_INTERNAL_H */
