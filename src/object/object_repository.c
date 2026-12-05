/**
 * @file object_repository.c
 * @brief Object repository implementation with generic hash tables
 */

#include "object/nmo_object_repository.h"
#include "object/nmo_object_index.h"
#include "format/nmo_object.h"
#include "core/nmo_array.h"
#include "core/nmo_indexed_map.h"
#include "core/nmo_hash_table.h"
#include "core/nmo_hash.h"
#include "core/nmo_container_lifecycle.h"
#include "core/nmo_error.h"
#include <string.h>

#define INITIAL_CAPACITY 64
// Forward declaration for private helper
static nmo_object_id_t nmo_object_repository_allocate_id(nmo_object_repository_t *repo);

typedef struct nmo_object_repository_mutation_observer {
    nmo_object_repository_mutation_fn callback;
    void *user_data;
} nmo_object_repository_mutation_observer_t;

typedef struct repository_entry {
    nmo_object_t *object;
    uint64_t generation;
} repository_entry_t;

typedef struct repo_obj_bucket {
    nmo_object_t *primary;
    nmo_object_t **extras;
    size_t extra_count;
    size_t extra_capacity;
} repo_obj_bucket_t;

/**
 * Object repository structure
 */
typedef struct nmo_object_repository {
    nmo_allocator_t base_allocator;
    nmo_allocator_t allocator;
    nmo_allocator_debug_t allocator_debug;

    /* ID indexed map (provides both hash lookup and iteration) */
    nmo_arena_t *id_arena;
    nmo_indexed_map_t *id_map; /* nmo_object_id_t -> repository_entry_t */
    uint64_t last_generation; /* survives clear and runtime ID reuse */

    /* Name hash table (for name lookup only) */
    nmo_hash_table_t *name_table; /* const char* -> repo_obj_bucket_t */

    /* File ID hash table (for original CK_ID lookup) */
    nmo_hash_table_t *file_id_table; /* nmo_object_id_t -> repo_obj_bucket_t */

    /* Lossless unresolved-reference tokens. */
    nmo_hash_table_t *unresolved_raw_to_token; /* raw file ID -> runtime token */
    nmo_hash_table_t *unresolved_token_to_raw; /* runtime token -> raw file ID */
    nmo_object_id_t next_unresolved_token;
    nmo_ref_tokens_t ref_tokens;               /* the two tables above, for the chunk code */

    /* Runtime ID allocator */
    nmo_object_id_t next_runtime_id;

    /* Optional attached index for incremental maintenance */
    nmo_object_index_t *attached_index;

    nmo_array_t mutation_observers; /* nmo_object_repository_mutation_observer_t */


    /* Scratch arrays for query results (caller must not free).
     * OWNERSHIP: repo allocator, valid until next query or destroy.
     */
    nmo_object_t **scratch_all;
    size_t scratch_all_capacity;
    nmo_object_t **scratch_class;
    size_t scratch_class_capacity;
} nmo_object_repository_t;

static nmo_status_t nmo_object_repository_ref_tokens_intern(
    void *owner,
    nmo_object_id_t raw_id,
    nmo_object_id_t *out_token)
{
    return nmo_object_repository_intern_unresolved_ref(
        (nmo_object_repository_t *)owner, raw_id, out_token);
}

static bool nmo_object_repository_ref_tokens_get_raw(
    const void *owner,
    nmo_object_id_t token,
    nmo_object_id_t *out_raw_id)
{
    return nmo_object_repository_get_unresolved_ref_raw(
        (const nmo_object_repository_t *)owner, token, out_raw_id);
}

static void nmo_object_repository_dispose_object_ptr(void *element, void *user_data) {
    (void)user_data;
    if (element == NULL) {
        return;
    }

    nmo_object_t *obj = ((repository_entry_t *)element)->object;
    if (obj != NULL) {
        nmo_object_destroy(obj);
    }
}

static void nmo_object_repository_set_owning_lifecycle(nmo_object_repository_t *repo) {
    if (repo == NULL || repo->id_map == NULL) {
        return;
    }

    nmo_container_lifecycle_t value_lifecycle = NMO_CONTAINER_LIFECYCLE_INIT;
    value_lifecycle.dispose = nmo_object_repository_dispose_object_ptr;
    nmo_indexed_map_set_lifecycle(repo->id_map, NULL, &value_lifecycle);
}

static int nmo_object_repository_remove_without_dispose(
    nmo_object_repository_t *repo,
    nmo_object_id_t id
) {
    if (repo == NULL || repo->id_map == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    /* Temporarily disable value disposal so rollback keeps caller ownership. */
    nmo_container_lifecycle_t non_owning = NMO_CONTAINER_LIFECYCLE_INIT;
    nmo_indexed_map_set_lifecycle(repo->id_map, NULL, &non_owning);
    nmo_status_t remove_result = nmo_indexed_map_remove(repo->id_map, &id);
    nmo_object_repository_set_owning_lifecycle(repo);
    return remove_result;
}

static int nmo_object_repository_scratch_reserve(
    nmo_object_repository_t *repo,
    nmo_object_t ***scratch,
    size_t *capacity,
    size_t required
) {
    if (repo == NULL || scratch == NULL || capacity == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (required <= *capacity) {
        return NMO_OK;
    }

    if (required > SIZE_MAX / sizeof(nmo_object_t *)) {
        return NMO_ERR_NOMEM;
    }

    size_t new_capacity = required;
    nmo_object_t **new_buf = (nmo_object_t **)nmo_alloc(
        &repo->allocator,
        new_capacity * sizeof(nmo_object_t *),
        _Alignof(nmo_object_t *)
    );
    if (new_buf == NULL) {
        return NMO_ERR_NOMEM;
    }

    if (*scratch != NULL && *capacity > 0) {
        size_t copy_count = (*capacity < new_capacity) ? *capacity : new_capacity;
        memcpy(new_buf, *scratch, copy_count * sizeof(nmo_object_t *));
        nmo_free(&repo->allocator, *scratch);
    }

    *scratch = new_buf;
    *capacity = new_capacity;
    return NMO_OK;
}

static uint32_t nmo_object_repository_get_active_index_flags(
    const nmo_object_repository_t *repo
) {
    if (repo == NULL || repo->attached_index == NULL) {
        return 0;
    }
    return nmo_object_index_get_active_flags(repo->attached_index);
}

static int nmo_object_repository_notify_add(
    nmo_object_repository_t *repo,
    nmo_object_t *obj
) {
    uint32_t flags = nmo_object_repository_get_active_index_flags(repo);
    if (flags == 0) {
        return NMO_OK;
    }
    return nmo_object_index_add_object(repo->attached_index, obj, flags);
}

static int nmo_object_repository_notify_remove(
    nmo_object_repository_t *repo,
    nmo_object_id_t id
) {
    uint32_t flags = nmo_object_repository_get_active_index_flags(repo);
    if (flags == 0) {
        return NMO_OK;
    }
    return nmo_object_index_remove_object(repo->attached_index, id, flags);
}

static int repo_bucket_free_extra_cb(const void *key, void *value, void *user_data) {
    (void)key;
    nmo_object_repository_t *repo = (nmo_object_repository_t *)user_data;
    repo_obj_bucket_t *bucket = (repo_obj_bucket_t *)value;
    if (bucket != NULL && bucket->extras != NULL) {
        nmo_free(&repo->allocator, bucket->extras);
        bucket->extras = NULL;
        bucket->extra_count = 0u;
        bucket->extra_capacity = 0u;
    }
    return 1;
}

static void repo_bucket_table_free_extras(nmo_object_repository_t *repo,
                                          nmo_hash_table_t *table) {
    if (repo == NULL || table == NULL) {
        return;
    }
    nmo_hash_table_iterate(table, repo_bucket_free_extra_cb, repo);
}

static nmo_status_t repo_bucket_link(nmo_object_repository_t *repo,
                                     nmo_hash_table_t *table,
                                     const void *key,
                                     nmo_object_t *obj,
                                     bool replace_key) {
    repo_obj_bucket_t bucket;
    memset(&bucket, 0, sizeof(bucket));
    if (!nmo_hash_table_lookup(table, key, &bucket)) {
        bucket.primary = obj;
        return replace_key
            ? nmo_hash_table_replace(table, key, &bucket)
            : nmo_hash_table_insert(table, key, &bucket);
    }

    if (bucket.primary == obj) {
        return NMO_OK;
    }

    nmo_object_t **old_extras = bucket.extras;
    nmo_object_t **new_extras = NULL;
    if (bucket.extra_count >= bucket.extra_capacity) {
        size_t new_cap = bucket.extra_capacity > 0u ? bucket.extra_capacity * 2u : 4u;
        if (new_cap <= bucket.extra_capacity ||
            new_cap > SIZE_MAX / sizeof(nmo_object_t *)) {
            return NMO_ERR_NOMEM;
        }
        new_extras = (nmo_object_t **)nmo_alloc(
            &repo->allocator,
            new_cap * sizeof(nmo_object_t *),
            _Alignof(nmo_object_t *));
        if (new_extras == NULL) {
            return NMO_ERR_NOMEM;
        }
        if (old_extras != NULL && bucket.extra_count > 0u) {
            memcpy(new_extras, old_extras, bucket.extra_count * sizeof(nmo_object_t *));
        }
        bucket.extras = new_extras;
        bucket.extra_capacity = new_cap;
    }

    bucket.extras[bucket.extra_count++] = bucket.primary;
    bucket.primary = obj;

    nmo_status_t st = replace_key
        ? nmo_hash_table_replace(table, key, &bucket)
        : nmo_hash_table_insert(table, key, &bucket);
    if (st != NMO_OK) {
        if (new_extras != NULL) {
            nmo_free(&repo->allocator, new_extras);
        }
        return st;
    }

    if (new_extras != NULL && old_extras != NULL) {
        nmo_free(&repo->allocator, old_extras);
    }
    return NMO_OK;
}

static void repo_bucket_unlink(nmo_object_repository_t *repo,
                               nmo_hash_table_t *table,
                               const void *key,
                               nmo_object_t *obj,
                               bool is_name_key) {
    repo_obj_bucket_t bucket;
    if (!nmo_hash_table_lookup(table, key, &bucket)) {
        return;
    }

    if (bucket.primary == obj) {
        nmo_object_t *replacement = NULL;
        while (bucket.extra_count > 0u) {
            nmo_object_t *cand = bucket.extras[--bucket.extra_count];
            if (cand != NULL && cand != obj) {
                replacement = cand;
                break;
            }
        }
        if (replacement == NULL) {
            if (bucket.extras != NULL) {
                nmo_free(&repo->allocator, bucket.extras);
            }
            (void)nmo_hash_table_remove(table, key);
            return;
        }

        nmo_object_t **extras_to_free = NULL;
        if (bucket.extra_count == 0u && bucket.extras != NULL) {
            extras_to_free = bucket.extras;
            bucket.extras = NULL;
            bucket.extra_capacity = 0u;
        }
        bucket.primary = replacement;

        const void *new_key = is_name_key
            ? (const void *)&replacement->name
            : (const void *)&replacement->file_id;
        nmo_status_t st = is_name_key
            ? nmo_hash_table_replace(table, new_key, &bucket)
            : nmo_hash_table_insert(table, new_key, &bucket);
        if (st == NMO_OK) {
            if (extras_to_free != NULL) {
                nmo_free(&repo->allocator, extras_to_free);
            }
        } else {
            if (extras_to_free != NULL) {
                nmo_free(&repo->allocator, extras_to_free);
            } else if (bucket.extras != NULL) {
                nmo_free(&repo->allocator, bucket.extras);
            }
            (void)nmo_hash_table_remove(table, key);
        }
        return;
    }

    for (size_t i = 0u; i < bucket.extra_count; i++) {
        if (bucket.extras[i] == obj) {
            size_t last = bucket.extra_count - 1u;
            bucket.extras[i] = bucket.extras[last];
            bucket.extras[last] = NULL;
            bucket.extra_count = last;

            nmo_object_t **extras_to_free = NULL;
            if (bucket.extra_count == 0u && bucket.extras != NULL) {
                extras_to_free = bucket.extras;
                bucket.extras = NULL;
                bucket.extra_capacity = 0u;
            }
            const void *primary_key = is_name_key
                ? (const void *)&bucket.primary->name
                : (const void *)&bucket.primary->file_id;
            nmo_status_t st = is_name_key
                ? nmo_hash_table_replace(table, primary_key, &bucket)
                : nmo_hash_table_insert(table, primary_key, &bucket);
            if (st == NMO_OK && extras_to_free != NULL) {
                nmo_free(&repo->allocator, extras_to_free);
            }
            return;
        }
    }
}

static nmo_status_t nmo_object_repository_link_name(
    nmo_object_repository_t *repo,
    nmo_object_t *obj
) {
    if (repo == NULL || obj == NULL || obj->name == NULL || obj->name[0] == '\0') {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    /* A name finds the newest object that has it, and the entry points to
     * that object's own copy of the name. Duplicates are kept in the bucket's
     * overflow list so unlinking promotes a survivor in O(1) without scanning. */
    return repo_bucket_link(repo, repo->name_table, &obj->name, obj, true);
}

static void nmo_object_repository_unlink_name(
    nmo_object_repository_t *repo,
    nmo_object_t *obj
) {
    if (repo == NULL || obj == NULL || obj->name == NULL || obj->name[0] == '\0') {
        return;
    }

    repo_bucket_unlink(repo, repo->name_table, &obj->name, obj, true);
}

static nmo_status_t nmo_object_repository_link_file_id(
    nmo_object_repository_t *repo,
    nmo_object_t *obj
) {
    if (repo == NULL || obj == NULL || obj->file_id == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    return repo_bucket_link(repo, repo->file_id_table, &obj->file_id, obj, false);
}

/**
 * Create object repository
 */
nmo_object_repository_t *nmo_object_repository_create(const nmo_allocator_t *allocator) {
    nmo_allocator_t snapshot = (allocator != NULL) ? *allocator : nmo_allocator_default();

    nmo_object_repository_t *repo = (nmo_object_repository_t *)nmo_alloc(
        &snapshot,
        sizeof(nmo_object_repository_t),
        _Alignof(nmo_object_repository_t)
    );
    if (repo == NULL) {
        return NULL;
    }

    memset(repo, 0, sizeof(*repo));
    repo->base_allocator = snapshot;
    repo->allocator = nmo_allocator_debug_init(
        &repo->allocator_debug,
        snapshot,
        "object_repository",
        "repo_allocator");

    /* Create ID indexed map */
    repo->id_arena = nmo_arena_create(&repo->allocator, 0);
    if (repo->id_arena == NULL) goto failed;
    repo->id_map = nmo_indexed_map_create(
        repo->id_arena,
        &repo->allocator,
        sizeof(nmo_object_id_t),
        sizeof(repository_entry_t),
        INITIAL_CAPACITY,
        nmo_map_hash_uint32,
        NULL
    );

    if (repo->id_map == NULL) goto failed;

    nmo_object_repository_set_owning_lifecycle(repo);

    /* Create name hash table */
    repo->name_table = nmo_hash_table_create(
        &repo->allocator,
        sizeof(const char *),
        sizeof(repo_obj_bucket_t),
        INITIAL_CAPACITY,
        nmo_hash_string,
        nmo_compare_string
    );

    if (repo->name_table == NULL) goto failed;

    /* Create file ID hash table */
    repo->file_id_table = nmo_hash_table_create(
        &repo->allocator,
        sizeof(nmo_object_id_t),
        sizeof(repo_obj_bucket_t),
        INITIAL_CAPACITY,
        nmo_hash_uint32,
        NULL
    );

    if (repo->file_id_table == NULL) goto failed;

    repo->unresolved_raw_to_token = nmo_hash_table_create(
        &repo->allocator, sizeof(nmo_object_id_t), sizeof(nmo_object_id_t),
        INITIAL_CAPACITY, nmo_hash_uint32, NULL);
    repo->unresolved_token_to_raw = nmo_hash_table_create(
        &repo->allocator, sizeof(nmo_object_id_t), sizeof(nmo_object_id_t),
        INITIAL_CAPACITY, nmo_hash_uint32, NULL);
    if (repo->unresolved_raw_to_token == NULL ||
        repo->unresolved_token_to_raw == NULL) goto failed;

    if (nmo_array_init(
            &repo->mutation_observers,
            sizeof(nmo_object_repository_mutation_observer_t),
            0,
            &repo->allocator) != NMO_OK) goto failed;

    repo->next_runtime_id = 1; /* Start from 1 (0 is invalid) */
    repo->next_unresolved_token = NMO_OBJECT_ID_INVALID - 1u;
    repo->ref_tokens.owner = repo;
    repo->ref_tokens.intern = nmo_object_repository_ref_tokens_intern;
    repo->ref_tokens.get_raw = nmo_object_repository_ref_tokens_get_raw;
    return repo;

failed:
    nmo_object_repository_destroy(repo);
    return NULL;
}

static void nmo_object_repository_unlink_file_id(
    nmo_object_repository_t *repo,
    nmo_object_t *obj)
{
    if (repo == NULL || obj == NULL || obj->file_id == 0) {
        return;
    }

    repo_bucket_unlink(repo, repo->file_id_table, &obj->file_id, obj, false);
}

/**
 * Destroy object repository
 */
void nmo_object_repository_destroy(nmo_object_repository_t *repo) {
    if (repo != NULL) {
        repo_bucket_table_free_extras(repo, repo->name_table);
        repo_bucket_table_free_extras(repo, repo->file_id_table);
        nmo_indexed_map_destroy(repo->id_map);
        nmo_arena_destroy(repo->id_arena);
        nmo_hash_table_destroy(repo->name_table);
        nmo_hash_table_destroy(repo->file_id_table);
        nmo_hash_table_destroy(repo->unresolved_raw_to_token);
        nmo_hash_table_destroy(repo->unresolved_token_to_raw);
        nmo_free(&repo->allocator, repo->scratch_all);
        nmo_free(&repo->allocator, repo->scratch_class);
        nmo_array_dispose(&repo->mutation_observers);
        nmo_free(&repo->base_allocator, repo);
    }
}

nmo_status_t nmo_object_repository_intern_unresolved_ref(
    nmo_object_repository_t *repo,
    nmo_object_id_t raw_id,
    nmo_object_id_t *out_token)
{
    if (repo == NULL || out_token == NULL ||
        raw_id == NMO_OBJECT_ID_NONE || raw_id == NMO_OBJECT_ID_INVALID) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_object_id_t token = NMO_OBJECT_ID_NONE;
    if (nmo_hash_table_lookup(repo->unresolved_raw_to_token, &raw_id, &token)) {
        *out_token = token;
        return NMO_OK;
    }

    token = repo->next_unresolved_token;
    const nmo_object_id_t start = token;
    for (;;) {
        if (token != NMO_OBJECT_ID_NONE && token != NMO_OBJECT_ID_INVALID &&
            !nmo_indexed_map_contains(repo->id_map, &token) &&
            !nmo_hash_table_contains(repo->unresolved_token_to_raw, &token)) {
            break;
        }
        token--;
        if (token == NMO_OBJECT_ID_INVALID) token--;
        if (token == start) return NMO_ERR_NOMEM;
    }

    nmo_status_t status = nmo_hash_table_insert(
        repo->unresolved_raw_to_token, &raw_id, &token);
    if (status != NMO_OK) return status;
    status = nmo_hash_table_insert(repo->unresolved_token_to_raw, &token, &raw_id);
    if (status != NMO_OK) {
        nmo_hash_table_remove(repo->unresolved_raw_to_token, &raw_id);
        return status;
    }
    repo->next_unresolved_token = token - 1u;
    *out_token = token;
    return NMO_OK;
}

bool nmo_object_repository_get_unresolved_ref_raw(
    const nmo_object_repository_t *repo,
    nmo_object_id_t token,
    nmo_object_id_t *out_raw_id)
{
    if (repo == NULL || out_raw_id == NULL) return false;
    return nmo_hash_table_get(
        repo->unresolved_token_to_raw, &token, out_raw_id) == NMO_OK;
}

const nmo_ref_tokens_t *nmo_object_repository_ref_tokens(
    nmo_object_repository_t *repo)
{
    return repo != NULL ? &repo->ref_tokens : NULL;
}

void nmo_object_repository_set_index(
    nmo_object_repository_t *repo,
    nmo_object_index_t *index
) {
    if (repo == NULL) {
        return;
    }
    repo->attached_index = index;
}

nmo_status_t nmo_object_repository_add_mutation_observer(
    nmo_object_repository_t *repo,
    nmo_object_repository_mutation_fn observer,
    void *user_data
) {
    if (repo == NULL || observer == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    size_t count = nmo_array_size(&repo->mutation_observers);
    for (size_t i = 0; i < count; i++) {
        nmo_object_repository_mutation_observer_t *entry =
            (nmo_object_repository_mutation_observer_t *)nmo_array_get(
                &repo->mutation_observers, i);
        if (entry != NULL &&
            entry->callback == observer &&
            entry->user_data == user_data) {
            return NMO_OK;
        }
    }

    nmo_object_repository_mutation_observer_t entry = {
        .callback = observer,
        .user_data = user_data
    };
    return nmo_array_append(&repo->mutation_observers, &entry);
}

void nmo_object_repository_remove_mutation_observer(
    nmo_object_repository_t *repo,
    nmo_object_repository_mutation_fn observer,
    void *user_data
) {
    if (repo == NULL || observer == NULL) {
        return;
    }
    size_t count = nmo_array_size(&repo->mutation_observers);
    for (size_t i = 0; i < count; i++) {
        nmo_object_repository_mutation_observer_t *entry =
            (nmo_object_repository_mutation_observer_t *)nmo_array_get(
                &repo->mutation_observers, i);
        if (entry == NULL ||
            entry->callback != observer ||
            entry->user_data != user_data) {
            continue;
        }
        (void)nmo_array_remove(&repo->mutation_observers, i, NULL);
        return;
    }
}

static void nmo_object_repository_notify_mutation(
    nmo_object_repository_t *repo,
    uint32_t flags
) {
    if (repo == NULL || flags == 0) {
        return;
    }
    size_t count = nmo_array_size(&repo->mutation_observers);
    for (size_t i = 0; i < count; i++) {
        nmo_object_repository_mutation_observer_t *entry =
            (nmo_object_repository_mutation_observer_t *)nmo_array_get(
                &repo->mutation_observers, i);
        if (entry == NULL || entry->callback == NULL) {
            continue;
        }
        entry->callback(
            repo,
            flags,
            entry->user_data);
    }
}

/**
 * Add object
 */
nmo_status_t nmo_object_repository_reserve(nmo_object_repository_t *repo, size_t count) {
    if (repo == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid repository reserve arguments");
    }
    nmo_status_t result = nmo_indexed_map_reserve(repo->id_map, count);
    if (result != NMO_OK) {
        return result;
    }
    /* Every loaded object has a file id and usually a name; keep tables under
     * 70% load to avoid rehashing during document load and clone. */
    if (count > SIZE_MAX / 2) {
        return NMO_ERR_NOMEM;
    }
    const size_t table_cap = count + count / 2 + 1u;
    result = nmo_hash_table_reserve(repo->file_id_table, table_cap);
    if (result != NMO_OK) {
        return result;
    }
    return nmo_hash_table_reserve(repo->name_table, table_cap);
}

nmo_status_t nmo_object_repository_add(nmo_object_repository_t *repo, nmo_object_t **obj_ref) {
    if (repo == NULL || obj_ref == NULL || *obj_ref == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_object_t *obj = *obj_ref;

    /* Allocate a new runtime ID if the object doesn't have one */
    if (obj->id == NMO_OBJECT_ID_NONE) {
        obj->id = nmo_object_repository_allocate_id(repo);
        if (obj->id == NMO_OBJECT_ID_NONE) {
            return NMO_ERR_NOMEM; // Should not happen unless repo is NULL
        }
    }

    /* Check if ID already exists */
    if (nmo_indexed_map_contains(repo->id_map, &obj->id) ||
        nmo_hash_table_contains(repo->unresolved_token_to_raw, &obj->id)) {
        return NMO_ERR_INVALID_STATE;
    }

    /* Add to ID map */
    if (repo->last_generation == UINT64_MAX) return NMO_ERR_LIMIT_EXCEEDED;
    repository_entry_t entry = {obj, ++repo->last_generation};
    nmo_status_t insert_result = nmo_indexed_map_insert(repo->id_map, &obj->id, &entry);
    if (insert_result != NMO_OK) {
        return insert_result;
    }

    /* Add to name table if object has a name */
    if (obj->name != NULL && obj->name[0] != '\0') {
        nmo_status_t name_result = nmo_object_repository_link_name(repo, obj);
        if (name_result != NMO_OK) {
            /* Rollback ID insertion */
            nmo_status_t rollback_result = nmo_object_repository_remove_without_dispose(repo, obj->id);
            if (rollback_result != NMO_OK) {
                return rollback_result;
            }
            return name_result;
        }
    }

    /* Add to file ID table if object has a file ID */
    if (obj->file_id != 0) {
        nmo_status_t file_id_result =
            nmo_object_repository_link_file_id(repo, obj);
        if (file_id_result != NMO_OK) {
            nmo_object_repository_unlink_name(repo, obj);
            nmo_status_t rollback_result =
                nmo_object_repository_remove_without_dispose(repo, obj->id);
            return rollback_result != NMO_OK
                ? rollback_result
                : file_id_result;
        }
    }

    int result = nmo_object_repository_notify_add(repo, obj);
    if (result != NMO_OK) {
        /* Keep structures consistent if index update fails */
        nmo_object_repository_unlink_file_id(repo, obj);
        nmo_object_repository_unlink_name(repo, obj);
        nmo_status_t rollback_result = nmo_object_repository_remove_without_dispose(repo, obj->id);
        if (rollback_result != NMO_OK) {
            return rollback_result;
        }
        return result;
    }

    /* Imported objects keep their IDs; later creations follow their range. */
    if (obj->id >= repo->next_runtime_id) {
        repo->next_runtime_id = obj->id + 1u;
    }
    *obj_ref = NULL;
    nmo_object_repository_notify_mutation(
        repo, NMO_OBJECT_REPOSITORY_MUTATION_MEMBERSHIP);
    return NMO_OK;
}

/**
 * Find object by ID
 */
nmo_object_t *nmo_object_repository_find_by_id(const nmo_object_repository_t *repo,
                                               nmo_object_id_t id) {
    return nmo_object_repository_lookup_instance(repo, id, NULL);
}

nmo_object_t *nmo_object_repository_lookup_instance(const nmo_object_repository_t *repo,
                                                    nmo_object_id_t id, uint64_t *generation)
{
    repository_entry_t entry = {0};
    if (repo != NULL && nmo_indexed_map_get(repo->id_map, &id, &entry) == NMO_OK) {
        if (generation != NULL) *generation = entry.generation;
        return entry.object;
    }
    if (generation != NULL) *generation = 0;
    return NULL;
}

/**
 * Find object by name
 */
nmo_object_t *nmo_object_repository_find_by_name(const nmo_object_repository_t *repo,
                                                 const char *name) {
    if (repo == NULL || name == NULL) {
        return NULL;
    }

    repo_obj_bucket_t bucket;
    if (nmo_hash_table_lookup(repo->name_table, &name, &bucket)) {
        return bucket.primary;
    }

    return NULL;
}

/**
 * Find object by file ID (original CK_ID from file)
 */
nmo_object_t *nmo_object_repository_find_by_file_id(const nmo_object_repository_t *repo,
                                                     nmo_object_id_t file_id) {
    if (repo == NULL || file_id == 0) {
        return NULL;
    }

    repo_obj_bucket_t bucket;
    if (nmo_hash_table_lookup(repo->file_id_table, &file_id, &bucket)) {
        return bucket.primary;
    }

    return NULL;
}

/**
 * Remove object
 */
nmo_status_t nmo_object_repository_take(
    nmo_object_repository_t *repo,
    nmo_object_id_t id,
    nmo_object_t **out_object
) {
    if (repo == NULL || out_object == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    *out_object = NULL;

    /* Get object before removing */
    nmo_object_t *obj = nmo_object_repository_find_by_id(repo, id);
    if (obj == NULL) {
        return NMO_ERR_INVALID_ARGUMENT; /* Not found */
    }

    int result = nmo_object_repository_notify_remove(repo, id);
    if (result != NMO_OK) {
        return result;
    }

    nmo_object_repository_unlink_name(repo, obj);

    nmo_object_repository_unlink_file_id(repo, obj);

    result = nmo_object_repository_remove_without_dispose(repo, id);
    if (result != NMO_OK) {
        return result;
    }

    *out_object = obj;
    nmo_object_repository_notify_mutation(
        repo, NMO_OBJECT_REPOSITORY_MUTATION_MEMBERSHIP);
    return NMO_OK;
}

nmo_status_t nmo_object_repository_remove(nmo_object_repository_t *repo, nmo_object_id_t id) {
    nmo_object_t *obj = NULL;
    nmo_status_t result = nmo_object_repository_take(repo, id, &obj);
    if (result != NMO_OK) {
        return result;
    }

    nmo_object_destroy(obj);
    return NMO_OK;
}

/**
 * Rename an object already in the repository.
 *
 * Removes the old name-table entry first (while the key pointer is still
 * valid), then delegates to nmo_object_set_name(), and finally re-inserts
 * with the new name.  This avoids the use-after-free that would occur if
 * nmo_object_set_name() were called directly on a repository-owned object.
 */
nmo_status_t nmo_object_repository_rename(nmo_object_repository_t *repo,
                                          nmo_object_id_t id,
                                          const char *new_name) {
    if (repo == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_object_t *obj = nmo_object_repository_find_by_id(repo, id);
    if (obj == NULL) {
        return NMO_ERR_NOT_FOUND;
    }

    char *new_copy = NULL;
    if (new_name != NULL) {
        size_t name_len = strlen(new_name);
        new_copy = (char *)nmo_alloc(&obj->allocator, name_len + 1u, 1);
        if (new_copy == NULL) {
            return NMO_ERR_NOMEM;
        }
        memcpy(new_copy, new_name, name_len + 1u);
    }

    uint32_t name_index_flags =
        nmo_object_repository_get_active_index_flags(repo) & NMO_INDEX_BUILD_NAME;
    if (name_index_flags != 0u) {
        int index_result = nmo_object_index_remove_object(
            repo->attached_index, id, name_index_flags);
        if (index_result != NMO_OK) {
            if (new_copy != NULL) {
                nmo_free(&obj->allocator, new_copy);
            }
            return index_result;
        }
    }

    const char *old_name = obj->name;

    /* 1. Remove old name from table while old_name storage is still valid. */
    if (old_name != NULL && old_name[0] != '\0') {
        nmo_object_repository_unlink_name(repo, obj);
    }

    /* 2. Swap in the staged name before inserting into name_table. */
    obj->name = new_copy;

    /* 3. Re-insert with new name if non-empty. Roll back cleanly on failure. */
    if (new_copy != NULL && new_copy[0] != '\0') {
        nmo_status_t ins = nmo_object_repository_link_name(repo, obj);
        if (ins != NMO_OK) {
            obj->name = old_name;
            nmo_free(&obj->allocator, new_copy);
            if (old_name != NULL && old_name[0] != '\0') {
                (void)nmo_object_repository_link_name(repo, obj);
            }
            if (name_index_flags != 0u) {
                (void)nmo_object_index_add_object(
                    repo->attached_index, obj, name_index_flags);
            }
            return ins;
        }
    }

    if (name_index_flags != 0u) {
        int add_result = nmo_object_index_add_object(
            repo->attached_index, obj, name_index_flags);
        if (add_result != NMO_OK) {
            if (new_copy != NULL && new_copy[0] != '\0') {
                nmo_object_repository_unlink_name(repo, obj);
            }
            obj->name = old_name;
            if (new_copy != NULL) {
                nmo_free(&obj->allocator, new_copy);
            }
            if (old_name != NULL && old_name[0] != '\0') {
                (void)nmo_object_repository_link_name(repo, obj);
            }
            (void)nmo_object_index_add_object(
                repo->attached_index, obj, name_index_flags);
            return add_result;
        }
    }

    if (old_name != NULL) {
        nmo_free(&obj->allocator, (void *)old_name);
    }
    nmo_object_repository_notify_mutation(
        repo, NMO_OBJECT_REPOSITORY_MUTATION_NAMES);
    return NMO_OK;
}

nmo_status_t nmo_object_repository_set_type_guid(nmo_object_repository_t *repo,
                                                 nmo_object_id_t id,
                                                 nmo_guid_t type_guid) {
    if (repo == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_object_t *obj = nmo_object_repository_find_by_id(repo, id);
    if (obj == NULL) {
        return NMO_ERR_NOT_FOUND;
    }

    nmo_guid_t old_guid = nmo_object_get_type_guid(obj);
    if (nmo_guid_equals(old_guid, type_guid)) {
        return NMO_OK;
    }

    uint32_t guid_index_flags =
        nmo_object_repository_get_active_index_flags(repo) & NMO_INDEX_BUILD_GUID;
    if (guid_index_flags != 0u) {
        int remove_result = nmo_object_index_remove_object(
            repo->attached_index, id, guid_index_flags);
        if (remove_result != NMO_OK) {
            return remove_result;
        }
    }

    int set_result = nmo_object_set_type_guid(obj, type_guid);
    if (set_result != NMO_OK) {
        if (guid_index_flags != 0u) {
            (void)nmo_object_index_add_object(repo->attached_index, obj, guid_index_flags);
        }
        return set_result;
    }

    if (guid_index_flags != 0u) {
        int add_result = nmo_object_index_add_object(
            repo->attached_index, obj, guid_index_flags);
        if (add_result != NMO_OK) {
            (void)nmo_object_index_remove_object(
                repo->attached_index, id, guid_index_flags);
            (void)nmo_object_set_type_guid(obj, old_guid);
            int rollback_result = nmo_object_index_add_object(
                repo->attached_index, obj, guid_index_flags);
            return rollback_result != NMO_OK ? rollback_result : add_result;
        }
    }

    nmo_object_repository_notify_mutation(
        repo, NMO_OBJECT_REPOSITORY_MUTATION_TYPE_GUID);
    return NMO_OK;
}

/**
 * Get object count
 */
size_t nmo_object_repository_get_count(const nmo_object_repository_t *repo) {
    if (repo == NULL) {
        return 0;
    }

    return nmo_indexed_map_get_count(repo->id_map);
}

/**
 * Get object at index
 */
nmo_object_t *nmo_object_repository_get_at(const nmo_object_repository_t *repo, size_t index) {
    if (repo == NULL) {
        return NULL;
    }

    repository_entry_t entry;
    if (nmo_indexed_map_get_value_at(repo->id_map, index, &entry)) {
        return entry.object;
    }

    return NULL;
}

/**
 * Get all objects
 */
nmo_object_t **nmo_object_repository_get_all(nmo_object_repository_t *repo, size_t *count) {
    if (repo == NULL || count == NULL) {
        if (count != NULL) *count = 0;
        return NULL;
    }

    size_t obj_count = nmo_indexed_map_get_count(repo->id_map);
    if (obj_count == 0) {
        *count = 0;
        return NULL;
    }

    if (nmo_object_repository_scratch_reserve(
            repo,
            &repo->scratch_all,
            &repo->scratch_all_capacity,
            obj_count
        ) != NMO_OK) {
        *count = 0;
        return NULL;
    }

    /* Fill array */
    for (size_t i = 0; i < obj_count; i++) {
        repo->scratch_all[i] = nmo_object_repository_get_by_index(repo, i);
    }

    *count = obj_count;
    return repo->scratch_all;
}

/**
 * Allocate new runtime ID
 */
static nmo_object_id_t nmo_object_repository_allocate_id(nmo_object_repository_t *repo) {
    if (repo == NULL) {
        return NMO_OBJECT_ID_NONE;
    }

    nmo_object_id_t start = repo->next_runtime_id;
    if (start == NMO_OBJECT_ID_NONE) {
        start = 1;
    }

    nmo_object_id_t id = start;
    for (;;) {
        if (!nmo_indexed_map_contains(repo->id_map, &id) &&
            !nmo_hash_table_contains(repo->unresolved_token_to_raw, &id)) {
            nmo_object_id_t next = id + 1;
            if (next == NMO_OBJECT_ID_NONE) {
                next = 1;
            }
            repo->next_runtime_id = next;
            return id;
        }

        id++;
        if (id == NMO_OBJECT_ID_NONE) {
            id = 1;
        }
        if (id == start) {
            return NMO_OBJECT_ID_NONE;
        }
    }
}

/**
 * Clear repository
 */
nmo_status_t nmo_object_repository_clear(nmo_object_repository_t *repo) {
    if (repo == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (repo->attached_index != NULL) {
        int result = nmo_object_index_clear(repo->attached_index, NMO_INDEX_BUILD_ALL);
        if (result != NMO_OK) {
            return result;
        }
    }

    repo_bucket_table_free_extras(repo, repo->name_table);
    repo_bucket_table_free_extras(repo, repo->file_id_table);
    nmo_indexed_map_clear(repo->id_map);
    nmo_hash_table_clear(repo->name_table);
    nmo_hash_table_clear(repo->file_id_table);
    nmo_hash_table_clear(repo->unresolved_raw_to_token);
    nmo_hash_table_clear(repo->unresolved_token_to_raw);
    repo->next_unresolved_token = NMO_OBJECT_ID_INVALID - 1u;
    repo->next_runtime_id = 1;
    nmo_object_repository_notify_mutation(
        repo, NMO_OBJECT_REPOSITORY_MUTATION_ALL);

    return NMO_OK;
}

/**
 * Find objects by class
 */
nmo_object_t **nmo_object_repository_find_by_class(nmo_object_repository_t *repo,
                                                           nmo_class_id_t class_id,
                                                           size_t *out_count) {
    if (repo == NULL || out_count == NULL) {
        if (out_count != NULL) *out_count = 0;
        return NULL;
    }

    size_t total_count = nmo_indexed_map_get_count(repo->id_map);
    if (total_count == 0) {
        *out_count = 0;
        return NULL;
    }

    if (repo->attached_index != NULL &&
        (nmo_object_index_get_active_flags(repo->attached_index) & NMO_INDEX_BUILD_CLASS) != 0u) {
        size_t indexed_count = 0u;
        nmo_object_t **indexed = nmo_object_index_get_by_class(
            repo->attached_index, class_id, &indexed_count);
        if (indexed == NULL || indexed_count == 0u) {
            *out_count = 0;
            return NULL;
        }
        if (nmo_object_repository_scratch_reserve(
                repo,
                &repo->scratch_class,
                &repo->scratch_class_capacity,
                indexed_count
            ) != NMO_OK) {
            *out_count = 0;
            return NULL;
        }
        memcpy(repo->scratch_class, indexed, indexed_count * sizeof(nmo_object_t *));
        *out_count = indexed_count;
        return repo->scratch_class;
    }

    // First pass: count matching objects
    size_t match_count = 0;
    for (size_t i = 0; i < total_count; i++) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(repo, i);
        if (obj != NULL && obj->class_id == class_id) {
            match_count++;
        }
    }

    if (match_count == 0) {
        *out_count = 0;
        return NULL;
    }

    if (nmo_object_repository_scratch_reserve(
            repo,
            &repo->scratch_class,
            &repo->scratch_class_capacity,
            match_count
        ) != NMO_OK) {
        *out_count = 0;
        return NULL;
    }

    // Second pass: fill the array
    size_t current_match = 0;
    for (size_t i = 0; i < total_count; i++) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(repo, i);
        if (obj != NULL && obj->class_id == class_id) {
            repo->scratch_class[current_match++] = obj;
        }
    }

    *out_count = match_count;
    return repo->scratch_class;
}

/**
 * Get object by index (alias for get_at to match header declaration)
 */
nmo_object_t *nmo_object_repository_get_by_index(const nmo_object_repository_t *repo, size_t index) {
    return nmo_object_repository_get_at(repo, index);
}
