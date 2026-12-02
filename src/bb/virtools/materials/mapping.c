/** @file mapping.c UV mapping and render effects. */

#include "../../block_util.h"
#include "materials.h"

#include "core/nmo_allocator_util.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "engine/sdk/nmo_engine_mesh.h"

static bool is_entity(nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_engine_entity_handle_t handle;
    return nmo_engine_entity_handle(engine, id, &handle);
}

static nmo_vector2_t uv_tile(nmo_engine_block_t *b, int pin)
{
    nmo_vector2_t tile = {1.0f, 1.0f};
    nmo_engine_block_get_input_value(b, pin, &tile, sizeof(tile));
    return tile;
}

static int map_uv(nmo_engine_block_t *b, nmo_engine_uv_mapping_t mapping)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t entity = nmo_engine_block_target(b);
    bool live = is_entity(engine, entity);
    nmo_object_id_t reference = 0;
    if (mapping == NMO_ENGINE_UV_CYLINDRICAL) {
        reference = nmo_engine_block_get_input_object(b, 1);
        if (!is_entity(engine, reference)) return NMO_ENGINE_BR_OWNERERROR;
    }
    if (!live) return NMO_ENGINE_BR_OWNERERROR;
    nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, entity);
    if (!nmo_engine_mesh_prepare(engine, mesh))
        return mapping == NMO_ENGINE_UV_CYLINDRICAL ? NMO_ENGINE_BR_OWNERERROR : NMO_ENGINE_BR_OK;
    int32_t channel = bb_input_int(b, 0, -1);
    if (nmo_engine_mesh_uv_count(engine, mesh, channel) == 0) return NMO_ENGINE_BR_OK;

    if (mapping == NMO_ENGINE_UV_PLANAR) reference = nmo_engine_block_get_input_object(b, 1);
    nmo_vector2_t tile = uv_tile(b, 2);
    bool limit = mapping == NMO_ENGINE_UV_PLANAR ? channel >= 0 && bb_local_int(b, 0, 0) != 0
                                                 : bb_input_int(b, 3, 1) != 0;
    if (mapping == NMO_ENGINE_UV_SPHERICAL) reference = nmo_engine_block_get_input_object(b, 1);
    nmo_engine_mesh_map_uv(engine, mesh, channel, entity, reference, &tile, mapping, limit);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, mesh, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_cylindrical_mapping(nmo_engine_block_t *b)
{
    return map_uv(b, NMO_ENGINE_UV_CYLINDRICAL);
}

static int bb_spherical_mapping(nmo_engine_block_t *b)
{
    return map_uv(b, NMO_ENGINE_UV_SPHERICAL);
}

static int bb_planar_mapping(nmo_engine_block_t *b)
{
    return map_uv(b, NMO_ENGINE_UV_PLANAR);
}

static int bb_copy_mapping(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t mesh = nmo_engine_block_target(b);
    if (!nmo_engine_mesh_prepare(engine, mesh)) return NMO_ENGINE_BR_OWNERERROR;
    int32_t dest_channel = bb_input_int(b, 0, -1);
    nmo_object_id_t source = nmo_engine_block_get_input_object(b, 1);
    if (!nmo_engine_mesh_prepare(engine, source)) return NMO_ENGINE_BR_PARAMETERERROR;
    int32_t source_channel = bb_input_int(b, 2, -1);
    nmo_vector2_t tile = uv_tile(b, 3);
    nmo_engine_mesh_copy_uv(engine, mesh, dest_channel, source, source_channel, &tile);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, mesh, 0);
    return NMO_ENGINE_BR_OK;
}

/* The block stores the original UV pairs and the elapsed phase in its locals. */
static int bb_texture_sine(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_vector2_t amplitude = {bb_input_float(b, 0, 0.1f), bb_input_float(b, 1, 0.1f)};
    float velocity = bb_input_float(b, 2, 1.0f);
    nmo_object_id_t mesh = nmo_engine_block_owner(b);
    bool editable = nmo_engine_mesh_prepare(engine, mesh);
    int32_t channel = bb_input_int(b, 3, -1);
    if (!editable || (channel != -1 && !nmo_engine_mesh_has_channel(engine, mesh, channel))) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    int32_t count = nmo_engine_mesh_uv_count(engine, mesh, channel);
    size_t size;
    const void *saved = nmo_engine_block_local_data(b, 0, &size, NULL);
    uint8_t unused;
    if (size / sizeof(nmo_vector2_t) < (size_t)count &&
        nmo_engine_block_get_local_value(b, 0, &unused, 0) == NMO_OK) {
        size_t bytes = (size_t)count * sizeof(nmo_vector2_t);
        nmo_allocator_t *alloc = nmo_engine_host_allocator(engine);
        nmo_vector2_t *capture = (nmo_vector2_t *)nmo_alloc(alloc, bytes, 0u);
        if (capture != NULL && nmo_engine_mesh_read_base_uv(engine, mesh, capture, (size_t)count))
            nmo_engine_block_set_local_value(b, 0, capture, bytes);
        nmo_free(alloc, capture);
        saved = nmo_engine_block_local_data(b, 0, &size, NULL);
    }
    float time = bb_local_float(b, 1, 0.0f);
    nmo_engine_mesh_sway_uv(engine, mesh, channel, saved, size, &amplitude, time, velocity);
    time += nmo_engine_block_delta_time(b) * 0.001f;
    if (time * velocity > 6.2831855f) time -= 6.2831855f / velocity;
    nmo_engine_block_set_local_value(b, 1, &time, sizeof(time));
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, mesh, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_environment_mapping(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) return NMO_ENGINE_BR_OWNERERROR;
    int32_t channel = bb_input_int(b, 0, -1);
    uint32_t options = (uint32_t)bb_input_int(b, 1, 0);
    nmo_object_id_t referential = nmo_engine_block_get_input_object(b, 2);
    bool legacy = nmo_engine_block_version(b) < 0x00010005u;
    nmo_engine_block_queue_environment_mapping(b, target, channel, options, referential, legacy);
    return NMO_ENGINE_BR_OK;
}

static nmo_rect_t screen_uv_rect(nmo_engine_block_t *b)
{
    nmo_rect_t rect = {0.0f, 0.0f, 1.0f, 1.0f};
    nmo_engine_block_get_input_value(b, 1, &rect, sizeof(rect));
    return rect;
}

static void screen_mapping_draw(nmo_engine_block_t *b, nmo_object_id_t entity)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t id = nmo_engine_entity_mesh_id(engine, entity);
    nmo_engine_mesh_t mesh;
    if (!is_entity(engine, entity) || id == 0 || !nmo_engine_mesh(engine, id, &mesh) ||
        mesh.vertices == NULL || mesh.indices == NULL)
        return;
    nmo_rect_t rect = screen_uv_rect(b);
    float rotation = bb_input_float(b, 2, 0.0f);
    nmo_engine_draw_screen_mapped_mesh(engine, entity, &rect, rotation);
}

static bool screen_mapping_force(nmo_engine_block_t *b, nmo_object_id_t target)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t id = nmo_engine_entity_mesh_id(engine, target);
    nmo_engine_mesh_t mesh;
    if (id == 0 || !nmo_engine_mesh(engine, id, &mesh)) return true;
    if (!nmo_engine_mesh_has_single_material(engine, id)) {
        nmo_engine_console_write(
            engine, "There must be only one material for disabling perspective correction", true);
        return false;
    }
    nmo_engine_block_set_entity_draw(b, target, screen_mapping_draw);
    bb_set_local_int(b, 1, 1);
    return true;
}

static void screen_mapping_unforce(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (bb_local_int(b, 1, 0) != 0 && target != 0) {
        nmo_engine_block_set_entity_draw(b, target, NULL);
        bb_set_local_int(b, 1, 0);
    }
}

/* The callback: the load (and a settings edit) forces the render with Disable Perspective
   Correction, or stops it without; Pause, Reset, the script's deactivation and a new scene
   the script is not active in stop it */
static int cb_screen_mapping(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD || message == NMO_ENGINE_MSG_ATTACH ||
        message == NMO_ENGINE_MSG_SETTINGSEDITED) {
        if (bb_local_int(b, 0, 0) == 0) {
            screen_mapping_unforce(b);
            return NMO_ENGINE_BR_OK;
        }
        if (bb_local_int(b, 1, 0) != 0) {
            return NMO_ENGINE_BR_OK;
        }
        nmo_object_id_t target = nmo_engine_block_target(b);
        if (target == 0) {
            return NMO_ENGINE_BR_OWNERERROR;
        }
        return screen_mapping_force(b, target) ? NMO_ENGINE_BR_OK : NMO_ENGINE_BR_GENERICERROR;
    }
    if (message == NMO_ENGINE_MSG_DETACH || message == NMO_ENGINE_MSG_PAUSE ||
        message == NMO_ENGINE_MSG_RESET || message == NMO_ENGINE_MSG_DEACTIVATESCRIPT ||
        (message == NMO_ENGINE_MSG_NEWSCENE &&
         !nmo_engine_parent_script_is_active(nmo_engine_block_engine(b), nmo_engine_block_id(b)))) {
        screen_mapping_unforce(b);
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_screen_mapping(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (!is_entity(engine, target)) return NMO_ENGINE_BR_OWNERERROR;
    nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, target);
    if (mesh == 0 || bb_local_int(b, 1, 0) != 0) return NMO_ENGINE_BR_OK;
    if (bb_local_int(b, 0, 0) != 0)
        return screen_mapping_force(b, target) ? NMO_ENGINE_BR_OK : NMO_ENGINE_BR_GENERICERROR;
    nmo_engine_uv_projection_t projection;
    if (!nmo_engine_mesh_prepare(engine, mesh) ||
        !nmo_engine_entity_uv_projection(engine, target, &projection))
        return NMO_ENGINE_BR_OK;
    nmo_rect_t rect = screen_uv_rect(b);
    float rotation = bb_input_float(b, 2, 0.0f);
    int32_t channel = bb_input_int(b, 0, -1);
    nmo_engine_mesh_map_screen_uv(engine, mesh, channel, &projection, &rect, rotation);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, mesh, 0);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t material_mapping_blocks[] = {
    {NMO_GUID_INIT(0x770a5fc9, 0x7bbe2aed), "Cylindrical Mapping", bb_cylindrical_mapping, NULL, NULL},
    {NMO_GUID_INIT(0x5e40778e, 0x44f36cf3), "Spherical Mapping", bb_spherical_mapping, NULL, NULL},
    {NMO_GUID_INIT(0x2a6a3fa3, 0x3280407d), "Planar Mapping", bb_planar_mapping, NULL, NULL},
    {NMO_GUID_INIT(0x086a487c, 0x3cd44acb), "Copy Mapping", bb_copy_mapping, NULL, NULL},
    {NMO_GUID_INIT(0x4fe0646e, 0x7e0635c9), "Texture Sine", bb_texture_sine, NULL, NULL},
};

nmo_status_t bb_virtools_register_material_mapping(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, material_mapping_blocks,
                              sizeof(material_mapping_blocks) / sizeof(material_mapping_blocks[0]));
}

static const nmo_engine_block_desc_t material_projection_blocks[] = {
    {NMO_GUID_INIT(0x10d1c997, 0x99dabef4), "Environment Mapping", bb_environment_mapping, NULL, NULL},
    {NMO_GUID_INIT(0x58ef12ca, 0x26805940), "Screen Mapping", bb_screen_mapping, cb_screen_mapping, NULL},
};

nmo_status_t bb_virtools_register_material_projection(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, material_projection_blocks,
                              sizeof(material_projection_blocks) / sizeof(material_projection_blocks[0]));
}
