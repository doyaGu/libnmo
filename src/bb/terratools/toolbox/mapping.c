/** @file mapping.c TT Toolbox mapping blocks. */

#include "blocks.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "engine/sdk/nmo_engine_mesh.h"
#include "engine/sdk/nmo_engine_mesh_edit.h"

/*
 * TT_ReflectionMapping: each frame the target's current mesh gets the UVs of
 * the camera's view reflected at each vertex (its base UVs, whatever the
 * MatChannel input says, as the DLL does): Off ends it (Exit Off), On
 * reports it (Exit On), and it stays active while the target has a mesh.
 */
int tt_toolbox_reflection_mapping(nmo_engine_block_t *b)
{
    if (nmo_engine_block_is_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (nmo_engine_block_is_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    }
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (toolbox_entity(b, target) == 0) return NMO_ENGINE_BR_OWNERERROR;
    if (!nmo_engine_mesh_prepare(engine, nmo_engine_entity_mesh_id(engine, target))) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t camera = nmo_engine_block_get_input_object(b, 1);
    return nmo_engine_reflect_mesh_uvs(engine, target, camera) ? NMO_ENGINE_BR_ACTIVATENEXTFRAME : NMO_ENGINE_BR_OK;
}

/*
 * TT_SetMapping: the UVs of the MatChannel turned by Rotate round the middle
 * of their range, tiled and offset; with New Planar Mapping they are first
 * the vertices' X and Z across the target's box. The range: U's half width
 * is the centre for both, and the last vertex is left out of it, as in the
 * DLL.
 */
int tt_toolbox_set_mapping(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_object_id_t target = toolbox_target_entity(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t channel = bb_input_int(b, 0, -1);
    bool planar = bb_input_int(b, 1, 0) != 0;
    float rotate = bb_input_float(b, 2, 0.0f);
    float offset[2] = {0.0f, 0.0f}, tile[2] = {0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, 3, offset, sizeof(offset));
    nmo_engine_block_get_input_value(b, 4, tile, sizeof(tile));
    if (nmo_engine_map_mesh_uvs(engine, target, channel, planar, rotate, offset, tile)) {
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, nmo_engine_entity_mesh_id(engine, target), 0);
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_RefractionMapping: each frame, the MatChannel's UVs are where the
 * camera's ray to each vertex, bent by its normal times RefractionFactor,
 * meets the plane Depth below (in the target's space, as Y), across the
 * target's box in X and Z.
 */
int tt_toolbox_refraction_mapping(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_object_id_t target = toolbox_target_entity(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t channel = bb_input_int(b, 0, -1);
    nmo_object_id_t camera = toolbox_input_entity(b, 1);
    float depth = bb_input_float(b, 2, 10.0f), factor = bb_input_float(b, 3, 0.94999999f);
    if (camera == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR; /* the DLL calls through a missing camera */
    }
    if (nmo_engine_refract_mesh_uvs(engine, target, camera, channel, depth, factor)) {
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, nmo_engine_entity_mesh_id(engine, target), 0);
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_BumpMap: each frame, every face shifts its vertices' MatChannel UVs
 * (from the ones On saved) along its two edges by how much each edge points
 * at the Light, times Emboss Factor; a vertex shared by faces keeps the last
 * face's.
 */
int tt_toolbox_bump_map(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t target = toolbox_target_entity(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t channel = bb_input_int(b, 0, -1);
    nmo_object_id_t light = toolbox_input_entity(b, 1);
    float emboss = bb_input_float(b, 2, 0.0099999998f);
    if (light == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR; /* the DLL calls through a missing light */
    }
    float position[3] = {0};
    nmo_engine_block_entity_position(b, light, target, position);
    uint32_t count = 0;
    if (!nmo_engine_deformation_mesh_count(engine, target, &count)) return NMO_ENGINE_BR_OK;
    bool capture = bb_input_active(b, 0);
    if (capture) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    size_t saved_size = 0;
    const void *saved = capture ? NULL : nmo_engine_block_local_data(b, 0, &saved_size, NULL);
    void *captured = NULL;
    size_t captured_size = 0;
    nmo_vector_t at = {position[0], position[1], position[2]};
    if (nmo_engine_bump_mesh_uvs(engine, target, channel, at, emboss, capture,
                                 saved, saved_size, &captured, &captured_size)) {
        if (captured != NULL) {
            nmo_engine_block_set_local_value(b, 0, captured, captured_size);
            nmo_free(nmo_engine_host_allocator(engine), captured);
        }
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, nmo_engine_entity_mesh_id(engine, target), 0);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int tt_toolbox_cel_shading(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = toolbox_target_entity(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t light = toolbox_input_entity(b, 0);
    float color[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, 1, color, sizeof(color));
    if (light == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR; /* the DLL calls through a missing light */
    }
    float position[3] = {0};
    nmo_engine_block_entity_position(b, light, target, position);
    uint32_t count = 0;
    if (!nmo_engine_deformation_mesh_count(engine, target, &count)) return NMO_ENGINE_BR_OK;
    int32_t channel = 0;
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        bool outline = bb_input_int(b, 2, 0) != 0;
        void *normals = NULL;
        size_t normals_size = 0;
        channel = nmo_engine_prepare_cel_shading(engine, target, color, outline, &normals, &normals_size);
        if (normals != NULL) {
            nmo_engine_block_set_local_value(b, 0, normals, normals_size);
            nmo_free(nmo_engine_host_allocator(engine), normals);
        }
        if (channel < 0) return NMO_ENGINE_BR_PARAMETERERROR;
    }
    size_t normals_size = 0;
    const void *normals = nmo_engine_block_local_data(b, 0, &normals_size, NULL);
    nmo_vector_t at = {position[0], position[1], position[2]};
    if (nmo_engine_map_cel_shading(engine, target, channel, at, normals, normals_size)) {
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, nmo_engine_entity_mesh_id(engine, target), 0);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/*
 * TT_AnisoMapping: On adds a channel (added to the mesh's colour: ONE, ONE)
 * whose "Mat AnisoMap" reads a Texture Size square "Tex AnisoMap" of an
 * anisotropic highlight in Color (tinted with Metal), both put in the
 * scene, and keeps base UVs from the vertices (Mapping 1: the cosine and
 * sine of the direction's X, else the distance over the box's Min corner's,
 * times Size); each frame the last channel's UVs are the base UVs through
 * the light and camera directions.
 */
int tt_toolbox_aniso_mapping(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t target = toolbox_target_entity(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t light = toolbox_input_entity(b, 0), camera = toolbox_input_entity(b, 1);
    uint32_t count = 0;
    if (!nmo_engine_deformation_mesh_count(engine, target, &count)) return NMO_ENGINE_BR_OK;
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        int32_t size = bb_input_int(b, 2, 2);
        float color[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        nmo_engine_block_get_input_value(b, 3, color, sizeof(color));
        bool metal = bb_input_int(b, 4, 0) != 0;
        int32_t mapping = bb_input_int(b, 5, 1);
        float scale = bb_input_float(b, 6, 1.0f);
        void *base = NULL;
        size_t base_size = 0;
        nmo_status_t status = nmo_engine_prepare_anisotropic_mapping(
            engine, target, size, color, metal, mapping, scale, &base, &base_size);
        if (base != NULL) {
            nmo_engine_block_set_local_value(b, 0, base, base_size);
            nmo_free(nmo_engine_host_allocator(engine), base);
        }
        if (status == NMO_ERR_NOT_FOUND) return NMO_ENGINE_BR_OK;
        if (status != NMO_OK) return NMO_ENGINE_BR_PARAMETERERROR;
    }
    if (light == 0 || camera == 0) return NMO_ENGINE_BR_PARAMETERERROR;
    size_t base_size = 0;
    const void *base = nmo_engine_block_local_data(b, 0, &base_size, NULL);
    if (nmo_engine_map_anisotropic_shading(engine, target, camera, light, base, base_size)) {
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, nmo_engine_entity_mesh_id(engine, target), 0);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* TT_AnisoMapping's callback: on reset its last channel, when active, goes with its material and texture */
int tt_toolbox_aniso_mapping_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_RESET) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_remove_anisotropic_mapping(nmo_engine_block_engine(b), nmo_engine_block_target(b));
    return NMO_ENGINE_BR_OK;
}
