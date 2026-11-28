/** @file nmo_engine_scene.h Scene membership, transitions and initial conditions. */

#ifndef NMO_PUBLIC_ENGINE_SCENE_H
#define NMO_PUBLIC_ENGINE_SCENE_H

#include "engine/nmo_engine.h"

#define NMO_ENGINE_SCENE_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_SCENE_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Return the ID of the current scene. */
NMO_API nmo_object_id_t nmo_engine_current_scene(const nmo_engine_t *engine);
/** Resolve a scene ID, with 0 selecting the current scene. */
NMO_API bool nmo_engine_scene_exists(const nmo_engine_t *engine, nmo_object_id_t scene);
/** Add or remove an object and its scripts in the specified scene, with 0 selecting the current scene.
 * When adding, `copy_activity` copies the current scene's activity flags. */
NMO_API void nmo_engine_scene_set_membership(nmo_engine_t *engine, nmo_object_id_t scene,
                                             nmo_object_id_t object, bool add, bool copy_activity);
/** Set an existing descriptor's startup activity (CK_SCENEOBJECTACTIVITY). */
NMO_API void nmo_engine_scene_set_start_activity(nmo_engine_t *engine, nmo_object_id_t scene,
                                                 nmo_object_id_t object, int32_t activity);
/** Queue a scene change. For this operation 0 selects the level scene. */
NMO_API void nmo_engine_request_scene(nmo_engine_t *engine, nmo_object_id_t scene, int32_t activity,
                                      int32_t reset);

/** Save the current initial condition of an object in the active scene. */
NMO_API void nmo_engine_save_initial_condition(nmo_engine_t *engine, nmo_object_id_t object);
/** Restore the initial condition of an object in the active scene. */
NMO_API void nmo_engine_restore_initial_condition(nmo_engine_t *engine, nmo_object_id_t object);
/** Save or restore each descendant's initial condition in depth-first order. */
NMO_API void nmo_engine_apply_descendant_initial_conditions(nmo_engine_t *engine, nmo_object_id_t root,
                                                            bool save);

/** Include a newly created object in the level scene. */
NMO_API void nmo_engine_scene_add_created_object(nmo_engine_t *engine, nmo_object_id_t id);

#ifdef __cplusplus
}
#endif

#endif /* NMO_PUBLIC_ENGINE_SCENE_H */
