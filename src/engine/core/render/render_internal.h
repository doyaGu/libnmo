/** @file render_internal.h Helpers the engine's render state files share. */

#ifndef NMO_ENGINE_RENDER_INTERNAL_H
#define NMO_ENGINE_RENDER_INTERNAL_H

#include "../../engine_block_util.h"
#include "object/builtin/nmo_mesh_schemas.h"

/* CK_OBJECT_FLAGS the render state keeps */
#define OBJECT_VISIBLE 0x40
#define OBJECT_HIERARCHICAL_HIDE 0x200

void eng_release_mesh_copy(eng_mesh_copy_t *copy);
void eng_color_floats(uint32_t argb, float out[4]);
uint32_t eng_color_argb(const float c[4]);
int32_t eng_object_flags(const nmo_engine_t *engine, nmo_object_id_t id);
eng_render_size_t eng_render_frame_size(const nmo_engine_t *engine);
const nmo_mesh_state_t *eng_mesh_state(const nmo_engine_t *engine, nmo_object_id_t mesh);
bool eng_mesh_transparent(nmo_engine_t *engine, nmo_object_id_t mesh,
                          const nmo_mesh_state_t *state);
void eng_sprite3d_corners(const eng_sprite3d_t *state, const eng_entity_t *entity, const float camera[16],
                          float corners[4][3]);
bool eng_draw_sprite3d(nmo_engine_t *engine, const eng_entity_t *entity, const float camera[16]);
bool eng_push_draw(nmo_engine_t *engine, nmo_engine_draw_t **out);
void eng_render_2d_root(nmo_engine_t *engine, bool background, float width, float height);

#endif /* NMO_ENGINE_RENDER_INTERNAL_H */
