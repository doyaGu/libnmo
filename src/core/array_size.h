#ifndef NMO_ARRAY_SIZE_H
#define NMO_ARRAY_SIZE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Counts are in elements. Callers pass sizeof(element) for item_size. */
static inline bool nmo_array_checked_count(size_t count, size_t additional, size_t item_size,
                                           size_t *total)
{
    size_t limit = SIZE_MAX / item_size;
    if (count > limit || additional > limit - count) {
        return false;
    }
    *total = count + additional;
    return true;
}

/* needed has passed nmo_array_checked_count. Keep ordinary growth geometric. */
static inline size_t nmo_array_growth_capacity(size_t capacity, size_t needed, size_t item_size)
{
    size_t limit = SIZE_MAX / item_size;
    size_t next = capacity == 0u ? 8u : capacity;
    while (next < needed && next <= limit / 2u) {
        next *= 2u;
    }
    return next < needed || next > limit ? needed : next;
}

#endif
