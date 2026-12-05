/**
 * @file kernel/base/base.h
 * @brief Shared kernel typedefs and thin aliases for core containers.
 */

#ifndef ENG_KERNEL_BASE_BASE_H
#define ENG_KERNEL_BASE_BASE_H

#include "core/nmo_allocator.h"
#include "core/nmo_array.h"
#include "core/nmo_hash_table.h"
#include "core/nmo_math.h"
#include "core/nmo_utils.h"
#include "core/nmo_allocator_util.h"
#include "engine/nmo_engine.h"
#include "engine/sdk/nmo_engine_block.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Every index the engine keeps is a position in the engine array of that kind; -1 is none. */

/* Types several engine headers name: a module's object ID window (kernel/object/module.h), an
   object copy as the managers see it (kernel/lifecycle/scene.h), a manager (kernel/object/manager.h), an
   object kind (kernel/object/object_kind.h) and a scene (kernel/lifecycle/scene.h) */
typedef struct eng_range eng_range_t;
typedef struct eng_copy eng_copy_t;
typedef struct eng_manager_desc eng_manager_desc_t;
typedef struct eng_object_kind eng_object_kind_t;
typedef struct eng_scene eng_scene_t;
typedef struct eng_dependencies eng_dependencies_t;
typedef struct eng_lifecycle_services eng_lifecycle_services_t;

typedef struct eng_map_entry {
    nmo_object_id_t key; /* 0 = empty */
    int32_t value;
} eng_map_entry_t;

/* Object ID -> index, backed lazily by a flat open-addressed table (kernel/base/map.c) */
typedef struct eng_map {
    eng_map_entry_t *entries;
    uint32_t capacity; /* power of 2, or 0 */
    uint32_t count;    /* live entries */
    nmo_allocator_t *allocator;
} eng_map_t;

static inline uint32_t eng_map_hash(nmo_object_id_t key)
{
    uint32_t h = (uint32_t)key;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    return h;
}

static inline size_t eng_map_count(const eng_map_t *map)
{
    return map != NULL ? (size_t)map->count : 0u;
}

static inline int32_t eng_map_get(const eng_map_t *map, nmo_object_id_t key)
{
    if (map == NULL || map->entries == NULL || key == 0u) {
        return -1;
    }
    const uint32_t mask = map->capacity - 1u;
    uint32_t idx = eng_map_hash(key) & mask;
    const eng_map_entry_t *entries = map->entries;
    for (;;) {
        const nmo_object_id_t k = entries[idx].key;
        if (k == key) {
            return entries[idx].value;
        }
        if (k == 0u) {
            return -1;
        }
        idx = (idx + 1u) & mask;
    }
}

bool eng_map_reserve(eng_map_t *map, size_t additional);
void eng_map_release(eng_map_t *map);
bool eng_map_put(eng_map_t *map, nmo_object_id_t key, int32_t value);
void eng_map_remove(eng_map_t *map, nmo_object_id_t key);

#endif /* ENG_KERNEL_BASE_BASE_H */
