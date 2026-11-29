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

/* CKSprite3D keeps size in its local box; signed extents are preserved. */
typedef struct eng_sprite3d {
    nmo_object_id_t id, material;
    uint32_t mode;
    nmo_vector2_t min, max, offset;
    nmo_rect_t uv_rect;
} eng_sprite3d_t;

/* The 3D sprite module's state (the engine's sprites3d) */
typedef struct eng_sprites3d {
    ENG_VEC(eng_sprite3d_t) sprites_3d;
    eng_map_t sprite_3d_map;
} eng_sprites3d_t;

eng_sprite3d_t *eng_sprite3d(nmo_engine_t *engine, nmo_object_id_t id);
void eng_sprite3d_from_state(const nmo_engine_t *engine, nmo_object_id_t id,
    const nmo_sprite3d_state_t *state, eng_sprite3d_t *out);
bool eng_sprite3d_set_size(nmo_engine_t *engine, nmo_object_id_t id, nmo_vector2_t size);
bool eng_sprite3d_set_offset(nmo_engine_t *engine, nmo_object_id_t id, nmo_vector2_t offset);

void eng_sprite3d_corners(const eng_sprite3d_t *state, const eng_entity_t *entity, const float camera[16],
                          float corners[4][3]);
bool eng_draw_sprite3d(nmo_engine_t *engine, const eng_entity_t *entity, const float camera[16]);

/* The module's object kind, which src/engine/modules.c adds to every engine */
extern const eng_object_kind_t eng_sprite3d_kind;

/* The module's manager, which src/engine/modules.c adds to every engine */
extern const eng_manager_desc_t eng_sprites3d_desc;

#endif /* ENG_OBJECTS_SPRITE3D_SPRITE3D_H */
