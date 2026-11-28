/** @file lights.h Internal registration for the Lights.dll block suite. */

#ifndef NMO_BB_VIRTOOLS_LIGHTS_H
#define NMO_BB_VIRTOOLS_LIGHTS_H

#include "engine/nmo_engine.h"

nmo_status_t bb_virtools_register_lights(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_light_settings(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_light_progression(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_light_sprite(nmo_engine_t *engine);

#endif /* NMO_BB_VIRTOOLS_LIGHTS_H */
