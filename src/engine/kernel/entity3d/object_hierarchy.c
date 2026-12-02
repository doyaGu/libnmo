/** @file object_hierarchy.c Entity hierarchy ordering and dynamic initial conditions. */

#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_object.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_type_query.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_object_guids.h"

/* CK3dEntity::GetZOrder: its scene graph node's highest priority, its own or a descendant's */
static int32_t hierarchy_z_order(const nmo_engine_t *engine, int32_t index)
{
    int32_t z = eng_entity_at(engine, index)->render_priority;
    for (int32_t c = eng_entity_at(engine, index)->first_child; c >= 0; c = eng_entity_at(engine, c)->next_sibling) {
        int32_t child = hierarchy_z_order(engine, c);
        z = child > z ? child : z;
    }
    return z;
}

int32_t nmo_engine_entity_hierarchy_z_order(const nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t target = eng_entity_index(engine, id);
    return target >= 0 ? hierarchy_z_order(engine, target) : 0;
}

int32_t nmo_engine_entity_immediate_child_count(const nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t target = eng_entity_index(engine, id);
    if (target < 0) return 0;
    int32_t count = 0;
    for (int32_t c = eng_entity_at(engine, target)->first_child; c >= 0; c = eng_entity_at(engine, c)->next_sibling) {
        count++;
    }
    return count;
}

nmo_object_id_t nmo_engine_entity_immediate_child(const nmo_engine_t *engine, nmo_object_id_t id, int32_t index)
{
    int32_t target = eng_entity_index(engine, id);
    if (target < 0 || index < 0) return 0;
    int32_t child = eng_entity_at(engine, target)->first_child;
    for (int32_t i = 0; child >= 0 && i < index; i++) {
        child = eng_entity_at(engine, child)->next_sibling;
    }
    return child < 0 ? 0 : eng_entity_at(engine, child)->id;
}

