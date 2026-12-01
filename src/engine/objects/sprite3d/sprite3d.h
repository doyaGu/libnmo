/**
 * @file objects/sprite3d/sprite3d.h
 * @brief 3D sprites in their run time state (objects/sprite3d/sprites3d.c).
 */

#ifndef ENG_OBJECTS_SPRITE3D_SPRITE3D_H
#define ENG_OBJECTS_SPRITE3D_SPRITE3D_H

#include "../../kernel/base/base.h"
#include "../../kernel/entity3d/transform.h"
#include "engine/nmo_engine_render.h"

#include "object/builtin/nmo_sprite3d_schemas.h"

/* A 3D sprite's state is the world's CKSprite3D layer, in CK's runtime form (the local box,
   offset, UV rectangle, mode and material); NULL for an object that is not a live 3D sprite */
const nmo_sprite3d_state_t *eng_sprite3d(const nmo_engine_t *engine, nmo_object_id_t id);
/* The same, to change in place; the sprite then holds the data CK always saves */
nmo_sprite3d_state_t *eng_sprite3d_mut(nmo_engine_t *engine, nmo_object_id_t id);
/* The sprite's material, 0 for none */
nmo_object_id_t eng_sprite3d_material(const nmo_engine_t *engine, nmo_object_id_t id);
bool eng_sprite3d_set_material(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t material);
bool eng_sprite3d_set_size(nmo_engine_t *engine, nmo_object_id_t id, nmo_vector2_t size);
bool eng_sprite3d_set_offset(nmo_engine_t *engine, nmo_object_id_t id, nmo_vector2_t offset);

void eng_sprite3d_corners(const nmo_sprite3d_state_t *state, const eng_entity_t *entity, const float camera[16],
                          float corners[4][3]);
bool eng_draw_sprite3d(nmo_engine_t *engine, const eng_entity_t *entity, const float camera[16]);

/* The module's object kind, which src/engine/modules.c adds to every engine */
extern const eng_object_kind_t eng_sprite3d_kind;

#endif /* ENG_OBJECTS_SPRITE3D_SPRITE3D_H */
