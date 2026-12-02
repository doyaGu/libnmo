/** @file system.c TT Toolbox system blocks. */

#include "blocks.h"
#include "engine/sdk/nmo_engine_files.h"
#include "../../../platform/platform.h"

/*
 * TT_Debug: with Enable, in debug mode, writes its text to the console and
 * the log file (an effect) and takes its input; otherwise In stays active.
 * Exit either way.
 */
int tt_toolbox_debug(nmo_engine_block_t *b)
{
    if (bb_input_int(b, 3, 0) != 0 && nmo_engine_debug_mode(nmo_engine_block_engine(b))) {
        bb_deactivate_input(b, 0);
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, 0, 0);
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* TT_DebugON: turns the debug manager's debug mode on. */
int tt_toolbox_debug_on(nmo_engine_block_t *b)
{
    nmo_engine_set_debug_mode(nmo_engine_block_engine(b), true);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* TT GetEnvironmentVariable: the variable's value (Found), or Not Found and a parameter error. */
int tt_toolbox_get_environment_variable(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    const char *name = bb_input_c_string(b, 0);
    const char *value = nmo_engine_environment_variable(nmo_engine_block_engine(b), name);
    if (value == NULL) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_engine_block_set_output_value(b, 0, value, strlen(value) + 1u);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* TT_GetCurrentDirectory: the current directory (OK), or empty (Fail); its input stays active. */
int tt_toolbox_get_current_directory(nmo_engine_block_t *b)
{
    const char *directory = nmo_engine_current_directory(nmo_engine_block_engine(b));
    if (directory == NULL || directory[0] == '\0') {
        nmo_engine_block_set_output_value(b, 0, "", 1u);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_set_output_value(b, 0, directory, strlen(directory) + 1u);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_ReplacePath: rename the first path matching Current Directory + Old
 * in the selected bitmap, data or sound category. Its input stays active.
 */
int tt_toolbox_replace_path(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    const char *old_path = bb_input_c_string(b, 0);
    const char *new_path = bb_input_c_string(b, 1);
    const char *directory = bb_input_c_string(b, 2);
    int32_t category = bb_input_int(b, 3, 0);
    nmo_status_t status = nmo_engine_replace_path(engine, category, directory, old_path, new_path);
    if (status == NMO_ERR_NOMEM) return NMO_ENGINE_BR_GENERICERROR;
    bb_activate_output(b, status == NMO_OK ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

/* TT OperationSystem: a Windows of the VXOS_WIN31..VXOS_WINSEVEN range reads as 2, 0, 6. */
int tt_toolbox_operation_system(nmo_engine_block_t *b)
{
    bool windows = nmo_platform_is_windows();
    const int32_t id = windows ? 2 : 0, minor = 0, major = windows ? 6 : 0;
    nmo_engine_block_set_output_value(b, 0, &id, sizeof(id));
    nmo_engine_block_set_output_value(b, 1, &minor, sizeof(minor));
    nmo_engine_block_set_output_value(b, 2, &major, sizeof(major));
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* TT GetMemoryStatus: the fixed machine's memory, in megabytes. */
int tt_toolbox_get_memory_status(nmo_engine_block_t *b)
{
    const int32_t load = 50;
    const float total = 4096.0f, available = 2048.0f, virtual_total = 2048.0f,
                virtual_available = 1536.0f;
    nmo_engine_block_set_output_value(b, 0, &load, sizeof(load));
    nmo_engine_block_set_output_value(b, 1, &total, sizeof(total));
    nmo_engine_block_set_output_value(b, 2, &available, sizeof(available));
    nmo_engine_block_set_output_value(b, 3, &virtual_total, sizeof(virtual_total));
    nmo_engine_block_set_output_value(b, 4, &virtual_available, sizeof(virtual_available));
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* TT_DebugOFF: out of debug mode */
int tt_toolbox_debug_off(nmo_engine_block_t *b)
{
    nmo_engine_set_debug_mode(nmo_engine_block_engine(b), false);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}
