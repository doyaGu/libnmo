/**
 * @file unlimited_controller.c
 * @brief Unlimited Controller and its historical 152-byte records.
 */

#include "../../block_util.h"
#include "characters.h"

#include "core/nmo_utils.h"
#include "engine/sdk/nmo_engine_animation.h"
#include "engine/sdk/nmo_engine_character.h"
#include "object/nmo_object_enum_defs.h"

#include <math.h>
#include <string.h>

enum {
    UC_RECORD = 152,
    UC_LOOP = 1,
    UC_STOPABLE = 2,
    UC_WARP = 8,
    UC_PLAY = 16,
    UC_TURN = 32,
    UC_ORIENT = 64,
    UC_TIME = 128,
    UC_LOOPN = 512,
    UC_STAY = 1024,
    UC_WARPSTART = 2048,
    UC_WARPSAME = 4096,
};

typedef struct uc_state {
    bool initialized;
} uc_state_t;

static const uint8_t *uc_record(nmo_engine_block_t *block, int data, int32_t index)
{
    size_t size;
    const uint8_t *bytes = nmo_engine_block_local_data(block, data, &size, NULL);
    if (bytes == NULL || index < 0 || (size_t)index >= size / UC_RECORD) return NULL;
    return bytes + (size_t)index * UC_RECORD;
}

static bool uc_read_record(nmo_engine_block_t *block, int data, int32_t index, uint8_t record[UC_RECORD])
{
    const uint8_t *stored = uc_record(block, data, index);
    if (stored == NULL) return false;
    memcpy(record, stored, UC_RECORD);
    return true;
}

static void uc_write_record(nmo_engine_block_t *block, int data, int32_t index, const uint8_t record[UC_RECORD])
{
    nmo_engine_block_set_local_bytes(block, data, (size_t)index * UC_RECORD, record, UC_RECORD);
}

static float uc_float(const uint8_t *bytes)
{
    uint32_t word = nmo_read_u32_le(bytes);
    float result;
    memcpy(&result, &word, 4);
    return result;
}

static bool uc_valid(nmo_engine_block_t *b, int data, int count)
{
    size_t size;
    nmo_engine_block_local_data(b, data, &size, NULL);
    int32_t n = -1;
    uint8_t unused;
    return nmo_engine_block_get_local_value(b, count, &n, sizeof(n)) == NMO_OK && n >= 0 &&
           (size_t)n <= size / UC_RECORD && nmo_engine_block_get_local_value(b, data, &unused, 0) == NMO_OK;
}

static nmo_object_id_t uc_indexed(nmo_engine_block_t *b, int32_t index)
{
    size_t size;
    const uint8_t *array = nmo_engine_block_local_data(b, 0, &size, NULL);
    if (array == NULL || index < 0 || (size_t)index >= size / 4) return 0;
    nmo_object_id_t id;
    memcpy(&id, array + 4 * (size_t)index, sizeof(id));
    return nmo_engine_animation_exists(nmo_engine_block_engine(b), id) ? id : 0;
}

static void uc_restore(nmo_engine_block_t *b, int data, int count)
{
    for (int32_t i = 0, n = bb_local_int(b, count, 0); i < n; ++i) {
        uint8_t record[UC_RECORD];
        if (!uc_read_record(b, data, i, record)) return;
        char name[65];
        memcpy(name, record + 72, 64);
        name[64] = 0;
        nmo_write_u32_le(
            record + 136,
            (uint32_t)(name[0] != 0 ? nmo_engine_register_message_type(nmo_engine_block_engine(b), name) : -1));
        if (nmo_engine_block_version(b) <= 0x10000) {
            nmo_write_u16_le(record + 54, 0);
            memset(record + 56, 0xff, 16);
        }
        nmo_object_id_t animation =
            (nmo_read_u16_le(record + 54) & 1) ? 0 : uc_indexed(b, (int32_t)nmo_read_u32_le(record));
        nmo_write_u32_le(record + 48, animation);
        uc_write_record(b, data, i, record);
    }
}

static int uc_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_LOAD && message != NMO_ENGINE_MSG_RESET) return NMO_ENGINE_BR_OK;
    if (!uc_valid(b, 1, 2) || !uc_valid(b, 6, 7)) return NMO_ENGINE_BR_GENERICERROR;
    nmo_object_id_t owner = nmo_engine_block_owner(b);
    if (!is_character(b, owner)) return NMO_ENGINE_BR_OWNERERROR;
    int32_t rotation[] = {nmo_engine_register_message_type(nmo_engine_block_engine(b), "Joy_Left"),
                          nmo_engine_register_message_type(nmo_engine_block_engine(b), "Joy_Right")};
    nmo_engine_block_set_local_value(b, 5, rotation, sizeof(rotation));
    uc_restore(b, 1, 2);
    uc_restore(b, 6, 7);
    uc_state_t *state = nmo_engine_block_state(b, sizeof(*state));
    if (state == NULL) return NMO_ENGINE_BR_GENERICERROR;
    state->initialized = false;
    nmo_engine_block_set_waiting_for_messages(b, owner, true);
    return NMO_ENGINE_BR_OK;
}

/* Preserve cached identity when deletion compacts, or editing reorders, Anims. */
static void uc_reconstruct(nmo_engine_block_t *b, int data, int count)
{
    size_t array_size;
    nmo_engine_block_local_data(b, 0, &array_size, NULL);
    for (int32_t i = 0, n = bb_local_int(b, count, 0); i < n; ++i) {
        uint8_t record[UC_RECORD];
        if (!uc_read_record(b, data, i, record)) return;
        if ((nmo_read_u16_le(record + 54) & 1) && (int8_t)record[56] >= 0) continue;
        nmo_object_id_t cached = nmo_read_u32_le(record + 48);
        int32_t found = -1;
        for (size_t j = 0; cached != 0 && j < array_size / 4; ++j) {
            if (uc_indexed(b, (int32_t)j) == cached) {
                found = (int32_t)j;
                break;
            }
        }
        nmo_write_u32_le(record, (uint32_t)found);
        if (found < 0) nmo_write_u32_le(record + 48, 0);
        uc_write_record(b, data, i, record);
    }
}

static void uc_check(nmo_engine_block_t *b, int data, int count, nmo_object_id_t owner)
{
    for (int32_t i = 0, n = bb_local_int(b, count, 0); i < n; ++i) {
        uint8_t record[UC_RECORD];
        if (!uc_read_record(b, data, i, record)) return;
        if ((nmo_read_u16_le(record + 54) & 1) && (int8_t)record[56] >= 0) continue;
        nmo_object_id_t cached = nmo_read_u32_le(record + 48);
        nmo_object_id_t indexed = uc_indexed(b, (int32_t)nmo_read_u32_le(record));
        const bool exists = nmo_engine_animation_exists(nmo_engine_block_engine(b), cached);
        nmo_object_id_t live = exists ? cached : 0;
        if (live != indexed || (cached != 0 && live == 0)) {
            if (cached == 0) {
                nmo_write_u32_le(record + 48, indexed);
                uc_write_record(b, data, i, record);
            } else {
                uc_reconstruct(b, data, count);
            }
        } else if (exists && nmo_engine_animation_character(nmo_engine_block_engine(b), cached) != owner) {
            nmo_write_u32_le(record, UINT32_MAX);
            nmo_write_u32_le(record + 48, 0);
            uc_write_record(b, data, i, record);
        }
    }
}

static bool uc_received(nmo_engine_block_t *b, nmo_object_id_t owner, int32_t message)
{
    if (message < 0) return false;
    int count = nmo_engine_block_last_frame_message_count(b, owner);
    for (int i = 0; i < count; i++)
        if (nmo_engine_block_last_frame_message_type(b, owner, i) == message) return true;
    return false;
}

static nmo_object_id_t uc_animation(nmo_engine_block_t *b, const uint8_t *r)
{
    if (nmo_read_u16_le(r + 54) != 0 && (int8_t)r[56] >= 0) {
        nmo_object_id_t id = nmo_engine_block_get_input_object(b, (int8_t)r[56]);
        return nmo_engine_animation_exists(nmo_engine_block_engine(b), id) ? id : 0;
    }
    return uc_indexed(b, (int32_t)nmo_read_u32_le(r));
}

static int32_t uc_int(nmo_engine_block_t *b, const uint8_t *r, int setting, int32_t fallback)
{
    return (nmo_read_u16_le(r + 54) & (1u << setting)) ? bb_input_int(b, (int8_t)r[56 + setting], fallback)
                                                       : fallback;
}

static float uc_input_float(nmo_engine_block_t *b, const uint8_t *r, int setting, float fallback)
{
    return (nmo_read_u16_le(r + 54) & (1u << setting)) ? bb_input_float(b, (int8_t)r[56 + setting], fallback)
                                                       : fallback;
}

static bool uc_primary(nmo_engine_block_t *b, nmo_object_id_t owner, const uint8_t *r)
{
    uint16_t flags = nmo_read_u16_le(r + 148);
    uint32_t mode = CK_TRANSITION_FROMNOW;
    switch (flags & (UC_WARP | UC_WARPSTART | UC_WARPSAME)) {
    case UC_WARP:
        mode = CK_TRANSITION_WARPBEST;
        break;
    case UC_WARP | UC_WARPSTART:
        mode = CK_TRANSITION_WARPSTART;
        break;
    case UC_WARP | UC_WARPSAME:
        mode = CK_TRANSITION_WARPSAMEPOS;
        break;
    }
    nmo_object_id_t animation = uc_animation(b, r);
    float length = uc_input_float(b, r, 2, uc_float(r + 144));
    if (animation != 0) {
        uint32_t mask = CKANIMATION_LINKTOFRAMERATE | CKANIMATION_CANBEBREAK | CKANIMATION_ALLOWTURN |
                        CKANIMATION_ALIGNORIENTATION;
        uint32_t settings = (uc_int(b, r, 4, flags & UC_TIME) ? CKANIMATION_LINKTOFRAMERATE : 0) |
                            (uc_int(b, r, 3, flags & UC_STOPABLE) ? CKANIMATION_CANBEBREAK : 0) |
                            (uc_int(b, r, 6, flags & UC_TURN) ? CKANIMATION_ALLOWTURN : 0) |
                            (uc_int(b, r, 7, flags & UC_ORIENT) ? CKANIMATION_ALIGNORIENTATION : 0);
        if (!nmo_engine_animation_set_playback(nmo_engine_block_engine(b), animation, mask, settings,
                                               uc_input_float(b, r, 5, uc_float(r + 140))))
            return false;
        mode = (uint32_t)uc_int(b, r, 1, (int32_t)mode) | CK_TRANSITION_USEVELOCITY | CK_TRANSITION_LOOPIFEQUAL;
    } else
        mode = 0;
    nmo_engine_character_set_next_animation(nmo_engine_block_engine(b), owner, animation, mode, length);
    bb_set_output_int(b, 1, (int32_t)nmo_read_u32_le(r + 136));
    return true;
}

static bool uc_secondary(nmo_engine_block_t *b, nmo_object_id_t owner, const uint8_t *r)
{
    nmo_object_id_t animation = uc_animation(b, r);
    if (animation == 0) return true;
    uint16_t flags = nmo_read_u16_le(r + 148);
    uint32_t mode = flags & UC_PLAY ? CKSECONDARYANIMATION_ONESHOT : 0;
    if (flags & UC_LOOP) mode = CKSECONDARYANIMATION_LOOP;
    if (flags & UC_LOOPN) mode = CKSECONDARYANIMATION_LOOPNTIMES;
    mode = (uint32_t)uc_int(b, r, 8, (int32_t)mode);
    bool warp = uc_int(b, r, 1, flags & UC_WARP) != 0;
    float length = uc_input_float(b, r, 2, uc_float(r + 144));
    if (mode != 0) {
        uint32_t clock = uc_int(b, r, 4, flags & UC_TIME) ? CKANIMATION_LINKTOFRAMERATE : 0;
        if (!nmo_engine_animation_set_playback(nmo_engine_block_engine(b), animation,
                                               CKANIMATION_LINKTOFRAMERATE, clock,
                                               uc_input_float(b, r, 5, uc_float(r + 140))))
            return false;
        if (uc_int(b, r, 9, flags & UC_STAY)) mode |= CKSECONDARYANIMATION_LASTFRAME;
        if (warp) mode |= CKSECONDARYANIMATION_DOWARP;
        nmo_engine_character_play_secondary(nmo_engine_block_engine(b), owner, animation,
                                            uc_input_float(b, r, 10, uc_float(r + 4)), mode, length,
                                            (uint32_t)uc_int(b, r, 11, nmo_read_u16_le(r + 150)));
    } else
        nmo_engine_character_stop_secondary(nmo_engine_block_engine(b), owner, animation, warp, length);
    return true;
}

static void uc_rotate(nmo_engine_block_t *b, nmo_object_id_t owner)
{
    nmo_object_id_t current = nmo_engine_character_active_animation(nmo_engine_block_engine(b), owner);
    nmo_engine_animation_playback_t playback;
    if (!nmo_engine_animation_get_playback(nmo_engine_block_engine(b), current, &playback) ||
        !(playback.flags & CKANIMATION_ALLOWTURN))
        return;
    int32_t messages[2] = {-1, -1};
    nmo_engine_block_get_local_value(b, 5, messages, sizeof(messages));
    float angle = bb_local_float(b, 4, .06f) * nmo_engine_block_delta_time(b) * playback.frame_rate * .001f;
    if (!isfinite(angle)) return;
    const nmo_vector_t up = {0, 1, 0};
    if (uc_received(b, owner, messages[1])) nmo_engine_block_rotate_entity(b, owner, 0, &up, -angle, false);
    if (uc_received(b, owner, messages[0])) nmo_engine_block_rotate_entity(b, owner, 0, &up, angle, false);
}

static int uc_execute(nmo_engine_block_t *b)
{
    if (!uc_valid(b, 1, 2) || !uc_valid(b, 6, 7)) return NMO_ENGINE_BR_GENERICERROR;
    nmo_object_id_t owner = nmo_engine_block_owner(b);
    if (!is_character(b, owner)) return NMO_ENGINE_BR_OWNERERROR;
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        nmo_engine_character_stop_automatic(nmo_engine_block_engine(b), owner);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    uc_state_t *state = nmo_engine_block_state(b, sizeof(*state));
    if (state == NULL) return NMO_ENGINE_BR_GENERICERROR;
    if (!state->initialized) {
        /* Copies take runtime parameter bytes after LOAD. Rebuild their
         * non-reference caches after the collection values are remapped. */
        uc_restore(b, 1, 2);
        uc_restore(b, 6, 7);
        state->initialized = true;
    }
    uc_check(b, 1, 2, owner);
    uc_check(b, 6, 7, owner);
    if (!nmo_engine_character_set_automatic(nmo_engine_block_engine(b), owner, true))
        return NMO_ENGINE_BR_GENERICERROR;
    const uint8_t *selected = NULL, *fallback = NULL;
    for (int32_t i = 0, n = bb_local_int(b, 2, 0); i < n; ++i) {
        const uint8_t *record = uc_record(b, 1, i);
        if (record == NULL) return NMO_ENGINE_BR_GENERICERROR;
        int32_t message = (int32_t)nmo_read_u32_le(record + 136);
        if (message < 0 && fallback == NULL) fallback = record;
        if (uc_received(b, owner, message)) {
            selected = record;
            break;
        }
    }
    if (selected == NULL) selected = fallback;
    if (selected != NULL && !uc_primary(b, owner, selected)) return NMO_ENGINE_BR_GENERICERROR;
    for (int32_t i = 0, n = bb_local_int(b, 7, 0); i < n; ++i) {
        /* Warp may add objects and move the parameter table. */
        const uint8_t *record = uc_record(b, 6, i);
        if (record == NULL) return NMO_ENGINE_BR_GENERICERROR;
        if (uc_received(b, owner, (int32_t)nmo_read_u32_le(record + 136)) && !uc_secondary(b, owner, record))
            return NMO_ENGINE_BR_GENERICERROR;
    }
    uc_rotate(b, owner);
    if (bb_local_int(b, 3, 1))
        nmo_engine_character_move_to_floor(nmo_engine_block_engine(b), owner, bb_local_float(b, 8, 0));
    nmo_object_id_t current = nmo_engine_character_active_animation(nmo_engine_block_engine(b), owner);
    float step = 0, frame = 0;
    nmo_engine_animation_step(nmo_engine_block_engine(b), current, &step);
    nmo_engine_animation_frame(nmo_engine_block_engine(b), current, &frame);
    bb_set_output_int(b, 0, (int32_t)current);
    bb_set_output_float(b, 2, step);
    bb_set_output_float(b, 3, frame);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

nmo_status_t bb_virtools_register_unlimited_controller(nmo_engine_t *engine)
{
    const nmo_engine_block_desc_t block = {NMO_GUID_INIT(0x59537e89, 0x79d02f25), "Unlimited Controller",
                                           uc_execute, uc_callback, NULL};
    return bb_register_blocks(engine, &block, 1);
}
