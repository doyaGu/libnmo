/**
 * @file nmo_world.h
 * @brief The engine's world: the objects it runs, their records and their
 *        state components, read by object ID and walked by class.
 *
 * A built-in or plugin class's state struct is a layer component; its
 * component ID is the class ID, and an object has every layer of the classes
 * it derives from (a derived state struct starts with its parent's).
 * nmo_world_get(world, id, NMO_CID_3DENTITY) is the object's state seen as a
 * CK3dEntity, or NULL when the object is no 3D entity.
 *
 * A world belongs to its engine's thread. Pointers and rows it hands out stay
 * valid until the object is destroyed or, while the engine runs on documents,
 * until the first write (nmo_world_get_mut, nmo_world_set_flags) to an object
 * of a document it shares: that write copies the document and moves its
 * objects' states, so look them up again after it.
 */

#ifndef NMO_WORLD_H
#define NMO_WORLD_H

#include "engine/nmo_engine.h"
#include "object/nmo_class_ids.h"

#include <stdbool.h>
#include <stdint.h>

#define NMO_WORLD_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_WORLD_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_world nmo_world_t;

/** A component ID. A layer component's ID is its class ID. */
typedef uint16_t nmo_component_id_t;

/** Component IDs are below this; so are the classes that have layer components. */
#define NMO_WORLD_COMPONENT_MAX 256u
/** In a row's column map: the object has no such component. */
#define NMO_WORLD_NO_COLUMN 0xFFu

/** The engine's world. */
NMO_API nmo_world_t *nmo_engine_world(nmo_engine_t *engine);

/* ---- objects and their records ---- */

/** Whether the object exists (and is not destroyed). */
NMO_API bool nmo_world_has(const nmo_world_t *world, nmo_object_id_t id);
/** The object's class, 0 for no object. */
NMO_API nmo_class_id_t nmo_world_class(const nmo_world_t *world, nmo_object_id_t id);
/** The object's name as the engine shows it (run-time renames included), NULL for none. */
NMO_API const char *nmo_world_name(const nmo_world_t *world, nmo_object_id_t id);
/** The object's CK_OBJECT flags, 0 for no object. */
NMO_API uint32_t nmo_world_flags(const nmo_world_t *world, nmo_object_id_t id);
/** Set the object's CK_OBJECT flags. NMO_ERR_NOT_FOUND for no object. */
NMO_API nmo_status_t nmo_world_set_flags(nmo_world_t *world, nmo_object_id_t id, uint32_t flags);
/** Rename the object, as the engine's rename does. */
NMO_API nmo_status_t nmo_world_set_name(nmo_world_t *world, nmo_object_id_t id, const char *name);
/** Whether the object's class is `class_id` or derives from it. */
NMO_API bool nmo_world_is_a(const nmo_world_t *world, nmo_object_id_t id, nmo_class_id_t class_id);

/* ---- components of one object ---- */

/** The object's component `c`, NULL when it has none. */
NMO_API const void *nmo_world_get(const nmo_world_t *world, nmo_object_id_t id,
                                  nmo_component_id_t c);
/** The same component, to change in place. The first write to an object of a document the
    engine shares copies that document (see the pointer note above). */
NMO_API void *nmo_world_get_mut(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c);

/**
 * The world ID that `ref`, stored in object `holder`'s state, points to; 0
 * for none or for an object that no longer exists.
 */
NMO_API nmo_object_id_t nmo_world_ref(const nmo_world_t *world, nmo_object_id_t holder,
                                      const nmo_ref_t *ref);

/* ---- row handles: resolve once, read several components inline ---- */

/** Where one object's components are. Valid while the object exists. */
typedef struct nmo_world_row {
    void *const *columns;      /**< column bases */
    const uint32_t *strides;   /**< bytes per row of each column */
    const uint8_t *column_of;  /**< component -> column, NMO_WORLD_NO_COLUMN for none */
    uint32_t row;
    nmo_class_id_t class_id;   /**< the object's class */
} nmo_world_row_t;

/** Fill `out` for the object; false for no object, and then `out` has no components. */
NMO_API bool nmo_world_resolve(const nmo_world_t *world, nmo_object_id_t id, nmo_world_row_t *out);

/** The row's component `c`, NULL when it has none. */
static inline void *nmo_world_row_get(const nmo_world_row_t *row, nmo_component_id_t c)
{
    if (c >= NMO_WORLD_COMPONENT_MAX) return NULL;
    const uint8_t column = row->column_of[c];
    if (column == NMO_WORLD_NO_COLUMN) return NULL;
    return (uint8_t *)row->columns[column] + (size_t)row->row * row->strides[column];
}

/* ---- queries ---- */

typedef enum nmo_world_order {
    /** Classes in ascending ID, each class's objects in engine order. */
    NMO_WORLD_ORDER_CLASS = 0,
    /** All matching objects in engine order. */
    NMO_WORLD_ORDER_ENGINE = 1,
} nmo_world_order_t;

typedef struct nmo_world_query_desc {
    nmo_class_id_t class_id;   /**< the class to visit */
    bool derived;              /**< also its subclasses */
    nmo_world_order_t order;
    /** Only objects with IDs in [first_id, last_id]; both 0 for all */
    nmo_object_id_t first_id, last_id;
} nmo_world_query_desc_t;

/** A walk over the objects a query matches, a range at a time. */
typedef struct nmo_world_iter {
    nmo_world_row_t row;          /**< the range's first row */
    const nmo_object_id_t *ids;   /**< the range's object IDs */
    uint32_t count;               /**< objects in the range */
    /* The rest is the iterator's own. */
    const nmo_world_t *world;
    nmo_world_query_desc_t desc;
    size_t cursor[3];
    nmo_object_id_t id;
} nmo_world_iter_t;

/** The row of object `i` of the iterator's current range (i < it->count). */
static inline nmo_world_row_t nmo_world_iter_row(const nmo_world_iter_t *it, uint32_t i)
{
    nmo_world_row_t row = it->row;
    row.row += i;
    return row;
}

/** Start a walk; call nmo_world_query_next() before reading a range. */
NMO_API void nmo_world_query_begin(const nmo_world_t *world, const nmo_world_query_desc_t *desc,
                                   nmo_world_iter_t *it);
/** Move to the next range; false at the end. */
NMO_API bool nmo_world_query_next(nmo_world_iter_t *it);

#ifdef __cplusplus
}
#endif

#endif /* NMO_WORLD_H */
