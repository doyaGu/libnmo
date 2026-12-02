/** @file deform.c TT Toolbox deform blocks. */

#include "blocks.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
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
    if (!nmo_engine_mesh_has_alpha_map(engine, target, channel)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    float height = bb_input_float(b, 1, 1.0f);
    if (!nmo_engine_displace_alpha(engine, target, channel, height)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    return NMO_ENGINE_BR_OK;
}

/* The callbacks of the deformers keeping the mesh's positions in local `pos` */
static int deformer_callback(nmo_engine_block_t *b, uint32_t message, int pos)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (message == NMO_ENGINE_MSG_LOAD || message == NMO_ENGINE_MSG_EDITED) {
        size_t size = 0;
        void *saved = nmo_engine_save_mesh_positions(engine, target, &size);
        if (saved != NULL) {
            nmo_engine_block_set_local_value(b, pos, saved, size);
            nmo_free(nmo_engine_host_allocator(engine), saved);
        }
    } else if (message == NMO_ENGINE_MSG_RESET) {
        size_t size = 0;
        const void *saved = nmo_engine_block_local_data(b, pos, &size, NULL);
        nmo_engine_restore_mesh_positions(engine, target, saved, size);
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
    size_t rest_size = 0;
    const void *rest = nmo_engine_block_local_data(b, MAGNET_VARRAY, &rest_size, NULL);
    nmo_engine_deform_magnet(engine, target_id, rest, rest_size, centre, radius, max_distance,
                             min_distance, strength, sinus, time);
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
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = toolbox_target_entity(b);
    if (target == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_allocator_t *host = nmo_engine_host_allocator(engine);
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
        nmo_engine_circular_wave_input_t *inputs = waves > 0
            ? (nmo_engine_circular_wave_input_t *)nmo_alloc(host, (size_t)waves * sizeof(*inputs), 0)
            : NULL;
        for (int32_t i = 0; inputs != NULL && i < waves; i++) {
            inputs[i].time_factor = bb_input_float(b, first + 4 * i, 0.0f);
            inputs[i].height = bb_input_float(b, first + 4 * i + 1, 0.0f);
            inputs[i].wavelength = bb_input_float(b, first + 4 * i + 2, 0.0f);
            inputs[i].position = toolbox_input_vector(b, first + 4 * i + 3, 0.0f, 0.0f, 0.0f);
        }
        size_t wave_bytes = 0;
        void *wave_data = nmo_engine_prepare_circular_waves(engine, target, inputs, waves, &wave_bytes);
        nmo_free(host, inputs);
        if (wave_data != NULL) {
            nmo_engine_block_set_local_value(b, SINUS_WAVES, wave_data, wave_bytes);
            nmo_free(host, wave_data);
        }
    }
    size_t waves_size = 0;
    const void *stored = nmo_engine_block_local_data(b, SINUS_WAVES, &waves_size, NULL);
    void *wave_buf = stored != NULL && waves_size > 0 ? nmo_alloc(host, waves_size, 0) : NULL;
    if (wave_buf != NULL) {
        memcpy(wave_buf, stored, waves_size);
    }
    bool ok = nmo_engine_step_circular_waves(engine, target, waves, nmo_engine_block_delta_time(b),
                                             wave_buf, wave_buf != NULL ? waves_size : 0);
    if (wave_buf != NULL) {
        nmo_engine_block_set_local_value(b, SINUS_WAVES, wave_buf, waves_size);
        nmo_free(host, wave_buf);
    }
    if (!ok) return NMO_ENGINE_BR_OWNERERROR;
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int tt_toolbox_sinus_meshdeform_callback(nmo_engine_block_t *b, uint32_t message)
{
    return deformer_callback(b, message, SINUS_VERTICES);
}

enum { PMS_COUNT, PMS_VERTICES, PMS_TIME, PMS_WAVE_X, PMS_WAVE_Y, PMS_WIND };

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
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_allocator_t *host = nmo_engine_host_allocator(engine);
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
        nmo_engine_spectral_wave_input_t *inputs = waves > 0
            ? (nmo_engine_spectral_wave_input_t *)nmo_alloc(host, (size_t)waves * sizeof(*inputs), 0)
            : NULL;
        for (int32_t i = 0; inputs != NULL && i < waves; i++) {
            inputs[i].y_wavelength = bb_input_float(b, 4 + 3 * i, 0.0f);
            inputs[i].x_wavelength = bb_input_float(b, 5 + 3 * i, 0.0f);
            inputs[i].x_amplitude = bb_input_float(b, 6 + 3 * i, 0.0f);
        }
        void *x_waves = NULL, *y_waves = NULL;
        size_t x_size = 0, y_size = 0;
        nmo_matrix_t wind_matrix;
        nmo_engine_prepare_spectral_waves(engine, inputs, waves, wind, max_amplitude,
                                          &x_waves, &x_size, &y_waves, &y_size, &wind_matrix);
        nmo_free(host, inputs);
        if (x_waves != NULL && y_waves != NULL) {
            nmo_engine_block_set_local_value(b, PMS_WAVE_X, x_waves, x_size);
            nmo_engine_block_set_local_value(b, PMS_WAVE_Y, y_waves, y_size);
        }
        nmo_free(host, x_waves);
        nmo_free(host, y_waves);
        nmo_engine_block_set_local_value(b, PMS_WIND, &wind_matrix, sizeof(wind_matrix));
    }
    float time = (float)(time_scale * nmo_engine_block_delta_time(b) * 0.000099999997 +
                         bb_local_float(b, PMS_TIME, 0.0f));
    nmo_engine_block_set_local_value(b, PMS_TIME, &time, sizeof(time));
    size_t x_size = 0, y_size = 0;
    const void *x_waves = nmo_engine_block_local_data(b, PMS_WAVE_X, &x_size, NULL);
    const void *y_stored = nmo_engine_block_local_data(b, PMS_WAVE_Y, &y_size, NULL);
    nmo_matrix_t wind_matrix;
    memset(&wind_matrix, 0, sizeof(wind_matrix));
    nmo_engine_block_get_local_value(b, PMS_WIND, &wind_matrix, sizeof(wind_matrix));
    void *y_buf = y_stored != NULL && y_size > 0 ? nmo_alloc(host, y_size, 0) : NULL;
    if (y_buf != NULL) {
        memcpy(y_buf, y_stored, y_size);
    }
    bool ok = nmo_engine_step_spectral_waves(engine, target, waves, time, wave_scale,
                                             x_waves, x_size, y_buf, y_buf != NULL ? y_size : 0,
                                             &wind_matrix);
    if (y_buf != NULL) {
        nmo_engine_block_set_local_value(b, PMS_WAVE_Y, y_buf, y_size);
        nmo_free(host, y_buf);
    }
    if (!ok) {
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
    nmo_allocator_t *host = nmo_engine_host_allocator(engine);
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
        void *grid = NULL, *rest = NULL;
        size_t grid_size = 0, rest_size = 0;
        if (nmo_engine_prepare_ripple(engine, target, count, &grid, &grid_size, &rest, &rest_size)) {
            if (rest != NULL) {
                nmo_engine_block_set_local_value(b, RIPPLE_VERTICES, rest, rest_size);
            }
            if (grid != NULL) {
                nmo_engine_block_set_local_value(b, RIPPLE_GRID, grid, grid_size);
            }
        }
        nmo_free(host, rest);
        nmo_free(host, grid);
    }
    size_t grid_size = 0, rest_size = 0;
    const void *grid_stored = nmo_engine_block_local_data(b, RIPPLE_GRID, &grid_size, NULL);
    const void *rest = nmo_engine_block_local_data(b, RIPPLE_VERTICES, &rest_size, NULL);
    if (nmo_engine_ripple_is_ready(count, grid_stored, grid_size, rest, rest_size)) {
        bool dropping = bb_input_active(b, 1);
        if (dropping) bb_deactivate_input(b, 1);
        void *grid_buf = grid_size > 0 ? nmo_alloc(host, grid_size, 0) : NULL;
        if (grid_buf != NULL) {
            memcpy(grid_buf, grid_stored, grid_size);
            if (nmo_engine_step_ripple(engine, target, count, side, grid_buf, grid_size,
                                       rest, rest_size, dropping, drop, viscosity, speed)) {
                nmo_engine_block_set_local_value(b, RIPPLE_GRID, grid_buf, grid_size);
            }
            nmo_free(host, grid_buf);
        }
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* TT_RippleWave's callback: the saved positions back on delete, detach and reset (none saved at load) */
int tt_toolbox_ripple_wave_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_RESET) {
        size_t size = 0;
        const void *saved = nmo_engine_block_local_data(b, RIPPLE_VERTICES, &size, NULL);
        nmo_engine_restore_mesh_positions(nmo_engine_block_engine(b), nmo_engine_block_target(b), saved, size);
    }
    return NMO_ENGINE_BR_OK;
}
