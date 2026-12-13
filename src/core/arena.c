#include "arena_internal.h"
#include "core/nmo_error.h"
#include "core/nmo_debug.h"
#include "core/nmo_utils.h"
#include <string.h>
#include <stdint.h>
#include <math.h>

#define NMO_ARENA_DEFAULT_CHUNK_SIZE (64 * 1024)   // 64 KB
/* Blocks stop growing at 1 MB, which bounds the unused tail of the last block;
 * an allocation larger than a block gets a block of its own. */
#define NMO_ARENA_DEFAULT_MAX_CHUNK (1024 * 1024)  // 1 MB
#define NMO_ARENA_DEFAULT_GROWTH_FACTOR 2.0f
#define NMO_ARENA_MAX_GROWTH_FACTOR 8.0f
#define NMO_ARENA_ALIGNMENT 16
/* An allocation this large that does not fit the next block gets a block of
 * its own; a smaller one is worth no allocation from the backing allocator. */
#define NMO_ARENA_OWN_BLOCK_MIN 4096u

/**
 * Safely multiply a size by a float factor with overflow protection.
 * Returns base if factor is invalid (NaN, Inf, < 1.0).
 * Clamps result to max_size (or SIZE_MAX if max_size is 0).
 */
static size_t safe_size_multiply_float(size_t base, float factor, size_t max_size) {
    if (!isfinite(factor) || factor < 1.0f) {
        return base;
    }
    if (max_size == 0) {
        max_size = SIZE_MAX;
    }
    double result = (double)base * (double)factor;
    if (result >= (double)max_size) {
        return max_size;
    }
    return (size_t)result;
}

// Arena chunk
typedef struct nmo_arena_chunk {
    struct nmo_arena_chunk *next;
    size_t size;
    size_t used;
    uint8_t data[];
} nmo_arena_chunk_t;

// Arena structure (Phase 5: added config fields)
typedef struct nmo_arena {
    nmo_allocator_t allocator;
    bool copies_use_destination_allocator;
    const void *clone_file_context;
    nmo_arena_chunk_t *first;
    nmo_arena_chunk_t *current;
    
    /* Configuration (Phase 5) */
    size_t initial_chunk_size;
    size_t next_chunk_size;        /**< Size for next chunk allocation */
    size_t max_chunk_size;
    float growth_factor;
    size_t default_alignment;
    
    /* Statistics */
    size_t total_allocated;
    size_t bytes_used;

    /* Scope markers (mark/rewind) */
    size_t mark_depth;
    uint32_t mark_epoch;
} nmo_arena_t;

static size_t nmo_arena_align_used(const nmo_arena_chunk_t *chunk, size_t alignment) {
    uintptr_t base = (uintptr_t)chunk->data;
    uintptr_t current = base + (uintptr_t)chunk->used;
    uintptr_t aligned = (current + (uintptr_t)(alignment - 1)) & ~(uintptr_t)(alignment - 1);
    if (aligned < base) {
        return SIZE_MAX;
    }
    return (size_t)(aligned - base);
}

static nmo_arena_chunk_t *arena_create_chunk(nmo_allocator_t *allocator, size_t size) {
    if (size > SIZE_MAX - sizeof(nmo_arena_chunk_t)) {
        return NULL;
    }
    size_t total_size = sizeof(nmo_arena_chunk_t) + size;
    nmo_arena_chunk_t *chunk = (nmo_arena_chunk_t *) nmo_alloc(allocator, total_size, NMO_ARENA_ALIGNMENT);

    if (chunk == NULL) {
        return NULL;
    }

    chunk->next = NULL;
    chunk->size = size;
    chunk->used = 0;

    return chunk;
}

/**
 * Get default arena configuration (Phase 5)
 */
nmo_arena_config_t nmo_arena_default_config(void) {
    nmo_arena_config_t config;
    config.initial_block_size = NMO_ARENA_DEFAULT_CHUNK_SIZE;
    config.max_block_size = NMO_ARENA_DEFAULT_MAX_CHUNK;
    config.growth_factor = NMO_ARENA_DEFAULT_GROWTH_FACTOR;
    config.alignment = NMO_ARENA_ALIGNMENT;
    return config;
}

/**
 * Create arena with configuration
 */
nmo_arena_t *nmo_arena_create_ex(nmo_allocator_t *allocator, const nmo_arena_config_t *config) {
    // Use default allocator if none provided
    nmo_allocator_t alloc = allocator ? *allocator : nmo_allocator_default();
    
    // Use default config if none provided
    nmo_arena_config_t cfg = config ? *config : nmo_arena_default_config();
    
    // Validate config
    if (cfg.initial_block_size == 0) {
        cfg.initial_block_size = NMO_ARENA_DEFAULT_CHUNK_SIZE;
    }
    if (cfg.growth_factor < 1.0f || cfg.growth_factor > NMO_ARENA_MAX_GROWTH_FACTOR ||
        !isfinite(cfg.growth_factor)) {
        cfg.growth_factor = NMO_ARENA_DEFAULT_GROWTH_FACTOR;
    }
    if (cfg.alignment == 0 || !NMO_IS_POWER_OF_TWO(cfg.alignment) || cfg.alignment > NMO_ARENA_ALIGNMENT) {
        cfg.alignment = NMO_ARENA_ALIGNMENT;
    }
    
    // Allocate arena structure
    nmo_arena_t *arena = (nmo_arena_t *) nmo_alloc(&alloc, sizeof(nmo_arena_t), cfg.alignment);
    if (arena == NULL) {
        return NULL;
    }

    // Initialize arena with config
    arena->allocator = alloc;
    arena->copies_use_destination_allocator = false;
    arena->clone_file_context = NULL;
    arena->initial_chunk_size = cfg.initial_block_size;
    arena->next_chunk_size = cfg.initial_block_size;
    arena->max_chunk_size = cfg.max_block_size;
    arena->growth_factor = cfg.growth_factor;
    arena->default_alignment = cfg.alignment;
    arena->total_allocated = 0;
    arena->bytes_used = 0;
    arena->mark_depth = 0;
    arena->mark_epoch = 1;

    /* The first block is taken on the first allocation: many arenas (one per
     * object, scratch arenas of operations that may not run) stay empty. */
    arena->first = NULL;
    arena->current = NULL;

    return arena;
}

/**
 * Create arena
 */
nmo_arena_t *nmo_arena_create(nmo_allocator_t *allocator, size_t initial_size) {
    nmo_arena_config_t config = nmo_arena_default_config();
    if (initial_size > 0) {
        config.initial_block_size = initial_size;
    }
    return nmo_arena_create_ex(allocator, &config);
}

void *nmo_arena_alloc(nmo_arena_t *arena, size_t size, size_t alignment) {
    if (arena == NULL || size == 0) {
        return NULL;
    }

    // Default alignment
    if (alignment == 0) {
        alignment = arena->default_alignment;
    }

    if (alignment > NMO_ARENA_ALIGNMENT) {
        return NULL;
    }

    if (!NMO_IS_POWER_OF_TWO(alignment)) {
        return NULL;
    }

    /* The current block, or the one after it when a reset or rewind left it
     * empty for reuse. */
    nmo_arena_chunk_t *chunk = arena->current;
    for (int step = 0; chunk != NULL && step < 2; ++step, chunk = chunk->next) {
        if (step > 0 && chunk->used != 0) {
            break;
        }
        size_t aligned_used = nmo_arena_align_used(chunk, alignment);
        if (aligned_used != SIZE_MAX && aligned_used <= chunk->size &&
            size <= chunk->size - aligned_used) {
            if (chunk != arena->current) {
                arena->current = chunk;
                arena->next_chunk_size = chunk->size;
            }
            chunk->used = aligned_used + size;
            arena->bytes_used += size;
            return chunk->data + aligned_used;
        }
    }

    /* A fresh block's payload is not necessarily aligned to the caller's
     * boundary, so it has room for the leading padding as well. */
    if (size > SIZE_MAX - (alignment - 1)) {
        return NULL;
    }
    size_t required_size = size + alignment - 1;

    nmo_arena_chunk_t *current = arena->current;
    size_t block_size = current == NULL
        ? arena->next_chunk_size
        : safe_size_multiply_float(arena->next_chunk_size, arena->growth_factor,
                                   arena->max_chunk_size);
    /* An allocation that does not fit the next block gets a block of its own
     * after the current one when it is large: the current block keeps its free
     * space for the allocations that follow, and later blocks keep growing
     * from their own size. A small one (only a tiny first block is smaller)
     * starts a block of its size, which the blocks after it grow from. */
    const int own_block = required_size > block_size &&
                          required_size >= NMO_ARENA_OWN_BLOCK_MIN;
    if (required_size > block_size) {
        block_size = required_size;
    }

    nmo_arena_chunk_t *fresh = arena_create_chunk(&arena->allocator, block_size);
    if (fresh == NULL) {
        return NULL;
    }
    if (current == NULL) {
        fresh->next = arena->first;
        arena->first = fresh;
    } else {
        fresh->next = current->next;
        current->next = fresh;
    }
    arena->total_allocated += block_size;
    if (!own_block || current == NULL) {
        arena->current = fresh;
    }
    if (!own_block) {
        arena->next_chunk_size = block_size;
    }

    size_t aligned_used = nmo_arena_align_used(fresh, alignment);
    if (aligned_used == SIZE_MAX || aligned_used > fresh->size ||
        size > fresh->size - aligned_used) {
        return NULL;
    }
    fresh->used = aligned_used + size;
    arena->bytes_used += size;
    return fresh->data + aligned_used;
}

bool nmo_arena_extend(nmo_arena_t *arena, void *ptr, size_t old_size, size_t new_size) {
    if (arena == NULL || ptr == NULL || arena->current == NULL || new_size < old_size) {
        return false;
    }
    nmo_arena_chunk_t *chunk = arena->current;
    uintptr_t start = (uintptr_t)chunk->data;
    uintptr_t at = (uintptr_t)ptr;
    if (at < start || at - start > chunk->used || chunk->used - (at - start) != old_size) {
        return false;
    }
    size_t offset = (size_t)(at - start);
    if (new_size > chunk->size - offset) {
        return false;
    }
    chunk->used = offset + new_size;
    arena->bytes_used += new_size - old_size;
    return true;
}

void *nmo_arena_grow(nmo_arena_t *arena, void *ptr, size_t old_size, size_t keep,
                     size_t new_size, size_t alignment) {
    if (ptr != NULL && nmo_arena_extend(arena, ptr, old_size, new_size)) {
        return ptr;
    }
    void *grown = nmo_arena_alloc(arena, new_size, alignment);
    if (grown != NULL && ptr != NULL && keep != 0) {
        memcpy(grown, ptr, keep < new_size ? keep : new_size);
    }
    return grown;
}

void nmo_arena_adopt_blocks(nmo_arena_t *arena, nmo_arena_t *donor) {
    NMO_DEBUG_ASSERT(arena != donor && donor->mark_depth == 0);
    NMO_DEBUG_ASSERT(arena->allocator.alloc == donor->allocator.alloc &&
                     arena->allocator.free == donor->allocator.free &&
                     arena->allocator.user_data == donor->allocator.user_data);
    if (!donor->first) return;

    /* A subsequent mark must include the entire transfer, including the
     * donor's dedicated blocks, which may follow its current block. */
    nmo_arena_chunk_t *tail = donor->first;
    while (tail->next) tail = tail->next;
    if (arena->current) {
        tail->next = arena->current->next;
        arena->current->next = donor->first;
    } else {
        arena->first = donor->first;
    }
    arena->current = tail;
    arena->total_allocated += donor->total_allocated;
    arena->bytes_used += donor->bytes_used;
    donor->first = donor->current = NULL;
    donor->total_allocated = donor->bytes_used = 0;
    donor->next_chunk_size = donor->initial_chunk_size;
}

void nmo_arena_reset(nmo_arena_t *arena) {
    if (arena == NULL) {
        return;
    }

    // Reset all chunks
    for (nmo_arena_chunk_t *chunk = arena->first; chunk != NULL; chunk = chunk->next) {
        chunk->used = 0;
    }

    arena->current = arena->first;
    arena->bytes_used = 0;
    arena->mark_depth = 0;
    arena->mark_epoch++;
    if (arena->mark_epoch == 0) {
        arena->mark_epoch = 1;
    }
}

void nmo_arena_destroy(nmo_arena_t *arena) {
    if (arena == NULL) {
        return;
    }

    // Free all chunks
    nmo_arena_chunk_t *chunk = arena->first;
    while (chunk != NULL) {
        nmo_arena_chunk_t *next = chunk->next;
        nmo_free(&arena->allocator, chunk);
        chunk = next;
    }

    // Free arena structure
    nmo_free(&arena->allocator, arena);
}

size_t nmo_arena_total_allocated(nmo_arena_t *arena) {
    return arena ? arena->total_allocated : 0;
}

size_t nmo_arena_bytes_used(nmo_arena_t *arena) {
    return arena ? arena->bytes_used : 0;
}

bool nmo_arena_owns(const nmo_arena_t *arena, const void *pointer) {
    uintptr_t at = (uintptr_t)pointer;
    for (const nmo_arena_chunk_t *chunk = arena != NULL ? arena->first : NULL; chunk != NULL;
         chunk = chunk->next) {
        uintptr_t start = (uintptr_t)chunk->data;
        if (at >= start && at - start < chunk->size) return true;
    }
    return false;
}

size_t nmo_arena_block_available(const nmo_arena_t *arena) {
    if (arena == NULL || arena->current == NULL) {
        return 0;
    }
    return arena->current->size - arena->current->used;
}

void nmo_arena_use_destination_allocator_for_copies(nmo_arena_t *arena) {
    arena->copies_use_destination_allocator = true;
}

const nmo_allocator_t *nmo_arena_copy_allocator(const nmo_arena_t *arena,
                                                const nmo_allocator_t *source) {
    return arena != NULL && arena->copies_use_destination_allocator ? &arena->allocator : source;
}

void nmo_arena_set_clone_file_context(nmo_arena_t *arena, const void *file_context) {
    if (arena != NULL) {
        arena->clone_file_context = file_context;
    }
}

const void *nmo_arena_clone_file_context(const nmo_arena_t *arena) {
    return arena != NULL ? arena->clone_file_context : NULL;
}

nmo_status_t nmo_arena_get_allocator(
    const nmo_arena_t *arena,
    nmo_allocator_t *out_allocator)
{
    if (arena == NULL || out_allocator == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_allocator = arena->allocator;
    return NMO_OK;
}

nmo_status_t nmo_arena_mark(nmo_arena_t *arena, nmo_arena_mark_t *out_mark) {
    if (arena == NULL || out_mark == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    /* Before the first block, a mark has no block: rewinding to it empties
     * every block taken since. */
    out_mark->arena = arena;
    out_mark->chunk = arena->current;
    out_mark->chunk_used = arena->current != NULL ? arena->current->used : 0;
    out_mark->bytes_used = arena->bytes_used;
    out_mark->mark_epoch = arena->mark_epoch;
    out_mark->mark_depth = ++arena->mark_depth;
    return NMO_OK;
}

static nmo_status_t arena_validate_active_mark(
    nmo_arena_t *arena,
    const nmo_arena_mark_t *mark)
{
    if (arena == NULL || mark == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (mark->arena != arena ||
        mark->mark_epoch != arena->mark_epoch ||
        mark->mark_depth == 0 ||
        mark->mark_depth != arena->mark_depth) {
        NMO_DEBUG_ASSERT(0 && "Invalid active arena mark (arena/epoch/LIFO mismatch)");
        return NMO_ERR_INVALID_STATE;
    }
    return NMO_OK;
}

nmo_status_t nmo_arena_release_mark(
    nmo_arena_t *arena,
    const nmo_arena_mark_t *mark)
{
    nmo_status_t status = arena_validate_active_mark(arena, mark);
    if (status != NMO_OK) {
        return status;
    }
    arena->mark_depth--;
    return NMO_OK;
}

nmo_status_t nmo_arena_rewind(nmo_arena_t *arena, const nmo_arena_mark_t *mark) {
    nmo_status_t status = arena_validate_active_mark(arena, mark);
    if (status != NMO_OK) {
        return status;
    }

    nmo_arena_chunk_t *target = (nmo_arena_chunk_t *)mark->chunk;
    if (target == NULL) {
        if (mark->chunk_used != 0 || mark->bytes_used != 0) {
            NMO_DEBUG_ASSERT(0 && "Invalid arena rewind mark payload");
            return NMO_ERR_INVALID_STATE;
        }
        for (nmo_arena_chunk_t *chunk = arena->first; chunk != NULL; chunk = chunk->next) {
            chunk->used = 0;
        }
        arena->current = arena->first;
        arena->bytes_used = 0;
        arena->next_chunk_size = arena->first != NULL ? arena->first->size
                                                      : arena->initial_chunk_size;
        arena->mark_depth--;
        return NMO_OK;
    }
    if (mark->chunk_used > target->size) {
        NMO_DEBUG_ASSERT(0 && "Invalid arena rewind mark payload");
        return NMO_ERR_INVALID_STATE;
    }

    nmo_arena_chunk_t *cursor = arena->first;
    while (cursor != NULL && cursor != target) {
        cursor = cursor->next;
    }
    if (cursor == NULL) {
        NMO_DEBUG_ASSERT(0 && "Arena rewind target chunk not found");
        return NMO_ERR_INVALID_STATE;
    }

    target->used = mark->chunk_used;
    for (nmo_arena_chunk_t *chunk = target->next; chunk != NULL; chunk = chunk->next) {
        chunk->used = 0;
    }

    arena->current = target;
    arena->bytes_used = mark->bytes_used;
    arena->next_chunk_size = target->size;
    arena->mark_depth--;
    return NMO_OK;
}

/**
 * Reserve capacity (preallocate memory) - Phase 5
 */
nmo_status_t nmo_arena_reserve(nmo_arena_t *arena, size_t total_size) {
    if (arena == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    
    // Calculate how much more we need
    size_t current_total = arena->total_allocated;
    if (current_total >= total_size) {
        return NMO_OK;  /* Already have enough */
    }
    
    size_t needed = total_size - current_total;
    
    // Allocate in chunks following growth pattern
    while (needed > 0) {
        // Apply growth factor with overflow protection
        size_t chunk_size = safe_size_multiply_float(
            arena->next_chunk_size,
            arena->growth_factor,
            arena->max_chunk_size
        );
        
        // Don't allocate more than needed
        if (chunk_size > needed) {
            chunk_size = needed;
        }
        
        // Create chunk
        nmo_arena_chunk_t *new_chunk = arena_create_chunk(&arena->allocator, chunk_size);
        if (new_chunk == NULL) {
            return NMO_ERR_NOMEM;
        }
        
        // Link chunk at end of chain
        if (arena->first == NULL) {
            arena->first = new_chunk;
        } else {
            nmo_arena_chunk_t *last = arena->first;
            while (last->next != NULL) {
                last = last->next;
            }
            last->next = new_chunk;
        }
        if (arena->current == NULL) {
            arena->current = new_chunk;
        }
        
        arena->total_allocated += chunk_size;
        arena->next_chunk_size = chunk_size;
        needed -= chunk_size;
    }
    
    return NMO_OK;
}

/**
 * Get arena configuration
 */
nmo_status_t nmo_arena_get_config(const nmo_arena_t *arena, nmo_arena_config_t *config) {
    if (arena == NULL || config == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    
    config->initial_block_size = arena->initial_chunk_size;
    config->max_block_size = arena->max_chunk_size;
    config->growth_factor = arena->growth_factor;
    config->alignment = arena->default_alignment;
    
    return NMO_OK;
}

/**
 * Duplicate string into arena memory
 */
const char *nmo_arena_strdup(nmo_arena_t *arena, const char *str) {
    if (!str) return NULL;
    if (!arena) return NULL;

    size_t len = strlen(str);
    if (len == SIZE_MAX) {
        return NULL;  // Overflow protection
    }
    size_t alloc_size = len + 1;

    char *copy = (char*)nmo_arena_alloc(arena, alloc_size, 1);
    if (!copy) return NULL;

    memcpy(copy, str, alloc_size);
    return copy;
}
