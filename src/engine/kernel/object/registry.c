/** @file registry.c Store scalar values and data arrays in the runtime registry. */

#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_registry.h"

#include "object/nmo_object_enum_defs.h"
#include "type/nmo_type_guids.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Format into an exact-size temporary buffer. */
static char *format_text(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int length = vsnprintf(NULL, 0, format, args);
    va_end(args);
    char *text = length >= 0 ? (char *)malloc((size_t)length + 1u) : NULL;
    if (text != NULL) {
        va_start(args, format);
        vsnprintf(text, (size_t)length + 1u, format, args);
        va_end(args);
    }
    return text;
}

/* Preserve the decimal representations accepted by the registry readers. */
void nmo_engine_registry_write_int(nmo_engine_t *engine, const char *key, const char *name, int32_t value)
{
    char *text = format_text("%d", (int)value);
    if (text != NULL) {
        nmo_engine_set_registry_root_value(engine, NMO_ENGINE_REGISTRY_CURRENT_USER,
                                           key, name != NULL ? name : "", text);
    }
    free(text);
}

void nmo_engine_registry_write_float(nmo_engine_t *engine, const char *key, const char *name, float value)
{
    char *text = format_text("%.9g", (double)value);
    if (text != NULL) {
        eng_registry_set(engine, NMO_ENGINE_REGISTRY_CURRENT_USER,
                         key, name != NULL ? name : "", text, true);
    }
    free(text);
}

/* Array reads continue across misses, clearing scalars but preserving a missing BOOL. */
void nmo_engine_registry_read_array(nmo_engine_t *engine, const char *section,
    nmo_object_id_t array, const char *name, nmo_engine_registry_array_error_fn on_error, void *user)
{
    if (engine == NULL || section == NULL || name == NULL) {
        return;
    }
    eng_enter_callback_scope(engine);
    int32_t columns = nmo_engine_array_column_count(engine, array);
    int32_t rows = nmo_engine_array_row_count(engine, array);
    for (int32_t c = 0; c < columns; c++) {
        char *key = format_text("%s\\%s\\%d\\", section, name, (int)c);
        if (key == NULL) {
            break;
        }
        int32_t type = nmo_engine_array_column_type(engine, array, c);
        for (int32_t r = 0; r < rows; r++) {
            char entry[16];
            snprintf(entry, sizeof(entry), "%d", (int)r);
            nmo_engine_cell_t cell = {.type = type};
            if (type == CKARRAYTYPE_STRING) {
                const char *text = nmo_engine_registry_root_value(
                    engine, NMO_ENGINE_REGISTRY_LOCAL_MACHINE, key, entry);
                if (text == NULL || strlen(text) >= NMO_ENGINE_REGISTRY_TEXT_SIZE) {
                    if (on_error != NULL) {
                        on_error(user, entry, NMO_ERR_NOT_FOUND);
                    }
                } else {
                    cell.text = text;
                }
            } else if (type == CKARRAYTYPE_INT || type == CKARRAYTYPE_FLOAT || type == CKARRAYTYPE_PARAMETER) {
                if (type == CKARRAYTYPE_PARAMETER) {
                    nmo_engine_array_get_cell(engine, array, r, c, &cell);
                    if (!nmo_guid_equals(cell.parameter_type, CKPGUID_BOOL)) {
                        if (on_error != NULL) {
                            on_error(user, entry, NMO_ERR_NOT_SUPPORTED);
                        }
                        continue;
                    }
                }
                uint32_t value = 0;
                bool found = nmo_engine_registry_read_word(engine, NMO_ENGINE_REGISTRY_LOCAL_MACHINE,
                                                           key, entry, &value);
                if (!found && on_error != NULL) {
                    on_error(user, entry, NMO_ERR_NOT_FOUND);
                }
                if (type == CKARRAYTYPE_PARAMETER) {
                    if (!found) {
                        continue;
                    }
                    cell.data = &value;
                    cell.size = sizeof(value);
                    nmo_engine_array_set_cell(engine, array, r, c, &cell);
                    continue;
                }
                cell.value = value;
            } else {
                continue;
            }
            nmo_engine_array_set_cell(engine, array, r, c, &cell);
        }
        free(key);
    }
    eng_leave_callback_scope(engine);
}

/* Each row is stored under the section, array name and column. */
nmo_status_t nmo_engine_registry_write_array(nmo_engine_t *engine, const char *section,
                                             nmo_object_id_t array)
{
    if (section == NULL || !nmo_engine_array_exists(engine, array)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    const char *array_name = nmo_engine_object_name(engine, array);
    char base[NMO_ENGINE_REGISTRY_TEXT_SIZE];
    int base_size = snprintf(base, sizeof(base), "%s\\%s\\", section,
                             array_name != NULL ? array_name : "");
    if (base_size < 0 || (size_t)base_size >= sizeof(base)) {
        return NMO_ERR_BUFFER_OVERRUN;
    }
    int32_t columns = nmo_engine_array_column_count(engine, array);
    int32_t rows = nmo_engine_array_row_count(engine, array);
    for (int32_t c = 0; c < columns; c++) {
        int32_t type = nmo_engine_array_column_type(engine, array, c);
        for (int32_t r = 0; r < rows; r++) {
            char key[200];
            int key_size = snprintf(key, sizeof(key), "%s%d\\", base, (int)c);
            if (key_size < 0 || (size_t)key_size >= sizeof(key)) {
                return NMO_ERR_BUFFER_OVERRUN;
            }
            nmo_engine_cell_t cell = {0};
            if (nmo_engine_array_get_cell(engine, array, r, c, &cell) != NMO_OK) {
                continue;
            }
            char entry[16];
            snprintf(entry, sizeof(entry), "%d", (int)r);
            float number = 0.0f;
            int32_t flag = 0;
            switch (type) {
            case CKARRAYTYPE_INT:
                nmo_engine_registry_write_int(engine, key, entry, (int32_t)cell.value);
                break;
            case CKARRAYTYPE_FLOAT:
                memcpy(&number, &cell.value, sizeof(number));
                nmo_engine_registry_write_float(engine, key, entry, number);
                break;
            case CKARRAYTYPE_PARAMETER:
                if (!nmo_guid_equals(cell.parameter_type, CKPGUID_BOOL)) {
                    return NMO_ERR_NOT_SUPPORTED;
                }
                if (cell.data != NULL && cell.size > 0) {
                    memcpy(&flag, cell.data, cell.size < sizeof(flag) ? cell.size : sizeof(flag));
                }
                nmo_engine_registry_write_int(engine, key, entry, flag);
                break;
            case CKARRAYTYPE_STRING:
                /* Preserve reuse of the path buffer for string cells. */
                nmo_engine_array_cell_text(engine, array, r, c, base, sizeof(base));
                nmo_engine_set_registry_root_value(engine, NMO_ENGINE_REGISTRY_CURRENT_USER, key, entry, base);
                break;
            default:
                break;
            }
        }
    }
    return NMO_OK;
}
