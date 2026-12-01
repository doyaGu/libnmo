/* Object ID -> engine index maps (kernel/base/base.h) */
#include "../../engine_internal.h"

#include "core/nmo_hash.h"

_Static_assert(sizeof(nmo_object_id_t) == sizeof(uint32_t),
               "nmo_hash_uint32 expects 32-bit object IDs");

static nmo_hash_table_t *eng_map_create_table(nmo_allocator_t *allocator, size_t initial_capacity)
{
    return nmo_hash_table_create(allocator,
                                 sizeof(nmo_object_id_t),
                                 sizeof(int32_t),
                                 initial_capacity,
                                 nmo_hash_uint32,
                                 NULL);
}

int32_t eng_map_get(const eng_map_t *map, nmo_object_id_t key)
{
    if (map == NULL || map->table == NULL || key == 0) {
        return -1;
    }
    int32_t value = -1;
    return nmo_hash_table_lookup(map->table, &key, &value) ? value : -1;
}

void eng_map_release(eng_map_t *map)
{
    if (map == NULL) {
        return;
    }
    nmo_hash_table_destroy(map->table);
    map->table = NULL;
}

bool eng_map_reserve(eng_map_t *map, size_t additional)
{
    if (map == NULL) {
        return false;
    }
    if (additional == 0) {
        return true;
    }
    size_t count = eng_map_count(map);
    if (count > SIZE_MAX / 2u || additional > SIZE_MAX / 2u - count) {
        return false;
    }
    size_t needed = (count + additional) * 2u;
    if (map->table == NULL) {
        map->table = eng_map_create_table(map->allocator, needed);
        return map->table != NULL;
    }
    return nmo_hash_table_reserve(map->table, needed) == NMO_OK;
}

bool eng_map_put(eng_map_t *map, nmo_object_id_t key, int32_t value)
{
    if (map == NULL) {
        return false;
    }
    if (key == 0) {
        return true;
    }
    if (map->table == NULL) {
        map->table = eng_map_create_table(map->allocator, 0u);
        if (map->table == NULL) {
            return false;
        }
    }
    return nmo_hash_table_insert(map->table, &key, &value) == NMO_OK;
}

void eng_map_remove(eng_map_t *map, nmo_object_id_t key)
{
    if (map == NULL || map->table == NULL || key == 0) {
        return;
    }
    (void)nmo_hash_table_remove(map->table, &key);
}
