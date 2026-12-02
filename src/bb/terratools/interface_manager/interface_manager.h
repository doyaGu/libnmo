/** @file interface_manager.h Entry points for TT_InterfaceManager_RT. */

#ifndef NMO_BB_TT_INTERFACE_MANAGER_H
#define NMO_BB_TT_INTERFACE_MANAGER_H

#include "../../block_util.h"
#include "engine/sdk/nmo_engine_interface.h"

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
