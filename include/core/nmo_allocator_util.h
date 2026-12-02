/** @file nmo_allocator_util.h Allocator array and string utility helpers. */

#ifndef NMO_CORE_ALLOCATOR_UTIL_H
#define NMO_CORE_ALLOCATOR_UTIL_H

#include "core/nmo_allocator.h"
#include "core/nmo_utils.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NMO_ALLOCATOR_UTIL_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ALLOCATOR_UTIL_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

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

static inline size_t nmo_array_growth_capacity(size_t capacity, size_t needed, size_t item_size)
{
    size_t limit = SIZE_MAX / item_size;
    size_t next = capacity == 0u ? 8u : capacity;
    while (next < needed && next <= limit / 2u) {
        next *= 2u;
    }
    return next < needed || next > limit ? needed : next;
}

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
    if (data == NULL || capacity == NULL || item_size == 0 || needed > SIZE_MAX / item_size) {
        return false;
    }
    if (needed <= *capacity) {
        return true;
    }
    size_t next = nmo_array_growth_capacity(*capacity, needed, item_size);
    size_t copy_count = count < *capacity ? count : *capacity;
    void *grown = allocator != NULL
        ? nmo_realloc_copy(allocator, *data, copy_count * item_size, next * item_size, 0)
        : realloc(*data, next * item_size);
    if (grown == NULL) {
        return false;
    }
    *data = grown;
    *capacity = next;
    return true;
}

/* Nullable-allocator growable buffer: uses `storage` when non-NULL, C heap when NULL. */
static inline bool nmo_storage_reserve(nmo_allocator_t *storage, void **data, size_t *capacity,
                                       size_t needed, size_t item_size)
{
    return capacity != NULL &&
           nmo_reserve_items(storage, data, *capacity, capacity, needed, item_size);
}

static inline void nmo_storage_free(nmo_allocator_t *storage, void *data)
{
    if (storage) nmo_free(storage, data);
    else free(data);
}

static inline void *nmo_storage_calloc(nmo_allocator_t *storage, size_t count, size_t size)
{
    return storage ? nmo_alloc_zeroed_array(storage, count, size, 0) : calloc(count, size);
}

static inline char *nmo_storage_text(nmo_allocator_t *storage, const char *text, size_t length)
{
    if (length == SIZE_MAX || (length > 0 && text == NULL)) return NULL;
    if (!storage) return nmo_text_copy(text, length);
    char *copy = (char *)nmo_alloc(storage, length + 1u, 1);
    if (copy) {
        if (length > 0) memcpy(copy, text, length);
        copy[length] = '\0';
    }
    return copy;
}

static inline char *nmo_storage_strdup(nmo_allocator_t *storage, const char *text)
{
    if (text == NULL) return NULL;
    return storage ? nmo_strdup(storage, text) : nmo_text_copy(text, strlen(text));
}

static inline char *nmo_alloc_vprintf(nmo_allocator_t *allocator, const char *fmt, va_list ap)
{
    if (allocator == NULL || allocator->alloc == NULL || fmt == NULL) {
        return NULL;
    }
    va_list measure;
    va_copy(measure, ap);
    int needed = vsnprintf(NULL, 0, fmt, measure);
    va_end(measure);
    if (needed < 0) {
        return NULL;
    }
    size_t len = (size_t)needed;
    char *buf = (char *)nmo_alloc(allocator, len + 1u, 1u);
    if (buf != NULL) {
        vsnprintf(buf, len + 1u, fmt, ap);
    }
    return buf;
}

static inline char *nmo_alloc_printf(nmo_allocator_t *allocator, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    char *buf = nmo_alloc_vprintf(allocator, fmt, ap);
    va_end(ap);
    return buf;
}

#ifdef __cplusplus
}
#endif

#endif /* NMO_CORE_ALLOCATOR_UTIL_H */
