/* An animation's merge factor and sources, the world's. */
#include "../../engine_internal.h"
#include "animation.h"
#include "animation_character.h"
#include "object/nmo_class_ids.h"

float eng_animation_merge_factor(const nmo_engine_t *engine, nmo_object_id_t animation)
{
    if (eng_destroyed(engine, animation)) return 0;
    nmo_world_row_t object_row;
    bool object_found = nmo_world_resolve(engine->world, animation, &object_row);
    if (!object_found) return 0;
    uint32_t type = object_row.class_id;
    if (type == NMO_CID_OBJECTANIMATION)
        return ((const nmo_objectanimation_state_t *)nmo_world_row_get(&object_row, NMO_CID_OBJECTANIMATION))->merge_factor;
    if (type == NMO_CID_KEYEDANIMATION)
        return ((const nmo_keyedanimation_state_t *)nmo_world_row_get(&object_row, NMO_CID_KEYEDANIMATION))->merge_factor;
    return 0;
}

/* An object or keyed animation's merge factor, the world's */
static bool blend_factor(nmo_engine_t *engine, nmo_object_id_t animation, float factor)
{
    uint32_t type = nmo_world_class(engine->world, animation);
    if (type == NMO_CID_OBJECTANIMATION) {
        nmo_objectanimation_state_t *state = nmo_world_get_mut(engine->world, animation, NMO_CID_OBJECTANIMATION);
        if (state == NULL) return false;
        state->merge_factor = factor;
        return true;
    }
    nmo_keyedanimation_state_t *state = type == NMO_CID_KEYEDANIMATION
        ? nmo_world_get_mut(engine->world, animation, NMO_CID_KEYEDANIMATION) : NULL;
    if (state == NULL) return false;
    state->merge_factor = factor;
    return true;
}

bool eng_animation_set_merge_factor(nmo_engine_t *engine, nmo_object_id_t animation, float factor)
{
    if (eng_destroyed(engine, animation)) return false;
    uint32_t type = nmo_world_class(engine->world, animation);
    if (type == NMO_CID_ANIMATION) return true; /* Base virtual method is empty. */
    if (type != NMO_CID_OBJECTANIMATION && type != NMO_CID_KEYEDANIMATION) return false;
    if (!blend_factor(engine,animation,factor)) return false;
    if (type == NMO_CID_KEYEDANIMATION) {
        const nmo_keyedanimation_state_t *state = nmo_world_get(engine->world, animation, NMO_CID_KEYEDANIMATION);
        for (uint32_t i = 0; state->animation_ids != NULL && i < state->animation_count; i++) {
            nmo_object_id_t part = nmo_world_ref(engine->world,animation,&state->animation_ids[i]);
            if (nmo_world_class(engine->world, part) == NMO_CID_OBJECTANIMATION && !blend_factor(engine,part,factor)) return false;
            state = nmo_world_get(engine->world, animation, NMO_CID_KEYEDANIMATION);
        }
    }
    return true;
}

nmo_object_id_t eng_animation_merge_source(const nmo_engine_t *engine, nmo_object_id_t animation, bool second)
{
    nmo_world_row_t object_row;
    nmo_world_resolve(engine->world, animation, &object_row);
    if (object_row.class_id != NMO_CID_OBJECTANIMATION) return 0;
    const nmo_objectanimation_state_t *state = nmo_world_row_get(&object_row, NMO_CID_OBJECTANIMATION);
    return nmo_world_ref(engine->world, animation,second ? &state->anim2 : &state->anim1);
}

bool eng_animation_set_merge_sources(nmo_engine_t *engine, nmo_object_id_t animation,
    nmo_object_id_t first, nmo_object_id_t second)
{
    nmo_objectanimation_state_t *state = !eng_destroyed(engine, animation) &&
        nmo_world_class(engine->world, animation) == NMO_CID_OBJECTANIMATION
        ? nmo_world_get_mut(engine->world, animation, NMO_CID_OBJECTANIMATION) : NULL;
    if (state == NULL) return false;
    nmo_ref_t a = nmo_ref_from_id(0), b = nmo_ref_from_id(0);
    state->anim1 = first != 0 && nmo_world_ref_to(engine->world, animation, first, &a) ? a : nmo_ref_from_id(0);
    state->anim2 = second != 0 && nmo_world_ref_to(engine->world, animation, second, &b) ? b : nmo_ref_from_id(0);
    state->has_merge = 1;
    return true;
}
