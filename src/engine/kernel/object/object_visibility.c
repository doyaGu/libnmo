/* CKObject's visibility flags at run time: CKObject::Show, and what an object
   shows when nothing has been set (its document state). */
#include "../../engine_internal.h"
#include "object/builtin/nmo_object_schemas.h"
#include "object/nmo_class_ids.h"

#define SHOW_SHOW 1
#define SHOW_HIERARCHICAL_HIDE 2

static inline int32_t vis_bits_to_flags(uint32_t bits)
{
    return ((bits & NMO_CKOBJECT_VISIBLE) ? OBJECT_VISIBLE : 0) |
           ((bits & NMO_CKOBJECT_HIERARCHICAL) ? OBJECT_HIERARCHICAL_HIDE : 0);
}

static inline uint8_t flags_to_vis_bits(int32_t flags)
{
    return (uint8_t)(((flags & OBJECT_VISIBLE) ? NMO_CKOBJECT_VISIBLE : 0u) |
                     ((flags & OBJECT_HIERARCHICAL_HIDE) ? NMO_CKOBJECT_HIERARCHICAL : 0u));
}

int32_t eng_object_flags(const nmo_engine_t *engine, nmo_object_id_t id)
{
    if (engine == NULL || id == 0) {
        return OBJECT_VISIBLE;
    }
    const nmo_object_state_t *state = nmo_world_get(engine->world, id, NMO_CID_OBJECT);
    if (state != NULL) {
        return vis_bits_to_flags(state->visibility_flags);
    }
    if (engine->visibility_cid != 0) {
        const uint8_t *sparse = nmo_world_get(engine->world, id, engine->visibility_cid);
        if (sparse != NULL) {
            return vis_bits_to_flags(*sparse);
        }
    }
    const eng_module_t *graph = NULL;
    state = eng_graph_state(engine, id, NMO_CID_OBJECT, &graph);
    if (state == NULL) {
        return OBJECT_VISIBLE;
    }
    return vis_bits_to_flags(state->visibility_flags);
}

static bool visibility_group_listed(const nmo_object_id_t *groups, size_t count, nmo_object_id_t id)
{
    for (size_t i = 0; i < count; i++) {
        if (groups[i] == id) {
            return true;
        }
    }
    return false;
}

static bool push_visibility_group(nmo_allocator_t *scratch, nmo_object_id_t *inline_groups,
                                  size_t inline_cap, nmo_object_id_t **heap_groups,
                                  size_t *heap_cap, nmo_object_id_t **groups, size_t *count,
                                  nmo_object_id_t id)
{
    if (*count < inline_cap && *heap_groups == NULL) {
        (*groups)[(*count)++] = id;
        return true;
    }
    if (*heap_groups == NULL) {
        size_t next_cap = inline_cap * 2u;
        nmo_object_id_t *grown = (nmo_object_id_t *)nmo_realloc_copy(
            scratch, NULL, 0u, next_cap * sizeof(nmo_object_id_t), 0u);
        if (grown == NULL) {
            return false;
        }
        memcpy(grown, inline_groups, *count * sizeof(nmo_object_id_t));
        *heap_groups = grown;
        *heap_cap = next_cap;
        *groups = grown;
    } else if (*count == *heap_cap) {
        if (*heap_cap > SIZE_MAX / (2u * sizeof(nmo_object_id_t))) {
            return false;
        }
        size_t next_cap = *heap_cap * 2u;
        nmo_object_id_t *grown = (nmo_object_id_t *)nmo_realloc_copy(
            scratch, *heap_groups, *heap_cap * sizeof(nmo_object_id_t),
            next_cap * sizeof(nmo_object_id_t), 0u);
        if (grown == NULL) {
            return false;
        }
        *heap_groups = grown;
        *heap_cap = next_cap;
        *groups = grown;
    }
    (*groups)[(*count)++] = id;
    return true;
}

bool eng_show(nmo_engine_t *engine, nmo_object_id_t id, int32_t show)
{
    if (engine == NULL) {
        return false;
    }
    if (id == 0) {
        return true;
    }
    int32_t flags = show == SHOW_SHOW ? OBJECT_VISIBLE
                    : show == SHOW_HIERARCHICAL_HIDE ? OBJECT_HIERARCHICAL_HIDE
                                                     : 0;
    if (nmo_world_class(engine->world, id) != NMO_CID_GROUP) {
        return eng_set_object_visibility(engine, id, flags);
    }

    /* Iteratively collect reachable subgroups so cyclic CKGroups cannot overflow the stack. */
    nmo_object_id_t inline_groups[32];
    nmo_object_id_t *heap_groups = NULL;
    size_t heap_cap = 0;
    nmo_object_id_t *groups = inline_groups;
    size_t group_count = 1u;
    groups[0] = id;

    eng_map_t seen_groups = {.allocator = engine->host_allocator};
    bool ok = true;
    for (size_t g = 0; g < group_count; g++) {
        nmo_object_id_t group_id = groups[g];
        int32_t count = nmo_engine_group_count(engine, group_id);
        if (count <= 0) {
            continue;
        }
        for (int32_t i = 0; i < count; i++) {
            nmo_object_id_t member = nmo_engine_group_object(engine, group_id, i);
            if (member == 0 || nmo_world_class(engine->world, member) != NMO_CID_GROUP) {
                continue;
            }
            bool already = group_count <= 32u
                ? visibility_group_listed(groups, group_count, member)
                : eng_map_get(&seen_groups, member) >= 0;
            if (already) {
                continue;
            }
            if (group_count == 32u && seen_groups.entries == NULL) {
                if (!eng_map_reserve(&seen_groups, group_count + 16u)) {
                    ok = false;
                    goto cleanup;
                }
                for (size_t prev = 0; prev < group_count; prev++) {
                    if (!eng_map_put(&seen_groups, groups[prev], 1)) {
                        ok = false;
                        goto cleanup;
                    }
                }
            }
            if (seen_groups.entries != NULL && !eng_map_put(&seen_groups, member, 1)) {
                ok = false;
                goto cleanup;
            }
            if (!push_visibility_group(engine->host_allocator, inline_groups,
                                       sizeof(inline_groups) / sizeof(inline_groups[0]),
                                       &heap_groups, &heap_cap, &groups, &group_count, member)) {
                ok = false;
                goto cleanup;
            }
        }
    }

    if (!eng_set_object_visibility(engine, id, flags)) {
        ok = false;
        goto cleanup;
    }
    for (size_t g = 0; g < group_count; g++) {
        nmo_object_id_t group_id = groups[g];
        int32_t count = nmo_engine_group_count(engine, group_id);
        for (int32_t i = 0; i < count; i++) {
            nmo_object_id_t member = nmo_engine_group_object(engine, group_id, i);
            if (member != 0 && member != group_id &&
                !eng_set_object_visibility(engine, member, flags)) {
                ok = false;
                goto cleanup;
            }
        }
    }

cleanup:
    eng_map_release(&seen_groups);
    eng_storage_free(engine->host_allocator, heap_groups);
    return ok;
}

int32_t eng_object_visibility(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_object_flags(engine, id);
}

bool eng_set_object_visibility(nmo_engine_t *engine, nmo_object_id_t id, int32_t flags)
{
    if (engine == NULL || id == 0) {
        return false;
    }
    const uint8_t vis = flags_to_vis_bits(flags);
    nmo_object_state_t *state = nmo_world_get_mut(engine->world, id, NMO_CID_OBJECT);
    if (state != NULL) {
        state->visibility_flags = vis;
        return true;
    }
    if (engine->visibility_cid != 0 && nmo_world_has(engine->world, id)) {
        uint8_t *sparse = nmo_world_sparse_ensure(engine->world, id, engine->visibility_cid);
        if (sparse != NULL) {
            *sparse = vis;
            return true;
        }
    }
    return false;
}

bool nmo_engine_object_is_visible(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return engine != NULL && (eng_object_flags(engine, id) & OBJECT_VISIBLE) != 0;
}
