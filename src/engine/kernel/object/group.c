/** @file group.c Runtime groups and object membership. */

#include "array_internal.h"

bool nmo_engine_group_is_derived_from(nmo_engine_t *engine, nmo_object_id_t group,
                                      nmo_class_id_t base)
{
    if (engine == NULL) return false;
    int32_t count = nmo_engine_group_count(engine, group);
    nmo_object_id_t first = count > 0 ? nmo_engine_group_object(engine, group, 0) : 0;
    uint32_t common = first != 0 ? nmo_world_class(engine->world, first) : NMO_CID_BEOBJECT;
    for (int32_t i = 1; i < count; i++) {
        nmo_object_id_t object = nmo_engine_group_object(engine, group, i);
        if (object == 0) continue;
        uint32_t member_class = nmo_world_class(engine->world, object);
        common = nmo_type_registry_get_common_class_ancestor(engine->types, common, member_class);
        if (common == 0) common = NMO_CID_OBJECT;
    }
    return nmo_type_registry_is_class_derived_from(engine->types, common, base);
}


/* ============================================================================
 * Groups
 * ============================================================================ */

/* A group the engine keeps: its objects by engine ID, from its load or creation on. */
eng_group_t *eng_find_group(const nmo_engine_t *engine, nmo_object_id_t id)
{
    if (engine == NULL || id == 0 || engine->group_cid == 0) {
        return NULL;
    }
    eng_group_t *group = (eng_group_t *)nmo_world_get_mut(engine->world, id, engine->group_cid);
    return group != NULL && group->id != 0 ? group : NULL;
}

static nmo_status_t eng_load_group(nmo_engine_t *engine, nmo_object_id_t id,
                                   const nmo_group_state_t *state)
{
    eng_group_t *group =
        engine != NULL && id != 0 && engine->group_cid != 0
            ? (eng_group_t *)nmo_world_get_mut(engine->world, id, engine->group_cid)
            : NULL;
    if (group == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    size_t count = state != NULL ? state->object_ids.count : 0u;
    nmo_object_id_t *objects =
        eng_storage_calloc(engine->world_allocator, count > 0 ? count : 1u, sizeof(nmo_object_id_t));
    if (objects == NULL) {
        return NMO_ERR_NOMEM;
    }
    eng_storage_free(engine->world_allocator, group->objects);
    group->id = id;
    group->objects = objects;
    group->count = 0;
    group->capacity = count > 0 ? count : 1u;
    for (size_t i = 0; i < count; i++) {
        nmo_object_id_t member = nmo_ref_runtime_id(&((const nmo_ref_t *)state->object_ids.data)[i]);
        if (member != 0) {
            objects[group->count++] = member;
        }
    }
    return NMO_OK;
}

nmo_status_t eng_load_groups(nmo_engine_t *engine, const eng_range_t *range)
{
    nmo_world_query_desc_t desc = eng_range_query(engine, range, NMO_CID_GROUP, false);
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world, &desc, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            nmo_world_row_t row = nmo_world_iter_row(&it, i);
            nmo_status_t status = eng_load_group(engine, it.ids[i], nmo_world_row_get(&row, NMO_CID_GROUP));
            if (status != NMO_OK) {
                return status;
            }
        }
    }
    return NMO_OK;
}

/* A new CKGroup: no objects. */
nmo_status_t eng_add_group(nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_load_group(engine, id, NULL);
}

static bool eng_group_push(nmo_engine_t *engine, eng_group_t *group, nmo_object_id_t object_id)
{
    for (size_t i = 0; i < group->count; i++) {
        if (group->objects[i] == object_id) {
            return false;
        }
    }
    if (!eng_storage_reserve(engine->world_allocator, (void **)&group->objects, &group->capacity, group->count + 1u,
                         sizeof(nmo_object_id_t))) {
        return false;
    }
    group->objects[group->count++] = object_id;
    return true;
}

/* CKGroup::AddObject: a behavioral object other than the group, once. */
bool eng_group_add(nmo_engine_t *engine, nmo_object_id_t group_id, nmo_object_id_t object_id)
{
    eng_group_t *group = eng_find_group(engine, group_id);
    if (group == NULL || object_id == 0 || object_id == group_id) {
        return false;
    }
    nmo_class_id_t class_id = nmo_world_class(engine->world, object_id);
    if (class_id == 0 || !nmo_type_registry_is_class_derived_from(engine->types, class_id, NMO_CID_BEOBJECT)) {
        return false;
    }
    return eng_group_push(engine, group, object_id);
}

/*
 * CKBeObject::Copy with the groups dependency: the copy joins each group its
 * original is in.
 */
void eng_group_join(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy)
{
    if (engine->group_cid == 0) return;
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world,
                          &(nmo_world_query_desc_t){.class_id = NMO_CID_GROUP, .derived = false},
                          &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t g = 0; g < it.count; g++) {
            eng_group_t *group = nmo_world_get_mut(engine->world, it.ids[g], engine->group_cid);
            if (group == NULL || group->id == 0) continue;
            for (size_t i = 0; i < group->count; i++) {
                if (group->objects[i] == original) {
                    if (group->id != copy) {
                        eng_group_push(engine, group, copy);
                    }
                    break;
                }
            }
        }
    }
}

/*
 * Deleting an object: groups drop it (CKGroup::CheckPreDeletion) and object
 * cells that held it hold none (CKDataArray::CheckPostDeletion).
 */

void eng_copy_group(nmo_engine_t *engine, nmo_object_id_t from, nmo_object_id_t to,
                    const nmo_object_id_t *originals, const nmo_object_id_t *copies, size_t count)
{
    const eng_group_t *source = eng_find_group(engine, from);
    eng_group_t *group = eng_find_group(engine, to);
    if (source == NULL || group == NULL ||
        !eng_storage_reserve(engine->world_allocator, (void **)&group->objects, &group->capacity, source->count,
                         sizeof(nmo_object_id_t))) {
        return;
    }
    for (size_t i = 0; i < source->count; i++) {
        group->objects[i] = source->objects[i];
        for (size_t k = 0; k < count; k++) {
            if (originals[k] == group->objects[i]) {
                group->objects[i] = copies[k];
                break;
            }
        }
    }
    group->count = source->count;
}

/* CKGroup::RemoveObject: the object leaves the group; false when it was not in it */
bool eng_group_remove(nmo_engine_t *engine, nmo_object_id_t group_id, nmo_object_id_t object_id)
{
    eng_group_t *group = eng_find_group(engine, group_id);
    if (group == NULL || object_id == 0) {
        return false;
    }
    for (size_t i = 0; i < group->count; i++) {
        if (group->objects[i] == object_id) {
            memmove(&group->objects[i], &group->objects[i + 1u],
                    (group->count - i - 1u) * sizeof(nmo_object_id_t));
            group->count--;
            return true;
        }
    }
    return false;
}

/* CKGroup::Clear */
void eng_group_clear(nmo_engine_t *engine, nmo_object_id_t group_id)
{
    eng_group_t *group = eng_find_group(engine, group_id);
    if (group != NULL) {
        group->count = 0;
    }
}

/*
 * CKDataArray::CreateGroup: the group holds the behavioral objects of column
 * `ec` (an object column) of the rows whose cell of column `mc` compares true.
 */

int32_t nmo_engine_group_count(const nmo_engine_t *engine, nmo_object_id_t group_id)
{
    const eng_group_t *group = eng_find_group(engine, group_id);
    return group != NULL ? (int32_t)group->count : -1;
}

nmo_object_id_t nmo_engine_group_object(const nmo_engine_t *engine, nmo_object_id_t group_id,
                                        int32_t index)
{
    const eng_group_t *group = eng_find_group(engine, group_id);
    return group != NULL && index >= 0 && (size_t)index < group->count ? group->objects[index] : 0;
}
