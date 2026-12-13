#ifndef NMO_ARENA_INTERNAL_H
#define NMO_ARENA_INTERNAL_H

#include "core/nmo_arena.h"

/* Grow `ptr`, the latest allocation (`old_size` bytes) in the arena's current
 * block, to `new_size` bytes where it is, when the block has room. Returns
 * false, changing nothing, for any other pointer or when it does not fit. */
bool nmo_arena_extend(nmo_arena_t *arena, void *ptr, size_t old_size, size_t new_size);

/* `ptr` (an allocation of `old_size` bytes, or NULL) grown to `new_size`
 * bytes: extended in place when it is the arena's latest allocation and fits,
 * otherwise a fresh allocation holding a copy of its first `keep` bytes. The
 * old buffer stays in the arena, since other holders may still point at it.
 * NULL when out of memory. */
void *nmo_arena_grow(nmo_arena_t *arena, void *ptr, size_t old_size, size_t keep,
                     size_t new_size, size_t alignment);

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
