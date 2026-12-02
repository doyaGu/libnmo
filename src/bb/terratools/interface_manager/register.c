/** @file register.c Register the TT Interface Manager building blocks. */

#include "interface_manager.h"

static const nmo_engine_block_desc_t interface_blocks[] = {
    {NMO_GUID_INIT(0x5bc50af4, 0x41e92536), "TT Exit to System", tt_interface_exit_to_system, NULL, NULL},
    {NMO_GUID_INIT(0x0694658d, 0x7ffd236f), "TT Player Active", tt_interface_player_active, NULL, NULL},
    {NMO_GUID_INIT(0x62d00456, 0x30eb4245), "TT List Driver", tt_interface_list_driver, NULL, NULL},
    {NMO_GUID_INIT(0x4e7a0194, 0x040328fd), "TT List ScreenModes", tt_interface_list_screen_modes, NULL, NULL},
    {NMO_GUID_INIT(0x460044b5, 0x6e927b66), "TT_ReadRegistry", tt_interface_read_registry, NULL, NULL},
    {NMO_GUID_INIT(0x38b84d97, 0x13932f28), "TT Change ScreenMode", tt_interface_change_screen_mode, NULL, NULL},
    {NMO_GUID_INIT(0x0b585f6f, 0x46253c21), "TT Restart CMO", tt_interface_restart_cmo, NULL, NULL},
    {NMO_GUID_INIT(0x63dd09a7, 0x567f7218), "TT Load CMO", tt_interface_load_cmo, NULL, NULL},
    {NMO_GUID_INIT(0x41f47ec4, 0x69470bbd), "TT Install Array", tt_interface_install_array, NULL, NULL},
    {NMO_GUID_INIT(0x07414af4, 0x505e52ee), "TT Write Array", tt_interface_write_array, NULL, NULL},
    {NMO_GUID_INIT(0x5c825017, 0x6d367973), "TT Read Array", tt_interface_read_array, NULL, NULL},
    {NMO_GUID_INIT(0x77dd56cf, 0x63dc30b4), "TT Uninstall Array", tt_interface_uninstall_array, NULL, NULL},
    {NMO_GUID_INIT(0x0a8b6c27, 0x402b43b4), "TT Create new GameInfo", tt_interface_create_game_info, NULL, NULL},
    {NMO_GUID_INIT(0x56173aa5, 0x73ff1a7f), "TT Exists GameInfo ?", tt_interface_exists_game_info, NULL, NULL},
    {NMO_GUID_INIT(0x29f17890, 0x2e0117a2), "TT Delete GameInfo ", tt_interface_delete_game_info, NULL, NULL},
    {NMO_GUID_INIT(0x12a40e8f, 0x6f2d0613), "TT Limit Framerate", tt_interface_limit_framerate, NULL, NULL},
    {NMO_GUID_INIT(0x70936783, 0x7fee4a3b), "TT Window Activate?", tt_interface_window_activate, NULL, NULL},
    {NMO_GUID_INIT(0x10043a79, 0x03ba2461), "TT Set TaskSwitchHandler", tt_interface_set_task_switch_handler, NULL, NULL},
    {NMO_GUID_INIT(0x7c805c49, 0x78a601d3), "TT Set Game Data", tt_interface_set_game_data, NULL, NULL},
    {NMO_GUID_INIT(0x2a5a3d0b, 0x04e6466c), "TT Set Game Score", tt_interface_set_game_score, NULL, NULL},
    {NMO_GUID_INIT(0x78587cf6, 0x0ddb1bb0), "TT Set Game Bonus", tt_interface_set_game_bonus, NULL, NULL},
    {NMO_GUID_INIT(0x30641426, 0x12403bb9), "TT Set Game Name", tt_interface_set_game_name, NULL, NULL},
    {NMO_GUID_INIT(0x36af3944, 0x67c75aa7), "TT Set Game ID", tt_interface_set_game_id, NULL, NULL},
    {NMO_GUID_INIT(0x16875322, 0x72422c5c), "TT  Get Game Data", tt_interface_get_game_data, NULL, NULL},
    {NMO_GUID_INIT(0x34951557, 0x4d180895), "TT Get Game Score", tt_interface_get_game_score, NULL, NULL},
    {NMO_GUID_INIT(0x12480cb5, 0x4816349f), "TT Get Game Bonus", tt_interface_get_game_bonus, NULL, NULL},
    {NMO_GUID_INIT(0x39b21b0c, 0x5db65810), "TT Get Game Name", tt_interface_get_game_name, NULL, NULL},
    {NMO_GUID_INIT(0x63527b75, 0x1f9a40d9), "TT Get Game ID", tt_interface_get_game_id, NULL, NULL},
    {NMO_GUID_INIT(0x02030ea1, 0x30182971), "TT Set Level Data", tt_interface_set_level_data, NULL, NULL},
    {NMO_GUID_INIT(0x568e2c3c, 0x24547ef7), "TT Set Level Score", tt_interface_set_level_score, NULL, NULL},
    {NMO_GUID_INIT(0x0cf151b2, 0x0b1b6001), "TT Set Level Reached", tt_interface_set_level_reached, NULL, NULL},
    {NMO_GUID_INIT(0x4f9b6fa1, 0x57040b1b), "TT Set Level Bonus", tt_interface_set_level_bonus, NULL, NULL},
    {NMO_GUID_INIT(0x7aec3d66, 0x4aa904c5), "TT Set Level Name", tt_interface_set_level_name, NULL, NULL},
    {NMO_GUID_INIT(0x20b86a4c, 0x3c62472a), "TT Set Level ID", tt_interface_set_level_id, NULL, NULL},
    {NMO_GUID_INIT(0x6bca40f9, 0x42641a24), "TT Get Level Data", tt_interface_get_level_data, NULL, NULL},
    {NMO_GUID_INIT(0x7fe65a65, 0x490a49b5), "TT Get Level Score", tt_interface_get_level_score, NULL, NULL},
    {NMO_GUID_INIT(0x2e8344e0, 0x05101432), "TT Get Level Reached", tt_interface_get_level_reached, NULL, NULL},
    {NMO_GUID_INIT(0x573705fa, 0x1710468e), "TT Get Level Bonus", tt_interface_get_level_bonus, NULL, NULL},
    {NMO_GUID_INIT(0x6a3d4643, 0x4f0462dd), "TT Get Level Name", tt_interface_get_level_name, NULL, NULL},
    {NMO_GUID_INIT(0x649011fe, 0x437d5918), "TT Get Level ID", tt_interface_get_level_id, NULL, NULL},
    {NMO_GUID_INIT(0x74a35f75, 0x3ad00faa), "TT Set String Value To Registry", tt_interface_set_string_registry, NULL, NULL},
    {NMO_GUID_INIT(0x175c07d1, 0x1d235544), "TT Set Integer Value To Registry", tt_interface_set_int_registry, NULL, NULL},
    {NMO_GUID_INIT(0x0060522f, 0x041d4c1f), "TT Set Float Value To Registry", tt_interface_set_float_registry, NULL, NULL},
    {NMO_GUID_INIT(0x69fb3783, 0x50262517), "TT Set Boolean Value To Registry", tt_interface_set_bool_registry, NULL, NULL},
    {NMO_GUID_INIT(0x75ff55a7, 0x378205d0), "TT Get String Value From Registry", tt_interface_get_string_registry, NULL, NULL},
    {NMO_GUID_INIT(0x50c02b30, 0x2e5a2eda), "TT Get Integer Value From Registry", tt_interface_get_int_registry, NULL, NULL},
    {NMO_GUID_INIT(0x00fe6fe4, 0x12a66150), "TT Get Float Value From Registry", tt_interface_get_float_registry, NULL, NULL},
    {NMO_GUID_INIT(0x5ace7e01, 0x199b76fd), "TT Get Boolean Value From Registry", tt_interface_get_bool_registry, NULL, NULL},
    {NMO_GUID_INIT(0x7aa8084e, 0x1ee229b7), "TT_WriteRegistry", tt_interface_write_registry, NULL, NULL},
    {NMO_GUID_INIT(0x77de64df, 0x694f141f), "TT Set Rookie", tt_interface_set_rookie, NULL, NULL},
    {NMO_GUID_INIT(0x6dc06abb, 0x44451de5), "TT Is Rookie", tt_interface_is_rookie, NULL, NULL},
};

nmo_status_t bb_tt_register_interface_manager(nmo_engine_t *engine)
{
    nmo_status_t status = tt_interface_register_manager(engine);
    return status == NMO_OK
        ? bb_register_blocks(engine, interface_blocks, sizeof(interface_blocks) / sizeof(interface_blocks[0]))
        : status;
}
