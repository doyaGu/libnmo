/** @file display.c Driver and mode lists used by the player interface. */

#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_interface.h"

#include "object/nmo_object_enum_defs.h"

static bool empty_array(nmo_engine_t *engine, nmo_object_id_t array)
{
    if (!nmo_engine_array_exists(engine, array)) {
        return false;
    }
    nmo_engine_array_clear(engine, array);
    while (nmo_engine_array_column_count(engine, array) > 0) {
        nmo_engine_array_remove_column(engine, array, 0);
    }
    return true;
}

static void set_int_cell(nmo_engine_t *engine, nmo_object_id_t array, int32_t row, int32_t column,
                         int32_t value)
{
    nmo_engine_cell_t cell = {.type = CKARRAYTYPE_INT, .value = (uint32_t)value};
    nmo_engine_array_set_cell(engine, array, row, column, &cell);
}

static void set_text_cell(nmo_engine_t *engine, nmo_object_id_t array, int32_t row,
                          int32_t column, const char *text)
{
    nmo_engine_cell_t cell = {.type = CKARRAYTYPE_STRING, .text = text};
    nmo_engine_array_set_cell(engine, array, row, column, &cell);
}

/* TT List Driver: DriverName, DriverID, DriverDesc of each render driver; the driver in use. */
bool nmo_engine_list_render_drivers(nmo_engine_t *engine, nmo_object_id_t drivers)
{
    if (!empty_array(engine, drivers)) {
        return false;
    }
    nmo_engine_array_insert_column(engine, drivers, -1, CKARRAYTYPE_STRING, NMO_GUID_NULL);
    nmo_engine_array_insert_column(engine, drivers, 0, CKARRAYTYPE_STRING, NMO_GUID_NULL);
    nmo_engine_array_insert_column(engine, drivers, 1, CKARRAYTYPE_INT, NMO_GUID_NULL);
    nmo_engine_array_insert_row(engine, drivers, -1, NULL);
    set_text_cell(engine, drivers, 0, 0, "libnmo");
    set_int_cell(engine, drivers, 0, 1, 0);
    set_text_cell(engine, drivers, 0, 2, "No rendering");
    return true;
}

/* TT List ScreenModes: Mode, Width, Height, Bpp of the driver's modes; the mode in use. */
bool nmo_engine_list_screen_modes(nmo_engine_t *engine, int32_t driver, nmo_object_id_t modes)
{
    if (!empty_array(engine, modes)) {
        return false;
    }
    nmo_engine_array_insert_column(engine, modes, -1, CKARRAYTYPE_INT, NMO_GUID_NULL);
    for (int32_t c = 0; c < 3; c++) {
        nmo_engine_array_insert_column(engine, modes, c, CKARRAYTYPE_INT, NMO_GUID_NULL);
    }
    if (driver != 0) {
        return false;
    }
    for (int32_t i = 0; i < ENG_SCREEN_MODE_COUNT; i++) {
        nmo_engine_array_insert_row(engine, modes, -1, NULL);
        set_int_cell(engine, modes, i, 0, i);
        set_int_cell(engine, modes, i, 1, eng_screen_modes[i].width);
        set_int_cell(engine, modes, i, 2, eng_screen_modes[i].height);
        set_int_cell(engine, modes, i, 3, eng_screen_modes[i].bpp);
    }
    return true;
}

bool nmo_engine_request_screen_mode(nmo_engine_t *engine, int32_t driver, int32_t mode)
{
    if (engine == NULL || driver != 0 || mode < 0 || mode >= ENG_SCREEN_MODE_COUNT) {
        return false;
    }
    const nmo_engine_player_message_t command = {NMO_ENGINE_PLAYER_SCREEN_MODE_CHANGE, mode, driver, NULL};
    return eng_send_player_command(engine, &command);
}
