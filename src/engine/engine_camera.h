/**
 * @file engine_camera.h
 * @brief Cameras' live projection members and target attachments; writes do
 *        not modify the document (view/camera.c).
 */

#ifndef NMO_ENGINE_CAMERA_H
#define NMO_ENGINE_CAMERA_H

#include "engine_render.h"

/* CKTargetCamera's live attachment; writes do not modify the document. */
nmo_object_id_t eng_camera_target(nmo_engine_t *engine, nmo_object_id_t camera);
bool eng_set_camera_target(nmo_engine_t *engine, nmo_object_id_t camera, nmo_object_id_t target);
/* RCKTargetCamera::Load stores the reference directly, leaving target flags alone. */
bool eng_restore_camera_target(nmo_engine_t *engine, nmo_object_id_t camera, nmo_object_id_t target);
void eng_camera_forget_object(nmo_engine_t *engine, nmo_object_id_t id);
void eng_copy_camera_target(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target,
    const nmo_object_id_t *originals, const nmo_object_id_t *copies, size_t count);
/* Camera projection members now; reads fall back to the file without allocating. */
bool eng_camera_projection_type(nmo_engine_t *engine, nmo_object_id_t id, uint32_t *projection);
bool eng_set_camera_projection_type(nmo_engine_t *engine, nmo_object_id_t id, uint32_t projection);
bool eng_camera_fov(nmo_engine_t *engine, nmo_object_id_t id, float *fov);
bool eng_set_camera_fov(nmo_engine_t *engine, nmo_object_id_t id, float fov);
bool eng_camera_orthographic_zoom(nmo_engine_t *engine, nmo_object_id_t id, float *zoom);
bool eng_set_camera_orthographic_zoom(nmo_engine_t *engine, nmo_object_id_t id, float zoom);
void eng_copy_camera_state(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target);
struct eng_copy;
/* The copy state of a camera (subsystem copy_state) */
void eng_cameras_copy_state(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy,
                            const struct eng_copy *set);
/* A camera's front and back planes now (Set Clipping Planes', else the file's); false for none */
bool eng_camera_planes(nmo_engine_t *engine, nmo_object_id_t id, float *near_plane,
                       float *far_plane);
void eng_set_camera_planes(nmo_engine_t *engine, nmo_object_id_t id, float near_plane,
                           float far_plane);

#endif /* NMO_ENGINE_CAMERA_H */
