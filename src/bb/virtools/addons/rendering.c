/** @file rendering.c Scene and overlay adapters for BuildingBlocksAddons1. */

#include "../../block_util.h"
#include "addons.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "engine/sdk/nmo_engine_render_effects.h"

/*
 * Gauge (the DLL's, without the later Pause/Resume): On keeps the target 2D
 * entity's rect; each frame after, a shown entity's rect is that rect cut to
 * Bar Progression toward the Orientation (from the center, the left, right,
 * top or bottom, or a centered line), its source rect cut alike without
 * Stretch (a sprite's in pixels, another's in fractions). Off stops.
 */
int bb_addons_gauge(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    nmo_rect_t kept = {0};
    bool found = nmo_engine_entity2d_layout_rect(engine, target, &kept);
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_activate_output(b, 0);
        bb_deactivate_input(b, 0);
        if (!found) {
            return NMO_ENGINE_BR_OK;
        }
        nmo_engine_block_set_local_value(b, 0, &kept, sizeof(kept));
    }
    if (!found) {
        return NMO_ENGINE_BR_OK;
    }
    if (!nmo_engine_object_is_visible(engine, target)) {
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    nmo_rect_t rect = {0};
    nmo_engine_block_get_local_value(b, 0, &rect, sizeof(rect));
    float p = bb_input_float(b, 0, 0.0f);
    int32_t orientation = bb_input_int(b, 1, 0);
    bool stretch = bb_input_int(b, 2, 1) != 0;
    nmo_engine_entity2d_fill_rect(engine, target, rect, p, orientation, stretch);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/*
 * Replace Rendering: while On, each frame the target's current mesh renders
 * In Material's faces with Out Material (Per Object: only when the target
 * renders it; else whoever renders the mesh). Off stops.
 */
int bb_addons_replace_rendering(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_object_id_t entity = nmo_engine_block_target(b);
    return nmo_engine_block_queue_material_replacement(b, entity)
        ? NMO_ENGINE_BR_ACTIVATENEXTFRAME : NMO_ENGINE_BR_OWNERERROR;
}

/*
 * Volumetric Fog (the DLL's, which computes in the block): each shown object
 * of Group with a mesh gets a channel of Material (added once, blended ONE /
 * INVSRCCOLOR) whose V coordinate is the fog the eye sees through to the
 * vertex: its distance along the eye's axis times FogDensity, for vertices
 * below the eye (on the fog's up side of the target); with the eye inside
 * the fog, less the part above the fog's top. An object all outside the last
 * frame's view is left as it is.
 */
int bb_addons_volumetric_fog(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    return nmo_engine_block_apply_volumetric_fog(b, nmo_engine_block_target(b));
}

/*
 * Lens Flare: each frame the render context draws the target light's flares
 * (a post render callback); On reads them from Flare Array, and every frame
 * with Read Array Each Frame. Off stops.
 */
int bb_addons_lens_flare(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!nmo_engine_entity_exists(engine, nmo_engine_block_target(b))) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bool read = bb_local_int(b, 1, 0) != 0;
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        read = true;
    } else if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_queue_lens_flare(b);
    nmo_object_id_t array = nmo_engine_block_get_input_object(b, 0);
    if (read && array != 0) {
        nmo_engine_block_load_lens_flare(b, array);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* ShadowStencil: while On, each frame the render context draws the shadows (a post render
   callback); the machine has a stencil buffer. Off stops. */
int bb_addons_shadow_stencil(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_engine_block_queue_stencil_volume(b);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int bb_addons_create_decal(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_block_create_projected_decal(b);
    return NMO_ENGINE_BR_OK;
}
