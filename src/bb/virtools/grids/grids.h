/** @file grids.h Shared helpers for the Grids block pack. */

#ifndef NMO_BB_VIRTOOLS_GRIDS_H
#define NMO_BB_VIRTOOLS_GRIDS_H

#include "../../block_util.h"
#include "core/nmo_math.h"

static inline nmo_vector_t grid_input_vector(nmo_engine_block_t *block, int input, float x, float y, float z)
{
    nmo_vector_t value = {x, y, z};
    nmo_engine_block_get_input_value(block, input, &value, sizeof(value));
    return value;
}

nmo_status_t bb_virtools_register_grids(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_grid_path(nmo_engine_t *engine);

#endif /* NMO_BB_VIRTOOLS_GRIDS_H */
