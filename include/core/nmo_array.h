/**
 * @file nmo_array.h
 * @brief Generic dynamic array with allocator-based memory management
 * 
 * Allocator-backed arrays provide explicit memory management.
 * Requires explicit dispose() call to free memory.
 * 
 * For arena-backed arrays with automatic management, use nmo_arena_array.h
 *
 * @note Thread safety: This module is not thread-safe. Synchronize access.
 */

#ifndef NMO_ARRAY_H
#define NMO_ARRAY_H

#include "nmo_types.h"
#include "nmo_error.h"
#include "nmo_allocator.h"
#include "nmo_container_lifecycle.h"

#include <string.h>

#define NMO_ARRAY_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ARRAY_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Generic dynamic array structure (allocator-backed)
 *
 * Allocator-backed version: Explicit memory management with individual ownership.
 * Requires explicit dispose() call to free memory.
 */
typedef struct nmo_array {
    void *data;                /**< Pointer to array data */
    size_t count;              /**< Number of elements currently used */
    size_t capacity;           /**< Maximum number of elements allocated */
    size_t element_size;       /**< Size of each element in bytes */
    nmo_allocator_t allocator; /**< Allocator for allocations */
    const nmo_container_lifecycle_t *lifecycle; /**< Hooks the array points to, NULL for none */
} nmo_array_t;

/**
 * @brief Initialize an allocator-backed array
 *
 * @param array array to initialize (required)
 * @param element_size Size of each element in bytes (required)
 * @param initial_capacity Initial capacity (0 for lazy allocation)
 * @param allocator Allocator to use (NULL for default)
 * @return NMO_OK on success, error code on failure
 */
NMO_API nmo_status_t nmo_array_init(nmo_array_t *array,
                                     size_t element_size,
                                     size_t initial_capacity,
                                     const nmo_allocator_t *allocator);

/**
 * @brief Configure lifecycle callbacks for stored elements.
 *
 * Init callbacks run when new element slots are created (extend/alloc/resize).
 * Reset callbacks run before overwriting existing slots (set).
 * Copy callbacks are invoked when elements are written into the array
 * (append/insert/set/clone). Move callbacks are invoked when elements
 * are relocated inside the array (reserve/insert/remove/shrink).
 * When init/reset are NULL, new slots are zero-initialized by default.
 *
 * The array keeps the pointer, not a copy: the hooks must outlive the array
 * and every array copied from it. Hooks are usually a static const table.
 * Passing NULL removes them.
 */
NMO_API void nmo_array_set_lifecycle(nmo_array_t *array,
                                      const nmo_container_lifecycle_t *lifecycle);

/**
 * @brief Reserve capacity in array
 */
NMO_API nmo_status_t nmo_array_reserve(nmo_array_t *array, size_t capacity);

/**
 * @brief Ensure space for additional elements
 */
NMO_API nmo_status_t nmo_array_ensure_space(nmo_array_t *array, size_t additional);

/**
 * @brief Append an element to array
 */
NMO_API nmo_status_t nmo_array_append(nmo_array_t *array, const void *element);

/**
 * @brief Append multiple elements to array
 */
NMO_API nmo_status_t nmo_array_append_array(nmo_array_t *array,
                                             const void *elements,
                                             size_t count);

/**
 * @brief Extend array with uninitialized space
 */
NMO_API nmo_status_t nmo_array_extend(nmo_array_t *array,
                                       size_t additional,
                                       void **out_begin);

/**
 * @brief Get element at index
 * @ownership borrowed
 */
NMO_API void *nmo_array_get(const nmo_array_t *array, size_t index);

/**
 * @brief Set element at index
 */
NMO_API nmo_status_t nmo_array_set(nmo_array_t *array, size_t index, const void *element);

/**
 * @brief Insert element at position
 */
NMO_API nmo_status_t nmo_array_insert(nmo_array_t *array,
                                       size_t index,
                                       const void *element);

/**
 * @brief Remove element at index
 */
NMO_API nmo_status_t nmo_array_remove(nmo_array_t *array,
                                       size_t index,
                                       void *out_element);

/**
 * @brief Pop element from end
 */
NMO_API nmo_status_t nmo_array_pop(nmo_array_t *array, void *out_element);

/**
 * @brief Get pointer to first element
 * @ownership borrowed
 */
NMO_API void *nmo_array_front(const nmo_array_t *array);

/**
 * @brief Get pointer to last element
 * @ownership borrowed
 */
NMO_API void *nmo_array_back(const nmo_array_t *array);

/**
 * @brief Clear array
 */
NMO_API void nmo_array_clear(nmo_array_t *array);

/**
 * @brief Set array data directly
 *
 * Disposes existing elements and frees the previous backing store before
 * taking ownership of the new data buffer.
 */
NMO_API nmo_status_t nmo_array_set_data(nmo_array_t *array,
                                         void *data,
                                         size_t count);

/**
 * @brief Allocate and initialize array
 */
NMO_API nmo_status_t nmo_array_alloc(nmo_array_t *array,
                                      size_t element_size,
                                      size_t count,
                                      const nmo_allocator_t *allocator);

/**
 * @brief Clone array
 *
 * The destination inherits lifecycle hooks from the source and uses the
 * copy callback (or memcpy fallback) to duplicate elements.
 */
NMO_API nmo_status_t nmo_array_clone(const nmo_array_t *src,
                                      nmo_array_t *dest,
                                      const nmo_allocator_t *allocator);

/**
 * @brief Release storage and reset array
 */
NMO_API void nmo_array_dispose(nmo_array_t *array);

/* Accessor functions */
NMO_API size_t nmo_array_size(const nmo_array_t *array);
NMO_API size_t nmo_array_capacity(const nmo_array_t *array);
NMO_API size_t nmo_array_element_size(const nmo_array_t *array);
NMO_API int nmo_array_is_empty(const nmo_array_t *array);
/** @ownership borrowed */
NMO_API void *nmo_array_data(const nmo_array_t *array);

/**
 * @brief Swap contents of two arrays
 */
NMO_API nmo_status_t nmo_array_swap(nmo_array_t *a, nmo_array_t *b);

/**
 * @brief Find first occurrence of element
 */
NMO_API int nmo_array_find(const nmo_array_t *array,
                            const void *element,
                            size_t *out_index);

/**
 * @brief Check if array contains element
 */
NMO_API int nmo_array_contains(const nmo_array_t *array, const void *element);

/**
 * @brief Shrink capacity to match count
 */
NMO_API nmo_status_t nmo_array_shrink_to_fit(nmo_array_t *array);

/**
 * @brief Resize array to specified count
 */
NMO_API nmo_status_t nmo_array_resize(nmo_array_t *array, size_t new_count);

/**
 * @brief Lazily initialize (if zero-initialized) and grow capacity to at least @p needed_capacity
 */
NMO_API nmo_status_t nmo_array_grow_capacity(nmo_array_t *array,
                                             size_t element_size,
                                             size_t needed_capacity,
                                             const nmo_allocator_t *allocator);

static inline nmo_status_t nmo_array_ensure_capacity(nmo_array_t *array,
                                                     size_t element_size,
                                                     size_t needed_capacity,
                                                     const nmo_allocator_t *allocator) {
    if (array != NULL && array->element_size == element_size &&
        needed_capacity <= array->capacity &&
        (array->data != NULL || allocator == NULL)) {
        return NMO_OK;
    }
    return nmo_array_grow_capacity(array, element_size, needed_capacity, allocator);
}

static inline bool nmo_array_push_slot(nmo_array_t *array,
                                       size_t element_size,
                                       const nmo_allocator_t *allocator,
                                       void **out_slot) {
    if (array == NULL || out_slot == NULL || element_size == 0 ||
        array->count == SIZE_MAX) {
        if (out_slot != NULL) {
            *out_slot = NULL;
        }
        return false;
    }
    if (array->element_size == element_size && array->lifecycle == NULL &&
        array->count < array->capacity) {
        uint8_t *slot = (uint8_t *)array->data + (array->count * element_size);
        memset(slot, 0, element_size);
        array->count++;
        *out_slot = slot;
        return true;
    }
    if (nmo_array_grow_capacity(array, element_size, array->count + 1u, allocator) != NMO_OK) {
        *out_slot = NULL;
        return false;
    }
    return nmo_array_extend(array, 1u, out_slot) == NMO_OK;
}

/* Convenience macros */
#define NMO_ARRAY_GET(type, array_ptr, index) \
    ((type *)nmo_array_get(array_ptr, index))

#define NMO_ARRAY_GET_SAFE(type, array_ptr, index) \
    (((array_ptr) && (index) < (array_ptr)->count) ? \
        ((type *)nmo_array_get((array_ptr), (index))) : NULL)

#define NMO_ARRAY_APPEND(type, array_ptr, value_expr)            \
    do {                                                         \
        type nmo_array_temp_value = (value_expr);                \
        nmo_array_append((array_ptr), &nmo_array_temp_value);    \
    } while (0)

#define NMO_ARRAY_DATA(type, array_ptr) \
    ((type *)((array_ptr)->data))

#define NMO_ARRAY_FRONT(type, array_ptr) \
    ((type *)nmo_array_front(array_ptr))

#define NMO_ARRAY_BACK(type, array_ptr) \
    ((type *)nmo_array_back(array_ptr))

#define NMO_ARRAY_EXTEND(array_ptr, count, out_ptr_var) \
    nmo_array_extend(array_ptr, count, (void **)&(out_ptr_var))

#define NMO_ARRAY_RESERVE(type, array_ptr, needed_capacity, allocator_ptr) \
    (nmo_array_ensure_capacity((array_ptr), sizeof(type), (needed_capacity), (allocator_ptr)) == NMO_OK)

#define NMO_ARRAY_PUSH(array_ptr, allocator_ptr, out_ptr_var) \
    nmo_array_push_slot((array_ptr), sizeof(*(out_ptr_var)), (allocator_ptr), (void **)&(out_ptr_var))

#define NMO_ARRAY_POP(type, array_ptr, out_var)                  \
    do {                                                         \
        type nmo_array_temp_value;                               \
        nmo_array_pop((array_ptr), &nmo_array_temp_value);       \
        (out_var) = nmo_array_temp_value;                        \
    } while (0)

#ifdef __cplusplus
}
#endif

#endif /* NMO_ARRAY_H */
