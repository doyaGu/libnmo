/**
 * @file kernel/world/world.h
 * @brief The world's internals: the backend that keeps the objects and the
 *        class tables that say which layer components a class has.
 *
 * The backend is the world's own storage (kernel/world/storage.c, made by
 * nmo_world_create).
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

typedef struct nmo_world_backend {
    /* Reads */
    bool (*resolve)(const nmo_world_t *world, nmo_object_id_t id, nmo_world_row_t *out);
    nmo_class_id_t (*class_of)(const nmo_world_t *world, nmo_object_id_t id);
    uint32_t (*flags)(const nmo_world_t *world, nmo_object_id_t id);
    const char *(*name)(const nmo_world_t *world, nmo_object_id_t id);
    void *(*get)(const nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c);
    nmo_object_id_t (*ref)(const nmo_world_t *world, nmo_object_id_t holder,
                           const nmo_ref_t *ref);
    bool (*ref_to)(const nmo_world_t *world, nmo_object_id_t holder, nmo_object_id_t target,
                   nmo_ref_t *out);
    /* The walk's next range; it->world, it->desc and zeroed cursors on the first call */
    bool (*query_next)(nmo_world_iter_t *it);
    /* The name of object `i` of the walk's current range */
    const char *(*iter_name)(const nmo_world_iter_t *it, uint32_t i);
    nmo_object_id_t (*named)(const nmo_world_t *world, const char *name, nmo_class_id_t class_id,
                             nmo_world_keep_fn keep, void *user);
    /* Writes. writable: whether the object's state can be changed in place; false for no
       object. arena: where the arrays its state points to go */
    bool (*writable)(nmo_world_t *world, nmo_object_id_t id);
    bool (*hidden)(const nmo_world_t *world, nmo_object_id_t id);
    nmo_status_t (*set_hidden)(nmo_world_t *world, nmo_object_id_t id, bool hidden);
    nmo_arena_t *(*arena)(nmo_world_t *world, nmo_object_id_t id);
    nmo_status_t (*set_name)(nmo_world_t *world, nmo_object_id_t id, const char *name);
    nmo_status_t (*set_flags)(nmo_world_t *world, nmo_object_id_t id, uint32_t flags);
    /* Structure; NULL where the backend cannot */
    nmo_status_t (*register_component)(nmo_world_t *world, const nmo_component_desc_t *desc,
                                       nmo_component_id_t *out);
    nmo_status_t (*reserve)(nmo_world_t *world, nmo_object_id_t count, nmo_object_id_t *out_first);
    nmo_status_t (*add)(nmo_world_t *world, nmo_object_id_t id, nmo_class_id_t class_id,
                        const char *name);
    nmo_status_t (*remove)(nmo_world_t *world, nmo_object_id_t id);
    nmo_status_t (*load)(nmo_world_t *world, const nmo_world_load_desc_t *desc,
                         nmo_object_id_t *out_first);
    nmo_status_t (*copy_state)(nmo_world_t *world, nmo_object_id_t copy, nmo_object_id_t original,
                               nmo_object_id_map_fn map, void *user);
    /* The writable buffer of the pointer field whose bytes are at `slot` in an object's state,
       `bytes` long (0: unknown), repointing the field if it must copy; NULL when it cannot hand
       one out. A NULL op: a backend whose buffers are all its own */
    void *(*buffer_mut)(nmo_world_t *world, void *slot, size_t bytes);
    void *(*sparse_ensure)(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c);
    nmo_status_t (*sparse_remove)(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c);
    /* Free the backend's own data (not the world) */
    void (*destroy)(nmo_world_t *world);
} nmo_world_backend_t;

struct nmo_world {
    const nmo_world_backend_t *backend;
    void *impl;
    const nmo_type_registry_t *types;
    nmo_allocator_t *allocator;
    /* The column map of every class below NMO_WORLD_CLASS_LIMIT: rows[row_of[class]] holds,
       per component, 0 where the class has that layer (it derives from that class, its own
       type or its nearest registered ancestor's) or NMO_WORLD_NO_COLUMN. Row 0 has no
       layers. A row is NMO_WORLD_COMPONENT_MAX bytes; registered components are never in it. */
    uint8_t row_of[NMO_WORLD_CLASS_LIMIT];
    uint8_t *rows;
};

/* A row with no components, and the strides of a one-column row */
extern const uint8_t nmo_world_no_columns[NMO_WORLD_COMPONENT_MAX];
extern const uint32_t nmo_world_one_column_strides[1];

/* A world over `backend` and `impl`, its class tables built from `types` */
nmo_status_t nmo_world_create_backed(const nmo_type_registry_t *types, nmo_allocator_t *allocator,
                                     const nmo_world_backend_t *backend, void *impl,
                                     nmo_world_t **out);

/* The layer column map of `class_id` (one column, 0, for each layer it has) */
static inline const uint8_t *nmo_world_class_columns(const nmo_world_t *world,
                                                     nmo_class_id_t class_id)
{
    size_t row = class_id < NMO_WORLD_CLASS_LIMIT ? world->row_of[class_id] : 0u;
    return world->rows + row * NMO_WORLD_COMPONENT_MAX;
}

/* Whether objects of `class_id` have layer component `c` */
static inline bool nmo_world_class_has(const nmo_world_t *world, nmo_class_id_t class_id,
                                       nmo_component_id_t c)
{
    return c < NMO_WORLD_CLASS_LIMIT && nmo_world_class_columns(world, class_id)[c] == 0;
}

/* Whether `class_id` is `base` or derives from it: the tables, else the registry */
bool nmo_world_class_is_a(const nmo_world_t *world, nmo_class_id_t class_id, nmo_class_id_t base);

/* The IDs a query matches in ascending order, copied before the caller changes anything: what
   eng_objects_of_class gave, for walks that keep CK's list order or whose body creates or
   destroys objects. *out_ids is malloc'd (NULL for none); the count, or 0 out of memory */
size_t nmo_world_collect(const nmo_world_t *world, const nmo_world_query_desc_t *desc,
                         nmo_object_id_t **out_ids);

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

/* The world's own storage (kernel/world/storage.c) */
extern const nmo_world_backend_t nmo_world_storage_backend;
nmo_status_t nmo_world_storage_open(nmo_world_t *world);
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
