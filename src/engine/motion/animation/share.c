/**
 * @file animation_share.c
 * @brief Shared keys for compatible character hierarchies.
 */

#include "../../engine_internal.h"
#include "animation.h"
#include "animation_character.h"
#include "engine/sdk/nmo_engine_character.h"

#include "object/builtin/nmo_character_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

#include <stdlib.h>

typedef struct hierarchy_pair {
    int32_t first, second, child, candidate;
    bool entered;
} hierarchy_pair_t;

static size_t child_count(const nmo_engine_t *engine, int32_t entity)
{
    size_t count = 0;
    for (int32_t child = eng_entity_at(engine, entity)->first_child; child >= 0;
         child = eng_entity_at(engine, child)->next_sibling)
        if (++count > eng_entity_count(engine)) return SIZE_MAX;
    return count;
}

static bool same_hierarchy(nmo_engine_t *engine, nmo_object_id_t first, nmo_object_id_t second)
{
    int32_t a = eng_entity_index(engine, first), b = eng_entity_index(engine, second);
    if (a < 0 || b < 0) return false;
    nmo_array_t /* hierarchy_pair_t */ stack = {0};
    hierarchy_pair_t *slot = NULL;
    bool result = false;
    if (!NMO_ARRAY_PUSH(&stack, engine->host_allocator, slot)) return false;
    *slot = (hierarchy_pair_t){.first = a, .second = b};
    while (stack.count != 0) {
        hierarchy_pair_t *pairs = NMO_ARRAY_DATA(hierarchy_pair_t, &stack);
        hierarchy_pair_t *pair = &pairs[stack.count - 1];
        bool done = false;
        if (!pair->entered) {
            size_t n = child_count(engine, pair->first), m = child_count(engine, pair->second);
            if (n == SIZE_MAX || n != m) {
                result = false;
                done = true;
            } else {
                pair->child = eng_entity_at(engine, pair->first)->first_child;
                pair->candidate = eng_entity_at(engine, pair->second)->first_child;
                pair->entered = true;
            }
        }
        if (!done && (pair->child < 0 || pair->candidate < 0)) {
            result = pair->child < 0;
            done = true;
        }
        if (done) {
            stack.count--;
            if (stack.count == 0) break;
            pair = &pairs[stack.count - 1];
            if (result) {
                pair->child = eng_entity_at(engine, pair->child)->next_sibling;
                pair->candidate = (*eng_entity_at(engine, pair->second))
                                      .first_child; /* Original DLL permits reusing a matching subtree. */
            } else
                pair->candidate = eng_entity_at(engine, pair->candidate)->next_sibling;
        } else {
            hierarchy_pair_t next = {.first = pair->child, .second = pair->candidate};
            if (stack.count >= eng_entity_count(engine) || !NMO_ARRAY_PUSH(&stack, engine->host_allocator, slot)) {
                result = false;
                break;
            }
            *slot = next;
        }
    }
    nmo_array_dispose(&stack);
    return result;
}

static nmo_object_id_t body_character(nmo_engine_t *engine, nmo_object_id_t id)
{
    const nmo_bodypart_state_t *body = eng_entity_index(engine, id) >= 0 ? nmo_world_get(engine->world, id, NMO_CID_BODYPART) : NULL;
    return body != NULL ? nmo_world_ref(engine->world, id, &body->character) : 0;
}

nmo_status_t nmo_engine_character_share_animation_keys(nmo_engine_t *engine, nmo_object_id_t source,
                                                       nmo_object_id_t group, uint32_t *shared)
{
    if (engine == NULL || shared == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (eng_entity_index(engine, source) < 0 ||
        !nmo_engine_object_is_derived_from(engine, source, NMO_CID_CHARACTER))
        return NMO_ERR_NOT_FOUND;
    int32_t count = !eng_destroyed(engine, group) ? nmo_engine_group_count(engine, group) : -1;
    if (count < 0) return NMO_ERR_NOT_FOUND;
    nmo_array_t /* nmo_object_id_t */ candidates = {0};
    uint32_t count_shared = 0;
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world, &(nmo_world_query_desc_t){.class_id = NMO_CID_OBJECTANIMATION}, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            nmo_object_id_t *slot = NULL;
            if (!NMO_ARRAY_PUSH(&candidates, engine->host_allocator, slot)) {
                nmo_array_dispose(&candidates);
                return NMO_ERR_NOMEM;
            }
            *slot = it.ids[i];
        }
    }
    const nmo_object_id_t *candidate_ids = NMO_ARRAY_DATA(nmo_object_id_t, &candidates);
    for (int32_t i = 0; i < count; i++) {
        nmo_object_id_t character = nmo_engine_group_object(engine, group, i);
        if (character == source ||
            !eng_is_child_class(engine, nmo_world_class(engine->world, character), NMO_CID_CHARACTER) ||
            !same_hierarchy(engine, character, source))
            continue;
        for (size_t j = 0; j < eng_character_animation_count(engine, source); j++) {
            nmo_object_id_t animation = eng_character_animation(engine, source, j);
            if (nmo_world_class(engine->world, animation) != NMO_CID_KEYEDANIMATION) continue;
            const nmo_keyedanimation_state_t *keyed = nmo_world_get(engine->world, animation, NMO_CID_KEYEDANIMATION);
            for (uint32_t k = 0; keyed->animation_ids != NULL && k < keyed->animation_count; k++) {
                nmo_object_id_t part = nmo_world_ref(engine->world, animation, &keyed->animation_ids[k]);
                for (size_t n = 0; n < candidates.count; n++) {
                    nmo_object_id_t candidate = candidate_ids[n];
                    if (candidate != part &&
                        body_character(engine, eng_object_animation_entity(engine, candidate)) == character &&
                        eng_object_animation_compare(engine, candidate, part)) {
                        if (!eng_object_animation_share(engine, candidate, part)) {
                            nmo_array_dispose(&candidates);
                            return NMO_ERR_NOMEM;
                        }
                        count_shared++;
                    }
                }
            }
        }
    }
    nmo_array_dispose(&candidates);
    *shared = count_shared;
    return NMO_OK;
}
