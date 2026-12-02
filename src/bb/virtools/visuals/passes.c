/** @file passes.c Visuals blocks for render-to-texture passes. */

#include "visuals.h"

static bool power_of_two(int32_t value)
{
    return value > 0 && (value & (value - 1)) == 0;
}

static int texture_render(nmo_engine_block_t *b, bool version_1);

int visuals_texture_render(nmo_engine_block_t *b) { return texture_render(b, false); }

static int bb_texture_render_1(nmo_engine_block_t *b) { return texture_render(b, true); }

/* A version 1 block's callback: the load and its attachment give it a new texture (the one
   the file saved is let go), an edit of its settings another; its deletion or detachment
   destroys it */

int visuals_texture_render_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (nmo_engine_block_version(b) >= 0x00020000u) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t texture = (nmo_object_id_t)bb_output_int(b, 0);
    if (message == NMO_ENGINE_MSG_DELETE || message == NMO_ENGINE_MSG_DETACH) {
        if (texture != 0) {
            nmo_engine_destroy_object(engine, texture);
        }
        return NMO_ENGINE_BR_OK;
    }
    if (message == NMO_ENGINE_MSG_LOAD) {
        nmo_engine_block_set_function(b, bb_texture_render_1);
    }
    if (message == NMO_ENGINE_MSG_LOAD || message == NMO_ENGINE_MSG_ATTACH) {
        texture = 0;
        bb_set_output_int(b, 0, 0);
    } else if (message != NMO_ENGINE_MSG_SETTINGSEDITED) {
        return NMO_ENGINE_BR_OK;
    }
    if (!power_of_two(bb_local_int(b, 1, 64)) || !power_of_two(bb_local_int(b, 2, 64))) {
        return NMO_ENGINE_BR_OK;
    }
    if (texture != 0) {
        nmo_engine_destroy_object(engine, texture);
    }
    bb_set_output_int(b, 0, (int32_t)nmo_engine_object_create(engine, NMO_CID_TEXTURE, "RenderTexture", false));
    return NMO_ENGINE_BR_OK;
}

static int texture_render(nmo_engine_block_t *b, bool version_1)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = version_1 ? (nmo_object_id_t)bb_output_int(b, 0) : nmo_engine_block_target(b);
    if (!nmo_engine_texture_exists(engine, target)) {
        nmo_engine_console_write(engine, "No texture Provided.", true);
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bb_deactivate_input(b, 0);
    if (version_1 && nmo_engine_block_input_count(b) > 1) {
        bb_deactivate_input(b, 1);
    }
    bb_activate_output(b, 0);
    nmo_object_id_t input = nmo_engine_block_get_input_object(b, 0);
    nmo_object_id_t camera = nmo_engine_texture_view_camera(engine, input);
    nmo_engine_texture_view_t request = {.camera = camera};
    float color[4] = {0.5f, 0.5f, 0.5f, 1.0f};
    nmo_engine_block_get_input_value(b, 1, color, sizeof(color));
    request.background_color = visuals_truncated_color(color);
    request.background_texture = nmo_engine_block_get_input_object(b, 2);
    request.render_options = (uint32_t)bb_local_int(b, 3, (int32_t)nmo_engine_texture_view_options(engine));
    request.cube_faces = !version_1;
    request.explicit_camera = input != 0;
    request.face_by_face = request.cube_faces && nmo_engine_texture_cube_map(engine, target) &&
                           bb_local_int(b, 4, 0) != 0;
    return nmo_engine_queue_texture_view(engine, target, &request) ? NMO_ENGINE_BR_OK : NMO_ENGINE_BR_OWNERERROR;
}

int visuals_shadow_caster(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (!visuals_is_entity(b, target) || !nmo_engine_block_prepare_projected_shadow(b, bb_local_int(b, 1, 64))) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        nmo_engine_block_remove_projected_shadow(b);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (nmo_engine_projected_shadow_has_receivers(engine)) {
        nmo_object_id_t light = nmo_engine_block_get_input_object(b, 0);
        if (visuals_is_entity(b, light)) {
            const nmo_engine_projected_shadow_params_t params = {
                .light = light,
                .min_distance = bb_input_float(b, 1, 5.0f),
                .max_distance = bb_input_float(b, 2, 50.0f),
                .soft = bb_input_int(b, 3, 0) != 0,
            };
            nmo_engine_block_update_projected_shadow(b, target, &params);
        }
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int visuals_shadow_caster_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD) {
        nmo_engine_block_prepare_projected_shadow(b, bb_local_int(b, 1, 64));
    } else if (message == NMO_ENGINE_MSG_PAUSE) {
        nmo_engine_block_remove_projected_shadow(b);
    }
    return NMO_ENGINE_BR_OK;
}
