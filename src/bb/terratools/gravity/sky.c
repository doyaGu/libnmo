/** @file sky.c TT Sky controls and material inputs. */

#include "gravity.h"
#include "core/nmo_color.h"
#include "engine/sdk/nmo_engine_sky.h"

int tt_gravity_sky(nmo_engine_block_t *block)
{
    if (bb_input_active(block, 0)) {
        nmo_engine_sky_prism_geometry_t geometry = {
            .sides = bb_local_int(block, 0, 4),
            .top = bb_local_int(block, 1, 0) != 0,
            .bottom = bb_local_int(block, 2, 0) != 0,
        };
        bb_deactivate_input(block, 0);
        bb_activate_output(block, 0);
        if (!nmo_engine_block_reserve_sky_prism(block)) {
            return NMO_ENGINE_BR_PARAMETERERROR;
        }
        nmo_engine_block_set_sky_prism_distortion(block, bb_input_float(block, 0, 0.3f));
        nmo_engine_block_set_sky_prism_orientation(block, nmo_engine_block_get_input_object(block, 2));
        if (geometry.sides > 0) {
            geometry.radius = bb_input_float(block, 3, 70.0f);
            geometry.square_sides = bb_input_int(block, 4, 1) != 0;
            geometry.side_height = geometry.square_sides ? 0.0f : bb_input_float(block, 5, 0.0f);
            geometry.y = bb_input_float(block, 6, 0.0f);
        }
        nmo_engine_block_build_sky_prism(block, "TT_Sky_Mesh", &geometry);
        nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, 0, 0);
    }
    const int32_t material_count = nmo_engine_block_sky_prism_material_count(block);
    if (!material_count && !nmo_engine_block_has_sky_prism_mesh(block))
        return NMO_ENGINE_BR_PARAMETERERROR;
    /* Only direct words can be gathered before the first assignment.
       An operation on a later pin may inspect an earlier material. */
    nmo_object_id_t materials[32];
    if (material_count > 0 && material_count <= (int32_t)(sizeof(materials) / sizeof(materials[0])) &&
        nmo_engine_block_try_read_inputs(block, 7, (uint32_t)material_count, sizeof(*materials), materials)) {
        nmo_engine_block_update_sky_prism_materials(block, materials, material_count);
    } else {
        for (int32_t m = 0; m < material_count; m++) {
            nmo_engine_block_set_sky_prism_material(block, m, nmo_engine_block_get_input_object(block, 7 + m));
        }
    }
    nmo_color_t color = {1.0f, 1.0f, 1.0f, 0.0f};
    nmo_engine_block_get_input_value(block, 1, &color, sizeof(color));
    nmo_engine_block_color_sky_prism(block, nmo_color_to_argb32(&color));
    if (bb_input_active(block, 1)) {
        bb_deactivate_input(block, 1);
        bb_activate_output(block, 1);
        nmo_engine_block_show_sky_prism(block, false);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_show_sky_prism(block, true);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int tt_gravity_sky_callback(nmo_engine_block_t *block, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_RESET || message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        nmo_engine_block_forget_sky_prism(block);
    }
    return NMO_ENGINE_BR_OK;
}
