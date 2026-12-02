/** @file database.c Script flow and parameter handling for TT_DatabaseManager_RT. */

#include "database.h"

#include "../../block_util.h"
#include "engine/sdk/nmo_engine_database.h"

/* TT Set Database Properties: the database file and whether it is scrambled. */
static int bb_set_database_properties(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_engine_database_t *database = nmo_engine_database_active(engine);
    if (database == NULL) {
        nmo_engine_console_write(engine, "TT_SetDatabaseProperties: dm==NULL.", true);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    const char *file = bb_input_c_string(b, 0);
    int32_t crypted = bb_input_int(b, 1, 1);
    if (file == NULL) {
        nmo_engine_console_write(engine, "TT_SetDatabaseProperties: No file specified", true);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (nmo_engine_database_set_file(database, file, crypted != 0) != NMO_OK) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* TT Load Database: OK when the array loaded, Error otherwise. */
static int bb_load_database(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_engine_database_t *database = nmo_engine_database_active(engine);
    if (database == NULL) {
        nmo_engine_console_write(engine, "TT_LoadDatabase: dm==NULL.", true);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
    }
    bool auto_register = bb_input_int(b, 0, 1) == 1;
    const char *name = bb_input_c_string(b, 1);
    nmo_status_t result = nmo_engine_database_load_array(database, name, auto_register);
    if (result == NMO_ERR_CANT_OPEN_FILE) {
        nmo_engine_console_write(engine, "TT_LoadDatabase: Error when opening file", true);
    } else if (result == NMO_ERR_INVALID_FORMAT) {
        nmo_engine_console_write(engine, "TT_LoadDatabase: File content error", true);
    } else if (result == NMO_ERR_NOT_FOUND) {
        nmo_engine_console_write(engine,
            "TT_LoadDatabase: There is no array in the file or the specified array does not exist", true);
    }
    bb_activate_output(b, result == NMO_OK ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

/* TT Save Database: OK when the registered arrays were saved, Error otherwise. */
static int bb_save_database(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    const nmo_engine_database_t *database = nmo_engine_database_active(engine);
    if (database == NULL) {
        nmo_engine_console_write(engine, "TT_SaveDatabase: dm==NULL.", true);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_status_t result = nmo_engine_database_save(database);
    if (result == NMO_ERR_CANT_WRITE_FILE) {
        nmo_engine_console_write(engine, "TT_SaveDatabase: File content error", true);
    } else if (result == NMO_ERR_NOT_FOUND) {
        nmo_engine_console_write(engine,
            "TT_SaveDatabase: A registered array is no longer available! File was NOT saved", true);
    }
    bb_activate_output(b, result == NMO_OK ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT Register Array adds the name to the save list. Clear forgets the
 * registered names and the database file.
 */
static int bb_register_array(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_engine_database_t *database = nmo_engine_database_active(engine);
    if (database == NULL) {
        nmo_engine_console_write(engine, "TT_RegisterArray: dm==NULL.", true);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        nmo_object_id_t array = nmo_engine_block_get_input_object(b, 0);
        const char *name = array != 0 ? nmo_engine_object_name(engine, array) : NULL;
        nmo_status_t result = nmo_engine_database_register_array(database, name);
        if (result != NMO_OK) {
            const char *error = name == NULL ? "TT_RegisterArray: No array specified" :
                                result == NMO_ERR_ALREADY_EXISTS ? "TT_RegisterArray: Array is already registered" :
                                "TT_RegisterArray: Error in registration";
            nmo_engine_console_write(engine, error, true);
        }
        bb_activate_output(b, result == NMO_OK ? 0 : 1);
    } else if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        nmo_engine_database_clear(database);
        bb_activate_output(b, 0);
    }
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t database_blocks[] = {
    {NMO_GUID_INIT(0x1436624f, 0x34e1290a), "TT Set Database Properties", bb_set_database_properties,
     NULL, NULL},
    {NMO_GUID_INIT(0x05441494, 0x38ac7789), "TT Load Database", bb_load_database, NULL, NULL},
    {NMO_GUID_INIT(0x5d303e9d, 0x552c0af2), "TT Save Database", bb_save_database, NULL, NULL},
    {NMO_GUID_INIT(0x348773dc, 0x19ae6322), "TT Register Array", bb_register_array, NULL, NULL},
};

nmo_status_t bb_tt_register_database(nmo_engine_t *engine)
{
    nmo_status_t status = nmo_engine_database_register_manager(engine);
    return status == NMO_OK
        ? bb_register_blocks(engine, database_blocks, sizeof(database_blocks) / sizeof(database_blocks[0]))
        : status;
}
