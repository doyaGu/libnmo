/**
 * @file host.c
 * @brief What the host gives the engine: the files it reads, the registry and
 *        environment the TT blocks read, the current directory and the path
 *        manager's paths.
 *
 * Keys and names compare as Windows compares them, ignoring case (and a key's
 * trailing backslashes).
 */

#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_registry.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "platform/nmo_platform.h"

nmo_status_t nmo_engine_set_monotonic_clock(nmo_engine_t *engine,
                                            nmo_engine_monotonic_clock_fn clock, void *user)
{
    if (engine == NULL)
        return NMO_ERR_INVALID_ARGUMENT;
    if (!eng_engine_on_owner_thread(engine) || engine->started)
        return NMO_ERR_INVALID_STATE;
    engine->monotonic.read = clock;
    engine->monotonic.user = user;
    engine->monotonic.seen = false;
    return NMO_OK;
}

bool nmo_engine_block_monotonic_ns(const nmo_engine_block_t *block, uint64_t *out_ns)
{
    if (block == NULL || out_ns == NULL)
        return false;
    nmo_engine_t *engine = block->engine;
    uint64_t now;
    bool ok;
    if (engine->monotonic.read) {
        eng_enter_callback_scope(engine);
        ok = engine->monotonic.read(engine->monotonic.user, &now);
        eng_leave_callback_scope(engine);
    } else {
        ok = nmo_platform_monotonic_ns(&now);
    }
    if (!ok || (engine->monotonic.seen && now < engine->monotonic.last))
        return false;
    engine->monotonic.last = now;
    engine->monotonic.seen = true;
    *out_ns = now;
    return true;
}

static void free_host(nmo_engine_t *engine, void *manager_state)
{
    (void)manager_state;
    eng_clear_player_messages(engine);
    eng_clear_console(engine);
    nmo_array_dispose(&engine->host.console);
    for (size_t i = 0; i < engine->host.registry.count; i++) {
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_registry_value_t, &engine->host.registry)[i].section);
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_registry_value_t, &engine->host.registry)[i].name);
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_registry_value_t, &engine->host.registry)[i].value);
    }
    nmo_array_dispose(&engine->host.registry);
    for (size_t i = 0; i < engine->host.environment.count; i++) {
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_registry_value_t, &engine->host.environment)[i].name);
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_registry_value_t, &engine->host.environment)[i].value);
    }
    nmo_array_dispose(&engine->host.environment);
    eng_storage_free(engine->world_allocator, engine->host.current_directory);
    engine->host.current_directory = NULL;
    for (int c = 0; c < ENG_PATH_CATEGORIES; c++) {
        for (size_t i = 0; i < engine->host.paths[c].count; i++) {
            eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(char *, &engine->host.paths[c])[i]);
        }
        nmo_array_dispose(&engine->host.paths[c]);
    }
}

const char *eng_resolve_file(nmo_engine_t *engine, const char *name)
{
    if (!name || !engine->host.resolve_file) return NULL;
    eng_enter_callback_scope(engine);
    const char *path = engine->host.resolve_file(engine->host.resolve_file_user_data, name);
    eng_leave_callback_scope(engine);
    return path;
}

/* The whole file a name resolves to; NULL when it is not there. */
unsigned char *eng_read_file(nmo_engine_t *engine, nmo_allocator_t *allocator, const char *name,
                             size_t *out_size)
{
    const char *path = eng_resolve_file(engine, name);
    FILE *file = path != NULL ? nmo_platform_fopen(path, "rb") : NULL;
    if (file == NULL) {
        return NULL;
    }
    unsigned char *data = NULL;
    long size = fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    if (size > 0 && size < INT_MAX && fseek(file, 0, SEEK_SET) == 0) {
        data = (unsigned char *)nmo_alloc(allocator, (size_t)size, 1u);
        if (data != NULL && fread(data, 1, (size_t)size, file) != (size_t)size) {
            nmo_free(allocator, data);
            data = NULL;
        }
    }
    fclose(file);
    *out_size = data != NULL ? (size_t)size : 0u;
    return data;
}

/*
 * CKPathManager::ResolveFileName: the name as it is, else its file name in
 * each path of the category, in order.
 */
unsigned char *eng_read_path_file(nmo_engine_t *engine, nmo_allocator_t *allocator, const char *name,
                                  int32_t category, size_t *out_size)
{
    unsigned char *data = eng_read_file(engine, allocator, name, out_size);
    if (data != NULL || category < 0 || category >= ENG_PATH_CATEGORIES) {
        return data;
    }
    const char *base = name;
    for (const char *p = name; *p != '\0'; p++) {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
    }
    for (size_t i = 0; data == NULL && i < engine->host.paths[category].count; i++) {
        char *joined = nmo_alloc_printf(
            engine->host_allocator, "%s\\%s", NMO_ARRAY_DATA(char *, &engine->host.paths[category])[i], base);
        data = joined != NULL ? eng_read_file(engine, allocator, joined, out_size) : NULL;
        nmo_free(engine->host_allocator, joined);
    }
    return data;
}

/* ============================================================================
 * Registry
 * ============================================================================ */

/* The length of a key without its trailing backslashes. */
static size_t section_length(const char *section)
{
    size_t length = strlen(section);
    while (length > 0 && section[length - 1] == '\\') {
        length--;
    }
    return length;
}

static bool same_text(const char *a, size_t a_length, const char *b, size_t b_length)
{
    if (a_length != b_length) {
        return false;
    }
    for (size_t i = 0; i < a_length; i++) {
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) {
            return false;
        }
    }
    return true;
}

static const nmo_engine_registry_root_t registry_default = 0;

static bool registry_root_valid(nmo_engine_registry_root_t root)
{
    return root == NMO_ENGINE_REGISTRY_CURRENT_USER || root == NMO_ENGINE_REGISTRY_LOCAL_MACHINE;
}

static eng_registry_value_t *registry_find(const nmo_engine_t *engine,
                                           nmo_engine_registry_root_t root,
                                           const char *section, const char *name)
{
    size_t length = section_length(section);
    size_t name_length = strlen(name);
    for (size_t i = 0; i < engine->host.registry.count; i++) {
        eng_registry_value_t *entry = &NMO_ARRAY_DATA(eng_registry_value_t, &engine->host.registry)[i];
        if (entry->root == root &&
            same_text(entry->section, strlen(entry->section), section, length) &&
            same_text(entry->name, strlen(entry->name), name, name_length)) {
            return entry;
        }
    }
    return NULL;
}

static const eng_registry_value_t *registry_visible(const nmo_engine_t *engine,
                                                    nmo_engine_registry_root_t root,
                                                    const char *section, const char *name)
{
    if (engine == NULL || section == NULL || name == NULL) {
        return NULL;
    }
    const eng_registry_value_t *entry = registry_find(engine, root, section, name);
    return entry != NULL ? entry : registry_find(engine, registry_default, section, name);
}

nmo_status_t eng_registry_set(nmo_engine_t *engine, nmo_engine_registry_root_t root,
                              const char *section, const char *name,
                              const char *value, bool float_entry)
{
    if (engine == NULL || section == NULL || name == NULL || value == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    char *copy = eng_storage_strdup(engine->world_allocator, value);
    if (copy == NULL) {
        return NMO_ERR_NOMEM;
    }
    eng_registry_value_t *entry = registry_find(engine, root, section, name);
    if (entry != NULL) {
        eng_storage_free(engine->world_allocator, entry->value);
        entry->value = copy;
        entry->float_entry = float_entry;
        return NMO_OK;
    }
    char *section_copy = eng_storage_text(engine->world_allocator, section, section_length(section));
    char *name_copy = eng_storage_strdup(engine->world_allocator, name);
    if (section_copy == NULL || name_copy == NULL || !NMO_ARRAY_PUSH(&engine->host.registry, engine->world_allocator, entry)) {
        eng_storage_free(engine->world_allocator, copy);
        eng_storage_free(engine->world_allocator, section_copy);
        eng_storage_free(engine->world_allocator, name_copy);
        return NMO_ERR_NOMEM;
    }
    *entry = (eng_registry_value_t){section_copy, name_copy, copy, float_entry, root};
    return NMO_OK;
}

nmo_status_t nmo_engine_set_registry_value(nmo_engine_t *engine, const char *section,
                                           const char *name, const char *value)
{
    return eng_registry_set(engine, registry_default, section, name, value, false);
}

nmo_status_t nmo_engine_set_registry_root_value(nmo_engine_t *engine,
                                                nmo_engine_registry_root_t root,
                                                const char *section, const char *name,
                                                const char *value)
{
    if (!registry_root_valid(root)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return eng_registry_set(engine, root, section, name, value, false);
}

void nmo_engine_set_default_registry_path(nmo_engine_t *engine, const char *path)
{
    if (engine != NULL) {
        snprintf(engine->host.default_registry_path, sizeof(engine->host.default_registry_path),
                 "%s", path != NULL ? path : "");
    }
}

const char *nmo_engine_registry_root_value(const nmo_engine_t *engine,
                                            nmo_engine_registry_root_t root,
                                            const char *section, const char *name)
{
    const eng_registry_value_t *entry =
        registry_root_valid(root) ? registry_visible(engine, root, section, name) : NULL;
    return entry != NULL ? entry->value : NULL;
}

const char *nmo_engine_registry_value(const nmo_engine_t *engine, const char *section,
                                     const char *name)
{
    if (engine == NULL || section == NULL || name == NULL) {
        return NULL;
    }
    const eng_registry_value_t *entry =
        registry_find(engine, NMO_ENGINE_REGISTRY_CURRENT_USER, section, name);
    if (entry == NULL) {
        entry = registry_visible(engine, NMO_ENGINE_REGISTRY_LOCAL_MACHINE, section, name);
    }
    return entry != NULL ? entry->value : NULL;
}

/* VxConfig accepts the decimal prefix, provided it fits in an int. */
static bool registry_parse_int(const char *text, int32_t *out)
{
    char *end = NULL;
    errno = 0;
    long value = text != NULL ? strtol(text, &end, 10) : 0;
    if (text == NULL || end == text || errno == ERANGE || value < INT32_MIN || value > INT32_MAX) {
        return false;
    }
    *out = (int32_t)value;
    return true;
}

bool nmo_engine_registry_read_int(const nmo_engine_t *engine, nmo_engine_registry_root_t root,
                                 const char *section, const char *name, int32_t *out)
{
    return out != NULL && registry_parse_int(nmo_engine_registry_root_value(engine, root, section, name), out);
}

bool nmo_engine_registry_read_float(const nmo_engine_t *engine, nmo_engine_registry_root_t root,
                                   const char *section, const char *name, float *out)
{
    const char *text = nmo_engine_registry_root_value(engine, root, section, name);
    return text != NULL && out != NULL && sscanf(text, "%f", out) == 1;
}

bool nmo_engine_registry_read_word(const nmo_engine_t *engine, nmo_engine_registry_root_t root,
                                  const char *section, const char *name, uint32_t *out)
{
    const eng_registry_value_t *entry =
        registry_root_valid(root) ? registry_visible(engine, root, section, name) : NULL;
    if (entry == NULL || out == NULL) {
        return false;
    }
    if (entry->float_entry) {
        float number;
        if (sscanf(entry->value, "%f", &number) != 1) {
            return false;
        }
        memcpy(out, &number, sizeof(number));
        return true;
    }
    int32_t value;
    if (!registry_parse_int(entry->value, &value)) {
        return false;
    }
    *out = (uint32_t)value;
    return true;
}

/* ============================================================================
 * Environment, current directory and paths
 * ============================================================================ */

eng_registry_value_t *eng_environment_find(nmo_engine_t *engine, const char *name)
{
    for (size_t i = 0; i < engine->host.environment.count; i++) {
        eng_registry_value_t *entry = &NMO_ARRAY_DATA(eng_registry_value_t, &engine->host.environment)[i];
        if (same_text(entry->name, strlen(entry->name), name, strlen(name))) {
            return entry;
        }
    }
    return NULL;
}

nmo_status_t nmo_engine_set_environment_variable(nmo_engine_t *engine, const char *name,
                                                 const char *value)
{
    if (engine == NULL || name == NULL || value == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    char *copy = eng_storage_strdup(engine->world_allocator, value);
    if (copy == NULL) {
        return NMO_ERR_NOMEM;
    }
    eng_registry_value_t *entry = eng_environment_find(engine, name);
    if (entry != NULL) {
        eng_storage_free(engine->world_allocator, entry->value);
        entry->value = copy;
        return NMO_OK;
    }
    char *name_copy = eng_storage_strdup(engine->world_allocator, name);
    if (name_copy == NULL || !NMO_ARRAY_PUSH(&engine->host.environment, engine->world_allocator, entry)) {
        eng_storage_free(engine->world_allocator, copy);
        eng_storage_free(engine->world_allocator, name_copy);
        return NMO_ERR_NOMEM;
    }
    entry->name = name_copy;
    entry->value = copy;
    return NMO_OK;
}

nmo_status_t nmo_engine_set_current_directory(nmo_engine_t *engine, const char *path)
{
    if (engine == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    char *copy = eng_storage_strdup(engine->world_allocator, path);
    if (path != NULL && copy == NULL) {
        return NMO_ERR_NOMEM;
    }
    eng_storage_free(engine->world_allocator, engine->host.current_directory);
    engine->host.current_directory = copy;
    return NMO_OK;
}

nmo_status_t nmo_engine_add_path(nmo_engine_t *engine, int32_t category, const char *path)
{
    if (engine == NULL || path == NULL || category < 0 || category >= ENG_PATH_CATEGORIES) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    char *copy = eng_storage_strdup(engine->world_allocator, path);
    char **slot = NULL;
    if (copy == NULL || !NMO_ARRAY_PUSH(&engine->host.paths[category], engine->world_allocator, slot)) {
        eng_storage_free(engine->world_allocator, copy);
        return NMO_ERR_NOMEM;
    }
    *slot = copy;
    return NMO_OK;
}

const char *nmo_engine_path(const nmo_engine_t *engine, int32_t category, int32_t index)
{
    if (engine == NULL || category < 0 || category >= ENG_PATH_CATEGORIES || index < 0 ||
        (size_t)index >= engine->host.paths[category].count) {
        return NULL;
    }
    return NMO_ARRAY_DATA(char *, &engine->host.paths[category])[index];
}

/* ============================================================================
 * The player's window
 * ============================================================================ */

void nmo_engine_post_player_message(nmo_engine_t *engine, uint32_t message, int32_t param, int32_t param2,
                                    const char *text)
{
    if (engine == NULL) {
        return;
    }
    eng_host_t *host = &engine->host;
    if (host->message_count == ENG_PLAYER_QUEUE_CAPACITY) {
        return;
    }
    char *copy = eng_storage_strdup(engine->world_allocator, text);
    if (text != NULL && copy == NULL) {
        return;
    }
    size_t tail = (host->message_head + host->message_count) % ENG_PLAYER_QUEUE_CAPACITY;
    host->messages[tail] = (nmo_engine_player_message_t){message, param, param2, copy};
    ++host->message_count;
    if (message == NMO_ENGINE_PLAYER_EXIT_TO_SYSTEM) host->exit_requested = true;
}

void eng_clear_player_messages(nmo_engine_t *engine)
{
    while (nmo_engine_poll_player_message(engine, NULL)) {
    }
    eng_storage_free(engine->world_allocator, (char *)engine->host.polled_player_text);
    engine->host.polled_player_text = NULL;
}

void eng_clear_console(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->host.console.count; i++) {
        eng_storage_free(engine->world_allocator, (char *)NMO_ARRAY_DATA(nmo_engine_console_line_t, &engine->host.console)[i].text);
    }
    engine->host.console.count = 0;
}

void eng_console(nmo_engine_t *engine, const char *text, bool beep)
{
    char *copy = eng_storage_strdup(engine->world_allocator, text != NULL ? text : "");
    nmo_engine_console_line_t *slot = NULL;
    if (copy == NULL || !NMO_ARRAY_PUSH(&engine->host.console, engine->world_allocator, slot)) {
        eng_storage_free(engine->world_allocator, copy);
        return;
    }
    *slot = (nmo_engine_console_line_t){copy, beep};
}

int32_t nmo_engine_console_line_count(const nmo_engine_t *engine)
{
    return engine != NULL ? (int32_t)engine->host.console.count : 0;
}

void nmo_engine_console_write(nmo_engine_t *engine, const char *text, bool beep)
{
    if (engine != NULL && text != NULL) eng_console(engine, text, beep);
}

bool nmo_engine_console_line(const nmo_engine_t *engine, int32_t index, nmo_engine_console_line_t *out)
{
    if (engine == NULL || index < 0 || (size_t)index >= engine->host.console.count) {
        return false;
    }
    if (out != NULL) {
        *out = NMO_ARRAY_DATA(nmo_engine_console_line_t, &engine->host.console)[index];
    }
    return true;
}

int32_t nmo_engine_player_message_count(const nmo_engine_t *engine)
{
    return engine != NULL ? (int32_t)engine->host.message_count : 0;
}

bool nmo_engine_player_message(const nmo_engine_t *engine, int32_t index,
                               nmo_engine_player_message_t *out)
{
    if (engine == NULL || index < 0 || (size_t)index >= engine->host.message_count) {
        return false;
    }
    if (out != NULL) {
        const eng_host_t *host = &engine->host;
        *out = host->messages[(host->message_head + (size_t)index) % ENG_PLAYER_QUEUE_CAPACITY];
    }
    return true;
}

bool nmo_engine_poll_player_message(nmo_engine_t *engine, nmo_engine_player_message_t *out)
{
    nmo_engine_player_message_t message;
    if (!nmo_engine_player_message(engine, 0, &message)) {
        return false;
    }
    eng_host_t *host = &engine->host;
    host->message_head = (host->message_head + 1) % ENG_PLAYER_QUEUE_CAPACITY;
    --host->message_count;
    eng_storage_free(engine->world_allocator, (char *)host->polled_player_text);
    host->polled_player_text = message.text;
    if (out != NULL) *out = message;
    return true;
}

void nmo_engine_set_player_command_handler(nmo_engine_t *engine,
                                           nmo_engine_player_command_fn handler, void *user_data)
{
    if (engine != NULL) {
        engine->host.player_command = handler;
        engine->host.player_command_user_data = user_data;
    }
}

bool eng_send_player_command(nmo_engine_t *engine, const nmo_engine_player_message_t *command)
{
    if (engine == NULL || command == NULL) {
        return false;
    }
    const eng_host_t *host = &engine->host;
    if (host->player_command == NULL) {
        return false;
    }
    eng_enter_callback_scope(engine);
    bool accepted = host->player_command(host->player_command_user_data, command);
    eng_leave_callback_scope(engine);
    return accepted;
}

bool nmo_engine_send_player_command(nmo_engine_t *engine, const nmo_engine_player_message_t *command)
{
    return eng_send_player_command(engine, command);
}

void nmo_engine_set_window_activated(nmo_engine_t *engine)
{
    if (engine != NULL) {
        engine->host.window_activated = true;
    }
}

bool nmo_engine_take_window_activation(nmo_engine_t *engine)
{
    if (engine == NULL) {
        return false;
    }
    bool activated = engine->host.window_activated;
    engine->host.window_activated = false;
    return activated;
}

void nmo_engine_set_interface_mode(nmo_engine_t *engine, bool enabled)
{
    if (engine != NULL) {
        engine->host.interface_mode = enabled;
    }
}

bool nmo_engine_in_interface_mode(const nmo_engine_t *engine)
{
    return engine != NULL && engine->host.interface_mode;
}

void eng_host_set_picker(nmo_engine_t *engine, nmo_engine_pick_fn pick, void *user_data)
{
    if (engine != NULL) {
        engine->host.pick = pick;
        engine->host.pick_user_data = user_data;
    }
}

bool eng_host_pick(nmo_engine_t *engine, int32_t x, int32_t y, nmo_engine_pick_t *out)
{
    if (engine == NULL || out == NULL || engine->host.pick == NULL) {
        return false;
    }
    eng_enter_callback_scope(engine);
    bool hit = engine->host.pick(engine->host.pick_user_data, x, y, out);
    eng_leave_callback_scope(engine);
    return hit;
}

bool eng_host_has_file_writer(const nmo_engine_t *engine)
{
    return engine != NULL && engine->host.write_file != NULL;
}

nmo_status_t eng_host_write_file(nmo_engine_t *engine, const char *name, const void *data, size_t size)
{
    if (engine == NULL || engine->host.write_file == NULL) {
        return NMO_ERR_NOT_SUPPORTED;
    }
    eng_enter_callback_scope(engine);
    nmo_status_t status = engine->host.write_file(engine->host.write_file_user_data, name, data, size);
    eng_leave_callback_scope(engine);
    return status;
}

const char *eng_host_default_registry_path(const nmo_engine_t *engine)
{
    return engine != NULL ? engine->host.default_registry_path : "";
}

const char *nmo_engine_default_registry_path(const nmo_engine_t *engine)
{
    return eng_host_default_registry_path(engine);
}

const eng_manager_desc_t eng_host_desc = {
    .name = "host",
    .slot = ENG_MANAGER_SLOT_HOST,
    .destroy = free_host,
};
