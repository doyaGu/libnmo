/** @file cameras.h Internal registration for the Cameras.dll block suite. */

#ifndef NMO_BB_VIRTOOLS_CAMERAS_H
#define NMO_BB_VIRTOOLS_CAMERAS_H

#include "engine/nmo_engine.h"

nmo_status_t bb_virtools_register_cameras(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_camera_settings(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_camera_orbit(nmo_engine_t *engine);

#endif /* NMO_BB_VIRTOOLS_CAMERAS_H */
