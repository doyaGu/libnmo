#ifndef NMO_LUA_FOLD_MAP_PARSER_H
#define NMO_LUA_FOLD_MAP_PARSER_H

#include "edit/nmo_behavior_edit.h"

#include <stdbool.h>
#include <stddef.h>

#include "lua.h"

#define NMO_LUA_FOLD_MAP_PARSER_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_LUA_FOLD_MAP_PARSER_API_TIER NMO_API_TIER_ADVANCED_C

bool nmo_lua_fold_map_parse(lua_State *state,
                            int options_index,
                            const char *field_name,
                            nmo_behavior_fold_map_kind_t kind,
                            nmo_behavior_fold_map_t **out_maps,
                            size_t *out_count,
                            const char **out_error);

void nmo_lua_fold_map_free(nmo_behavior_fold_map_t *maps, size_t count);

#endif /* NMO_LUA_FOLD_MAP_PARSER_H */
