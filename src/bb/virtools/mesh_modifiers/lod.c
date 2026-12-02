/** @file lod.c Level-of-detail manager and attribute blocks. */

#include "mesh_modifiers.h"

#include "engine/sdk/nmo_engine_lod.h"

static const nmo_engine_lod_flag_t lod_flags[] = {NMO_ENGINE_LOD_MULTI_MESH, NMO_ENGINE_LOD_ANIMATION,
                                                  NMO_ENGINE_LOD_PATCH_MESH, NMO_ENGINE_LOD_ALPHA};

static int bb_lod_manager_options(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!nmo_engine_lod_get(engine, NULL)) {
        return NMO_ENGINE_BR_OK;
    }
    if (nmo_engine_block_input_parameter_count(b) > 0 && nmo_engine_block_input_parameter_enabled(b, 0)) {
        nmo_engine_lod_set_active(engine, bb_input_int(b, 0, 1) != 0);
    }
    if (nmo_engine_block_input_parameter_count(b) > 1 && nmo_engine_block_input_parameter_enabled(b, 1)) {
        nmo_engine_lod_set_factor(engine, bb_input_float(b, 1, 1.0f));
    }
    if (nmo_engine_block_input_parameter_count(b) > 2 && nmo_engine_block_input_parameter_enabled(b, 2)) {
        nmo_engine_lod_set_build_normals(engine, bb_input_int(b, 2, 0) != 0);
    }
    nmo_engine_lod_settings_t settings = {0};
    nmo_engine_lod_get(engine, &settings);
    bb_set_output_int(b, 0, settings.active);
    bool normals = settings.build_normals;
    nmo_engine_lod_get(engine, &settings);
    bb_set_output_float(b, 1, settings.factor);
    bb_set_output_int(b, 2, normals);
    return NMO_ENGINE_BR_OK;
}

static int bb_set_lod_attribute(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t entity = nmo_engine_block_target(b);
    if (!is_3d_entity(engine, entity) || !nmo_engine_lod_get(engine, NULL)) {
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    if (!nmo_engine_lod_prepare_object(engine, entity)) {
        return NMO_ENGINE_BR_OK;
    }
    int pins = nmo_engine_block_input_parameter_count(b);
    for (int i = 0; i < 4 && i < pins; i++) {
        if (nmo_engine_block_input_parameter_enabled(b, i)) {
            nmo_engine_lod_set_object_flag(engine, entity, lod_flags[i], bb_input_int(b, i, 0) != 0);
        }
    }
    const float defaults[] = {0.4f, 0.01f, 1.0f, 0.03f, 0.1f, 0.05f};
    for (int i = 0; i < 6 && 4 + i < pins; i++) {
        if (nmo_engine_block_input_parameter_enabled(b, 4 + i)) {
            nmo_engine_lod_set_object_value(engine, entity, (nmo_engine_lod_value_t)i,
                                            bb_input_float(b, 4 + i, defaults[i]));
        }
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_get_lod_attribute(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t entity = nmo_engine_block_target(b);
    if (!is_3d_entity(engine, entity) || !nmo_engine_lod_get(engine, NULL)) {
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 0);
    nmo_engine_lod_options_t options;
    if (!nmo_engine_lod_get_object(engine, entity, &options)) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    bb_activate_output(b, 0);
    for (int i = 0; i < 4; i++) {
        nmo_engine_lod_get_object(engine, entity, &options);
        bb_set_output_int(b, i, (options.flags & lod_flags[i]) != 0);
    }
    nmo_engine_lod_get_object(engine, entity, &options);
    const float values[] = {options.screen_mag, options.screen_min,       options.faces_mag,
                            options.faces_min,  options.alpha_screen_mag, options.alpha_screen_min};
    for (int i = 0; i < 6; i++) {
        bb_set_output_float(b, 4 + i, values[i]);
    }
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t mesh_lod_blocks[] = {
    {NMO_GUID_INIT(0x2b557187, 0x02027baf), "LOD Manager Options", bb_lod_manager_options, NULL, NULL},
    {NMO_GUID_INIT(0x0d360136, 0x63d0633b), "Set LOD Attribute", bb_set_lod_attribute, NULL, NULL},
    {NMO_GUID_INIT(0x62bf39fa, 0x53e264c6), "Get LOD Attribute", bb_get_lod_attribute, NULL, NULL},
};

nmo_status_t bb_virtools_register_mesh_lod(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, mesh_lod_blocks, sizeof(mesh_lod_blocks) / sizeof(mesh_lod_blocks[0]));
}
