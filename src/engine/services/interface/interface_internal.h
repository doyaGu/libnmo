/** @file interface_internal.h Region-owned game and interface state. */

#ifndef ENG_SERVICES_INTERFACE_INTERFACE_INTERNAL_H
#define ENG_SERVICES_INTERFACE_INTERFACE_INTERNAL_H

#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_interface.h"

typedef struct game_info {
    int32_t handle;
    char game_name[NMO_ENGINE_GAME_INFO_NAME_SIZE], level_name[NMO_ENGINE_GAME_INFO_NAME_SIZE];
    char registry_path[512];
    int32_t fields[NMO_ENGINE_LEVEL_ID + 1];
} game_info_t;

/* A saved first row can outlive the array's CMO. Keep text and parameter bytes by value. */
typedef struct installed_cell {
    int32_t type;
    uint32_t value;
    char *text;
    void *data;
    size_t size;
    nmo_guid_t parameter_type;
} installed_cell_t;

typedef struct installed_array {
    char cmo[125], name[125];
    ENG_VEC(installed_cell_t) elements;
} installed_array_t;

typedef struct interface_state {
    game_info_t *game_info;
    int32_t game_infos_made;
    char cmo_name[512];
    bool task_switch, rookie;
    ENG_VEC(installed_array_t) arrays;
} interface_state_t;

interface_state_t *eng_interface_state(const nmo_engine_t *engine);
void eng_interface_free_arrays(nmo_engine_t *engine, interface_state_t *state);

#endif /* ENG_SERVICES_INTERFACE_INTERFACE_INTERNAL_H */
