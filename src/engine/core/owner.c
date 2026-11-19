/** Behavior ownership: callbacks, rollback, locals, script arrays and scene relationships. */
#include "../engine_internal.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"
#include <string.h>

void eng_set_myself(nmo_engine_t *engine, eng_param_t *param, nmo_object_id_t owner)
{
    const nmo_type_descriptor_t *type = nmo_type_query_find_by_class_id(
        engine->types, eng_object_class(engine, owner));
    if (type == NULL) {
        type = nmo_type_registry_find_by_guid(engine->types, CKPGUID_BEOBJECT);
    }
    if (!eng_param_resize(param, sizeof(uint32_t))) return;
    param->type = type != NULL ? type->guid : CKPGUID_BEOBJECT;
    param->type_desc = type;
    uint32_t value = owner;
    memcpy(param->data, &value, sizeof(value));
}

void eng_update_myself(nmo_engine_t *engine, int32_t index)
{
    const eng_node_t *node = &engine->nodes.data[index];
    for (uint32_t i = 0; i < node->local_count; ++i) {
        int32_t local = *eng_index(engine, node->first_local + i);
        if (local >= 0 && engine->params.data[local].myself) {
            eng_set_myself(engine, &engine->params.data[local], node->owner);
        }
    }
}

static int set_children_owner(nmo_engine_t *engine, int32_t node, nmo_object_id_t owner)
{
    for (uint32_t i = 0; i < engine->nodes.data[node].child_count; i++) {
        int32_t child = engine->indexes.data[engine->nodes.data[node].first_child + i];
        int result = eng_set_behavior_owner(engine, child, owner);
        if (result != NMO_ENGINE_BR_OK) return result;
    }
    return NMO_ENGINE_BR_OK;
}

int eng_set_behavior_owner(nmo_engine_t *engine, int32_t node, nmo_object_id_t owner)
{
    nmo_object_id_t previous = engine->nodes.data[node].owner;
    if (previous == owner) return set_children_owner(engine, node, owner);
    int result = previous != 0 ? eng_block_callback(engine, node, NMO_ENGINE_MSG_DETACH) : NMO_ENGINE_BR_OK;
    if (result != NMO_ENGINE_BR_OK) return result;
    engine->nodes.data[node].owner = owner;
    result = owner != 0 ? eng_block_callback(engine, node, NMO_ENGINE_MSG_ATTACH) : NMO_ENGINE_BR_OK;
    if (result != NMO_ENGINE_BR_OK) {
        engine->nodes.data[node].owner = previous;
        if (previous != 0) eng_block_callback(engine, node, NMO_ENGINE_MSG_ATTACH);
        return result;
    }
    eng_update_myself(engine, node);
    result = set_children_owner(engine, node, owner);
    if (result != NMO_ENGINE_BR_OK) {
        if (owner != 0) eng_block_callback(engine, node, NMO_ENGINE_MSG_DETACH);
        engine->nodes.data[node].owner = previous;
        if (previous != 0) eng_block_callback(engine, node, NMO_ENGINE_MSG_ATTACH);
        set_children_owner(engine, node, previous);
    }
    return result;
}

bool eng_attach_script(nmo_engine_t *engine, nmo_object_id_t script_id, nmo_object_id_t owner_id)
{
    int32_t script = eng_map_get(&engine->node_map, script_id);
    if (script < 0 || eng_map_get(&engine->destroyed, script_id) >= 0 ||
        owner_id == 0 || eng_find_object(engine, owner_id) == NULL) {
        return false;
    }
    eng_node_t *script_node = &engine->nodes.data[script];
    nmo_object_id_t previous_owner = script_node->owner;
    if (!eng_is_child_class(engine, eng_object_class(engine, owner_id), NMO_CID_BEOBJECT) ||
        (script_node->target < 0 && !eng_is_child_class(engine, eng_object_class(engine, owner_id),
                                                      (nmo_class_id_t)script_node->compatible_class_id))) {
        return false;
    }
    int32_t index = eng_map_get(&engine->object_map, owner_id);
    if (index >= 0) {
        const eng_object_t *object = &engine->objects.data[index];
        for (uint32_t s = 0; s < object->script_count; s++) {
            if (engine->indexes.data[object->first_script + s] == script) return false;
        }
    }
    if (!engine->started) eng_bind_blocks(engine, 0);
    if (eng_set_behavior_owner(engine, script, owner_id) != NMO_ENGINE_BR_OK) {
        /* AddScript retries restoring the tree even if SetOwner already tried. */
        eng_set_behavior_owner(engine, script, previous_owner);
        return false;
    }
    /* Out of its owner's scripts */
    int32_t old = eng_map_get(&engine->object_map, previous_owner);
    bool removed = false;
    if (old >= 0) {
        eng_object_t *object = &engine->objects.data[old];
        for (uint32_t s = 0; s < object->script_count; s++) {
            if (engine->indexes.data[object->first_script + s] == script) {
                memmove(&engine->indexes.data[object->first_script + s],
                        &engine->indexes.data[object->first_script + s + 1],
                        (object->script_count - s - 1u) * sizeof(int32_t));
                object->script_count--;
                removed = true;
                break;
            }
        }
    }
    /* The new owner's, at the end of its scripts (a range of its own) */
    if (index < 0) {
        bool active = nmo_engine_object_is_active(engine, owner_id);
        eng_object_t *object = NULL;
        if (!ENG_VEC_PUSH(engine->objects, object) ||
            !eng_map_put(&engine->object_map, owner_id, (int32_t)(engine->objects.count - 1u))) {
            return false;
        }
        object->id = owner_id;
        object->order = (uint32_t)(engine->objects.count - 1u);
        object->active = active;
        nmo_object_t *owner = eng_find_object(engine, owner_id);
        const nmo_beobject_state_t *be = (const nmo_beobject_state_t *)
            nmo_type_query_object_get_ancestor_state_by_guid(engine->types, owner, CKPGUID_BEOBJECT);
        object->priority = be != NULL ? be->priority : 0;
        index = (int32_t)(engine->objects.count - 1u);
    }
    uint32_t count = engine->objects.data[index].script_count;
    uint32_t first = eng_alloc_indexes(engine, count + 1u);
    if (first == UINT32_MAX) {
        return false;
    }
    eng_object_t *object = &engine->objects.data[index];
    memcpy(&engine->indexes.data[first], &engine->indexes.data[object->first_script], count * sizeof(int32_t));
    engine->indexes.data[first + count] = script;
    object->first_script = first;
    object->script_count = count + 1u;
    /* CKBeObject::AddScript sorts the whole array; equal priorities stay in order. */
    for (uint32_t s = 1; s <= count; s++) {
        int32_t moving = engine->indexes.data[first + s];
        uint32_t pos = s;
        while (pos > 0 && engine->nodes.data[engine->indexes.data[first + pos - 1u]].priority <
                              engine->nodes.data[moving].priority) {
            engine->indexes.data[first + pos] = engine->indexes.data[first + pos - 1u];
            pos--;
        }
        engine->indexes.data[first + pos] = moving;
    }
    if (removed) {
        eng_remove_inactive_scene_memberships(engine, script_id, previous_owner);
        if (eng_in_scene(engine, previous_owner)) eng_remove_from_level_scene(engine, script_id);
    }
    return eng_inherit_script_scene(engine, script_id, owner_id);
}
