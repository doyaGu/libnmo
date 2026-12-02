/**
 * @file settings.c
 * @brief Light property and target setters from Lights.dll.
 */

#include "../../block_util.h"
#include "lights.h"

#include "engine/sdk/nmo_engine_light.h"
#include "object/nmo_class_ids.h"

static int finish_light_change(nmo_engine_block_t *block, nmo_object_id_t light)
{
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, light, 0);
    return NMO_ENGINE_BR_OK;
}

static int write_light_input(nmo_engine_block_t *block, nmo_engine_light_property_t property)
{
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t light = nmo_engine_block_target(block);
    if (!nmo_engine_light_get(engine, light, NULL)) return NMO_ENGINE_BR_OWNERERROR;

    /* Resolve the light for the write after evaluating the source. */
    size_t size = 0;
    const void *value = nmo_engine_block_input_data(block, 0, &size);
    if (value != NULL && size != 0) {
        nmo_engine_light_write(engine, light, property, value, size);
    }
    return finish_light_change(block, light);
}

static int bb_set_light_color(nmo_engine_block_t *block)
{
    return write_light_input(block, NMO_ENGINE_LIGHT_COLOR);
}

static int bb_set_light_attenuation(nmo_engine_block_t *block)
{
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t light = nmo_engine_block_target(block);
    nmo_engine_light_settings_t settings;
    if (!nmo_engine_light_get(engine, light, &settings)) return NMO_ENGINE_BR_OWNERERROR;

    static const nmo_engine_light_property_t terms[] = {
        NMO_ENGINE_LIGHT_CONSTANT_ATTENUATION,
        NMO_ENGINE_LIGHT_LINEAR_ATTENUATION,
        NMO_ENGINE_LIGHT_QUADRATIC_ATTENUATION,
    };
    /* Commit each coefficient before evaluating the next input. */
    for (int i = 0; i < 3; ++i) {
        nmo_engine_light_get(engine, light, &settings);
        const float value = bb_input_float(block, i, settings.attenuation[i]);
        nmo_engine_light_write(engine, light, terms[i], &value, sizeof(value));
    }
    return finish_light_change(block, light);
}

static int bb_set_linear_attenuation(nmo_engine_block_t *block)
{
    return write_light_input(block, NMO_ENGINE_LIGHT_LINEAR_ATTENUATION);
}

static int bb_set_quadratic_attenuation(nmo_engine_block_t *block)
{
    return write_light_input(block, NMO_ENGINE_LIGHT_QUADRATIC_ATTENUATION);
}

static int bb_set_light_range(nmo_engine_block_t *block)
{
    return write_light_input(block, NMO_ENGINE_LIGHT_RANGE);
}

static int bb_set_light_type(nmo_engine_block_t *block)
{
    return write_light_input(block, NMO_ENGINE_LIGHT_TYPE);
}

static int bb_set_specular_flag(nmo_engine_block_t *block)
{
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t light = nmo_engine_block_target(block);
    nmo_engine_light_settings_t settings;
    if (!nmo_engine_light_get(engine, light, &settings)) return NMO_ENGINE_BR_OWNERERROR;

    const int32_t value = bb_input_int(block, 0, settings.specular ? 1 : 0);
    nmo_engine_light_write(engine, light, NMO_ENGINE_LIGHT_SPECULAR, &value, sizeof(value));
    return finish_light_change(block, light);
}

static int bb_spot_light_properties(nmo_engine_block_t *block)
{
    /* Advance IO even when the target is invalid. */
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t light = nmo_engine_block_target(block);
    if (!nmo_engine_light_get(engine, light, NULL)) return NMO_ENGINE_BR_OWNERERROR;

    const float outer_cone = bb_input_float(block, 0, 0.87f);
    nmo_engine_light_write(engine, light, NMO_ENGINE_LIGHT_OUTER_CONE, &outer_cone, sizeof(outer_cone));
    const float falloff = bb_input_float(block, 1, 1.0f);
    nmo_engine_light_write(engine, light, NMO_ENGINE_LIGHT_FALLOFF, &falloff, sizeof(falloff));
    const float inner_cone = bb_input_float(block, 2, 0.7f);
    nmo_engine_light_write(engine, light, NMO_ENGINE_LIGHT_INNER_CONE, &inner_cone, sizeof(inner_cone));
    return finish_light_change(block, light);
}

static int bb_set_light_target(nmo_engine_block_t *block)
{
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t light = nmo_engine_block_target(block);
    if (!nmo_engine_light_get(engine, light, NULL)) return NMO_ENGINE_BR_OWNERERROR;

    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    nmo_object_id_t target = nmo_engine_block_get_input_object(block, 0);
    /* The block accepts the exact 3D Entity class. */
    if (nmo_engine_object_class(engine, target) != NMO_CID_3DENTITY) target = 0;
    nmo_engine_light_set_target(engine, light, target);
    nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, light, 0);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t settings_blocks[] = {
    {NMO_GUID_INIT(0x32115590, 0x78951230), "Set Light Color", bb_set_light_color, NULL, NULL},
    {NMO_GUID_INIT(0xd63d004d, 0xd54d8100), "Set Light Attenuation", bb_set_light_attenuation, NULL, NULL},
    {NMO_GUID_INIT(0x45895551, 0x59486677), "Set Linear Attenuation", bb_set_linear_attenuation, NULL, NULL},
    {NMO_GUID_INIT(0x0a0e0f18, 0x7a01ef09), "Set Quadratic Attenuation", bb_set_quadratic_attenuation, NULL, NULL},
    {NMO_GUID_INIT(0x22252552, 0x00200020), "Set Light Range", bb_set_light_range, NULL, NULL},
    {NMO_GUID_INIT(0x32165a2f, 0x70000000), "Set Light Type", bb_set_light_type, NULL, NULL},
    {NMO_GUID_INIT(0x1ae11f1a, 0x1a1e1f11), "Set Specular Flag", bb_set_specular_flag, NULL, NULL},
    {NMO_GUID_INIT(0x01ed010b, 0x01fd010b), "Spot Light Properties", bb_spot_light_properties, NULL, NULL},
    {NMO_GUID_INIT(0x02580258, 0x02580258), "Set Light Target", bb_set_light_target, NULL, NULL},
};

nmo_status_t bb_virtools_register_light_settings(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, settings_blocks, sizeof(settings_blocks) / sizeof(settings_blocks[0]));
}
