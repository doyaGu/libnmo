/**
 * @file character_floor.c
 * @brief Character floor queries and vertical placement.
 */

#include "../../engine_internal.h"
#include "floor.h"
#include "../animation/animation_character.h"
#include "engine/sdk/nmo_engine_character.h"

#include "object/builtin/nmo_parameter_schemas.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_query.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static int32_t floor_setting(nmo_engine_t *engine, const eng_attribute_t *attribute, uint32_t field,
                             int32_t fallback)
{
    const eng_param_t *value = eng_attribute_read_parameter(engine, attribute);
    if (value == NULL || !nmo_guid_equals(value->type, CKPGUID_FLOOR) || eng_param_value(engine, value)->size / 4 <= field)
        return fallback;
    nmo_object_id_t local;
    memcpy(&local, eng_param_value(engine, value)->data + 4 * field, 4);
    const eng_module_t *module = eng_module_of(engine, attribute->object, NULL);
    nmo_object_id_t id = module != NULL ? eng_module_id(module, local) : 0;
    int32_t param = eng_map_get(&engine->param_map, id);
    if (param >= 0) return eng_param_read_int(engine, &NMO_ARRAY_DATA(eng_param_t, &engine->params)[param]);
    nmo_object_id_t holder = 0;
    const nmo_parameter_state_t *state = eng_parameter_saved_state(engine, id, &module, &holder);
    uint8_t *bytes = NULL;
    uint32_t size = 0;
    if (state != NULL && eng_parameter_state_bytes(engine->host_allocator, module, holder, state, 4, &bytes, &size) && size >= 4)
        memcpy(&fallback, bytes, 4);
    eng_storage_free(engine->host_allocator, bytes);
    return fallback;
}

static eng_vector_t hierarchy_bottom(nmo_engine_t *engine, int32_t root)
{
    eng_vector_t min = eng_entity_position(engine, root, -1), max = min;
    int32_t index = root;
    for (size_t visited = 0; index >= 0 && visited < eng_entity_count(engine); visited++) {
        eng_vector_t low, high;
        if (!eng_entity_world_box(engine, index, &low, &high))
            low = high = eng_entity_position(engine, index, -1);
        min.x = fminf(min.x, low.x);
        min.y = fminf(min.y, low.y);
        min.z = fminf(min.z, low.z);
        max.x = fmaxf(max.x, high.x);
        max.y = fmaxf(max.y, high.y);
        max.z = fmaxf(max.z, high.z);
        if (eng_entity_at(engine, index)->first_child >= 0)
            index = eng_entity_at(engine, index)->first_child;
        else {
            while (index != root && eng_entity_at(engine, index)->next_sibling < 0)
                index = eng_entity_at(engine, index)->parent;
            if (index == root) break;
            index = eng_entity_at(engine, index)->next_sibling;
        }
    }
    return (eng_vector_t){(min.x + max.x) * .5f, min.y, (min.z + max.z) * .5f};
}

void nmo_engine_character_move_to_floor(nmo_engine_t *engine, nmo_object_id_t owner, float offset)
{
    int32_t actor = engine != NULL ? eng_entity_index(engine, owner) : -1;
    if (actor < 0) return;
    int32_t reference = eng_entity_index(engine, eng_character_floor_reference(engine, owner));
    eng_vector_t position =
        reference >= 0 ? eng_entity_position(engine, reference, -1) : hierarchy_bottom(engine, actor);
    position.y += offset;
    if (!isfinite(position.x) || !isfinite(position.y) || !isfinite(position.z)) return;
    float above = INFINITY, below = -INFINITY;
    eng_attr_iter_t it = eng_attr_iter_init(engine);
    for (const eng_attribute_t *attribute; (attribute = eng_attr_iter_next(&it)) != NULL;) {
        if (attribute->type < 0 || (size_t)attribute->type >= engine->attributes.types.count) continue;
        const eng_attribute_type_t *type = &NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types)[attribute->type];
        if (!type->present || type->name == NULL || strcmp(type->name, "Floor") != 0) continue;
        int32_t floor = eng_entity_index(engine, attribute->object);
        float height;
        if (floor < 0 ||
            !eng_entity_floor_height(engine, floor, &position,
                                     floor_setting(engine, attribute, 0, CKFLOOR_FACES) == CKFLOOR_BOX,
                                     floor_setting(engine, attribute, 4, 0) != 0, &height))
            continue;
        float distance = height - position.y;
        if (distance > 0)
            above = fminf(above, distance);
        else
            below = fmaxf(below, distance);
    }
    /* The original prefers an upper floor whenever both sides exist. */
    float distance = isfinite(above) ? above : below;
    if (isfinite(distance)) {
        eng_vector_t current = eng_entity_position(engine, actor, -1);
        current.y += distance + offset;
        eng_entity_set_position(engine, actor, &current, -1, false);
    }
}
