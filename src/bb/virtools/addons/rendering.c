/** @file rendering.c Scene and overlay adapters for BuildingBlocksAddons1. */

#include "../../block_util.h"
#include "addons.h"
#include "engine/sdk/nmo_engine_camera.h"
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
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t entity = nmo_engine_block_target(b);
    nmo_engine_entity_handle_t handle;
    if (!nmo_engine_entity_handle(engine, entity, &handle)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, entity);
    if (mesh != 0) {
        nmo_object_id_t target = bb_local_int(b, 0, 0) != 0 ? entity : 0;
        nmo_object_id_t from = nmo_engine_block_get_input_object(b, 0);
        nmo_object_id_t to = nmo_engine_block_get_input_object(b, 1);
        nmo_engine_queue_material_replacement(engine, target, mesh, from, to);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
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
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    nmo_engine_entity_handle_t handle;
    if (!nmo_engine_entity_handle(engine, target, &handle)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t material = nmo_engine_block_get_input_object(b, 0);
    float density = bb_input_float(b, 1, 0.0099999998f);
    nmo_object_id_t group = nmo_engine_block_get_input_object(b, 2);
    return nmo_engine_apply_volumetric_fog(engine, target, material, density, group);
}

static nmo_engine_lens_flare_params_t read_addons_lens_flare(nmo_engine_block_t *b)
{
    nmo_engine_lens_flare_params_t params = {.multiplier = {1.0f, 1.0f}};
    nmo_engine_block_get_input_value(b, 2, params.multiplier, sizeof(params.multiplier));
    params.texture = nmo_engine_block_get_input_object(b, 1);
    return params;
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
    nmo_engine_block_queue_lens_flare(b, read_addons_lens_flare);
    nmo_object_id_t array = nmo_engine_block_get_input_object(b, 0);
    if (read && array != 0) {
        nmo_engine_block_load_lens_flare(b, array);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static nmo_object_id_t read_stencil_volume_material(nmo_engine_block_t *b)
{
    return nmo_engine_block_get_input_object(b, 1);
}

static nmo_engine_stencil_volume_params_t read_stencil_volume_params(nmo_engine_block_t *b)
{
    return (nmo_engine_stencil_volume_params_t){
        .range = bb_input_float(b, 0, 1.0f),
        .show_volumes = bb_input_int(b, 2, 0) != 0,
        .penetrate = bb_input_int(b, 3, 0) != 0,
    };
}

static void write_stencil_volume_occluders(nmo_engine_block_t *b, int32_t occluders)
{
    bb_set_output_int(b, 0, occluders);
}

static const nmo_engine_stencil_volume_callbacks_t stencil_volume_callbacks = {
    .read_material = read_stencil_volume_material,
    .read_params = read_stencil_volume_params,
    .write_occluders = write_stencil_volume_occluders,
};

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
    nmo_engine_block_queue_stencil_volume(b, &stencil_volume_callbacks);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int bb_addons_create_decal(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    nmo_engine_entity_handle_t target_handle;
    nmo_object_id_t mesh = nmo_engine_entity_handle(engine, target, &target_handle)
        ? nmo_engine_entity_mesh_id(engine, target) : 0;
    nmo_engine_mesh_t shape;
    if (mesh == 0 || !nmo_engine_mesh(engine, mesh, &shape)) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t camera = nmo_engine_block_get_input_object(b, 0);
    nmo_engine_entity_handle_t cam_handle;
    float fov = 0.0f;
    if (!nmo_engine_entity_handle(engine, camera, &cam_handle) || !nmo_engine_camera_fov(engine, camera, &fov)) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t material = nmo_engine_block_get_input_object(b, 1);
    bool cull = bb_input_int(b, 3, 0) != 0;
    bool prelit = bb_input_int(b, 4, 1) != 0;
    bool whole = bb_input_int(b, 5, 0) != 0;
    bool make_uvs = bb_input_int(b, 6, 0) != 0;
    if (shape.vertex_count <= 0 || shape.face_count <= 0) {
        return NMO_ENGINE_BR_OK;
    }
    const nmo_engine_projected_decal_params_t params = {
        .camera = camera,
        .material = material,
        .offset = bb_input_float(b, 2, 0.01f),
        .cull = cull,
        .prelit = prelit,
        .whole = whole,
        .make_uvs = make_uvs,
        .dynamic = bb_local_int(b, 0, 1) != 0,
    };
    nmo_object_id_t decal = nmo_engine_create_projected_decal(engine, target, &params);
    if (decal != 0) {
        nmo_engine_block_set_output_value(b, 0, &decal, sizeof(decal));
    }
    return NMO_ENGINE_BR_OK;
}
