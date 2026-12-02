/** @file registry.c Registry values, table ports and their diagnostics. */

#include "interface_manager.h"

#include "core/nmo_allocator_util.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "engine/sdk/nmo_engine_registry.h"
#include "type/nmo_type_guids.h"

#include <stdio.h>

enum { REGISTRY_PATH_SIZE = 512 };

static void write_registry_text(nmo_engine_t *engine, const char *key, const char *name, const char *text)
{
    nmo_engine_set_registry_root_value(engine, NMO_ENGINE_REGISTRY_CURRENT_USER, key,
                                       name != NULL ? name : "", text != NULL ? text : "");
}

static void registry_read_error(nmo_engine_block_t *b, const char *entry)
{
    char message[NMO_ENGINE_REGISTRY_TEXT_SIZE];
    snprintf(message, sizeof(message), "TT_ReadRegistry: ReadError: %s 0.", entry);
    bb_activate_output(b, 1);
    nmo_engine_console_write(nmo_engine_block_engine(b), message, true);
}

static const char *registry_read_string(nmo_engine_block_t *b, const char *section, const char *entry)
{
    const char *text = nmo_engine_registry_root_value(nmo_engine_block_engine(b),
        NMO_ENGINE_REGISTRY_LOCAL_MACHINE, section, entry);
    if (text == NULL || strlen(text) >= NMO_ENGINE_REGISTRY_TEXT_SIZE) {
        registry_read_error(b, entry);
        return NULL;
    }
    return text;
}

static void registry_array_error(void *user, const char *entry, nmo_status_t status)
{
    nmo_engine_block_t *block = user;
    if (status == NMO_ERR_NOT_SUPPORTED) {
        nmo_engine_console_write(nmo_engine_block_engine(block),
            "TT_ReadRegistry: ArrayCollumnType invalid(use string/bool/int/float)", true);
    } else {
        registry_read_error(block, entry);
    }
}

/* Single reads always activate OK for supported types, including a failed lookup. */
int tt_interface_read_registry(nmo_engine_block_t *b)
{
    int32_t save_array = 0;
    nmo_engine_block_get_local_value(b, 0, &save_array, sizeof(save_array));
    const char *section = bb_input_c_string(b, 0);
    if (section == NULL) section = "";
    if (save_array) {
        nmo_object_id_t array = nmo_engine_block_get_input_object(b, 2);
        if (array == 0 || !nmo_engine_array_exists(nmo_engine_block_engine(b), array)) {
            nmo_engine_console_write(nmo_engine_block_engine(b), "TT_ReadRegistry: Destination array is NULL", true);
            bb_activate_output(b, 1);
            return NMO_ENGINE_BR_OK;
        }
        const char *name = bb_input_c_string(b, 3);
        nmo_engine_registry_read_array(nmo_engine_block_engine(b), section, array, name != NULL ? name : "",
                                       registry_array_error, b);
        return NMO_ENGINE_BR_OK;
    }
    const char *entry = bb_input_c_string(b, 1);
    if (entry == NULL) entry = "";
    nmo_guid_t type = nmo_engine_block_output_parameter_type(b, 0);
    if (nmo_guid_equals(type, CKPGUID_STRING)) {
        const char *text = registry_read_string(b, section, entry);
        if (text != NULL) {
            char buffer[NMO_ENGINE_REGISTRY_TEXT_SIZE] = {0};
            memcpy(buffer, text, strlen(text) + 1);
            nmo_engine_block_set_output_value(b, 0, buffer, sizeof(buffer));
        }
    } else if (nmo_guid_equals(type, CKPGUID_INT) || nmo_guid_equals(type, CKPGUID_FLOAT) ||
               nmo_guid_equals(type, CKPGUID_BOOL)) {
        uint32_t value;
        if (nmo_engine_registry_read_word(nmo_engine_block_engine(b), NMO_ENGINE_REGISTRY_LOCAL_MACHINE, section, entry, &value)) {
            nmo_engine_block_set_output_value(b, 0, &value, sizeof(value));
        } else {
            registry_read_error(b, entry);
        }
    } else {
        return NMO_ENGINE_BR_OK;
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

enum { REG_BOOL, REG_INT, REG_FLOAT, REG_STRING };

static const char *const registry_type_names[] = {"Boolean", "Integer", "Float", "String"};

static bool registry_key(nmo_engine_block_t *b, const char *suffix, char key[REGISTRY_PATH_SIZE], int kind,
                         bool writing)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_status_t status = tt_game_info_registry_key(engine, suffix, key, REGISTRY_PATH_SIZE);
    if (status == NMO_ERR_NOT_FOUND) {
        char message[128];
        snprintf(message, sizeof(message), "TT_%s%sValue%sRegistry: System was not sent by the TT player",
                 writing ? "Set" : "Get", registry_type_names[kind], writing ? "To" : "From");
        nmo_engine_console_write(nmo_engine_block_engine(b), message, true);
        return false;
    }
    if (status == NMO_OK) {
        return true;
    }
    if (writing) {
        char message[96];
        snprintf(message, sizeof(message), "TT_Set%sValueToRegistry: registry path too long",
                 registry_type_names[kind]);
        nmo_engine_console_write(nmo_engine_block_engine(b), message, true);
    }
    return false;
}

static int registry_get(nmo_engine_block_t *b, int kind)
{
    const char *suffix = bb_input_c_string(b, 0);
    const char *name = bb_input_c_string(b, 1);
    if (name == NULL) name = "";
    char key[REGISTRY_PATH_SIZE];
    bool ok = registry_key(b, suffix, key, kind, false);
    if (kind == REG_STRING) {
        const char *value = ok ? nmo_engine_registry_root_value(
            nmo_engine_block_engine(b), NMO_ENGINE_REGISTRY_CURRENT_USER, key, name) : NULL;
        ok = value != NULL;
        if (ok) {
            char text[NMO_ENGINE_REGISTRY_TEXT_SIZE];
            snprintf(text, sizeof(text), "%s", value);
            nmo_engine_block_set_output_text(b, 0, text);
        } else {
            size_t size = nmo_engine_block_output_parameter_size(b, 0);
            if (size > 0) {
                nmo_allocator_t *alloc = nmo_engine_host_allocator(nmo_engine_block_engine(b));
                char *text = (char *)nmo_alloc_zeroed_array(alloc, size, 1u, 0u);
                if (text != NULL) {
                    text[0] = ' ';
                    nmo_engine_block_set_output_value(b, 0, text, size);
                    nmo_free(alloc, text);
                }
            }
        }
    } else if (kind == REG_FLOAT) {
        float value = 0.0f;
        ok = ok && nmo_engine_registry_read_float(nmo_engine_block_engine(b), NMO_ENGINE_REGISTRY_CURRENT_USER, key, name, &value);
        bb_set_output_float(b, 0, value);
    } else {
        int32_t value = 0;
        ok = ok && nmo_engine_registry_read_int(nmo_engine_block_engine(b), NMO_ENGINE_REGISTRY_CURRENT_USER, key, name, &value);
        bb_set_output_int(b, 0, kind == REG_BOOL ? value != 0 : value);
    }
    bb_activate_output(b, ok ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

static int registry_set(nmo_engine_block_t *b, int kind)
{
    float number = 0.0f;
    int32_t integer = 0;
    char text[NMO_ENGINE_REGISTRY_TEXT_SIZE] = {0};
    if (kind == REG_STRING) {
        const char *value = bb_input_c_string(b, 0);
        if (value != NULL) snprintf(text, sizeof(text), "%s", value);
    } else if (kind == REG_FLOAT) {
        number = bb_input_float(b, 0, 0.0f);
    } else {
        integer = bb_input_int(b, 0, 0);
    }
    const char *suffix = bb_input_c_string(b, 1);
    const char *name = bb_input_c_string(b, 2);
    char key[REGISTRY_PATH_SIZE];
    if (!registry_key(b, suffix, key, kind, true)) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (kind == REG_STRING) {
        write_registry_text(nmo_engine_block_engine(b), key, name, text);
    } else if (kind == REG_FLOAT) {
        nmo_engine_registry_write_float(nmo_engine_block_engine(b), key, name, number);
    } else {
        nmo_engine_registry_write_int(nmo_engine_block_engine(b), key, name, kind == REG_BOOL ? integer != 0 : integer);
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

int tt_interface_get_bool_registry(nmo_engine_block_t *b) { return registry_get(b, REG_BOOL); }
int tt_interface_get_int_registry(nmo_engine_block_t *b) { return registry_get(b, REG_INT); }
int tt_interface_get_float_registry(nmo_engine_block_t *b) { return registry_get(b, REG_FLOAT); }
int tt_interface_get_string_registry(nmo_engine_block_t *b) { return registry_get(b, REG_STRING); }
int tt_interface_set_bool_registry(nmo_engine_block_t *b) { return registry_set(b, REG_BOOL); }
int tt_interface_set_int_registry(nmo_engine_block_t *b) { return registry_set(b, REG_INT); }
int tt_interface_set_float_registry(nmo_engine_block_t *b) { return registry_set(b, REG_FLOAT); }
int tt_interface_set_string_registry(nmo_engine_block_t *b) { return registry_set(b, REG_STRING); }

/*
 * TT_WriteRegistry: Data into value Reg-Entry of key Reg-Section (under
 * HKEY_CURRENT_USER, without the game info's key), as Data's type writes it:
 * integer, float, Boolean or string, nothing for another
 * type; in SaveArray-Mode, the destination array's cells. OK; FAILED at a
 * parameter column that is not a Boolean, or without an array (the DLL
 * crashes there).
 */
int tt_interface_write_registry(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t save_array = 0;
    nmo_engine_block_get_local_value(b, 0, &save_array, sizeof(save_array));
    const char *section = bb_input_c_string(b, 0);
    if (section == NULL) {
        section = "";
    }
    const char *entry = bb_input_c_string(b, 1);
    bool ok = true;
    if (save_array) {
        nmo_object_id_t array = nmo_engine_block_get_input_object(b, 2);
        if (array == 0 || !nmo_engine_array_exists(engine, array)) {
            nmo_engine_console_write(engine, "TT_WriteRegistry: Destination array is NULL", true);
            ok = false;
        } else {
            nmo_status_t status = nmo_engine_registry_write_array(engine, section, array);
            if (status == NMO_ERR_BUFFER_OVERRUN) {
                nmo_engine_console_write(engine, "TT_WriteRegistry: Registry path is too long", true);
            } else if (status == NMO_ERR_NOT_SUPPORTED) {
                nmo_engine_console_write(engine,
                    "TT_WriteRegistry: ArrayColumnType invalid(use string/bool/int/float)", true);
            }
            ok = status == NMO_OK;
        }
    } else {
        nmo_guid_t type = nmo_engine_block_input_parameter_type(b, 3);
        if (nmo_guid_equals(type, CKPGUID_INT) || nmo_guid_equals(type, CKPGUID_BOOL)) {
            nmo_engine_registry_write_int(engine, section, entry, bb_input_int(b, 3, 0));
        } else if (nmo_guid_equals(type, CKPGUID_FLOAT)) {
            nmo_engine_registry_write_float(engine, section, entry, bb_input_float(b, 3, 0.0f));
        } else if (nmo_guid_equals(type, CKPGUID_STRING)) {
            write_registry_text(engine, section, entry, bb_input_c_string(b, 3));
        }
    }
    bb_activate_output(b, ok ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}
