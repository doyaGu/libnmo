#ifndef NMO_ARENA_INTERNAL_H
#define NMO_ARENA_INTERNAL_H

#include "core/nmo_arena.h"

/* Transfer all blocks from a private, unmarked arena using the same allocator.
 * The donor is empty afterwards and still needs to be destroyed. */
void nmo_arena_adopt_blocks(nmo_arena_t *arena, nmo_arena_t *donor);

/* World documents opt in once at creation. Separately resizable members cloned
 * into them use the destination's storage throughout the vtable copy chain. */
void nmo_arena_use_destination_allocator_for_copies(nmo_arena_t *arena);
const nmo_allocator_t *nmo_arena_copy_allocator(const nmo_arena_t *arena,
                                               const nmo_allocator_t *source);
void nmo_arena_set_clone_file_context(nmo_arena_t *arena, const void *file_context);
const void *nmo_arena_clone_file_context(const nmo_arena_t *arena);

#endif
