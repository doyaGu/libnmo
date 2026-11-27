#ifndef NMO_ALLOCATOR_UTIL_H
#define NMO_ALLOCATOR_UTIL_H

#include "core/nmo_allocator.h"

#include <string.h>

static inline void *nmo_alloc_zeroed_array(nmo_allocator_t *allocator, size_t count,
                                           size_t item_size, size_t alignment)
{
    if (item_size == 0 || count > SIZE_MAX / item_size) return NULL;
    size_t bytes = count * item_size;
    void *data = nmo_alloc(allocator, bytes, alignment);
    if (data != NULL) memset(data, 0, bytes);
    return data;
}

/* The caller's storage remains valid on failure. */
static inline void *nmo_realloc_copy(nmo_allocator_t *allocator, void *old, size_t old_size,
                                     size_t new_size, size_t alignment)
{
    if (new_size == 0) {
        nmo_free(allocator, old);
        return NULL;
    }
    void *data = nmo_alloc(allocator, new_size, alignment);
    if (data != NULL && old != NULL) {
        memcpy(data, old, old_size < new_size ? old_size : new_size);
        nmo_free(allocator, old);
    }
    return data;
}

static inline bool nmo_reserve_items(nmo_allocator_t *allocator, void **data, size_t count,
                                    size_t *capacity, size_t needed, size_t item_size)
{
    if (needed <= *capacity) return true;
    if (item_size == 0 || needed > SIZE_MAX / item_size) return false;
    size_t limit = SIZE_MAX / item_size;
    size_t next = *capacity != 0 ? *capacity : 8u;
    if (next > limit) next = limit;
    while (next < needed) next = next > limit / 2u ? limit : next * 2u;
    void *grown = nmo_realloc_copy(allocator, *data, count * item_size, next * item_size, 0);
    if (grown == NULL) return false;
    *data = grown;
    *capacity = next;
    return true;
}

#endif /* NMO_ALLOCATOR_UTIL_H */
