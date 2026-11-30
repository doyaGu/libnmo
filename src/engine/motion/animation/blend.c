/* Blend controls belong to the running engine, not to loaded animation data. */
#include "../../engine_internal.h"
#include "object/nmo_class_ids.h"

float eng_animation_merge_factor(const nmo_engine_t *engine, nmo_object_id_t animation)
{
    if (eng_map_get(&engine->destroyed,animation) >= 0) return 0;
    int32_t index = eng_map_get(&engine->animations.blend_map,animation);
    if (index >= 0) return engine->animations.blends.data[index].factor;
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

static bool blend_factor(nmo_engine_t *engine, nmo_object_id_t animation, float factor)
{
    int32_t index = eng_map_get(&engine->animations.blend_map,animation);
    if (index < 0) {
        index = (int32_t)engine->animations.blends.count;
        eng_animation_blend_t *blend = NULL;
        if (!ENG_RUNTIME_PUSH(engine, engine->animations.blends, blend)) return false;
        blend->id = animation;
        if (!eng_map_put(&engine->animations.blend_map,animation,index)) {
            engine->animations.blends.count--;
            return false;
        }
    }
    engine->animations.blends.data[index].factor = factor;
    return true;
}

bool eng_animation_set_merge_factor(nmo_engine_t *engine, nmo_object_id_t animation, float factor)
{
    if (eng_map_get(&engine->destroyed,animation) >= 0) return false;
    uint32_t type = nmo_world_class(engine->world, animation);
    if (type == NMO_CID_ANIMATION) return true; /* Base virtual method is empty. */
    if (type != NMO_CID_OBJECTANIMATION && type != NMO_CID_KEYEDANIMATION) return false;
    if (!blend_factor(engine,animation,factor)) return false;
    if (type == NMO_CID_KEYEDANIMATION) {
        const nmo_keyedanimation_state_t *state = nmo_world_get(engine->world, animation, NMO_CID_KEYEDANIMATION);
        for (uint32_t i = 0; state->animation_ids != NULL && i < state->animation_count; i++) {
            nmo_object_id_t part = nmo_world_ref(engine->world, animation,&state->animation_ids[i]);
            if (nmo_world_class(engine->world, part) == NMO_CID_OBJECTANIMATION && !blend_factor(engine,part,factor)) return false;
        }
    }
    return true;
}

nmo_object_id_t eng_animation_merge_source(const nmo_engine_t *engine, nmo_object_id_t animation, bool second)
{
    int32_t index = eng_map_get(&engine->animations.blend_map,animation);
    if (index >= 0 && engine->animations.blends.data[index].has_sources) {
        const eng_animation_blend_t *blend = &engine->animations.blends.data[index];
        return second ? blend->second : blend->first;
    }
    nmo_world_row_t object_row;
    bool object_found = nmo_world_resolve(engine->world, animation, &object_row);
    if (!object_found || object_row.class_id != NMO_CID_OBJECTANIMATION) return 0;
    const nmo_objectanimation_state_t *state = nmo_world_row_get(&object_row, NMO_CID_OBJECTANIMATION);
    return nmo_world_ref(engine->world, animation,second ? &state->anim2 : &state->anim1);
}

bool eng_animation_set_merge_sources(nmo_engine_t *engine, nmo_object_id_t animation,
    nmo_object_id_t first, nmo_object_id_t second)
{
    if (!blend_factor(engine,animation,eng_animation_merge_factor(engine,animation))) return false;
    eng_animation_blend_t *blend = &engine->animations.blends.data[eng_map_get(&engine->animations.blend_map,animation)];
    blend->first = first; blend->second = second; blend->has_sources = true;
    return true;
}

void eng_copy_animation_blend(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target,
    const nmo_object_id_t *originals, const nmo_object_id_t *copies, size_t count)
{
    int32_t index = eng_map_get(&engine->animations.blend_map,source);
    if (index < 0) return;
    eng_animation_blend_t snapshot = engine->animations.blends.data[index];
    if (!blend_factor(engine,target,snapshot.factor) || !snapshot.has_sources) return;
    nmo_object_id_t first = snapshot.first, second = snapshot.second;
    for (size_t i = 0; i < count; i++) {
        if (originals[i] == first) snapshot.first = copies[i];
        if (originals[i] == second) snapshot.second = copies[i];
    }
    eng_animation_set_merge_sources(engine,target,snapshot.first,snapshot.second);
}
