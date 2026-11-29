/** @file render_internal.h Helpers the engine's render state files share. */

#ifndef NMO_ENGINE_RENDER_INTERNAL_H
#define NMO_ENGINE_RENDER_INTERNAL_H

#include "../engine_block_util.h"
#include "../engine_render.h"
#include "object/builtin/nmo_mesh_schemas.h"


void eng_release_mesh_copy(eng_mesh_copy_t *copy);
bool eng_push_draw(nmo_engine_t *engine, nmo_engine_draw_t **out);

#endif /* NMO_ENGINE_RENDER_INTERNAL_H */
