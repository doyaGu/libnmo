/** @file synchro.c Synchro Recorder and Synchro Player. */

#include "../../block_util.h"
#include "addons.h"
#include "engine/sdk/nmo_engine_object.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"

/* Synchro Recorder's inner struct (its local buffer): the array, the time now, the start, when
   the key went down, and whether no key is down */
typedef struct synchro_recorder {
    nmo_object_id_t array;
    float now, start, pressed;
    bool released;
} synchro_recorder_t;

static void synchro_set(nmo_engine_t *engine, nmo_object_id_t array, int32_t row, int32_t column, float value)
{
    nmo_engine_cell_t cell = {.type = CKARRAYTYPE_FLOAT};
    memcpy(&cell.value, &value, sizeof(value));
    nmo_engine_array_set_cell(engine, array, row, column, &cell);
}

/* The end: a row at the time recorded with an amplitude of 0 */
static void synchro_finish(nmo_engine_t *engine, const synchro_recorder_t *rec)
{
    int32_t row = nmo_engine_array_row_count(engine, rec->array);
    if (nmo_engine_array_insert_row(engine, rec->array, -1, NULL) == NMO_OK) {
        synchro_set(engine, rec->array, row, 0, rec->now - rec->start);
        synchro_set(engine, rec->array, row, 1, 0.0f);
    }
}

/*
 * Synchro Recorder: On (re)makes the array named Synchro Array Name (made in
 * the level when missing) with Time, Amplitude and Length columns; each frame
 * the first of the Key inputs held down adds a row (its time since On and an
 * amplitude from Min to Max by the key's rank), and its release sets that
 * row's length; Escape ends the recording. The DLL times it by the real
 * clock: the engine by its frame time.
 */
int bb_addons_synchro_recorder(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    synchro_recorder_t *rec = (synchro_recorder_t *)nmo_engine_block_state(b, sizeof(synchro_recorder_t));
    if (rec == NULL) {
        return NMO_ENGINE_BR_OK;
    }
    float now = (float)nmo_engine_time(engine);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        const char *name = bb_input_c_string(b, 0);
        name = name != NULL ? name : "";
        const char *held = rec->array != 0 ? nmo_engine_object_name(engine, rec->array) : NULL;
        if (rec->array == 0 || held == NULL || strcmp(held, name) != 0) {
            rec->array = nmo_engine_object_named(engine, name, NMO_CID_DATAARRAY);
            if (rec->array == 0) {
                rec->array = nmo_engine_object_create(engine, NMO_CID_DATAARRAY, name, false);
            }
        }
        if (rec->array == 0) {
            return NMO_ENGINE_BR_OK;
        }
        nmo_engine_array_clear(engine, rec->array);
        while (nmo_engine_array_column_count(engine, rec->array) > 0) {
            nmo_engine_array_remove_column(engine, rec->array, 0);
        }
        static const char *const names[3] = {"Time", "Amplitude", "Length"};
        for (int c = 0; c < 3; c++) {
            nmo_engine_array_insert_column(engine, rec->array, -1, CKARRAYTYPE_FLOAT, NMO_GUID(0u, 0u));
            nmo_engine_array_set_column_name(engine, rec->array, c, names[c]);
        }
        rec->start = now;
        rec->released = true;
    }
    if (rec->array == 0) {
        return NMO_ENGINE_BR_OK;
    }
    rec->now = now;
    float min = bb_input_float(b, 1, 0.0f), max = bb_input_float(b, 2, 1.0f);
    if (nmo_engine_is_key_down(engine, 1u)) { /* Escape */
        synchro_finish(engine, rec);
        return NMO_ENGINE_BR_OK;
    }
    int pins = nmo_engine_block_input_parameter_count(b);
    for (int k = 3; k < pins; k++) {
        if (!nmo_engine_is_key_down(engine, (uint32_t)bb_input_int(b, k, 0))) {
            continue;
        }
        if (rec->released) {
            rec->released = false;
            rec->pressed = now;
            float amplitude = (float)((double)(max - min) * (double)(k - 2) / (double)(pins - 3) + (double)min);
            int32_t row = nmo_engine_array_row_count(engine, rec->array);
            if (nmo_engine_array_insert_row(engine, rec->array, -1, NULL) == NMO_OK) {
                synchro_set(engine, rec->array, row, 0, now - rec->start);
                synchro_set(engine, rec->array, row, 1, amplitude);
            }
        }
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    if (!rec->released) {
        rec->released = true;
        synchro_set(engine, rec->array, nmo_engine_array_row_count(engine, rec->array) - 1, 2, now - rec->pressed);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* Synchro Recorder's reset: a recording left with a key's amplitude last is ended */
int bb_addons_synchro_recorder_callback(nmo_engine_block_t *b, uint32_t message)
{
    synchro_recorder_t *rec = (synchro_recorder_t *)nmo_engine_block_state(b, sizeof(synchro_recorder_t));
    if (message != NMO_ENGINE_MSG_RESET || rec == NULL || rec->array == 0) {
        return NMO_ENGINE_BR_OK;
    }
    int32_t rows = nmo_engine_array_row_count(nmo_engine_block_engine(b), rec->array);
    nmo_engine_cell_t cell = {0};
    float amplitude = 0.0f;
    if (rows > 0 && nmo_engine_array_get_cell(nmo_engine_block_engine(b), rec->array, rows - 1, 1, &cell) == NMO_OK) {
        memcpy(&amplitude, &cell.value, sizeof(amplitude));
        if (amplitude != 0.0f) {
            synchro_finish(nmo_engine_block_engine(b), rec);
        }
    }
    return NMO_ENGINE_BR_OK;
}

/* Synchro Player's inner struct: when it started and the row it is at */
typedef struct synchro_player {
    float start;
    int32_t line;
} synchro_player_t;

static float array_float(nmo_engine_t *engine, nmo_object_id_t array, int32_t row, int32_t column)
{
    nmo_engine_cell_t cell = {0};
    float value = 0.0f;
    if (nmo_engine_array_get_cell(engine, array, row, column, &cell) == NMO_OK) {
        memcpy(&value, &cell.value, sizeof(value));
    }
    return value;
}

/*
 * Synchro Player: On starts the array over; each row whose time has come
 * gives its amplitude and length and an Impulse (the row held through its
 * length with Keep Activated During Delay), the last row End. Off stops.
 */
int bb_addons_synchro_player(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t array = nmo_engine_block_get_input_object(b, 0);
    if (array == 0 || !nmo_engine_array_exists(engine, array)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    synchro_player_t *player = (synchro_player_t *)nmo_engine_block_state(b, sizeof(synchro_player_t));
    if (player == NULL) {
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    float now = (float)nmo_engine_time(engine);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        player->start = now;
        player->line = 0;
    }
    float time = array_float(engine, array, player->line, 0);
    if (time + player->start <= now) {
        if (player->line == nmo_engine_array_row_count(engine, array) - 1) {
            bb_activate_output(b, 0);
            return NMO_ENGINE_BR_OK;
        }
        float amplitude = array_float(engine, array, player->line, 1);
        float delay = array_float(engine, array, player->line, 2);
        if (bb_local_int(b, 1, 0) == 0 || delay + player->start + time < now) {
            player->line++;
        }
        bb_set_output_float(b, 0, amplitude);
        bb_set_output_float(b, 1, delay);
        bb_activate_output(b, 1);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}
