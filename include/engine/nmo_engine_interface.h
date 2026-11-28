/** @file nmo_engine_interface.h Runtime game information and interface state. */

#ifndef NMO_ENGINE_INTERFACE_H
#define NMO_ENGINE_INTERFACE_H

#include "engine/nmo_engine.h"

#define NMO_ENGINE_INTERFACE_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_INTERFACE_API_TIER NMO_API_TIER_ADVANCED_C
#define NMO_ENGINE_GAME_INFO_NAME_SIZE 128

#ifdef __cplusplus
extern "C" {
#endif

typedef enum nmo_engine_game_info_field {
    NMO_ENGINE_GAME_SCORE,
    NMO_ENGINE_GAME_BONUS,
    NMO_ENGINE_GAME_ID,
    NMO_ENGINE_LEVEL_SCORE,
    NMO_ENGINE_LEVEL_BONUS,
    NMO_ENGINE_LEVEL_REACHED,
    NMO_ENGINE_LEVEL_ID,
} nmo_engine_game_info_field_t;

NMO_API nmo_status_t nmo_engine_interface_register(nmo_engine_t *engine);

/** Create the current GameInfo and return its handle. An existing instance returns 0 in out_handle. */
NMO_API nmo_status_t nmo_engine_game_info_create(nmo_engine_t *engine, const char *registry_path,
                                                int32_t *out_handle);
/** Return the current handle, or 0 when there is no GameInfo. */
NMO_API int32_t nmo_engine_game_info_handle(const nmo_engine_t *engine);
NMO_API bool nmo_engine_game_info_delete(nmo_engine_t *engine, int32_t handle);
NMO_API bool nmo_engine_game_info_read_field(const nmo_engine_t *engine, int32_t handle,
    nmo_engine_game_info_field_t field, int32_t *out);
NMO_API void nmo_engine_game_info_write_field(nmo_engine_t *engine, int32_t handle,
    nmo_engine_game_info_field_t field, int32_t value);
/** Read the requested number of bytes from the fixed-width game or level name. */
NMO_API bool nmo_engine_game_info_read_name(const nmo_engine_t *engine, int32_t handle, bool level,
                                            void *out, size_t size);
/** Replace the supplied prefix of the game or level name, preserving the remaining bytes. */
NMO_API void nmo_engine_game_info_write_name(nmo_engine_t *engine, int32_t handle, bool level,
                                             const void *bytes, size_t size);
/** Compose the current GameInfo's registry path with a suffix. */
NMO_API nmo_status_t nmo_engine_game_info_registry_key(const nmo_engine_t *engine, const char *suffix,
                                                      char *out, size_t size);

/** Queue a CMO load with the current GameInfo. Returns NOT_FOUND when there is no GameInfo. */
NMO_API nmo_status_t nmo_engine_interface_load_cmo(nmo_engine_t *engine, const char *name);
NMO_API void nmo_engine_interface_set_task_switch(nmo_engine_t *engine, bool enabled);
NMO_API void nmo_engine_interface_set_rookie(nmo_engine_t *engine, bool enabled);
NMO_API bool nmo_engine_interface_is_rookie(const nmo_engine_t *engine);

/**
 * Keep, forget, read or write an array's first row under its name and CMO.
 * An absent entry returns NMO_ERR_NOT_FOUND. Installing a duplicate returns
 * NMO_ERR_ALREADY_EXISTS.
 */
NMO_API nmo_status_t nmo_engine_interface_install_array(nmo_engine_t *engine, nmo_object_id_t array,
                                                       const char *cmo);
NMO_API nmo_status_t nmo_engine_interface_uninstall_array(nmo_engine_t *engine, nmo_object_id_t array,
                                                         const char *cmo);
NMO_API nmo_status_t nmo_engine_interface_read_array(nmo_engine_t *engine, nmo_object_id_t array,
                                                    const char *cmo);
NMO_API nmo_status_t nmo_engine_interface_write_array(nmo_engine_t *engine, nmo_object_id_t array,
                                                     const char *cmo);

/** Replace the target array with the host's driver or display mode list. */
NMO_API bool nmo_engine_list_render_drivers(nmo_engine_t *engine, nmo_object_id_t array);
NMO_API bool nmo_engine_list_screen_modes(nmo_engine_t *engine, int32_t driver, nmo_object_id_t array);
/** Ask the player to switch display mode. The host applies the change if it accepts. */
NMO_API bool nmo_engine_request_screen_mode(nmo_engine_t *engine, int32_t driver, int32_t mode);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_INTERFACE_H */
