/** @file sprite_coordinates.c Sprite coordinates and source rectangles. */

#include "../context/context.h"
#include "../../objects/entity2d/entity2d.h"
#include "../../objects/sprite3d/sprite3d.h"
#include "../../objects/texture/texture.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "object/nmo_object_enum_defs.h"

bool nmo_engine_entity2d_exists(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return engine != NULL && eng_2d(engine, id) != NULL;
}

bool nmo_engine_apply_sprite_rect(nmo_engine_t *engine, nmo_object_id_t id,
    const nmo_engine_sprite_rect_desc_t *desc)
{
    const nmo_2dentity_state_t *entity = engine != NULL && desc != NULL ? eng_2d(engine, id) : NULL;
    if (entity == NULL) {
        return false;
    }
    bool homogeneous = (entity->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) != 0;
    const nmo_rect_t current = eng_2d_homogeneous(entity);
    float position[2] = {0.0f, 0.0f}, size[2] = {0.0f, 0.0f};
    if (desc->has_position) {
        position[0] = desc->position[0];
        position[1] = desc->position[1];
    } else if (homogeneous) {
        position[0] = current.left;
        position[1] = current.top;
    }
    if (desc->has_size) {
        size[0] = desc->size[0];
        size[1] = desc->size[1];
    } else if (homogeneous) {
        size[0] = current.right - current.left;
        size[1] = current.bottom - current.top;
    }
    if (desc->has_uv) {
        eng_2d_set_source(engine, id, desc->uv);
    }
    /* SetHomogeneousCoordinates, then SetHomogeneousRect */
    nmo_rect_t rect = {position[0], position[1], position[0] + size[0], position[1] + size[1]};
    nmo_2dentity_state_t *written = eng_2d_mut(engine, id);
    if (written == NULL) return false;
    written->flags |= CK_2DENTITY_USEHOMOGENEOUSCOORD;
    written->homogeneous_rect = rect;
    written->has_homogeneous_rect = true;
    return true;
}

bool nmo_engine_entity2d_source_rect(nmo_engine_t *engine, nmo_object_id_t id, nmo_rect_t *out)
{
    const nmo_2dentity_state_t *entity = eng_2d(engine, id);
    if (entity == NULL) return false;
    if (out != NULL) *out = entity->source_rect;
    return true;
}

void nmo_engine_sprite3d_set_offset(nmo_engine_t *engine, nmo_object_id_t id, nmo_vector2_t offset)
{
    eng_sprite3d_set_offset(engine, id, offset);
}

void nmo_engine_sprite3d_set_uv_rect(nmo_engine_t *engine, nmo_object_id_t id, nmo_rect_t rect)
{
    nmo_sprite3d_state_t *sprite = eng_sprite3d_mut(engine, id);
    if (sprite != NULL) sprite->uv_rect = rect;
}
