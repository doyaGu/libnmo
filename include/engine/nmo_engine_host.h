/**
 * @file nmo_engine_host.h
 * @brief Host filesystem, registry, clock, player messaging, console, input and MIDI callbacks.
 */

#ifndef NMO_ENGINE_HOST_H
#define NMO_ENGINE_HOST_H

#include "engine/nmo_engine.h"

#define NMO_ENGINE_HOST_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_HOST_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Return a monotonic nanosecond timestamp from any epoch, or false when
 * unavailable. Reads occur on the engine thread. The callback must not
 * reenter the engine. */
typedef bool (*nmo_engine_monotonic_clock_fn)(void *user, uint64_t *out_ns);
/** Install a clock before nmo_engine_start. NULL selects the OS clock. The
 * callback and user data must stay valid for the engine's lifetime. */
NMO_API nmo_status_t nmo_engine_set_monotonic_clock(nmo_engine_t *engine,
                                                     nmo_engine_monotonic_clock_fn clock,
                                                     void *user);

/* ---- Host file system, registry and paths ---- */

/** The path to load for `name`, valid until the next call; NULL to refuse it. */
typedef const char *(*nmo_engine_resolve_file_fn)(void *user_data, const char *name);

NMO_API void nmo_engine_set_file_resolver(nmo_engine_t *engine,
                                          nmo_engine_resolve_file_fn fn,
                                          void *user_data);

/** Write `size` bytes as the file `name` names (as a resolver gets names); NMO_OK when written. */
typedef nmo_status_t (*nmo_engine_write_file_fn)(void *user_data, const char *name,
                                                 const void *data, size_t size);

/**
 * Where the files the blocks save go (TT Save Database). The engine writes
 * nothing itself: without a writer, saving fails as an unwritable file.
 */
NMO_API void nmo_engine_set_file_writer(nmo_engine_t *engine, nmo_engine_write_file_fn fn,
                                        void *user_data);

/**
 * The host's file system, for the TT file blocks (TT_CopyFile, TT_DeleteFile,
 * TT_CreateDirectory, TT_RemoveDirectory, TT_SetCurrentDirectory, TT_ExistFile,
 * TT_ListDir), with names as the documents give them. Each operation returns
 * whether it was done; a NULL operation fails. The engine touches no file
 * itself: without these, the blocks fail, and TT_ExistFile asks the resolver.
 */
typedef struct nmo_engine_file_system {
    void *user_data;
    /** GetFileAttributes: whether the file or directory is there */
    bool (*exists)(void *user_data, const char *name);
    /** CopyFile, which fails on an existing destination unless `overwrite` */
    bool (*copy)(void *user_data, const char *source, const char *destination, bool overwrite);
    bool (*remove_file)(void *user_data, const char *name);
    bool (*create_directory)(void *user_data, const char *name);
    bool (*remove_directory)(void *user_data, const char *name);
    /** SetCurrentDirectory; the host reports the new one with nmo_engine_set_current_directory() */
    bool (*set_current_directory)(void *user_data, const char *name);
    /** FindFirstFile and FindNextFile: each entry the pattern finds ("." and ".." too) to
        `found`; false when the search cannot start */
    bool (*list)(void *user_data, const char *pattern,
                 void (*found)(void *context, const char *name), void *context);
} nmo_engine_file_system_t;

/** The host's file system (copied); NULL for none. */
NMO_API void nmo_engine_set_file_system(nmo_engine_t *engine, const nmo_engine_file_system_t *files);

/**
 * Supply a default value for registry readers in either root: value
 * `name` of key `section` ("Software\\Ballance\\Settings"), as text ("1",
 * "0.5", "Path"). Keys and names compare as the registry compares them,
 * ignoring case and a key's trailing backslashes. NMO_ERR_NOMEM on failure.
 */
NMO_API nmo_status_t nmo_engine_set_registry_value(nmo_engine_t *engine,
                                                   const char *section,
                                                   const char *name,
                                                   const char *value);

typedef enum nmo_engine_registry_root {
    NMO_ENGINE_REGISTRY_CURRENT_USER = 1,
    NMO_ENGINE_REGISTRY_LOCAL_MACHINE = 2,
} nmo_engine_registry_root_t;

/** Set a text value in an explicit root. Scoped values take precedence over defaults. */
NMO_API nmo_status_t nmo_engine_set_registry_root_value(nmo_engine_t *engine,
                                                        nmo_engine_registry_root_t root,
                                                        const char *section, const char *name,
                                                        const char *value);

/** The value visible in this root, including a host default when the root has no entry. */
NMO_API const char *nmo_engine_registry_root_value(const nmo_engine_t *engine,
                                                    nmo_engine_registry_root_t root,
                                                    const char *section, const char *name);
/** Set the default TT GameInfo registry path for an unconnected Registry Path input. */
NMO_API void nmo_engine_set_default_registry_path(nmo_engine_t *engine, const char *path);
/** The default TT GameInfo registry path configured by the host, or an empty string. */
NMO_API const char *nmo_engine_default_registry_path(const nmo_engine_t *engine);

/**
 * Set an environment variable the TT blocks read (TT GetEnvironmentVariable)
 * as text. Names compare as Windows compares them, ignoring case. The engine
 * reads nothing of the process's environment itself.
 */
NMO_API nmo_status_t nmo_engine_set_environment_variable(nmo_engine_t *engine,
                                                         const char *name,
                                                         const char *value);
/** The current directory the TT blocks read (TT_GetCurrentDirectory); NULL for none. */
NMO_API nmo_status_t nmo_engine_set_current_directory(nmo_engine_t *engine, const char *path);

/* The path manager's categories (CKPathManager) */
#define NMO_ENGINE_PATH_BITMAP 0
#define NMO_ENGINE_PATH_DATA 1
#define NMO_ENGINE_PATH_SOUND 2

/**
 * Add a path to a category of the path manager (CKPathManager::AddPath);
 * blocks may rename it (TT_ReplacePath). The engine resolves no file by
 * them: a host's resolver reads them with nmo_engine_path().
 */
NMO_API nmo_status_t nmo_engine_add_path(nmo_engine_t *engine, int32_t category, const char *path);
/** Path `index` of a category, as blocks left it; NULL past the last. */
NMO_API const char *nmo_engine_path(const nmo_engine_t *engine, int32_t category, int32_t index);

/**
 * Whether a block asked the player to quit (TT Exit to System): the frame
 * that asked runs to its end, and the host stops stepping.
 */
NMO_API bool nmo_engine_exit_requested(const nmo_engine_t *engine);

/**
 * A registry value as blocks left it (the host's, or one a TT registry block
 * wrote), as text; NULL when there is none. Prefers the current-user root,
 * the local-machine root, then a host default.
 */
NMO_API const char *nmo_engine_registry_value(const nmo_engine_t *engine, const char *section,
                                              const char *name);

/*
 * The messages the TT Interface Manager blocks post to the player's window
 * (TT_InterfaceManager_RT's TT_MSG_*): what the player does with them is the
 * host's.
 */
#define NMO_ENGINE_PLAYER_NO_GAMEINFO 0x5F7u /* param: the block's number, param2: 1 for arrays */
#define NMO_ENGINE_PLAYER_CMO_RESTART 0x5F8u
#define NMO_ENGINE_PLAYER_CMO_LOAD 0x5F9u    /* text: the CMO's name */
#define NMO_ENGINE_PLAYER_EXIT_TO_SYSTEM 0x5FAu
#define NMO_ENGINE_PLAYER_LIMIT_FPS 0x5FCu   /* param: the frame rate */
#define NMO_ENGINE_PLAYER_SCREEN_MODE_CHANGE 0x5FDu /* param: mode, param2: driver */

typedef struct nmo_engine_player_message {
    uint32_t message;
    int32_t param;  /* WPARAM */
    int32_t param2; /* LPARAM */
    const char *text; /* NULL for none */
} nmo_engine_player_message_t;

/** Up to 31 unpolled messages, in order across frames. */
NMO_API int32_t nmo_engine_player_message_count(const nmo_engine_t *engine);
NMO_API bool nmo_engine_player_message(const nmo_engine_t *engine, int32_t index,
                                       nmo_engine_player_message_t *out);
/** Dequeue the oldest message. Text remains valid until the next successful poll or destruction. */
NMO_API bool nmo_engine_poll_player_message(nmo_engine_t *engine, nmo_engine_player_message_t *out);
/** Append a player message, copying any text into the queue. A full queue keeps its older messages. */
NMO_API void nmo_engine_post_player_message(nmo_engine_t *engine, uint32_t message,
                                            int32_t param, int32_t param2, const char *text);
/** Return true to accept a synchronous player command. The host owns the resulting state change. */
typedef bool (*nmo_engine_player_command_fn)(void *user_data, const nmo_engine_player_message_t *command);
NMO_API void nmo_engine_set_player_command_handler(nmo_engine_t *engine,
                                                   nmo_engine_player_command_fn handler, void *user_data);
/** Deliver a synchronous player command to the host handler if one is installed. */
NMO_API bool nmo_engine_send_player_command(nmo_engine_t *engine,
                                            const nmo_engine_player_message_t *command);

/*
 * The lines blocks wrote to the console during the last frame
 * (CKContext::OutputToConsole), in order; `beep` for OutputToConsoleExBeep.
 */
typedef struct nmo_engine_console_line {
    const char *text;
    bool beep;
} nmo_engine_console_line_t;

/** Append a line to the engine console, with an optional beep. */
NMO_API void nmo_engine_console_write(nmo_engine_t *engine, const char *text, bool beep);
NMO_API int32_t nmo_engine_console_line_count(const nmo_engine_t *engine);
NMO_API bool nmo_engine_console_line(const nmo_engine_t *engine, int32_t index,
                                     nmo_engine_console_line_t *out);

/**
 * Tell the engine the player's window was activated (WM_ACTIVATE): TT Window
 * Activate? reports it once.
 */
NMO_API void nmo_engine_set_window_activated(nmo_engine_t *engine);
/** Return and clear the pending window activation. */
NMO_API bool nmo_engine_take_window_activation(nmo_engine_t *engine);

/** Set the context's interface mode, as read by TT Player Active. Defaults to false. */
NMO_API void nmo_engine_set_interface_mode(nmo_engine_t *engine, bool enabled);
NMO_API bool nmo_engine_in_interface_mode(const nmo_engine_t *engine);

/* ---- Host input & picking ----
 *
 * The keyboard, mouse and joysticks the input manager reports. The host sets what is
 * down and where the mouse is; the state takes effect at the start of the
 * next frame, when the keys that changed since the previous frame form the
 * frame's key buffer and the mouse movement is the difference of positions.
 * Keys are DirectInput scan codes (Keyboard Key values); mouse buttons are
 * CK_MOUSEBUTTON values: 0 left, 1 right, 2 middle.
 */

NMO_API void nmo_engine_set_key(nmo_engine_t *engine, uint32_t key, bool down);
/** Queue a host repeat event for a held key when keyboard repetition is enabled. */
NMO_API void nmo_engine_repeat_key(nmo_engine_t *engine, uint32_t key);
NMO_API void nmo_engine_set_keyboard_repetition(nmo_engine_t *engine, bool enabled);
NMO_API void nmo_engine_set_mouse_position(nmo_engine_t *engine, float x, float y);
NMO_API void nmo_engine_set_mouse_button(nmo_engine_t *engine, int32_t button, bool down);
/** Add wheel movement to the next frame. */
NMO_API void nmo_engine_add_mouse_wheel(nmo_engine_t *engine, float delta);

/* CKMAX_JOY: the four native joystick slots, indexed 0 through 3. */
#define NMO_ENGINE_JOYSTICK_COUNT 4

typedef struct nmo_engine_joystick_state {
    bool attached;
    float position[3];
    float rotation[3];
    float sliders[2];
    float point_of_view; /* a negative value means centered */
    uint32_t buttons; /* bit 0 is button 1; all 32 native buttons are retained */
} nmo_engine_joystick_state_t;

/** Copy a host joystick state for the next frame. NULL or !attached disconnects
 * it and clears its axes/buttons. Invalid slot indices are ignored. */
NMO_API void nmo_engine_set_joystick(nmo_engine_t *engine, int32_t slot,
                                      const nmo_engine_joystick_state_t *state);
/** True when the slot is attached in the current frame. Optional `out` receives
 * that frame's state, or zero axes/buttons and a centered POV when unavailable. */
NMO_API bool nmo_engine_joystick_state(const nmo_engine_t *engine, int32_t slot,
                                        nmo_engine_joystick_state_t *out);
/**
 * The 2D entity under the mouse from the next frame on, as the renderer picks
 * it (Pick2D) for the font manager; 0 for none. There is no renderer, so the
 * host says which.
 */
NMO_API void nmo_engine_set_entity_under_mouse(nmo_engine_t *engine, nmo_object_id_t entity);

/** What the renderer picks at a point of the window (CKPICKRESULT). */
typedef struct nmo_engine_pick {
    nmo_object_id_t object; /* the 3D entity hit; 0 for none */
    float point[3];         /* where, in the object's space */
    float normal[3];        /* the surface normal there, in the object's space */
    float uv[2];            /* the texture coordinates there */
    float distance;         /* from the viewpoint */
    int32_t face;           /* the face index */
    nmo_object_id_t sprite; /* the sprite hit; 0 for none */
} nmo_engine_pick_t;

/** The host's picking at window coordinates `x, y`; false when nothing is there. */
typedef bool (*nmo_engine_pick_fn)(void *user_data, int32_t x, int32_t y, nmo_engine_pick_t *out);

/**
 * CKRenderContext::Pick (2D Picking). There is no renderer, so the host
 * picks; without a picker nothing is ever under a point.
 */
NMO_API void nmo_engine_set_picker(nmo_engine_t *engine, nmo_engine_pick_fn pick, void *user_data);
/** Invoke the configured picker. Read the result only if the call returns true. */
NMO_API bool nmo_engine_pick(nmo_engine_t *engine, int32_t x, int32_t y, nmo_engine_pick_t *out);

/**
 * Set the contiguous range of connected MIDI input ports, starting at 0.
 * Call on the engine thread outside frame callbacks.
 */
NMO_API void nmo_engine_set_midi_input_devices(nmo_engine_t *engine, int32_t count);
/**
 * Replace the input topology. Each byte says whether its logical port is
 * connected. Preserve port indices across disconnects and report any gap
 * before reusing a slot. The engine copies the array. Removing the selected
 * port clears its held notes and queued messages. Reconnecting it resumes
 * input while playing. Call on the engine thread outside frame callbacks.
 */
NMO_API nmo_status_t nmo_engine_set_midi_input_connections(nmo_engine_t *engine,
    const uint8_t *connected, size_t count);
/** The MIDI input port open now; -1 for none. */
NMO_API int32_t nmo_engine_midi_input_port(const nmo_engine_t *engine);
/**
 * A short message the open port received (MIDIINPROC's dwParam1: status in
 * the low byte, then the note and the velocity) and its time; the blocks
 * see it at the next frame. NMO_ERR_INVALID_STATE while no port is open.
 */
NMO_API nmo_status_t nmo_engine_midi_input(nmo_engine_t *engine, uint32_t message, uint32_t time);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_HOST_H */
