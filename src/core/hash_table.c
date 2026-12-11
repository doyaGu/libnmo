/**
 * @file hash_table.c
 * @brief Generic hash table implementation with linear probing
 */

#include "hash_table_internal.h"
#include "core/nmo_utils.h"
#include "core/nmo_error.h"
#include <string.h>
#include <stddef.h>

#define DEFAULT_INITIAL_CAPACITY 16u

static inline size_t nmo_hash_table_load_limit(size_t capacity) {
    return (capacity / 10u) * 7u + ((capacity % 10u) * 7u) / 10u;
}

typedef enum nmo_hash_entry_state {
    NMO_HASH_ENTRY_EMPTY = 0,
    NMO_HASH_ENTRY_TOMBSTONE = 1,
    /* An occupied slot holds this bit and seven bits of its key's hash, so
     * a probe compares keys (a strcmp for string keys) only where those bits
     * match. */
    NMO_HASH_ENTRY_OCCUPIED = 0x80
} nmo_hash_entry_state_t;

static inline int nmo_hash_slot_occupied(uint8_t state) {
    return (state & NMO_HASH_ENTRY_OCCUPIED) != 0;
}

/* The state of a slot that holds a key with this hash. The index takes the
 * low bits of the hash; these come from higher ones. */
static inline uint8_t nmo_hash_slot_tag(size_t hash) {
    return (uint8_t)(NMO_HASH_ENTRY_OCCUPIED | ((hash >> 25) & 0x7Fu));
}

struct nmo_hash_table {
    nmo_allocator_t allocator;
    size_t key_size;
    size_t value_size;
    size_t capacity;
    size_t count;
    size_t tombstones;
    uint8_t *states;
    uint8_t *keys;
    uint8_t *values;
    nmo_hash_func_t hash_func;
    nmo_key_compare_func_t compare_func;
    nmo_container_lifecycle_t key_lifecycle;
    nmo_container_lifecycle_t value_lifecycle;
};

static int nmo_hash_table_default_compare(const void *a, const void *b, size_t size) {
    return memcmp(a, b, size);
}

static void nmo_hash_table_copy_key(const nmo_hash_table_t *table, void *dest, const void *src) {
    if (table->key_lifecycle.copy) {
        nmo_container_copy_element(&table->key_lifecycle, dest, src, table->key_size);
    } else {
        memcpy(dest, src, table->key_size);
    }
}

static void nmo_hash_table_copy_value(const nmo_hash_table_t *table, void *dest, const void *src) {
    if (table->value_lifecycle.copy) {
        nmo_container_copy_element(&table->value_lifecycle, dest, src, table->value_size);
    } else {
        memcpy(dest, src, table->value_size);
    }
}

static void nmo_hash_table_move_key(nmo_hash_table_t *table, void *dest, void *src) {
    if (table->key_lifecycle.move) {
        nmo_container_move_element(&table->key_lifecycle, dest, src, table->key_size);
    } else {
        memmove(dest, src, table->key_size);
    }
}

static void nmo_hash_table_move_value(nmo_hash_table_t *table, void *dest, void *src) {
    if (table->value_lifecycle.move) {
        nmo_container_move_element(&table->value_lifecycle, dest, src, table->value_size);
    } else {
        memmove(dest, src, table->value_size);
    }
}

static size_t nmo_hash_table_next_capacity(size_t min_capacity) {
    size_t capacity = DEFAULT_INITIAL_CAPACITY;
    if (capacity < min_capacity) {
        while (capacity < min_capacity) {
            if (capacity > SIZE_MAX / 2) {
                return 0;
            }
            capacity <<= 1;
        }
    }
    if (capacity == 0) {
        capacity = DEFAULT_INITIAL_CAPACITY;
    }
    return capacity;
}

static int nmo_hash_table_allocate_storage(nmo_hash_table_t *table, size_t capacity) {
    if (capacity == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (table->key_size != 0 && capacity > SIZE_MAX / table->key_size) {
        return NMO_ERR_NOMEM;
    }
    if (table->value_size != 0 && capacity > SIZE_MAX / table->value_size) {
        return NMO_ERR_NOMEM;
    }

    size_t key_bytes = capacity * table->key_size;
    size_t value_bytes = capacity * table->value_size;

    /* No allocation after one fails: each that succeeded is freed and the table keeps its storage */
    uint8_t *states = (uint8_t *)nmo_alloc(&table->allocator,
        capacity * sizeof(uint8_t),
        1);
    if (states == NULL) {
        return NMO_ERR_NOMEM;
    }
    uint8_t *keys = (uint8_t *)nmo_alloc(&table->allocator, key_bytes,
        nmo_elem_alignment(table->key_size));
    if (keys == NULL) {
        nmo_free(&table->allocator, states);
        return NMO_ERR_NOMEM;
    }
    uint8_t *values = (uint8_t *)nmo_alloc(&table->allocator, value_bytes,
        nmo_elem_alignment(table->value_size));
    if (values == NULL) {
        nmo_free(&table->allocator, keys);
        nmo_free(&table->allocator, states);
        return NMO_ERR_NOMEM;
    }

    memset(states, NMO_HASH_ENTRY_EMPTY, capacity);

    table->states = states;
    table->keys = keys;
    table->values = values;
    table->capacity = capacity;
    table->count = 0;
    table->tombstones = 0;
    return NMO_OK;
}

static nmo_status_t nmo_hash_table_place_entry(nmo_hash_table_t *table, const void *key, const void *value);

static int nmo_hash_table_rehash_internal(nmo_hash_table_t *table, size_t new_capacity) {
    uint8_t *old_states = table->states;
    uint8_t *old_keys = table->keys;
    uint8_t *old_values = table->values;
    size_t old_capacity = table->capacity;
    size_t old_count = table->count;
    size_t old_tombstones = table->tombstones;

    int alloc_result = nmo_hash_table_allocate_storage(table, new_capacity);
    if (alloc_result != NMO_OK) {
        table->states = old_states;
        table->keys = old_keys;
        table->values = old_values;
        table->capacity = old_capacity;
        table->count = old_count;
        table->tombstones = old_tombstones;
        return alloc_result;
    }

    if (old_states != NULL) {
        table->count = 0;
        table->tombstones = 0;
        for (size_t i = 0; i < old_capacity; ++i) {
            if (nmo_hash_slot_occupied(old_states[i])) {
                const void *key_ptr = old_keys + (i * table->key_size);
                const void *value_ptr = old_values + (i * table->value_size);
                nmo_status_t place_result = nmo_hash_table_place_entry(table, key_ptr, value_ptr);
                if (place_result != NMO_OK) {
                    /* Restore old state on failure */
                    nmo_free(&table->allocator, table->states);
                    nmo_free(&table->allocator, table->keys);
                    nmo_free(&table->allocator, table->values);
                    table->states = old_states;
                    table->keys = old_keys;
                    table->values = old_values;
                    table->capacity = old_capacity;
                    table->count = old_count;
                    table->tombstones = old_tombstones;
                    return (int)place_result;
                }
            }
        }
    }

    if (old_states != NULL) {
        nmo_free(&table->allocator, old_states);
    }
    if (old_keys != NULL) {
        nmo_free(&table->allocator, old_keys);
    }
    if (old_values != NULL) {
        nmo_free(&table->allocator, old_values);
    }

    return NMO_OK;
}

static int nmo_hash_table_should_grow(const nmo_hash_table_t *table) {
    size_t limit = nmo_hash_table_load_limit(table->capacity);
    return table->count >= limit || table->tombstones >= limit - table->count;
}

static int nmo_hash_table_find_slot(const nmo_hash_table_t *table,
                                    const void *key,
                                    int *found,
                                    uint8_t *out_tag) {
    size_t mask = table->capacity - 1;
    size_t hash = table->hash_func ? table->hash_func(key, table->key_size)
                                   : nmo_hash_fnv1a(key, table->key_size);
    const uint8_t tag = nmo_hash_slot_tag(hash);
    if (out_tag != NULL) {
        *out_tag = tag;
    }
    size_t index = hash & mask;
    ptrdiff_t tombstone_index = -1;

    for (size_t probes = 0; probes < table->capacity; ++probes) {
        uint8_t state = table->states[index];
        if (state == NMO_HASH_ENTRY_EMPTY) {
            *found = 0;
            return tombstone_index >= 0 ? (int)tombstone_index : (int)index;
        }

        if (nmo_hash_slot_occupied(state)) {
            if (state == tag) {
                const void *existing_key = table->keys + (index * table->key_size);
                if (table->compare_func(existing_key, key, table->key_size) == 0) {
                    *found = 1;
                    return (int)index;
                }
            }
        } else if (tombstone_index < 0) {
            tombstone_index = (ptrdiff_t)index;
        }

        index = (index + 1) & mask;
    }

    *found = 0;
    return tombstone_index >= 0 ? (int)tombstone_index : -1;
}

static nmo_status_t nmo_hash_table_place_entry(nmo_hash_table_t *table, const void *key, const void *value) {
    int found = 0;
    uint8_t tag = 0;
    int slot = nmo_hash_table_find_slot(table, key, &found, &tag);
    if (slot < 0) {
        return NMO_ERR_INVALID_STATE;
    }

    uint8_t *key_dest = table->keys + ((size_t)slot * table->key_size);
    uint8_t *value_dest = table->values + ((size_t)slot * table->value_size);
    nmo_hash_table_move_key(table, key_dest, (void *)key);
    nmo_hash_table_move_value(table, value_dest, (void *)value);
    table->states[slot] = tag;
    table->count++;
    return NMO_OK;
}

static void nmo_hash_table_dispose_entry(nmo_hash_table_t *table, size_t index) {
    if (table->value_lifecycle.dispose) {
        void *value_ptr = table->values + (index * table->value_size);
        table->value_lifecycle.dispose(value_ptr, table->value_lifecycle.user_data);
    }
    if (table->key_lifecycle.dispose) {
        void *key_ptr = table->keys + (index * table->key_size);
        table->key_lifecycle.dispose(key_ptr, table->key_lifecycle.user_data);
    }
}

nmo_hash_table_t *nmo_hash_table_create(
    const nmo_allocator_t *allocator,
    size_t key_size,
    size_t value_size,
    size_t initial_capacity,
    nmo_hash_func_t hash_func,
    nmo_key_compare_func_t compare_func
) {
    if (key_size == 0 || value_size == 0) {
        return NULL;
    }

    nmo_allocator_t effective_allocator =
        allocator ? *allocator : nmo_allocator_default();

    nmo_hash_table_t *table = (nmo_hash_table_t *)nmo_alloc(
        &effective_allocator,
        sizeof(nmo_hash_table_t),
        nmo_elem_alignment(sizeof(nmo_hash_table_t)));
    if (table == NULL) {
        return NULL;
    }

    memset(table, 0, sizeof(*table));
    table->allocator = effective_allocator;
    table->key_size = key_size;
    table->value_size = value_size;
    table->hash_func = hash_func ? hash_func : nmo_hash_fnv1a;
    table->compare_func = compare_func ? compare_func : nmo_hash_table_default_compare;
    table->key_lifecycle.init = NULL;
    table->key_lifecycle.reset = NULL;
    table->key_lifecycle.copy = NULL;
    table->key_lifecycle.move = NULL;
    table->key_lifecycle.dispose = NULL;
    table->key_lifecycle.user_data = NULL;
    table->value_lifecycle.init = NULL;
    table->value_lifecycle.reset = NULL;
    table->value_lifecycle.copy = NULL;
    table->value_lifecycle.move = NULL;
    table->value_lifecycle.dispose = NULL;
    table->value_lifecycle.user_data = NULL;

    size_t capacity = initial_capacity > 0
        ? nmo_hash_table_next_capacity(initial_capacity)
        : DEFAULT_INITIAL_CAPACITY;
    if (capacity == 0) {
        nmo_free(&table->allocator, table);
        return NULL;
    }

    if (nmo_hash_table_allocate_storage(table, capacity) != NMO_OK) {
        nmo_free(&table->allocator, table);
        return NULL;
    }

    return table;
}

void nmo_hash_table_destroy(nmo_hash_table_t *table) {
    if (table == NULL) {
        return;
    }

    nmo_allocator_t allocator = table->allocator;

    nmo_hash_table_clear(table);

    if (table->states != NULL) {
        nmo_free(&allocator, table->states);
    }
    if (table->keys != NULL) {
        nmo_free(&allocator, table->keys);
    }
    if (table->values != NULL) {
        nmo_free(&allocator, table->values);
    }

    nmo_free(&allocator, table);
}

void nmo_hash_table_set_lifecycle(nmo_hash_table_t *table,
                                  const nmo_container_lifecycle_t *key_lifecycle,
                                  const nmo_container_lifecycle_t *value_lifecycle) {
    if (table == NULL) {
        return;
    }

    if (key_lifecycle) {
        table->key_lifecycle = *key_lifecycle;
    } else {
        table->key_lifecycle.init = NULL;
        table->key_lifecycle.reset = NULL;
        table->key_lifecycle.copy = NULL;
        table->key_lifecycle.move = NULL;
        table->key_lifecycle.dispose = NULL;
        table->key_lifecycle.user_data = NULL;
    }

    if (value_lifecycle) {
        table->value_lifecycle = *value_lifecycle;
    } else {
        table->value_lifecycle.init = NULL;
        table->value_lifecycle.reset = NULL;
        table->value_lifecycle.copy = NULL;
        table->value_lifecycle.move = NULL;
        table->value_lifecycle.dispose = NULL;
        table->value_lifecycle.user_data = NULL;
    }
}

/* Inserts an entry; an equal key keeps its slot and takes the new value, and
 * with replace_key the new key as well. */
static nmo_status_t nmo_hash_table_store(nmo_hash_table_t *table,
                                         const void *key,
                                         const void *value,
                                         int replace_key, int can_grow) {
    if (table == NULL || key == NULL || value == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid hash table insert arguments");
    }

    if (table->capacity == 0) {
        size_t new_capacity = nmo_hash_table_next_capacity(DEFAULT_INITIAL_CAPACITY);
        int result = nmo_hash_table_rehash_internal(table, new_capacity);
        if (result != NMO_OK) {
            NMO_RETURN_ERROR(result, NMO_SEVERITY_ERROR, "Failed to grow hash table");
        }
    }

    if (can_grow && nmo_hash_table_should_grow(table)) {
        size_t new_capacity = table->capacity;
        if (table->count >= table->capacity / 2u) {
            new_capacity = table->capacity << 1;
            if (new_capacity == 0 || new_capacity <= table->capacity) {
                NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Hash table capacity overflow");
            }
        }
        int result = nmo_hash_table_rehash_internal(table, new_capacity);
        if (result != NMO_OK) {
            NMO_RETURN_ERROR(result, NMO_SEVERITY_ERROR, "Failed to rehash hash table");
        }
    }

    int found = 0;
    uint8_t tag = 0;
    int slot = nmo_hash_table_find_slot(table, key, &found, &tag);
    if (slot < 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Failed to find hash table slot");
    }

    uint8_t *value_dest = table->values + ((size_t)slot * table->value_size);
    if (found && replace_key) {
        uint8_t *key_dest = table->keys + ((size_t)slot * table->key_size);
        if (table->key_lifecycle.dispose) {
            table->key_lifecycle.dispose(key_dest, table->key_lifecycle.user_data);
        }
        nmo_hash_table_copy_key(table, key_dest, key);
    }
    if (found) {
        if (table->value_lifecycle.reset == NULL &&
            table->value_lifecycle.dispose == NULL &&
            table->value_lifecycle.copy == NULL) {
            memcpy(value_dest, value, table->value_size);
            NMO_RETURN_OK();
        }

        if (table->value_lifecycle.reset) {
            nmo_container_reset_element(&table->value_lifecycle, value_dest, table->value_size);
        } else if (table->value_lifecycle.dispose) {
            table->value_lifecycle.dispose(value_dest, table->value_lifecycle.user_data);
            memset(value_dest, 0, table->value_size);
        } else {
            memset(value_dest, 0, table->value_size);
        }
        nmo_hash_table_copy_value(table, value_dest, value);
        NMO_RETURN_OK();
    }

    uint8_t *key_dest = table->keys + ((size_t)slot * table->key_size);
    nmo_hash_table_copy_key(table, key_dest, key);
    nmo_hash_table_copy_value(table, value_dest, value);
    if (table->states[slot] == NMO_HASH_ENTRY_TOMBSTONE && table->tombstones > 0) {
        table->tombstones--;
    }
    table->states[slot] = tag;
    table->count++;
    NMO_RETURN_OK();
}

nmo_status_t nmo_hash_table_insert(nmo_hash_table_t *table, const void *key, const void *value) {
    return nmo_hash_table_store(table, key, value, 0, 1);
}

nmo_status_t nmo_hash_table_replace(nmo_hash_table_t *table, const void *key, const void *value) {
    return nmo_hash_table_store(table, key, value, 1, 1);
}

nmo_status_t nmo_hash_table_restore_entry(
    nmo_hash_table_t *table, const void *key, const void *value) {
    if (!table || !table->capacity) return NMO_ERR_INVALID_STATE;
    return nmo_hash_table_store(table, key, value, 1, 0);
}

nmo_status_t nmo_hash_table_get(const nmo_hash_table_t *table, const void *key, void *value_out) {
    if (table == NULL || key == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid hash table get arguments");
    }

    int found = 0;
    int slot = nmo_hash_table_find_slot(table, key, &found, NULL);
    if (slot < 0 || !found) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_INFO, "Key not found");
    }

    if (value_out != NULL) {
        nmo_hash_table_copy_value(table,
                                  value_out,
                                  table->values + ((size_t)slot * table->value_size));
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_hash_table_take_entry(nmo_hash_table_t *table, const void *key, void *value) {
    if (table == NULL || key == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid hash table remove arguments");
    }

    int found = 0;
    int slot = nmo_hash_table_find_slot(table, key, &found, NULL);
    if (slot < 0 || !found) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_INFO, "Key not found");
    }

    if (value != NULL) {
        memcpy(value, table->values + (size_t)slot * table->value_size, table->value_size);
    } else {
        nmo_hash_table_dispose_entry(table, (size_t)slot);
    }
    table->states[slot] = NMO_HASH_ENTRY_TOMBSTONE;
    table->tombstones++;
    if (table->count > 0) {
        table->count--;
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_hash_table_remove(nmo_hash_table_t *table, const void *key) {
    return nmo_hash_table_take_entry(table, key, NULL);
}

int nmo_hash_table_lookup(const nmo_hash_table_t *table, const void *key, void *value_out) {
    /* A query: a missing key is an answer, not an error to record. */
    if (table == NULL || key == NULL || table->capacity == 0) {
        return 0;
    }
    int found = 0;
    int slot = nmo_hash_table_find_slot(table, key, &found, NULL);
    if (slot < 0 || !found) {
        return 0;
    }
    if (value_out != NULL) {
        nmo_hash_table_copy_value(table,
                                  value_out,
                                  table->values + ((size_t)slot * table->value_size));
    }
    return 1;
}

int nmo_hash_table_contains(const nmo_hash_table_t *table, const void *key) {
    return nmo_hash_table_lookup(table, key, NULL);
}

size_t nmo_hash_table_get_count(const nmo_hash_table_t *table) {
    return table ? table->count : 0;
}

size_t nmo_hash_table_get_capacity(const nmo_hash_table_t *table) {
    return table ? table->capacity : 0;
}

nmo_status_t nmo_hash_table_reserve(nmo_hash_table_t *table, size_t capacity) {
    if (table == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid hash table reserve arguments");
    }
    if (capacity <= table->capacity) {
        NMO_RETURN_OK();
    }

    size_t target = nmo_hash_table_next_capacity(capacity);
    if (target == 0) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Invalid hash table reserve capacity");
    }

    int result = nmo_hash_table_rehash_internal(table, target);
    if (result != NMO_OK) {
        NMO_RETURN_ERROR(result, NMO_SEVERITY_ERROR, "Failed to reserve hash table capacity");
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_hash_table_rehash(nmo_hash_table_t *table, size_t capacity) {
    if (table == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid hash table rehash arguments");
    }

    if (capacity < table->count) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Rehash capacity smaller than count");
    }

    size_t target = nmo_hash_table_next_capacity(capacity);
    if (target == 0) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Hash table rehash capacity overflow");
    }

    int result = nmo_hash_table_rehash_internal(table, target);
    if (result != NMO_OK) {
        NMO_RETURN_ERROR(result, NMO_SEVERITY_ERROR, "Failed to rehash hash table");
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_hash_table_resize(nmo_hash_table_t *table, size_t capacity) {
    return nmo_hash_table_rehash(table, capacity);
}

float nmo_hash_table_load_factor(const nmo_hash_table_t *table) {
    if (table == NULL || table->capacity == 0) {
        return 0.0f;
    }
    return (float)table->count / (float)table->capacity;
}

void nmo_hash_table_clear(nmo_hash_table_t *table) {
    if (table == NULL || table->states == NULL) {
        return;
    }

    if (table->key_lifecycle.dispose == NULL &&
        table->value_lifecycle.dispose == NULL) {
        memset(table->states, NMO_HASH_ENTRY_EMPTY, table->capacity);
        table->count = 0;
        table->tombstones = 0;
        return;
    }

    for (size_t i = 0; i < table->capacity; ++i) {
        if (nmo_hash_slot_occupied(table->states[i])) {
            nmo_hash_table_dispose_entry(table, i);
        }
        table->states[i] = NMO_HASH_ENTRY_EMPTY;
    }
    table->count = 0;
    table->tombstones = 0;
}

void nmo_hash_table_iterate(const nmo_hash_table_t *table,
                            nmo_hash_table_iterator_func_t func,
                            void *user_data) {
    if (table == NULL || func == NULL) {
        return;
    }

    for (size_t i = 0; i < table->capacity; ++i) {
        if (nmo_hash_slot_occupied(table->states[i])) {
            void *value_ptr = table->values + (i * table->value_size);
            const void *key_ptr = table->keys + (i * table->key_size);
            if (!func(key_ptr, value_ptr, user_data)) {
                break;
            }
        }
    }
}
