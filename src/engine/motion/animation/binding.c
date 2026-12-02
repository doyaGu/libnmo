/**
 * @file animation_binding.c
 * @brief Animation ownership and channel targets, the world's.
 */

#include "../../engine_internal.h"
#include "animation.h"
#include "animation_character.h"
#include "engine/sdk/nmo_engine_character.h"

#include "object/nmo_class_ids.h"

#include <stdlib.h>
#include <string.h>

static const nmo_objectanimation_state_t *binding_part(const nmo_engine_t *engine, nmo_object_id_t id)
{
    if (eng_destroyed(engine, id)) return NULL;
    nmo_world_row_t row;
    return nmo_world_resolve(engine->world, id, &row) && row.class_id == NMO_CID_OBJECTANIMATION ? nmo_world_row_get(&row, NMO_CID_OBJECTANIMATION) : NULL;
}

/* A reference the world can store in `holder`'s state to `target`, none for 0 */
static nmo_ref_t binding_ref(const nmo_engine_t *engine, nmo_object_id_t holder, nmo_object_id_t target)
{
    nmo_ref_t ref = nmo_ref_from_id(0);
    return target != 0 && nmo_world_ref_to(engine->world, holder, target, &ref) ? ref : nmo_ref_from_id(0);
}

nmo_object_id_t eng_animation_character(const nmo_engine_t *engine, nmo_object_id_t animation)
{
    const nmo_animation_state_t *state = eng_animation_state(engine,animation);
    if (state == NULL) return 0;
    nmo_object_id_t character = nmo_world_ref(engine->world,animation,&state->character);
    return eng_entity_index(engine,character) >= 0 && nmo_world_class(engine->world, character) == NMO_CID_CHARACTER ? character : 0;
}

bool eng_animation_set_character(nmo_engine_t *engine, nmo_object_id_t animation, nmo_object_id_t character)
{
    if (eng_animation_state(engine,animation) == NULL || (character != 0 &&
        (eng_entity_index(engine,character) < 0 || nmo_world_class(engine->world, character) != NMO_CID_CHARACTER))) return false;
    nmo_animation_state_t *state = nmo_world_get_mut(engine->world, animation, NMO_CID_ANIMATION);
    if (state == NULL) return false;
    state->character = binding_ref(engine, animation, character);
    state->has_character = 1;
    return true;
}

nmo_object_id_t eng_object_animation_entity(const nmo_engine_t *engine, nmo_object_id_t animation)
{
    const nmo_objectanimation_state_t *state = binding_part(engine,animation);
    if (state == NULL) return 0;
    nmo_object_id_t entity = nmo_world_ref(engine->world,animation,&state->entity);
    return eng_entity_index(engine,entity) >= 0 ? entity : 0;
}

bool eng_object_animation_set_entity(nmo_engine_t *engine, nmo_object_id_t animation, nmo_object_id_t entity)
{
    if (binding_part(engine,animation) == NULL || (entity != 0 && eng_entity_index(engine,entity) < 0)) return false;
    nmo_objectanimation_state_t *state = nmo_world_get_mut(engine->world, animation, NMO_CID_OBJECTANIMATION);
    if (state == NULL) return false;
    state->entity = binding_ref(engine, animation, entity);
    return true;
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
    eng_map_release(&exact);
    return result;
}
