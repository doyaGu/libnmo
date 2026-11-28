/** @file sounds.h Internal registration for the Sounds.dll block suite. */

#ifndef NMO_BB_VIRTOOLS_SOUNDS_H
#define NMO_BB_VIRTOOLS_SOUNDS_H

#include "engine/nmo_engine.h"

nmo_status_t bb_virtools_register_sounds(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_sound_playback(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_sound_placement(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_sound_manager(nmo_engine_t *engine);
nmo_status_t bb_virtools_configure_sound_callbacks(nmo_engine_t *engine);

#endif /* NMO_BB_VIRTOOLS_SOUNDS_H */
