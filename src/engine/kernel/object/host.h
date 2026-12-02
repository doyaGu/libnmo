/**
 * @file kernel/object/host.h
 * @brief What the engine takes from its host: the files it reads and writes,
 *        the registry and environment, the current directory and the path
 *        manager's paths, and the host's side of quitting.
 */

#ifndef ENG_KERNEL_OBJECT_HOST_H
#define ENG_KERNEL_OBJECT_HOST_H

#include "../base/base.h"

#define ENG_PATH_CATEGORIES 3
#define ENG_PLAYER_QUEUE_CAPACITY 31

/* A registry value: `name` of key `section`, as text (an environment variable has no section). */
typedef struct eng_registry_value {
    char *section;
    char *name;
    char *value;
    bool float_entry;
    nmo_engine_registry_root_t root;
} eng_registry_value_t;

typedef struct eng_host {
    nmo_engine_pick_fn pick; /* the host's CKRenderContext::Pick (nmo_engine_set_picker()); NULL for none */
    void *pick_user_data;
    nmo_engine_resolve_file_fn resolve_file;
    void *resolve_file_user_data;
    nmo_engine_write_file_fn write_file;
    void *write_file_user_data;
    nmo_engine_file_system_t files; /* the TT file blocks'; zeroed for none */
    nmo_array_t /* eng_registry_value_t */ registry;    /* what the TT blocks read */
    char default_registry_path[512];
    nmo_array_t /* eng_registry_value_t */ environment; /* environment variables */
    char *current_directory;
    nmo_array_t /* char * */ paths[ENG_PATH_CATEGORIES]; /* CKPathManager: bitmap, data and sound paths */
    bool exit_requested; /* TT Exit to System posted TT_PLAYER_COMMAND_EXIT_TO_SYSTEM */
    bool window_activated; /* the player saw WM_ACTIVATE (InterfaceManager's flag) */
    bool interface_mode; /* CKContext::IsInInterfaceMode */
    nmo_engine_player_message_t messages[ENG_PLAYER_QUEUE_CAPACITY];
    size_t message_head, message_count;
    const char *polled_player_text;
    nmo_engine_player_command_fn player_command;
    void *player_command_user_data;
    nmo_array_t /* nmo_engine_console_line_t */ console;    /* written this frame; texts are owned */
} eng_host_t;

/* kernel/object/host.c */
const char *eng_resolve_file(nmo_engine_t *engine, const char *name);
/* The whole file a name resolves to; NULL when it is not there. */
unsigned char *eng_read_file(nmo_engine_t *engine, nmo_allocator_t *allocator, const char *name,
                             size_t *out_size);
/* The file a name resolves to through the path manager's paths of `category` (0 bitmaps) */
unsigned char *eng_read_path_file(nmo_engine_t *engine, nmo_allocator_t *allocator, const char *name,
                                  int32_t category, size_t *out_size);
nmo_status_t eng_registry_set(nmo_engine_t *engine, nmo_engine_registry_root_t root,
                             const char *section, const char *name,
                             const char *value, bool float_entry);
/* The messages and console lines of the frame before go */
void eng_clear_player_messages(nmo_engine_t *engine);
void eng_clear_console(nmo_engine_t *engine);
bool eng_send_player_command(nmo_engine_t *engine, const nmo_engine_player_message_t *command);
/* CKContext::OutputToConsole(Ex(Beep)): a console line; `text` is copied */
void eng_console(nmo_engine_t *engine, const char *text, bool beep);
/* The environment variable of that name; NULL when the host set none */
eng_registry_value_t *eng_environment_find(nmo_engine_t *engine, const char *name);
void eng_host_set_picker(nmo_engine_t *engine, nmo_engine_pick_fn pick, void *user_data);
bool eng_host_pick(nmo_engine_t *engine, int32_t x, int32_t y, nmo_engine_pick_t *out);
bool eng_host_has_file_writer(const nmo_engine_t *engine);
nmo_status_t eng_host_write_file(nmo_engine_t *engine, const char *name, const void *data, size_t size);
const char *eng_host_default_registry_path(const nmo_engine_t *engine);

/* The module's manager, which src/engine/modules.c adds to every engine */
extern const eng_manager_desc_t eng_host_desc;

#endif /* ENG_KERNEL_OBJECT_HOST_H */
