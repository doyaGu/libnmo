/** Behavior ownership: callbacks, rollback, locals, script arrays and scene relationships. */
#include "../../engine_internal.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"
#include <string.h>

bool eng_set_myself(nmo_engine_t *engine, eng_param_t *param, nmo_object_id_t owner)
{
    const nmo_type_descriptor_t *type = nmo_type_query_find_by_class_id(
        engine->types, eng_object_class(engine, owner));
    if (type == NULL) {
        type = nmo_type_registry_find_by_guid(engine->types, CKPGUID_BEOBJECT);
    }
    if (!eng_param_resize(param, sizeof(owner))) return false;
    param->type = type != NULL ? type->guid : CKPGUID_BEOBJECT;
    param->type_desc = type;
    memcpy(param->data, &owner, sizeof(owner));
    return true;
}

/* Ownership callbacks and their compensation need the same object ID storage. */
static bool prepare_tree_myself(nmo_engine_t *engine, int32_t index)
{
    const eng_node_t *node = &engine->nodes.data[index];
    for (uint32_t i = 0; i < node->local_count; i++) {
        int32_t local = *eng_index(engine, node->first_local + i);
        if (local < 0) continue;
        eng_param_t *param = &engine->params.data[local];
        if (param->myself && param->size != sizeof(nmo_object_id_t) &&
            !eng_set_myself(engine, param, node->owner)) return false;
    }
    for (uint32_t i = 0; i < node->child_count; i++) {
        if (!prepare_tree_myself(engine, *eng_index(engine, node->first_child + i))) return false;
    }
    return true;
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

static uint32_t script_position(const nmo_engine_t *engine, int32_t owner, int32_t script)
{
    if (owner >= 0) {
        const eng_object_t *object = &engine->objects.data[owner];
        for (uint32_t i = 0; i < object->script_count; i++) {
            if (engine->indexes.data[object->first_script + i] == script) return i;
        }
    }
    return UINT32_MAX;
}

static bool can_host_script(nmo_engine_t *engine, int32_t script, nmo_object_id_t owner)
{
    if (owner == 0 || eng_find_object(engine, owner) == NULL) return false;
    const eng_node_t *node = &engine->nodes.data[script];
    nmo_class_id_t class_id = eng_object_class(engine, owner);
    return eng_is_child_class(engine, class_id, NMO_CID_BEOBJECT) &&
           (node->target >= 0 || eng_is_child_class(engine, class_id, (nmo_class_id_t)node->compatible_class_id));
}

static void remove_script_position(nmo_engine_t *engine, int32_t owner, int32_t script)
{
    uint32_t pos = script_position(engine, owner, script);
    if (pos == UINT32_MAX) return;
    eng_object_t *object = &engine->objects.data[owner];
    uint32_t first = object->first_script;
    memmove(&engine->indexes.data[first + pos], &engine->indexes.data[first + pos + 1u],
            (object->script_count - pos - 1u) * sizeof(int32_t));
    object->script_count--;
}

static bool remove_script(nmo_engine_t *engine, nmo_object_id_t owner_id, nmo_object_id_t script_id)
{
    int32_t script = eng_map_get(&engine->node_map, script_id);
    int32_t owner = eng_map_get(&engine->object_map, owner_id);
    if (script < 0 || script_position(engine, owner, script) == UINT32_MAX) return false;
    if (!engine->started) eng_bind_blocks(engine, 0);
    if (eng_set_behavior_owner(engine, script, 0) != NMO_ENGINE_BR_OK) return false;
    if ((engine->nodes.data[script].flags & CKBEHAVIOR_SCRIPT) != 0) {
        eng_remove_scene_memberships(engine, script_id, owner_id);
    }
    remove_script_position(engine, owner, script);
    return true;
}

typedef struct script_destination {
    int32_t owner_index;
    uint32_t first, capacity;
} script_destination_t;

static bool prepare_destination(nmo_engine_t *engine, nmo_object_id_t owner_id, script_destination_t *dest)
{
    int32_t index = eng_map_get(&engine->object_map, owner_id);
    uint32_t count = index >= 0 ? engine->objects.data[index].script_count : 0;
    if (index < 0 &&
        (engine->objects.count >= INT32_MAX ||
         !ENG_RUNTIME_RESERVE(engine, engine->objects, engine->objects.count + 1) ||
         !eng_map_put(&engine->object_map, owner_id, -1))) {
        return false;
    }
    uint32_t first = eng_alloc_indexes(engine, (size_t)count + 1);
    if (first == UINT32_MAX) return false;
    if (index < 0) {
        bool active = nmo_engine_object_is_active(engine, owner_id);
        nmo_object_t *owner = eng_find_object(engine, owner_id);
        const nmo_beobject_state_t *be = (const nmo_beobject_state_t *)
            nmo_type_query_object_get_ancestor_state_by_guid(engine->types, owner, CKPGUID_BEOBJECT);
        index = (int32_t)engine->objects.count++;
        engine->objects.data[index] = (eng_object_t){.id = owner_id, .order = (uint32_t)index,
                                                    .active = active, .priority = be != NULL ? be->priority : 0};
        /* The placeholder above makes publishing this index allocation-free. */
        eng_map_put(&engine->object_map, owner_id, index);
    }
    *dest = (script_destination_t){index, first, count + 1u};
    return true;
}

/* Copy has already remapped the owners. Install the live collection before
 * sending the ATTACH callbacks for the copied behaviors. */
bool eng_install_copied_scripts(nmo_engine_t *engine, nmo_object_id_t owner,
                                uint32_t first, uint32_t count)
{
    int32_t index = eng_map_get(&engine->object_map, owner);
    if (index < 0) {
        if (count == 0) return true;
        script_destination_t dest;
        if (!prepare_destination(engine, owner, &dest)) return false;
        index = dest.owner_index;
        engine->objects.data[index].active = false;
    }
    engine->objects.data[index].first_script = first;
    engine->objects.data[index].script_count = count;
    return true;
}

static void restore_tree_owner(nmo_engine_t *engine, int32_t node, nmo_object_id_t owner)
{
    eng_node_t *item = &engine->nodes.data[node];
    item->owner = owner;
    eng_update_myself(engine, node);
    for (uint32_t i = 0; i < item->child_count; i++) {
        restore_tree_owner(engine, engine->indexes.data[item->first_child + i], owner);
    }
}

static void abort_script_attach(nmo_engine_t *engine, int32_t script, nmo_object_id_t previous_owner)
{
    /* Offer the normal compensating callbacks. The destination has no complete
     * script and scene entries, so a veto cannot retain that ownership. */
    if (eng_set_behavior_owner(engine, script, previous_owner) != NMO_ENGINE_BR_OK) {
        restore_tree_owner(engine, script, previous_owner);
    }
}

static bool add_script(nmo_engine_t *engine, int32_t script, nmo_object_id_t owner_id,
                       script_destination_t dest)
{
    nmo_object_id_t previous_owner = engine->nodes.data[script].owner;
    if (!engine->started) eng_bind_blocks(engine, 0);
    if (eng_set_behavior_owner(engine, script, owner_id) != NMO_ENGINE_BR_OK) {
        /* AddScript retries restoring the tree even if SetOwner already tried. */
        eng_set_behavior_owner(engine, script, previous_owner);
        return false;
    }
    /* A callback can have added another script to the same owner. */
    if (engine->objects.data[dest.owner_index].script_count >= dest.capacity &&
        !prepare_destination(engine, owner_id, &dest)) {
        abort_script_attach(engine, script, previous_owner);
        return false;
    }
    eng_object_t *object = &engine->objects.data[dest.owner_index];
    uint32_t first = dest.first, count = object->script_count;
    if (count != 0) {
        memcpy(&engine->indexes.data[first], &engine->indexes.data[object->first_script], count * sizeof(int32_t));
    }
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
    if (eng_inherit_script_scene(engine, engine->nodes.data[script].id, owner_id)) return true;
    abort_script_attach(engine, script, previous_owner);
    remove_script_position(engine, dest.owner_index, script);
    return false;
}

static int32_t begin_owner_change(nmo_engine_t *engine, int32_t node)
{
    if (node < 0) return -1;
    while (engine->nodes.data[node].parent >= 0) node = engine->nodes.data[node].parent;
    if (engine->nodes.data[node].changing_owner || !prepare_tree_myself(engine, node)) return -1;
    engine->nodes.data[node].changing_owner = true;
    engine->owner_change_depth++;
    return node;
}

static void end_owner_change(nmo_engine_t *engine, int32_t root)
{
    engine->nodes.data[root].changing_owner = false;
    engine->owner_change_depth--;
    if (engine->owner_change_depth == 0 && !engine->dynamic.defer && !engine->dynamic.preparing_delete) {
        eng_finish_deferred_deletions(engine);
    }
    eng_engine_finish_shutdown(engine);
}

bool eng_remove_script(nmo_engine_t *engine, nmo_object_id_t owner_id, nmo_object_id_t script_id)
{
    int32_t root = begin_owner_change(engine, eng_map_get(&engine->node_map, script_id));
    if (root < 0) return false;
    bool removed = remove_script(engine, owner_id, script_id);
    end_owner_change(engine, root);
    return removed;
}

bool eng_add_script(nmo_engine_t *engine, nmo_object_id_t script_id, nmo_object_id_t owner_id)
{
    int32_t script = eng_map_get(&engine->node_map, script_id);
    if (script < 0 || eng_map_get(&engine->destroyed, script_id) >= 0 || !can_host_script(engine, script, owner_id) ||
        script_position(engine, eng_map_get(&engine->object_map, owner_id), script) != UINT32_MAX) return false;
    int32_t root = begin_owner_change(engine, script);
    if (root < 0) return false;
    script_destination_t dest;
    bool added = eng_reserve_script_scene_storage(engine, script_id, owner_id) &&
                 prepare_destination(engine, owner_id, &dest) && add_script(engine, script, owner_id, dest);
    end_owner_change(engine, root);
    return added;
}

static bool migrate_script(nmo_engine_t *engine, nmo_object_id_t script_id, nmo_object_id_t owner_id, bool copied)
{
    int32_t script = eng_map_get(&engine->node_map, script_id);
    if (script < 0 || eng_map_get(&engine->destroyed, script_id) >= 0) return false;
    nmo_object_id_t previous_owner = engine->nodes.data[script].owner;
    bool already_listed = script_position(engine, eng_map_get(&engine->object_map, owner_id), script) != UINT32_MAX;
    bool can_add = can_host_script(engine, script, owner_id) && (!already_listed || (copied && owner_id == previous_owner));
    if (!can_add && !copied) return false;
    int32_t root = begin_owner_change(engine, script);
    if (root < 0) return false;

    script_destination_t dest = {0};
    bool ready = !can_add || (eng_reserve_script_scene_storage(engine, script_id, owner_id) &&
                              prepare_destination(engine, owner_id, &dest));
    bool added = false;
    if (ready) {
        int32_t previous = eng_map_get(&engine->object_map, previous_owner);
        bool removed = script_position(engine, previous, script) == UINT32_MAX ||
                       remove_script(engine, previous_owner, script_id);
        /* Attach Script attempts AddScript even when the separate RemoveScript failed. */
        if (can_add && (removed || (copied && !already_listed))) {
            added = add_script(engine, script, owner_id, dest);
        }
    }
    end_owner_change(engine, root);
    return added;
}

bool eng_attach_script(nmo_engine_t *engine, nmo_object_id_t script_id, nmo_object_id_t owner_id)
{
    return migrate_script(engine, script_id, owner_id, false);
}

void eng_attach_copied_script(nmo_engine_t *engine, nmo_object_id_t script_id, nmo_object_id_t owner_id)
{
    migrate_script(engine, script_id, owner_id, true);
}

void nmo_engine_attach_copied_script(nmo_engine_t *engine, nmo_object_id_t copy, nmo_object_id_t owner)
{
    if (engine != NULL) eng_attach_copied_script(engine, copy, owner);
}
