/** @file arrays.c Flow and optional diagnostics for installed array operations. */

#include "interface_manager.h"

#include <stdio.h>

typedef nmo_status_t (*array_operation_t)(nmo_engine_t *, nmo_object_id_t, const char *);

static int array_operation(nmo_engine_block_t *b, array_operation_t operate, const char *label,
                           const char *action, size_t capacity)
{
    bb_deactivate_input(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t array = nmo_engine_block_get_input_object(b, 0);
    const char *cmo = bb_input_c_string(b, 1);
    nmo_status_t status = operate(engine, array, cmo);
    if (status == NMO_ERR_INVALID_ARGUMENT) {
        char text[48];
        snprintf(text, sizeof(text), "%s: invalid array or cmo", label);
        nmo_engine_console_write(engine, text, true);
    } else if (status == NMO_OK && bb_input_int(b, 2, 0) != 0) {
        char text[256];
        const char *name = nmo_engine_object_name(engine, array);
        snprintf(text, capacity, " '%s'  from file '%s' %s", name != NULL ? name : "", cmo, action);
        nmo_engine_console_write(engine, text, false);
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

int tt_interface_install_array(nmo_engine_block_t *b)
{
    return array_operation(b, nmo_engine_interface_install_array, "InstallArray", "installed to manager", 256);
}

int tt_interface_uninstall_array(nmo_engine_block_t *b)
{
    return array_operation(b, nmo_engine_interface_uninstall_array, "UninstallArray", "uninstalled from manager", 256);
}

int tt_interface_read_array(nmo_engine_block_t *b)
{
    return array_operation(b, nmo_engine_interface_read_array, "ReadArray", "read from manager", 128);
}

int tt_interface_write_array(nmo_engine_block_t *b)
{
    return array_operation(b, nmo_engine_interface_write_array, "WriteArray", "written to manager", 256);
}
