/** @file files.c TT Toolbox files blocks. */

#include "blocks.h"
#include "engine/sdk/nmo_engine_files.h"

static const char *file_name_input(nmo_engine_block_t *b, int pos)
{
    const char *name = bb_input_c_string(b, pos);
    return name != NULL ? name : "";
}

/* TT_CopyFile: CopyFile(Source, Destination, fail if exists = !Overwrite); OK or Fail. */
int tt_toolbox_copy_file(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bool overwrite = bb_input_int(b, 2, 0) != 0;
    const nmo_engine_file_system_t fs = nmo_engine_file_system(engine);
    bool done = false;
    if (fs.copy != NULL) {
        const char *source = file_name_input(b, 0);
        const char *destination = file_name_input(b, 1);
        done = nmo_engine_copy_file(engine, &fs, source, destination, overwrite);
    }
    bb_activate_output(b, done ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

static int file_operation(nmo_engine_block_t *b, nmo_engine_file_operation_t operation)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    const nmo_engine_file_system_t fs = nmo_engine_file_system(engine);
    bool done = nmo_engine_has_file_operation(&fs, operation) &&
                nmo_engine_apply_file_operation(engine, &fs, operation, file_name_input(b, 0));
    bb_activate_output(b, done ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

int tt_toolbox_create_directory(nmo_engine_block_t *b)
{
    return file_operation(b, NMO_ENGINE_DIRECTORY_CREATE);
}

int tt_toolbox_delete_file(nmo_engine_block_t *b)
{
    return file_operation(b, NMO_ENGINE_FILE_REMOVE);
}

int tt_toolbox_remove_directory(nmo_engine_block_t *b)
{
    return file_operation(b, NMO_ENGINE_DIRECTORY_REMOVE);
}

int tt_toolbox_set_current_directory(nmo_engine_block_t *b)
{
    return file_operation(b, NMO_ENGINE_DIRECTORY_CHANGE);
}

int tt_toolbox_exist_file(nmo_engine_block_t *b)
{
    const char *name = file_name_input(b, 0);
    bool exists = nmo_engine_file_exists(nmo_engine_block_engine(b), name);
    bb_activate_output(b, exists ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

/* TT_GetFileNameFromPath: what follows the last backslash (slash with Use Slash), or all of it. */
int tt_toolbox_get_file_name_from_path(nmo_engine_block_t *b)
{
    const char *path = file_name_input(b, 0);
    const char *last = strrchr(path, bb_local_int(b, 0, 0) == 1 ? '/' : '\\');
    const char *name = last != NULL ? last + 1 : path;
    nmo_engine_block_set_output_value(b, 0, name, strlen(name) + 1u);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Preserve the original return value for an unavailable directory search. */
int tt_toolbox_list_dir(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t array = nmo_engine_block_get_input_object(b, 1);
    if (!nmo_engine_array_exists(engine, array)) array = 0;
    const nmo_engine_file_system_t fs = nmo_engine_file_system(engine);
    bool listed = fs.list != NULL &&
                  nmo_engine_list_directory(engine, &fs, file_name_input(b, 0), array);
    return listed ? NMO_ENGINE_BR_OK : -1;
}
