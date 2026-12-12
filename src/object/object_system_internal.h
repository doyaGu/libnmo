#ifndef NMO_OBJECT_SYSTEM_INTERNAL_H
#define NMO_OBJECT_SYSTEM_INTERNAL_H

#include "object/nmo_object_system.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Compare a fresh canonical chunk with its captured state. */
nmo_fidelity_outcome_t nmo_object_system_compare_canonical(
    const nmo_object_t *object, const nmo_chunk_t *current, uint64_t *out_digest);

/* Extended fidelity inspect returning the computed canonical digest so the
 * subsequent commit does not hash the same canonical chunk twice. */
nmo_fidelity_outcome_t nmo_object_system_fidelity_inspect_ex(
    nmo_object_t *obj,
    const nmo_type_runtime_t *type_rt,
    nmo_arena_t *arena,
    nmo_arena_t *scratch,
    nmo_object_repository_t *repo,
    nmo_logger_t *logger,
    nmo_chunk_t **out_current,
    uint64_t *out_digest);

/* Extended fidelity commit that reuses a precomputed digest of `current` and
 * optionally skips the equivalence scan when `chunk` was produced directly by
 * translating `current` into file mode with no residue or shadow tail. */
nmo_status_t nmo_object_system_fidelity_commit_with_digest(
    nmo_object_t *obj,
    nmo_chunk_t *chunk,
    const nmo_chunk_t *original,
    const nmo_chunk_t *current,
    uint64_t current_digest,
    bool known_equivalent,
    const nmo_id_remap_t *load_to_file,
    nmo_arena_t *arena,
    uint32_t file_index,
    uint32_t file_count,
    size_t *out_ids_unknown);

#endif /* NMO_OBJECT_SYSTEM_INTERNAL_H */
