/** @file tables.c Load and save data arrays in the Terratools database format. */

#include "database_internal.h"

#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"

#include <stdlib.h>
#include <string.h>

static unsigned char rotl8(unsigned char value, int shift)
{
    return (unsigned char)((value << shift) | (value >> (8 - shift)));
}

static bool read_i32(const unsigned char *data, size_t size, size_t offset, int32_t *out)
{
    if (offset > size || size - offset < sizeof(int32_t)) {
        return false;
    }
    memcpy(out, data + offset, sizeof(*out));
    return true;
}

/* Count bytes through the terminator. Return zero if it is missing. */
static size_t string_size(const unsigned char *data, size_t size, size_t offset)
{
    const unsigned char *end = offset < size ? memchr(data + offset, '\0', size - offset) : NULL;
    return end != NULL ? (size_t)(end - (data + offset)) + 1u : 0u;
}

/* Replace a matched array before checking the contents of its table. */
static nmo_status_t load_table(nmo_engine_database_t *database, const char *array_name,
                                bool auto_register, const unsigned char *table, size_t table_size)
{
    nmo_engine_t *engine = database->engine;
    nmo_object_id_t array = eng_object_named(engine, array_name, NMO_CID_DATAARRAY);
    if (array == 0) {
        array = eng_create_runtime_object(engine, NMO_CID_DATAARRAY, array_name);
        if (array == 0 || eng_add_array(engine, array) != NMO_OK ||
            !eng_scene_insert(eng_current_scene(engine), array,
                              CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET)) {
            if (array != 0) {
                nmo_engine_destroy_object(engine, array);
            }
            return NMO_ERR_INVALID_FORMAT;
        }
    }
    nmo_engine_array_clear(engine, array);
    while (nmo_engine_array_column_count(engine, array) > 0) {
        int32_t last = nmo_engine_array_column_count(engine, array) - 1;
        if (nmo_engine_array_remove_column(engine, array, last) != NMO_OK) {
            return NMO_ERR_INVALID_FORMAT;
        }
    }
    if (auto_register) {
        nmo_engine_database_register_array(database, array_name);
    }
    int32_t columns = 0, rows = 0, key = 0;
    if (!read_i32(table, table_size, 0, &columns) || !read_i32(table, table_size, 4, &rows) ||
        !read_i32(table, table_size, 8, &key) || columns < 0 || rows < 0 || key < -1 ||
        key >= columns) {
        return NMO_ERR_INVALID_FORMAT;
    }
    size_t offset = 12;
    for (int32_t c = 0; c < columns; c++) {
        size_t column_name = string_size(table, table_size, offset);
        int32_t type = 0;
        if (column_name == 0 || !read_i32(table, table_size, offset + column_name, &type) ||
            (type != CKARRAYTYPE_INT && type != CKARRAYTYPE_FLOAT &&
             type != CKARRAYTYPE_STRING)) {
            return NMO_ERR_INVALID_FORMAT;
        }
        if (nmo_engine_array_insert_column(engine, array, -1, type, NMO_GUID_NULL) != NMO_OK ||
            nmo_engine_array_set_column_name(engine, array, c, (const char *)table + offset) != NMO_OK) {
            return NMO_ERR_INVALID_FORMAT;
        }
        offset += column_name + sizeof(int32_t);
    }
    nmo_engine_array_set_key_column(engine, array, key);
    for (int32_t r = 0; r < rows; r++) {
        if (nmo_engine_array_insert_row(engine, array, -1, NULL) != NMO_OK) {
            return NMO_ERR_INVALID_FORMAT;
        }
    }
    /* Read cells in column order. */
    for (int32_t c = 0; c < columns; c++) {
        int32_t type = nmo_engine_array_column_type(engine, array, c);
        for (int32_t r = 0; r < rows; r++) {
            nmo_engine_cell_t cell = {.type = type};
            if (type == CKARRAYTYPE_STRING) {
                size_t text_size = string_size(table, table_size, offset);
                if (text_size == 0) {
                    return NMO_ERR_INVALID_FORMAT;
                }
                cell.text = (const char *)table + offset;
                offset += text_size;
            } else {
                int32_t value = 0;
                if (!read_i32(table, table_size, offset, &value)) {
                    return NMO_ERR_INVALID_FORMAT;
                }
                cell.value = (uint32_t)value;
                offset += sizeof(int32_t);
            }
            if (nmo_engine_array_set_cell(engine, array, r, c, &cell) != NMO_OK) {
                return NMO_ERR_INVALID_FORMAT;
            }
        }
    }
    return NMO_OK;
}

nmo_status_t nmo_engine_database_load_array(nmo_engine_database_t *database,
                                            const char *array_name, bool auto_register)
{
    if (database == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (array_name == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (database->file == NULL || database->file[0] == '\0') {
        return NMO_ERR_CANT_OPEN_FILE;
    }
    size_t size = 0;
    unsigned char *data = eng_read_file(database->engine, database->file, &size);
    if (data == NULL) {
        return NMO_ERR_CANT_OPEN_FILE;
    }
    if (database->crypted) {
        for (size_t i = 0; i < size; i++) {
            data[i] = (unsigned char)-(rotl8(data[i], 3) ^ 0xAF);
        }
    }

    /* Each chunk contains a name, the table length and the table. */
    size_t pos = 0, name_size = 0;
    int32_t array_size = 0;
    bool found = false;
    while (pos < size) {
        name_size = string_size(data, size, pos);
        if (name_size == 0 || !read_i32(data, size, pos + name_size, &array_size) ||
            array_size < 0 || (size_t)array_size > size - pos - name_size - sizeof(int32_t)) {
            free(data);
            return NMO_ERR_INVALID_FORMAT;
        }
        if (strcmp((const char *)data + pos, array_name) == 0) {
            found = true;
            break;
        }
        pos += name_size + sizeof(int32_t) + (size_t)array_size;
    }
    if (!found) {
        free(data);
        return NMO_ERR_NOT_FOUND;
    }
    const unsigned char *table = data + pos + name_size + sizeof(int32_t);
    nmo_status_t status = load_table(database, array_name, auto_register, table, (size_t)array_size);
    free(data);
    return status;
}

/* The temporary buffers used to serialize tables and the file. */
typedef struct database_bytes {
    unsigned char *data;
    size_t size, capacity;
} database_bytes_t;

static bool database_put(database_bytes_t *out, const void *bytes, size_t size)
{
    size_t needed = out->size + size;
    if (needed > out->capacity) {
        size_t capacity = out->capacity > 0 ? out->capacity : 256u;
        while (capacity < needed) {
            capacity *= 2u;
        }
        unsigned char *grown = (unsigned char *)realloc(out->data, capacity);
        if (grown == NULL) {
            return false;
        }
        out->data = grown;
        out->capacity = capacity;
    }
    if (size > 0) {
        memcpy(out->data + out->size, bytes, size);
    }
    out->size = needed;
    return true;
}

static bool database_put_text(database_bytes_t *out, const char *text)
{
    return database_put(out, text != NULL ? text : "", (text != NULL ? strlen(text) : 0u) + 1u);
}

static bool database_put_i32(database_bytes_t *out, int32_t value)
{
    return database_put(out, &value, sizeof(value));
}

/*
 * Encode the array shape followed by cells in column order. Integers and
 * floats use four bytes. Strings include their terminator.
 */
nmo_status_t nmo_engine_database_save(const nmo_engine_database_t *database)
{
    if (database == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_engine_t *engine = database->engine;
    if (database->file == NULL || database->file[0] == '\0') {
        return NMO_ERR_CANT_WRITE_FILE;
    }
    database_bytes_t file = {NULL, 0u, 0u};
    for (size_t n = 0; n < database->arrays.count; n++) {
        const char *array_name = database->arrays.data[n];
        nmo_object_id_t array = eng_object_named(engine, array_name, NMO_CID_DATAARRAY);
        if (array == 0 || !nmo_engine_array_exists(engine, array)) {
            free(file.data);
            return NMO_ERR_NOT_FOUND;
        }
        int32_t columns = nmo_engine_array_column_count(engine, array);
        int32_t rows = nmo_engine_array_row_count(engine, array);
        database_bytes_t table = {NULL, 0u, 0u};
        bool ok = database_put_i32(&table, columns) && database_put_i32(&table, rows) &&
                  database_put_i32(&table, nmo_engine_array_key_column(engine, array));
        for (int32_t c = 0; ok && c < columns; c++) {
            ok = database_put_text(&table, nmo_engine_array_column_name(engine, array, c)) &&
                 database_put_i32(&table, nmo_engine_array_column_type(engine, array, c));
        }
        for (int32_t c = 0; ok && c < columns; c++) {
            int32_t type = nmo_engine_array_column_type(engine, array, c);
            for (int32_t r = 0; ok && r < rows; r++) {
                nmo_engine_cell_t cell;
                memset(&cell, 0, sizeof(cell));
                nmo_engine_array_get_cell(engine, array, r, c, &cell);
                if (type == CKARRAYTYPE_INT || type == CKARRAYTYPE_FLOAT) {
                    ok = database_put_i32(&table, (int32_t)cell.value);
                } else if (type == CKARRAYTYPE_STRING) {
                    ok = database_put_text(&table, cell.text);
                }
            }
        }
        ok = ok && database_put_text(&file, array_name) &&
             database_put_i32(&file, (int32_t)table.size) &&
             database_put(&file, table.data, table.size);
        free(table.data);
        if (!ok) {
            free(file.data);
            return NMO_ERR_CANT_WRITE_FILE;
        }
    }
    if (file.data == NULL) {
        return NMO_ERR_CANT_WRITE_FILE;
    }
    if (database->crypted) {
        for (size_t i = 0; i < file.size; i++) {
            unsigned char x = (unsigned char)((unsigned char)-file.data[i] ^ 0xAFu);
            file.data[i] = (unsigned char)((x >> 3) | (x << 5));
        }
    }
    nmo_status_t status = NMO_ERR_NOT_SUPPORTED;
    if (engine->host.write_file != NULL) {
        eng_enter_callback_scope(engine);
        status = engine->host.write_file(engine->host.write_file_user_data,
                                         database->file, file.data, file.size);
        eng_leave_callback_scope(engine);
    }
    free(file.data);
    return status == NMO_OK ? NMO_OK : NMO_ERR_CANT_WRITE_FILE;
}
