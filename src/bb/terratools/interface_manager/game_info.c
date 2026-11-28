/** @file game_info.c GameInfo blocks and their input-to-field mappings. */

#include "interface_manager.h"

static int32_t select_game_info(nmo_engine_t *engine, int32_t number)
{
    int32_t handle = nmo_engine_game_info_handle(engine);
    if (handle == 0) {
        nmo_engine_post_player_message(engine, NMO_ENGINE_PLAYER_NO_GAMEINFO, number, 0, NULL);
    }
    return handle;
}

static int get_fields(nmo_engine_block_t *b, int32_t number,
                      const nmo_engine_game_info_field_t *fields, size_t count)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t handle = select_game_info(engine, number);
    for (size_t i = 0; handle != 0 && i < count; i++) {
        int32_t value;
        if (nmo_engine_game_info_read_field(engine, handle, fields[i], &value)) {
            bb_set_output_int(b, (int)i, value);
        }
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int set_fields(nmo_engine_block_t *b, int32_t number,
                      const nmo_engine_game_info_field_t *fields, size_t count)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t handle = select_game_info(engine, number);
    for (size_t i = 0; handle != 0 && i < count; i++) {
        int32_t value = bb_input_int(b, (int)i, 0);
        nmo_engine_game_info_write_field(engine, handle, fields[i], value);
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

#define GAME_INFO_BLOCK(fn, kind, number, ...)                                      \
    int fn(nmo_engine_block_t *b)                                                    \
    {                                                                               \
        static const nmo_engine_game_info_field_t fields[] = {__VA_ARGS__};          \
        return kind(b, number, fields, sizeof(fields) / sizeof(fields[0]));          \
    }

GAME_INFO_BLOCK(tt_interface_get_game_bonus, get_fields, 0, NMO_ENGINE_GAME_BONUS)
GAME_INFO_BLOCK(tt_interface_get_game_data, get_fields, 1, NMO_ENGINE_GAME_SCORE, NMO_ENGINE_GAME_BONUS)
GAME_INFO_BLOCK(tt_interface_get_game_id, get_fields, 2, NMO_ENGINE_GAME_ID)
GAME_INFO_BLOCK(tt_interface_get_game_score, get_fields, 4, NMO_ENGINE_GAME_SCORE)
GAME_INFO_BLOCK(tt_interface_set_game_bonus, set_fields, 5, NMO_ENGINE_GAME_BONUS)
GAME_INFO_BLOCK(tt_interface_set_game_data, set_fields, 6, NMO_ENGINE_GAME_SCORE, NMO_ENGINE_GAME_BONUS)
GAME_INFO_BLOCK(tt_interface_set_game_id, set_fields, 7, NMO_ENGINE_GAME_ID)
GAME_INFO_BLOCK(tt_interface_set_game_score, set_fields, 9, NMO_ENGINE_GAME_SCORE)
GAME_INFO_BLOCK(tt_interface_get_level_bonus, get_fields, 10, NMO_ENGINE_LEVEL_BONUS)
GAME_INFO_BLOCK(tt_interface_get_level_data, get_fields, 11,
                NMO_ENGINE_LEVEL_SCORE, NMO_ENGINE_LEVEL_BONUS, NMO_ENGINE_LEVEL_REACHED)
GAME_INFO_BLOCK(tt_interface_get_level_id, get_fields, 12, NMO_ENGINE_LEVEL_ID)
GAME_INFO_BLOCK(tt_interface_get_level_score, get_fields, 14, NMO_ENGINE_LEVEL_SCORE)
GAME_INFO_BLOCK(tt_interface_get_level_reached, get_fields, 15, NMO_ENGINE_LEVEL_REACHED)
GAME_INFO_BLOCK(tt_interface_set_level_bonus, set_fields, 16, NMO_ENGINE_LEVEL_BONUS)
GAME_INFO_BLOCK(tt_interface_set_level_data, set_fields, 17,
                NMO_ENGINE_LEVEL_SCORE, NMO_ENGINE_LEVEL_BONUS, NMO_ENGINE_LEVEL_REACHED)
/* The DLL maps Set Level ID to Level Bonus. */
GAME_INFO_BLOCK(tt_interface_set_level_id, set_fields, 18, NMO_ENGINE_LEVEL_BONUS)
GAME_INFO_BLOCK(tt_interface_set_level_score, set_fields, 20, NMO_ENGINE_LEVEL_SCORE)
GAME_INFO_BLOCK(tt_interface_set_level_reached, set_fields, 21, NMO_ENGINE_LEVEL_REACHED)

static int get_name(nmo_engine_block_t *b, int32_t number, bool level)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t handle = select_game_info(engine, number);
    if (handle != 0) {
        char name[NMO_ENGINE_GAME_INFO_NAME_SIZE];
        size_t size = nmo_engine_block_output_parameter_size(b, 0);
        if (nmo_engine_game_info_read_name(engine, handle, level, name, size)) {
            nmo_engine_block_set_output_value(b, 0, name, size);
        }
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int set_name(nmo_engine_block_t *b, int32_t number, bool level)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t handle = select_game_info(engine, number);
    if (handle != 0) {
        size_t size = 0;
        const void *name = nmo_engine_block_input_data(b, 0, &size);
        nmo_engine_game_info_write_name(engine, handle, level, name, size);
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

int tt_interface_get_game_name(nmo_engine_block_t *b) { return get_name(b, 3, false); }
int tt_interface_set_game_name(nmo_engine_block_t *b) { return set_name(b, 8, false); }
int tt_interface_get_level_name(nmo_engine_block_t *b) { return get_name(b, 13, true); }
int tt_interface_set_level_name(nmo_engine_block_t *b) { return set_name(b, 19, true); }

int tt_interface_create_game_info(nmo_engine_block_t *b)
{
    const char *path = bb_input_c_string(b, 0);
    int32_t handle = 0;
    if (nmo_engine_game_info_create(nmo_engine_block_engine(b), path, &handle) == NMO_OK) {
        if (handle != 0) {
            bb_set_output_int(b, 0, handle);
        }
        bb_activate_output(b, 0);
    }
    return NMO_ENGINE_BR_OK;
}

int tt_interface_exists_game_info(nmo_engine_block_t *b)
{
    int32_t handle = bb_input_int(b, 0, 0);
    bb_activate_output(b, handle == nmo_engine_game_info_handle(nmo_engine_block_engine(b)) ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

int tt_interface_delete_game_info(nmo_engine_block_t *b)
{
    int32_t handle = bb_input_int(b, 0, 0);
    bool deleted = nmo_engine_game_info_delete(nmo_engine_block_engine(b), handle);
    bb_activate_output(b, deleted ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}
