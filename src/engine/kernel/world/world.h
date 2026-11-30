/**
 * @file kernel/world/world.h
 * @brief The world's internals: the backend that holds the objects and the
 *        class tables that answer which layer components a class has.
 *
 * Until the world keeps its own storage, a backend over the engine's
 * documents (kernel/object/world_document.c) answers for it.
 */

#ifndef ENG_KERNEL_WORLD_WORLD_H
#define ENG_KERNEL_WORLD_WORLD_H

#include "core/nmo_allocator.h"
#include "engine/nmo_world.h"
#include "type/nmo_type_system.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* One object as a backend reports it */
typedef struct nmo_world_object {
    nmo_class_id_t class_id;
    uint32_t flags;
    /* Where the backend keeps the object's state pointer (NULL inside for no state); a row
       handle's column, so it stays put while the object exists */
    void *const *state;
} nmo_world_object_t;

typedef struct nmo_world_backend {
    /* The object `id`; false for none or a destroyed one */
    bool (*object)(const void *impl, nmo_object_id_t id, nmo_world_object_t *out);
    /* Its class alone, 0 for none: the engine's most frequent question */
    nmo_class_id_t (*class_of)(const void *impl, nmo_object_id_t id);
    /* Its name as the engine shows it, NULL for none */
    const char *(*name)(const void *impl, nmo_object_id_t id);
    /* Make the object's state safe to change in place (the document backend copies a document
       it shares on the first write); false for no object */
    bool (*writable)(void *impl, nmo_object_id_t id);
    /* The world ID `ref` in `holder`'s state points to, 0 for none */
    nmo_object_id_t (*ref)(const void *impl, nmo_object_id_t holder, const nmo_ref_t *ref);
    /* The next live object after `cursor` in engine order, of exactly `class_id` (0: any) and
       with an ID in [first, last] (0, 0: any); cursor[0] and cursor[1] start at 0 */
    bool (*next)(const void *impl, nmo_class_id_t class_id, nmo_object_id_t first,
                 nmo_object_id_t last, size_t cursor[2], nmo_object_id_t *out_id,
                 nmo_world_object_t *out);
    /* Rename the object */
    nmo_status_t (*set_name)(void *impl, nmo_object_id_t id, const char *name);
    /* Set the object's CK_OBJECT flags; NMO_ERR_NOT_FOUND for no object */
    nmo_status_t (*set_flags)(void *impl, nmo_object_id_t id, uint32_t flags);
} nmo_world_backend_t;

struct nmo_world {
    const nmo_world_backend_t *backend;
    void *impl;
    const nmo_type_registry_t *types;
    /* The column map of every class below NMO_WORLD_COMPONENT_MAX: rows[row_of[class]] holds,
       per component, 0 where the class has that layer (it derives from that class, its own
       type or its nearest registered ancestor's) or NMO_WORLD_NO_COLUMN. Row 0 has no layers. */
    uint8_t row_of[NMO_WORLD_COMPONENT_MAX];
    uint8_t *rows;
};

/* A world over `backend`, its class tables built from `types` */
nmo_status_t nmo_world_create(const nmo_type_registry_t *types, nmo_allocator_t *allocator,
                              const nmo_world_backend_t *backend, void *impl, nmo_world_t **out);
void nmo_world_destroy(nmo_world_t *world, nmo_allocator_t *allocator);

/* The IDs a query matches in ascending order, copied before the caller changes anything: what
   eng_objects_of_class gave, for walks that keep CK's list order or whose body creates or
   destroys objects. *out_ids is malloc'd (NULL for none); the count, or 0 out of memory */
size_t nmo_world_collect(const nmo_world_t *world, const nmo_world_query_desc_t *desc,
                         nmo_object_id_t **out_ids);

#endif /* ENG_KERNEL_WORLD_WORLD_H */
