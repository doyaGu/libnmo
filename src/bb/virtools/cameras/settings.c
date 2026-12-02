/**
 * @file settings.c
 * @brief Camera selection, lens settings and target controls from Cameras.dll.
 */

#include "../../block_util.h"
#include "cameras.h"

#include "engine/sdk/nmo_engine_camera.h"
#include "object/nmo_class_ids.h"

#include <math.h>

static bool live_camera(nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_engine_entity_handle_t entity;
    return nmo_engine_entity_handle(engine, id, &entity) && nmo_engine_is_camera(engine, id);
}

static void finish_camera_change(nmo_engine_block_t *block, nmo_object_id_t camera)
{
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, camera, 0);
}

static int bb_set_as_active_camera(nmo_engine_block_t *block)
{
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t camera = nmo_engine_block_target(block);
    if (!nmo_engine_is_camera(engine, camera)) return NMO_ENGINE_BR_OWNERERROR;

    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    nmo_engine_render_attach_camera(engine, camera);
    nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, camera, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_set_clipping_planes(nmo_engine_block_t *block)
{
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t camera = nmo_engine_block_target(block);
    if (!nmo_engine_is_camera(engine, camera)) return NMO_ENGINE_BR_OWNERERROR;

    nmo_engine_camera_set_clipping(engine, camera,
        bb_input_float(block, 0, 0.1f), bb_input_float(block, 1, 200.0f));
    finish_camera_change(block, camera);
    return NMO_ENGINE_BR_OK;
}

static int bb_set_fov(nmo_engine_block_t *block)
{
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t camera = nmo_engine_block_target(block);
    if (!live_camera(engine, camera)) return NMO_ENGINE_BR_OWNERERROR;

    float radians = bb_input_float(block, 0, 50.0f * 3.14159265358979323846f / 180);
    if (!nmo_engine_camera_set_fov(engine, camera, radians)) return NMO_ENGINE_BR_GENERICERROR;
    finish_camera_change(block, camera);
    return NMO_ENGINE_BR_OK;
}

static int bb_set_zoom(nmo_engine_block_t *block)
{
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t camera = nmo_engine_block_target(block);
    if (!live_camera(engine, camera)) return NMO_ENGINE_BR_OWNERERROR;

    /* Convert focal length to horizontal FOV using a 36 mm frame. */
    float focal_length = bb_input_float(block, 0, 50.0f);
    if (focal_length <= 0.0f) return NMO_ENGINE_BR_PARAMETERERROR;
    if (!nmo_engine_camera_set_fov(engine, camera, 2.0f * atanf(18.0f / focal_length))) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    finish_camera_change(block, camera);
    return NMO_ENGINE_BR_OK;
}

static int bb_orthographic_zoom(nmo_engine_block_t *block)
{
    /* Advance IO even when target validation fails. */
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t camera = nmo_engine_block_target(block);
    if (!live_camera(engine, camera)) return NMO_ENGINE_BR_OWNERERROR;

    float zoom = bb_input_float(block, 0, 1.0f);
    if (nmo_engine_block_version(block) < 0x00020000u) zoom *= 0.01f;
    if (!nmo_engine_camera_set_orthographic_zoom(engine, camera, zoom)) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, camera, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_set_projection(nmo_engine_block_t *block)
{
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t camera = nmo_engine_block_target(block);
    if (!live_camera(engine, camera)) return NMO_ENGINE_BR_OWNERERROR;

    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    uint32_t projection = (uint32_t)bb_input_int(block, 0, 1);
    if (!nmo_engine_camera_set_projection(engine, camera, projection)) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, camera, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_get_current_camera(nmo_engine_block_t *block)
{
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    nmo_object_id_t camera = nmo_engine_render_camera(nmo_engine_block_engine(block));
    nmo_engine_block_set_output_value(block, 0, &camera, sizeof(camera));
    return NMO_ENGINE_BR_OK;
}

static int bb_dolly(nmo_engine_block_t *block)
{
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t camera = nmo_engine_block_target(block);
    if (!nmo_engine_is_target_camera(engine, camera)) return NMO_ENGINE_BR_OWNERERROR;

    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    const float move[3] = {0.0f, 0.0f, bb_input_float(block, 0, 1.0f)};
    nmo_engine_block_translate_entity(block, camera, camera, move, bb_keep_children(block, 1));
    return NMO_ENGINE_BR_OK;
}

static int bb_set_camera_target(nmo_engine_block_t *block)
{
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t camera = nmo_engine_block_target(block);
    if (!nmo_engine_is_target_camera(engine, camera)) return NMO_ENGINE_BR_OWNERERROR;

    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    nmo_object_id_t target = nmo_engine_block_get_input_object(block, 0);
    nmo_engine_entity_handle_t handle;
    bool live = nmo_engine_entity_handle(engine, target, &handle);
    if (nmo_engine_block_version(block) == 0x00010000u) {
        if (!live) return NMO_ENGINE_BR_PARAMETERERROR;
        nmo_object_id_t previous = nmo_engine_camera_target(engine, camera);
        if (previous != 0) {
            /* The legacy block moves an attached target in place. */
            float position[3];
            nmo_engine_block_entity_position(block, target, 0, position);
            nmo_engine_block_set_entity_position(block, previous, 0, position, false);
            return NMO_ENGINE_BR_OK;
        }
    } else if (!live || nmo_engine_object_class(engine, target) != NMO_CID_3DENTITY) {
        /* The modern block accepts the exact 3D Entity class. */
        target = 0;
    }
    return nmo_engine_camera_set_target(engine, camera, target)
        ? NMO_ENGINE_BR_OK : NMO_ENGINE_BR_GENERICERROR;
}

static const nmo_engine_block_desc_t settings_blocks[] = {
    {NMO_GUID_INIT(0x74123741, 0x4563ffff), "Set Camera Target", bb_set_camera_target, NULL, NULL},
    {NMO_GUID_INIT(0xb98b83bb, 0x87787878), "Dolly", bb_dolly, NULL, NULL},
    {NMO_GUID_INIT(0x368f22b1, 0x222957e4), "Get Current Camera", bb_get_current_camera, NULL, NULL},
    {NMO_GUID_INIT(0xe444e666, 0x4eee6eee), "Set Projection", bb_set_projection, NULL, NULL},
    {NMO_GUID_INIT(0x0a125555, 0x0eee5488), "Orthographic Zoom", bb_orthographic_zoom, NULL, NULL},
    {NMO_GUID_INIT(0x40540a0d, 0x000aaaaa), "Set Zoom", bb_set_zoom, NULL, NULL},
    {NMO_GUID_INIT(0xaaaacccc, 0xaaaacccc), "Set FOV", bb_set_fov, NULL, NULL},
    {NMO_GUID_INIT(0x652316a2, 0x01aa09a9), "Set Clipping Planes", bb_set_clipping_planes, NULL, NULL},
    {NMO_GUID_INIT(0x368f0ab1, 0x2d8957e4), "Set As Active Camera", bb_set_as_active_camera, NULL, NULL},
};

nmo_status_t bb_virtools_register_camera_settings(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, settings_blocks, sizeof(settings_blocks) / sizeof(settings_blocks[0]));
}
