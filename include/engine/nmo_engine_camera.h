/** @file nmo_engine_camera.h Live camera settings and render attachments. */

#ifndef NMO_ENGINE_CAMERA_H
#define NMO_ENGINE_CAMERA_H

#include "core/nmo_math.h"
#include "engine/nmo_engine.h"

#define NMO_ENGINE_CAMERA_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_CAMERA_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Check whether the object has camera state. */
NMO_API bool nmo_engine_is_camera(const nmo_engine_t *engine, nmo_object_id_t camera);
/** Check whether the object is a live target camera, even without a target attached. */
NMO_API bool nmo_engine_is_target_camera(const nmo_engine_t *engine, nmo_object_id_t camera);
/** Return the live camera attached to the render context, or 0 when absent. */
NMO_API nmo_object_id_t nmo_engine_render_camera(const nmo_engine_t *engine);
/** Check whether the context has a camera attachment, without resolving the object. */
NMO_API bool nmo_engine_render_has_camera_attachment(const nmo_engine_t *engine);
/** Read an entity's position relative to the attached entity, or in world space when absent. */
NMO_API bool nmo_engine_entity_position_in_camera_space(nmo_engine_t *engine, nmo_object_id_t entity,
    nmo_vector_t *position);
/** Attach a camera to the render context. Pass 0 to detach the current camera. */
NMO_API bool nmo_engine_render_attach_camera(nmo_engine_t *engine, nmo_object_id_t camera);

/** Return a target camera's live target, or 0 when absent. */
NMO_API nmo_object_id_t nmo_engine_camera_target(nmo_engine_t *engine, nmo_object_id_t camera);
/** Change the target and its entity flags. Pass 0 to detach it. Self attachments are ignored. */
NMO_API bool nmo_engine_camera_set_target(nmo_engine_t *engine, nmo_object_id_t camera,
    nmo_object_id_t target);

/** Read the camera's field of view in radians. */
NMO_API bool nmo_engine_camera_fov(nmo_engine_t *engine, nmo_object_id_t camera, float *fov);
/** Store the field of view in radians verbatim. */
NMO_API bool nmo_engine_camera_set_fov(nmo_engine_t *engine, nmo_object_id_t camera, float fov);
/** Store the orthographic zoom factor. */
NMO_API bool nmo_engine_camera_set_orthographic_zoom(nmo_engine_t *engine, nmo_object_id_t camera,
    float zoom);
/** Store the projection word. Its low bit selects perspective projection. */
NMO_API bool nmo_engine_camera_set_projection(nmo_engine_t *engine, nmo_object_id_t camera,
    uint32_t projection);
/** Store the front and back clipping distances. */
NMO_API void nmo_engine_camera_set_clipping(nmo_engine_t *engine, nmo_object_id_t camera,
    float near_plane, float far_plane);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_CAMERA_H */
