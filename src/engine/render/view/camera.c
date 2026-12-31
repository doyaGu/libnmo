/**
 * @file camera.c
 * @brief Live camera settings, target attachments and render selection.
 */

#include "../../engine_internal.h"
#include "../context/context.h"
#include "format/nmo_chunk_api.h"
#include "object/nmo_statesave_ids.h"
#include "object/nmo_class_ids.h"
#include "engine/sdk/nmo_engine_camera.h"

#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_targetcamera_schemas.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"

#include <stddef.h>

static const nmo_targetcamera_state_t *eng_target_camera(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_entity_index(engine, id) >= 0
        ? nmo_world_get(engine->world, id, NMO_CID_TARGETCAMERA) : NULL;
}

nmo_object_id_t eng_camera_target(nmo_engine_t *engine, nmo_object_id_t camera)
{
    const nmo_targetcamera_state_t *state = eng_target_camera(engine, camera);
    nmo_object_id_t target = state != NULL && state->has_target
        ? nmo_world_ref(engine->world, camera, &state->target) : 0;
    return eng_entity_index(engine, target) >= 0 ? target : 0;
}

bool eng_restore_camera_target(nmo_engine_t *engine, nmo_object_id_t camera, nmo_object_id_t target)
{
    nmo_targetcamera_state_t *state = eng_target_camera(engine, camera) != NULL
        ? eng_world_layer_mut(engine->world, camera, NMO_CID_TARGETCAMERA) : NULL;
    if (state == NULL) return false;
    nmo_ref_t ref = nmo_ref_from_id(0);
    state->has_target = target != 0 && nmo_world_ref_to(engine->world, camera, target, &ref);
    state->target = state->has_target ? ref : nmo_ref_from_id(0);
    return true;
}

static void eng_camera_target_flags(nmo_engine_t *engine, nmo_object_id_t target, bool attached)
{
    int32_t index = eng_entity_index(engine, target);
    if (index < 0) return;
    uint32_t *flags = &eng_entity_at(engine, index)->entity_flags;
    if (attached) {
        *flags = (*flags | CK_3DENTITY_TARGETCAMERA) & ~(uint32_t)CK_3DENTITY_FRAME;
    } else {
        *flags = (*flags & ~(uint32_t)CK_3DENTITY_TARGETCAMERA) | CK_3DENTITY_FRAME;
    }
}

bool eng_set_camera_target(nmo_engine_t *engine, nmo_object_id_t camera, nmo_object_id_t target)
{
    if (eng_target_camera(engine, camera) == NULL) return false;
    if (target == camera) return true; /* SetTarget ignores self attachments. */
    if (target != 0 && eng_entity_index(engine, target) < 0) return false;
    nmo_object_id_t old = eng_camera_target(engine, camera);
    if (!eng_restore_camera_target(engine, camera, target)) return false;
    if (old != target) {
        eng_camera_target_flags(engine, old, false);
        eng_camera_target_flags(engine, target, true);
    }
    return true;
}

/* RCKTargetCamera::Copy sets the original's target on the copy, and RemapDependencies its
   copy's when it has one; each SetTarget moves the target flags */
static void eng_copy_camera_target(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target,
    const eng_copy_t *set)
{
    if (eng_target_camera(engine, source) == NULL) return;
    nmo_object_id_t attached = eng_camera_target(engine, source);
    /* The copy's row holds the original's target without its flags; start from none. */
    if (!eng_restore_camera_target(engine, target, 0) || attached == 0 ||
        !eng_set_camera_target(engine, target, attached)) return;
    nmo_object_id_t remapped = eng_copy_remap(set, attached, true);
    if (remapped != attached) eng_set_camera_target(engine, target, remapped);
}

static void camera_forget_object(nmo_engine_t *engine, void *manager_state, nmo_object_id_t id)
{
    (void)manager_state;
    if (eng_entity_index(engine, id) < 0) return;
    for (size_t i = 0; i < eng_entity_count(engine); ++i) {
        nmo_object_id_t camera = eng_entity_at(engine, i)->id;
        if (camera != id && eng_camera_target(engine, camera) == id) {
            eng_set_camera_target(engine, camera, 0);
        }
    }
}

/* A camera's state is the world's CKCamera layer */
static const nmo_camera_state_t *eng_camera(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_entity_index(engine, id) >= 0
        ? nmo_world_get(engine->world, id, NMO_CID_CAMERA) : NULL;
}

/* The camera's state to change. The sections it would save then hold what is written: CAMERAONLY,
   or in a file's older layout (one section a member) the member's own, `section` */
static nmo_camera_state_t *camera_to_write(nmo_engine_t *engine, nmo_object_id_t id, size_t section)
{
    nmo_camera_state_t *camera = eng_camera(engine, id) != NULL
        ? eng_world_layer_mut(engine->world, id, NMO_CID_CAMERA) : NULL;
    if (camera == NULL) return NULL;
    const bool legacy = camera->has_fov_chunk || camera->has_proj_chunk || camera->has_ortho_chunk ||
                        camera->has_aspect_chunk || camera->has_planes_chunk;
    *(legacy ? (uint8_t *)camera + section : &camera->has_cameraonly_chunk) = 1;
    return camera;
}

bool eng_camera_projection_type(nmo_engine_t *engine, nmo_object_id_t id, uint32_t *projection)
{
    const nmo_camera_state_t *camera = eng_camera(engine, id);
    if (camera == NULL) return false;
    *projection = camera->projection_type;
    return true;
}

bool eng_set_camera_projection_type(nmo_engine_t *engine, nmo_object_id_t id, uint32_t projection)
{
    nmo_camera_state_t *camera = camera_to_write(engine, id, offsetof(nmo_camera_state_t, has_proj_chunk));
    if (camera == NULL) return false;
    camera->projection_type = projection;
    return true;
}

bool eng_camera_fov(nmo_engine_t *engine, nmo_object_id_t id, float *fov)
{
    const nmo_camera_state_t *camera = eng_camera(engine, id);
    if (camera == NULL) return false;
    *fov = camera->fov;
    return true;
}

bool eng_set_camera_fov(nmo_engine_t *engine, nmo_object_id_t id, float fov)
{
    nmo_camera_state_t *camera = camera_to_write(engine, id, offsetof(nmo_camera_state_t, has_fov_chunk));
    if (camera == NULL) return false;
    camera->fov = fov;
    return true;
}

bool eng_camera_orthographic_zoom(nmo_engine_t *engine, nmo_object_id_t id, float *zoom)
{
    const nmo_camera_state_t *camera = eng_camera(engine, id);
    if (camera == NULL) return false;
    *zoom = camera->orthographic_zoom;
    return true;
}

bool eng_set_camera_orthographic_zoom(nmo_engine_t *engine, nmo_object_id_t id, float zoom)
{
    nmo_camera_state_t *camera = camera_to_write(engine, id, offsetof(nmo_camera_state_t, has_ortho_chunk));
    if (camera == NULL) return false;
    camera->orthographic_zoom = zoom;
    return true;
}

bool eng_camera_planes(nmo_engine_t *engine, nmo_object_id_t id, float *near_plane,
                       float *far_plane)
{
    const nmo_camera_state_t *camera = eng_camera(engine, id);
    if (camera == NULL) return false;
    *near_plane = camera->near_plane;
    *far_plane = camera->far_plane;
    return true;
}

void eng_set_camera_planes(nmo_engine_t *engine, nmo_object_id_t id, float near_plane,
                           float far_plane)
{
    nmo_camera_state_t *camera = camera_to_write(engine, id, offsetof(nmo_camera_state_t, has_planes_chunk));
    if (camera != NULL) {
        camera->near_plane = near_plane;
        camera->far_plane = far_plane;
    }
}

bool nmo_engine_is_camera(const nmo_engine_t *engine, nmo_object_id_t camera)
{
    return engine != NULL && nmo_world_get(engine->world, camera, NMO_CID_CAMERA) != NULL;
}

bool nmo_engine_is_target_camera(const nmo_engine_t *engine, nmo_object_id_t camera)
{
    return engine != NULL && eng_target_camera(engine, camera) != NULL;
}

nmo_object_id_t nmo_engine_render_camera(const nmo_engine_t *engine)
{
    if (engine == NULL) return 0;
    nmo_object_id_t camera = eng_render_camera(engine);
    return eng_entity_index(engine, camera) >= 0 && nmo_engine_is_camera(engine, camera) ? camera : 0;
}

bool nmo_engine_render_has_camera_attachment(const nmo_engine_t *engine)
{
    return engine != NULL && eng_render_camera(engine) != 0;
}

bool nmo_engine_entity_position_in_camera_space(nmo_engine_t *engine, nmo_object_id_t entity,
    nmo_vector_t *position)
{
    const int32_t index = engine != NULL ? eng_entity_index(engine, entity) : -1;
    if (index < 0 || position == NULL) return false;
    *position = eng_entity_position(engine, index, eng_entity_index(engine, eng_render_camera(engine)));
    return true;
}

bool nmo_engine_render_attach_camera(nmo_engine_t *engine, nmo_object_id_t camera)
{
    if (engine == NULL || (camera != 0 && !nmo_engine_is_camera(engine, camera))) return false;
    eng_render_attach_camera(engine, camera);
    return true;
}

nmo_object_id_t nmo_engine_camera_target(nmo_engine_t *engine, nmo_object_id_t camera)
{
    return engine != NULL ? eng_camera_target(engine, camera) : 0;
}

bool nmo_engine_camera_set_target(nmo_engine_t *engine, nmo_object_id_t camera, nmo_object_id_t target)
{
    return engine != NULL && eng_set_camera_target(engine, camera, target);
}

bool nmo_engine_camera_fov(nmo_engine_t *engine, nmo_object_id_t camera, float *fov)
{
    return engine != NULL && fov != NULL && eng_camera_fov(engine, camera, fov);
}

bool nmo_engine_camera_set_fov(nmo_engine_t *engine, nmo_object_id_t camera, float fov)
{
    return engine != NULL && eng_set_camera_fov(engine, camera, fov);
}

bool nmo_engine_camera_set_orthographic_zoom(nmo_engine_t *engine, nmo_object_id_t camera, float zoom)
{
    return engine != NULL && eng_set_camera_orthographic_zoom(engine, camera, zoom);
}

bool nmo_engine_camera_set_projection(nmo_engine_t *engine, nmo_object_id_t camera, uint32_t projection)
{
    return engine != NULL && eng_set_camera_projection_type(engine, camera, projection);
}

void nmo_engine_camera_set_clipping(nmo_engine_t *engine, nmo_object_id_t camera,
    float near_plane, float far_plane)
{
    if (engine != NULL) eng_set_camera_planes(engine, camera, near_plane, far_plane);
}

/* A copy's projection and planes are the original's (the world copied its row). Target setters
   update entity flags, so the copies' targets are set once every copied entity's state is in
   place */
static void cameras_post_copy(nmo_engine_t *engine, void *manager_state, const eng_copy_t *set)
{
    (void)manager_state;
    for (size_t i = 0; i < set->count; i++) {
        eng_copy_camera_target(engine, set->originals[i], set->copies[i], set);
    }
}

static const eng_engine_hooks_t cameras_engine_hooks = {
    .order = ENG_STAGE_CAMERA,
    .forget_object = camera_forget_object,
    .post_copy = cameras_post_copy,
};

const eng_manager_desc_t eng_cameras_desc = {
    .name = "cameras",
    .slot = ENG_MANAGER_SLOT_CAMERAS,
    .engine_hooks = &cameras_engine_hooks,
};

/* A camera's members in a saved object state, and a target camera's target */
typedef struct camera_saved {
    bool has_target;
    nmo_object_id_t target;
    bool has_projection_type;
    uint32_t projection_type;
    bool has_orthographic_zoom;
    float orthographic_zoom;
    bool has_fov;
    float fov;
    bool has_planes; /* the front and back planes */
    float near_plane, far_plane;
} camera_saved_t;

static nmo_status_t camera_capture(nmo_engine_t *engine, nmo_object_id_t id, void *data)
{
    camera_saved_t *saved = data;
    float world[16];
    saved->has_target = nmo_engine_entity_world_matrix(engine, id, world) &&
                        eng_is_child_class(engine, nmo_world_class(engine->world, id), NMO_CID_TARGETCAMERA);
    if (saved->has_target) saved->target = eng_camera_target(engine, id);
    saved->has_projection_type = eng_camera_projection_type(engine, id, &saved->projection_type);
    saved->has_orthographic_zoom = eng_camera_orthographic_zoom(engine, id, &saved->orthographic_zoom);
    saved->has_fov = eng_camera_fov(engine, id, &saved->fov);
    saved->has_planes = eng_camera_planes(engine, id, &saved->near_plane, &saved->far_plane);
    return NMO_OK;
}

static nmo_status_t camera_read(nmo_engine_t *engine, const eng_state_source_t *source, void *data)
{
    camera_saved_t *saved = data;
    const nmo_targetcamera_state_t *target_camera =
        eng_state_source_ancestor(engine, source, CKPGUID_TARGETCAMERA);
    if (target_camera != NULL &&
        nmo_chunk_seek_identifier(source->chunk, CK_STATESAVE_TCAMERATARGET) == NMO_OK) {
        saved->has_target = true;
        saved->target = eng_state_source_ref(source, &target_camera->target);
    }
    const nmo_camera_state_t *camera = eng_state_source_ancestor(engine, source, CKPGUID_CAMERA);
    if (camera != NULL) {
        saved->has_projection_type = camera->has_cameraonly_chunk || camera->has_proj_chunk;
        saved->projection_type = camera->projection_type;
        saved->has_orthographic_zoom = camera->has_cameraonly_chunk || camera->has_ortho_chunk;
        saved->orthographic_zoom = camera->orthographic_zoom;
        saved->has_fov = camera->has_cameraonly_chunk || camera->has_fov_chunk;
        saved->fov = camera->fov;
        saved->has_planes = camera->has_cameraonly_chunk || camera->has_planes_chunk;
        saved->near_plane = camera->near_plane;
        saved->far_plane = camera->far_plane;
    }
    return NMO_OK;
}

static void camera_apply(nmo_engine_t *engine, nmo_object_id_t id, const void *data)
{
    const camera_saved_t *saved = data;
    if (saved->has_target) eng_restore_camera_target(engine, id, saved->target);
    if (saved->has_projection_type) eng_set_camera_projection_type(engine, id, saved->projection_type);
    if (saved->has_orthographic_zoom) eng_set_camera_orthographic_zoom(engine, id, saved->orthographic_zoom);
    if (saved->has_fov) eng_set_camera_fov(engine, id, saved->fov);
    if (saved->has_planes) eng_set_camera_planes(engine, id, saved->near_plane, saved->far_plane);
}

/* RCKTargetCamera::PrepareDependencies: its target */
static void camera_prepare_dependencies(nmo_engine_t *engine, eng_copy_prepare_t *prepare,
                                        nmo_object_id_t id, nmo_class_id_t class_id)
{
    if (eng_is_child_class(engine, class_id, NMO_CID_TARGETCAMERA) &&
        (eng_copy_prepare_dependencies(prepare, NMO_CID_TARGETCAMERA) & 1u)) {
        eng_copy_prepare_object(prepare, eng_camera_target(engine, id));
    }
}

/* A destroyed target camera targets nothing */
static void camera_pre_delete(nmo_engine_t *engine, nmo_object_id_t id)
{
    if (eng_entity_index(engine, id) >= 0) eng_set_camera_target(engine, id, 0);
}

static nmo_status_t camera_export_ic(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const void *data,
    void *dst_state,
    uint32_t *io_save_flags,
    const eng_export_context_t *ctx)
{
    const camera_saved_t *saved = (const camera_saved_t *)data;
    nmo_camera_state_t *cam = (nmo_camera_state_t *)dst_state;
    const nmo_camera_state_t *live = eng_camera(engine, id);
    if (live != NULL) {
        cam->projection_type = live->projection_type;
        cam->fov = live->fov;
        cam->orthographic_zoom = live->orthographic_zoom;
        cam->aspect_width = live->aspect_width;
        cam->aspect_height = live->aspect_height;
        cam->near_plane = live->near_plane;
        cam->far_plane = live->far_plane;
    }
    if (saved->has_projection_type) {
        cam->projection_type = saved->projection_type;
    }
    if (saved->has_orthographic_zoom) {
        cam->orthographic_zoom = saved->orthographic_zoom;
    }
    if (saved->has_fov) {
        cam->fov = saved->fov;
    }
    if (saved->has_planes) {
        cam->near_plane = saved->near_plane;
        cam->far_plane = saved->far_plane;
    }
    if (saved->has_projection_type || saved->has_orthographic_zoom ||
        saved->has_fov || saved->has_planes) {
        cam->has_cameraonly_chunk = 1u;
        *io_save_flags |= CK_STATESAVE_CAMERAONLY;
    }
    if (saved->has_target &&
        eng_is_child_class(engine, class_id, NMO_CID_TARGETCAMERA)) {
        nmo_targetcamera_state_t *tcam = (nmo_targetcamera_state_t *)dst_state;
        nmo_object_id_t mapped = saved->target != 0u
            ? ctx->map_id(ctx->user, saved->target)
            : NMO_OBJECT_ID_NONE;
        tcam->target = nmo_ref_from_id(mapped);
        tcam->has_target = 1u;
        *io_save_flags |= CK_STATESAVE_TCAMERAONLY;
    }
    return NMO_OK;
}

static void camera_export_dependencies(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const eng_export_dep_collector_t *deps)
{
    if (!eng_is_child_class(engine, class_id, NMO_CID_TARGETCAMERA) ||
        (deps->class_mask(deps->user, NMO_CID_TARGETCAMERA) & 1u) == 0u) {
        return;
    }
    const nmo_targetcamera_state_t *state = eng_target_camera(engine, id);
    if (state != NULL && state->has_target) {
        nmo_object_id_t target = nmo_world_ref(engine->world, id, &state->target);
        if (eng_entity_index(engine, target) >= 0) {
            deps->add_id(deps->user, target);
        }
    }
}

const eng_object_kind_t eng_camera_kind = {
    .name = "camera",
    .class_id = NMO_CID_CAMERA,
    .saved_size = sizeof(camera_saved_t),
    .capture = camera_capture,
    .read = camera_read,
    .apply = camera_apply,
    .prepare_dependencies = camera_prepare_dependencies,
    .pre_delete = camera_pre_delete,
    .export_ic = camera_export_ic,
    .export_dependencies = camera_export_dependencies,
};
