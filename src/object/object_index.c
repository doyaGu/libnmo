/**
 * @file object_index.c
 * @brief Object indexing system implementation (Phase 5)
 *
 * Provides efficient indexing of objects by class ID, name, and GUID.
 * Based on CKFile::m_IndexByClassId and related indexing structures.
 *
 * Reference:
 * - reference/include/CKFile.h line 267: m_IndexByClassId
 * - reference/src/CKFile.cpp line 800-900: Index usage
 */

#include "object/nmo_object_index.h"
#include "object/nmo_object_repository.h"
#include "object_scan_internal.h"
#include "object_rename_internal.h"
#include "../core/hash_table_internal.h"
#include "core/nmo_hash_table.h"
#include "core/nmo_hash.h"
#include "core/nmo_allocator.h"
#include "format/nmo_object.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* ==================== Internal Structures ==================== */

/**
 * @brief Dynamic array of object pointers
 */
typedef struct object_array {
    nmo_object_t **objects;
    size_t count;
    size_t capacity;
    char *name; /**< Key of a name index entry, owned by the entry; NULL in the other indexes */
    nmo_hash_table_t *pos_map; /**< Lazy object ID -> slot index built on remove when count >= 32 */
} object_array_t;

/**
 * @brief Object index structure
 */
struct nmo_object_index {
    nmo_object_repository_t *repo;
    nmo_arena_t *arena;
    nmo_allocator_t allocator; /* For dynamic object-array alloc/free */

    /* Index flags */
    uint32_t active_indexes;

    /* Class ID index: class_id -> object_array_t */
    nmo_hash_table_t *class_index;

    /* Name index: name -> object_array_t */
    nmo_hash_table_t *name_index;

    /* GUID index: guid -> object_array_t */
    nmo_hash_table_t *guid_index;

    /* Cache for last query */
    nmo_object_t **last_query_result;
    size_t last_query_count;
    nmo_class_id_t last_query_class;
};

/* ==================== Helper Functions ==================== */

static void object_array_dispose(void *element, void *user_data) {
    object_array_t *arr = *(object_array_t **)element;
    if (arr == NULL) {
        return;
    }
    nmo_allocator_t *alloc = (nmo_allocator_t *)user_data;
    nmo_allocator_t fallback;
    if (alloc == NULL) {
        fallback = nmo_allocator_default();
        alloc = &fallback;
    }
    if (arr->pos_map != NULL) {
        nmo_hash_table_destroy(arr->pos_map);
    }
    nmo_free(alloc, arr->objects);
    nmo_free(alloc, arr->name);
    nmo_free(alloc, arr);
}

static void object_index_prepare_lifecycle(nmo_hash_table_t *table, nmo_allocator_t *allocator) {
    nmo_container_lifecycle_t value_lifecycle = {
        .dispose = object_array_dispose,
        .user_data = allocator
    };
    nmo_hash_table_set_lifecycle(table, NULL, &value_lifecycle);
}

static void object_index_destroy_table(nmo_hash_table_t **table)
{
    if (table != NULL && *table != NULL) {
        nmo_hash_table_destroy(*table);
        *table = NULL;
    }
}

static void object_index_clear_tables(nmo_object_index_t *index, uint32_t flags)
{
    if ((flags & NMO_INDEX_BUILD_CLASS) != 0u) {
        object_index_destroy_table(&index->class_index);
        index->active_indexes &= ~NMO_INDEX_BUILD_CLASS;
    }
    if ((flags & NMO_INDEX_BUILD_NAME) != 0u) {
        object_index_destroy_table(&index->name_index);
        index->active_indexes &= ~NMO_INDEX_BUILD_NAME;
    }
    if ((flags & NMO_INDEX_BUILD_GUID) != 0u) {
        object_index_destroy_table(&index->guid_index);
        index->active_indexes &= ~NMO_INDEX_BUILD_GUID;
    }
}

/**
 * Create object array
 */
static object_array_t *object_array_create(size_t initial_capacity, nmo_allocator_t *alloc) {
    object_array_t *arr = (object_array_t *)nmo_alloc(alloc, sizeof(object_array_t), _Alignof(object_array_t));
    if (arr == NULL) {
        return NULL;
    }

    arr->capacity = initial_capacity > 0 ? initial_capacity : 8;
    arr->objects = (nmo_object_t **)nmo_alloc(alloc, arr->capacity * sizeof(nmo_object_t *), _Alignof(nmo_object_t *));
    if (arr->objects == NULL) {
        nmo_free(alloc, arr);
        return NULL;
    }

    arr->count = 0;
    arr->name = NULL;
    arr->pos_map = NULL;
    return arr;
}

/**
 * Add object to array
 */
static int object_array_add(object_array_t *arr, nmo_object_t *obj, nmo_allocator_t *alloc) {
    if (arr->count >= arr->capacity) {
        size_t new_capacity = arr->capacity * 2;
        nmo_object_t **new_objects = (nmo_object_t **)nmo_alloc(
            alloc,
            new_capacity * sizeof(nmo_object_t *),
            _Alignof(nmo_object_t *)
        );
        if (new_objects == NULL) {
            return NMO_ERR_NOMEM;
        }
        memcpy(new_objects, arr->objects, arr->count * sizeof(nmo_object_t *));
        nmo_free(alloc, arr->objects);
        arr->objects = new_objects;
        arr->capacity = new_capacity;
    }

    size_t slot = arr->count;
    arr->objects[arr->count++] = obj;
    if (arr->pos_map != NULL) {
        if (nmo_hash_table_insert(arr->pos_map, &obj->id, &slot) != NMO_OK) {
            nmo_hash_table_destroy(arr->pos_map);
            arr->pos_map = NULL;
        }
    }
    return NMO_OK;
}

static void object_array_build_pos_map(object_array_t *arr, nmo_allocator_t *alloc) {
    if (arr == NULL || arr->pos_map != NULL || arr->count < 32u) {
        return;
    }
    if (arr->count > SIZE_MAX / 2u) {
        return;
    }
    nmo_hash_table_t *map = nmo_hash_table_create(
        alloc,
        sizeof(nmo_object_id_t),
        sizeof(size_t),
        arr->count * 2u,
        nmo_hash_uint32,
        NULL);
    if (map == NULL) {
        return;
    }
    for (size_t i = 0u; i < arr->count; i++) {
        if (nmo_hash_table_insert(map, &arr->objects[i]->id, &i) != NMO_OK) {
            nmo_hash_table_destroy(map);
            return;
        }
    }
    arr->pos_map = map;
}

/**
 * Remove object from array by ID
 */
static int object_array_remove(object_array_t *arr, nmo_object_id_t id, nmo_allocator_t *alloc) {
    if (arr == NULL || arr->count == 0u) {
        return NMO_ERR_NOT_FOUND;
    }

    if (arr->pos_map == NULL && arr->count >= 32u) {
        object_array_build_pos_map(arr, alloc);
    }

    if (arr->pos_map != NULL) {
        size_t idx = 0u;
        if (!nmo_hash_table_lookup(arr->pos_map, &id, &idx)) {
            return NMO_ERR_NOT_FOUND;
        }
        if (idx < arr->count && arr->objects[idx]->id == id) {
            (void)nmo_hash_table_remove(arr->pos_map, &id);
            size_t last = arr->count - 1u;
            if (idx != last) {
                nmo_object_t *moved = arr->objects[last];
                arr->objects[idx] = moved;
                if (nmo_hash_table_insert(arr->pos_map, &moved->id, &idx) != NMO_OK) {
                    nmo_hash_table_destroy(arr->pos_map);
                    arr->pos_map = NULL;
                }
            }
            arr->count = last;
            return NMO_OK;
        }
        nmo_hash_table_destroy(arr->pos_map);
        arr->pos_map = NULL;
    }

    for (size_t i = 0u; i < arr->count; i++) {
        if (arr->objects[i]->id == id) {
            /* Shift remaining elements */
            memmove(&arr->objects[i], &arr->objects[i + 1u],
                    (arr->count - i - 1u) * sizeof(nmo_object_t *));
            arr->count--;
            return NMO_OK;
        }
    }
    return NMO_ERR_NOT_FOUND;
}

/**
 * Case-insensitive string comparison
 */
static int strcasecmp_portable(const char *s1, const char *s2) {
    while (*s1 && *s2) {
        int c1 = tolower((unsigned char)*s1);
        int c2 = tolower((unsigned char)*s2);
        if (c1 != c2) {
            return c1 - c2;
        }
        s1++;
        s2++;
    }
    return tolower((unsigned char)*s1) - tolower((unsigned char)*s2);
}

/* ==================== Index Building ==================== */

static nmo_hash_table_t *object_index_create_table(
    nmo_object_index_t *index,
    size_t key_size,
    nmo_hash_func_t hash_func,
    nmo_key_compare_func_t compare_func)
{
    nmo_hash_table_t *table = nmo_hash_table_create(
        &index->allocator,
        key_size,
        sizeof(object_array_t *),
        64,
        hash_func,
        compare_func);
    if (table != NULL) {
        object_index_prepare_lifecycle(table, &index->allocator);
    }
    return table;
}

static nmo_status_t object_index_reset_table(
    nmo_object_index_t *index,
    nmo_hash_table_t **table,
    size_t key_size,
    nmo_hash_func_t hash_func,
    nmo_key_compare_func_t compare_func)
{
    object_index_destroy_table(table);
    *table = object_index_create_table(index, key_size, hash_func, compare_func);
    return *table != NULL ? NMO_OK : NMO_ERR_NOMEM;
}

static nmo_status_t object_index_prepare_build(nmo_object_index_t *index, uint32_t flags)
{
    index->active_indexes &= ~flags;

    if ((flags & NMO_INDEX_BUILD_CLASS) != 0u) {
        nmo_status_t status = object_index_reset_table(
            index,
            &index->class_index,
            sizeof(nmo_class_id_t),
            nmo_hash_uint32,
            NULL);
        if (status != NMO_OK) {
            object_index_clear_tables(index, flags);
            return status;
        }
    }

    if ((flags & NMO_INDEX_BUILD_NAME) != 0u) {
        nmo_status_t status = object_index_reset_table(
            index,
            &index->name_index,
            sizeof(char *),
            nmo_hash_string,
            nmo_compare_string);
        if (status != NMO_OK) {
            object_index_clear_tables(index, flags);
            return status;
        }
    }

    if ((flags & NMO_INDEX_BUILD_GUID) != 0u) {
        nmo_status_t status = object_index_reset_table(
            index,
            &index->guid_index,
            sizeof(nmo_guid_t),
            NULL,
            NULL);
        if (status != NMO_OK) {
            object_index_clear_tables(index, flags);
            return status;
        }
    }

    return NMO_OK;
}

static nmo_status_t object_index_add_to_table(
    nmo_hash_table_t *table,
    const void *key,
    bool copy_name_key,
    nmo_object_t *object,
    size_t initial_capacity,
    nmo_allocator_t *allocator)
{
    object_array_t *arr = NULL;
    bool created_entry = false;
    if (table == NULL || key == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (!nmo_hash_table_lookup(table, key, &arr)) {
        arr = object_array_create(initial_capacity, allocator);
        if (arr == NULL) {
            return NMO_ERR_NOMEM;
        }
        if (copy_name_key) {
            /* The objects that carry a name come and go and are renamed, so the
               entry keeps its own copy of the name instead of borrowing the
               storage of the first one. */
            const char *name = *(const char *const *)key;
            const size_t size = strlen(name) + 1;
            arr->name = (char *)nmo_alloc(allocator, size, 1);
            if (arr->name == NULL) {
                object_array_dispose(&arr, allocator);
                return NMO_ERR_NOMEM;
            }
            memcpy(arr->name, name, size);
            key = &arr->name;
        }
        nmo_status_t insert_result = nmo_hash_table_insert(table, key, &arr);
        if (insert_result != NMO_OK) {
            object_array_dispose(&arr, allocator);
            return insert_result;
        }
        created_entry = true;
    }

    nmo_status_t add_result = object_array_add(arr, object, allocator);
    if (add_result != NMO_OK && created_entry) {
        (void)nmo_hash_table_remove(table, key);
    }
    return add_result;
}

static void object_index_remove_object_from_tables(
    nmo_object_index_t *index,
    nmo_object_t *object,
    uint32_t flags)
{
    if ((flags & NMO_INDEX_BUILD_CLASS) != 0u && index->class_index != NULL) {
        object_array_t *arr = NULL;
        if (nmo_hash_table_lookup(
                index->class_index, &object->class_id, &arr)) {
            (void)object_array_remove(arr, object->id, &index->allocator);
            if (arr != NULL && arr->count == 0) {
                (void)nmo_hash_table_remove(index->class_index, &object->class_id);
            }
        }
    }

    if ((flags & NMO_INDEX_BUILD_NAME) != 0u && index->name_index != NULL) {
        const char *name = nmo_object_get_name(object);
        if (name != NULL && name[0] != '\0') {
            object_array_t *arr = NULL;
            if (nmo_hash_table_lookup(index->name_index, &name, &arr)) {
                (void)object_array_remove(arr, object->id, &index->allocator);
                if (arr != NULL && arr->count == 0) {
                    (void)nmo_hash_table_remove(index->name_index, &name);
                }
            }
        }
    }

    if ((flags & NMO_INDEX_BUILD_GUID) != 0u && index->guid_index != NULL &&
        !nmo_guid_is_null(object->type_guid)) {
        object_array_t *arr = NULL;
        if (nmo_hash_table_lookup(
                index->guid_index, &object->type_guid, &arr)) {
            (void)object_array_remove(arr, object->id, &index->allocator);
            if (arr != NULL && arr->count == 0) {
                (void)nmo_hash_table_remove(index->guid_index, &object->type_guid);
            }
        }
    }
}

static nmo_status_t object_index_add_object_to_tables(
    nmo_object_index_t *index,
    nmo_object_t *object,
    uint32_t flags)
{
    uint32_t added_flags = 0;
    if ((flags & NMO_INDEX_BUILD_CLASS) != 0u && index->class_index != NULL) {
        nmo_status_t status = object_index_add_to_table(
            index->class_index,
            &object->class_id,
            false,
            object,
            8,
            &index->allocator);
        if (status != NMO_OK) {
            return status;
        }
        added_flags |= NMO_INDEX_BUILD_CLASS;
    }

    if ((flags & NMO_INDEX_BUILD_NAME) != 0u && index->name_index != NULL) {
        const char *name = nmo_object_get_name(object);
        if (name != NULL && name[0] != '\0') {
            nmo_status_t status = object_index_add_to_table(
                index->name_index,
                &name,
                true,
                object,
                4,
                &index->allocator);
            if (status != NMO_OK) {
                object_index_remove_object_from_tables(
                    index, object, added_flags);
                return status;
            }
            added_flags |= NMO_INDEX_BUILD_NAME;
        }
    }

    if ((flags & NMO_INDEX_BUILD_GUID) != 0u && index->guid_index != NULL &&
        !nmo_guid_is_null(object->type_guid)) {
        nmo_status_t status = object_index_add_to_table(
            index->guid_index,
            &object->type_guid,
            false,
            object,
            4,
            &index->allocator);
        if (status != NMO_OK) {
            object_index_remove_object_from_tables(index, object, added_flags);
            return status;
        }
        added_flags |= NMO_INDEX_BUILD_GUID;
    }

    return NMO_OK;
}

typedef struct object_index_build_ctx {
    nmo_object_index_t *index;
    uint32_t flags;
} object_index_build_ctx_t;

static nmo_status_t object_index_build_visitor(
    size_t object_index,
    nmo_object_t *object,
    void *user_data)
{
    (void)object_index;
    object_index_build_ctx_t *ctx = (object_index_build_ctx_t *)user_data;
    return object_index_add_object_to_tables(ctx->index, object, ctx->flags);
}

/* Save the exact position among duplicate names. The last removal transfers
 * the whole entry to the journal, including its owned key and capacity. */
void nmo_index_take_name(nmo_object_index_t *index, nmo_name_change_t *change)
{
    const char *name = change->object->name;
    object_array_t *arr = NULL;
    if (!index || !name || !*name ||
        !nmo_hash_table_lookup(index->name_index, &name, &arr)) return;
    for (size_t i = arr->count; i-- > 0;) {
        if (arr->objects[i] != change->object) continue;
        change->index_slot = i;
        if (arr->count == 1) {
            nmo_hash_table_take_entry(index->name_index, &name, &change->index_entry);
        } else {
            object_index_destroy_table(&arr->pos_map);
            memmove(arr->objects + i, arr->objects + i + 1,
                    (arr->count - i - 1) * sizeof(*arr->objects));
            arr->count--;
        }
        return;
    }
}

void nmo_index_dispose_name(nmo_object_index_t *index, nmo_name_change_t *change)
{
    if (change->index_entry) {
        object_array_dispose(&change->index_entry, &index->allocator);
        change->index_entry = NULL;
    }
}

void nmo_index_restore_name(nmo_object_index_t *index, nmo_name_change_t *change)
{
    /* A full rollback drops temporary tables before undoing their renames.
     * Cleanup still owns any entries detached from those tables. */
    if (!index || !index->name_index) return;
    nmo_name_change_t current = {.object = change->object};
    nmo_index_take_name(index, &current);
    nmo_index_dispose_name(index, &current);
    if (change->index_slot == SIZE_MAX) return;
    if (change->index_entry) {
        nmo_hash_table_restore_entry(index->name_index, &change->index_entry->name,
                                     &change->index_entry);
        change->index_entry = NULL;
    } else {
        object_array_t *arr = NULL;
        if (nmo_hash_table_lookup(index->name_index, &change->old_name, &arr)) {
            size_t i = change->index_slot;
            object_index_destroy_table(&arr->pos_map);
            memmove(arr->objects + i + 1, arr->objects + i,
                    (arr->count - i) * sizeof(*arr->objects));
            arr->objects[i] = change->object;
            ++arr->count;
        }
    }
}

/* A commit can rebuild the index before a later delete rejects the batch.
 * Preserve the incremental table the journal's saved slots belong to. */
nmo_index_tables_t nmo_index_detach_tables(nmo_object_index_t *index)
{
    if (!index) return (nmo_index_tables_t){0};
    nmo_index_tables_t saved = {
        index->class_index, index->name_index, index->guid_index, index->active_indexes
    };
    index->class_index = index->name_index = index->guid_index = NULL;
    index->active_indexes = 0;
    return saved;
}

void nmo_index_finish_rebuild(
    nmo_object_index_t *index, nmo_index_tables_t saved, bool commit)
{
    if (commit) {
        nmo_hash_table_destroy(saved.classes);
        nmo_hash_table_destroy(saved.names);
        nmo_hash_table_destroy(saved.guids);
    } else if (index) {
        object_index_clear_tables(index, NMO_INDEX_BUILD_ALL);
        index->class_index = saved.classes;
        index->name_index = saved.names;
        index->guid_index = saved.guids;
        index->active_indexes = saved.flags;
    }
}

/* ==================== Public API ==================== */

/**
 * Create object index
 */
nmo_object_index_t *nmo_object_index_create(
    nmo_object_repository_t *repo,
    nmo_arena_t *arena,
    const nmo_allocator_t *allocator
) {
    if (repo == NULL || arena == NULL) {
        return NULL;
    }

    nmo_allocator_t alloc = allocator ? *allocator : nmo_allocator_default();
    nmo_object_index_t *index = (nmo_object_index_t *)nmo_alloc(&alloc, sizeof(nmo_object_index_t), _Alignof(nmo_object_index_t));
    if (index == NULL) {
        return NULL;
    }

    index->repo = repo;
    index->arena = arena;
    index->allocator = alloc;
    index->active_indexes = 0;
    index->class_index = NULL;
    index->name_index = NULL;
    index->guid_index = NULL;
    index->last_query_result = NULL;
    index->last_query_count = 0;
    index->last_query_class = 0;

    return index;
}

/**
 * Destroy object index
 */
void nmo_object_index_destroy(nmo_object_index_t *index) {
    if (index == NULL) {
        return;
    }

    /* Destroy class index */
    if (index->class_index != NULL) {
        nmo_hash_table_destroy(index->class_index);
    }

    /* Destroy name index */
    if (index->name_index != NULL) {
        nmo_hash_table_destroy(index->name_index);
    }

    /* Destroy GUID index */
    if (index->guid_index != NULL) {
        nmo_hash_table_destroy(index->guid_index);
    }

    nmo_free(&index->allocator, index->last_query_result);
    nmo_free(&index->allocator, index);
}

/**
 * Build indexes
 */
nmo_status_t nmo_object_index_build(nmo_object_index_t *index, uint32_t flags) {
    if (index == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    flags &= NMO_INDEX_BUILD_ALL;
    if (flags == 0u) {
        return NMO_OK;
    }

    nmo_status_t status = object_index_prepare_build(index, flags);
    if (status != NMO_OK) {
        return status;
    }

    object_index_build_ctx_t ctx = {
        .index = index,
        .flags = flags
    };
    status = nmo_object_scan_repository(
        index->repo,
        object_index_build_visitor,
        &ctx,
        NULL);
    if (status != NMO_OK) {
        nmo_object_index_clear(index, flags);
        return status;
    }

    index->active_indexes |= flags;
    return NMO_OK;
}

/**
 * Rebuild indexes
 */
nmo_status_t nmo_object_index_rebuild(nmo_object_index_t *index, uint32_t flags) {
    if (index == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    /* Clear specified indexes */
    nmo_status_t result = nmo_object_index_clear(index, flags);
    if (result != NMO_OK) {
        return result;
    }

    /* Rebuild */
    return nmo_object_index_build(index, flags);
}

/**
 * Add object to indexes (incremental update)
 */
nmo_status_t nmo_object_index_add_object(
    nmo_object_index_t *index,
    nmo_object_t *object,
    uint32_t flags
) {
    if (index == NULL || object == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    return object_index_add_object_to_tables(index, object, flags);
}

/**
 * Remove object from indexes
 */
nmo_status_t nmo_object_index_remove_object(
    nmo_object_index_t *index,
    nmo_object_id_t object_id,
    uint32_t flags
) {
    if (index == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    /* Find the object first */
    nmo_object_t *object = nmo_object_repository_find_by_id(index->repo, object_id);
    if (object == NULL) {
        return NMO_ERR_NOT_FOUND;
    }

    object_index_remove_object_from_tables(index, object, flags);

    return NMO_OK;
}

/**
 * Clear indexes
 */
nmo_status_t nmo_object_index_clear(nmo_object_index_t *index, uint32_t flags) {
    if (index == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    object_index_clear_tables(index, flags);

    return NMO_OK;
}

uint32_t nmo_object_index_get_active_flags(const nmo_object_index_t *index) {
    if (index == NULL) {
        return 0;
    }
    return index->active_indexes;
}

/* ==================== Class ID Lookup ==================== */

/**
 * Get objects by class ID
 */
nmo_object_t **nmo_object_index_get_by_class(
    const nmo_object_index_t *index,
    nmo_class_id_t class_id,
    size_t *out_count
) {
    if (index == NULL || out_count == NULL) {
        return NULL;
    }

    *out_count = 0;

    /* Use index if available */
    if (index->class_index != NULL) {
        object_array_t *arr = NULL;
        if (nmo_hash_table_lookup(index->class_index, &class_id, &arr)) {
            *out_count = arr->count;
            return arr->objects;
        }
        return NULL;
    }

    /* Fall back to linear search */
    return nmo_object_repository_find_by_class(index->repo, class_id, out_count);
}

/**
 * Count objects by class ID
 */
size_t nmo_object_index_count_by_class(
    const nmo_object_index_t *index,
    nmo_class_id_t class_id
) {
    size_t count = 0;
    nmo_object_index_get_by_class(index, class_id, &count);
    return count;
}

/* ==================== Name Lookup ==================== */

/**
 * Find object by name (exact match)
 */
nmo_object_t *nmo_object_index_find_by_name(
    const nmo_object_index_t *index,
    const char *name,
    nmo_class_id_t class_id
) {
    if (index == NULL || name == NULL) {
        return NULL;
    }

    /* Use index if available */
    if (index->name_index != NULL) {
        object_array_t *arr = NULL;
        if (nmo_hash_table_lookup(index->name_index, &name, &arr)) {
            /* Filter by class if specified */
            if (class_id != 0) {
                for (size_t i = 0; i < arr->count; i++) {
                    if (arr->objects[i]->class_id == class_id) {
                        return arr->objects[i];
                    }
                }
                return NULL;
            }
            /* Return first match */
            return arr->count > 0 ? arr->objects[0] : NULL;
        }
        return NULL;
    }

    /* Fall back to repository search */
    return nmo_object_repository_find_by_name(index->repo, name);
}

/**
 * Get all objects with a specific name
 */
nmo_object_t **nmo_object_index_get_by_name_all(
    const nmo_object_index_t *index,
    const char *name,
    nmo_class_id_t class_id,
    size_t *out_count
) {
    if (index == NULL || name == NULL || out_count == NULL) {
        return NULL;
    }

    *out_count = 0;

    if (index->name_index != NULL) {
        object_array_t *arr = NULL;
        if (nmo_hash_table_lookup(index->name_index, &name, &arr)) {
            /* No class filter */
            if (class_id == 0) {
                *out_count = arr->count;
                return arr->objects;
            }

            /* Filter by class - need to build temporary array */
            /* This is a simplified implementation - could be optimized */
            size_t matching = 0;
            for (size_t i = 0; i < arr->count; i++) {
                if (arr->objects[i]->class_id == class_id) {
                    matching++;
                }
            }

            if (matching == 0) {
                return NULL;
            }

            /* Allocate result array (owned by index, freed on next filtered query or destroy) */
            nmo_object_index_t *mutable_index = (nmo_object_index_t *)index;
            nmo_free(&mutable_index->allocator, mutable_index->last_query_result);
            mutable_index->last_query_result = NULL;
            mutable_index->last_query_count = 0;
            mutable_index->last_query_class = class_id;

            nmo_object_t **result = (nmo_object_t **)nmo_alloc(&mutable_index->allocator, matching * sizeof(nmo_object_t *), _Alignof(nmo_object_t *));
            if (result == NULL) {
                return NULL;
            }

            size_t idx = 0;
            for (size_t i = 0; i < arr->count; i++) {
                if (arr->objects[i]->class_id == class_id) {
                    result[idx++] = arr->objects[i];
                }
            }

            *out_count = matching;
            mutable_index->last_query_result = result;
            mutable_index->last_query_count = matching;
            return result;
        }
    }

    return NULL;
}

/**
 * Find object by name (case-insensitive)
 */
nmo_object_t *nmo_object_index_find_by_name_fuzzy(
    const nmo_object_index_t *index,
    const char *name,
    nmo_class_id_t class_id
) {
    if (index == NULL || name == NULL) {
        return NULL;
    }

    /* Linear search with case-insensitive comparison */
    size_t obj_count = nmo_object_repository_get_count(index->repo);

    for (size_t i = 0; i < obj_count; i++) {
        nmo_object_t *object = nmo_object_repository_get_by_index(index->repo, i);
        if (object == NULL) {
            continue;
        }
        const char *obj_name = nmo_object_get_name(object);
        if (obj_name != NULL && strcasecmp_portable(obj_name, name) == 0) {
            if (class_id == 0 || object->class_id == class_id) {
                return object;
            }
        }
    }

    return NULL;
}

/* ==================== GUID Lookup ==================== */

/**
 * Find object by GUID
 */
nmo_object_t *nmo_object_index_find_by_guid(
    const nmo_object_index_t *index,
    nmo_guid_t guid
) {
    if (index == NULL) {
        return NULL;
    }

    if (nmo_guid_is_null(guid)) {
        return NULL;
    }

    /* Use index if available */
    if (index->guid_index != NULL) {
        object_array_t *arr = NULL;
        if (nmo_hash_table_lookup(index->guid_index, &guid, &arr)) {
            return arr->count > 0 ? arr->objects[0] : NULL;
        }
        return NULL;
    }

    /* Fall back to linear search */
    size_t obj_count = nmo_object_repository_get_count(index->repo);

    for (size_t i = 0; i < obj_count; i++) {
        nmo_object_t *object = nmo_object_repository_get_by_index(index->repo, i);
        if (object != NULL && nmo_guid_equals(object->type_guid, guid)) {
            return object;
        }
    }

    return NULL;
}

/**
 * Get all objects with a specific GUID
 */
nmo_object_t **nmo_object_index_get_by_guid_all(
    const nmo_object_index_t *index,
    nmo_guid_t guid,
    size_t *out_count
) {
    if (index == NULL || out_count == NULL) {
        return NULL;
    }

    *out_count = 0;

    if (nmo_guid_is_null(guid)) {
        return NULL;
    }

    if (index->guid_index != NULL) {
        object_array_t *arr = NULL;
        if (nmo_hash_table_lookup(index->guid_index, &guid, &arr)) {
            *out_count = arr->count;
            return arr->objects;
        }
    }

    return NULL;
}

/* ==================== Statistics ==================== */

/**
 * Get index statistics
 */
nmo_status_t nmo_object_index_get_stats(
    const nmo_object_index_t *index,
    nmo_index_stats_t *stats
) {
    if (index == NULL || stats == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    memset(stats, 0, sizeof(nmo_index_stats_t));

    stats->total_objects = nmo_object_repository_get_count(index->repo);

    if (index->class_index != NULL) {
        stats->class_index_entries = nmo_hash_table_size(index->class_index);
    }

    if (index->name_index != NULL) {
        stats->name_index_entries = nmo_hash_table_size(index->name_index);
    }

    if (index->guid_index != NULL) {
        stats->guid_index_entries = nmo_hash_table_size(index->guid_index);
    }

    /* Approximate memory usage */
    stats->memory_usage = sizeof(nmo_object_index_t);
    stats->memory_usage += stats->class_index_entries * (sizeof(nmo_class_id_t) + sizeof(object_array_t *));
    stats->memory_usage += stats->name_index_entries * (sizeof(char *) + sizeof(object_array_t *));
    stats->memory_usage += stats->guid_index_entries * (sizeof(nmo_guid_t) + sizeof(object_array_t *));

    return NMO_OK;
}

/**
 * Check if class index is built
 */
int nmo_object_index_has_class_index(const nmo_object_index_t *index) {
    return index != NULL && index->class_index != NULL;
}

/**
 * Check if name index is built
 */
int nmo_object_index_has_name_index(const nmo_object_index_t *index) {
    return index != NULL && index->name_index != NULL;
}

/**
 * Check if GUID index is built
 */
int nmo_object_index_has_guid_index(const nmo_object_index_t *index) {
    return index != NULL && index->guid_index != NULL;
}
