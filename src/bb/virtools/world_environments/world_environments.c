/** @file world_environments.c Registration for WorldEnvironments.dll. */

#include "world_environments.h"

#include "engine/sdk/nmo_engine_sky.h"

nmo_status_t bb_virtools_register_world_environments(nmo_engine_t *engine)
{
    nmo_status_t status = nmo_engine_sky_register(engine);
    if (status == NMO_OK) status = bb_virtools_register_environment_settings(engine);
    if (status == NMO_OK) status = bb_virtools_register_environment_skies(engine);
    return status;
}
