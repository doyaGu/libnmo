/**
 * @file virtools.h
 * @brief Registration for the Virtools block pack, by DLL or Logics category.
 */

#ifndef NMO_BB_VIRTOOLS_INTERNAL_H
#define NMO_BB_VIRTOOLS_INTERNAL_H

#include "3dtransfo.h"
#include "logics/logics.h"
#include "cameras/cameras.h"
#include "interface.h"
#include "lights/lights.h"
#include "sounds/sounds.h"
#include "visuals/visuals.h"
#include "world_environments/world_environments.h"
#include "bb/nmo_bb_virtools.h"

nmo_status_t bb_virtools_register_narratives(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_characters(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_controllers(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_sound_spectrum(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_midi(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_materials(nmo_engine_t *engine);
nmo_status_t eng_register_addons(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_lightmap(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_collisions(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_grids(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_mesh_modifiers(nmo_engine_t *engine);

#endif /* NMO_BB_VIRTOOLS_INTERNAL_H */
