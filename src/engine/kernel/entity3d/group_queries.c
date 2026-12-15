/** @file group_queries.c Scene-aware group construction and geometry queries. */

#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_object.h"

#include <float.h>
#include <math.h>

bool nmo_engine_group_add(nmo_engine_t *engine, nmo_object_id_t group, nmo_object_id_t object)
{
    return engine != NULL && eng_group_add(engine, group, object);
}

bool nmo_engine_group_remove(nmo_engine_t *engine, nmo_object_id_t group, nmo_object_id_t object)
{
    return engine != NULL && eng_group_remove(engine, group, object);
}

void nmo_engine_group_clear(nmo_engine_t *engine, nmo_object_id_t group)
{
    if (engine != NULL) eng_group_clear(engine, group);
}

void nmo_engine_group_fill_by_class(nmo_engine_t *engine, nmo_object_id_t group, int32_t class_id,
    bool derived, bool in_scene)
{
    if (engine == NULL) return;
    int64_t first = derived ? 0 : class_id;
    int64_t last = derived ? 55 : (int64_t)class_id + 1;
    for (int64_t c = first; c <= last; c++) {
        if (c < 0 || class_id < 0 ||
            !nmo_type_registry_is_class_derived_from(engine->types, (uint32_t)c, (uint32_t)class_id)) {
            continue;
        }
        nmo_object_id_t *ids = NULL;
        nmo_world_query_desc_t of_class = {.class_id = (nmo_class_id_t)c};
        size_t count = nmo_world_collect(engine->world, &of_class, &ids);
        for (size_t i = 0; i < count; i++) {
            nmo_object_id_t id = ids[i];
            if (nmo_world_has(engine->world, id) && !(nmo_world_flags(engine->world, id) & CK_OBJECT_PRIVATE) &&
                (!in_scene || eng_in_scene(engine, id))) {
                eng_group_add(engine, group, id);
            }
        }
        nmo_free(engine->host_allocator, ids);
    }
}

nmo_object_id_t nmo_engine_group_nearest_except(nmo_engine_t *engine, nmo_object_id_t group,
    int32_t count, nmo_vector_t point, nmo_object_id_t except, float *distance)
{
    float nearest = FLT_MAX;
    nmo_object_id_t result = 0;
    /* The caller's count can predate a parameter operation. Resolve membership
       here, once, after that operation. World-space position reads neither
       reenter the engine nor edit the group. */
    const eng_group_t *members = count > 0 ? eng_find_group(engine, group) : NULL;
    for (int32_t i = 0; members && i < count && (size_t)i < members->count; i++) {
        nmo_object_id_t id = members->objects[i];
        int32_t entity = eng_entity_index(engine, id);
        if (id == except || entity < 0) continue;
        const eng_vector_t p = eng_entity_position(engine, entity, -1);
        const float dx = p.x - point.x, dy = p.y - point.y, dz = p.z - point.z;
        const float square = dx * dx + dy * dy + dz * dz;
        if (square < nearest) {
            nearest = square;
            result = id;
        }
    }
    if (distance != NULL) *distance = sqrtf(nearest);
    return result;
}

static bool group_has(nmo_engine_t *engine, nmo_object_id_t group, nmo_object_id_t object)
{
    int32_t count = nmo_engine_group_count(engine, group);
    for (int32_t i = 0; i < count; i++) {
        if (nmo_engine_group_object(engine, group, i) == object) {
            return true;
        }
    }
    return false;
}

void nmo_engine_group_combine(nmo_engine_t *engine, nmo_object_id_t group, int32_t op,
    bool by_group, nmo_object_id_t other, int32_t attribute)
{
    if (engine == NULL) return;
    if (op == 1) { /* CKUNION */
        if (by_group) {
            int32_t count = nmo_engine_group_count(engine, other);
            for (int32_t j = 0; j < count; j++) {
                eng_group_add(engine, group, nmo_engine_group_object(engine, other, j));
            }
        } else {
            eng_attr_iter_t it = eng_attr_iter_init(engine);
            for (const eng_attribute_t *holder; (holder = eng_attr_iter_next(&it)) != NULL;) {
                if (holder->type == attribute && eng_in_scene(engine, holder->object)) {
                    eng_group_add(engine, group, holder->object);
                }
            }
        }
        return;
    }
    if (op != 2 && op != 3) {
        return;
    }
    bool keep_members = op == 2; /* CKINTERSECTION keeps the members of the set */
    for (int32_t j = 0; j < nmo_engine_group_count(engine, group);) {
        nmo_object_id_t object = nmo_engine_group_object(engine, group, j);
        bool member = by_group ? group_has(engine, other, object)
                               : eng_attribute_find(engine, object, attribute) != NULL;
        if (member != keep_members) {
            eng_group_remove(engine, group, object);
        } else {
            ++j;
        }
    }
}

nmo_object_id_t nmo_engine_group_nearest_entity(nmo_engine_t *engine, nmo_object_id_t group_id,
    const float origin[3], float max_distance)
{
    if (engine == NULL || origin == NULL || eng_destroyed(engine, group_id)) return 0;
    const eng_group_t *group = eng_find_group(engine, group_id);
    if (group == NULL) return 0;
    nmo_object_id_t nearest = 0;
    for (size_t i = 0; i < group->count; ++i) {
        nmo_object_id_t id = group->objects[i];
        int32_t entity = eng_entity_index(engine, id);
        if (entity < 0) continue;
        const eng_vector_t position = eng_entity_position(engine, entity, -1);
        const eng_vector_t delta = {position.x - origin[0], position.y - origin[1], position.z - origin[2]};
        const float distance = nmo_vector_magnitude(&delta);
        if (distance < max_distance) {
            max_distance = distance;
            nearest = id;
        }
    }
    return nearest;
}
