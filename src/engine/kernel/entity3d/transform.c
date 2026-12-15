/**
 * @file transform.c
 * @brief The 3D entities' matrices and hierarchy, as CK3dEntity keeps them.
 *
 * Each CK3dEntity of a file the engine runs has a world matrix (the file's)
 * and a local one (relative to its parent), as RCK3dEntity does once a file
 * is loaded. The functions here are RCK3dEntity's (the reference is the
 * Ballanced render engine): changing either matrix updates the other, and
 * the children move along unless asked to keep their place. The matrix
 * functions are VxMath's (Vx3DMultiplyMatrix and the others), whose
 * convention is the one here: rows 0 to 2 hold the X, Y and Z axes, row 3
 * the position, and a point maps to x * row 0 + y * row 1 + z * row 2 +
 * row 3. Nothing is drawn: the matrices are what blocks and operations read.
 */


#include "transform_internal.h"

/* ============================================================================
 * Entities
 * ============================================================================ */

void eng_entities_sync(nmo_engine_t *engine)
{
    if (engine == NULL || engine->world == NULL) return;
    uint32_t version = nmo_world_layout_version(engine->world);
    if (engine->entity_layout_version == version) return;
    for (size_t i = 0; i < engine->entity_ids.count; i++) {
        nmo_object_id_t id = NMO_ARRAY_DATA(nmo_object_id_t, &engine->entity_ids)[i];
        if (id == 0) continue;
        eng_entity_t *entity = (eng_entity_t *)nmo_world_storage_get_held(
            engine->world, id, engine->entity_cid);
        eng_entity_render_t *render = (eng_entity_render_t *)nmo_world_storage_get_held(
            engine->world, id, engine->entity_render_cid);
        if (entity != NULL) {
            entity->state_ptr = (const nmo_3dentity_state_t *)nmo_world_storage_get_held(
                engine->world, id, NMO_CID_3DENTITY);
            entity->hidden = nmo_world_hidden(engine->world, id);
        }
        NMO_ARRAY_DATA(eng_entity_t *, &engine->entity_ptrs)[i] = entity != NULL ? entity : &engine->retired_entity_stub;
        NMO_ARRAY_DATA(eng_entity_render_t *, &engine->entity_render_ptrs)[i] =
            render != NULL ? render : &engine->retired_entity_render_stub;
    }
    engine->entity_layout_version = version;
}

static void entity_column_add(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)world;
    nmo_engine_t *engine = (nmo_engine_t *)user;
    eng_entities_sync(engine);
    eng_entity_t *entity = (eng_entity_t *)data;
    entity->id = id;
}

static void entity_column_remove(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)world;
    nmo_engine_t *engine = (nmo_engine_t *)user;
    eng_entity_t *entity = (eng_entity_t *)data;
    if (engine->ending) {
        entity->slot = 0u;
        entity->destroyed = true;
        return;
    }
    eng_map_remove(&engine->entity_map, id);
    if (entity->slot > 0 && (size_t)(entity->slot - 1u) < engine->entity_ids.count) {
        size_t slot = (size_t)(entity->slot - 1u);
        NMO_ARRAY_DATA(nmo_object_id_t, &engine->entity_ids)[slot] = 0u;
        NMO_ARRAY_DATA(eng_entity_t *, &engine->entity_ptrs)[slot] = &engine->retired_entity_stub;
        NMO_ARRAY_DATA(eng_entity_render_t *, &engine->entity_render_ptrs)[slot] = &engine->retired_entity_render_stub;
        engine->retired_entity_stub.destroyed = true;
        if (slot + 1u == engine->entity_ids.count) {
            engine->entity_ids.count--;
            engine->entity_ptrs.count--;
            engine->entity_render_ptrs.count--;
            while (engine->free_entity_slots.count > 0 &&
                   (size_t)NMO_ARRAY_DATA(int32_t, &engine->free_entity_slots)[engine->free_entity_slots.count - 1u] +
                           1u ==
                       engine->entity_ids.count) {
                engine->free_entity_slots.count--;
                engine->entity_ids.count--;
                engine->entity_ptrs.count--;
                engine->entity_render_ptrs.count--;
            }
        } else {
            int32_t *free_slot = NULL;
            if (NMO_ARRAY_PUSH(&engine->free_entity_slots, engine->world_allocator, free_slot)) {
                *free_slot = (int32_t)slot;
            }
        }
    }
    entity->slot = 0u;
    entity->destroyed = true;
    engine->entity_membership_version++;
}

int32_t eng_entity_index(const nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t index = id != 0 ? eng_map_get(&engine->entity_map, id) : -1;
    return index >= 0 && !eng_entity_const_at(engine, index)->destroyed ? index : -1;
}

static int32_t eng_entity_add(nmo_engine_t *engine, nmo_object_id_t id, const float *world,
                              uint32_t moveable_flags)
{
    eng_entities_sync(engine);
    eng_entity_t *entity = (eng_entity_t *)nmo_world_get_mut(engine->world, id, engine->entity_cid);
    eng_entity_render_t *render =
        (eng_entity_render_t *)nmo_world_get_mut(engine->world, id, engine->entity_render_cid);
    if (entity == NULL || render == NULL) {
        return -1;
    }
    int32_t index = -1;
    if (engine->free_entity_slots.count > 0) {
        index = NMO_ARRAY_DATA(int32_t, &engine->free_entity_slots)[engine->free_entity_slots.count - 1u];
        if (!eng_map_put(&engine->entity_map, id, index)) {
            return -1;
        }
        engine->free_entity_slots.count--;
    } else {
        size_t count = engine->entity_ids.count;
        if (count >= INT32_MAX ||
            !NMO_ARRAY_RESERVE(nmo_object_id_t, &engine->entity_ids, count + 1u, engine->world_allocator) ||
            !NMO_ARRAY_RESERVE(eng_entity_t *, &engine->entity_ptrs, count + 1u, engine->world_allocator) ||
            !NMO_ARRAY_RESERVE(eng_entity_render_t *, &engine->entity_render_ptrs, count + 1u, engine->world_allocator)) {
            return -1;
        }
        index = (int32_t)count;
        if (!eng_map_put(&engine->entity_map, id, index)) {
            return -1;
        }
        engine->entity_ids.count = count + 1u;
        engine->entity_ptrs.count = count + 1u;
        engine->entity_render_ptrs.count = count + 1u;
    }
    NMO_ARRAY_DATA(nmo_object_id_t, &engine->entity_ids)[index] = id;
    NMO_ARRAY_DATA(eng_entity_t *, &engine->entity_ptrs)[index] = entity;
    NMO_ARRAY_DATA(eng_entity_render_t *, &engine->entity_render_ptrs)[index] = render;
    uint32_t inst = ++engine->next_entity_instance;
    if (inst == 0u) inst = ++engine->next_entity_instance;
    *entity = (eng_entity_t){
        .id = id,
        .class_id = nmo_world_class(engine->world, id),
        .slot = (uint32_t)index + 1u,
        .instance = inst,
        .state_ptr = (const nmo_3dentity_state_t *)nmo_world_storage_get_held(
            engine->world, id, NMO_CID_3DENTITY),
        .moveable_flags = moveable_flags,
        .animation_lod = 1,
        .parent = -1,
        .first_child = -1,
        .last_child = -1,
        .next_sibling = -1,
        .prev_sibling = -1,
        .scene_active = true,
        .hidden = nmo_world_hidden(engine->world, id),
    };
    if (world != NULL) {
        memcpy(entity->world.m, world, sizeof(entity->world.m));
    } else {
        eng_matrix_identity(&entity->world);
    }
    entity->local = entity->world;
    *render = (eng_entity_render_t){0};
    engine->entity_membership_version++;
    return index;
}

/* The children list: m_Children, in the order the entities became children. */
void eng_entity_unlink(nmo_engine_t *engine, int32_t index)
{
    eng_entity_t *entity = eng_entity_at(engine, index);
    if (entity->parent < 0) {
        return;
    }
    eng_entity_t *parent = eng_entity_at(engine, entity->parent);
    if (entity->prev_sibling >= 0) {
        eng_entity_at(engine, entity->prev_sibling)->next_sibling = entity->next_sibling;
    } else {
        parent->first_child = entity->next_sibling;
    }
    if (entity->next_sibling >= 0) {
        eng_entity_at(engine, entity->next_sibling)->prev_sibling = entity->prev_sibling;
    } else {
        parent->last_child = entity->prev_sibling;
    }
    entity->parent = entity->next_sibling = entity->prev_sibling = -1;
}

void eng_entity_link(nmo_engine_t *engine, int32_t index, int32_t parent_index)
{
    eng_entity_t *entity = eng_entity_at(engine, index);
    eng_entity_t *parent = eng_entity_at(engine, parent_index);
    entity->parent = parent_index;
    entity->prev_sibling = parent->last_child;
    entity->next_sibling = -1;
    if (parent->last_child >= 0) {
        eng_entity_at(engine, parent->last_child)->next_sibling = index;
    } else {
        parent->first_child = index;
    }
    parent->last_child = index;
}

/*
 * The 3D entities of a loaded file: the world matrix each was saved with,
 * its parent, and the local matrix that makes (SetParent(parent, TRUE)).
 */
nmo_status_t eng_load_entities(nmo_engine_t *engine, const eng_range_t *range)
{
    eng_entities_sync(engine);
    uint32_t batch_base = engine->next_entity_instance;
    nmo_world_query_desc_t desc = eng_range_query(engine, range, NMO_CID_3DENTITY, true);
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world, &desc, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            nmo_world_row_t row = nmo_world_iter_row(&it, i);
            const nmo_3dentity_state_t *state = nmo_world_row_get(&row, NMO_CID_3DENTITY);
            if (state == NULL) {
                continue;
            }
            nmo_object_id_t id = it.ids[i];
            int32_t idx = eng_entity_add(engine, id, state->world_matrix, state->moveable_flags);
            if (idx < 0) {
                return NMO_ERR_NOMEM;
            }
            eng_entity_t *added = eng_entity_at(engine, idx);
            added->entity_flags = state->entity_flags;
            if ((added->entity_flags & CK_3DENTITY_UPDATELASTFRAME) != 0u) {
                eng_entity_note_last_frame(engine, idx);
            }
            /* RCK3dEntity::Load's SetPriority of a saved Z order */
            added->render_priority = nmo_3dentity_effective_z_order(state);
        }
    }
    /* The parents, once every entity of the file is there */
    nmo_world_query_begin(engine->world, &desc, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            nmo_world_row_t row = nmo_world_iter_row(&it, i);
            const nmo_3dentity_state_t *state = nmo_world_row_get(&row, NMO_CID_3DENTITY);
            nmo_object_id_t parent_id = state != NULL ? nmo_ref_runtime_id(&state->parent) : 0u;
            if (parent_id == 0) {
                continue;
            }
            int32_t index = eng_entity_index(engine, it.ids[i]);
            int32_t parent = eng_entity_index(engine, parent_id);
            if (index >= 0 &&
                (uint32_t)(eng_entity_const_at(engine, index)->instance - batch_base - 1u) <
                    UINT32_MAX / 2u &&
                parent >= 0 && parent != index) {
                eng_entity_link(engine, index, parent);
                eng_entity_t *entity = eng_entity_at(engine, index);
                eng_matrix_t inverse = eng_entity_at(engine, parent)->world;
                eng_matrix_inverse(&inverse, &eng_entity_at(engine, parent)->world);
                eng_matrix_multiply(&entity->local, &inverse, &entity->world);
            }
        }
    }
    return NMO_OK;
}

static void entities_init(nmo_engine_t *engine, void *manager_state)
{
    (void)manager_state;
    const nmo_class_id_t cls = NMO_CID_3DENTITY;
    const nmo_component_desc_t entity_desc = {
        .kind = NMO_COMPONENT_COLUMN,
        .size = sizeof(eng_entity_t),
        .align = _Alignof(eng_entity_t),
        .classes = &cls,
        .class_count = 1u,
        .hooks = {.user = engine, .add = entity_column_add, .remove = entity_column_remove},
    };
    const nmo_component_desc_t render_desc = {
        .kind = NMO_COMPONENT_COLUMN,
        .size = sizeof(eng_entity_render_t),
        .align = _Alignof(eng_entity_render_t),
        .classes = &cls,
        .class_count = 1u,
    };
    (void)nmo_world_register_component(engine->world, &entity_desc, &engine->entity_cid);
    (void)nmo_world_register_component(engine->world, &render_desc, &engine->entity_render_cid);
}

static void free_entities(nmo_engine_t *engine, void *manager_state)
{
    (void)manager_state;
    nmo_array_dispose(&engine->entity_ids);
    nmo_array_dispose(&engine->entity_ptrs);
    nmo_array_dispose(&engine->entity_render_ptrs);
    nmo_array_dispose(&engine->free_entity_slots);
    nmo_array_dispose(&engine->last_frame_entities);
    eng_map_release(&engine->entity_map);
}

/* A new 3D entity (CKContext::CreateObject): at the origin, without a parent. */
nmo_status_t eng_add_entity(nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_entity_add(engine, id, NULL, NMO_3DENTITY_CTOR_MOVEABLE_FLAGS) >= 0 ? NMO_OK
                                                                                   : NMO_ERR_NOMEM;
}

eng_matrix_t eng_entity_inverse(nmo_engine_t *engine, int32_t index)
{
    const eng_matrix_t *world = &eng_entity_at(engine, index)->world;
    eng_matrix_t inverse = *world;
    eng_matrix_inverse(&inverse, world);
    return inverse;
}

static bool eng_follows_parent(const eng_entity_t *child)
{
    return (child->moveable_flags & VX_MOVEABLE_DONTUPDATEFROMPARENT) == 0;
}


/* The children after the entity's world matrix changed: in place, or moving along. */
static void eng_entity_children_follow(nmo_engine_t *engine, int32_t index, bool keep_children)
{
    if (keep_children) {
        eng_matrix_t inverse = eng_entity_inverse(engine, index);
        for (int32_t c = eng_entity_at(engine, index)->first_child; c >= 0;
             c = eng_entity_at(engine, c)->next_sibling) {
            eng_entity_t *child = eng_entity_at(engine, c);
            if (eng_follows_parent(child)) {
                eng_matrix_multiply(&child->local, &inverse, &child->world);
            }
        }
        return;
    }
    for (int32_t c = eng_entity_at(engine, index)->first_child; c >= 0;
         c = eng_entity_at(engine, c)->next_sibling) {
        if (eng_follows_parent(eng_entity_at(engine, c))) {
            eng_entity_local_changed(engine, c, false);
        }
    }
}

/* WorldMatrixChanged: the local matrix follows, then the children. */
static void eng_entity_world_changed(nmo_engine_t *engine, int32_t index, bool keep_children)
{
    eng_entity_t *entity = eng_entity_at(engine, index);
    if (entity->parent >= 0) {
        eng_matrix_t inverse = eng_entity_inverse(engine, entity->parent);
        eng_matrix_multiply(&entity->local, &inverse, &entity->world);
    } else {
        entity->local = entity->world;
    }
    eng_entity_children_follow(engine, index, keep_children);
}

/* LocalMatrixChanged: the world matrix follows, then the children. */
void eng_entity_local_changed(nmo_engine_t *engine, int32_t index, bool keep_children)
{
    eng_entity_t *entity = eng_entity_at(engine, index);
    if (entity->parent >= 0) {
        eng_matrix_multiply(&entity->world, &eng_entity_at(engine, entity->parent)->world,
                            &entity->local);
    } else {
        entity->world = entity->local;
    }
    eng_entity_children_follow(engine, index, keep_children);
}

void eng_entity_ignore_animations(nmo_engine_t *engine, int32_t index, bool ignore, bool hierarchy)
{
    int32_t root = index;
    size_t count = eng_entity_count(engine);
    for (size_t visited = 0; index >= 0 && visited < count; visited++) {
        eng_entity_t *entity = eng_entity_at(engine, index);
        if (ignore) entity->moveable_flags |= CK_3DENTITY_IGNOREANIMATION;
        else entity->moveable_flags &= ~CK_3DENTITY_IGNOREANIMATION;
        if (!hierarchy) break;
        if (entity->first_child >= 0) index = entity->first_child;
        else {
            while (index != root && eng_entity_const_at(engine, index)->next_sibling < 0) index = eng_entity_const_at(engine, index)->parent;
            if (index == root) break;
            index = eng_entity_const_at(engine, index)->next_sibling;
        }
    }
}

void eng_entity_set_world_matrix(nmo_engine_t *engine, int32_t index, const eng_matrix_t *m,
                                 bool keep_children)
{
    eng_entity_at(engine, index)->world = *m;
    eng_entity_world_changed(engine, index, keep_children);
}

void eng_entity_set_local_matrix(nmo_engine_t *engine, int32_t index, const eng_matrix_t *m,
                                 bool keep_children)
{
    eng_entity_at(engine, index)->local = *m;
    eng_entity_local_changed(engine, index, keep_children);
}

/* Transform: a point of the entity's space in world space (Ref's, given one). */
void eng_entity_transform(nmo_engine_t *engine, int32_t index, eng_vector_t *dest,
                          const eng_vector_t *src, int32_t ref)
{
    const eng_matrix_t *world = &eng_entity_at(engine, index)->world;
    if (ref >= 0) {
        eng_matrix_t inverse = eng_entity_inverse(engine, ref), m;
        eng_matrix_multiply(&m, &inverse, world);
        eng_vector_transform(dest, &m, src);
    } else {
        eng_vector_transform(dest, world, src);
    }
}

/* InverseTransform: a point of world space (Ref's, given one) in the entity's space. */
void eng_entity_inverse_transform(nmo_engine_t *engine, int32_t index, eng_vector_t *dest,
                                  const eng_vector_t *src, int32_t ref)
{
    eng_matrix_t inverse = eng_entity_inverse(engine, index);
    if (ref >= 0) {
        eng_matrix_t m;
        eng_matrix_multiply(&m, &inverse, &eng_entity_at(engine, ref)->world);
        eng_vector_transform(dest, &m, src);
    } else {
        eng_vector_transform(dest, &inverse, src);
    }
}

/* TransformVector and InverseTransformVector: the same for a direction. */
void eng_entity_transform_vector(nmo_engine_t *engine, int32_t index, eng_vector_t *dest,
                                 const eng_vector_t *src, int32_t ref, bool inverse_transform)
{
    eng_matrix_t m;
    if (inverse_transform) {
        m = eng_entity_inverse(engine, index);
        if (ref >= 0) {
            eng_matrix_multiply(&m, &m, &eng_entity_at(engine, ref)->world);
        }
    } else {
        m = eng_entity_at(engine, index)->world;
        if (ref >= 0) {
            eng_matrix_t inverse = eng_entity_inverse(engine, ref);
            eng_matrix_multiply(&m, &inverse, &m);
        }
    }
    eng_vector_rotate(dest, &m, src);
}

void eng_entity_note_last_frame(nmo_engine_t *engine, int32_t index)
{
    if (engine == NULL || index < 0 || (size_t)index >= engine->entity_ids.count) {
        return;
    }
    eng_entity_t *entity = eng_entity_at(engine, index);
    if (entity->destroyed || entity->in_last_frame_list ||
        (entity->entity_flags & CK_3DENTITY_UPDATELASTFRAME) == 0u) {
        return;
    }
    nmo_object_id_t *slot = NULL;
    if (NMO_ARRAY_PUSH(&engine->last_frame_entities, engine->world_allocator, slot)) {
        *slot = entity->id;
        entity->in_last_frame_list = true;
    } else {
        engine->last_frame_overflow = true;
    }
}

void eng_entities_save_last_frame(nmo_engine_t *engine)
{
    if (engine->last_frame_overflow) {
        size_t count = eng_entity_count(engine);
        for (size_t i = 0; i < count; i++) {
            const eng_entity_t *entity = eng_entity_const_at(engine, (int32_t)i);
            eng_entity_render_t *render = eng_entity_render_at(engine, (int32_t)i);
            bool enabled = !entity->destroyed && (entity->entity_flags & CK_3DENTITY_UPDATELASTFRAME);
            if (render->has_last_frame != enabled) {
                render->has_last_frame = enabled;
            }
            if (enabled && memcmp(&render->last_frame, &entity->world, sizeof(entity->world)) != 0) {
                render->last_frame = entity->world;
            }
        }
        return;
    }
    if (engine->last_frame_entities.count == 0u) {
        return;
    }
    nmo_object_id_t *ids = NMO_ARRAY_DATA(nmo_object_id_t, &engine->last_frame_entities);
    size_t kept = 0u;
    for (size_t i = 0u; i < engine->last_frame_entities.count; i++) {
        int32_t idx = eng_entity_index(engine, ids[i]);
        if (idx < 0) {
            continue;
        }
        eng_entity_t *entity = eng_entity_at(engine, idx);
        eng_entity_render_t *render = eng_entity_render_at(engine, idx);
        bool enabled = !entity->destroyed && (entity->entity_flags & CK_3DENTITY_UPDATELASTFRAME) != 0u;
        if (render->has_last_frame != enabled) {
            render->has_last_frame = enabled;
        }
        if (enabled) {
            if (memcmp(&render->last_frame, &entity->world, sizeof(entity->world)) != 0) {
                render->last_frame = entity->world;
            }
            ids[kept++] = ids[i];
        } else {
            entity->in_last_frame_list = false;
        }
    }
    engine->last_frame_entities.count = kept;
}

const eng_matrix_t *eng_entity_last_frame_matrix(nmo_engine_t *engine, int32_t index)
{
    const eng_entity_t *entity = eng_entity_const_at(engine, index);
    const eng_entity_render_t *render = eng_entity_render_const_at(engine, index);
    return render->has_last_frame && (entity->entity_flags & CK_3DENTITY_UPDATELASTFRAME) != 0 ? &render->last_frame
                                                                                               : &entity->world;
}

/* SetPosition: the world position, from Ref's space given one. */
void eng_entity_set_position(nmo_engine_t *engine, int32_t index, const eng_vector_t *position,
                             int32_t ref, bool keep_children)
{
    eng_entity_t *entity = eng_entity_at(engine, index);
    bool parent_relative = ref >= 0 && ref == entity->parent;
    eng_vector_t requested = *position, world;
    if (ref >= 0) {
        eng_entity_transform(engine, ref, &world, position, -1);
    } else {
        world = *position;
    }
    entity = eng_entity_at(engine, index);
    eng_matrix_set_row(&entity->world, 3, &world);
    eng_entity_world_changed(engine, index, keep_children);
    if (parent_relative) {
        /* Keep the requested value through the world matrix's rounding */
        eng_matrix_set_row(&eng_entity_at(engine, index)->local, 3, &requested);
    }
}

/* GetPosition: the world position, or in Ref's space (the local one for the parent). */
eng_vector_t eng_entity_position(nmo_engine_t *engine, int32_t index, int32_t ref)
{
    const eng_entity_t *entity = eng_entity_at(engine, index);
    if (ref < 0) {
        return eng_matrix_row(&entity->world, 3);
    }
    if (ref == entity->parent) {
        return eng_matrix_row(&entity->local, 3);
    }
    eng_vector_t world = eng_matrix_row(&entity->world, 3), position;
    eng_entity_inverse_transform(engine, ref, &position, &world, -1);
    return position;
}

/* Translate: moved by a vector, in Ref's space given one. */
void eng_entity_translate(nmo_engine_t *engine, int32_t index, const eng_vector_t *vector,
                          int32_t ref, bool keep_children)
{
    eng_vector_t move = *vector;
    if (ref >= 0) {
        eng_entity_transform_vector(engine, ref, &move, vector, -1, false);
    }
    eng_entity_t *entity = eng_entity_at(engine, index);
    entity->world.m[3][0] += move.x;
    entity->world.m[3][1] += move.y;
    entity->world.m[3][2] += move.z;
    eng_entity_world_changed(engine, index, keep_children);
}

/* Rotate: about an axis (of Ref's space given one), keeping the position. */
void eng_entity_rotate(nmo_engine_t *engine, int32_t index, const eng_vector_t *axis, float angle,
                       int32_t ref, bool keep_children)
{
    if (fabsf(angle) < ENG_EPSILON) {
        return;
    }
    eng_vector_t world_axis = *axis;
    if (ref >= 0) {
        eng_vector_rotate(&world_axis, &eng_entity_at(engine, ref)->world, axis);
    }
    eng_matrix_t rotation, world;
    eng_matrix_from_rotation(&rotation, &world_axis, angle);
    const eng_matrix_t *current = &eng_entity_at(engine, index)->world;
    eng_vector_t position = eng_matrix_row(current, 3);
    eng_matrix_multiply(&world, &rotation, current);
    eng_matrix_set_row(&world, 3, &position);
    eng_entity_set_world_matrix(engine, index, &world, keep_children);
}

/* Quaternion accessors retain the world translation and optionally local scale. */
bool eng_entity_quaternion(nmo_engine_t *engine, int32_t index, nmo_quaternion_t *out, int32_t ref)
{
    eng_matrix_t matrix = eng_entity_at(engine,index)->world;
    if (ref >= 0) {
        eng_matrix_t inverse = eng_entity_inverse(engine,ref);
        eng_matrix_multiply(&matrix,&inverse,&matrix);
    }
    return eng_quaternion_from_matrix(&matrix,out);
}

static void eng_entity_apply_quaternion(nmo_engine_t *engine, int32_t index, const eng_matrix_t *rotation,
    int32_t ref, bool keep_children, bool keep_scale)
{
    eng_matrix_t world;
    eng_vector_t scale = {0};
    if (keep_scale) scale = eng_entity_scale(engine,index,true);
    eng_vector_t position = eng_matrix_row(&eng_entity_at(engine,index)->world,3);
    if (ref >= 0) eng_matrix_multiply(&world,&eng_entity_at(engine,ref)->world,rotation);
    else world = *rotation;
    eng_matrix_set_row(&world,3,&position);
    eng_entity_set_world_matrix(engine,index,&world,keep_children);
    if (keep_scale) eng_entity_set_scale(engine,index,&scale,false,true);
}

bool eng_entity_set_quaternion(nmo_engine_t *engine, int32_t index, const nmo_quaternion_t *quaternion,
    int32_t ref, bool keep_children, bool keep_scale)
{
    eng_matrix_t rotation;
    if (!eng_matrix_from_quaternion(&rotation,quaternion)) return false;
    eng_entity_apply_quaternion(engine,index,&rotation,ref,keep_children,keep_scale);
    return true;
}

void eng_entity_set_quaternion_unchecked(nmo_engine_t *engine, int32_t index,
    const nmo_quaternion_t *quaternion, int32_t ref, bool keep_children, bool keep_scale)
{
    eng_matrix_t rotation;
    eng_matrix_from_quaternion_unchecked(&rotation,quaternion);
    eng_entity_apply_quaternion(engine,index,&rotation,ref,keep_children,keep_scale);
}

/* GetScale: the length of each axis of the local or world matrix. */
eng_vector_t eng_entity_scale(nmo_engine_t *engine, int32_t index, bool local)
{
    const eng_entity_t *entity = eng_entity_at(engine, index);
    const eng_matrix_t *m = local ? &entity->local : &entity->world;
    eng_vector_t scale;
    eng_vector_t axes[3] = {eng_matrix_row(m, 0), eng_matrix_row(m, 1), eng_matrix_row(m, 2)};
    scale.x = nmo_vector_magnitude(&axes[0]);
    scale.y = nmo_vector_magnitude(&axes[1]);
    scale.z = nmo_vector_magnitude(&axes[2]);
    return scale;
}

static float eng_nonzero(float value)
{
    return value == 0.0f ? 0.000001f : value;
}

/* SetScale: each axis of the local or world matrix to that length (0 is 1e-6). */
void eng_entity_set_scale(nmo_engine_t *engine, int32_t index, const eng_vector_t *scale,
                          bool keep_children, bool local)
{
    const float requested[3] = {eng_nonzero(scale->x), eng_nonzero(scale->y),
                                eng_nonzero(scale->z)};
    eng_entity_t *entity = eng_entity_at(engine, index);
    eng_matrix_t *m = local ? &entity->local : &entity->world;
    for (int axis = 0; axis < 3; axis++) {
        const double x = m->m[axis][0], y = m->m[axis][1], z = m->m[axis][2];
        const double length = sqrt(x * x + y * y + z * z);
        if (length > 0.0) {
            const double factor = requested[axis] / length;
            for (int c = 0; c < 3; c++) {
                m->m[axis][c] = (float)(m->m[axis][c] * factor);
            }
        }
    }
    if (local) {
        eng_entity_local_changed(engine, index, keep_children);
    } else {
        eng_entity_world_changed(engine, index, keep_children);
    }
}

/* AddScale: the local or world matrix scaled along its axes (0 is 1e-6). */
void eng_entity_add_scale(nmo_engine_t *engine, int32_t index, const eng_vector_t *scale,
                          bool keep_children, bool local)
{
    eng_matrix_t scaling, result;
    eng_matrix_identity(&scaling);
    scaling.m[0][0] = eng_nonzero(scale->x);
    scaling.m[1][1] = eng_nonzero(scale->y);
    scaling.m[2][2] = eng_nonzero(scale->z);
    const eng_entity_t *entity = eng_entity_at(engine, index);
    eng_matrix_multiply(&result, local ? &entity->local : &entity->world, &scaling);
    if (local) {
        eng_entity_set_local_matrix(engine, index, &result, keep_children);
    } else {
        eng_entity_set_world_matrix(engine, index, &result, keep_children);
    }
}

/*
 * SetOrientation: the world axes (of Ref's space given one; Right is Up x
 * Dir when not given), each keeping the length it had (0 components are 1e-6).
 */
void eng_entity_set_orientation(nmo_engine_t *engine, int32_t index, const eng_vector_t *dir,
                                const eng_vector_t *up, const eng_vector_t *right, int32_t ref,
                                bool keep_children)
{
    eng_vector_t scale = eng_entity_scale(engine, index, false);
    scale.x = eng_nonzero(scale.x);
    scale.y = eng_nonzero(scale.y);
    scale.z = eng_nonzero(scale.z);
    eng_vector_t axes[3]; /* right, up, dir */
    if (ref >= 0) {
        const eng_matrix_t *world = &eng_entity_at(engine, ref)->world;
        eng_vector_rotate(&axes[2], world, dir);
        eng_vector_rotate(&axes[1], world, up);
        if (right != NULL) {
            eng_vector_rotate(&axes[0], world, right);
        } else {
            axes[0] = eng_vector_cross(&axes[1], &axes[2]);
        }
    } else {
        axes[2] = *dir;
        axes[1] = *up;
        axes[0] = right != NULL ? *right : eng_vector_cross(up, dir);
    }
    const float lengths[3] = {scale.x, scale.y, scale.z};
    eng_entity_t *entity = eng_entity_at(engine, index);
    for (int a = 0; a < 3; a++) {
        eng_vector_t axis = {eng_nonzero(axes[a].x), eng_nonzero(axes[a].y), eng_nonzero(axes[a].z)};
        const float inverse = (float)(1.0 / (double)nmo_vector_magnitude(&axis));
        axis.x = axis.x * inverse * lengths[a];
        axis.y = axis.y * inverse * lengths[a];
        axis.z = axis.z * inverse * lengths[a];
        eng_matrix_set_row(&entity->world, a, &axis);
    }
    eng_entity_world_changed(engine, index, keep_children);
}

/* GetOrientation: the unit axes in world space, or in Ref's. */
void eng_entity_orientation(nmo_engine_t *engine, int32_t index, eng_vector_t *dir,
                            eng_vector_t *up, eng_vector_t *right, int32_t ref)
{
    eng_matrix_t m = eng_entity_at(engine, index)->world;
    if (ref >= 0) {
        eng_matrix_t inverse = eng_entity_inverse(engine, ref);
        eng_matrix_multiply(&m, &inverse, &m);
    }
    eng_vector_t *axes[3] = {right, up, dir};
    for (int a = 0; a < 3; a++) {
        if (axes[a] != NULL) {
            *axes[a] = eng_matrix_row(&m, a);
            eng_vector_normalize(axes[a]);
        }
    }
}

/*
 * LookAt (CK3dEntity::LookAt): the Z axis toward a point (of Ref's space),
 * the world's Y axis up, nothing when the point is where the entity is.
 */
void eng_entity_look_at(nmo_engine_t *engine, int32_t index, const eng_vector_t *position,
                        int32_t ref, bool keep_children)
{
    const eng_matrix_t *world = &eng_entity_at(engine, index)->world;
    eng_vector_t here = eng_matrix_row(world, 3), target = *position;
    if (ref >= 0) {
        eng_entity_transform(engine, ref, &target, position, -1);
    }
    eng_vector_t dir = {target.x - here.x, target.y - here.y, target.z - here.z};
    const float length = nmo_vector_magnitude(&dir);
    if (length < ENG_EPSILON) {
        return;
    }
    eng_vector_t current_dir = eng_matrix_row(world, 2);
    eng_vector_t cross = eng_vector_cross(&dir, &current_dir);
    if (eng_vector_dot(&cross, &cross) == 0.0f) {
        return;
    }
    dir.x *= 1.0f / length;
    dir.y *= 1.0f / length;
    dir.z *= 1.0f / length;
    const eng_vector_t axis_y = {0.0f, 1.0f, 0.0f};
    eng_vector_t right = eng_vector_cross(&axis_y, &dir);
    eng_vector_t up = eng_vector_cross(&dir, &right);
    if (fabsf(up.y) == 0.0f) {
        return;
    }
    eng_vector_t old_up = eng_matrix_row(world, 1);
    if (eng_vector_dot(&up, &old_up) < 0.0f) {
        right.x = -right.x, right.y = -right.y, right.z = -right.z;
        up.x = -up.x, up.y = -up.y, up.z = -up.z;
    }
    eng_entity_set_orientation(engine, index, &dir, &up, &right, -1, keep_children);
}

/* The entity's current mesh (its ID into *out_mesh when asked), with its runtime geometry when
   requested. */
const nmo_mesh_state_t *eng_entity_mesh(nmo_engine_t *engine, int32_t index,
                                               nmo_object_id_t *out_mesh,
                                               nmo_mesh_state_t *runtime)
{
    const eng_entity_t *entity = eng_entity_const_at(engine, index);
    const nmo_3dentity_state_t *state = entity->hidden ? NULL : entity->state_ptr;
    nmo_object_id_t mesh_id = state != NULL ? nmo_ref_runtime_id(&state->current_mesh) : 0u;
    if (out_mesh != NULL) {
        *out_mesh = mesh_id;
    }
    const nmo_mesh_state_t *file = mesh_id != 0 ? nmo_world_get(engine->world, mesh_id, NMO_CID_MESH) : NULL;
    if (file == NULL || runtime == NULL) return file;
    *runtime = *file; /* the world's, as blocks moved it */
    return runtime;
}

/* CK3dEntity::GetCurrentMesh() != NULL */
bool eng_entity_has_mesh(nmo_engine_t *engine, int32_t index)
{
    return eng_entity_mesh(engine, index, NULL, NULL) != NULL;
}

/*
 * GetBaryCenter: the barycenter of the current mesh (the mean of its
 * vertices) in world space; the position for an entity without
 * a mesh, and false then.
 */
bool eng_entity_bary_center(nmo_engine_t *engine, int32_t index, eng_vector_t *out)
{
    nmo_mesh_state_t runtime;
    const nmo_mesh_state_t *mesh_state = eng_entity_mesh(engine, index, NULL, &runtime);
    if (mesh_state == NULL) {
        *out = eng_matrix_row(&eng_entity_at(engine, index)->world, 3);
        return false;
    }
    eng_vector_t local = {mesh_state->bary_center.x, mesh_state->bary_center.y,
                          mesh_state->bary_center.z};
    eng_entity_transform(engine, index, out, &local, -1);
    return true;
}

/* GetRadius: scaled mesh radius, or half the largest world-box extent. */
float eng_entity_radius(nmo_engine_t *engine, int32_t index)
{
    nmo_mesh_state_t runtime;
    const nmo_mesh_state_t *mesh = eng_entity_mesh(engine, index, NULL, &runtime);
    if (mesh == NULL) {
        eng_vector_t min, max;
        if (!eng_entity_world_box(engine,index,&min,&max)) return 0;
        float extent = max.x-min.x;
        if (max.y-min.y > extent) extent = max.y-min.y;
        if (max.z-min.z > extent) extent = max.z-min.z;
        return extent*.5f;
    }
    const eng_matrix_t *world = &eng_entity_at(engine, index)->world;
    float scale[3];
    for (int row = 0; row < 3; row++) {
        eng_vector_t axis = eng_matrix_row(world, row);
        scale[row] = nmo_vector_magnitude(&axis) * mesh->radius;
    }
    float yz = scale[1] < scale[2] ? scale[2] : scale[1];
    return scale[0] < yz ? yz : scale[0];
}

/*
 * The local box (GetBoundingBox(TRUE)): the box set (SetBoundingBox), else the
 * sprite's own box or the current mesh's vertices' extent; all zero, and false,
 * without any.
 *
 * The world box (UpdateBox): the mesh's local box (its vertices' extent)
 * through the world matrix as VxBbox::TransformFrom has it; false without a
 * geometry.
 */
bool eng_entity_local_box(nmo_engine_t *engine, int32_t index, eng_vector_t *min,
                          eng_vector_t *max)
{
    const eng_entity_t *entity = eng_entity_const_at(engine, index);
    if (entity->user_box) {
        *min = entity->user_min;
        *max = entity->user_max;
        return true;
    }
    const nmo_class_id_t cls = entity->class_id;
    if (engine->object_kind_has_local_box &&
        (cls == 0u || cls >= 64u || (engine->object_kind_local_box_classes & (1ull << cls)) != 0ull)) {
        if (eng_object_kinds_local_box(engine, entity->id, min, max)) return true; /* a 3D sprite's */
    }
    const nmo_3dentity_state_t *state = entity->hidden ? NULL : entity->state_ptr;
    const nmo_object_id_t mesh_id = state != NULL ? nmo_ref_runtime_id(&state->current_mesh) : 0u;
    const nmo_mesh_state_t *mesh =
        mesh_id != 0u ? (const nmo_mesh_state_t *)nmo_world_get(engine->world, mesh_id, NMO_CID_MESH) : NULL;
    if (mesh == NULL) {
        *min = (eng_vector_t){0.0f, 0.0f, 0.0f};
        *max = (eng_vector_t){0.0f, 0.0f, 0.0f};
        return false;
    }
    if (mesh->vertex_count == 0u || mesh->vertices == NULL) {
        *min = (eng_vector_t){0.0f, 0.0f, 0.0f};
        *max = (eng_vector_t){0.0f, 0.0f, 0.0f};
        return true;
    }
    const bool dirty = engine->mesh_box_dirty.count != 0u &&
                       eng_map_get(&engine->mesh_box_dirty, mesh_id) >= 0;
    const bool has_box =
        mesh->local_box_min.x != 0.0f || mesh->local_box_min.y != 0.0f || mesh->local_box_min.z != 0.0f ||
        mesh->local_box_max.x != 0.0f || mesh->local_box_max.y != 0.0f || mesh->local_box_max.z != 0.0f;
    if (!dirty && has_box) {
        *min = mesh->local_box_min;
        *max = mesh->local_box_max;
        return true;
    }
    float low[3] = {0.0f, 0.0f, 0.0f}, high[3] = {0.0f, 0.0f, 0.0f};
    for (uint32_t i = 0; i < mesh->vertex_count; i++) {
        const float p[3] = {mesh->vertices[i].position.x, mesh->vertices[i].position.y,
                            mesh->vertices[i].position.z};
        for (int k = 0; k < 3; k++) {
            if (i == 0 || low[k] > p[k]) {
                low[k] = p[k];
            }
            if (i == 0 || high[k] < p[k]) {
                high[k] = p[k];
            }
        }
    }
    *min = (eng_vector_t){low[0], low[1], low[2]};
    *max = (eng_vector_t){high[0], high[1], high[2]};
    return true;
}

/* VxBbox::TransformFrom: the box's centre through `m`, its half extents through |m| (an inverted
   box comes out the right way round) */
static inline void eng_box_transform(const eng_matrix_t *m, const eng_vector_t *min, const eng_vector_t *max,
                                     eng_vector_t *out_min, eng_vector_t *out_max)
{
    const float lx = min->x, ly = min->y, lz = min->z;
    const float hx = max->x, hy = max->y, hz = max->z;
    const double cx = (double)((lx + hx) * 0.5f);
    const double cy = (double)((ly + hy) * 0.5f);
    const double cz = (double)((lz + hz) * 0.5f);
    const float dx = hx - lx, dy = hy - ly, dz = hz - lz;
    const float c0 = (float)(cx * m->m[0][0] + cy * m->m[1][0] + cz * m->m[2][0] + m->m[3][0]);
    const float c1 = (float)(cx * m->m[0][1] + cy * m->m[1][1] + cz * m->m[2][1] + m->m[3][1]);
    const float c2 = (float)(cx * m->m[0][2] + cy * m->m[1][2] + cz * m->m[2][2] + m->m[3][2]);
    const float h0 = (fabsf(dx * m->m[0][0]) + fabsf(dy * m->m[1][0]) + fabsf(dz * m->m[2][0])) * 0.5f;
    const float h1 = (fabsf(dx * m->m[0][1]) + fabsf(dy * m->m[1][1]) + fabsf(dz * m->m[2][1])) * 0.5f;
    const float h2 = (fabsf(dx * m->m[0][2]) + fabsf(dy * m->m[1][2]) + fabsf(dz * m->m[2][2])) * 0.5f;
    *out_min = (eng_vector_t){c0 - h0, c1 - h1, c2 - h2};
    *out_max = (eng_vector_t){c0 + h0, c1 + h1, c2 + h2};
}

bool eng_entity_world_box(nmo_engine_t *engine, int32_t index, eng_vector_t *min,
                          eng_vector_t *max)
{
    eng_vector_t local_min, local_max;
    if (!eng_entity_local_box(engine, index, &local_min, &local_max)) {
        return false;
    }
    eng_box_transform(&eng_entity_at(engine, index)->world, &local_min, &local_max, min, max);
    return true;
}

void eng_entity_set_user_box(nmo_engine_t *engine, int32_t index, const eng_vector_t *min,
    const eng_vector_t *max, bool local)
{
    if (index < 0 || (size_t)index >= eng_entity_count(engine)) {
        return;
    }
    eng_entity_t *entity = eng_entity_at(engine, index);
    if (min == NULL) {
        entity->user_box = false;
        return;
    }
    if (local) {
        entity->user_min = *min;
        entity->user_max = *max;
    } else {
        /* Inversion leaves its destination unchanged on a singular matrix. */
        eng_matrix_t inverse = eng_entity_inverse(engine, index);
        eng_box_transform(&inverse, min, max, &entity->user_min, &entity->user_max);
    }
    entity->user_box = true;
}

bool eng_entity_hierarchical_box(nmo_engine_t *engine, int32_t root, eng_vector_t *min,
    eng_vector_t *max)
{
    if (root < 0 || (size_t)root >= eng_entity_count(engine)) return false;
    eng_entity_t *const *ptrs = NMO_ARRAY_DATA(eng_entity_t *, &engine->entity_ptrs);
    if (ptrs[root]->destroyed) return false;
    bool valid = false;
    for (int32_t index = root; ; ) {
        eng_vector_t low, high;
        if (eng_entity_world_box(engine, index, &low, &high)) {
            if (!valid) { *min = low; *max = high; valid = true; }
            else {
                *min = (eng_vector_t){fminf(min->x, low.x), fminf(min->y, low.y), fminf(min->z, low.z)};
                *max = (eng_vector_t){fmaxf(max->x, high.x), fmaxf(max->y, high.y), fmaxf(max->z, high.z)};
            }
        }
        const eng_entity_t *cur = ptrs[index];
        if (cur->first_child >= 0) index = cur->first_child;
        else {
            while (index != root && ptrs[index]->next_sibling < 0) index = ptrs[index]->parent;
            if (index == root) break;
            index = ptrs[index]->next_sibling;
        }
    }
    return valid;
}

/* The mark ComputeBoxVisibility's answer leaves (none for a part in view); whether any is in view */
static bool eng_frustum_mark(eng_entity_render_t *render, int visibility)
{
    if (visibility == 2) {
        render->frustum |= ENG_FRUSTUM_INSIDE;
    } else if (visibility == 0) {
        render->frustum |= ENG_FRUSTUM_OUTSIDE; /* SetAsOutsideFrustum leaves the inside bit */
    }
    return visibility != 0;
}

/* A normalized rectangle in the viewport's pixels */
static nmo_rect_t eng_viewport_rect(const nmo_rect_t *n, const int32_t viewport[4])
{
    const float x = (float)viewport[0], y = (float)viewport[1], w = (float)viewport[2], h = (float)viewport[3];
    return (nmo_rect_t){x + n->left * w, y + n->top * h, x + n->right * w, y + n->bottom * h};
}

bool eng_entity_in_view_frustum(nmo_engine_t *engine, int32_t index,
    const eng_matrix_t *view_projection, const int32_t viewport[4], bool update)
{
    if (index < 0 || (size_t)index >= eng_entity_count(engine) || eng_entity_const_at(engine, index)->destroyed) {
        return false;
    }
    const eng_entity_t *entity = eng_entity_const_at(engine, index);
    eng_entity_render_t *render = eng_entity_render_at(engine, index);
    if (update) {
        render->render_extents = (nmo_rect_t){1e8f, 1e8f, -1e8f, -1e8f};
    }
    eng_matrix_t matrix;
    eng_matrix_multiply4(&matrix, view_projection, &entity->world);
    int visibility;
    nmo_rect_t screen = {0, 0, 0, 0};
    nmo_rect_t *extents = update ? &screen : NULL;
    nmo_mesh_state_t runtime;
    const nmo_mesh_state_t *mesh = eng_entity_mesh(engine, index, NULL, &runtime);
    eng_vector_t min, max;
    bool own_box = false;
    if (entity->user_box) {
        visibility = eng_box_visibility(&matrix, &entity->user_min, &entity->user_max, extents);
    } else if ((own_box = eng_object_kinds_local_box(engine, entity->id, &min, &max)) ||
               mesh != NULL) {
        if (mesh != NULL && mesh->vertex_count == 0 && !own_box) {
            return false;
        }
        eng_entity_local_box(engine, index, &min, &max);
        visibility = eng_box_visibility(&matrix, &min, &max, extents);
    } else {
        /* TransformVertices of the origin: off screen when it is out of any plane; its pixel the
           extents, whatever the flags */
        const double x = matrix.m[3][0], y = matrix.m[3][1], z = matrix.m[3][2], w = matrix.m[3][3];
        visibility = x < -w || x > w || y < -w || y > w || z < 0 || z > w ? 0 : 2;
        if (viewport != NULL) {
            const double d = fabs(w);
            const nmo_rect_t n = {(float)(x / d * .5 + .5), (float)(y / d * -.5 + .5), 0, 0};
            nmo_rect_t pixel = eng_viewport_rect(&n, viewport);
            render->render_extents = (nmo_rect_t){pixel.left, pixel.top, pixel.left + 1.0f,
                                                  pixel.top + 1.0f};
        }
        extents = NULL;
    }
    if (visibility != 0 && extents != NULL && viewport != NULL) {
        render->render_extents = eng_viewport_rect(&screen, viewport);
    }
    return eng_frustum_mark(render, visibility);
}

bool eng_entity_in_view_frustum_hierarchic(nmo_engine_t *engine, int32_t index,
    const eng_matrix_t *view_projection)
{
    if (index < 0 || (size_t)index >= eng_entity_count(engine) || eng_entity_const_at(engine, index)->destroyed) {
        return false;
    }
    eng_entity_render_t *render = eng_entity_render_at(engine, index);
    render->frustum = 0; /* SetAsPotentiallyVisible */
    eng_vector_t min, max;
    int visibility = eng_entity_hierarchical_box(engine, index, &min, &max)
                         ? eng_box_visibility(view_projection, &min, &max, NULL)
                         : 1;
    return eng_frustum_mark(render, visibility);
}

bool eng_entity_all_inside_frustum(const nmo_engine_t *engine, int32_t index)
{
    return index >= 0 && (size_t)index < eng_entity_count(engine) &&
           (eng_entity_render_const_at(engine, index)->frustum & ENG_FRUSTUM_INSIDE) != 0;
}

bool eng_entity_all_outside_frustum(const nmo_engine_t *engine, int32_t index)
{
    return index >= 0 && (size_t)index < eng_entity_count(engine) &&
           (eng_entity_render_const_at(engine, index)->frustum & ENG_FRUSTUM_OUTSIDE) != 0;
}


static bool eng_is_place(const nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_class_id_t class_id = nmo_world_class(engine->world, id);
    return class_id != 0 &&
           nmo_type_registry_is_class_derived_from(engine->types, (uint32_t)class_id, NMO_CID_PLACE);
}

/*
 * SetParent: false for itself, a descendant, or a place under a place;
 * the world matrix kept (the local one follows), or the local one.
 */
bool eng_entity_set_parent(nmo_engine_t *engine, int32_t index, int32_t parent,
                           bool keep_world_position)
{
    if (parent == index) {
        return false;
    }
    if (eng_entity_at(engine, index)->parent == parent) {
        return true;
    }
    if (parent >= 0 && eng_is_place(engine, eng_entity_at(engine, index)->id) &&
        eng_is_place(engine, eng_entity_at(engine, parent)->id)) {
        return false;
    }
    for (int32_t a = parent >= 0 ? eng_entity_at(engine, parent)->parent : -1; a >= 0;
         a = eng_entity_at(engine, a)->parent) {
        if (a == index) {
            return false;
        }
    }
    eng_entity_unlink(engine, index);
    if (parent >= 0) {
        eng_entity_link(engine, index, parent);
    }
    if (keep_world_position) {
        eng_entity_t *entity = eng_entity_at(engine, index);
        if (parent >= 0) {
            eng_matrix_t inverse = eng_entity_inverse(engine, parent);
            eng_matrix_multiply(&entity->local, &inverse, &entity->world);
        } else {
            entity->local = entity->world;
        }
    } else {
        eng_entity_local_changed(engine, index, false);
    }
    return true;
}

/* CKContext::DestroyObject of an entity: its children keep their place without it. */
void eng_entity_pre_delete(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_entities_sync(engine);
    int32_t index = eng_entity_index(engine, id);
    if (index < 0) {
        return;
    }
    while (eng_entity_at(engine, index)->first_child >= 0) {
        eng_entity_set_parent(engine, eng_entity_at(engine, index)->first_child, -1, true);
    }
    eng_entity_unlink(engine, index);
    eng_entity_at(engine, index)->destroyed = true;
}

/* ============================================================================
 * The host's view
 * ============================================================================ */

size_t nmo_engine_entity_count(const nmo_engine_t *engine)
{
    return engine != NULL ? eng_entity_count(engine) : 0;
}

nmo_object_id_t nmo_engine_entity_id(const nmo_engine_t *engine, size_t index)
{
    if (engine == NULL || index >= eng_entity_count(engine) || eng_entity_const_at(engine, (int32_t)index)->destroyed) {
        return 0;
    }
    return eng_entity_const_at(engine, (int32_t)index)->id;
}

typedef struct entity_match {
    const nmo_engine_t *engine;
    nmo_object_id_t first;
} entity_match_t;

static bool second_live_entity(void *user, nmo_object_id_t id)
{
    entity_match_t *match = user;
    if (eng_entity_index(match->engine, id) < 0) return false;
    if (match->first) return true;
    match->first = id;
    return false;
}

nmo_object_id_t nmo_engine_unique_entity_named(const nmo_engine_t *engine, const char *name)
{
    if (!engine || engine->ending) return 0;
    entity_match_t match = {engine, 0};
    return nmo_world_named(engine->world, name, 0, second_live_entity, &match) ? 0 : match.first;
}

bool nmo_engine_entity_handle(const nmo_engine_t *engine, nmo_object_id_t id,
                              nmo_engine_entity_handle_t *out)
{
    int32_t index = engine ? eng_entity_index(engine, id) : -1;
    if (index < 0 || !out)
        return false;
    *out = (nmo_engine_entity_handle_t){
        id,
        (size_t)eng_entity_const_at(engine, index)->instance,
    };
    return true;
}

nmo_object_id_t nmo_engine_entity_resolve(const nmo_engine_t *engine,
                                         nmo_engine_entity_handle_t handle)
{
    int32_t current = engine ? eng_entity_index(engine, handle.id) : -1;
    return current >= 0 && handle.instance != 0 &&
                   (size_t)eng_entity_const_at(engine, current)->instance == handle.instance
               ? handle.id
               : 0;
}

bool nmo_engine_entity_exists(const nmo_engine_t *engine, nmo_object_id_t entity_id)
{
    return engine != NULL && eng_entity_index(engine, entity_id) >= 0;
}

bool nmo_engine_entity_world_matrix(const nmo_engine_t *engine, nmo_object_id_t entity_id,
                                    float out_matrix[16])
{
    int32_t index = engine != NULL ? eng_entity_index(engine, entity_id) : -1;
    if (index < 0) {
        return false;
    }
    memcpy(out_matrix, eng_entity_const_at(engine, index)->world.m, 16 * sizeof(float));
    return true;
}

bool nmo_engine_entity_local_matrix(const nmo_engine_t *engine, nmo_object_id_t entity_id,
                                    float out_matrix[16])
{
    int32_t index = engine != NULL ? eng_entity_index(engine, entity_id) : -1;
    if (index < 0) {
        return false;
    }
    memcpy(out_matrix, eng_entity_const_at(engine, index)->local.m, 16 * sizeof(float));
    return true;
}

nmo_object_id_t nmo_engine_entity_parent(const nmo_engine_t *engine, nmo_object_id_t entity_id)
{
    int32_t index = engine != NULL ? eng_entity_index(engine, entity_id) : -1;
    int32_t parent = index >= 0 ? eng_entity_const_at(engine, index)->parent : -1;
    return parent >= 0 ? eng_entity_const_at(engine, parent)->id : 0;
}

nmo_object_id_t nmo_engine_entity_first_child(const nmo_engine_t *engine,
                                              nmo_object_id_t entity_id)
{
    int32_t index = engine != NULL ? eng_entity_index(engine, entity_id) : -1;
    int32_t child = index >= 0 ? eng_entity_const_at(engine, index)->first_child : -1;
    return child >= 0 ? eng_entity_const_at(engine, child)->id : 0;
}

nmo_object_id_t nmo_engine_entity_next_sibling(const nmo_engine_t *engine,
                                               nmo_object_id_t entity_id)
{
    int32_t index = engine != NULL ? eng_entity_index(engine, entity_id) : -1;
    int32_t sibling = index >= 0 ? eng_entity_const_at(engine, index)->next_sibling : -1;
    return sibling >= 0 ? eng_entity_const_at(engine, sibling)->id : 0;
}

nmo_status_t nmo_engine_set_entity_world_matrix(nmo_engine_t *engine, nmo_object_id_t entity_id,
                                                const float matrix[16], bool keep_children)
{
    int32_t index = engine != NULL ? eng_entity_index(engine, entity_id) : -1;
    if (index < 0 || matrix == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    eng_matrix_t m;
    memcpy(m.m, matrix, sizeof(m.m));
    eng_entity_set_world_matrix(engine, index, &m, keep_children);
    if (eng_engine_on_owner_thread(engine) && engine->host_world_write_observer.write != NULL) {
        eng_host_world_write_observer_t observer = engine->host_world_write_observer;
        eng_enter_callback_scope(engine);
        observer.write(observer.user, entity_id, &m);
        eng_leave_callback_scope(engine);
    }
    return NMO_OK;
}

const eng_manager_desc_t eng_entities_desc = {
    .name = "entities",
    .slot = ENG_MANAGER_SLOT_ENTITIES,
    .init = entities_init,
    .destroy = free_entities,
};
