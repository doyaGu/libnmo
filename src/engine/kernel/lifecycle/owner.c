/** Behavior ownership: callbacks, rollback, locals, script arrays and scene relationships. */
#include "../../engine_internal.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"
#include <string.h>

/* Ownership callbacks and their compensation need the same object ID storage. */
static bool prepare_tree_myself(nmo_engine_t *engine, int32_t index)
{
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index];
    for (uint32_t i = 0; i < node->local_count; i++) {
        int32_t local = *eng_index(engine, node->first_local + i);
        if (local < 0) continue;
        eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[local];
        if (param->myself && eng_param_value(engine, param)->size != sizeof(nmo_object_id_t) &&
            !eng_set_myself(engine, param, node->owner)) return false;
    }
    for (uint32_t i = 0; i < node->child_count; i++) {
        if (!prepare_tree_myself(engine, *eng_index(engine, node->first_child + i))) return false;
    }
    return true;
}

void eng_update_myself(nmo_engine_t *engine, int32_t index)
{
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index];
    for (uint32_t i = 0; i < node->local_count; ++i) {
        int32_t local = *eng_index(engine, node->first_local + i);
        if (local >= 0 && NMO_ARRAY_DATA(eng_param_t, &engine->params)[local].myself) {
            eng_set_myself(engine, &NMO_ARRAY_DATA(eng_param_t, &engine->params)[local], node->owner);
        }
    }
}

static int set_children_owner(nmo_engine_t *engine, int32_t node, nmo_object_id_t owner)
{
    for (uint32_t i = 0; i < NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].child_count; i++) {
        int32_t child = NMO_ARRAY_DATA(int32_t, &engine->indexes)[NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].first_child + i];
        int result = eng_set_behavior_owner(engine, child, owner);
        if (result != NMO_ENGINE_BR_OK) return result;
    }
    return NMO_ENGINE_BR_OK;
}

int eng_set_behavior_owner(nmo_engine_t *engine, int32_t node, nmo_object_id_t owner)
{
    eng_bump_vm_epoch(engine);
    nmo_object_id_t previous = NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].owner;
    if (previous == owner) return set_children_owner(engine, node, owner);
    int result = previous != 0 ? eng_block_callback(engine, node, NMO_ENGINE_MSG_DETACH) : NMO_ENGINE_BR_OK;
    if (result != NMO_ENGINE_BR_OK) return result;
    NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].owner = owner;
    result = owner != 0 ? eng_block_callback(engine, node, NMO_ENGINE_MSG_ATTACH) : NMO_ENGINE_BR_OK;
    if (result != NMO_ENGINE_BR_OK) {
        NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].owner = previous;
        if (previous != 0) eng_block_callback(engine, node, NMO_ENGINE_MSG_ATTACH);
        return result;
    }
    eng_update_myself(engine, node);
    result = set_children_owner(engine, node, owner);
    if (result != NMO_ENGINE_BR_OK) {
        if (owner != 0) eng_block_callback(engine, node, NMO_ENGINE_MSG_DETACH);
        NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].owner = previous;
        if (previous != 0) eng_block_callback(engine, node, NMO_ENGINE_MSG_ATTACH);
        set_children_owner(engine, node, previous);
    }
    return result;
}

static uint32_t script_position(const nmo_engine_t *engine, nmo_object_id_t owner, int32_t script)
{
    const eng_object_t *object = eng_beobject_find(engine, owner);
    if (object != NULL) {
        for (uint32_t i = 0; i < object->script_count; i++) {
            if (NMO_ARRAY_DATA(int32_t, &engine->indexes)[object->first_script + i] == script) return i;
        }
    }
    return UINT32_MAX;
}

static bool can_host_script(nmo_engine_t *engine, int32_t script, nmo_object_id_t owner)
{
    if (owner == 0 || !nmo_world_has(engine->world, owner)) return false;
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[script];
    nmo_class_id_t class_id = eng_object_class(engine, owner);
    return eng_is_child_class(engine, class_id, NMO_CID_BEOBJECT) &&
           (node->target >= 0 || eng_is_child_class(engine, class_id, (nmo_class_id_t)node->compatible_class_id));
}

static void note_script_host(eng_node_t *node, nmo_object_id_t owner_id)
{
    if (node->script_host == 0u || node->script_host == owner_id) {
        node->script_host = owner_id;
    } else {
        node->script_host = UINT32_MAX;
    }
}

static void remove_script_position(nmo_engine_t *engine, nmo_object_id_t owner, int32_t script)
{
    uint32_t pos = script_position(engine, owner, script);
    if (pos == UINT32_MAX) return;
    eng_object_t *object = eng_beobject_find(engine, owner);
    uint32_t first = object->first_script;
    memmove(&NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + pos], &NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + pos + 1u],
            (object->script_count - pos - 1u) * sizeof(int32_t));
    object->script_count--;
    eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[script];
    if (node->script_host == owner) {
        node->script_host = 0u;
    }
}

static bool remove_script(nmo_engine_t *engine, nmo_object_id_t owner_id, nmo_object_id_t script_id)
{
    int32_t script = eng_map_get(&engine->node_map, script_id);
    if (script < 0 || script_position(engine, owner_id, script) == UINT32_MAX) return false;
    if (!engine->started) eng_bind_blocks(engine, 0);
    if (eng_set_behavior_owner(engine, script, 0) != NMO_ENGINE_BR_OK) return false;
    if ((NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[script].flags & CKBEHAVIOR_SCRIPT) != 0) {
        eng_remove_scene_memberships(engine, script_id, owner_id);
    }
    remove_script_position(engine, owner_id, script);
    return true;
}

typedef struct script_destination {
    nmo_object_id_t owner_id;
    uint32_t first, capacity;
} script_destination_t;

static bool prepare_destination(nmo_engine_t *engine, nmo_object_id_t owner_id, script_destination_t *dest)
{
    eng_object_t *object = eng_beobject_find(engine, owner_id);
    bool created = false;
    if (object == NULL) {
        bool active = nmo_engine_object_is_active(engine, owner_id);
        const nmo_beobject_state_t *be = nmo_world_get(engine->world, owner_id, NMO_CID_BEOBJECT);
        int32_t priority = be != NULL ? be->priority : 0;
        object = eng_beobject_ensure(engine, owner_id);
        if (object == NULL) return false;
        object->active = active;
        object->priority = priority;
        created = true;
    }
    uint32_t count = object->script_count;
    uint32_t first = eng_alloc_indexes(engine, (size_t)count + 1);
    if (first == UINT32_MAX) {
        if (created) (void)nmo_world_sparse_remove(engine->world, owner_id, engine->beobject_cid);
        return false;
    }
    *dest = (script_destination_t){owner_id, first, count + 1u};
    return true;
}

/* Copy has already remapped the owners. Install the live collection before
 * sending the ATTACH callbacks for the copied behaviors. */
bool eng_install_copied_scripts(nmo_engine_t *engine, nmo_object_id_t owner,
                                uint32_t first, uint32_t count)
{
    eng_object_t *object = eng_beobject_find(engine, owner);
    if (object == NULL) {
        if (count == 0) return true;
        script_destination_t dest;
        if (!prepare_destination(engine, owner, &dest)) return false;
        eng_free_indexes(engine, dest.first);
        object = eng_beobject_find(engine, owner);
        object->active = false;
    }
    for (uint32_t s = 0; s < object->script_count; s++) {
        int32_t old_script = NMO_ARRAY_DATA(int32_t, &engine->indexes)[object->first_script + s];
        eng_node_t *old_node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[old_script];
        if (old_node->script_host == owner) {
            old_node->script_host = 0u;
        }
    }
    uint32_t old_first = object->first_script;
    object->first_script = first;
    object->script_count = count;
    for (uint32_t s = 0; s < count; s++) {
        int32_t new_script = NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + s];
        note_script_host(&NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[new_script], owner);
    }
    eng_free_indexes(engine, old_first);
    return true;
}

static void restore_tree_owner(nmo_engine_t *engine, int32_t node, nmo_object_id_t owner)
{
    eng_node_t *item = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node];
    item->owner = owner;
    eng_update_myself(engine, node);
    for (uint32_t i = 0; i < item->child_count; i++) {
        restore_tree_owner(engine, NMO_ARRAY_DATA(int32_t, &engine->indexes)[item->first_child + i], owner);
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
    nmo_object_id_t previous_owner = NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[script].owner;
    if (!engine->started) eng_bind_blocks(engine, 0);
    if (eng_set_behavior_owner(engine, script, owner_id) != NMO_ENGINE_BR_OK) {
        /* AddScript retries restoring the tree even if SetOwner already tried. */
        eng_set_behavior_owner(engine, script, previous_owner);
        eng_free_indexes(engine, dest.first);
        return false;
    }
    /* A callback can have added another script to the same owner. */
    eng_object_t *object = eng_beobject_find(engine, dest.owner_id);
    if (object->script_count >= dest.capacity) {
        uint32_t stale_dest = dest.first;
        if (!prepare_destination(engine, owner_id, &dest)) {
            eng_free_indexes(engine, stale_dest);
            abort_script_attach(engine, script, previous_owner);
            return false;
        }
        eng_free_indexes(engine, stale_dest);
    }
    object = eng_beobject_find(engine, dest.owner_id);
    uint32_t first = dest.first, count = object->script_count;
    if (count != 0) {
        memcpy(&NMO_ARRAY_DATA(int32_t, &engine->indexes)[first], &NMO_ARRAY_DATA(int32_t, &engine->indexes)[object->first_script], count * sizeof(int32_t));
    }
    NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + count] = script;
    uint32_t old_first = object->first_script;
    object->first_script = first;
    object->script_count = count + 1u;
    note_script_host(&NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[script], owner_id);
    eng_free_indexes(engine, old_first);
    /* CKBeObject::AddScript sorts the whole array; equal priorities stay in order. */
    for (uint32_t s = 1; s <= count; s++) {
        int32_t moving = NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + s];
        uint32_t pos = s;
        while (pos > 0 && NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + pos - 1u]].priority <
                              NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[moving].priority) {
            NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + pos] = NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + pos - 1u];
            pos--;
        }
        NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + pos] = moving;
    }
    if (eng_inherit_script_scene(engine, NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[script].id, owner_id)) return true;
    abort_script_attach(engine, script, previous_owner);
    remove_script_position(engine, dest.owner_id, script);
    return false;
}

static int32_t begin_owner_change(nmo_engine_t *engine, int32_t node)
{
    if (node < 0) return -1;
    while (NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].parent >= 0) node = NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].parent;
    if (NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].changing_owner || !prepare_tree_myself(engine, node)) return -1;
    NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].changing_owner = true;
    engine->owner_change_depth++;
    return node;
}

static void end_owner_change(nmo_engine_t *engine, int32_t root)
{
    NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[root].changing_owner = false;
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
    if (script < 0 || eng_destroyed(engine, script_id) || !can_host_script(engine, script, owner_id) ||
        script_position(engine, owner_id, script) != UINT32_MAX) return false;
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
    if (script < 0 || eng_destroyed(engine, script_id)) return false;
    nmo_object_id_t previous_owner = NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[script].owner;
    bool already_listed = script_position(engine, owner_id, script) != UINT32_MAX;
    bool can_add = can_host_script(engine, script, owner_id) && (!already_listed || (copied && owner_id == previous_owner));
    if (!can_add && !copied) return false;
    int32_t root = begin_owner_change(engine, script);
    if (root < 0) return false;

    script_destination_t dest = {0};
    bool ready = !can_add || (eng_reserve_script_scene_storage(engine, script_id, owner_id) &&
                              prepare_destination(engine, owner_id, &dest));
    bool added = false;
    if (ready) {
        bool removed = script_position(engine, previous_owner, script) == UINT32_MAX ||
                       remove_script(engine, previous_owner, script_id);
        /* Attach Script attempts AddScript even when the separate RemoveScript failed. */
        if (can_add && (removed || (copied && !already_listed))) {
            added = add_script(engine, script, owner_id, dest);
        } else {
            eng_free_indexes(engine, dest.first);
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
