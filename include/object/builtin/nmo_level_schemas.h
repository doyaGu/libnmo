/**
 * @file nmo_level_schemas.h
 * @brief Public API for CKLevel schema-based serialization
 *
 * Provides schema definitions and (de)serialization functions for CKLevel.
 * CKLevel is the top-level container managing scenes and global objects.
 * 
 * Based on official Virtools SDK (reference/src/CKLevel.cpp:346-471):
 * - CKLevel manages scene list and default level scene
 * - Stores current scene reference and level scene with embedded chunk
 * - Optionally stores inactive manager GUIDs and duplicate manager names
 */

#ifndef NMO_CKLEVEL_SCHEMAS_H
#define NMO_CKLEVEL_SCHEMAS_H

#include "nmo_types.h"
#include "core/nmo_array.h"
#include "core/nmo_guid.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/nmo_object_type_common.h"

#define NMO_LEVEL_SCHEMAS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_LEVEL_SCHEMAS_API_TIER NMO_API_TIER_PUBLIC_PROTOCOL

#ifdef __cplusplus
extern "C" {
#endif

/* Forward declarations */
typedef struct nmo_arena nmo_arena_t;
typedef struct nmo_chunk nmo_chunk_t;

typedef struct nmo_type_descriptor nmo_type_descriptor_t;

/* =============================================================================
 * CKLevel STATE STRUCTURES
 * ============================================================================= */

/**
 * @brief CKLevel state
 * 
 * CKLevel is the root container for a Virtools composition, managing all scenes
 * and providing the execution context.
 * 
 * Storage layout:
 * 1. CK_STATESAVE_LEVELDEFAULTDATA: Legacy arrays + scene list
 * 2. CK_STATESAVE_LEVELSCENE: Current scene + level scene with embedded chunk
 * 3. CK_STATESAVE_LEVELINACTIVEMAN (optional): Inactive manager GUIDs
 * 4. CK_STATESAVE_LEVELDUPLICATEMAN (optional): Duplicate manager names
 * 
 * Reference: reference/src/CKLevel.cpp:346-471
 */
typedef struct nmo_level_state {
    /* Base class state */
    nmo_beobject_state_t base;         /**< CKBeObject base state */
    
    /* Scene management */
    nmo_array_t legacy_object_ids;       /**< First legacy object sequence (nmo_ref_t) */
    nmo_array_t legacy_pointer_ids;      /**< Second legacy object sequence (nmo_ref_t) */
    nmo_array_t scene_ids;               /**< Scene references (nmo_ref_t) */
    
    nmo_ref_t current_scene;              /**< Current active scene */
    nmo_ref_t level_scene;                /**< Default level scene */
    
    /* Level scene embedded chunk */
    nmo_chunk_t *level_scene_chunk;      /**< Embedded chunk for level scene */
    /** Positions in level_scene_chunk's data of the object ids it holds. The
     *  chunk is written with a file, so it tracks none itself; these were
     *  found by reading it as a scene. The ids there are runtime ids. */
    uint32_t *level_scene_id_positions;
    uint32_t level_scene_id_count;
    
    /* Manager state (optional, rarely used) */
    uint8_t has_inactive_manager_section; /**< Presence of LEVELINACTIVEMAN section */
    nmo_array_t inactive_manager_guids;  /**< Inactive manager GUIDs (nmo_guid_t) */

    uint8_t has_duplicate_manager_section; /**< Presence of LEVELDUPLICATEMAN section */
    nmo_array_t duplicate_manager_names; /**< Duplicate manager names (char *) */
    uint8_t *duplicate_manager_tail;      /**< Uninterpreted data after the first terminator */
    size_t duplicate_manager_tail_size;   /**< Size of duplicate_manager_tail in bytes */
} nmo_level_state_t;

/* =============================================================================
 * PUBLIC API
 * ============================================================================= */

NMO_API nmo_status_t nmo_level_deserialize(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_level_serialize(
    const void *instance,
    nmo_chunk_t *out_chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_level_prepare_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_level_remap_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

/**
 * Put object `object_id` in the level's own scene when object `of_id` is in
 * it. With `flags`, an object not in it yet joins with those flags (CK adds a
 * new script to its owner's scenes so: CKBeObject::AddToSelfScenes); without,
 * it is in it as `of_id` is (its flags, whether it starts active, and its
 * initial value), in it already or not. The scene chunk and the positions of
 * its ids are replaced by new ones from `arena` (the old ones stay valid until
 * the arena goes). NMO_ERR_NOT_FOUND when the level has no scene whose ids it
 * knows, or `of_id` is not in it.
 */
NMO_API nmo_status_t nmo_level_scene_join(
    nmo_level_state_t *state,
    nmo_arena_t *arena,
    nmo_object_id_t object_id,
    nmo_object_id_t of_id,
    const uint32_t *flags);

/**
 * Put object `object_id` in the level's own scene as object `like_id` is in
 * it: nmo_level_scene_join() without flags.
 */
NMO_API nmo_status_t nmo_level_scene_add_like(
    nmo_level_state_t *state,
    nmo_arena_t *arena,
    nmo_object_id_t object_id,
    nmo_object_id_t like_id);

/** Whether object `object_id` is in the level's own scene. */
NMO_API bool nmo_level_scene_contains(
    const nmo_level_state_t *state,
    nmo_object_id_t object_id);

/**
 * Put object `to_id` in the level's own scene where object `from_id` is, with
 * its flags and initial value, and take `from_id` out; an entry `to_id` has
 * already goes. The scene chunk and the positions of its ids are replaced as
 * nmo_level_scene_join() replaces them. NMO_ERR_NOT_FOUND when the level has
 * no scene whose ids it knows, or `from_id` is not in it.
 */
NMO_API nmo_status_t nmo_level_scene_replace(
    nmo_level_state_t *state,
    nmo_arena_t *arena,
    nmo_object_id_t from_id,
    nmo_object_id_t to_id);

/**
 * Update the scene descriptor flags of `object_id` in the level's own scene,
 * keeping its initial value intact. NMO_ERR_NOT_FOUND when the level has no
 * scene whose ids it knows, or `object_id` is not in it.
 */
NMO_API nmo_status_t nmo_level_scene_set_object_flags(
    nmo_level_state_t *state,
    nmo_arena_t *arena,
    nmo_object_id_t object_id,
    uint32_t flags);

/**
 * Make `scene` the level's own scene: the scene a level launches with, whose
 * objects start active or not by their flags, and whose background, ambient
 * light, fog and starting camera the level shows. Its object ids are runtime
 * ids, written as the saved file's indices. The scene chunk and the positions
 * of its ids are replaced by new ones from `arena` (the old ones stay valid
 * until the arena goes).
 */
struct nmo_scene_state;
NMO_API nmo_status_t nmo_level_scene_set(
    nmo_level_state_t *state,
    nmo_arena_t *arena,
    const struct nmo_scene_state *scene);

NMO_DECLARE_OBJECT_SCHEMA(nmo_level_vtable, nmo_register_level_type)

#ifdef __cplusplus
}
#endif

#endif /* NMO_CKLEVEL_SCHEMAS_H */
