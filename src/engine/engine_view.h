/**
 * @file engine_view.h
 * @brief The view module (view/): cameras' live projection members and target
 *        attachments, whose writes do not modify the document, the viewpoint,
 *        projection and visibility tests, and billboards.
 */

#ifndef ENG_VIEW_H
#define ENG_VIEW_H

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
/* The copy state of a camera (subsystem copy_state) */
void eng_cameras_copy_state(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy,
                            const eng_copy_t *set);
/* A camera's front and back planes now (Set Clipping Planes', else the file's); false for none */
bool eng_camera_planes(nmo_engine_t *engine, nmo_object_id_t id, float *near_plane,
                       float *far_plane);
void eng_set_camera_planes(nmo_engine_t *engine, nmo_object_id_t id, float near_plane,
                           float far_plane);

/* The attached camera's world matrix, or the render context's default eye. */
void eng_render_viewpoint(nmo_engine_t *engine, nmo_matrix_t *out);
/* CKRenderContext::Transform of a world point into render context pixels. */
void eng_render_project(nmo_engine_t *engine, const nmo_vector_t *world, nmo_vector_t *screen);
/* The selected camera's inverse-world times projection, and its near-plane origin. */
bool eng_camera_view_projection(nmo_engine_t *engine, nmo_object_id_t camera,
    nmo_matrix_t *out, nmo_vector_t *near_origin);
/* CKRasterizerContext::ComputeBoxVisibility through VxTransformBox2D: 0 when all of the box is
   out of one plane (or it is not a box), 2 when no corner is out of any, else 1; when not 0, its
   normalized screen bounds in `out` (may be NULL). */
int eng_box_visibility(const nmo_matrix_t *matrix, const nmo_vector_t *min,
    const nmo_vector_t *max, nmo_rect_t *out);
/* The same for up to eight points (a box's corners, a sprite's quad) */
int eng_points_visibility(const nmo_matrix_t *matrix, const double (*points)[3], int count, nmo_rect_t *out);
/* VxTransformBox2D: normalized screen bounds, including native near-plane expansion. */
bool eng_project_box(const nmo_matrix_t *matrix, const nmo_vector_t *min,
    const nmo_vector_t *max, nmo_rect_t *out);
/* Billboard's raw local axes mapped to the current view's unit axes. */
void eng_entity_billboard_matrix(nmo_engine_t *engine, int32_t entity,
    const eng_vector_t *normal, const eng_vector_t *up, eng_matrix_t *out);

#endif /* ENG_VIEW_H */
