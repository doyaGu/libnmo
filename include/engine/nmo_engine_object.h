/** @file nmo_engine_object.h Runtime object creation, copying and state. */

#ifndef NMO_ENGINE_OBJECT_H
#define NMO_ENGINE_OBJECT_H

#include "core/nmo_math.h"
#include "engine/nmo_engine.h"

#define NMO_ENGINE_OBJECT_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_OBJECT_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Test a class ID against a base class in the engine's type registry. */
NMO_API bool nmo_engine_class_is_derived_from(const nmo_engine_t *engine, nmo_class_id_t type,
                                              nmo_class_id_t base);
NMO_API bool nmo_engine_group_add(nmo_engine_t *engine, nmo_object_id_t group, nmo_object_id_t object);
NMO_API bool nmo_engine_group_remove(nmo_engine_t *engine, nmo_object_id_t group, nmo_object_id_t object);
NMO_API void nmo_engine_group_clear(nmo_engine_t *engine, nmo_object_id_t group);
NMO_API void nmo_engine_group_fill_by_class(nmo_engine_t *engine, nmo_object_id_t group, int32_t class_id,
    bool derived, bool in_scene);
/** Search the first count group entries and exclude the reference object. */
NMO_API nmo_object_id_t nmo_engine_group_nearest_except(nmo_engine_t *engine, nmo_object_id_t group,
    int32_t count, nmo_vector_t point, nmo_object_id_t except, float *distance);
/** Apply one CK group operator, taking members from a group or the given attribute. */
NMO_API void nmo_engine_group_combine(nmo_engine_t *engine, nmo_object_id_t group, int32_t op,
    bool by_group, nmo_object_id_t other, int32_t attribute);
NMO_API nmo_status_t nmo_engine_critical_section(nmo_engine_t *engine, nmo_object_id_t section,
    nmo_object_id_t target, bool enter, bool *passed);
/** Create an object in the level. Return 0 on failure. */
NMO_API nmo_object_id_t nmo_engine_object_create(nmo_engine_t *engine, nmo_class_id_t type, const char *name,
                                                 bool dynamic);
/** Find an object's script by its attachment order. Return 0 for a missing slot. */
NMO_API nmo_object_id_t nmo_engine_object_script(const nmo_engine_t *engine, nmo_object_id_t object,
    uint32_t index);
/** Set the live object's name. */
NMO_API nmo_status_t nmo_engine_object_rename(nmo_engine_t *engine, nmo_object_id_t object, const char *name);
/** Load a file's objects into the level with optional scene placement and dynamic tracking. */
NMO_API nmo_status_t nmo_engine_load_objects(nmo_engine_t *engine, const char *name, bool dynamic,
                                             bool add_to_scene, int32_t *file);
/** Check whether an authored 2D or 3D entity has no saved parent. */
NMO_API bool nmo_engine_object_has_root_placement(const nmo_engine_t *engine, nmo_object_id_t object);
/** Copy objects in order using saved dependency options, or defaults when `options` is 0. */
NMO_API nmo_status_t nmo_engine_copy_objects_with_options(nmo_engine_t *engine,
                                                          const nmo_object_id_t *objects, int32_t count,
                                                          nmo_object_id_t options, bool awake, bool dynamic,
                                                          nmo_object_id_t *copies);
/** Destroy an object with its saved dependency options, or defaults when `options` is 0. */
NMO_API nmo_status_t nmo_engine_destroy_object_with_options(nmo_engine_t *engine, nmo_object_id_t object,
                                                            nmo_object_id_t options);
/** Schedule destruction of all dynamic objects at the end of the frame. */
NMO_API void nmo_engine_destroy_dynamic_objects(nmo_engine_t *engine);

/** Save an object's current state, reusing a valid handle. Return 0 on failure. */
NMO_API uint32_t nmo_engine_object_save_state(nmo_engine_t *engine, nmo_object_id_t object, uint32_t handle);
/** Restore an object's state from a handle returned by nmo_engine_object_save_state. */
NMO_API bool nmo_engine_object_read_state(nmo_engine_t *engine, nmo_object_id_t object, uint32_t handle);
/** Read a global state object's active flag. Return false if the object cannot be read. */
NMO_API bool nmo_engine_global_state(nmo_engine_t *engine, nmo_object_id_t object, bool *active);
/** Set a global state object's active flag. Return false if the object cannot be changed. */
NMO_API bool nmo_engine_set_global_state(nmo_engine_t *engine, nmo_object_id_t object, bool active);

NMO_API int32_t nmo_engine_entity_hierarchy_z_order(const nmo_engine_t *engine, nmo_object_id_t entity);
NMO_API int32_t nmo_engine_entity_immediate_child_count(const nmo_engine_t *engine, nmo_object_id_t entity);
NMO_API nmo_object_id_t nmo_engine_entity_immediate_child(const nmo_engine_t *engine, nmo_object_id_t entity, int32_t index);
NMO_API bool nmo_engine_restore_dynamic_condition(nmo_engine_t *engine, nmo_object_id_t object);
NMO_API void nmo_engine_restore_first_child_conditions(nmo_engine_t *engine, nmo_object_id_t entity);

/** Read the current behavior priority, including the authored fallback. */
NMO_API int32_t nmo_engine_object_priority(const nmo_engine_t *engine, nmo_object_id_t id);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_OBJECT_H */
