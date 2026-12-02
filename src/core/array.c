/**
 * @file array.c
 * @brief Generic dynamic array implementation with allocator-based memory management
 * 
 * This file implements allocator-backed arrays (nmo_array_*).
 */

#include "core/nmo_array.h"
#include "array_size.h"
#include "core/nmo_utils.h"
#include "core/nmo_error.h"
#include <string.h>
#include <limits.h>

static const nmo_container_lifecycle_t nmo_array_no_hooks = NMO_CONTAINER_LIFECYCLE_INIT;

/* The array's hooks, or hooks that do nothing. */
static inline const nmo_container_lifecycle_t *nmo_array_hooks(const nmo_array_t *array) {
    return array->lifecycle != NULL ? array->lifecycle : &nmo_array_no_hooks;
}

static void nmo_array_copy_range(nmo_array_t *array,
                                 uint8_t *dest,
                                 const uint8_t *src,
                                 size_t count) {
    if (array == NULL || dest == NULL || src == NULL || count == 0) {
        return;
    }

    if (nmo_array_hooks(array)->copy) {
        size_t stride = array->element_size;
        for (size_t i = 0; i < count; ++i) {
            nmo_container_copy_element(nmo_array_hooks(array),
                                       dest + (i * stride),
                                       src + (i * stride),
                                       stride);
        }
    } else {
        memcpy(dest, src, count * array->element_size);
    }
}

static void nmo_array_init_range(nmo_array_t *array, size_t start, size_t count) {
    if (array == NULL || array->data == NULL || count == 0) {
        return;
    }

    if (start > array->capacity || count > array->capacity - start) {
        return;
    }

    uint8_t *base = (uint8_t *)array->data + (start * array->element_size);
    size_t bytes = 0;
    if (!nmo_safe_mul_size(count, array->element_size, &bytes)) {
        return;
    }
    if (nmo_array_hooks(array)->init == NULL) {
        memset(base, 0, bytes);
        return;
    }

    for (size_t i = 0; i < count; ++i) {
        nmo_container_init_element(nmo_array_hooks(array),
                                   base + (i * array->element_size),
                                   array->element_size);
    }
}

static void nmo_array_move_range(nmo_array_t *array,
                                 uint8_t *dest,
                                 uint8_t *src,
                                 size_t count) {
    if (array == NULL || dest == NULL || src == NULL || count == 0 || dest == src) {
        return;
    }

    if (nmo_array_hooks(array)->move) {
        size_t stride = array->element_size;
        if (dest < src) {
            for (size_t i = 0; i < count; ++i) {
                nmo_container_move_element(nmo_array_hooks(array),
                                           dest + (i * stride),
                                           src + (i * stride),
                                           stride);
            }
        } else {
            for (size_t i = count; i > 0; --i) {
                nmo_container_move_element(nmo_array_hooks(array),
                                           dest + ((i - 1) * stride),
                                           src + ((i - 1) * stride),
                                           stride);
            }
        }
    } else {
        memmove(dest, src, count * array->element_size);
    }
}

static void nmo_array_dispose_range(nmo_array_t *array, size_t start, size_t count) {
    if (array == NULL || array->data == NULL || nmo_array_hooks(array)->dispose == NULL || count == 0) {
        return;
    }

    if (start >= array->count) {
        return;
    }

    if (start + count > array->count) {
        count = array->count - start;
    }

    uint8_t *base = (uint8_t *)array->data + (start * array->element_size);
    for (size_t i = 0; i < count; ++i) {
        nmo_array_hooks(array)->dispose(base + (i * array->element_size), nmo_array_hooks(array)->user_data);
    }
}

static void nmo_array_reset_range(nmo_array_t *array, size_t start, size_t count) {
    if (array == NULL || array->data == NULL || count == 0) {
        return;
    }

    if (start >= array->count) {
        return;
    }

    if (start + count > array->count) {
        count = array->count - start;
    }

    uint8_t *base = (uint8_t *)array->data + (start * array->element_size);
    if (nmo_array_hooks(array)->reset == NULL && nmo_array_hooks(array)->dispose == NULL) {
        size_t bytes = 0;
        if (!nmo_safe_mul_size(count, array->element_size, &bytes)) {
            return;
        }
        memset(base, 0, bytes);
        return;
    }

    for (size_t i = 0; i < count; ++i) {
        nmo_container_reset_element(nmo_array_hooks(array),
                                    base + (i * array->element_size),
                                    array->element_size);
    }
}

void nmo_array_set_lifecycle(nmo_array_t *array,
                                    const nmo_container_lifecycle_t *lifecycle) {
    if (!array) {
        return;
    }
    array->lifecycle = lifecycle;
}

static nmo_status_t array_reserve_raw(nmo_array_t *array, size_t capacity) {
    if (capacity <= array->capacity) {
        return NMO_OK;
    }

    size_t new_size = 0;
    if (!nmo_safe_mul_size(capacity, array->element_size, &new_size)) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "array byte size overflow");
    }
    size_t alignment = nmo_elem_alignment(array->element_size);
    void *new_data = nmo_alloc(&array->allocator, new_size, alignment);
    if (!new_data) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to allocate array memory");
    }

    // Move existing data if any
    if (array->data && array->count > 0) {
        nmo_array_move_range(array, (uint8_t *)new_data, (uint8_t *)array->data, array->count);
    }

    // Free old data
    if (array->data) {
        nmo_free(&array->allocator, array->data);
    }

    array->data = new_data;
    array->capacity = capacity;
    return NMO_OK;
}

static nmo_status_t array_ensure_space_raw(nmo_array_t *array, size_t additional) {
    if (array->element_size == 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Array has no element size");
    }
    if (additional == 0 ||
        (array->count <= array->capacity && additional <= array->capacity - array->count)) {
        return NMO_OK;
    }
    size_t required;
    if (!nmo_array_checked_count(array->count, additional, array->element_size, &required)) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "array size overflow");
    }
    size_t new_capacity = nmo_array_growth_capacity(array->capacity ? array->capacity : 4u,
                                                    required, array->element_size);
    return array_reserve_raw(array, new_capacity);
}

nmo_status_t nmo_array_init(nmo_array_t *array,
                             size_t element_size,
                             size_t initial_capacity,
                             const nmo_allocator_t *allocator) {
    if (!array || element_size == 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid array init arguments");
    }

    array->data = NULL;
    array->count = 0;
    array->capacity = 0;
    array->element_size = element_size;
    array->allocator = allocator ? *allocator : nmo_allocator_default();
    array->lifecycle = NULL;

    if (initial_capacity > 0) {
        NMO_RETURN_IF_ERROR(array_reserve_raw(array, initial_capacity));
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_array_grow_capacity(nmo_array_t *array,
                                   size_t element_size,
                                   size_t needed_capacity,
                                   const nmo_allocator_t *allocator) {
    if (!array || element_size == 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid array grow arguments");
    }
    if (array->element_size == 0) {
        if (array->data != NULL || array->count != 0 || array->capacity != 0) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "Invalid uninitialized array state");
        }
    } else if (array->element_size != element_size) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Array element size mismatch");
    }

    const int was_uninit = (array->element_size == 0);
    const nmo_allocator_t prev_allocator = array->allocator;
    if (was_uninit) {
        array->element_size = element_size;
        array->allocator = allocator ? *allocator : nmo_allocator_default();
        array->lifecycle = NULL;
    } else if (array->data == NULL && allocator != NULL) {
        array->allocator = *allocator;
    } else if (array->data == NULL && array->allocator.alloc == NULL) {
        array->allocator = nmo_allocator_default();
    }

    if (needed_capacity > array->capacity) {
        if (needed_capacity > SIZE_MAX / element_size) {
            if (was_uninit) {
                array->element_size = 0;
                array->allocator = prev_allocator;
            } else if (array->data == NULL) {
                array->allocator = prev_allocator;
            }
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "array size overflow");
        }
        size_t next = nmo_array_growth_capacity(array->capacity ? array->capacity : 8u,
                                                needed_capacity, element_size);
        nmo_status_t status = array_reserve_raw(array, next);
        if (status != NMO_OK) {
            if (was_uninit) {
                array->element_size = 0;
                array->allocator = prev_allocator;
            } else if (array->data == NULL) {
                array->allocator = prev_allocator;
            }
            return status;
        }
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_array_reserve(nmo_array_t *array, size_t capacity) {
    if (!array) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid array argument");
    }

    NMO_RETURN_IF_ERROR(array_reserve_raw(array, capacity));
    NMO_RETURN_OK();
}

nmo_status_t nmo_array_ensure_space(nmo_array_t *array, size_t additional) {
    if (!array) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid array argument");
    }

    NMO_RETURN_IF_ERROR(array_ensure_space_raw(array, additional));
    NMO_RETURN_OK();
}

nmo_status_t nmo_array_append(nmo_array_t *array, const void *element) {
    if (!array || !element) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid array append arguments");
    }

    NMO_RETURN_IF_ERROR(array_ensure_space_raw(array, 1));

    uint8_t *dest = (uint8_t *)array->data + (array->count * array->element_size);
    if (nmo_array_hooks(array)->copy) {
        nmo_container_copy_element(nmo_array_hooks(array), dest, element, array->element_size);
    } else {
        memcpy(dest, element, array->element_size);
    }
    array->count++;

    NMO_RETURN_OK();
}

nmo_status_t nmo_array_append_array(nmo_array_t *array,
                                           const void *elements,
                                           size_t count) {
    if (!array || (!elements && count > 0)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid array append array arguments");
    }

    if (count == 0) {
        NMO_RETURN_OK();
    }

    NMO_RETURN_IF_ERROR(array_ensure_space_raw(array, count));

    uint8_t *dest = (uint8_t *)array->data + (array->count * array->element_size);
    nmo_array_copy_range(array, dest, (const uint8_t *)elements, count);
    array->count += count;

    NMO_RETURN_OK();
}

nmo_status_t nmo_array_extend(nmo_array_t *array,
                                     size_t additional,
                                     void **out_begin) {
    if (!array) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid array extend arguments");
    }

    uint8_t *start = NULL;
    if (additional > 0) {
        NMO_RETURN_IF_ERROR(array_ensure_space_raw(array, additional));
    }

    if (array->data) {
        start = (uint8_t *)array->data + (array->count * array->element_size);
    }

    if (out_begin) {
        *out_begin = start;
    }
    if (additional > 0) {
        nmo_array_init_range(array, array->count, additional);
    }
    array->count += additional;

    NMO_RETURN_OK();
}

void *nmo_array_get(const nmo_array_t *array, size_t index) {
    if (!array || index >= array->count) {
        return NULL;
    }

    uint8_t *data = (uint8_t *)array->data;
    return data + (index * array->element_size);
}

nmo_status_t nmo_array_set(nmo_array_t *array, size_t index, const void *element) {
    if (!array || !element || index >= array->count) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid array set arguments");
    }

    uint8_t *dest = (uint8_t *)array->data + (index * array->element_size);
    if (nmo_array_hooks(array)->reset == NULL &&
        nmo_array_hooks(array)->dispose == NULL &&
        nmo_array_hooks(array)->copy == NULL) {
        memcpy(dest, element, array->element_size);
        NMO_RETURN_OK();
    }

    nmo_array_reset_range(array, index, 1);
    if (nmo_array_hooks(array)->copy) {
        nmo_container_copy_element(nmo_array_hooks(array), dest, element, array->element_size);
    } else {
        memcpy(dest, element, array->element_size);
    }

    NMO_RETURN_OK();
}

void *nmo_array_front(const nmo_array_t *array) {
    if (!array || array->count == 0) {
        return NULL;
    }
    return array->data;
}

void *nmo_array_back(const nmo_array_t *array) {
    if (!array || array->count == 0) {
        return NULL;
    }

    uint8_t *data = (uint8_t *)array->data;
    return data + ((array->count - 1) * array->element_size);
}

nmo_status_t nmo_array_insert(nmo_array_t *array,
                                     size_t index,
                                     const void *element) {
    if (!array || !element || index > array->count) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid array insert arguments");
    }

    NMO_RETURN_IF_ERROR(array_ensure_space_raw(array, 1));

    uint8_t *base = (uint8_t *)array->data;
    uint8_t *dest = base + (index * array->element_size);

    if (index < array->count) {
        size_t move_count = array->count - index;
        nmo_array_move_range(array,
                             dest + array->element_size,
                             dest,
                             move_count);
    }

    if (nmo_array_hooks(array)->copy) {
        nmo_container_copy_element(nmo_array_hooks(array), dest, element, array->element_size);
    } else {
        memcpy(dest, element, array->element_size);
    }
    array->count++;

    NMO_RETURN_OK();
}

nmo_status_t nmo_array_remove(nmo_array_t *array,
                                     size_t index,
                                     void *out_element) {
    if (!array || index >= array->count) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid array remove arguments");
    }

    uint8_t *base = (uint8_t *)array->data;
    uint8_t *target = base + (index * array->element_size);

    if (out_element) {
        nmo_container_copy_element(
            nmo_array_hooks(array), out_element, target, array->element_size);
    }

    nmo_array_dispose_range(array, index, 1);

    if (index < array->count - 1) {
        size_t move_count = array->count - index - 1;
        nmo_array_move_range(array,
                             target,
                             target + array->element_size,
                             move_count);
    }

    array->count--;

    NMO_RETURN_OK();
}

nmo_status_t nmo_array_pop(nmo_array_t *array, void *out_element) {
    if (!array || array->count == 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid array pop arguments");
    }

    uint8_t *base = (uint8_t *)array->data;
    uint8_t *target = base + ((array->count - 1) * array->element_size);

    if (out_element) {
        nmo_container_copy_element(
            nmo_array_hooks(array), out_element, target, array->element_size);
    }

    nmo_array_dispose_range(array, array->count - 1, 1);
    array->count--;

    NMO_RETURN_OK();
}

void nmo_array_clear(nmo_array_t *array) {
    if (array == NULL) {
        return;
    }

    nmo_array_dispose_range(array, 0, array->count);
    array->count = 0;
}

nmo_status_t nmo_array_set_data(nmo_array_t *array,
                                       void *data,
                                       size_t count) {
    if (!array || (!data && count > 0)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid array set_data arguments");
    }

    nmo_array_dispose_range(array, 0, array->count);
    if (array->data && array->data != data) {
        nmo_free(&array->allocator, array->data);
    }
    array->data = data;
    array->count = count;
    array->capacity = count; // Set capacity to count since data is pre-allocated

    NMO_RETURN_OK();
}

nmo_status_t nmo_array_alloc(nmo_array_t *array,
                              size_t element_size,
                              size_t count,
                              const nmo_allocator_t *allocator) {
    if (!array || element_size == 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid array alloc arguments");
    }

    // Initialize array structure
    array->element_size = element_size;
    array->allocator = allocator ? *allocator : nmo_allocator_default();
    array->count = 0;
    array->capacity = 0;
    array->data = NULL;
    array->lifecycle = NULL;

    if (count == 0) {
        NMO_RETURN_OK();
    }

    // Allocate memory
    size_t size = 0;
    if (!nmo_safe_mul_size(count, element_size, &size)) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "array byte size overflow");
    }
    size_t alignment = nmo_elem_alignment(element_size);
    void *data = nmo_alloc(&array->allocator, size, alignment);
    if (!data) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to allocate array memory");
    }

    array->data = data;
    array->count = count;
    array->capacity = count;
    nmo_array_init_range(array, 0, count);

    NMO_RETURN_OK();
}

nmo_status_t nmo_array_clone(const nmo_array_t *src,
                              nmo_array_t *dest,
                              const nmo_allocator_t *allocator) {
    if (!src || !dest) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid array clone arguments");
    }

    // Initialize destination array
    nmo_status_t result = nmo_array_init(dest, src->element_size, src->count, allocator);
    if (result != NMO_OK) {
        return result;
    }
    nmo_array_set_lifecycle(dest, src->lifecycle);

    // Copy data if any
    if (src->count > 0 && src->data) {
        result = nmo_array_append_array(dest, src->data, src->count);
        if (result != NMO_OK) {
            return result;
        }
    }

    NMO_RETURN_OK();
}

void nmo_array_dispose(nmo_array_t *array) {
    if (array == NULL) {
        return;
    }

    nmo_array_clear(array);
    // Allocator-backed: must free data
    if (array->data) {
        nmo_free(&array->allocator, array->data);
    }
    array->data = NULL;
    array->count = 0;
    array->capacity = 0;
}

/* Accessor functions */

size_t nmo_array_size(const nmo_array_t *array) {
    return array ? array->count : 0;
}

size_t nmo_array_capacity(const nmo_array_t *array) {
    return array ? array->capacity : 0;
}

size_t nmo_array_element_size(const nmo_array_t *array) {
    return array ? array->element_size : 0;
}

int nmo_array_is_empty(const nmo_array_t *array) {
    return !array || array->count == 0;
}

void *nmo_array_data(const nmo_array_t *array) {
    return array ? array->data : NULL;
}

nmo_status_t nmo_array_swap(nmo_array_t *a, nmo_array_t *b) {
    if (!a || !b) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid array swap arguments");
    }
    
    if (a->element_size != b->element_size) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Cannot swap arrays with different element sizes");
    }

    nmo_array_t temp = *a;
    *a = *b;
    *b = temp;
    
    NMO_RETURN_OK();
}

int nmo_array_find(const nmo_array_t *array,
                          const void *element,
                          size_t *out_index) {
    if (!array || !element || !array->data) {
        return 0;
    }

    uint8_t *data = (uint8_t *)array->data;
    for (size_t i = 0; i < array->count; i++) {
        if (memcmp(data + (i * array->element_size), element, array->element_size) == 0) {
            if (out_index) {
                *out_index = i;
            }
            return 1;
        }
    }
    
    return 0;
}

int nmo_array_contains(const nmo_array_t *array, const void *element) {
    return nmo_array_find(array, element, NULL);
}

nmo_status_t nmo_array_shrink_to_fit(nmo_array_t *array) {
    if (!array) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid array argument");
    }

    if (array->count >= array->capacity || array->capacity == 0) {
        NMO_RETURN_OK(); // Already tight or empty
    }

    if (array->count == 0) {
        // Free all data
        if (array->data) {
            nmo_free(&array->allocator, array->data);
            array->data = NULL;
        }
        array->capacity = 0;
        NMO_RETURN_OK();
    }

    // Reallocate to exact size
    size_t new_size = array->count * array->element_size;
    size_t alignment = nmo_elem_alignment(array->element_size);
    void *new_data = nmo_alloc(&array->allocator, new_size, alignment);
    if (!new_data) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to shrink array");
    }

    nmo_array_move_range(array, (uint8_t *)new_data, (uint8_t *)array->data, array->count);
    nmo_free(&array->allocator, array->data);
    array->data = new_data;
    array->capacity = array->count;

    NMO_RETURN_OK();
}

nmo_status_t nmo_array_resize(nmo_array_t *array, size_t new_count) {
    if (!array) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid array argument");
    }

    if (new_count == array->count) {
        NMO_RETURN_OK();
    }

    if (new_count < array->count) {
        /* Shrink: dispose trailing elements */
        nmo_array_dispose_range(array, new_count, array->count - new_count);
        array->count = new_count;
        NMO_RETURN_OK();
    }

    /* Grow: ensure capacity and zero-initialize new elements */
    NMO_RETURN_IF_ERROR(array_ensure_space_raw(array, new_count - array->count));

    nmo_array_init_range(array, array->count, new_count - array->count);
    array->count = new_count;

    NMO_RETURN_OK();
}
