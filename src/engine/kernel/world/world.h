/**
 * @file kernel/world/world.h
 * @brief The world's internals: the backend that keeps the objects and the
 *        class tables that say which layer components a class has.
 *
 * Two backends: the world's own storage (kernel/world/storage.c, made by
 * nmo_world_create) and, until the engine moves onto that, one over the
 * engine's documents (kernel/object/world_document.c).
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
    nmo_object_id_t (*ref_id)(const nmo_world_t *world, nmo_object_id_t holder,
                              nmo_object_id_t id);
    bool (*ref_to)(const nmo_world_t *world, nmo_object_id_t holder, nmo_object_id_t target,
                   nmo_ref_t *out);
    /* The walk's next range; it->world, it->desc and zeroed cursors on the first call */
    bool (*query_next)(nmo_world_iter_t *it);
    /* The name of object `i` of the walk's current range */
    const char *(*iter_name)(const nmo_world_iter_t *it, uint32_t i);
    nmo_object_id_t (*named)(const nmo_world_t *world, const char *name, nmo_class_id_t class_id,
                             nmo_world_keep_fn keep, void *user);
    /* Writes. writable: make the object's state safe to change in place (the document
       backend copies a document it shares); false for no object. writable_in_place: the same
       when that copies nothing, else false. arena: writable, then where the arrays its state
       points to go */
    bool (*writable)(nmo_world_t *world, nmo_object_id_t id);
    bool (*writable_in_place)(nmo_world_t *world, nmo_object_id_t id);
    nmo_status_t (*set_hidden)(nmo_world_t *world, nmo_object_id_t id, bool hidden);
    nmo_arena_t *(*arena)(nmo_world_t *world, nmo_object_id_t id);
    nmo_status_t (*set_name)(nmo_world_t *world, nmo_object_id_t id, const char *name);
    nmo_status_t (*set_flags)(nmo_world_t *world, nmo_object_id_t id, uint32_t flags);
    /* Structure; NULL where the backend cannot (the engine still makes the document
       backend's objects) */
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

/* The layer column map of `class_id` (one column, 0, for each layer it has); inline, as every
   document-backed lookup reads it */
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

/* The world ID that object ID `id`, stored in object `holder`'s state (a resolved reference's
   ID, an ID field, an ID array's element), names, whether or not that object still exists; 0
   for 0. Storage holds world IDs, so it is `id`; the documents hold their own. */
nmo_object_id_t nmo_world_ref_id(const nmo_world_t *world, nmo_object_id_t holder,
                                 nmo_object_id_t id);
/* What object `holder`'s state stores to reference object `target` (0: none), into *out; false,
   *out untouched, when it cannot: no holder or target, or over the documents a target of
   another document */
bool nmo_world_ref_to(const nmo_world_t *world, nmo_object_id_t holder, nmo_object_id_t target,
                      nmo_ref_t *out);

/* The first object in engine order whose name (nmo_world_name) is `name`, whose class is
   `class_id` or derives from it (0: any class) and that `keep` keeps (NULL: all; asked only of
   objects so named); 0 for none. A walk, no index: as costly as one over every object */
nmo_object_id_t nmo_world_named(const nmo_world_t *world, const char *name, nmo_class_id_t class_id,
                                nmo_world_keep_fn keep, void *user);
/* Object `copy`'s state replaced with a copy of object `original`'s as it is now (both of one class),
   every stored object ID mapped through `map`; the copy shares no buffer with the original. Over
   the documents a no-op: Object Copy's session copied their states, which are current there. */
nmo_status_t nmo_world_copy_state(nmo_world_t *world, nmo_object_id_t copy, nmo_object_id_t original,
                                  nmo_object_id_map_fn map, void *user);
/* Hide object `id`, or show it again: hidden, it keeps its ID, name and state but no read or walk
   finds it, and a reference to it reads as none; it can still be referenced (nmo_world_ref_to)
   and removed. What the engine destroys, or takes away for a while (an array shortcut's
   replacement), is hidden. */
nmo_status_t nmo_world_set_hidden(nmo_world_t *world, nmo_object_id_t id, bool hidden);
/* The arena for the arrays object `id`'s state points to, its state made writable first as
   nmo_world_get_mut makes it (read the state after this call): over the documents the live
   arena of the document that holds it, over storage the world's own. NULL for no object or out
   of memory. */
nmo_arena_t *nmo_world_arena(nmo_world_t *world, nmo_object_id_t id);
/* nmo_world_get_mut when that copies nothing: NULL for an object of a document the engine shares
   (which stays shared), as for no object */
void *nmo_world_get_mut_in_place(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c);

/* The world's own storage (kernel/world/storage.c) */
extern const nmo_world_backend_t nmo_world_storage_backend;
nmo_status_t nmo_world_storage_open(nmo_world_t *world);
/* Replace object `id`'s state with a copy of the document object's, as a load copies it */
nmo_status_t nmo_world_storage_copy_state(nmo_world_t *world, nmo_object_id_t id,
                                          const nmo_object_t *object, nmo_object_id_map_fn map,
                                          void *user);

#endif /* ENG_KERNEL_WORLD_WORLD_H */
