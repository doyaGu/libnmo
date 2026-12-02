/** @file deform.c TT Toolbox deform blocks. */

#include "blocks.h"
#include "engine/sdk/nmo_engine_mesh_edit.h"

#include <math.h>

/*
 * TT_GeneratePlane: a "generated Entity" in the scene at Position, scaled
 * (in the world) by Scale, with a "generated Mesh" of Size X by Size Y unit
 * squares in XZ going -Z, four vertices and two faces a square, face normals
 * only; its input stays active, as in the DLL.
 */
int tt_toolbox_generate_plane(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_activate_output(b, 0);
    nmo_vector_t position = toolbox_input_vector(b, 0, 0.0f, 0.0f, 0.0f), scale = toolbox_input_vector(b, 1, 1.0f, 1.0f, 1.0f);
    int32_t size_x = bb_input_int(b, 2, 1), size_y = bb_input_int(b, 3, 1);
    nmo_engine_generate_plane(engine, position, scale, size_x, size_y);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_HighMapMeshform: each vertex's height is the alpha of the texel its UVs
 * point at in the texture of the mesh's material MatChannel + 1 (taken as
 * its material groups' list), times Height / 100 (X and Z kept).
 */
int tt_toolbox_high_map_meshform(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    uint32_t count = 0;
    if (!nmo_engine_deformation_mesh_count(engine, target, &count)) return NMO_ENGINE_BR_OK;
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    int32_t channel = bb_input_int(b, 0, -1);
    if (!nmo_engine_block_displace_alpha(b, channel, 1)) return NMO_ENGINE_BR_PARAMETERERROR;
    return NMO_ENGINE_BR_OK;
}

/* The callbacks of the deformers keeping the mesh's positions in local `pos` */
static int deformer_callback(nmo_engine_block_t *b, uint32_t message, int pos)
{
    if (message == NMO_ENGINE_MSG_LOAD || message == NMO_ENGINE_MSG_EDITED) {
        nmo_engine_block_save_mesh_positions(b, pos);
    } else if (message == NMO_ENGINE_MSG_RESET) {
        nmo_engine_block_restore_mesh_positions(b, pos);
    }
    return NMO_ENGINE_BR_OK;
}

enum { MAGNET_SINUS, MAGNET_VARRAY, MAGNET_TIME };

/*
 * TT MagnetMeshForm: each vertex of the rest shape (VArray, kept at load)
 * pulled toward the Magnet-Entity: nothing from Max Distance off its
 * radius, Strength at Min Distance, falling to nothing at its centre; with
 * Sinus-Deform the pull swings by 30% along Z over time. Off leaves the
 * mesh as it is.
 */
int tt_toolbox_magnet_mesh_form(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target_id = nmo_engine_block_target(b);
    nmo_object_id_t target = toolbox_target_entity(b), magnet = toolbox_input_entity(b, 0);
    float max_distance = bb_input_float(b, 1, 0.0f), min_distance = bb_input_float(b, 2, 0.0f);
    float strength = bb_input_float(b, 3, 0.0f);
    bool sinus = bb_local_int(b, MAGNET_SINUS, 0) != 0;
    float time = 0.0f;
    if (sinus) {
        time = (float)(nmo_engine_block_delta_time(b) * 0.0099999998 + bb_local_float(b, MAGNET_TIME, 0.0f));
        nmo_engine_block_set_local_value(b, MAGNET_TIME, &time, sizeof(time));
    }
    uint32_t count = 0;
    if (target == 0 || magnet == 0 || !nmo_engine_deformation_mesh_count(engine, target_id, &count)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    float xyz[3] = {0};
    nmo_engine_block_entity_position(b, magnet, target, xyz);
    nmo_vector_t centre = {xyz[0], xyz[1], xyz[2]};
    float radius = nmo_engine_entity_radius(engine, magnet);
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        float zero = 0.0f;
        nmo_engine_block_set_local_value(b, MAGNET_TIME, &zero, sizeof(zero));
    }
    nmo_engine_block_deform_magnet(b, MAGNET_VARRAY, centre, radius, max_distance, min_distance, strength, sinus, time);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int tt_toolbox_magnet_mesh_form_callback(nmo_engine_block_t *b, uint32_t message)
{
    return deformer_callback(b, message, MAGNET_VARRAY);
}

enum { SINUS_COUNT, SINUS_VERTICES, SINUS_WAVES };

/*
 * TT SinusMeshdeform: each vertex's height is the sum of SinusCount circular
 * sine waves (the DLL's sine table, in degrees) round their SinPos, of
 * Height, with a wavelength in units of the target's box diagonal, moving
 * by Timefactor (X and Z kept). On reads the waves from the last
 * 4 x SinusCount inputs.
 */
int tt_toolbox_sinus_meshdeform(nmo_engine_block_t *b)
{
    if (toolbox_target_entity(b) == 0) return NMO_ENGINE_BR_OWNERERROR;
    int32_t waves = bb_local_int(b, SINUS_COUNT, 0);
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        int first = nmo_engine_block_input_parameter_count(b) - 4 * waves;
        nmo_engine_block_prepare_circular_waves(b, waves, first, SINUS_WAVES);
    }
    if (!nmo_engine_block_step_circular_waves(b, waves, SINUS_WAVES)) return NMO_ENGINE_BR_OWNERERROR;
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int tt_toolbox_sinus_meshdeform_callback(nmo_engine_block_t *b, uint32_t message)
{
    return deformer_callback(b, message, SINUS_VERTICES);
}

enum { PMS_COUNT, PMS_VERTICES, PMS_TIME, PMS_WAVE_X, PMS_WAVE_Y, PMS_WIND };

static const nmo_engine_mesh_wave_slots_t spectral_slots = {PMS_WAVE_X, PMS_WAVE_Y, PMS_WIND, PMS_TIME};

/*
 * TT PMS_Meshdeform: the height of each vertex from Wellenanzahl
 * Pierson-Moskowitz waves along X (turned by Winddirection, scaled by
 * WaveScale / 5), their X first pushed by fixed waves along Z (X and Z
 * kept). In sets the waves up from srand(10), as the DLL does; as in the
 * DLL the pushed X is twice the vertex's X plus the push, and each height
 * wave is joined by one of half its wave number at 0.8 its amplitude.
 */
int tt_toolbox_pms_meshdeform(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t waves = bb_local_int(b, PMS_COUNT, 1);
    float wind = bb_input_float(b, 0, 0.0f), max_amplitude = bb_input_float(b, 1, 0.6f);
    float wave_scale = (float)(bb_input_float(b, 2, 1.0f) * 0.2);
    float time_scale = bb_input_float(b, 3, 1.0f);
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        nmo_engine_block_prepare_spectral_waves(b, waves, 4, wind, max_amplitude, &spectral_slots);
    }
    if (!nmo_engine_block_step_spectral_waves(b, waves, time_scale, wave_scale, &spectral_slots)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int tt_toolbox_pms_meshdeform_callback(nmo_engine_block_t *b, uint32_t message)
{
    return deformer_callback(b, message, PMS_VERTICES);
}

enum { RIPPLE_GRID, RIPPLE_VERTICES };

/*
 * TT_RippleWave: a square grid of heights and speeds over the mesh's
 * vertices (a square count of them, in rows): each speed eases toward its
 * neighbours' weighted heights and the heights move by it; a Drop pushes a
 * 3 x 3 dent in at a random point. The vertices keep the X and Z In saved
 * and take the heights. As in the DLL the speed of the easing is Viscosity
 * too (Speed is not read).
 */
int tt_toolbox_ripple_wave(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    uint32_t count = 0;
    if (!nmo_engine_deformation_mesh_count(engine, target, &count)) return NMO_ENGINE_BR_OWNERERROR;
    int32_t side = (int32_t)(int64_t)pow((double)count, 0.5);
    if ((uint32_t)(side * side) != count) {
        return NMO_ENGINE_BR_OWNERERROR; /* "Mesh hat keine quadratische Vertexanzahl!" */
    }
    float drop = bb_input_float(b, 0, 0.0f);
    float viscosity = bb_input_float(b, 1, 0.0f), speed = bb_input_float(b, 1, 0.0f);
    if (bb_input_active(b, 2)) {
        bb_deactivate_input(b, 2);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        nmo_engine_block_prepare_ripple(b, count, RIPPLE_GRID, RIPPLE_VERTICES);
    }
    if (nmo_engine_block_ripple_is_ready(b, count, RIPPLE_GRID, RIPPLE_VERTICES)) {
        bool dropping = bb_input_active(b, 1);
        if (dropping) bb_deactivate_input(b, 1);
        nmo_engine_block_step_ripple(b, count, side, RIPPLE_GRID, RIPPLE_VERTICES, dropping, drop, viscosity, speed);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* TT_RippleWave's callback: the saved positions back on delete, detach and reset (none saved at load) */
int tt_toolbox_ripple_wave_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_RESET) {
        nmo_engine_block_restore_mesh_positions(b, RIPPLE_VERTICES);
    }
    return NMO_ENGINE_BR_OK;
}
