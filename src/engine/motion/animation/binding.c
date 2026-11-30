/**
 * @file animation_binding.c
 * @brief Live animation ownership and channel targets across runtime modules.
 */

#include "../../engine_internal.h"
#include "engine/nmo_engine_character.h"

#include "object/nmo_class_ids.h"

#include <stdlib.h>
#include <string.h>

static const nmo_objectanimation_state_t *binding_part(const nmo_engine_t *engine, nmo_object_id_t id)
{
    if (eng_map_get(&engine->destroyed,id) >= 0) return NULL;
    nmo_world_row_t row;
    return nmo_world_resolve(engine->world, id, &row) && row.class_id == NMO_CID_OBJECTANIMATION ? nmo_world_row_get(&row, NMO_CID_OBJECTANIMATION) : NULL;
}

static eng_animation_binding_t *binding_runtime(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t index = eng_map_get(&engine->animations.binding_map,id);
    if (index >= 0) return &engine->animations.bindings.data[index];
    index = (int32_t)engine->animations.bindings.count;
    eng_animation_binding_t *binding = NULL;
    if (!ENG_RUNTIME_PUSH(engine, engine->animations.bindings, binding)) return NULL;
    binding->id = id;
    if (!eng_map_put(&engine->animations.binding_map,id,index)) {
        engine->animations.bindings.count--;
        return NULL;
    }
    return binding;
}

nmo_object_id_t eng_animation_character(const nmo_engine_t *engine, nmo_object_id_t animation)
{
    const nmo_animation_state_t *state = eng_animation_state(engine,animation);
    if (state == NULL) return 0;
    int32_t index = eng_map_get(&engine->animations.binding_map,animation);
    const eng_animation_binding_t *binding = index >= 0 ? &engine->animations.bindings.data[index] : NULL;
    nmo_object_id_t character = binding != NULL && binding->has_character ? binding->character : nmo_world_ref(engine->world, animation,&state->character);
    return eng_entity_index(engine,character) >= 0 && nmo_world_class(engine->world, character) == NMO_CID_CHARACTER ? character : 0;
}

bool eng_animation_set_character(nmo_engine_t *engine, nmo_object_id_t animation, nmo_object_id_t character)
{
    if (eng_animation_state(engine,animation) == NULL || (character != 0 &&
        (eng_entity_index(engine,character) < 0 || nmo_world_class(engine->world, character) != NMO_CID_CHARACTER))) return false;
    eng_animation_binding_t *binding = binding_runtime(engine,animation);
    if (binding == NULL) return false;
    binding->character = character; binding->has_character = true;
    return true;
}

nmo_object_id_t eng_object_animation_entity(const nmo_engine_t *engine, nmo_object_id_t animation)
{
    const nmo_objectanimation_state_t *state = binding_part(engine,animation);
    if (state == NULL) return 0;
    int32_t index = eng_map_get(&engine->animations.binding_map,animation);
    const eng_animation_binding_t *binding = index >= 0 ? &engine->animations.bindings.data[index] : NULL;
    nmo_object_id_t entity = binding != NULL && binding->has_entity ? binding->entity : nmo_world_ref(engine->world, animation,&state->entity);
    return eng_entity_index(engine,entity) >= 0 ? entity : 0;
}

bool eng_object_animation_set_entity(nmo_engine_t *engine, nmo_object_id_t animation, nmo_object_id_t entity)
{
    if (binding_part(engine,animation) == NULL || (entity != 0 && eng_entity_index(engine,entity) < 0)) return false;
    eng_animation_binding_t *binding = binding_runtime(engine,animation);
    if (binding == NULL) return false;
    binding->entity = entity; binding->has_entity = true;
    return true;
}

static nmo_object_id_t binding_copy_ref(nmo_object_id_t id, const nmo_object_id_t *originals,
    const nmo_object_id_t *copies, size_t count)
{
    for (size_t i = 0; i < count; i++) if (originals[i] == id) return copies[i];
    return id;
}

void eng_copy_animation_bindings(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target,
    const nmo_object_id_t *originals, const nmo_object_id_t *copies, size_t count)
{
    int32_t index = eng_map_get(&engine->animations.binding_map,source);
    if (index < 0) return;
    eng_animation_binding_t snapshot = engine->animations.bindings.data[index];
    if (snapshot.has_character) eng_animation_set_character(engine,target,
        binding_copy_ref(eng_animation_character(engine,source),originals,copies,count));
    if (snapshot.has_entity) eng_object_animation_set_entity(engine,target,
        binding_copy_ref(eng_object_animation_entity(engine,source),originals,copies,count));
}

nmo_status_t nmo_engine_character_bind_animation(nmo_engine_t *engine, nmo_object_id_t character,
    nmo_object_id_t animation)
{
    if (engine == NULL) return NMO_ERR_INVALID_ARGUMENT;
    nmo_status_t status = eng_character_add_animation(engine, character, animation);
    if (status != NMO_OK) return status;
    if (nmo_world_class(engine->world, animation) != NMO_CID_KEYEDANIMATION) return NMO_OK;
    const nmo_keyedanimation_state_t *state = nmo_world_get(engine->world, animation, NMO_CID_KEYEDANIMATION);
    if (state->animation_ids == NULL) return NMO_OK;
    const size_t parts = eng_character_bodypart_count(engine, character);
    size_t attributed = 0;
    eng_map_t exact = {0};
    nmo_status_t result = NMO_OK;
    for (int pass = 0; pass < 2; ++pass) {
        const bool match_suffix = pass != 0;
        if (match_suffix && attributed == state->animation_count) break;
        for (uint32_t i = 0; i < state->animation_count; ++i) {
            nmo_object_id_t channel = nmo_world_ref(engine->world, animation, &state->animation_ids[i]);
            if (nmo_world_class(engine->world, channel) != NMO_CID_OBJECTANIMATION ||
                (match_suffix && eng_map_get(&exact, channel) >= 0)) continue;
            const char *name = nmo_engine_object_name(engine, channel);
            if (name == NULL) continue;
            size_t length = strlen(name);
            nmo_object_id_t previous = eng_object_animation_entity(engine, channel);
            for (size_t k = 0; k < parts; ++k) {
                nmo_object_id_t part = eng_character_bodypart(engine, character, k);
                const char *part_name = nmo_engine_object_name(engine, part);
                if (part == 0 || part == previous || part_name == NULL) continue;
                /* The historical suffix test checks its first two characters;
                 * the third character is intentionally unconstrained. */
                size_t part_length = strlen(part_name);
                bool match = match_suffix
                    ? part_length >= 3 && part_length - 3 == length && strncmp(part_name, name, length) == 0 &&
                          part_name[length] >= '0' && part_name[length] <= '9' &&
                          part_name[length + 1] >= '0' && part_name[length + 1] <= '9'
                    : part_length == length && strcmp(part_name, name) == 0;
                if (!match) continue;
                if ((!match_suffix && !eng_map_put(&exact, channel, 1)) ||
                    !eng_object_animation_set_entity(engine, channel, part)) {
                    result = NMO_ERR_INVALID_STATE;
                    goto done;
                }
                if (!match_suffix) ++attributed;
            }
        }
    }
done:
    free(exact.slots);
    return result;
}
