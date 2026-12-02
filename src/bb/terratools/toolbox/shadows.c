/** @file shadows.c TT Toolbox shadows blocks. */

#include "blocks.h"
#include "engine/sdk/nmo_engine_scene_effects.h"

enum {
    SHADOW_PLANE_CORNERS = 0,
    SHADOW_MAP_DATA = 0,
    LENS_EACH_FRAME = 1,
    STENCIL_SPRITE = 1,
    STENCIL_MATERIAL = 2,
    STENCIL_LIGHT_MATRIX = 3,
    STENCIL_CASTER_COUNT = 4,
};

static nmo_engine_shadow_plane_params_t read_shadow_plane_params(nmo_engine_block_t *b)
{
    return (nmo_engine_shadow_plane_params_t){
        .texture = nmo_engine_block_get_input_object(b, 1),
        .source_blend = bb_input_int(b, 3, VXBLEND_ZERO),
        .dest_blend = bb_input_int(b, 4, VXBLEND_SRCCOLOR),
    };
}

int tt_toolbox_shadow_plane(nmo_engine_block_t *b)
{
    nmo_object_id_t target = toolbox_target_entity(b);
    if (target == 0) return NMO_ENGINE_BR_OWNERERROR;
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        nmo_engine_block_show_shadow_plane(b, target, false, NULL);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        const float zero[12] = {0};
        nmo_engine_block_set_local_value(b, SHADOW_PLANE_CORNERS, zero, sizeof(zero));
    }
    nmo_engine_block_show_shadow_plane(b, target, true, read_shadow_plane_params);
    nmo_object_id_t light = toolbox_input_entity(b, 0);
    if (light == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR; /* the DLL calls through a missing light */
    }
    float size[2] = {0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, 2, size, sizeof(size));
    size_t local_size = 0;
    if (nmo_engine_block_local_data(b, SHADOW_PLANE_CORNERS, &local_size, NULL) != NULL &&
        local_size >= 12u * sizeof(float)) {
        float corners[12] = {0};
        nmo_engine_block_get_local_value(b, SHADOW_PLANE_CORNERS, corners, sizeof(corners));
        if (nmo_engine_project_shadow_plane(nmo_engine_block_engine(b), target, light, size, corners)) {
            nmo_engine_block_set_local_value(b, SHADOW_PLANE_CORNERS, corners, sizeof(corners));
        }
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int tt_toolbox_shadow_mapping(nmo_engine_block_t *b)
{
    nmo_object_id_t target = toolbox_target_entity(b);
    if (target == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_engine_shadow_mapping_state_t state = {0};
    nmo_engine_block_get_local_value(b, SHADOW_MAP_DATA, &state, sizeof(state));
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, nmo_engine_block_output_count(b) >= 2 ? 1 : 0);
        nmo_engine_remove_shadow_mapping(engine, &state);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_engine_shadow_mapping_params_t params = {
        .texture = nmo_engine_block_get_input_object(b, 1),
        .source_blend = bb_input_int(b, 3, VXBLEND_ZERO),
        .dest_blend = bb_input_int(b, 4, VXBLEND_SRCCOLOR),
        .light = toolbox_input_entity(b, 0),
    };
    if (params.light != 0) {
        nmo_engine_block_get_input_value(b, 2, params.size, sizeof(params.size));
    }
    nmo_engine_update_shadow_mapping(engine, target, &params, &state);
    nmo_engine_block_set_local_value(b, SHADOW_MAP_DATA, &state, sizeof(state));
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int tt_toolbox_shadow_mapping_callback(nmo_engine_block_t *b, uint32_t message)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (message == NMO_ENGINE_MSG_LOAD) {
        nmo_engine_shadow_mapping_state_t state = {0};
        nmo_engine_prepare_shadow_mapping(engine, &state);
        nmo_engine_block_set_local_value(b, SHADOW_MAP_DATA, &state, sizeof(state));
    } else if (message == NMO_ENGINE_MSG_RESET || message == NMO_ENGINE_MSG_PAUSE ||
               message == NMO_ENGINE_MSG_NEWSCENE || message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        nmo_engine_shadow_mapping_state_t state = {0};
        nmo_engine_block_get_local_value(b, SHADOW_MAP_DATA, &state, sizeof(state));
        nmo_engine_remove_shadow_mapping(engine, &state);
    }
    return NMO_ENGINE_BR_OK;
}

static nmo_engine_toolbox_lens_flare_params_t read_toolbox_lens_flare_params(nmo_engine_block_t *b)
{
    nmo_engine_toolbox_lens_flare_params_t params = {.multiplier = {1.0f, 1.0f}};
    nmo_engine_block_get_input_value(b, 2, params.multiplier, sizeof(params.multiplier));
    params.texture = nmo_engine_block_get_input_object(b, 1);
    return params;
}

static nmo_engine_toolbox_lens_flare_blend_t read_toolbox_lens_flare_blend(nmo_engine_block_t *b)
{
    return (nmo_engine_toolbox_lens_flare_blend_t){
        .source_blend = bb_input_int(b, 3, VXBLEND_ONE),
        .dest_blend = bb_input_int(b, 4, VXBLEND_ZERO),
    };
}

static const nmo_engine_toolbox_lens_flare_callbacks_t toolbox_lens_flare_callbacks = {
    .read_params = read_toolbox_lens_flare_params,
    .read_blend = read_toolbox_lens_flare_blend,
};

int tt_toolbox_lens_flare(nmo_engine_block_t *b)
{
    nmo_object_id_t target = toolbox_target_entity(b);
    if (target == 0) return NMO_ENGINE_BR_OWNERERROR;
    bool each_frame = bb_local_int(b, LENS_EACH_FRAME, 0) != 0;
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        nmo_engine_block_show_lens_flare(b, target, false, NULL);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_show_lens_flare(b, target, true, &toolbox_lens_flare_callbacks);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        each_frame = true;
    }
    nmo_object_id_t array = nmo_engine_block_get_input_object(b, 0);
    if (each_frame && array != 0) {
        nmo_engine_block_read_lens_flares(b, array);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int tt_toolbox_lens_flare_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD) {
        nmo_engine_block_prepare_lens_flare(b);
    }
    return NMO_ENGINE_BR_OK;
}

int tt_toolbox_scene_stencil_shadow(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t light = toolbox_input_entity(b, 0);
    if (light == 0) return NMO_ENGINE_BR_GENERICERROR;
    float light_matrix[16] = {0};
    int32_t light_type = nmo_engine_block_queue_stencil_shadow(b, light, light_matrix);
    nmo_engine_block_set_local_value(b, STENCIL_LIGHT_MATRIX, light_matrix, sizeof(light_matrix));
    bool on = bb_input_active(b, 0);
    if (on) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        float color[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        nmo_engine_block_get_input_value(b, 1, color, sizeof(color));
        nmo_engine_stencil_shadow_state_t state = {0};
        bool ok = nmo_engine_block_prepare_stencil_shadow(b, color, &state);
        if (state.sprite != 0 || state.material != 0) {
            uint32_t sprite = (uint32_t)state.sprite, material = (uint32_t)state.material;
            nmo_engine_block_set_local_value(b, STENCIL_SPRITE, &sprite, sizeof(sprite));
            nmo_engine_block_set_local_value(b, STENCIL_MATERIAL, &material, sizeof(material));
            nmo_engine_block_set_local_value(b, STENCIL_CASTER_COUNT, &state.caster_count, sizeof(state.caster_count));
        }
        if (!ok) {
            return NMO_ENGINE_BR_GENERICERROR;
        }
    }
    nmo_engine_block_update_stencil_shadow(b, light, light_type, on);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}
