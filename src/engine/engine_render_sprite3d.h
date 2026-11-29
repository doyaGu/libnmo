/**
 * @file engine_render_sprite3d.h
 * @brief 3D sprites in their run time state (render/sprites3d.c).
 */

#ifndef ENG_RENDER_SPRITE3D_H
#define ENG_RENDER_SPRITE3D_H

#include "engine_render.h"

#include "object/builtin/nmo_sprite3d_schemas.h"

eng_sprite3d_t *eng_sprite3d(nmo_engine_t *engine, nmo_object_id_t id);
void eng_sprite3d_from_state(const nmo_engine_t *engine, nmo_object_id_t id,
    const nmo_sprite3d_state_t *state, eng_sprite3d_t *out);
bool eng_sprite3d_set_size(nmo_engine_t *engine, nmo_object_id_t id, nmo_vector2_t size);
bool eng_sprite3d_set_offset(nmo_engine_t *engine, nmo_object_id_t id, nmo_vector2_t offset);
void eng_copy_sprite3d(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target,
    const nmo_object_id_t *originals, const nmo_object_id_t *copies, size_t count);

/* The module's object kind, which src/engine/modules.c adds to every engine */
extern const eng_object_kind_t eng_sprite3d_kind;

#endif /* ENG_RENDER_SPRITE3D_H */
