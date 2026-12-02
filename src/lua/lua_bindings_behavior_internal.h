#ifndef NMO_LUA_BINDINGS_BEHAVIOR_INTERNAL_H
#define NMO_LUA_BINDINGS_BEHAVIOR_INTERNAL_H

#include "lua_bindings_internal.h"
#include "behavior/nmo_script_edit_graph.h"

nmo_status_t nmo_lua_behavior_parse_guid_arg(lua_State *state,
                                             int index,
                                             nmo_guid_t *out_guid);
uint32_t nmo_lua_behavior_optional_flags(lua_State *state,
                                         int index,
                                         uint32_t default_value);
nmo_status_t nmo_lua_behavior_check_active_edit_handle(
    lua_State *state,
    int index,
    nmo_lua_script_edit_tx_handle_data_t **out_handle);

const nmo_lua_function_entry_t *nmo_lua_behavior_graph_functions(
    size_t *out_count);
void nmo_lua_behavior_push_graph_handle_kinds(lua_State *state);
void nmo_lua_behavior_push_graph_op_kinds(lua_State *state);

const nmo_lua_function_entry_t *nmo_lua_behavior_edit_functions(
    size_t *out_count);
void nmo_lua_behavior_push_validation_flags(lua_State *state);
void nmo_lua_behavior_push_operation_slot_flags(lua_State *state);

#endif /* NMO_LUA_BINDINGS_BEHAVIOR_INTERNAL_H */
