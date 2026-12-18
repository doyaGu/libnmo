/**
 * @file kernel/lifecycle/scene.h
 * @brief Objects in the level: scene membership, initial conditions, dynamic
 *        objects, and copying and deleting objects with their dependencies.
 */

#ifndef ENG_KERNEL_LIFECYCLE_SCENE_H
#define ENG_KERNEL_LIFECYCLE_SCENE_H

#include "../object/array.h"
#include "../entity3d/curve.h"
#include "../object/module.h"
#include "../object/object_kind.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"

typedef struct eng_saved_local {
    nmo_object_id_t id;
    nmo_guid_t type;
    uint32_t size;
    uint8_t *data;
    nmo_chunk_t *custom;
    bool myself;
    bool setting;
    bool has_value;
} eng_saved_local_t;

typedef struct eng_behavior_snapshot {
    nmo_allocator_t *storage;
    nmo_object_id_t id;
    int32_t visibility;
    unsigned refs;
    uint32_t child_count, local_count;
    struct eng_behavior_snapshot **children;
    eng_saved_local_t *locals;
} eng_behavior_snapshot_t;

typedef struct eng_legacy_attribute_ic {
    nmo_beobject_state_t state;
    nmo_arena_t *arena;
    eng_saved_refs_t refs;
} eng_legacy_attribute_ic_t;

/*
 * An object's initial condition in the level scene (CKScene's object
 * initial value), of what the engine models: an array's columns and cells,
 * a 3D entity's world matrix.
 */
typedef struct eng_ic {
    nmo_object_id_t id;
    bool from_file;
    eng_behavior_snapshot_t *behavior;
    eng_legacy_attribute_ic_t *legacy_attributes;
    bool attributes_only;
    bool has_array;
    eng_array_t array;
    bool has_matrix;
    bool has_entity_flags;
    uint32_t entity_flags;
    float world[16];
    bool has_parent;
    nmo_object_id_t parent; /* a 3D entity's parent then (0 for none), which CK3dEntity::Load sets */
    uint32_t curve_mask;
    eng_curve_properties_t curve_properties;
    bool has_curve_points;
    eng_curve_points_t curve_points;
    uint32_t curvepoint_mask;
    eng_curvepoint_properties_t curvepoint_properties;
    int32_t visibility; /* CK_OBJECT_VISIBLE and HIERACHICALHIDE, which CKObject::Load restores */
    eng_saved_parts_t parts; /* the modules' members, by object kind (kernel/object/object_kind.h) */
} eng_ic_t;

/* A scene's initial conditions, independent of Save State handles. */
typedef struct eng_ics {
    nmo_array_t /* eng_ic_t */ list;
    eng_map_t map; /* object -> index in list */
} eng_ics_t;

typedef struct eng_scene_member {
    nmo_object_id_t id;
    uint32_t flags;
    const struct nmo_chunk *file_ic; /* owned by the scene's source module */
    bool had_file_ic;
} eng_scene_member_t;

struct eng_scene {
    nmo_object_id_t id;
    nmo_array_t /* eng_scene_member_t */ members;
    eng_map_t objects;
    eng_ics_t ics;
    uint32_t environment_settings, background_color, ambient_color, fog_color;
    int32_t fog_mode;
    float fog_start, fog_end, fog_density;
    nmo_object_id_t background_texture, starting_camera;
};

#define ENG_DEPENDENCY_CLASSES 128
/* A CKDependencies: flags and each class's dependency mask. */
struct eng_dependencies {
    uint32_t flags;
    uint32_t classes[ENG_DEPENDENCY_CLASSES];
};

/* A bounded, pointer-free request for a script-free copy. Only retained
 * for checkpoint worlds. Results and closure order are verified locally. */
enum { ENG_COPY_MAX = 8 };
typedef struct eng_copy_recipe {
    eng_dependencies_t deps;
    nmo_object_id_t originals[ENG_COPY_MAX], copies[ENG_COPY_MAX];
    uint32_t classes[ENG_COPY_MAX];
    uint32_t count;
    uint32_t activate, dynamic;
} eng_copy_recipe_t;

#ifdef NMO_COW_ENABLED
bool eng_rebuild_copy(nmo_engine_t *engine, const eng_copy_recipe_t *recipe);
#endif

/* An object copy as the managers see it (kernel/lifecycle/copy.c): the originals and
   their copies in the same order, and the dependency options of the copy */
struct eng_copy {
    const nmo_object_id_t *originals;
    const nmo_object_id_t *copies;
    size_t count;
    const eng_dependencies_t *deps;
    const eng_map_t *index; /* original -> its position */
};

/* CKDependenciesContext::GetClassDependencies for the copy's options */
uint32_t eng_copy_class_dependencies(const eng_copy_t *copy, uint32_t class_id);
/* CKDependenciesContext::Remap: the copy of `reference` when `remap` and the copy has one, else
   `reference` */
nmo_object_id_t eng_copy_remap(const eng_copy_t *copy, nmo_object_id_t reference, bool remap);

/* The objects a copy or delete is collecting (CKDependenciesContext while it prepares) */
/* CKDependenciesContext::AddObjects: `id` joins, with what it brings in turn */
void eng_copy_prepare_object(eng_copy_prepare_t *prepare, nmo_object_id_t id);
/* The same for an object a reference of the object being prepared names */
void eng_copy_prepare_ref(eng_copy_prepare_t *prepare, const nmo_ref_t *ref);
/* The class's dependency mask for this copy or delete */
uint32_t eng_copy_prepare_dependencies(const eng_copy_prepare_t *prepare, uint32_t class_id);

typedef struct eng_delete_request {
    struct eng_delete_request *next;
    int32_t count;
    eng_dependencies_t *deps; /* NULL selects the delete defaults */
    nmo_object_id_t ids[];
} eng_delete_request_t;

typedef struct eng_retired_parameter_value {
    nmo_guid_t type;
    uint8_t *data;
    size_t size;
    bool temporary;
    nmo_object_id_t parameter;
} eng_retired_parameter_value_t;

/* CKObjectManager's dynamic objects and deferred deletions */
typedef struct eng_dynamic {
    /* The objects created or loaded as dynamic (CK_OBJECTCREATION_DYNAMIC), in that order.
     * Destroyed objects leave 0 tombstones and are compacted lazily to preserve insertion order. */
    nmo_array_t /* nmo_object_id_t */ objects;
    eng_map_t object_map;   /* id -> index in objects (O(1) membership & unmark) */
    size_t dead_count;      /* 0 tombstones currently in objects */
    eng_map_t deleting_map; /* active batch during eng_destroy_dynamic_objects */
    const nmo_object_id_t *deleting_ids;
    size_t deleting_count;
    bool delete_all; /* DeleteAllDynamicObjects, done at the end of the frame */
    /* While behaviors run (m_DeferDestroyObjects), destroyed objects wait here for the
       end of the frame (CKObjectManager::PostProcess) */
    bool defer;
    bool preparing_delete;
    bool removed_attribute_parameter;
    eng_delete_request_t *first_deferred;
    eng_delete_request_t *last_deferred;
    nmo_array_t /* eng_retired_parameter_value_t */ retired_values;
} eng_dynamic_t;

/* kernel/lifecycle/run.c */
/* CKLevel::AddObject for every object of document `module` (Object Load) */
void eng_add_module_to_level(nmo_engine_t *engine, int32_t module);
/* Object Loader's scene placement after the file has been read. */
nmo_status_t eng_place_loaded_objects(nmo_engine_t *engine, int32_t module, bool add_to_scene, bool merge_as_scene);
bool eng_in_scene(const nmo_engine_t *engine, nmo_object_id_t id);
/* A graph script became idle: clear its current scene activity without callbacks. */
void eng_scene_script_stopped(nmo_engine_t *engine, int32_t node);
void eng_add_to_level_scene(nmo_engine_t *engine, nmo_object_id_t id);
/* AddScript's AddToSelfScenes, including noncurrent scenes. */
bool eng_inherit_script_scene(nmo_engine_t *engine, nmo_object_id_t script, nmo_object_id_t owner);
bool eng_reserve_script_scene_storage(nmo_engine_t *engine, nmo_object_id_t script, nmo_object_id_t owner);
/* CKLevel::SetNextActiveScene of the level scene: CKScene::Init with these
   CK_SCENEOBJECTACTIVITY_FLAGS and CK_SCENEOBJECTRESET_FLAGS at the next frame's start */
void eng_launch_level_scene(nmo_engine_t *engine, int32_t activity, int32_t reset);
void eng_request_scene(nmo_engine_t *engine, nmo_object_id_t scene, int32_t activity, int32_t reset);
nmo_status_t eng_reset_current_scene(nmo_engine_t *engine);
nmo_status_t eng_activate_level_scripts(nmo_engine_t *engine);
/* CKScene::RemoveObjectFromScene of the level scene */
void eng_remove_from_level_scene(nmo_engine_t *engine, nmo_object_id_t id);
bool eng_saved_activity(nmo_engine_t *engine, nmo_object_id_t id, uint32_t *out_flags);

/* kernel/lifecycle/scene_membership.c */
nmo_status_t eng_load_scene_memberships(nmo_engine_t *engine, const eng_range_t *range);
eng_scene_t *eng_scene_by_id(nmo_engine_t *engine, nmo_object_id_t id);
eng_scene_t *eng_current_scene(nmo_engine_t *engine);
nmo_object_id_t eng_current_scene_id(const nmo_engine_t *engine);
bool eng_current_scene_object_is_active(const nmo_engine_t *engine, nmo_object_id_t id);
eng_scene_member_t *eng_find_scene_member(const eng_scene_t *scene, nmo_object_id_t id);
/* Scene `scene->id`'s members and settings from a scene state: its live state
   (ENG_SAVED_REFS_LIVE) or one decoded from a chunk of `module`'s document */
nmo_status_t eng_scene_import(eng_scene_t *scene, const nmo_scene_state_t *state,
                              const eng_module_t *module, eng_saved_refs_t refs);
nmo_status_t eng_scene_prepare_ics(nmo_engine_t *engine, eng_scene_t *scene);
eng_saved_refs_t eng_level_scene_refs(const nmo_level_state_t *level);
nmo_status_t eng_read_level_scene(nmo_engine_t *engine, nmo_object_id_t level_id,
                                  const nmo_level_state_t *level, eng_scene_t *scene);
void eng_scene_apply_environment(nmo_engine_t *engine, const eng_scene_t *scene);
bool eng_scene_insert(eng_scene_t *scene, nmo_object_id_t id, uint32_t flags);
bool eng_scene_contains(const eng_scene_t *scene, nmo_object_id_t id);
void eng_scene_remove(eng_scene_t *scene, nmo_object_id_t id);
bool eng_copy_related_script_scenes(nmo_engine_t *engine, nmo_object_id_t original,
                                    nmo_object_id_t copy, bool include_additional);
void eng_remove_scene_memberships(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t owner);
void eng_free_scene(eng_scene_t *scene);
void eng_free_scene_memberships(nmo_engine_t *engine);
/* CKBeObject::RemoveScript and AddScript have separate callback and membership phases. */
bool eng_remove_script(nmo_engine_t *engine, nmo_object_id_t owner, nmo_object_id_t script);
bool eng_add_script(nmo_engine_t *engine, nmo_object_id_t script, nmo_object_id_t owner);
bool eng_install_copied_scripts(nmo_engine_t *engine, nmo_object_id_t owner,
                                uint32_t first, uint32_t count);
bool eng_attach_script(nmo_engine_t *engine, nmo_object_id_t script, nmo_object_id_t owner);
void eng_attach_copied_script(nmo_engine_t *engine, nmo_object_id_t script, nmo_object_id_t owner);
void eng_retire_behavior(nmo_engine_t *engine, int32_t node);
int eng_set_behavior_owner(nmo_engine_t *engine, int32_t node, nmo_object_id_t owner);

/* kernel/lifecycle/scene.c */
/* CKScene::SetObjectInitialValue: what the engine models of the object */
void eng_save_ic(nmo_engine_t *engine, nmo_object_id_t id);
bool eng_capture_scene_ic(nmo_engine_t *engine, eng_scene_t *scene, nmo_object_id_t id);
struct eng_behavior_snapshot *eng_capture_behavior(nmo_engine_t *engine, int32_t index);
void eng_release_behavior_snapshot(struct eng_behavior_snapshot *snapshot);
bool eng_reserve_scene_ic(eng_scene_t *scene, nmo_object_id_t id);
bool eng_store_scene_behavior_ic(eng_scene_t *scene, nmo_object_id_t id,
                                  struct eng_behavior_snapshot *snapshot);
bool eng_has_scene_ic(const eng_scene_t *scene, nmo_object_id_t id);
nmo_status_t eng_move_scene_ic(eng_scene_t *source, eng_scene_t *target, nmo_object_id_t id);
nmo_status_t eng_remap_scene_ic(nmo_engine_t *engine, eng_scene_t *scene, nmo_object_id_t id,
                                 nmo_object_id_t from, nmo_object_id_t to);
void eng_remove_ic(eng_ics_t *ics, nmo_object_id_t id);
/* Decode the object's non-file initial value without changing the document. */
nmo_status_t eng_load_scene_ic(nmo_engine_t *engine, eng_ics_t *ics, nmo_object_id_t id,
                               const struct nmo_chunk *chunk);
nmo_status_t eng_load_ic(nmo_engine_t *engine, nmo_object_id_t id, const struct nmo_chunk *chunk);
/* CKReadObjectState of the object's initial value in the current scene. */
void eng_restore_ic(nmo_engine_t *engine, nmo_object_id_t id);
/* CKSaveObjectState into state `handle` (from 1; 0 for a new one); its number, 0 without memory */
uint32_t eng_save_state(nmo_engine_t *engine, nmo_object_id_t id, uint32_t handle);
/* CKReadObjectState of state `handle` onto object `id`; false for no such state */
bool eng_read_state(nmo_engine_t *engine, nmo_object_id_t id, uint32_t handle);
void eng_free_ics(eng_ics_t *ics);
void eng_free_saved_states(nmo_engine_t *engine);

/* kernel/lifecycle/lifecycle.c */
nmo_status_t eng_finish_context_reset(nmo_engine_t *engine);

/* kernel/object/module.c */
/* Count `id` among the dynamic objects (CK_OBJECTCREATION_DYNAMIC) */
void eng_mark_dynamic(nmo_engine_t *engine, nmo_object_id_t id);
void eng_unmark_dynamic(nmo_engine_t *engine, nmo_object_id_t id);
bool eng_is_dynamic(const nmo_engine_t *engine, nmo_object_id_t id);

/* kernel/lifecycle/copy.c */
void eng_default_copy_dependencies(eng_dependencies_t *deps);
void eng_dependencies_from_param(nmo_engine_t *engine, nmo_object_id_t param_id, bool deleting,
                                 eng_dependencies_t *deps);
/* CKContext::DestroyObjects with the objects' dependencies: `deps` NULL for the delete mode's
   defaults (eng_copy_objects: the copy mode's) */
nmo_status_t eng_destroy_objects(nmo_engine_t *engine, const nmo_object_id_t *ids, int32_t count,
                                 const eng_dependencies_t *deps);
bool eng_should_defer_deletion(const nmo_engine_t *engine);
bool eng_is_preparing_deletion(const nmo_engine_t *engine);
void eng_destroy_object_now(nmo_engine_t *engine, nmo_object_id_t id);
nmo_status_t eng_destroy_dynamic_objects(nmo_engine_t *engine);
nmo_status_t eng_finish_deferred_deletions(nmo_engine_t *engine);
void eng_check_after_attribute_deletion(nmo_engine_t *engine);
void eng_free_deferred_deletions(nmo_engine_t *engine);
nmo_status_t eng_copy_objects(nmo_engine_t *engine, const nmo_object_id_t *ids, int32_t count,
                              const eng_dependencies_t *deps, bool activate, bool dynamic,
                              nmo_object_id_t *out_copies);
/* What a copy takes of its original's run time state */
void eng_copy_attributes(nmo_engine_t *engine, nmo_object_id_t from, nmo_object_id_t to,
                          const nmo_object_id_t *originals, const nmo_object_id_t *copies, size_t copy_count);
void eng_copy_group(nmo_engine_t *engine, nmo_object_id_t from, nmo_object_id_t to,
                    const nmo_object_id_t *originals, const nmo_object_id_t *copies, size_t count);

/* kernel/object/scenes.c: members sorted by ID */
int eng_compare_scene_members(const void *a, const void *b);

/* The scene `id` names (0: the level scene); NULL for none (kernel/object/scenes.c) */
const eng_scene_t *eng_find_scene(const nmo_engine_t *engine, nmo_object_id_t id);

#endif /* ENG_KERNEL_LIFECYCLE_SCENE_H */
