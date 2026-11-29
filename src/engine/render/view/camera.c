/**
 * @file camera.c
 * @brief Live camera settings, target attachments and render selection.
 */

#include "../../engine_internal.h"
#include "format/nmo_chunk_api.h"
#include "object/nmo_statesave_ids.h"
#include "object/nmo_class_ids.h"
#include "engine/nmo_engine_camera.h"

#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_targetcamera_schemas.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"

static const nmo_targetcamera_state_t *eng_target_camera(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_entity_index(engine, id) >= 0
        ? eng_object_typed_state(engine, id, CKPGUID_TARGETCAMERA) : NULL;
}

static eng_camera_target_t *eng_camera_target_override(nmo_engine_t *engine, nmo_object_id_t id, bool create)
{
    for (size_t i = 0; i < engine->cameras.camera_targets.count; ++i) {
        eng_camera_target_t *entry = &engine->cameras.camera_targets.data[i];
        if (entry->id == id) return entry;
    }
    eng_camera_target_t *entry = NULL;
    if (!create || !ENG_RUNTIME_PUSH(engine, engine->cameras.camera_targets, entry)) return NULL;
    entry->id = id;
    return entry;
}

nmo_object_id_t eng_camera_target(nmo_engine_t *engine, nmo_object_id_t camera)
{
    const nmo_targetcamera_state_t *source = eng_target_camera(engine, camera);
    if (source == NULL) return 0;
    const eng_camera_target_t *entry = eng_camera_target_override(engine, camera, false);
    nmo_object_id_t target = 0;
    if (entry != NULL) {
        target = entry->target;
    } else if (source->has_target) {
        target = eng_object_ref(engine, camera, &source->target);
    }
    return eng_entity_index(engine, target) >= 0 ? target : 0;
}

bool eng_restore_camera_target(nmo_engine_t *engine, nmo_object_id_t camera, nmo_object_id_t target)
{
    if (eng_target_camera(engine, camera) == NULL) return false;
    eng_camera_target_t *entry = eng_camera_target_override(engine, camera, true);
    if (entry == NULL) return false;
    entry->target = target;
    return true;
}

static void eng_camera_target_flags(nmo_engine_t *engine, nmo_object_id_t target, bool attached)
{
    int32_t index = eng_entity_index(engine, target);
    if (index < 0) return;
    uint32_t *flags = &engine->entities.data[index].entity_flags;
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

static void eng_copy_camera_target(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target,
    const nmo_object_id_t *originals, const nmo_object_id_t *copies, size_t count)
{
    if (eng_target_camera(engine, source) == NULL) return;
    nmo_object_id_t attached = eng_camera_target(engine, source);
    if (attached == 0 && eng_camera_target_override(engine, source, false) == NULL) return;
    /* Copy starts from no attachment; remapping then calls SetTarget again. */
    if (!eng_restore_camera_target(engine, target, 0) || !eng_set_camera_target(engine, target, attached)) return;
    for (size_t i = 0; i < count; ++i) {
        if (originals[i] == attached) {
            eng_set_camera_target(engine, target, copies[i]);
            break;
        }
    }
}

static void camera_forget_object(nmo_engine_t *engine, void *manager_state, nmo_object_id_t id)
{
    (void)manager_state;
    if (eng_entity_index(engine, id) < 0) return;
    for (size_t i = 0; i < engine->entities.count; ++i) {
        nmo_object_id_t camera = engine->entities.data[i].id;
        if (camera != id && eng_camera_target(engine, camera) == id) {
            eng_set_camera_target(engine, camera, 0);
        }
    }
}

static const nmo_camera_state_t *camera_source(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_entity_index(engine, id) >= 0
        ? eng_object_typed_state(engine, id, CKPGUID_CAMERA) : NULL;
}

static eng_camera_state_t *eng_camera_override(nmo_engine_t *engine, nmo_object_id_t id, bool create)
{
    const nmo_camera_state_t *source = NULL;
    if (create) {
        source = camera_source(engine, id);
        if (source == NULL) return NULL;
    }
    for (size_t i = 0; i < engine->cameras.camera_states.count; ++i) {
        eng_camera_state_t *state = &engine->cameras.camera_states.data[i];
        if (state->id == id) return state;
    }
    if (!create) return NULL;
    eng_camera_state_t *state = NULL;
    if (!ENG_RUNTIME_PUSH(engine, engine->cameras.camera_states, state)) return NULL;
    *state = (eng_camera_state_t){id, source->fov, source->orthographic_zoom,
        source->near_plane, source->far_plane, source->projection_type};
    return state;
}

bool eng_camera_projection_type(nmo_engine_t *engine, nmo_object_id_t id, uint32_t *projection)
{
    const nmo_camera_state_t *source = camera_source(engine, id);
    if (source == NULL) return false;
    const eng_camera_state_t *state = eng_camera_override(engine, id, false);
    *projection = state != NULL ? state->projection_type : source->projection_type;
    return true;
}

bool eng_set_camera_projection_type(nmo_engine_t *engine, nmo_object_id_t id, uint32_t projection)
{
    eng_camera_state_t *state = eng_camera_override(engine, id, true);
    if (state == NULL) return false;
    state->projection_type = projection;
    return true;
}

bool eng_camera_fov(nmo_engine_t *engine, nmo_object_id_t id, float *fov)
{
    const nmo_camera_state_t *source = camera_source(engine, id);
    if (source == NULL) return false;
    const eng_camera_state_t *state = eng_camera_override(engine, id, false);
    *fov = state != NULL ? state->fov : source->fov;
    return true;
}

bool eng_set_camera_fov(nmo_engine_t *engine, nmo_object_id_t id, float fov)
{
    eng_camera_state_t *state = eng_camera_override(engine, id, true);
    if (state == NULL) return false;
    state->fov = fov;
    return true;
}

bool eng_camera_orthographic_zoom(nmo_engine_t *engine, nmo_object_id_t id, float *zoom)
{
    const nmo_camera_state_t *source = camera_source(engine, id);
    if (source == NULL) return false;
    const eng_camera_state_t *state = eng_camera_override(engine, id, false);
    *zoom = state != NULL ? state->orthographic_zoom : source->orthographic_zoom;
    return true;
}

bool eng_set_camera_orthographic_zoom(nmo_engine_t *engine, nmo_object_id_t id, float zoom)
{
    eng_camera_state_t *state = eng_camera_override(engine, id, true);
    if (state == NULL) return false;
    state->orthographic_zoom = zoom;
    return true;
}

void eng_copy_camera_state(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target)
{
    const eng_camera_state_t *original = eng_camera_override(engine, source, false);
    if (original == NULL) return;
    /* Creating the target can reallocate the table containing the source. */
    eng_camera_state_t saved = *original;
    eng_camera_state_t *copy = eng_camera_override(engine, target, true);
    if (copy != NULL) {
        *copy = saved;
        copy->id = target;
    }
}

bool eng_camera_planes(nmo_engine_t *engine, nmo_object_id_t id, float *near_plane,
                       float *far_plane)
{
    const nmo_camera_state_t *source = camera_source(engine, id);
    if (source == NULL) return false;
    const eng_camera_state_t *state = eng_camera_override(engine, id, false);
    *near_plane = state != NULL ? state->near_plane : source->near_plane;
    *far_plane = state != NULL ? state->far_plane : source->far_plane;
    return true;
}

void eng_set_camera_planes(nmo_engine_t *engine, nmo_object_id_t id, float near_plane,
                           float far_plane)
{
    eng_camera_state_t *state = eng_camera_override(engine, id, true);
    if (state != NULL) {
        state->near_plane = near_plane;
        state->far_plane = far_plane;
    }
}

bool nmo_engine_is_camera(const nmo_engine_t *engine, nmo_object_id_t camera)
{
    return engine != NULL && eng_object_typed_state(engine, camera, CKPGUID_CAMERA) != NULL;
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

/* The copy state of a camera (its manager's copy_state) */
static void cameras_copy_state(nmo_engine_t *engine, void *manager_state, nmo_object_id_t original, nmo_object_id_t copy,
                            const eng_copy_t *set)
{
    (void)manager_state;
    (void)set;
    eng_copy_camera_state(engine, original, copy);
}

/* Target setters update entity flags, so the copies' targets are set once every copied
   entity's state is in place */
static void cameras_post_copy(nmo_engine_t *engine, void *manager_state, const eng_copy_t *set)
{
    (void)manager_state;
    for (size_t i = 0; i < set->count; i++) {
        eng_copy_camera_target(engine, set->originals[i], set->copies[i], set->originals, set->copies, set->count);
    }
}

static void free_cameras(nmo_engine_t *engine, void *manager_state)
{
    (void)manager_state;
    eng_storage_free(engine->region_storage, engine->cameras.camera_states.data);
    eng_storage_free(engine->region_storage, engine->cameras.camera_targets.data);
}

const eng_manager_desc_t eng_cameras_desc = {
    .name = "cameras",
    .forget_object = camera_forget_object,
    .copy_state = cameras_copy_state,
    .post_copy = cameras_post_copy,
    .destroy = free_cameras,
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
                        eng_is_child_class(engine, nmo_engine_object_class(engine, id), NMO_CID_TARGETCAMERA);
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
                                        nmo_object_id_t id, nmo_object_t *object)
{
    if (eng_is_child_class(engine, nmo_object_get_class_id(object), NMO_CID_TARGETCAMERA) &&
        (eng_copy_prepare_dependencies(prepare, NMO_CID_TARGETCAMERA) & 1u)) {
        eng_copy_prepare_object(prepare, eng_camera_target(engine, id));
    }
}

/* A destroyed target camera targets nothing */
static void camera_pre_delete(nmo_engine_t *engine, nmo_object_id_t id)
{
    if (eng_entity_index(engine, id) >= 0) eng_set_camera_target(engine, id, 0);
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
};
