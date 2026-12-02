/**
 * @file sprite.c
 * @brief Light Sprite and its load and visibility callbacks.
 */

#include "../../block_util.h"
#include "lights.h"

#include "engine/sdk/nmo_engine_light.h"
#include "engine/sdk/nmo_engine_material.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "object/nmo_object_enum_defs.h"

#include <stddef.h>
#include <string.h>

typedef struct light_sprite {
    nmo_object_id_t sprite, material;
    uint32_t on;
} light_sprite_t;

static bool read_sprite_local(const nmo_engine_block_t *block, light_sprite_t *local)
{
    size_t size;
    const void *value = nmo_engine_block_local_data(block, 0, &size, NULL);
    if (value == NULL || size < sizeof(*local)) return false;
    memcpy(local, value, sizeof(*local));
    return true;
}

static void set_sprite_on(nmo_engine_block_t *block, uint32_t on)
{
    nmo_engine_block_set_local_bytes(block, 0, offsetof(light_sprite_t, on), &on, sizeof(on));
}

static int bb_light_sprite(nmo_engine_block_t *block)
{
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t owner = nmo_engine_block_owner(block);
    light_sprite_t local = {0};
    bool has_local = read_sprite_local(block, &local);
    nmo_engine_light_settings_t light;
    nmo_engine_entity_handle_t sprite;
    if (!nmo_engine_light_get(engine, owner, &light) || !has_local ||
        !nmo_engine_entity_handle(engine, local.sprite, &sprite)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    if (local.on == 0) set_sprite_on(block, 1);

    if (bb_input_active(block, 0)) {
        bb_deactivate_input(block, 0);
        bb_activate_output(block, 0);
        if (nmo_engine_material_prepare(engine, local.material) &&
            nmo_engine_material_set_texture(engine, local.material,
                                            nmo_engine_block_get_input_object(block, 0)) &&
            nmo_engine_light_get(engine, owner, &light)) {
            /* The material uses an opaque color quantized through packed ARGB. */
            light.color.a = 1.0f;
            const nmo_color_t diffuse = nmo_color_quantize_truncated(light.color);
            nmo_engine_material_set_colors(engine, local.material, &diffuse, NULL);
        }
        if (!nmo_engine_light_get(engine, owner, &light)) return NMO_ENGINE_BR_PARAMETERERROR;
        const float range = light.range;
        const float side = range * bb_input_float(block, 1, 0.1f);
        if (!read_sprite_local(block, &local)) return NMO_ENGINE_BR_PARAMETERERROR;
        nmo_engine_sprite3d_set_size(engine, local.sprite, (nmo_vector2_t){side, side});
    }
    float position[3];
    if (nmo_engine_block_entity_position(block, owner, 0, position) == NMO_OK) {
        nmo_engine_block_set_entity_position(block, local.sprite, 0, position, false);
    }
    nmo_engine_object_set_visible(engine, local.sprite, true);
    if (!bb_input_active(block, 1)) return NMO_ENGINE_BR_ACTIVATENEXTFRAME;

    bb_deactivate_input(block, 1);
    bb_activate_output(block, 0);
    nmo_engine_object_set_visible(engine, local.sprite, false);
    set_sprite_on(block, 0);
    return NMO_ENGINE_BR_OK;
}

static int cb_light_sprite(nmo_engine_block_t *block, uint32_t message)
{
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    if (message == NMO_ENGINE_MSG_LOAD) {
        const nmo_object_id_t sprite = nmo_engine_sprite3d_create(engine, "DOL Sprite3D");
        const nmo_object_id_t material = nmo_engine_material_create(engine, "DOL Material");
        const light_sprite_t local = {.sprite = sprite, .material = material};
        nmo_engine_block_set_local_value(block, 0, &local, sizeof(local));
        const nmo_color_t diffuse = {0.0f, 0.0f, 0.0f, 0.9f};
        const nmo_color_t specular = {0.0f, 0.0f, 0.0f, 1.0f};
        if (nmo_engine_material_set_blending(engine, material, true, VXBLEND_ONE, VXBLEND_ONE, false)) {
            nmo_engine_material_set_colors(engine, material, &diffuse, &specular);
        }
        nmo_engine_sprite3d_set_material(engine, sprite, material);
        nmo_engine_object_set_visible(engine, sprite, false);
    } else if (message == NMO_ENGINE_MSG_PAUSE || message == NMO_ENGINE_MSG_RESET ||
               message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        light_sprite_t local;
        if (read_sprite_local(block, &local)) {
            nmo_engine_object_set_visible(engine, local.sprite, false);
        }
    }
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t sprite_blocks[] = {
    {NMO_GUID_INIT(0x4def3319, 0x075b5cc8), "Light Sprite", bb_light_sprite, cb_light_sprite, NULL},
};

nmo_status_t bb_virtools_register_light_sprite(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, sprite_blocks, sizeof(sprite_blocks) / sizeof(sprite_blocks[0]));
}
