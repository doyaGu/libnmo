/** @file manager.c TT Database manager lifetime and scrambled/plain table IO. */

#include "database.h"

#include "core/nmo_allocator_util.h"
#include "engine/sdk/nmo_engine_array.h"
#include "engine/sdk/nmo_engine_files.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"

#include <string.h>

#define TT_DATABASE_MANAGER_GUID NMO_GUID_INIT(0x4db6188e, 0x287e1410)

typedef struct tt_database {
    nmo_engine_t *runtime;
    char *file;
    bool crypted;
    char **arrays;
    size_t array_count;
    size_t array_capacity;
} tt_database_t;

void tt_database_clear(tt_database_t *database)
{
    if (database == NULL || database->runtime == NULL) {
        return;
    }
    nmo_allocator_t *storage = nmo_engine_world_allocator(database->runtime);
    nmo_free(storage, database->file);
    database->file = NULL;
    for (size_t i = 0; i < database->array_count; i++) {
        nmo_free(storage, database->arrays[i]);
    }
    nmo_free(storage, database->arrays);
    database->arrays = NULL;
    database->array_count = 0;
    database->array_capacity = 0;
}

static void database_destroy(nmo_engine_t *runtime, void *state)
{
    (void)runtime;
    tt_database_clear((tt_database_t *)state);
}

static const nmo_engine_manager_service_t database_service = {
    .guid = TT_DATABASE_MANAGER_GUID,
};

static const nmo_engine_manager_desc_t database_manager_desc = {
    .name = "TT Database Manager",
    .guid = TT_DATABASE_MANAGER_GUID,
    .state_size = sizeof(tt_database_t),
    .destroy = database_destroy,
    .service = &database_service,
};

nmo_status_t tt_database_register_manager(nmo_engine_t *runtime)
{
    void *state = NULL;
    nmo_status_t status = nmo_engine_register_manager(runtime, &database_manager_desc, NULL, &state);
    if (state != NULL && ((tt_database_t *)state)->runtime == NULL) {
        tt_database_t *database = (tt_database_t *)state;
        database->runtime = runtime;
        database->crypted = status == NMO_OK;
    }
    return status;
}

tt_database_t *tt_database_active(nmo_engine_t *runtime)
{
    void *state = NULL;
    const nmo_engine_manager_service_t *service =
        nmo_engine_active_manager_service(runtime, database_manager_desc.guid, &state);
    return service == &database_service ? (tt_database_t *)state : NULL;
}

nmo_status_t tt_database_set_file(tt_database_t *database, const char *name, bool scrambled)
{
    if (database == NULL || name == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (name[0] != '\0') {
        nmo_allocator_t *storage = nmo_engine_world_allocator(database->runtime);
        char *copy = nmo_strdup(storage, name);
        if (copy == NULL) {
            return NMO_ERR_NOMEM;
        }
        nmo_free(storage, database->file);
        database->file = copy;
        database->crypted = scrambled;
    }
    return NMO_OK;
}

nmo_status_t tt_database_register_array(tt_database_t *database, const char *name)
{
    if (database == NULL || name == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    for (size_t i = 0; i < database->array_count; i++) {
        if (strcmp(database->arrays[i], name) == 0) {
            return NMO_ERR_ALREADY_EXISTS;
        }
    }
    nmo_allocator_t *storage = nmo_engine_world_allocator(database->runtime);
    if (database->array_count == database->array_capacity) {
        size_t next_cap = database->array_capacity > 0 ? database->array_capacity * 2u : 8u;
        char **grown = (char **)nmo_alloc(storage, next_cap * sizeof(*grown), _Alignof(char *));
        if (grown == NULL) {
            return NMO_ERR_NOMEM;
        }
        if (database->array_count > 0) {
            memcpy(grown, database->arrays, database->array_count * sizeof(*grown));
        }
        nmo_free(storage, database->arrays);
        database->arrays = grown;
        database->array_capacity = next_cap;
    }
    char *copy = nmo_strdup(storage, name);
    if (copy == NULL) {
        return NMO_ERR_NOMEM;
    }
    database->arrays[database->array_count++] = copy;
    return NMO_OK;
}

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

static size_t string_size(const unsigned char *data, size_t size, size_t offset)
{
    const unsigned char *end = offset < size ? memchr(data + offset, '\0', size - offset) : NULL;
    return end != NULL ? (size_t)(end - (data + offset)) + 1u : 0u;
}

static nmo_status_t load_table(tt_database_t *database, const char *array_name,
                               bool auto_register, const unsigned char *table, size_t table_size)
{
    nmo_engine_t *rt = database->runtime;
    nmo_object_id_t array = nmo_engine_object_named(rt, array_name, NMO_CID_DATAARRAY);
    if (array == 0) {
        array = nmo_engine_array_create(rt, array_name,
                                        CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET);
        if (array == 0) {
            return NMO_ERR_INVALID_FORMAT;
        }
    }
    nmo_engine_array_clear(rt, array);
    while (nmo_engine_array_column_count(rt, array) > 0) {
        int32_t last = nmo_engine_array_column_count(rt, array) - 1;
        if (nmo_engine_array_remove_column(rt, array, last) != NMO_OK) {
            return NMO_ERR_INVALID_FORMAT;
        }
    }
    if (auto_register) {
        tt_database_register_array(database, array_name);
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
        if (nmo_engine_array_insert_column(rt, array, -1, type, NMO_GUID_NULL) != NMO_OK ||
            nmo_engine_array_set_column_name(rt, array, c, (const char *)table + offset) != NMO_OK) {
            return NMO_ERR_INVALID_FORMAT;
        }
        offset += column_name + sizeof(int32_t);
    }
    nmo_engine_array_set_key_column(rt, array, key);
    for (int32_t r = 0; r < rows; r++) {
        if (nmo_engine_array_insert_row(rt, array, -1, NULL) != NMO_OK) {
            return NMO_ERR_INVALID_FORMAT;
        }
    }
    for (int32_t c = 0; c < columns; c++) {
        int32_t type = nmo_engine_array_column_type(rt, array, c);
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
            if (nmo_engine_array_set_cell(rt, array, r, c, &cell) != NMO_OK) {
                return NMO_ERR_INVALID_FORMAT;
            }
        }
    }
    return NMO_OK;
}

nmo_status_t tt_database_load_array(tt_database_t *database, const char *array_name,
                                    bool auto_register)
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
    unsigned char *data = nmo_engine_read_file(database->runtime, database->file, &size);
    if (data == NULL) {
        return NMO_ERR_CANT_OPEN_FILE;
    }
    if (database->crypted) {
        for (size_t i = 0; i < size; i++) {
            data[i] = (unsigned char)-(rotl8(data[i], 3) ^ 0xAF);
        }
    }

    size_t pos = 0, name_size = 0;
    int32_t array_size = 0;
    bool found = false;
    while (pos < size) {
        name_size = string_size(data, size, pos);
        if (name_size == 0 || !read_i32(data, size, pos + name_size, &array_size) ||
            array_size < 0 || (size_t)array_size > size - pos - name_size - sizeof(int32_t)) {
            nmo_free(nmo_engine_host_allocator(database->runtime), data);
            return NMO_ERR_INVALID_FORMAT;
        }
        if (strcmp((const char *)data + pos, array_name) == 0) {
            found = true;
            break;
        }
        pos += name_size + sizeof(int32_t) + (size_t)array_size;
    }
    if (!found) {
        nmo_free(nmo_engine_host_allocator(database->runtime), data);
        return NMO_ERR_NOT_FOUND;
    }
    const unsigned char *table = data + pos + name_size + sizeof(int32_t);
    nmo_status_t status = load_table(database, array_name, auto_register, table, (size_t)array_size);
    nmo_free(nmo_engine_host_allocator(database->runtime), data);
    return status;
}

typedef struct database_bytes {
    nmo_allocator_t *alloc;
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
        unsigned char *grown = (unsigned char *)nmo_realloc_copy(
            out->alloc, out->data, out->capacity, capacity, 0u);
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

nmo_status_t tt_database_save(const tt_database_t *database)
{
    if (database == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_engine_t *rt = database->runtime;
    nmo_allocator_t *alloc = nmo_engine_host_allocator(rt);
    if (database->file == NULL || database->file[0] == '\0') {
        return NMO_ERR_CANT_WRITE_FILE;
    }
    database_bytes_t file = {alloc, NULL, 0u, 0u};
    for (size_t n = 0; n < database->array_count; n++) {
        const char *array_name = database->arrays[n];
        nmo_object_id_t array = nmo_engine_object_named(rt, array_name, NMO_CID_DATAARRAY);
        if (array == 0 || !nmo_engine_array_exists(rt, array)) {
            nmo_free(alloc, file.data);
            return NMO_ERR_NOT_FOUND;
        }
        int32_t columns = nmo_engine_array_column_count(rt, array);
        int32_t rows = nmo_engine_array_row_count(rt, array);
        database_bytes_t table = {alloc, NULL, 0u, 0u};
        bool ok = database_put_i32(&table, columns) && database_put_i32(&table, rows) &&
                  database_put_i32(&table, nmo_engine_array_key_column(rt, array));
        for (int32_t c = 0; ok && c < columns; c++) {
            ok = database_put_text(&table, nmo_engine_array_column_name(rt, array, c)) &&
                 database_put_i32(&table, nmo_engine_array_column_type(rt, array, c));
        }
        for (int32_t c = 0; ok && c < columns; c++) {
            int32_t type = nmo_engine_array_column_type(rt, array, c);
            for (int32_t r = 0; ok && r < rows; r++) {
                nmo_engine_cell_t cell;
                memset(&cell, 0, sizeof(cell));
                nmo_engine_array_get_cell(rt, array, r, c, &cell);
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
        nmo_free(alloc, table.data);
        if (!ok) {
            nmo_free(alloc, file.data);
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
    nmo_status_t status = nmo_engine_write_file(rt, database->file, file.data, file.size);
    nmo_free(alloc, file.data);
    return status == NMO_OK ? NMO_OK : NMO_ERR_CANT_WRITE_FILE;
}
