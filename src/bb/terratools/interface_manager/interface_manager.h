/** @file interface_manager.h Entry points for TT_InterfaceManager_RT. */

#ifndef NMO_BB_TT_INTERFACE_MANAGER_H
#define NMO_BB_TT_INTERFACE_MANAGER_H

#include "../../block_util.h"
#include "engine/nmo_engine_host.h"

#define TT_GAME_INFO_NAME_SIZE 128

typedef enum tt_game_info_field {
    TT_GAME_SCORE,
    TT_GAME_BONUS,
    TT_GAME_ID,
    TT_LEVEL_SCORE,
    TT_LEVEL_BONUS,
    TT_LEVEL_REACHED,
    TT_LEVEL_ID,
} tt_game_info_field_t;

nmo_status_t tt_interface_register_manager(nmo_engine_t *runtime);
nmo_status_t tt_game_info_create(nmo_engine_t *runtime, const char *registry_path, int32_t *out_handle);
int32_t tt_game_info_handle(const nmo_engine_t *runtime);
bool tt_game_info_delete(nmo_engine_t *runtime, int32_t handle);
bool tt_game_info_read_field(const nmo_engine_t *runtime, int32_t handle,
                             tt_game_info_field_t field, int32_t *out);
void tt_game_info_write_field(nmo_engine_t *runtime, int32_t handle,
                              tt_game_info_field_t field, int32_t value);
bool tt_game_info_read_name(const nmo_engine_t *runtime, int32_t handle, bool level,
                            void *out, size_t size);
void tt_game_info_write_name(nmo_engine_t *runtime, int32_t handle, bool level,
                             const void *bytes, size_t size);
nmo_status_t tt_game_info_registry_key(const nmo_engine_t *runtime, const char *suffix,
                                       char *out, size_t size);
nmo_status_t tt_interface_load_cmo_request(nmo_engine_t *runtime, const char *name);
void tt_interface_set_task_switch(nmo_engine_t *runtime, bool enabled);
void tt_interface_set_rookie_flag(nmo_engine_t *runtime, bool enabled);
bool tt_interface_get_rookie_flag(const nmo_engine_t *runtime);
nmo_status_t tt_interface_install_array_entry(nmo_engine_t *runtime, nmo_object_id_t array,
                                              const char *cmo);
nmo_status_t tt_interface_uninstall_array_entry(nmo_engine_t *runtime, nmo_object_id_t array,
                                                const char *cmo);
nmo_status_t tt_interface_read_array_entry(nmo_engine_t *runtime, nmo_object_id_t array,
                                           const char *cmo);
nmo_status_t tt_interface_write_array_entry(nmo_engine_t *runtime, nmo_object_id_t array,
                                            const char *cmo);
bool tt_interface_drivers(nmo_engine_t *runtime, nmo_object_id_t array);
bool tt_interface_screen_modes(nmo_engine_t *runtime, int32_t driver, nmo_object_id_t array);
bool tt_interface_request_mode(nmo_engine_t *runtime, int32_t driver, int32_t mode);

nmo_status_t bb_tt_register_interface_manager(nmo_engine_t *engine);

int tt_interface_exit_to_system(nmo_engine_block_t *block);
int tt_interface_player_active(nmo_engine_block_t *block);
int tt_interface_list_driver(nmo_engine_block_t *block);
int tt_interface_list_screen_modes(nmo_engine_block_t *block);
int tt_interface_read_registry(nmo_engine_block_t *block);
int tt_interface_change_screen_mode(nmo_engine_block_t *block);
int tt_interface_restart_cmo(nmo_engine_block_t *block);
int tt_interface_load_cmo(nmo_engine_block_t *block);
int tt_interface_install_array(nmo_engine_block_t *block);
int tt_interface_write_array(nmo_engine_block_t *block);
int tt_interface_read_array(nmo_engine_block_t *block);
int tt_interface_uninstall_array(nmo_engine_block_t *block);
int tt_interface_create_game_info(nmo_engine_block_t *block);
int tt_interface_exists_game_info(nmo_engine_block_t *block);
int tt_interface_delete_game_info(nmo_engine_block_t *block);
int tt_interface_limit_framerate(nmo_engine_block_t *block);
int tt_interface_window_activate(nmo_engine_block_t *block);
int tt_interface_set_task_switch_handler(nmo_engine_block_t *block);
int tt_interface_set_game_data(nmo_engine_block_t *block);
int tt_interface_set_game_score(nmo_engine_block_t *block);
int tt_interface_set_game_bonus(nmo_engine_block_t *block);
int tt_interface_set_game_name(nmo_engine_block_t *block);
int tt_interface_set_game_id(nmo_engine_block_t *block);
int tt_interface_get_game_data(nmo_engine_block_t *block);
int tt_interface_get_game_score(nmo_engine_block_t *block);
int tt_interface_get_game_bonus(nmo_engine_block_t *block);
int tt_interface_get_game_name(nmo_engine_block_t *block);
int tt_interface_get_game_id(nmo_engine_block_t *block);
int tt_interface_set_level_data(nmo_engine_block_t *block);
int tt_interface_set_level_score(nmo_engine_block_t *block);
int tt_interface_set_level_reached(nmo_engine_block_t *block);
int tt_interface_set_level_bonus(nmo_engine_block_t *block);
int tt_interface_set_level_name(nmo_engine_block_t *block);
int tt_interface_set_level_id(nmo_engine_block_t *block);
int tt_interface_get_level_data(nmo_engine_block_t *block);
int tt_interface_get_level_score(nmo_engine_block_t *block);
int tt_interface_get_level_reached(nmo_engine_block_t *block);
int tt_interface_get_level_bonus(nmo_engine_block_t *block);
int tt_interface_get_level_name(nmo_engine_block_t *block);
int tt_interface_get_level_id(nmo_engine_block_t *block);
int tt_interface_set_string_registry(nmo_engine_block_t *block);
int tt_interface_set_int_registry(nmo_engine_block_t *block);
int tt_interface_set_float_registry(nmo_engine_block_t *block);
int tt_interface_set_bool_registry(nmo_engine_block_t *block);
int tt_interface_get_string_registry(nmo_engine_block_t *block);
int tt_interface_get_int_registry(nmo_engine_block_t *block);
int tt_interface_get_float_registry(nmo_engine_block_t *block);
int tt_interface_get_bool_registry(nmo_engine_block_t *block);
int tt_interface_write_registry(nmo_engine_block_t *block);
int tt_interface_set_rookie(nmo_engine_block_t *block);
int tt_interface_is_rookie(nmo_engine_block_t *block);

#endif /* NMO_BB_TT_INTERFACE_MANAGER_H */
