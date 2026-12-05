/* Object ID -> engine index maps (kernel/base/base.h) */
#include "../../engine_internal.h"

_Static_assert(sizeof(nmo_object_id_t) == sizeof(uint32_t),
               "eng_map_t expects 32-bit object IDs");

#define ENG_MAP_MIN_CAPACITY 16u
#define ENG_MAP_MAX_CAPACITY (1u << 30)

static eng_map_entry_t *eng_map_alloc_entries(nmo_allocator_t *allocator, uint32_t capacity)
{
    nmo_allocator_t def;
    if (allocator == NULL) {
        def = nmo_allocator_default();
        allocator = &def;
    }
    return (eng_map_entry_t *)nmo_alloc_zeroed_array(
        allocator, capacity, sizeof(eng_map_entry_t), _Alignof(eng_map_entry_t));
}

static void eng_map_free_entries(nmo_allocator_t *allocator, eng_map_entry_t *entries)
{
    if (entries == NULL) {
        return;
    }
    nmo_allocator_t def;
    if (allocator == NULL) {
        def = nmo_allocator_default();
        allocator = &def;
    }
    nmo_free(allocator, entries);
}

static uint32_t eng_map_next_pow2(size_t target)
{
    if (target > ENG_MAP_MAX_CAPACITY) {
        return 0u;
    }
    uint32_t cap = ENG_MAP_MIN_CAPACITY;
    while ((size_t)cap < target) {
        cap <<= 1u;
    }
    return cap;
}

static bool eng_map_rehash(eng_map_t *map, uint32_t new_capacity)
{
    if (new_capacity == 0u || new_capacity <= map->capacity) {
        return new_capacity != 0u;
    }
    eng_map_entry_t *next = eng_map_alloc_entries(map->allocator, new_capacity);
    if (next == NULL) {
        return false;
    }
    const uint32_t mask = new_capacity - 1u;
    if (map->entries != NULL) {
        for (uint32_t i = 0u; i < map->capacity; i++) {
            const nmo_object_id_t k = map->entries[i].key;
            if (k == 0u) {
                continue;
            }
            uint32_t idx = eng_map_hash(k) & mask;
            while (next[idx].key != 0u) {
                idx = (idx + 1u) & mask;
            }
            next[idx] = map->entries[i];
        }
        eng_map_free_entries(map->allocator, map->entries);
    }
    map->entries = next;
    map->capacity = new_capacity;
    return true;
}

void eng_map_release(eng_map_t *map)
{
    if (map == NULL) {
        return;
    }
    eng_map_free_entries(map->allocator, map->entries);
    map->entries = NULL;
    map->capacity = 0u;
    map->count = 0u;
}

bool eng_map_reserve(eng_map_t *map, size_t additional)
{
    if (map == NULL) {
        return false;
    }
    if (additional == 0u) {
        return true;
    }
    const size_t count = map->count;
    if (additional > (size_t)ENG_MAP_MAX_CAPACITY / 2u ||
        count > (size_t)ENG_MAP_MAX_CAPACITY / 2u - additional) {
        return false;
    }
    const size_t needed = (count + additional) * 2u;
    if (map->entries != NULL && needed <= map->capacity) {
        return true;
    }
    return eng_map_rehash(map, eng_map_next_pow2(needed));
}

bool eng_map_put(eng_map_t *map, nmo_object_id_t key, int32_t value)
{
    if (map == NULL) {
        return false;
    }
    if (key == 0u) {
        return true;
    }
    if (map->entries != NULL) {
        const uint32_t mask = map->capacity - 1u;
        uint32_t idx = eng_map_hash(key) & mask;
        for (;;) {
            const nmo_object_id_t k = map->entries[idx].key;
            if (k == key) {
                map->entries[idx].value = value;
                return true;
            }
            if (k == 0u) {
                if ((uint64_t)(map->count + 1u) * 2u <= (uint64_t)map->capacity) {
                    map->entries[idx].key = key;
                    map->entries[idx].value = value;
                    map->count++;
                    return true;
                }
                break;
            }
            idx = (idx + 1u) & mask;
        }
    }
    const uint32_t target_cap = map->capacity == 0u ? ENG_MAP_MIN_CAPACITY
                                                    : (map->capacity <= ENG_MAP_MAX_CAPACITY / 2u
                                                           ? map->capacity * 2u
                                                           : 0u);
    if (!eng_map_rehash(map, target_cap)) {
        return false;
    }
    const uint32_t mask = map->capacity - 1u;
    uint32_t idx = eng_map_hash(key) & mask;
    while (map->entries[idx].key != 0u) {
        idx = (idx + 1u) & mask;
    }
    map->entries[idx].key = key;
    map->entries[idx].value = value;
    map->count++;
    return true;
}

void eng_map_remove(eng_map_t *map, nmo_object_id_t key)
{
    if (map == NULL || map->entries == NULL || key == 0u) {
        return;
    }
    const uint32_t mask = map->capacity - 1u;
    eng_map_entry_t *entries = map->entries;
    uint32_t i = eng_map_hash(key) & mask;
    for (;;) {
        const nmo_object_id_t k = entries[i].key;
        if (k == 0u) {
            return;
        }
        if (k == key) {
            break;
        }
        i = (i + 1u) & mask;
    }
    map->count--;
    uint32_t j = i;
    for (;;) {
        j = (j + 1u) & mask;
        const nmo_object_id_t k = entries[j].key;
        if (k == 0u) {
            entries[i].key = 0u;
            entries[i].value = 0;
            return;
        }
        const uint32_t natural = eng_map_hash(k) & mask;
        if (((j - natural) & mask) >= ((j - i) & mask)) {
            entries[i] = entries[j];
            i = j;
        }
    }
}
