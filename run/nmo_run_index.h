#ifndef NMO_RUN_INDEX_H
#define NMO_RUN_INDEX_H

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

/* Worker-owned, non-owning serial index. A null value denotes a free slot,
 * leaving all serials (including zero) available to the control protocol. */
typedef struct run_slot {
    uint32_t serial;
    void *value;
} run_slot_t;

typedef struct run_index {
    run_slot_t *slots;
    size_t capacity, count;
} run_index_t;

static inline size_t run_index_home(uint32_t serial, size_t mask) {
    return (serial * UINT32_C(2654435761)) & mask;
}

static inline size_t run_index_slot(const run_index_t *index, uint32_t serial) {
    size_t mask = index->capacity - 1;
    size_t i = run_index_home(serial, mask);
    while (index->slots[i].value && index->slots[i].serial != serial)
        i = (i + 1) & mask;
    return i;
}

static inline void *run_index_get(const run_index_t *index, uint32_t serial) {
    return index->count ? index->slots[run_index_slot(index, serial)].value : NULL;
}

/* Reserve before capture. Publication after a successful capture cannot fail. */
static inline bool run_index_reserve(run_index_t *index) {
    if (index->count < index->capacity / 2)
        return true;
    if (index->capacity > SIZE_MAX / sizeof(run_slot_t) / 2)
        return false;
    size_t capacity = index->capacity ? index->capacity * 2 : 16;
    run_index_t next = {calloc(capacity, sizeof(run_slot_t)), capacity, index->count};
    if (!next.slots)
        return false;
    for (size_t i = 0; i < index->capacity; ++i) {
        run_slot_t slot = index->slots[i];
        if (slot.value)
            next.slots[run_index_slot(&next, slot.serial)] = slot;
    }
    free(index->slots);
    *index = next;
    return true;
}

static inline void run_index_insert(run_index_t *index, uint32_t serial, void *value) {
    index->slots[run_index_slot(index, serial)] = (run_slot_t){serial, value};
    ++index->count;
}

/* Close the gap only for probes that crossed it, including wrapped runs.
 * No tombstones accumulate during long searches with bounded live caches. */
static inline void run_index_remove(run_index_t *index, uint32_t serial) {
    size_t mask = index->capacity - 1;
    size_t hole = run_index_slot(index, serial);
    for (size_t i = (hole + 1) & mask; index->slots[i].value; i = (i + 1) & mask) {
        size_t home = run_index_home(index->slots[i].serial, mask);
        if (((hole - home) & mask) < ((i - home) & mask)) {
            index->slots[hole] = index->slots[i];
            hole = i;
        }
    }
    index->slots[hole].value = NULL;
    --index->count;
}

#endif
