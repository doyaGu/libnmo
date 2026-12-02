/** @file bitmaps.c Bitmap editing blocks. */

#include "../../block_util.h"
#include "materials.h"

#include "engine/sdk/nmo_engine_bitmap.h"
#include "type/nmo_type_guids.h"

static int bb_write_in_texture(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!nmo_engine_bitmap_exists(engine, nmo_engine_block_target(b))) return NMO_ENGINE_BR_OWNERERROR;
    nmo_vector2_t uv = {0};
    nmo_color_t color = {0};
    nmo_engine_block_get_input_value(b, 0, &uv, sizeof(uv));
    nmo_engine_block_get_input_value(b, 1, &color, sizeof(color));
    int32_t size = bb_input_int(b, 2, 1);
    nmo_object_id_t pen = nmo_engine_block_get_input_object(b, 3);
    int32_t mode = bb_input_int(b, 4, 0);
    nmo_object_id_t texture = nmo_engine_block_target(b);
    if (nmo_engine_bitmap_paint(engine, texture, &uv, &color, size, pen, mode)) {
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, texture, 0);
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_change_texture_size(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t texture = nmo_engine_block_target(b);
    if (!nmo_engine_bitmap_exists(engine, texture)) return NMO_ENGINE_BR_OWNERERROR;
    nmo_vector2_t size = {64.0f, 64.0f};
    nmo_engine_block_get_input_value(b, 0, &size, sizeof(size));
    bool clear = bb_input_int(b, 1, 1) != 0;
    if (!(size.x >= 0.0f && size.x < 2147483648.0f && size.y >= 0.0f && size.y < 2147483648.0f))
        return NMO_ENGINE_BR_PARAMETERERROR;
    nmo_engine_bitmap_resize_power_of_two(engine, texture, (int32_t)size.x, (int32_t)size.y, clear);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, texture, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_set_mipmap_texture(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t texture = nmo_engine_block_get_input_object(b, 0);
    if (!nmo_engine_bitmap_exists(engine, texture)) return NMO_ENGINE_BR_OWNERERROR;
    int32_t width, height;
    nmo_engine_bitmap_prepare_user_mipmaps(engine, texture, &width, &height);
    int32_t count = nmo_engine_block_input_parameter_count(b);
    for (int32_t i = 1; i < count; ++i) {
        nmo_object_id_t level = nmo_engine_block_get_input_object(b, i);
        if (!nmo_engine_bitmap_exists(engine, level)) return NMO_ENGINE_BR_OK;
        width >>= 1;
        height >>= 1;
        if (!nmo_engine_bitmap_copy_mipmap(engine, texture, (size_t)(i - 1), level, width, height))
            return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_bitmap_mipmaps_changed(engine, texture);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, texture, 0);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t material_bitmaps_blocks[] = {
    {NMO_GUID_INIT(0x1d57024d, 0x7c064238), "Write In Texture", bb_write_in_texture, NULL, NULL},
    {NMO_GUID_INIT(0x7a7c4d7b, 0x468d0f33), "Change Texture Size", bb_change_texture_size, NULL, NULL},
    {NMO_GUID_INIT(0x6e407fcf, 0x0eff06a5), "Set MipMap Texture", bb_set_mipmap_texture, NULL, NULL},
};

nmo_status_t bb_virtools_register_material_bitmaps(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, material_bitmaps_blocks,
                              sizeof(material_bitmaps_blocks) / sizeof(material_bitmaps_blocks[0]));
}
