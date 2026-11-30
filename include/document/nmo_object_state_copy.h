/**
 * @file nmo_object_state_copy.h
 * @brief Copy one object's state out of its document, every reference mapped
 *        to the ID its target takes elsewhere: how a runtime that keeps its
 *        own objects (the engine's world) loads them; and make a new object's
 *        default state without a document.
 *
 * libnmo knows where a state's references are, the reflected fields and the
 * ones its types keep in their own structures (behavior links, attributes,
 * data-array cells, grid layers, portals, skin bones). Unless it shares plain
 * buffers (NMO_OBJECT_STATE_COPY_SHARE), the copy owns every allocation it
 * points to, so writing it never touches the document.
 * Not part of the umbrella header.
 */

#ifndef NMO_OBJECT_STATE_COPY_H
#define NMO_OBJECT_STATE_COPY_H

#include "nmo_types.h"
#include "core/nmo_error.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NMO_OBJECT_STATE_COPY_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_OBJECT_STATE_COPY_API_TIER NMO_API_TIER_ADVANCED_C

typedef struct nmo_allocator nmo_allocator_t;
typedef struct nmo_arena nmo_arena_t;
typedef struct nmo_object nmo_object_t;
typedef struct nmo_type_registry nmo_type_registry_t;

/** The ID that object `id` of the source document takes in the copy's world; 0 for none. */
typedef nmo_object_id_t (*nmo_object_id_map_fn)(void *user, nmo_object_id_t id);

/**
 * Leave the state's plain buffers that hold no reference (arrays of vertices,
 * indices, colors, weights, pixels; strings) pointing into the source instead of
 * copying them. The copy must then not write those buffers, nor outlive the
 * source document; to write one, copy it first and repoint the field.
 */
#define NMO_OBJECT_STATE_COPY_SHARE (1u << 0)

/**
 * @brief Copy an object's state with its references mapped.
 *
 * Everything the copy owns is allocated in `arena`, and every resolved
 * reference in it (`id`, not `raw_id`) and every stored object ID is mapped
 * through `map`. On failure `out_state` may hold part of a copy, whose
 * allocations stay in `arena`.
 *
 * @param types The registry the object's type is in
 * @param source The object to copy (its state is only read)
 * @param arena Where the copy's allocations go
 * @param map The ID each referenced object takes; called for every stored ID
 * @param user Passed to `map`
 * @param flags NMO_OBJECT_STATE_COPY_* (0 copies everything)
 * @param out_state `capacity` zeroed bytes that receive the copy
 * @param capacity Bytes at `out_state`
 * @return NMO_OK; NMO_ERR_NOT_FOUND for an object without state or type;
 *         NMO_ERR_INVALID_ARGUMENT when the state does not fit;
 *         NMO_ERR_NOT_SUPPORTED for a type with pointers but no copy of its own
 */
NMO_API nmo_status_t nmo_object_state_copy(const nmo_type_registry_t *types,
                                           const nmo_object_t *source, nmo_arena_t *arena,
                                           nmo_object_id_map_fn map, void *user, uint32_t flags,
                                           void *out_state, size_t capacity);

/**
 * @brief A new object's default state, as a document's create makes it: each
 *        layer of the class's type (its own or its nearest registered
 *        ancestor's) created, the base first.
 *
 * What the state allocates comes from `arena` (nmo_object_state_arena_create()),
 * its resizable arrays from the arena's allocator, which
 * nmo_object_state_release() frees, as for a copy. On failure the layers made
 * are destroyed again.
 *
 * @param types The registry the class's type is in
 * @param class_id The new object's class
 * @param arena Where the state's allocations go
 * @param out_state `capacity` zeroed bytes that receive the state
 * @param capacity Bytes at `out_state`
 * @return NMO_OK; NMO_ERR_NOT_FOUND for a class without a type or state;
 *         NMO_ERR_INVALID_ARGUMENT when the state does not fit
 */
NMO_API nmo_status_t nmo_object_state_create(const nmo_type_registry_t *types,
                                             nmo_class_id_t class_id, nmo_arena_t *arena,
                                             void *out_state, size_t capacity);

/**
 * @brief An arena to copy states into, as a document's: what a copy allocates
 *        goes with the arena, except its resizable arrays (nmo_array_t members),
 *        which are made with `allocator` so they can grow, and which
 *        nmo_object_state_release() frees.
 *
 * @param allocator Where the arena's blocks and the copies' arrays come from (NULL: the default)
 * @param block_size The arena's first block (0: a default)
 * @return The arena (nmo_arena_destroy() frees it); NULL out of memory
 */
NMO_API nmo_arena_t *nmo_object_state_arena_create(nmo_allocator_t *allocator, size_t block_size);

/**
 * @brief Free what a copied state holds outside its arena, its resizable
 *        arrays, each layer of its type as a document's discard frees them.
 *
 * Nothing the arena holds is freed, nor a buffer the copy shares
 * (NMO_OBJECT_STATE_COPY_SHARE): those are plain pointers, never arrays.
 *
 * @param types The registry the object's type is in
 * @param object The class, type and state to release (`state` may be NULL)
 */
NMO_API void nmo_object_state_release(const nmo_type_registry_t *types, const nmo_object_t *object);

#ifdef __cplusplus
}
#endif

#endif /* NMO_OBJECT_STATE_COPY_H */
