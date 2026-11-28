/** @file materials.h Registration and shared slot playback for the Materials suite. */

#ifndef NMO_BB_VIRTOOLS_MATERIALS_H
#define NMO_BB_VIRTOOLS_MATERIALS_H

#include "engine/nmo_engine_block.h"

int virtools_movie_player(nmo_engine_block_t *block);
nmo_status_t bb_virtools_register_material_mapping(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_material_bitmaps(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_material_projection(nmo_engine_t *engine);

#endif /* NMO_BB_VIRTOOLS_MATERIALS_H */
