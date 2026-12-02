/** @file slot_playback.c Shared texture and sprite movie playback. */

#include "slot_playback.h"

#include "../block_util.h"
#include "engine/sdk/nmo_engine_bitmap.h"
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
