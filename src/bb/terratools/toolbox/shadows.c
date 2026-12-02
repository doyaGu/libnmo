/** @file shadows.c TT Toolbox shadows blocks. */

#include "blocks.h"
#include "engine/sdk/nmo_engine_scene_effects.h"

enum { SHADOW_PLANE_CORNERS, SHADOW_MAP_DATA = 0, LENS_EACH_FRAME = 1 };

int tt_toolbox_shadow_plane(nmo_engine_block_t *b)
{
    nmo_object_id_t target = toolbox_target_entity(b);
    if (target == 0) return NMO_ENGINE_BR_OWNERERROR;
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        nmo_engine_block_show_shadow_plane(b, target, false);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        const float zero[12] = {0};
        nmo_engine_block_set_local_value(b, SHADOW_PLANE_CORNERS, zero, sizeof(zero));
    }
    nmo_engine_block_show_shadow_plane(b, target, true);
    nmo_object_id_t light = toolbox_input_entity(b, 0);
    if (light == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR; /* the DLL calls through a missing light */
    }
    float size[2] = {0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, 2, size, sizeof(size));
    nmo_engine_block_project_shadow_plane(b, target, light, size);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int tt_toolbox_shadow_mapping(nmo_engine_block_t *b)
{
    nmo_object_id_t target = toolbox_target_entity(b);
    if (target == 0) return NMO_ENGINE_BR_OWNERERROR;
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, nmo_engine_block_output_count(b) >= 2 ? 1 : 0);
        nmo_engine_block_remove_shadow_mapping(b, SHADOW_MAP_DATA);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    static const nmo_engine_floor_projection_ports_t ports = {SHADOW_MAP_DATA, 0, 1, 2, 3, 4};
    nmo_engine_block_update_shadow_mapping(b, target, &ports);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int tt_toolbox_shadow_mapping_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD) {
        nmo_engine_block_prepare_shadow_mapping(b, SHADOW_MAP_DATA);
    } else if (message == NMO_ENGINE_MSG_RESET || message == NMO_ENGINE_MSG_PAUSE ||
               message == NMO_ENGINE_MSG_NEWSCENE || message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        nmo_engine_block_remove_shadow_mapping(b, SHADOW_MAP_DATA);
    }
    return NMO_ENGINE_BR_OK;
}

int tt_toolbox_lens_flare(nmo_engine_block_t *b)
{
    nmo_object_id_t target = toolbox_target_entity(b);
    if (target == 0) return NMO_ENGINE_BR_OWNERERROR;
    bool each_frame = bb_local_int(b, LENS_EACH_FRAME, 0) != 0;
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        nmo_engine_block_show_lens_flare(b, target, false);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_show_lens_flare(b, target, true);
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
    static const nmo_engine_stencil_shadow_slots_t slots = {1, 2, 3, 4};
    int32_t light_type = nmo_engine_block_queue_stencil_shadow(b, light, slots.light_matrix);
    bool on = bb_input_active(b, 0);
    if (on) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        if (!nmo_engine_block_prepare_stencil_shadow(b, 1, &slots)) {
            return NMO_ENGINE_BR_GENERICERROR;
        }
    }
    nmo_engine_block_update_stencil_shadow(b, light, light_type, on);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}
