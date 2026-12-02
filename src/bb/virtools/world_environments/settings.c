/**
 * @file settings.c
 * @brief Background, fog and ambient light blocks from WorldEnvironments.dll.
 */

#include "../../block_util.h"
#include "world_environments.h"

#include "core/nmo_color.h"
#include "engine/sdk/nmo_engine_environment.h"
#include "object/nmo_object_enum_defs.h"

static void advance_io(nmo_engine_block_t *block)
{
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
}

static int bb_set_background_color(nmo_engine_block_t *block)
{
    advance_io(block);
    nmo_color_t color = {.a = 1.0f};
    nmo_engine_block_get_input_value(block, 0, &color, sizeof(color));
    nmo_engine_render_set_background_color(nmo_engine_block_engine(block), nmo_color_to_argb32(&color));
    nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, 0, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_set_fog(nmo_engine_block_t *block)
{
    advance_io(block);
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    const bool legacy = nmo_engine_block_version(block) != 0x00020000u &&
                        nmo_engine_block_local_parameter_count(block) == 0;
    int32_t mode = bb_input_int(block, 0, 0);
    float start = bb_input_float(block, 1, 0.0f);
    float end = bb_input_float(block, 2, 10.0f);
    if (legacy) {
        mode = mode != 0 ? VXFOG_LINEAR : 0;
        start *= 2.8f;
        end *= 2.8f;
    }
    nmo_color_t color = {.a = 1.0f};
    nmo_engine_block_get_input_value(block, 4, &color, sizeof(color));
    color.a = 1.0f;

    /* A density operation can observe the new mode and distances. */
    nmo_engine_render_set_fog_range(engine, mode, start, end);
    const float density = bb_input_float(block, 3, 1.0f);
    nmo_engine_render_set_fog_appearance(engine, density, nmo_color_to_argb32(&color));
    nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, 0, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_set_background_image(nmo_engine_block_t *block)
{
    advance_io(block);
    nmo_object_id_t texture = nmo_engine_block_get_input_object(block, 0);
    nmo_engine_render_set_background_texture(nmo_engine_block_engine(block), texture);
    nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, 0, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_set_background_material(nmo_engine_block_t *block)
{
    advance_io(block);
    nmo_object_id_t material = nmo_engine_block_get_input_object(block, 0);
    if (nmo_engine_render_set_background_material(nmo_engine_block_engine(block), material)) {
        nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, 0, 0);
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_set_ambient_light_color(nmo_engine_block_t *block)
{
    advance_io(block);
    nmo_color_t color = {0};
    nmo_engine_block_get_input_value(block, 0, &color, sizeof(color));
    color.a = 1.0f;
    nmo_engine_render_set_ambient_light(nmo_engine_block_engine(block), nmo_color_to_argb32_fixed(&color));
    nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, 0, 0);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t settings_blocks[] = {
    {NMO_GUID_INIT(0xf5faaaaa, 0xfdd5bd00), "Set Background Color", bb_set_background_color, NULL, NULL},
    {NMO_GUID_INIT(0x151aaaaa, 0xffd5bdbc), "Set Fog", bb_set_fog, NULL, NULL},
    {NMO_GUID_INIT(0x1254d1ce, 0x001d0a58), "Set Background Image", bb_set_background_image, NULL, NULL},
    {NMO_GUID_INIT(0xddccefec, 0xd010c102), "Set Background Material", bb_set_background_material, NULL,
     NULL},
    {NMO_GUID_INIT(0x136b3f22, 0x0dc12786), "Set Ambient Light Color", bb_set_ambient_light_color, NULL,
     NULL},
};

nmo_status_t bb_virtools_register_environment_settings(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, settings_blocks, sizeof(settings_blocks) / sizeof(settings_blocks[0]));
}
