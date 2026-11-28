/** @file player.c Player commands, window state and display-mode blocks. */

#include "interface_manager.h"

#include "engine/nmo_engine_render.h"

/*
 * TT Exit to System: asks the player to quit (nmo_engine_exit_requested());
 * its input stays active, as in the original.
 */
int tt_interface_exit_to_system(nmo_engine_block_t *b)
{
    nmo_engine_post_player_message(nmo_engine_block_engine(b), NMO_ENGINE_PLAYER_EXIT_TO_SYSTEM, 0, 0, NULL);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* TT Player Active: Active outside interface mode (In stays active, as in the original). */
int tt_interface_player_active(nmo_engine_block_t *b)
{
    bb_activate_output(b, nmo_engine_in_interface_mode(nmo_engine_block_engine(b)) ? 1 : 0);
    return NMO_ENGINE_BR_OK;
}

int tt_interface_list_driver(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t array = nmo_engine_block_get_input_object(b, 0);
    bool listed = nmo_engine_list_render_drivers(engine, array);
    if (listed) {
        bb_set_output_int(b, 0, 0);
    }
    bb_activate_output(b, listed ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

int tt_interface_list_screen_modes(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t driver = bb_input_int(b, 0, 0);
    nmo_object_id_t array = nmo_engine_block_get_input_object(b, 1);
    bool listed = nmo_engine_list_screen_modes(engine, driver, array);
    if (listed) {
        bb_set_output_int(b, 0, nmo_engine_screen_mode(engine));
    }
    bb_activate_output(b, listed ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

/* The host accepts or refuses the requested mode synchronously. */
int tt_interface_change_screen_mode(nmo_engine_block_t *b)
{
    int32_t driver = bb_input_int(b, 0, 0);
    int32_t mode = bb_input_int(b, 1, 0);
    bool accepted = nmo_engine_request_screen_mode(nmo_engine_block_engine(b), driver, mode);
    bb_activate_output(b, accepted ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

int tt_interface_load_cmo(nmo_engine_block_t *b)
{
    const char *name = bb_input_c_string(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_status_t status = nmo_engine_interface_load_cmo(engine, name);
    if (status == NMO_ERR_INVALID_STATE) {
        nmo_engine_console_write(engine, "LoadCMO: im == NULL", true);
    } else if (status == NMO_ERR_NOT_FOUND) {
        nmo_engine_console_write(engine, "LoadCMO: gameInfo == NULL, exit CMO", true);
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* TT Restart CMO posts the player command even before game info is available. */
int tt_interface_restart_cmo(nmo_engine_block_t *b)
{
    nmo_engine_post_player_message(nmo_engine_block_engine(b), NMO_ENGINE_PLAYER_CMO_RESTART, 0, 0, NULL);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* TT Limit Framerate: posts TT_MSG_LIMIT_FPS with the frame rate (60 without one). */
int tt_interface_limit_framerate(nmo_engine_block_t *b)
{
    nmo_engine_post_player_message(nmo_engine_block_engine(b), NMO_ENGINE_PLAYER_LIMIT_FPS, bb_input_int(b, 0, 60), 0, NULL);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* TT Window Activate?: Activate once after the player's window was activated, else else. */
int tt_interface_window_activate(nmo_engine_block_t *b)
{
    bool activated = nmo_engine_take_window_activation(nmo_engine_block_engine(b));
    bb_activate_output(b, activated ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

/* TT Set TaskSwitchHandler: the task switch flag (on without a value); nothing without a game
   info. */
int tt_interface_set_task_switch_handler(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (nmo_engine_game_info_handle(engine) != 0) {
        bool enabled = bb_input_int(b, 0, 1) == 1;
        nmo_engine_interface_set_task_switch(engine, enabled);
        bb_activate_output(b, 0);
    }
    return NMO_ENGINE_BR_OK;
}

/* TT Set Rookie: a rookie when Is Rookie is exactly 1 (TRUE). */
int tt_interface_set_rookie(nmo_engine_block_t *b)
{
    bb_activate_output(b, 0);
    bool enabled = bb_input_int(b, 0, 0) == 1;
    nmo_engine_interface_set_rookie(nmo_engine_block_engine(b), enabled);
    return NMO_ENGINE_BR_OK;
}

int tt_interface_is_rookie(nmo_engine_block_t *b)
{
    bb_activate_output(b, nmo_engine_interface_is_rookie(nmo_engine_block_engine(b)) ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}
