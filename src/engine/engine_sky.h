/** @file engine_sky.h Shared mesh allocation and drawing for camera-centered skies. */

#ifndef NMO_ENGINE_SKY_INTERNAL_H
#define NMO_ENGINE_SKY_INTERNAL_H

#include "engine_render.h"

eng_mesh_t *eng_sky_mesh_create(nmo_engine_t *engine, const char *name, int32_t vertices,
                               int32_t faces, int32_t materials);
nmo_engine_draw_t *eng_sky_push(nmo_engine_t *engine, nmo_object_id_t mesh, float fov);

#endif /* NMO_ENGINE_SKY_INTERNAL_H */
