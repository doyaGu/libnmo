/**
 * @file animation_sync.c
 * @brief Animation frame markers and their messages.
 */

#include "../../block_util.h"
#include "characters.h"

#include "core/nmo_utils.h"
#include "engine/sdk/nmo_engine_animation.h"
#include "engine/sdk/nmo_engine_character.h"
#include "object/nmo_object_enum_defs.h"

#include <math.h>
#include <string.h>

/* Validate the whole buffer before rebuilding IDs or sending any messages.
 * Accept payload and total byte counts: the CREATE callback's empty buffer
 * is [4,0]. Sub-block sizes include their own size word. */
static bool sync_valid(const uint8_t *data, size_t bytes)
{
    if (data == NULL || bytes < 8) return false;
    uint32_t size = nmo_read_u32_le(data), count = nmo_read_u32_le(data + 4);
    if (size < 4 || size > bytes) return false;
    size_t end = size <= bytes - 4 ? (size_t)size + 4 : size;
    if (end < 8 || count > (end - 8) / 12) return false;
    size_t cursor = 8;
    for (uint32_t i = 0; i < count; i++) {
        if (end - cursor < 12) return false;
        uint32_t block_size = nmo_read_u32_le(data + cursor);
        if (block_size < 12 || block_size > end - cursor) return false;
        size_t block_end = cursor + block_size;
        uint32_t messages = nmo_read_u32_le(data + cursor + 8);
        cursor += 12;
        if (messages > (block_end - cursor) / 72) return false;
        for (uint32_t j = 0; j < messages; j++) {
            if (block_end - cursor < 72) return false;
            uint32_t keys = nmo_read_u32_le(data + cursor + 68);
            cursor += 72;
            if (keys > block_end - cursor) return false;
            cursor += keys;
        }
        if (cursor != block_end) return false;
    }
    return true;
}

static int sync_walk(nmo_engine_block_t *b, bool restore)
{
    size_t bytes, array_size;
    const uint8_t *data = nmo_engine_block_local_data(b, 1, &bytes, NULL);
    const uint8_t *array = nmo_engine_block_local_data(b, 0, &array_size, NULL);
    if (!sync_valid(data, bytes)) return NMO_ENGINE_BR_GENERICERROR;
    nmo_object_id_t owner = nmo_engine_block_owner(b);
    size_t cursor = 8;
    uint32_t count = nmo_read_u32_le(data + 4);
    for (uint32_t i = 0; i < count; i++) {
        uint32_t block_size = nmo_read_u32_le(data + cursor);
        uint32_t index = nmo_read_u32_le(data + cursor + 4);
        uint32_t messages = nmo_read_u32_le(data + cursor + 8);
        nmo_object_id_t animation = 0;
        if (array != NULL && index < array_size / 4) memcpy(&animation, array + 4 * (size_t)index, 4);
        bool active =
            !restore && nmo_engine_character_uses_animation(nmo_engine_block_engine(b), owner, animation);
        float current = 0, previous = 0;
        if (active) {
            nmo_engine_animation_playback_t playback;
            if (!nmo_engine_animation_get_playback(nmo_engine_block_engine(b), animation, &playback) ||
                !nmo_engine_animation_frame(nmo_engine_block_engine(b), animation, &current))
                active = false;
            else {
                if (current == playback.length) current += .01f;
                previous = current - ((playback.flags & CKANIMATION_LINKTOFRAMERATE)
                                          ? nmo_engine_block_delta_time(b) * playback.frame_rate / 1000
                                          : 1);
                if (!isfinite(current) || !isfinite(previous)) return NMO_ENGINE_BR_GENERICERROR;
            }
        }
        size_t message = cursor + 12;
        for (uint32_t j = 0; j < messages; j++) {
            const uint8_t *record = data + message;
            uint32_t keys = nmo_read_u32_le(record + 68);
            if (restore) {
                char name[65];
                memcpy(name, record, 64);
                name[64] = 0;
                int32_t type =
                    name[0] != 0 ? nmo_engine_register_message_type(nmo_engine_block_engine(b), name) : -1;
                uint8_t word[4];
                nmo_write_u32_le(word, (uint32_t)type);
                if (nmo_engine_block_set_local_bytes(b, 1, message + 64, word, sizeof(word)) != NMO_OK)
                    return NMO_ENGINE_BR_GENERICERROR;
            } else if (active) {
                /* Bound the native integer scan without overflowing on wide
                 * cursors. Its inclusive frame test intentionally repeats keys
                 * at the previous endpoint and does not scan a loop's old tail. */
                double start = fmax(0, trunc((double)previous) - 2);
                double end = fmin((double)keys, trunc((double)current) + 2);
                int32_t type = (int32_t)nmo_read_u32_le(record + 64);
                if (start < end && type >= 0)
                    for (size_t k = (size_t)start; k < (size_t)end; k++) {
                        float key = (float)k;
                        if (record[72 + k] && key >= previous && key <= current)
                            nmo_engine_block_send_message(b, type, owner, owner);
                    }
            }
            message += 72 + keys;
        }
        cursor += block_size;
    }
    return NMO_ENGINE_BR_OK;
}

static int sync_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_LOAD) return NMO_ENGINE_BR_OK;
    size_t size;
    nmo_engine_block_local_data(b, 1, &size, NULL);
    uint8_t unused;
    if (size == 0 && nmo_engine_block_get_local_value(b, 1, &unused, 0) == NMO_OK) {
        const uint8_t empty[] = {4, 0, 0, 0, 0, 0, 0, 0};
        if (nmo_engine_block_set_local_value(b, 1, empty, sizeof(empty)) != NMO_OK)
            return NMO_ENGINE_BR_GENERICERROR;
    }
    return sync_walk(b, true);
}

static int sync_execute(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 0);
    if (nmo_engine_block_owner(b) == 0) return NMO_ENGINE_BR_OK;
    int result = sync_walk(b, false);
    return result == NMO_ENGINE_BR_OK ? NMO_ENGINE_BR_ACTIVATENEXTFRAME : result;
}

nmo_status_t bb_virtools_register_animation_sync(nmo_engine_t *engine)
{
    const nmo_engine_block_desc_t block = {NMO_GUID_INIT(0x2c1835eb, 0x68083d54), "Animation Synchronizer",
                                           sync_execute, sync_callback, NULL};
    return bb_register_blocks(engine, &block, 1);
}
