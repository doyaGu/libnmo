/* Keyed animation membership, root selection and runtime centering offsets. */
#include "animation_internal.h"

#include "object/nmo_class_ids.h"
#include "object/builtin/nmo_character_schemas.h"

#include <math.h>

static const void *keyed_state(const nmo_engine_t *engine, nmo_object_id_t id, uint32_t class_id)
{
    nmo_world_row_t row;
    return (class_id & NMO_WORLD_REGISTERED_COMPONENT_BIT) == 0u &&
                   nmo_world_resolve(engine->world, id, &row) && row.class_id == class_id
               ? nmo_world_row_get(&row, (nmo_component_id_t)class_id)
               : NULL;
}

static const nmo_objectanimation_state_t *keyed_part(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return keyed_state(engine, id, NMO_CID_OBJECTANIMATION);
}

/* CKKeyedAnimation's root entity, the world's (CKAnimation's root_entity); 0 for none */
static nmo_object_id_t keyed_root_entity(const nmo_engine_t *engine, nmo_object_id_t id)
{
    const nmo_animation_state_t *state = eng_animation_state(engine, id);
    return state != NULL ? nmo_world_ref(engine->world, id, &state->root_entity) : 0;
}

static void keyed_set_root_entity(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t root)
{
    nmo_animation_state_t *state = eng_animation_state(engine, id) != NULL
        ? nmo_world_get_mut(engine->world, id, NMO_CID_ANIMATION) : NULL;
    if (state == NULL) return;
    nmo_ref_t ref = nmo_ref_from_id(0);
    state->root_entity = root != 0 && nmo_world_ref_to(engine->world, id, root, &ref) ? ref : nmo_ref_from_id(0);
    state->has_root_entity = 1;
}

static bool keyed_set_parent(nmo_engine_t *engine, eng_animations_t *animations,
                             nmo_object_id_t part, nmo_object_id_t parent_id)
{
    if (part == 0 || animations == NULL || animations->parent_cid == 0) return false;
    nmo_object_id_t *slot = (nmo_object_id_t *)nmo_world_sparse_ensure(
        engine->world, part, animations->parent_cid);
    if (slot == NULL) return false;
    *slot = parent_id;
    return true;
}

static void keyed_remove(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)user;
    (void)world;
    (void)id;
    eng_keyed_animation_t *runtime = (eng_keyed_animation_t *)data;
    nmo_array_dispose(&runtime->members);
    nmo_array_dispose(&runtime->order);
    *runtime = (eng_keyed_animation_t){0};
}

static eng_keyed_animation_t *keyed_runtime(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_animations_t *animations = eng_animations_state(engine);
    const nmo_keyedanimation_state_t *state = keyed_state(engine, id, NMO_CID_KEYEDANIMATION);
    if (animations == NULL || animations->keyed_cid == 0 || state == NULL ||
        (state->animation_count != 0 && state->animation_ids == NULL)) return NULL;
    eng_keyed_animation_t *runtime = (eng_keyed_animation_t *)nmo_world_sparse_ensure(
        engine->world, id, animations->keyed_cid);
    if (runtime == NULL) return NULL;
    runtime->id = id;
    if (runtime->ready) return runtime;
    /* Native Load transfers each child's pending nonzero vector, in list order,
     * once. The transfer and parent links belong to this engine, not the file. */
    for (uint32_t i = 0; i < state->animation_count; i++) {
        nmo_object_id_t part = nmo_world_ref(engine->world, id, &state->animation_ids[i]);
        const nmo_objectanimation_state_t *child = keyed_part(engine, part);
        if (child == NULL) continue;
        if (!keyed_set_parent(engine, animations, part, id)) return NULL;
        if (eng_map_get(&animations->consumed, part) >= 0) continue;
        if (!eng_map_put(&animations->consumed, part, 0)) return NULL;
        nmo_vector_t vector = child->root_pos;
        if (child->has_root_pos && (vector.x != 0 || vector.y != 0 || vector.z != 0) &&
            isfinite(vector.x) && isfinite(vector.y) && isfinite(vector.z)) runtime->offset = vector;
    }
    runtime->ready = true;
    return runtime;
}

static nmo_status_t load_animations(nmo_engine_t *engine, void *manager_state, const eng_range_t *range)
{
    (void)manager_state;
    nmo_world_query_desc_t desc = eng_range_query(engine, range, NMO_CID_KEYEDANIMATION, false);
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world, &desc, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            if (keyed_runtime(engine, it.ids[i]) == NULL) return NMO_ERR_NOMEM;
        }
    }
    return NMO_OK;
}

static void free_animations(nmo_engine_t *engine, void *manager_state)
{
    (void)engine;
    eng_animations_t *animations = (eng_animations_t *)manager_state;
    if (animations == NULL) return;
    eng_map_release(&animations->consumed);
}

void eng_copy_animation(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target,
                          const nmo_object_id_t *originals, const nmo_object_id_t *copies, size_t count)
{
    /* its step, playback settings, character, entity, merge factor, sources and root entity are
       the world's copy of the row, which maps the references to the copies */
    (void)originals; (void)copies; (void)count;
    eng_animations_t *animations = eng_animations_state(engine);
    if (animations == NULL || animations->keyed_cid == 0) return;
    const eng_keyed_animation_t *from = nmo_world_get(engine->world, source, animations->keyed_cid);
    eng_keyed_animation_t *copy = nmo_world_get_mut(engine->world, target, animations->keyed_cid);
    if (from == NULL || copy == NULL) return;
    copy->offset = from->offset;
    /* its root entity is the world's copy of the row; RCKKeyedAnimation::Copy invalidates the
       selected root channel */
    copy->root_animation = 0;
    copy->sorted = false;
}

static nmo_object_id_t keyed_entity(const nmo_engine_t *engine, nmo_object_id_t part)
{
    return eng_object_animation_entity(engine,part);
}

/* UpdateRootEntity walks from the first bound channel to the character, or
 * to a standalone hierarchy's top when no character is attached. */
static nmo_object_id_t keyed_hierarchy_root(const nmo_engine_t *engine, nmo_object_id_t id,
                                            const nmo_keyedanimation_state_t *state)
{
    int32_t entity = -1;
    for (uint32_t i = 0; entity < 0 && i < state->animation_count; i++) {
        nmo_object_id_t part = nmo_world_ref(engine->world, id, &state->animation_ids[i]);
        entity = eng_entity_index(engine, keyed_entity(engine, part));
    }
    nmo_object_id_t character = eng_animation_character(engine,id);
    for (size_t visited = 0; entity >= 0 && visited < eng_entity_count(engine); visited++) {
        const eng_entity_t *current = eng_entity_at(engine, entity);
        int32_t parent = current->parent;
        nmo_object_id_t parent_id = parent >= 0 ? eng_entity_at(engine, parent)->id : 0;
        if (parent_id == character || (parent_id != 0 && nmo_world_class(engine->world, parent_id) == NMO_CID_CHARACTER)) return current->id;
        entity = parent;
    }
    return 0;
}

static bool keyed_contains(const nmo_engine_t *engine, const nmo_keyedanimation_state_t *state,
                            nmo_object_id_t group, nmo_object_id_t part)
{
    for (uint32_t i = 0; i < state->animation_count; i++) {
        if (nmo_world_ref(engine->world, group, &state->animation_ids[i]) == part) return true;
    }
    return false;
}

static nmo_object_id_t keyed_root(nmo_engine_t *engine, eng_keyed_animation_t *runtime,
                                   const nmo_keyedanimation_state_t *state)
{
    if (eng_entity_index(engine, keyed_root_entity(engine, runtime->id)) < 0) {
        keyed_set_root_entity(engine, runtime->id, keyed_hierarchy_root(engine, runtime->id, state));
        runtime->root_animation = 0;
    }
    nmo_object_id_t root = keyed_root_entity(engine, runtime->id);
    if (root == 0) return 0;
    if (runtime->root_animation != 0 &&
        keyed_contains(engine, state, runtime->id, runtime->root_animation) &&
        keyed_entity(engine, runtime->root_animation) == root) return runtime->root_animation;
    runtime->root_animation = 0;
    for (uint32_t i = 0; i < state->animation_count; i++) {
        nmo_object_id_t part = nmo_world_ref(engine->world, runtime->id, &state->animation_ids[i]);
        if (keyed_entity(engine, part) == root) {
            runtime->root_animation = part;
            break;
        }
    }
    return runtime->root_animation;
}

bool eng_animation_root_offset(const nmo_engine_t *engine, nmo_object_id_t animation, nmo_vector_t *out)
{
    const eng_animations_t *animations = eng_animations_state(engine);
    if (animations == NULL || animations->parent_cid == 0 || animations->keyed_cid == 0) return false;
    const nmo_object_id_t *parent = nmo_world_get(engine->world, animation, animations->parent_cid);
    if (parent == NULL || *parent == 0) return false;
    const eng_keyed_animation_t *runtime = nmo_world_get(engine->world, *parent, animations->keyed_cid);
    if (runtime == NULL || runtime->root_animation != animation || !nmo_world_has(engine->world, *parent)) return false;
    *out = runtime->offset;
    return true;
}

nmo_object_id_t eng_keyed_animation_root(nmo_engine_t *engine, nmo_object_id_t animation)
{
    eng_animations_t *animations = eng_animations_state(engine);
    eng_keyed_animation_t *runtime = keyed_runtime(engine, animation);
    const nmo_keyedanimation_state_t *state = keyed_state(engine, animation, NMO_CID_KEYEDANIMATION);
    if (animations == NULL || runtime == NULL || state == NULL) return 0;
    nmo_object_id_t root = keyed_root(engine, runtime, state);
    if (root != 0 && !keyed_set_parent(engine, animations, root, animation)) return 0;
    return root;
}

bool eng_keyed_animation_update_root(nmo_engine_t *engine, nmo_object_id_t animation,
    nmo_object_id_t fallback, nmo_object_id_t *root)
{
    eng_keyed_animation_t *runtime = keyed_runtime(engine,animation);
    const nmo_keyedanimation_state_t *state = keyed_state(engine,animation,NMO_CID_KEYEDANIMATION);
    if (runtime == NULL || state == NULL) return false;
    nmo_object_id_t found = keyed_hierarchy_root(engine,animation,state);
    if (found == 0 && eng_entity_index(engine,fallback) >= 0) found = fallback;
    keyed_set_root_entity(engine, animation, found);
    runtime->root_animation = 0;
    runtime->sorted = false;
    *root = keyed_root_entity(engine, animation);
    return true;
}

nmo_object_id_t eng_keyed_animation_root_entity(nmo_engine_t *engine, nmo_object_id_t animation)
{
    eng_keyed_animation_t *runtime = keyed_runtime(engine,animation);
    const nmo_keyedanimation_state_t *state = keyed_state(engine,animation,NMO_CID_KEYEDANIMATION);
    if (runtime == NULL || state == NULL) return 0;
    keyed_root(engine,runtime,state);
    return keyed_root_entity(engine, animation);
}

bool eng_keyed_animation_set_root_entity(nmo_engine_t *engine, nmo_object_id_t animation, nmo_object_id_t root)
{
    eng_keyed_animation_t *runtime = keyed_runtime(engine,animation);
    if (runtime == NULL || (root != 0 && eng_entity_index(engine,root) < 0)) return false;
    keyed_set_root_entity(engine, animation, root);
    runtime->root_animation = 0; runtime->sorted = false;
    return true;
}

bool eng_keyed_animation_center(nmo_engine_t *engine, nmo_object_id_t animation, float frame)
{
    if (!isfinite(frame)) return false;
    eng_keyed_animation_t *runtime = keyed_runtime(engine, animation);
    const nmo_keyedanimation_state_t *state = keyed_state(engine, animation, NMO_CID_KEYEDANIMATION);
    if (runtime == NULL || state == NULL) return false;
    nmo_object_id_t root = keyed_root(engine, runtime, state);
    if (root == 0) return false;
    nmo_vector_t position = {0};
    eng_animation_position(engine, root, frame, &position);
    if (!isfinite(position.x) || !isfinite(position.y) || !isfinite(position.z)) return false;
    eng_animations_t *animations = eng_animations_state(engine);
    if (!keyed_set_parent(engine, animations, root, animation)) return false;
    runtime->offset = (nmo_vector_t){-position.x,-position.y,-position.z};
    return true;
}

nmo_object_id_t eng_keyed_animation_part(nmo_engine_t *engine, nmo_object_id_t animation, nmo_object_id_t entity)
{
    eng_keyed_animation_t *runtime = keyed_runtime(engine,animation);
    const nmo_keyedanimation_state_t *state = keyed_state(engine,animation,NMO_CID_KEYEDANIMATION);
    if (runtime == NULL || state == NULL || entity == 0) return 0;
    if (entity == keyed_root_entity(engine, animation)) return eng_keyed_animation_root(engine,animation);
    size_t count = runtime->sorted ? runtime->order.count : state->animation_count;
    for (size_t i = 0; i < count; i++) {
        nmo_object_id_t id = runtime->sorted ? NMO_ARRAY_DATA(eng_animation_channel_t, &runtime->order)[i].id : nmo_world_ref(engine->world,animation,&state->animation_ids[i]);
        if (!eng_destroyed(engine, id) && keyed_entity(engine,id) == entity) return id;
    }
    return 0;
}

float eng_character_animation_lod(const nmo_engine_t *engine, nmo_object_id_t character)
{
    int32_t index = eng_entity_index(engine, character);
    return index >= 0 && nmo_world_class(engine->world, character) == NMO_CID_CHARACTER
        ? eng_entity_at(engine, index)->animation_lod : 0;
}

bool eng_character_set_animation_lod(nmo_engine_t *engine, nmo_object_id_t character, float lod)
{
    int32_t index = eng_entity_index(engine, character);
    if (index < 0 || nmo_world_class(engine->world, character) != NMO_CID_CHARACTER || !isfinite(lod)) return false;
    eng_entity_at(engine, index)->animation_lod = lod;
    return true;
}

void eng_animations_end_frame(nmo_engine_t *engine)
{
    nmo_world_query_desc_t desc = {.class_id = NMO_CID_CHARACTER};
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world, &desc, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            int32_t index = eng_entity_index(engine, it.ids[i]);
            if (index >= 0) {
                eng_entity_t *entity = eng_entity_at(engine, index);
                if (entity->moveable_flags & VX_MOVEABLE_CHARACTERRENDERED) {
                    entity->moveable_flags &= ~VX_MOVEABLE_CHARACTERRENDERED;
                }
            }
        }
    }
}

/* Keep the sorted list private. Membership, target rebinding and root/floor
 * changes invalidate it; loading never trusts the file's SUBANIMSSORTED bit. */
static bool keyed_order(nmo_engine_t *engine, eng_keyed_animation_t *runtime,
                         const nmo_keyedanimation_state_t *state, nmo_object_id_t character, nmo_object_id_t floor)
{
    const nmo_object_id_t root_entity = keyed_root_entity(engine, runtime->id);
    bool changed = !runtime->sorted || runtime->members.count != state->animation_count ||
        runtime->sort_character != character || runtime->sort_root != root_entity || runtime->sort_floor != floor;
    for (uint32_t i = 0; !changed && i < state->animation_count; i++) {
        nmo_object_id_t id = nmo_world_ref(engine->world, runtime->id, &state->animation_ids[i]);
        if (NMO_ARRAY_DATA(eng_animation_member_t, &runtime->members)[i].id != id || NMO_ARRAY_DATA(eng_animation_member_t, &runtime->members)[i].entity != keyed_entity(engine, id)) changed = true;
    }
    if (!changed) return true;
    if (!NMO_ARRAY_RESERVE(eng_animation_member_t, &runtime->members, state->animation_count, engine->world_allocator) ||
        !NMO_ARRAY_RESERVE(eng_animation_channel_t, &runtime->order, state->animation_count, engine->world_allocator)) return false;
    runtime->members.count = state->animation_count;
    runtime->order.count = 0;
    for (uint32_t i = 0; i < state->animation_count; i++) {
        nmo_object_id_t id = nmo_world_ref(engine->world, runtime->id, &state->animation_ids[i]);
        nmo_object_id_t entity = keyed_entity(engine, id);
        NMO_ARRAY_DATA(eng_animation_member_t, &runtime->members)[i] = (eng_animation_member_t){id,entity};
        /* CheckPreDeletion removes dead object references from the runtime
         * list. Keep explicit empty snapshot slots, without counting a dead
         * channel toward the LOD budget or rewriting the saved membership. */
        if (id == 0 && nmo_ref_runtime_id(&state->animation_ids[i]) != 0) continue;
        float contribution = -1e30f;
        if (character != 0 && keyed_part(engine, id) != NULL) {
            contribution = -1e10f;
            if (entity != 0 && nmo_world_has(engine->world, entity) && eng_entity_index(engine, entity) >= 0) {
                contribution = entity == root_entity || entity == floor ? 1e30f : eng_animation_contribution(engine, id);
            }
        }
        NMO_ARRAY_DATA(eng_animation_channel_t, &runtime->order)[runtime->order.count++] = (eng_animation_channel_t){id,contribution};
    }
    if (character != 0) {
        for (size_t i = 1; i < runtime->order.count; i++) {
            eng_animation_channel_t value = NMO_ARRAY_DATA(eng_animation_channel_t, &runtime->order)[i];
            size_t j = i;
            while (j > 0 && NMO_ARRAY_DATA(eng_animation_channel_t, &runtime->order)[j-1].contribution < value.contribution) {
                NMO_ARRAY_DATA(eng_animation_channel_t, &runtime->order)[j] = NMO_ARRAY_DATA(eng_animation_channel_t, &runtime->order)[j-1];
                j--;
            }
            NMO_ARRAY_DATA(eng_animation_channel_t, &runtime->order)[j] = value;
        }
    }
    runtime->sort_character = character;
    runtime->sort_root = root_entity;
    runtime->sort_floor = floor;
    runtime->sorted = true;
    return true;
}

void eng_keyed_animation_refresh(nmo_engine_t *engine, nmo_object_id_t animation)
{
    eng_animations_t *animations = eng_animations_state(engine);
    if (animations == NULL || animations->keyed_cid == 0) return;
    eng_keyed_animation_t *runtime = nmo_world_get_mut(engine->world, animation, animations->keyed_cid);
    const nmo_keyedanimation_state_t *state = keyed_state(engine,animation,NMO_CID_KEYEDANIMATION);
    if (runtime == NULL || state == NULL) return;
    runtime->root_animation = 0;
    runtime->sorted = runtime->ready = false;
}

bool eng_keyed_animation_channels(nmo_engine_t *engine, nmo_object_id_t animation,
    const eng_animation_channel_t **out, size_t *count)
{
    eng_animations_t *animations = eng_animations_state(engine);
    eng_keyed_animation_t *runtime = keyed_runtime(engine, animation);
    const nmo_keyedanimation_state_t *state = keyed_state(engine, animation, NMO_CID_KEYEDANIMATION);
    if (animations == NULL || runtime == NULL || state == NULL) return false;
    nmo_object_id_t root = keyed_root(engine, runtime, state);
    if (root != 0 && !keyed_set_parent(engine, animations, root, animation)) return false;
    nmo_object_id_t character = eng_animation_character(engine,animation);
    const nmo_character_state_t *actor = keyed_state(engine, character, NMO_CID_CHARACTER);
    if (actor == NULL) character = 0;
    nmo_object_id_t floor = actor != NULL ? eng_character_floor_reference(engine,character) : 0;
    if (eng_entity_index(engine, floor) < 0) floor = 0;
    if (!keyed_order(engine, runtime, state, character, floor)) return false;
    *out = runtime->order.data;
    *count = runtime->order.count;
    return true;
}

bool eng_keyed_animation_set_step(nmo_engine_t *engine, nmo_object_id_t animation, float step)
{
    const eng_animation_channel_t *channels;
    size_t count;
    if (!eng_keyed_animation_channels(engine,animation,&channels,&count)) return false;
    nmo_object_id_t character = eng_animation_character(engine,animation);
    const nmo_character_state_t *actor = keyed_state(engine,character,NMO_CID_CHARACTER);
    nmo_object_id_t floor = actor != NULL ? eng_character_floor_reference(engine,character) : 0;
    if (actor == NULL) character = 0;
    if (eng_entity_index(engine,floor) < 0) floor = 0;
    int32_t character_index = eng_entity_index(engine, character);
    if (character_index >= 0 && count != 0) {
        size_t required = floor != 0 ? 2 : 1;
        float lod = (eng_entity_at(engine, character_index)->moveable_flags & VX_MOVEABLE_CHARACTERRENDERED)
            ? eng_character_animation_lod(engine, character) : 0;
        if (count > required && lod < 1) {
            /* Preserve the native wide product before truncating. Negative
             * finite LODs keep the required prefix instead of underflowing. */
            double additional = (double)(count-required) * fmaxf(lod, 0);
            count = (size_t)additional + required;
        }
    }
    step = step > 1 ? 1 : step < 0 ? 0 : step;
    for (size_t i = 0; i < count; i++) {
        eng_object_animation_apply_step(engine, channels[i].id, step, animation);
    }
    return eng_animation_set_current_step(engine, animation, step);
}

/* The copy state of an animation and its keys (its kind's copy) */
nmo_status_t eng_animations_copy(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy,
                                         const eng_copy_t *set)
{
    eng_copy_animation(engine, original, copy, set->originals, set->copies, set->count);
    eng_copy_animation_keys(engine, original, copy,
                            (eng_copy_class_dependencies(set, NMO_CID_CHARACTER) & 1u) != 0);
    return NMO_OK;
}

static void animations_end_frame(nmo_engine_t *engine, void *manager_state)
{
    (void)manager_state;
    eng_animations_end_frame(engine);
}

static void animations_init(nmo_engine_t *engine, void *manager_state)
{
    eng_animations_t *animations = (eng_animations_t *)manager_state;
    const nmo_component_desc_t keyed_desc = {
        .kind = NMO_COMPONENT_SPARSE,
        .size = sizeof(eng_keyed_animation_t),
        .align = _Alignof(eng_keyed_animation_t),
        .hooks = {.user = engine, .remove = keyed_remove},
    };
    const nmo_component_desc_t parent_desc = {
        .kind = NMO_COMPONENT_SPARSE,
        .size = sizeof(nmo_object_id_t),
        .align = _Alignof(nmo_object_id_t),
    };
    (void)nmo_world_register_component(engine->world, &keyed_desc, &animations->keyed_cid);
    (void)nmo_world_register_component(engine->world, &parent_desc, &animations->parent_cid);
    animations->consumed.allocator = engine->world_allocator;
}

static const eng_engine_hooks_t animations_engine_hooks = {
    .order = ENG_STAGE_ANIMATION,
    .objects_loaded = load_animations,
    .end_frame = animations_end_frame,
};

static nmo_object_id_t keyed_effective_root_const(
    const nmo_engine_t *engine,
    const eng_keyed_animation_t *ka)
{
    const nmo_keyedanimation_state_t *state =
        (const nmo_keyedanimation_state_t *)keyed_state(engine, ka->id, NMO_CID_KEYEDANIMATION);
    if (state == NULL) {
        return ka->root_animation;
    }
    nmo_object_id_t root = keyed_root_entity(engine, ka->id);
    if (eng_entity_index(engine, root) < 0) {
        root = keyed_hierarchy_root(engine, ka->id, state);
    }
    if (root == 0u) {
        return 0u;
    }
    if (ka->root_animation != 0u &&
        keyed_contains(engine, state, ka->id, ka->root_animation) &&
        keyed_entity(engine, ka->root_animation) == root) {
        return ka->root_animation;
    }
    for (uint32_t i = 0u; i < state->animation_count; ++i) {
        nmo_object_id_t part = nmo_world_ref(engine->world, ka->id, &state->animation_ids[i]);
        if (keyed_entity(engine, part) == root) {
            return part;
        }
    }
    return 0u;
}

nmo_status_t eng_object_animation_export_state(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    void *exported_state,
    const eng_export_context_t *ctx)
{
    (void)class_id;
    (void)ctx;
    const eng_animations_t *animations = eng_animations_state(engine);
    if (animations == NULL || animations->parent_cid == 0u || animations->keyed_cid == 0u) {
        return NMO_OK;
    }
    const nmo_object_id_t *parent_id =
        (const nmo_object_id_t *)nmo_world_get(engine->world, id, animations->parent_cid);
    if (parent_id == NULL || *parent_id == 0u ||
        !nmo_world_has(engine->world, *parent_id) ||
        eng_destroyed(engine, *parent_id)) {
        return NMO_OK;
    }
    const eng_keyed_animation_t *ka = (const eng_keyed_animation_t *)nmo_world_get(
        engine->world, *parent_id, animations->keyed_cid);
    if (ka == NULL || !ka->ready) {
        return NMO_OK;
    }

    nmo_objectanimation_state_t *dst = (nmo_objectanimation_state_t *)exported_state;
    if (dst->format == CKOBJANIM_FORMAT_NONE) {
        return NMO_OK;
    }
    const nmo_object_id_t root_anim = keyed_effective_root_const(engine, ka);
    if (root_anim == id) {
        dst->root_pos = ka->offset;
        dst->has_root_pos = 1u;
    } else if (root_anim != 0u) {
        dst->root_pos = (nmo_vector_t){0};
        dst->has_root_pos = (dst->format == CKOBJANIM_FORMAT_LEGACY) ? 0u : 1u;
    }
    return NMO_OK;
}

const eng_manager_desc_t eng_animations_desc = {
    .name = "animations",
    .state_size = sizeof(eng_animations_t),
    .slot = ENG_MANAGER_SLOT_ANIMATIONS,
    .destroy = free_animations,
    .engine_hooks = &animations_engine_hooks,
    .init = animations_init,
};
