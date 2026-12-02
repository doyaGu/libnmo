/**
 * @file kernel/base/base.h
 * @brief Shared kernel typedefs and thin aliases for core containers.
 */

#ifndef ENG_KERNEL_BASE_BASE_H
#define ENG_KERNEL_BASE_BASE_H

#include "core/nmo_allocator.h"
#include "core/nmo_hash_table.h"
#include "core/nmo_math.h"
#include "core/nmo_utils.h"
#include "../../../core/allocator_util.h"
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

#define ENG_VEC(type) NMO_VEC(type)
#define ENG_VEC_PUSH(vec, out_item) NMO_VEC_PUSH(vec, out_item)

static inline bool eng_vec_reserve(void **data, size_t *capacity, size_t needed, size_t item_size)
{
    return nmo_storage_reserve(NULL, data, capacity, needed, item_size);
}

/* Object ID -> index, backed lazily by nmo_hash_table_t (kernel/base/map.c) */
typedef struct eng_map {
    nmo_hash_table_t *table;
    nmo_allocator_t *allocator;
} eng_map_t;

static inline size_t eng_map_count(const eng_map_t *map)
{
    return map != NULL && map->table != NULL ? nmo_hash_table_get_count(map->table) : 0u;
}

int32_t eng_map_get(const eng_map_t *map, nmo_object_id_t key);
bool eng_map_reserve(eng_map_t *map, size_t additional);
void eng_map_release(eng_map_t *map);
bool eng_map_put(eng_map_t *map, nmo_object_id_t key, int32_t value);
void eng_map_remove(eng_map_t *map, nmo_object_id_t key);

#endif /* ENG_KERNEL_BASE_BASE_H */
