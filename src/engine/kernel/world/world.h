/**
 * @file kernel/world/world.h
 * @brief The world's internals: its storage backend (kernel/world/storage.c)
 *        and the class tables that say which layer components a class has.
 */

#ifndef ENG_KERNEL_WORLD_WORLD_H
#define ENG_KERNEL_WORLD_WORLD_H

#include "core/nmo_allocator.h"
#include "engine/nmo_world.h"
#include "type/nmo_type_system.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct nmo_arena nmo_arena_t;

/* Whether a lookup by name keeps object `id` */
typedef bool (*nmo_world_keep_fn)(void *user, nmo_object_id_t id);

struct nmo_world {
    void *impl;
    /* Region-owned. A proof that an existing ID is live expires on
       hide or removal. Moving a row never changes its ID. */
    uint64_t visibility_version;
    const nmo_type_registry_t *types;
    nmo_allocator_t *allocator;
    nmo_allocator_t scratch_storage;
    nmo_allocator_t *scratch_allocator;
    /* Column map for every registered class ID < class_limit: rows[row_of[class] * class_limit + base]
       holds 0 where `class` has `base`'s state layer or NMO_WORLD_NO_COLUMN. Row 0 has no layers. */
    uint32_t class_limit;
    bool engine_owned;
    uint32_t *row_of;
    uint16_t *rows;
};

/* The layer column map of `class_id` (one column, 0, for each layer it has) */
static inline const uint16_t *nmo_world_class_columns(const nmo_world_t *world,
                                                      nmo_class_id_t class_id)
{
    if (world->rows == NULL || world->class_limit == 0) return NULL;
    size_t row = class_id < world->class_limit ? world->row_of[class_id] : 0u;
    return world->rows + row * world->class_limit;
}

/* Whether objects of `class_id` have layer component `c` */
static inline bool nmo_world_class_has(const nmo_world_t *world, nmo_class_id_t class_id,
                                       nmo_component_id_t c)
{
    return (c & NMO_WORLD_REGISTERED_COMPONENT_BIT) == 0u && c < world->class_limit &&
           world->rows != NULL && nmo_world_class_columns(world, class_id)[c] == 0u;
}

/* Whether `class_id` is `base` or derives from it: the tables, else the registry */
bool nmo_world_class_is_a(const nmo_world_t *world, nmo_class_id_t class_id, nmo_class_id_t base);

/* The IDs a query matches in ascending order, copied before the caller changes anything: what
   eng_objects_of_class gave, for walks that keep CK's list order or whose body creates or
   destroys objects. *out_ids is malloc'd (NULL for none); the count, or 0 out of memory */
size_t nmo_world_collect(const nmo_world_t *world, const nmo_world_query_desc_t *desc,
                         nmo_object_id_t **out_ids);

nmo_status_t nmo_world_collect_checked(const nmo_world_t *world, const nmo_world_query_desc_t *desc,
                                       nmo_object_id_t **out_ids, size_t *out_count);

/* What object `holder`'s state stores to reference object `target` (0: none), into *out; false,
   *out untouched, when the world holds no such holder or target. A state stores world IDs. */
bool nmo_world_ref_to(const nmo_world_t *world, nmo_object_id_t holder, nmo_object_id_t target,
                      nmo_ref_t *out);

/* The first object in engine order whose name (nmo_world_name) is `name`, whose class is
   `class_id` or derives from it (0: any class) and that `keep` keeps (NULL: all; asked only of
   objects so named); 0 for none. A walk, no index: as costly as one over every object */
nmo_object_id_t nmo_world_named(const nmo_world_t *world, const char *name, nmo_class_id_t class_id,
                                nmo_world_keep_fn keep, void *user);
/* Object `copy`'s state replaced with a copy of object `original`'s as it is now (both of one class),
   every stored object ID mapped through `map`; the copy shares no buffer with the original. */
nmo_status_t nmo_world_copy_state(nmo_world_t *world, nmo_object_id_t copy, nmo_object_id_t original,
                                  nmo_object_id_map_fn map, void *user);
/* Hide object `id`, or show it again: hidden, it keeps its ID, name and state but no read or walk
   finds it, and a reference to it reads as none; it can still be referenced (nmo_world_ref_to)
   and removed. What the engine destroys, or takes away for a while (an array shortcut's
   replacement), is hidden. */
nmo_status_t nmo_world_set_hidden(nmo_world_t *world, nmo_object_id_t id, bool hidden);
/* Whether the world holds object `id` hidden; false for one it shows or does not hold */
bool nmo_world_hidden(const nmo_world_t *world, nmo_object_id_t id);
/* The arena for the arrays object `id`'s state points to: the world's own. NULL for no object or
   out of memory. */
nmo_arena_t *nmo_world_arena(nmo_world_t *world, nmo_object_id_t id);

/* ---- the world's own storage (kernel/world/storage.c) ---- */
typedef struct nmo_world_staged_name {
    nmo_object_id_t id;
    char *copy;
    void *node;
} nmo_world_staged_name_t;

bool nmo_world_storage_reserve_name_buckets(nmo_world_t *world, uint32_t additional);
bool nmo_world_storage_stage_name(nmo_world_t *world, nmo_object_id_t id, const char *name,
                                  nmo_world_staged_name_t *out);
void nmo_world_storage_commit_name(nmo_world_t *world, nmo_world_staged_name_t *staged);
void nmo_world_storage_abort_name(nmo_world_t *world, nmo_world_staged_name_t *staged);

/* The world's own storage (kernel/world/storage.c) */
nmo_status_t nmo_world_storage_open(nmo_world_t *world);
/* Runs removal hooks and releases owned state. Only a world whose entire
   allocator is about to be discarded can omit the storage frees. */
void nmo_world_storage_release_components(nmo_world_t *world);
void nmo_world_storage_destroy(nmo_world_t *world);
bool nmo_world_storage_resolve(const nmo_world_t *world, nmo_object_id_t id, nmo_world_row_t *out);
nmo_class_id_t nmo_world_storage_class_of(const nmo_world_t *world, nmo_object_id_t id);
uint32_t nmo_world_storage_flags(const nmo_world_t *world, nmo_object_id_t id);
const char *nmo_world_storage_name(const nmo_world_t *world, nmo_object_id_t id);
void *nmo_world_storage_get(const nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c);

/* Engine writers own the invariants of the layer and its runtime components. */
static inline void *eng_world_layer_mut(nmo_world_t *world, nmo_object_id_t id, nmo_class_id_t layer)
{
    return world && id ? nmo_world_storage_get(world, id, layer) : NULL;
}

void *nmo_world_storage_get_held(const nmo_world_t *world, nmo_object_id_t id,
                                 nmo_component_id_t c);
nmo_object_id_t nmo_world_storage_ref(const nmo_world_t *world, nmo_object_id_t holder,
                                      const nmo_ref_t *ref);
bool nmo_world_storage_ref_to(const nmo_world_t *world, nmo_object_id_t holder,
                              nmo_object_id_t target, nmo_ref_t *out);
bool nmo_world_storage_query_next(nmo_world_iter_t *it);
nmo_object_id_t nmo_world_storage_named(const nmo_world_t *world, const char *name,
                                        nmo_class_id_t class_id, nmo_world_keep_fn keep, void *user);
bool nmo_world_storage_hidden(const nmo_world_t *world, nmo_object_id_t id);
nmo_status_t nmo_world_storage_set_hidden(nmo_world_t *world, nmo_object_id_t id, bool hidden);
nmo_arena_t *nmo_world_storage_arena(nmo_world_t *world, nmo_object_id_t id);
nmo_status_t nmo_world_storage_set_name(nmo_world_t *world, nmo_object_id_t id, const char *name);
nmo_status_t nmo_world_storage_set_flags(nmo_world_t *world, nmo_object_id_t id, uint32_t flags);
nmo_status_t nmo_world_storage_register_component(nmo_world_t *world,
                                                  const nmo_component_desc_t *desc,
                                                  nmo_component_id_t *out);
nmo_status_t nmo_world_storage_reserve(nmo_world_t *world, nmo_object_id_t count,
                                       nmo_object_id_t *out_first);
nmo_status_t nmo_world_storage_add(nmo_world_t *world, nmo_object_id_t id,
                                   nmo_class_id_t class_id, const char *name);
nmo_status_t nmo_world_storage_remove(nmo_world_t *world, nmo_object_id_t id);
uint32_t eng_world_registration(const nmo_world_t *world, nmo_object_id_t id);
nmo_status_t eng_world_unregister(nmo_world_t *world, nmo_object_id_t id, bool recycle);
nmo_status_t nmo_world_storage_load(nmo_world_t *world, const nmo_world_load_desc_t *desc,
                                    nmo_object_id_t *out_first);
nmo_status_t nmo_world_storage_copy(nmo_world_t *world, nmo_object_id_t copy,
                                    nmo_object_id_t original, nmo_object_id_map_fn map, void *user);
void *nmo_world_storage_buffer_mut(nmo_world_t *world, nmo_object_id_t id, void *slot,
                                   size_t bytes);
void *nmo_world_storage_sparse_ensure(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c);
nmo_status_t nmo_world_storage_sparse_remove(nmo_world_t *world, nmo_object_id_t id,
                                             nmo_component_id_t c);
uint32_t nmo_world_layout_version(const nmo_world_t *world);
uint32_t nmo_world_sparse_slice(const nmo_world_t *world, nmo_component_id_t c, void **out_data,
                                const nmo_object_id_t **out_owners, uint32_t *out_stride);
/* Loaded rows of these classes keep no state: a read of any of their layers answers NULL, and a
   copy from one copies none. Rows added keep theirs. A window holds rows of a class one way: a
   load into a window where such rows were added, or an add into one where they were loaded,
   answers NMO_ERR_INVALID_STATE. NMO_ERR_INVALID_STATE once the world holds a table of one of
   them. */
nmo_status_t nmo_world_storage_leave_states(nmo_world_t *world, const nmo_class_id_t *classes,
                                            size_t count);
/* Replace object `id`'s state with a copy of the document object's, as a load copies it */
nmo_status_t nmo_world_storage_copy_state(nmo_world_t *world, nmo_object_id_t id,
                                          const nmo_object_t *object, nmo_object_id_map_fn map,
                                          void *user);
/* Replace object `id`'s state with the one a new object of its class has
   (nmo_object_state_create); a row without a state, or a class without a type, keeps none */
nmo_status_t nmo_world_storage_create_state(nmo_world_t *world, nmo_object_id_t id);

#endif /* ENG_KERNEL_WORLD_WORLD_H */
