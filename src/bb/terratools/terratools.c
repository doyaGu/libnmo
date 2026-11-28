/**
 * @file terratools.c
 * @brief Registering the Terratools pack: the TT_* building block DLLs.
 */

#include "bb/nmo_bb_terratools.h"
#include "database/database.h"
#include "gravity/gravity.h"
#include "interface_manager/interface_manager.h"
#include "particles/particles.h"
#include "toolbox.h"

/* The DLLs' blocks, in the order they are registered */
static nmo_status_t (*const terratools_sets[])(nmo_engine_t *engine) = {
    bb_tt_register_database,
    bb_tt_register_interface_manager,
    bb_tt_register_toolbox,
    bb_tt_register_gravity,
    bb_tt_register_particles,
};

nmo_status_t nmo_bb_terratools_register(nmo_engine_t *engine)
{
    if (engine == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_status_t status = NMO_OK;
    for (size_t i = 0; status == NMO_OK && i < sizeof(terratools_sets) / sizeof(terratools_sets[0]);
         i++) {
        status = terratools_sets[i](engine);
    }
    return status;
}
