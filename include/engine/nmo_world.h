/**
 * @file nmo_world.h
 * @brief The engine's world: the objects it runs, their records and their
 *        components, read by object ID and walked by class.
 *
 * A built-in or plugin class's state struct is a layer component; its
 * component ID is the class ID, and an object has every layer of the classes
 * it derives from (a derived state struct starts with its parent's).
 * nmo_world_get(world, id, NMO_CID_3DENTITY) is the object's state seen as a
 * CK3dEntity, or NULL when the object is no 3D entity. Other components are
 * registered: columns every object of some classes carries, and sparse ones an
 * object may have.
 *
 * A world made with nmo_world_create() keeps its objects itself, as the
 * engine's world (nmo_engine_world) does: there the engine adds, loads and
 * removes the objects (load, create, copy and destroy them through the engine,
 * not on its world), and the objects' components are read and written here.
 * A loaded behavior graph or parameter object (behavior, IO, link, parameter
 * input, operation, parameter local, parameter output, parameter) keeps its
 * state in the document the engine reads: its layers answer NULL. One made or
 * copied at run time has its state here.
 *
 * A world belongs to one thread. Pointers and rows it hands out stay valid
 * until the object is removed, or until an object is added to the same class
 * and ID window (the rows of a window move as it grows); a sparse component's
 * data stays valid until that component is given to or taken from any object.
 */

#ifndef NMO_WORLD_H
#define NMO_WORLD_H

#include "core/nmo_allocator.h"
#include "document/nmo_object_source.h"
#include "document/nmo_object_state_copy.h"
#include "engine/nmo_engine.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_type_system.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NMO_WORLD_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_WORLD_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_world nmo_world_t;

/** A component ID: a class ID for a layer, or (NMO_WORLD_REGISTERED_COMPONENT_BIT | index). */
typedef uint32_t nmo_component_id_t;

/** Bit set on component IDs returned by nmo_world_register_component(). */
#define NMO_WORLD_REGISTERED_COMPONENT_BIT 0x80000000u
/** In a row's column map: the object has no such component. */
#define NMO_WORLD_NO_COLUMN 0xFFFFu

/* ---- worlds ---- */

/** How to make a world that keeps its objects itself. */
typedef struct nmo_world_desc {
    /** Every byte the world keeps; a region's allocator checkpoints the world with the region. */
    nmo_allocator_t *allocator;
    /** The classes and their state structs. Borrowed: it must outlive the world, and every
        checkpoint image of it. */
    const nmo_type_registry_t *types;
    /** Optional allocator for transient scratch buffers (defaults to nmo_allocator_default()). */
    nmo_allocator_t *scratch_allocator;
} nmo_world_desc_t;

/** A world that keeps its objects itself, all of them in `desc->allocator`. */
NMO_API nmo_status_t nmo_world_create(const nmo_world_desc_t *desc, nmo_world_t **out);
/** Free a world made with nmo_world_create(); the objects still there lose their components
    first, remove hooks included. */
NMO_API void nmo_world_destroy(nmo_world_t *world);
/** The engine's world. */
NMO_API nmo_world_t *nmo_engine_world(nmo_engine_t *engine);

/* ---- registered components ---- */

typedef enum nmo_component_kind {
    NMO_COMPONENT_COLUMN = 1,  /**< every object of the given classes (and subclasses) has one */
    NMO_COMPONENT_SPARSE = 2,  /**< an object has one once nmo_world_sparse_ensure() gave it */
} nmo_component_kind_t;

/**
 * Called with the component's zeroed data when an object gets it, and before it
 * goes (on nmo_world_remove(), nmo_world_sparse_remove() and nmo_world_destroy()).
 * A hook may read and write objects, but while one runs the world refuses to add
 * or remove objects or sparse components (NMO_ERR_INVALID_STATE, or NULL from
 * nmo_world_sparse_ensure() for a new one). A region restore runs no hooks:
 * whatever a hook keeps outside the world needs a rollback of its own.
 */
typedef struct nmo_component_hooks {
    void *user;  /**< passed back to both hooks */
    void (*add)(void *user, nmo_world_t *world, nmo_object_id_t id, void *data);
    void (*remove)(void *user, nmo_world_t *world, nmo_object_id_t id, void *data);
} nmo_component_hooks_t;

/** A component to register. */
typedef struct nmo_component_desc {
    nmo_component_kind_t kind;
    uint32_t size;                 /**< bytes, not 0 */
    uint32_t align;                /**< a power of two; 0 for the platform's largest */
    /** NMO_COMPONENT_COLUMN: the classes whose objects (subclasses' too) carry it */
    const nmo_class_id_t *classes;
    size_t class_count;            /**< entries in `classes`, not 0 for a column */
    nmo_component_hooks_t hooks;   /**< either hook may be NULL */
} nmo_component_desc_t;

/**
 * Register a component before the first nmo_world_add(); *out receives its ID.
 * NMO_ERR_INVALID_STATE after it, NMO_ERR_LIMIT_EXCEEDED past 0x80000000
 * registered components or 65,534 column components.
 */
NMO_API nmo_status_t nmo_world_register_component(nmo_world_t *world,
                                                  const nmo_component_desc_t *desc,
                                                  nmo_component_id_t *out);

/* ---- objects and their records ---- */

/** Take the next `count` object IDs as a window; *out_first is the first. IDs are not reused. */
NMO_API nmo_status_t nmo_world_reserve(nmo_world_t *world, nmo_object_id_t count,
                                       nmo_object_id_t *out_first);
/**
 * Add an object with a reserved ID never added before. Its state and columns
 * start zeroed. NMO_ERR_OUT_OF_BOUNDS for an ID outside every window,
 * NMO_ERR_ALREADY_EXISTS for one in use or removed, NMO_ERR_INVALID_STATE in a
 * hook. A refused or failed add changes nothing.
 */
NMO_API nmo_status_t nmo_world_add(nmo_world_t *world, nmo_object_id_t id,
                                   nmo_class_id_t class_id, const char *name);
/** Remove an object, its components with it (their remove hooks first). Its ID stays reserved
    and cannot be added again, so a reference to it resolves to nothing from then on.
    NMO_ERR_INVALID_STATE in a hook. */
NMO_API nmo_status_t nmo_world_remove(nmo_world_t *world, nmo_object_id_t id);

/* ---- loading a document ---- */

typedef struct nmo_object_repository nmo_object_repository_t;

/** The objects nmo_world_load() takes from a document. */
typedef struct nmo_world_load_desc {
    /** The document's objects; never written. The loaded states borrow its buffers that hold no
        reference (NMO_OBJECT_STATE_COPY_SHARE), so its document must outlive the world and
        every checkpoint image of it, unchanged in those buffers. */
    const nmo_object_repository_t *repository;
    /** The IDs to load: `last - first + 1` world IDs, `first` at the start */
    nmo_object_id_t first, last;
    /** 0 to reserve a new window for them; else the world ID `first` takes in a window reserved
        before, whose IDs for the range must never have been added */
    nmo_object_id_t at;
    /** The world ID of the document's object `id`, for references; NULL maps the range onto
        its window and every other ID to 0 */
    nmo_object_id_map_fn map;
    void *user;
} nmo_world_load_desc_t;

/**
 * @brief Load a range of a document's objects.
 *
 * Adds each object of the range in ID order with its class, name and flags,
 * and its state copied with every reference mapped and its plain buffers
 * borrowed (nmo_object_state_copy()); the copies' allocations are the world's.
 * On failure the objects the load added are removed again (a window it
 * reserved stays reserved).
 *
 * @param world A world made with nmo_world_create()
 * @param desc The document, the range, where it goes and how references map
 * @param out_first Receives the world ID of `desc->first`
 * @return NMO_OK; NMO_ERR_OUT_OF_BOUNDS when `at` and the range are not inside
 *         one window; NMO_ERR_ALREADY_EXISTS for an ID in use or removed;
 *         NMO_ERR_INVALID_STATE in a hook
 */
NMO_API nmo_status_t nmo_world_load(nmo_world_t *world, const nmo_world_load_desc_t *desc,
                                    nmo_object_id_t *out_first);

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
/** The same component, to change in place (a loaded array through nmo_world_buffer_mut()).
 * Engine-owned worlds return NULL for 3D entity layers and layers derived from them.
 * Use nmo_engine_set_entity_world_matrix() to update a live transform and its children.
 * Standalone worlds allow direct layer edits. */
NMO_API void *nmo_world_get_mut(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c);

/**
 * @brief The array or string an object's field points to, to write.
 *
 * A load leaves buffers that hold no reference in their document
 * (NMO_OBJECT_STATE_COPY_SHARE); the first call copies such a buffer into the
 * world and repoints the field, so write a loaded array only through this.
 *
 * @param world The world
 * @param id The object
 * @param c The layer, a class ID
 * @param field An index into the reflected fields of the layer's type
 * @return The buffer; NULL for no object, layer, array field or data, or for a
 *         borrowed buffer whose length the reflection cannot give
 */
NMO_API void *nmo_world_buffer_mut(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c,
                                   uint16_t field);

/** Give the object sparse component `c` (zeroed the first time); NULL for no object, no such
    sparse component, or a new one asked for in a hook. */
NMO_API void *nmo_world_sparse_ensure(nmo_world_t *world, nmo_object_id_t id,
                                      nmo_component_id_t c);
/** Take sparse component `c` from the object (its remove hook first); NMO_ERR_NOT_FOUND when it
    has none, NMO_ERR_INVALID_STATE in a hook. */
NMO_API nmo_status_t nmo_world_sparse_remove(nmo_world_t *world, nmo_object_id_t id,
                                             nmo_component_id_t c);

/**
 * The world ID that `ref`, stored in object `holder`'s state, points to; 0
 * for none or for an object that no longer exists. References hold world IDs.
 */
NMO_API nmo_object_id_t nmo_world_ref(const nmo_world_t *world, nmo_object_id_t holder,
                                      const nmo_ref_t *ref);

/** A world's objects as an object source; `source` reads this struct, so keep it as long. */
typedef struct nmo_world_source {
    nmo_object_source_t source;        /**< what to pass on */
    const nmo_world_t *world;
    nmo_object_id_t first_id, last_id; /**< the objects `next` walks; both 0 for all */
} nmo_world_source_t;

/**
 * @brief A world's objects as an object source (document/nmo_object_source.h).
 *
 * `next` walks the objects with IDs in [first_id, last_id] in ID order (a copy
 * batch's, say); every object of the world answers by ID, so references out of
 * the range still read. A script model built from it
 * (nmo_script_model_build_from()) uses world IDs. The source has no building
 * block registry or message names; set `source.behaviors` and
 * `source.message_name` to add them.
 *
 * @param world A world made with nmo_world_create(), whose references hold world
 *        IDs; it must outlive the source's use
 * @param first_id The first ID to walk (0 with `last_id` 0: all)
 * @param last_id The last ID to walk
 * @param out Receives the source
 * @return NMO_OK; NMO_ERR_INVALID_ARGUMENT for a NULL argument or a range
 *         ending before it starts
 */
NMO_API nmo_status_t nmo_world_object_source(const nmo_world_t *world, nmo_object_id_t first_id,
                                             nmo_object_id_t last_id, nmo_world_source_t *out);

/* ---- row handles: resolve once, read several components inline ---- */

/** Where one object's components are. Valid as long as pointers are (see above). */
typedef struct nmo_world_row {
    const void *const *columns;            /**< column bases */
    const uint32_t *strides;               /**< bytes per row of each column */
    const uint16_t *layer_column_of;       /**< layer class_id -> column, NMO_WORLD_NO_COLUMN */
    const uint16_t *registered_column_of;  /**< registered index -> column, NMO_WORLD_NO_COLUMN */
    uint32_t layer_limit;                  /**< layer class IDs stored are < layer_limit */
    uint32_t registered_limit;             /**< registered indices stored are < registered_limit */
    uint32_t row;
    nmo_class_id_t class_id;               /**< the object's class */
} nmo_world_row_t;

/** Fill `out` for the object; false for no object, and then `out` has no components. */
NMO_API bool nmo_world_resolve(const nmo_world_t *world, nmo_object_id_t id, nmo_world_row_t *out);

/** The row's dense component `c` (a layer or a column), NULL when it has none. */
static inline const void *nmo_world_row_get(const nmo_world_row_t *row, nmo_component_id_t c)
{
    uint16_t column = NMO_WORLD_NO_COLUMN;
    if ((c & NMO_WORLD_REGISTERED_COMPONENT_BIT) != 0u) {
        uint32_t idx = c & ~NMO_WORLD_REGISTERED_COMPONENT_BIT;
        if (idx < row->registered_limit) column = row->registered_column_of[idx];
    } else if (c < row->layer_limit) {
        column = row->layer_column_of[c];
    }
    if (column == NMO_WORLD_NO_COLUMN) return NULL;
    return (const uint8_t *)row->columns[column] + (size_t)row->row * row->strides[column];
}

/* ---- queries ---- */

typedef enum nmo_world_order {
    /** Classes in ascending ID, each class's objects in engine order. */
    NMO_WORLD_ORDER_CLASS = 0,
    /** All matching objects in engine order. */
    NMO_WORLD_ORDER_ENGINE = 1,
} nmo_world_order_t;

typedef struct nmo_world_query_desc {
    /** The class to visit; 0 for every class, which always goes in engine order */
    nmo_class_id_t class_id;
    /** Also every class nmo_world_is_a() puts under it (no meaning for class 0) */
    bool derived;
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

/** The name of object `i` of the iterator's current range (i < it->count), as
    nmo_world_name() gives it but read where the walk is; NULL for none. */
NMO_API const char *nmo_world_iter_name(const nmo_world_iter_t *it, uint32_t i);

/** Start a walk; call nmo_world_query_next() before reading a range. The world must not
    gain or lose objects during the walk. */
NMO_API void nmo_world_query_begin(const nmo_world_t *world, const nmo_world_query_desc_t *desc,
                                   nmo_world_iter_t *it);
/** Move to the next range; false at the end. */
NMO_API bool nmo_world_query_next(nmo_world_iter_t *it);

#ifdef __cplusplus
}
#endif

#endif /* NMO_WORLD_H */
