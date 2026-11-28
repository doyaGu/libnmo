/** @file world_environments.h Internal registration for WorldEnvironments.dll. */

#ifndef NMO_BB_VIRTOOLS_WORLD_ENVIRONMENTS_H
#define NMO_BB_VIRTOOLS_WORLD_ENVIRONMENTS_H

#include "engine/nmo_engine.h"

nmo_status_t bb_virtools_register_world_environments(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_environment_settings(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_environment_skies(nmo_engine_t *engine);

#endif /* NMO_BB_VIRTOOLS_WORLD_ENVIRONMENTS_H */
