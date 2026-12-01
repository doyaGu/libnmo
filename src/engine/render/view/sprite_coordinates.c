/** @file sprite_coordinates.c Sprite coordinates and source rectangles. */

#include "../../kernel/graph/block_util.h"
#include "engine/nmo_engine_overlay.h"
#include "object/nmo_object_enum_defs.h"

#define SPRITE_INPUT_UV 1
#define SPRITE_INPUT_SIZE 2
#define SPRITE_INPUT_POSITION 4


bool nmo_engine_block_apply_sprite_rect(nmo_engine_block_t *b, nmo_object_id_t id, int32_t inputs, bool uv_pairs)
{
    eng_2d_t *entity = eng_2d_entity(b->engine, id);
    if (entity == NULL) {
        return false;
    }
    int pos = 0;
    bool homogeneous = (entity->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) != 0;
    float position[2] = {0.0f, 0.0f}, size[2] = {0.0f, 0.0f};
    if (inputs & SPRITE_INPUT_POSITION) {
        nmo_engine_block_get_input_value(b, pos++, position, sizeof(position));
    } else if (homogeneous) {
        position[0] = entity->homogeneous.left;
        position[1] = entity->homogeneous.top;
    }
    if (inputs & SPRITE_INPUT_SIZE) {
        nmo_engine_block_get_input_value(b, pos++, size, sizeof(size));
    } else if (homogeneous) {
        size[0] = entity->homogeneous.right - entity->homogeneous.left;
        size[1] = entity->homogeneous.bottom - entity->homogeneous.top;
    }
    if ((inputs & SPRITE_INPUT_UV) && uv_pairs) {
        float left_right[2] = {0.0f, 0.0f}, top_bottom[2] = {0.0f, 0.0f};
        nmo_engine_block_get_input_value(b, pos, left_right, sizeof(left_right));
        nmo_engine_block_get_input_value(b, pos + 1, top_bottom, sizeof(top_bottom));
        entity->source = (nmo_rect_t){left_right[0], top_bottom[0], left_right[1], top_bottom[1]};
    } else if (inputs & SPRITE_INPUT_UV) {
        nmo_engine_block_get_input_value(b, pos, &entity->source, sizeof(entity->source));
    }
    /* SetHomogeneousCoordinates, then SetHomogeneousRect */
    nmo_rect_t rect = {position[0], position[1], position[0] + size[0], position[1] + size[1]};
    entity->flags |= CK_2DENTITY_USEHOMOGENEOUSCOORD;
    entity->homogeneous = rect;
    return true;
}

bool nmo_engine_entity2d_source_rect(nmo_engine_t *engine, nmo_object_id_t id, nmo_rect_t *out)
{
    const eng_2d_t *entity = eng_2d_entity(engine, id);
    if (entity == NULL) return false;
    if (out != NULL) *out = entity->source;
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
