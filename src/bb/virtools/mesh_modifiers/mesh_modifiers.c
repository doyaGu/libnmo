/** @file mesh_modifiers.c Entity mesh selection and component edits. */

#include "mesh_modifiers.h"

#include "core/nmo_color.h"
#include "engine/sdk/nmo_engine_lod.h"

static int bb_select_mesh(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t entity = nmo_engine_block_target(b);
    if (!is_3d_entity(nmo_engine_block_engine(b), entity)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t mesh = nmo_engine_block_get_input_object(b, 0);
    bool add = bb_input_int(b, 1, 1) != 0;
    nmo_engine_entity_select_mesh(nmo_engine_block_engine(b), entity, mesh, add);
    return NMO_ENGINE_BR_OK;
}

static int bb_add_mesh(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t entity = nmo_engine_block_target(b);
    if (!is_3d_entity(nmo_engine_block_engine(b), entity)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_entity_add_mesh(nmo_engine_block_engine(b), entity, nmo_engine_block_get_input_object(b, 0));
    return NMO_ENGINE_BR_OK;
}

static int bb_remove_mesh(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t entity = nmo_engine_block_target(b);
    if (!is_3d_entity(engine, entity)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_entity_remove_mesh(engine, entity, nmo_engine_block_get_input_object(b, 0));
    return NMO_ENGINE_BR_OK;
}

/* Change the mesh coordinates while keeping their world positions. */
static int bb_change_referential(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t entity = nmo_engine_block_target(b);
    nmo_engine_entity_handle_t handle;
    if (!nmo_engine_entity_handle(engine, entity, &handle)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t ref = nmo_engine_block_get_input_object(b, 0);
    if (nmo_engine_entity_resolve(engine, handle) != 0) {
        nmo_engine_entity_change_referential(engine, entity, ref);
    }
    return NMO_ENGINE_BR_OK;
}

/* Target a mesh directly, preparing its runtime geometry before evaluating edit inputs. */
static nmo_object_id_t mesh_target(nmo_engine_block_t *b)
{
    nmo_object_id_t mesh = nmo_engine_block_target(b);
    return nmo_engine_mesh_prepare(nmo_engine_block_engine(b), mesh) ? mesh : 0;
}

static int bb_invert_winding(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t mesh = mesh_target(b);
    if (mesh == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_mesh_invert_winding(nmo_engine_block_engine(b), mesh);
    return NMO_ENGINE_BR_OK;
}

/* Material is applied before the vertex indices are evaluated. */
static int bb_set_face_properties(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t mesh = mesh_target(b);
    if (mesh == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t face = bb_input_int(b, 0, 0);
    int32_t material = 0;
    if (nmo_engine_block_get_input_value(b, 1, &material, sizeof(material)) == NMO_OK) {
        nmo_engine_mesh_set_face_material(engine, mesh, face, nmo_engine_block_get_input_object(b, 1));
    }
    nmo_vector_t vertices = {0};
    if (nmo_engine_block_get_input_value(b, 2, &vertices, sizeof(vertices)) == NMO_OK) {
        nmo_engine_mesh_set_face_vertices(engine, mesh, face, &vertices);
    }
    return NMO_ENGINE_BR_OK;
}

/* Apply each attribute before evaluating the next input. */
static int bb_set_vertex_properties(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t mesh = mesh_target(b);
    if (mesh == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t vertex = bb_input_int(b, 0, 0);
    if (vertex < 0 || vertex >= nmo_engine_mesh_vertex_count(engine, mesh)) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_vector_t v = {0};
    if (nmo_engine_block_get_input_value(b, 1, &v, sizeof(v)) == NMO_OK) {
        nmo_engine_mesh_set_vertex_position(engine, mesh, vertex, &v);
    }
    if (nmo_engine_mesh_is_prelit(engine, mesh)) {
        nmo_color_t color = {0};
        if (nmo_engine_block_get_input_value(b, 3, &color, sizeof(color)) == NMO_OK) {
            nmo_engine_mesh_set_vertex_color(engine, mesh, vertex, nmo_color_to_argb32_truncated(&color),
                                             false);
        }
        if (nmo_engine_block_get_input_value(b, 4, &color, sizeof(color)) == NMO_OK) {
            nmo_engine_mesh_set_vertex_color(engine, mesh, vertex, nmo_color_to_argb32_truncated(&color),
                                             true);
        }
    } else if (nmo_engine_block_get_input_value(b, 2, &v, sizeof(v)) == NMO_OK) {
        nmo_engine_mesh_set_vertex_normal(engine, mesh, vertex, &v);
    }
    nmo_vector2_t uv = {0};
    if (nmo_engine_block_get_input_value(b, 5, &uv, sizeof(uv)) == NMO_OK) {
        int32_t channel = bb_input_int(b, 6, -1);
        nmo_engine_mesh_set_vertex_uv(engine, mesh, vertex, channel, &uv);
    }
    nmo_engine_mesh_vertex_attributes_changed(engine, mesh);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t mesh_selection_blocks[] = {
    {NMO_GUID_INIT(0x43890176, 0x58b2244e), "Select Mesh", bb_select_mesh, NULL, NULL},
    {NMO_GUID_INIT(0x7a1d593e, 0x12c5648d), "Add Mesh", bb_add_mesh, NULL, NULL},
    {NMO_GUID_INIT(0x0002145e, 0x6e1b2592), "Remove Mesh", bb_remove_mesh, NULL, NULL},
    {NMO_GUID_INIT(0x5f6428f2, 0x04e55c7a), "Change Referential", bb_change_referential, NULL, NULL},
    {NMO_GUID_INIT(0x31ce61cd, 0x69a44beb), "Invert Winding", bb_invert_winding, NULL, NULL},
    {NMO_GUID_INIT(0x1d8e2716, 0x64f47239), "Set Face Properties", bb_set_face_properties, NULL, NULL},
    {NMO_GUID_INIT(0x696353b2, 0x40667087), "Set Vertex Properties", bb_set_vertex_properties, NULL, NULL},
};

static nmo_status_t register_mesh_selection(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, mesh_selection_blocks,
                              sizeof(mesh_selection_blocks) / sizeof(mesh_selection_blocks[0]));
}

nmo_status_t bb_virtools_register_mesh_modifiers(nmo_engine_t *engine)
{
    nmo_status_t status = nmo_engine_lod_register(engine);
    if (status == NMO_OK) {
        status = register_mesh_selection(engine);
    }
    if (status == NMO_OK) {
        status = bb_virtools_register_mesh_deformers(engine);
    }
    if (status == NMO_OK) {
        status = bb_virtools_register_mesh_morphers(engine);
    }
    if (status == NMO_OK) {
        status = bb_virtools_register_mesh_geometry(engine);
    }
    if (status == NMO_OK) {
        status = bb_virtools_register_mesh_lod(engine);
    }
    return status;
}
