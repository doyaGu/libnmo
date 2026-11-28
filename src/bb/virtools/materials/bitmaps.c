/** @file bitmaps.c Bitmap editing and slot playback blocks. */

#include "../../block_util.h"
#include "materials.h"

#include "engine/nmo_engine_bitmap.h"
#include "type/nmo_type_guids.h"

#include <stdlib.h>

/*
 * Movie Player (MoviePlayer): the target texture's slots from Starting Slot
 * to Ending Slot (all of them when both are 0) over Duration, Synchro Out at
 * each new slot, One Loop Played at the end of each pass. Visuals' Sprite
 * Movie Player does the same with a sprite's.
 */
int virtools_movie_player(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t target = nmo_engine_block_target(b);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!nmo_engine_bitmap_exists(engine, target)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    float duration = 5000.0f;
    if (nmo_guid_equals(nmo_engine_block_input_parameter_type(b, 0), CKPGUID_INT)) {
        duration = (float)bb_input_int(b, 0, 5000); /* back compatibility */
    } else {
        duration = bb_input_float(b, 0, 5000.0f);
    }
    if (duration == 0.0f) {
        return NMO_ENGINE_BR_OK;
    }
    int32_t capacity = nmo_engine_bitmap_slot_count(engine, target);
    if (capacity == 0) {
        return NMO_ENGINE_BR_OK;
    }
    int32_t start = bb_input_int(b, 2, 0);
    start = start < 0 ? 0 : start > capacity - 1 ? capacity : start;
    int32_t end = bb_input_int(b, 3, 0);
    end = end < 0 ? 0 : end > capacity - 1 ? capacity : end;
    int32_t slots = start == 0 && end == 0 ? capacity : abs(end - start);
    float rate = (float)slots / duration;

    float time = 0.0f;
    int32_t old_slot = -1;
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
    } else {
        nmo_engine_block_get_local_value(b, 0, &time, sizeof(time));
        old_slot = (int32_t)(time * rate);
        time += nmo_engine_block_delta_time(b);
    }
    if (time >= duration) {
        bb_activate_output(b, 1);
        if (bb_input_int(b, 1, 1) == 0) {
            return NMO_ENGINE_BR_OK;
        }
        do {
            time -= duration;
        } while (time >= duration);
    }
    nmo_engine_block_set_local_value(b, 0, &time, sizeof(time));
    int32_t new_slot = (int32_t)(time * rate);
    if (new_slot != old_slot) {
        int32_t slot = start <= end ? start + new_slot : start - 1 - new_slot;
        nmo_engine_bitmap_set_slot(engine, target, slot);
        nmo_engine_block_set_output_value(b, 0, &slot, sizeof(slot));
        bb_activate_output(b, 0);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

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
