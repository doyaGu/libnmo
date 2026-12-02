/** @file files.c Host filesystem operations and path handling. */
#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_array.h"
#include "engine/sdk/nmo_engine_files.h"
#include "platform/nmo_platform.h"
#include "object/nmo_object_enum_defs.h"

#include <stdio.h>
#include <stdlib.h>

typedef bool (*file_operation_fn)(void *user_data, const char *name);

static file_operation_fn file_operation(const nmo_engine_file_system_t *fs, nmo_engine_file_operation_t operation)
{
    switch (operation) {
    case NMO_ENGINE_FILE_REMOVE: return fs->remove_file;
    case NMO_ENGINE_DIRECTORY_CREATE: return fs->create_directory;
    case NMO_ENGINE_DIRECTORY_REMOVE: return fs->remove_directory;
    case NMO_ENGINE_DIRECTORY_CHANGE: return fs->set_current_directory;
    default: return NULL;
    }
}

nmo_engine_file_system_t nmo_engine_file_system(const nmo_engine_t *engine)
{
    return engine != NULL ? engine->host.files : (nmo_engine_file_system_t){0};
}

bool nmo_engine_copy_file(nmo_engine_t *engine, const nmo_engine_file_system_t *fs,
                          const char *source, const char *destination, bool overwrite)
{
    if (engine == NULL || fs == NULL || fs->copy == NULL) return false;
    eng_enter_callback_scope(engine);
    bool copied = fs->copy(fs->user_data, source != NULL ? source : "",
                           destination != NULL ? destination : "", overwrite);
    eng_leave_callback_scope(engine);
    return copied;
}

bool nmo_engine_has_file_operation(const nmo_engine_file_system_t *fs,
                                   nmo_engine_file_operation_t operation)
{
    return fs != NULL && file_operation(fs, operation) != NULL;
}

bool nmo_engine_apply_file_operation(nmo_engine_t *engine, const nmo_engine_file_system_t *fs,
                                     nmo_engine_file_operation_t operation, const char *name)
{
    if (engine == NULL || fs == NULL) return false;
    file_operation_fn fn = file_operation(fs, operation);
    if (fn == NULL) return false;
    eng_enter_callback_scope(engine);
    bool applied = fn(fs->user_data, name != NULL ? name : "");
    eng_leave_callback_scope(engine);
    return applied;
}

bool nmo_engine_file_exists(nmo_engine_t *engine, const char *name)
{
    if (engine == NULL) return false;
    bool exists;
    if (engine->host.files.exists != NULL) {
        eng_enter_callback_scope(engine);
        exists = engine->host.files.exists(engine->host.files.user_data, name);
        eng_leave_callback_scope(engine);
    } else {
        const char *path = eng_resolve_file(engine, name);
        FILE *file = path != NULL ? nmo_platform_fopen(path, "rb") : NULL;
        exists = file != NULL;
        if (file != NULL) {
            fclose(file);
        }
    }
    return exists;
}

/* CKDataArray::SetElementStringValue: a string, or an int or float read from it; false for
   other columns, or a key column that has the value in another row */
static bool set_element_string(nmo_engine_t *engine, nmo_object_id_t array, int32_t row, int32_t column,
                               const char *text)
{
    if (column < 0 || column >= nmo_engine_array_column_count(engine, array) ||
        row >= nmo_engine_array_row_count(engine, array)) {
        return false;
    }
    nmo_engine_cell_t cell = {.type = nmo_engine_array_column_type(engine, array, column)};
    if (cell.type == CKARRAYTYPE_INT) {
        int32_t value = atoi(text);
        memcpy(&cell.value, &value, sizeof(value));
    } else if (cell.type == CKARRAYTYPE_FLOAT) {
        float value = (float)atof(text);
        memcpy(&cell.value, &value, sizeof(value));
    } else if (cell.type == CKARRAYTYPE_STRING) {
        cell.text = text;
    } else {
        return false;
    }
    if (column == nmo_engine_array_key_column(engine, array)) {
        int32_t found = nmo_engine_array_find_row(engine, array, column, &cell, 0);
        if ((found == row && nmo_engine_array_find_row(engine, array, column, &cell, row + 1) >= 0) ||
            (found >= 0 && found != row)) {
            return false;
        }
    }
    return nmo_engine_array_set_cell(engine, array, row, column, &cell) == NMO_OK;
}

typedef struct list_dir {
    nmo_engine_t *engine;
    nmo_object_id_t array;
} list_dir_t;

/* A row at the end with the entry's name, taken back when the first column cannot hold it */
static void list_dir_found(void *context, const char *name)
{
    list_dir_t *list = (list_dir_t *)context;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0 || list->array == 0) {
        return;
    }
    nmo_engine_array_insert_row(list->engine, list->array, -1, NULL);
    int32_t row = nmo_engine_array_row_count(list->engine, list->array) - 1;
    if (row >= 0 && !set_element_string(list->engine, list->array, row, 0, name)) {
        nmo_engine_array_remove_row(list->engine, list->array, row);
    }
}

bool nmo_engine_list_directory(nmo_engine_t *engine, const nmo_engine_file_system_t *fs,
                               const char *pattern, nmo_object_id_t array)
{
    if (engine == NULL || fs == NULL || fs->list == NULL) return false;
    list_dir_t list = {engine, array};
    eng_enter_callback_scope(engine);
    bool listed = fs->list(fs->user_data, pattern != NULL ? pattern : "", list_dir_found, &list);
    eng_leave_callback_scope(engine);
    return listed;
}

const char *nmo_engine_environment_variable(nmo_engine_t *engine, const char *name)
{
    const eng_registry_value_t *entry = engine != NULL && name != NULL ? eng_environment_find(engine, name) : NULL;
    return entry != NULL ? entry->value : NULL;
}

const char *nmo_engine_current_directory(const nmo_engine_t *engine)
{
    return engine != NULL ? engine->host.current_directory : NULL;
}

nmo_status_t nmo_engine_replace_path(nmo_engine_t *engine, int32_t category, const char *directory,
                                     const char *old_path, const char *new_path)
{
    if (engine == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (old_path == NULL || new_path == NULL || directory == NULL ||
        category < 0 || category >= ENG_PATH_CATEGORIES) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    size_t directory_length = strlen(directory);
    size_t old_length = strlen(old_path);
    for (size_t i = 0; i < engine->host.paths[category].count; i++) {
        const char *path = NMO_ARRAY_DATA(char *, &engine->host.paths[category])[i];
        if (strlen(path) != directory_length + old_length ||
            memcmp(path, directory, directory_length) != 0 ||
            memcmp(path + directory_length, old_path, old_length) != 0) {
            continue;
        }
        size_t new_length = strlen(new_path);
        char *renamed = eng_storage_calloc(engine->world_allocator, 1, directory_length + new_length + 1u);
        if (renamed == NULL) {
            return NMO_ERR_NOMEM;
        }
        memcpy(renamed, directory, directory_length);
        memcpy(renamed + directory_length, new_path, new_length + 1u);
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(char *, &engine->host.paths[category])[i]);
        NMO_ARRAY_DATA(char *, &engine->host.paths[category])[i] = renamed;
        return NMO_OK;
    }
    return NMO_ERR_NOT_FOUND;
}

unsigned char *nmo_engine_read_file(nmo_engine_t *engine, const char *name, size_t *out_size)
{
    return engine != NULL && name != NULL && out_size != NULL
        ? eng_read_file(engine, engine->host_allocator, name, out_size) : NULL;
}

nmo_status_t nmo_engine_write_file(nmo_engine_t *engine, const char *name,
                                   const void *data, size_t size)
{
    if (engine == NULL || name == NULL || (size > 0 && data == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return eng_host_write_file(engine, name, data, size);
}

unsigned char *nmo_engine_read_data_file(nmo_engine_t *engine, const char *name, size_t *size)
{
    return engine != NULL && name != NULL && size != NULL
        ? eng_read_path_file(engine, engine->host_allocator, name, 1, size) : NULL;
}

bool nmo_engine_load_text_file(nmo_engine_t *engine, const char *name, char **out)
{
    if (out == NULL) return false;
    *out = NULL;
    const char *path = engine != NULL ? eng_resolve_file(engine, name) : NULL;
    FILE *file = path != NULL ? nmo_platform_fopen(path, "rb") : NULL;
    if (file == NULL) return false;

    long size = fseek(file, 0, SEEK_END) == 0 ? ftell(file) : 0;
    char *text = size >= 0 && fseek(file, 0, SEEK_SET) == 0
        ? (char *)eng_storage_alloc(engine->host_allocator, (size_t)size + 1u)
        : NULL;
    if (text != NULL) {
        size_t read = fread(text, 1, (size_t)size, file);
        size_t length = 0;
        for (size_t i = 0; i < read; i++) {
            if (!(text[i] == '\r' && i + 1 < read && text[i + 1] == '\n')) {
                text[length++] = text[i];
            }
        }
        text[length] = '\0';
        *out = text;
    }
    fclose(file);
    return true;
}
