#ifndef NMO_ARENA_H
#define NMO_ARENA_H

#include "nmo_types.h"
#include "nmo_allocator.h"

#define NMO_ARENA_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ARENA_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file nmo_arena.h
 * @brief Arena (bump) allocator for fast bulk allocations
 *
 * Arena allocators are extremely fast for bulk allocations and allow
 * deallocation of all memory at once. Perfect for temporary allocations
 * during parsing or document-local data.
 *
 * Memory Layout:
 * ┌────────────┬────────────┬────────────┐
 * │  Chunk 1   │  Chunk 2   │  Chunk 3   │
 * └────────────┴────────────┴────────────┘
 *      ↑
 *    cursor (allocation pointer)
 *
 * Features:
 * - O(1) allocation
 * - O(1) bulk deallocation
 * - Automatic growth in chunks
 * - Alignment support
 *
 * @note Thread safety: This module is not thread-safe. Synchronize access.
 */

/**
 * @brief Opaque arena allocator type
 */
typedef struct nmo_arena nmo_arena_t;

/**
 * @brief Arena scope marker for mark/rewind.
 *
 * Treat this as an opaque snapshot token. It is only valid for the arena that
 * produced it and must be released or rewound in strict LIFO order.
 */
typedef struct nmo_arena_mark {
    const nmo_arena_t *arena;
    void *chunk;
    size_t chunk_used;
    size_t bytes_used;
    size_t mark_depth;
    uint32_t mark_epoch;
} nmo_arena_mark_t;

/**
 * @brief Arena configuration (Phase 5 optimization)
 */
typedef struct nmo_arena_config {
    size_t initial_block_size; /**< First block size, taken on first allocation (default: 64KB) */
    size_t max_block_size;     /**< Maximum block size (default: 1MB, 0=unlimited) */
    float growth_factor;       /**< Growth factor for new blocks (default: 2.0) */
    size_t alignment;          /**< Default alignment (default: 16 bytes, max: 16) */
} nmo_arena_config_t;

/**
 * @brief Get default arena configuration
 * 
 * @return Default configuration
 */
NMO_API nmo_arena_config_t nmo_arena_default_config(void);

/**
 * @brief Create arena allocator with configuration
 *
 * @param allocator Backing allocator (NULL for default)
 * @param config Arena configuration (NULL for defaults)
 * @return Arena allocator or NULL on failure
 * @ownership owned
 */
NMO_API nmo_arena_t *nmo_arena_create_ex(nmo_allocator_t *allocator, const nmo_arena_config_t *config);

/**
 * @brief Create arena allocator
 *
 * @param allocator Backing allocator (NULL for default)
 * @param initial_size Initial chunk size in bytes (0 for default 64KB)
 * @return Arena allocator or NULL on failure
 * @ownership owned
 */
NMO_API nmo_arena_t *nmo_arena_create(nmo_allocator_t *allocator, size_t initial_size);

/**
 * @brief Allocate memory from arena
 *
 * @param arena Arena allocator
 * @param size Number of bytes to allocate
 * @param alignment Alignment requirement (must be power of 2, max 16)
 * @return Pointer to allocated memory or NULL on failure
 * @ownership arena
 */
NMO_API void *nmo_arena_alloc(nmo_arena_t *arena, size_t size, size_t alignment);

/**
 * @brief Reset arena (free all allocations but keep chunks)
 *
 * This allows reuse of the arena for another batch of allocations
 * without deallocating the underlying memory.
 *
 * @param arena Arena allocator
 */
NMO_API void nmo_arena_reset(nmo_arena_t *arena);

/**
 * @brief Destroy arena (free all memory)
 *
 * @param arena Arena allocator
 */
NMO_API void nmo_arena_destroy(nmo_arena_t *arena);

/**
 * @brief Get total bytes allocated from system
 *
 * @param arena Arena allocator
 * @return Total bytes allocated
 */
NMO_API size_t nmo_arena_total_allocated(nmo_arena_t *arena);

/**
 * @brief Get bytes currently used
 *
 * @param arena Arena allocator
 * @return Bytes used
 */
NMO_API size_t nmo_arena_bytes_used(nmo_arena_t *arena);

/**
 * @brief Get bytes still free in the block allocations currently come from
 *
 * An allocation of at most this size, with alignment 1, takes no new block.
 * @param arena Arena allocator
 * @return Free bytes in the current block (0 before the first block)
 */
NMO_API size_t nmo_arena_block_available(const nmo_arena_t *arena);

/**
 * @brief Copy the allocator backing an arena.
 *
 * The returned allocator remains valid only while its user data remains valid.
 *
 * @param arena Arena allocator
 * @param out_allocator Output allocator copy
 * @return NMO_OK on success
 */
NMO_API nmo_status_t nmo_arena_get_allocator(
    const nmo_arena_t *arena,
    nmo_allocator_t *out_allocator);

/**
 * @brief Capture current arena state for scoped rewinding.
 *
 * Marks must be released or rewound in strict LIFO order.
 *
 * @param arena Arena allocator
 * @param out_mark Output marker snapshot
 * @return NMO_OK on success
 */
NMO_API nmo_status_t nmo_arena_mark(nmo_arena_t *arena, nmo_arena_mark_t *out_mark);

/**
 * @brief Release an arena marker while keeping allocations made after it.
 *
 * Use this to close a successful allocation scope. Marks must be released in
 * strict LIFO order.
 *
 * @param arena Arena allocator
 * @param mark Current marker previously captured by nmo_arena_mark
 * @return NMO_OK on success
 */
NMO_API nmo_status_t nmo_arena_release_mark(
    nmo_arena_t *arena,
    const nmo_arena_mark_t *mark);

/**
 * @brief Rewind arena allocations back to a previous marker.
 *
 * Rewind does not free chunks; it only restores allocation cursors and used
 * byte counters.
 *
 * @param arena Arena allocator
 * @param mark Marker previously captured by nmo_arena_mark
 * @return NMO_OK on success
 */
NMO_API nmo_status_t nmo_arena_rewind(nmo_arena_t *arena, const nmo_arena_mark_t *mark);

/**
 * @brief Reserve capacity (preallocate memory) - Phase 5 optimization
 * 
 * Preallocates memory to avoid multiple allocations during usage.
 * Useful when total memory requirement is known in advance.
 *
 * @param arena Arena allocator
 * @param total_size Total size to reserve (in bytes)
 * @return NMO_OK on success, error code on failure
 */
NMO_API nmo_status_t nmo_arena_reserve(nmo_arena_t *arena, size_t total_size);

/**
 * @brief Get arena configuration
 * 
 * @param arena Arena allocator
 * @param config Output: configuration structure
 * @return NMO_OK on success
 */
NMO_API nmo_status_t nmo_arena_get_config(const nmo_arena_t *arena, nmo_arena_config_t *config);

/**
 * @brief Duplicate a string into arena memory
 *
 * Allocates memory from the arena and copies the string into it.
 * This is a common utility to avoid repeating the pattern across the codebase.
 *
 * @param arena Arena allocator
 * @param str String to duplicate (NULL returns NULL)
 * @return Pointer to duplicated string or NULL on failure/NULL input
 * @ownership arena
 */
NMO_API const char *nmo_arena_strdup(nmo_arena_t *arena, const char *str);

/**
 * @brief Whether `pointer` is inside memory the arena handed out
 *
 * @param arena Arena (NULL owns nothing)
 * @param pointer Any address
 * @return true when it lies in one of the arena's blocks
 */
NMO_API bool nmo_arena_owns(const nmo_arena_t *arena, const void *pointer);

#ifdef __cplusplus
}
#endif

#endif // NMO_ARENA_H
