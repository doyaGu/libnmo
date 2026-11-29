/**
 * @file render/view/view.h
 * @brief The view module (view/): cameras' live projection members and target
 *        attachments, whose writes do not modify the document, the viewpoint,
 *        projection and visibility tests, and billboards.
 */

#ifndef ENG_RENDER_VIEW_VIEW_H
#define ENG_RENDER_VIEW_VIEW_H

#include "../context/context.h"

typedef struct eng_camera_target {
    nmo_object_id_t id, target;
} eng_camera_target_t;
/* A camera's runtime projection members, initialized from the file on first write. */
typedef struct eng_camera_state {
    nmo_object_id_t id;
    float fov, orthographic_zoom, near_plane, far_plane;
    uint32_t projection_type;
} eng_camera_state_t;

/* The view module's state (the engine's cameras): cameras' live members and target attachments */
typedef struct eng_cameras {
    ENG_VEC(eng_camera_state_t) camera_states;
    ENG_VEC(eng_camera_target_t) camera_targets;
} eng_cameras_t;

/* CKTargetCamera's live attachment; writes do not modify the document. */
nmo_object_id_t eng_camera_target(nmo_engine_t *engine, nmo_object_id_t camera);
bool eng_set_camera_target(nmo_engine_t *engine, nmo_object_id_t camera, nmo_object_id_t target);
/* RCKTargetCamera::Load stores the reference directly, leaving target flags alone. */
bool eng_restore_camera_target(nmo_engine_t *engine, nmo_object_id_t camera, nmo_object_id_t target);
/* Camera projection members now; reads fall back to the file without allocating. */
bool eng_camera_projection_type(nmo_engine_t *engine, nmo_object_id_t id, uint32_t *projection);
bool eng_set_camera_projection_type(nmo_engine_t *engine, nmo_object_id_t id, uint32_t projection);
bool eng_camera_fov(nmo_engine_t *engine, nmo_object_id_t id, float *fov);
bool eng_set_camera_fov(nmo_engine_t *engine, nmo_object_id_t id, float fov);
bool eng_camera_orthographic_zoom(nmo_engine_t *engine, nmo_object_id_t id, float *zoom);
bool eng_set_camera_orthographic_zoom(nmo_engine_t *engine, nmo_object_id_t id, float zoom);
void eng_copy_camera_state(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target);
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
/* Billboard's raw local axes mapped to the current view's unit axes. */
void eng_entity_billboard_matrix(nmo_engine_t *engine, int32_t entity,
    const eng_vector_t *normal, const eng_vector_t *up, eng_matrix_t *out);

/* The module's manager, which src/engine/modules.c adds to every engine */
extern const eng_manager_desc_t eng_cameras_desc;

/* The module's object kind, which src/engine/modules.c adds to every engine */
extern const eng_object_kind_t eng_camera_kind;

#endif /* ENG_RENDER_VIEW_VIEW_H */
