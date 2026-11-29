/* The engine's growable arrays and object maps (kernel/base/base.h) */
#include "../../engine_internal.h"

#include <string.h>

/* ============================================================================
 * Containers
 * ============================================================================ */

bool eng_storage_reserve(nmo_allocator_t *storage, void **data, size_t *capacity,
                         size_t needed, size_t item_size)
{
    if (item_size == 0 || needed > SIZE_MAX / item_size) return false;
    if (needed <= *capacity) {
        return true;
    }
    size_t grown = *capacity <= (SIZE_MAX / item_size) / 2u
        ? (*capacity ? *capacity * 2u : 16u) : needed;
    if (grown < needed) {
        grown = needed;
    }
    if (grown > SIZE_MAX / item_size) grown = needed;
    void *resized = storage
        ? nmo_realloc_copy(storage, *data, *capacity * item_size, grown * item_size, 0)
        : realloc(*data, grown * item_size);
    if (resized == NULL) {
        return false;
    }
    *data = resized;
    *capacity = grown;
    return true;
}

bool eng_vec_reserve(void **data, size_t *capacity, size_t needed, size_t item_size)
{
    return eng_storage_reserve(NULL, data, capacity, needed, item_size);
}

static size_t eng_map_hash(nmo_object_id_t key, size_t capacity)
{
    uint32_t h = (uint32_t)key * 2654435761u;
    return (size_t)h & (capacity - 1u);
}

int32_t eng_map_get(const eng_map_t *map, nmo_object_id_t key)
{
    if (map->capacity == 0 || key == 0) {
        return -1;
    }
    for (size_t i = eng_map_hash(key, map->capacity);; i = (i + 1u) & (map->capacity - 1u)) {
        if (map->slots[i].key == key) {
            return map->slots[i].value;
        }
        if (map->slots[i].key == 0) {
            return -1;
        }
    }
}

void eng_map_release(eng_map_t *map)
{
    if (map->allocator != NULL) {
        nmo_free(map->allocator, map->slots);
    } else {
        free(map->slots);
    }
    map->slots = NULL;
    map->count = map->capacity = 0;
}

bool eng_map_reserve(eng_map_t *map, size_t additional)
{
    if (additional > SIZE_MAX / 2u - map->count) return false;
    size_t needed = (map->count + additional) * 2u;
    if (needed <= map->capacity) return true;
    size_t capacity = map->capacity != 0 ? map->capacity : 64u;
    while (capacity < needed) {
        if (capacity > SIZE_MAX / 2u) return false;
        capacity *= 2u;
    }
    if (capacity > SIZE_MAX / sizeof(*map->slots)) return false;
    eng_map_slot_t *slots = map->allocator != NULL
        ? nmo_alloc(map->allocator, capacity * sizeof(*slots), _Alignof(eng_map_slot_t))
        : calloc(capacity, sizeof(*slots));
    if (slots == NULL) return false;
    if (map->allocator != NULL) memset(slots, 0, capacity * sizeof(*slots));
    for (size_t i = 0; i < map->capacity; i++) {
        if (map->slots[i].key == 0) continue;
        size_t j = eng_map_hash(map->slots[i].key, capacity);
        while (slots[j].key != 0) j = (j + 1u) & (capacity - 1u);
        slots[j] = map->slots[i];
    }
    size_t count = map->count;
    eng_map_release(map);
    map->slots = slots;
    map->capacity = capacity;
    map->count = count;
    return true;
}

bool eng_map_put(eng_map_t *map, nmo_object_id_t key, int32_t value)
{
    if (key == 0) return true;
    if (map->capacity != 0) {
        size_t i = eng_map_hash(key, map->capacity);
        while (map->slots[i].key != 0) {
            if (map->slots[i].key == key) {
                map->slots[i].value = value;
                return true;
            }
            i = (i + 1u) & (map->capacity - 1u);
        }
    }
    if (!eng_map_reserve(map, 1)) return false;
    size_t i = eng_map_hash(key, map->capacity);
    while (map->slots[i].key != 0 && map->slots[i].key != key) {
        i = (i + 1u) & (map->capacity - 1u);
    }
    if (map->slots[i].key == 0) {
        map->count++;
    }
    map->slots[i].key = key;
    map->slots[i].value = value;
    return true;
}
