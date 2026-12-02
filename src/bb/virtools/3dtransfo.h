#ifndef NMO_BB_VIRTOOLS_3DTRANSFO_H
#define NMO_BB_VIRTOOLS_3DTRANSFO_H

#include "engine/sdk/nmo_engine_block.h"

nmo_status_t bb_virtools_register_3dtransfo(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_position(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_matrix(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_move_to(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_curve_follow(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_curve_properties(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_mimic(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_billboard(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_portals(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_portal_management(nmo_engine_t *engine);

#endif
