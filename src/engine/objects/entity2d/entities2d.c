/**
 * @file entities2d.c
 * @brief 2D entities: their rects, parents and Z order, and how a frame draws
 *        each 2D tree (CK2dEntity).
 */

#include "../../engine_internal.h"
#include "entity2d.h"
#include "../material/material.h"
#include "../texture/texture.h"
#include "../../render/context/context.h"
#include "object/builtin/nmo_mesh_schemas.h"

#include "object/builtin/nmo_2dentity_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_statesave_ids.h"
#include "object/builtin/nmo_spritetext_schemas.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct eng_sprite_text_owned {
    nmo_object_id_t id;
    char *text;
} eng_sprite_text_owned_t;

typedef struct eng_entities2d {
    nmo_array_t /* eng_2d_extents_t */ extents;
    eng_map_t extents_map;
    /* The texts CKSpriteText::SetText gave sprite texts at run time, which their world states
       point at: the module owns them so that each new text frees the one before (the world's
       arena frees nothing before the world goes) */
    nmo_array_t /* eng_sprite_text_owned_t */ sprite_texts;
} eng_entities2d_t;

static inline eng_entities2d_t *entities2d_state(const nmo_engine_t *engine)
{
    return (eng_entities2d_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_ENTITIES2D);
}

/* ============================================================================
 * 2D entities
 * ============================================================================ */

/* The world's CK2dEntity (a 2D entity's own part of it), to read; NULL for none or a destroyed one */
const nmo_2dentity_state_t *eng_2d(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return id != 0 && !eng_destroyed(engine, id) ? nmo_world_get(engine->world, id, NMO_CID_2DENTITY) : NULL;
}

nmo_2dentity_state_t *eng_2d_mut(nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_2d(engine, id) != NULL ? nmo_world_get_mut(engine->world, id, NMO_CID_2DENTITY) : NULL;
}

nmo_object_id_t eng_2d_parent(const nmo_engine_t *engine, nmo_object_id_t id)
{
    const nmo_2dentity_state_t *state = eng_2d(engine, id);
    nmo_object_id_t parent = state != NULL ? nmo_world_ref(engine->world, id, &state->parent) : 0;
    return eng_2d(engine, parent) != NULL ? parent : 0;
}

nmo_object_id_t eng_2d_material(const nmo_engine_t *engine, nmo_object_id_t id)
{
    const nmo_2dentity_state_t *state = eng_2d(engine, id);
    nmo_object_id_t material = state != NULL ? nmo_world_ref(engine->world, id, &state->material) : 0;
    return material != 0 && !eng_destroyed(engine, material) ? material : 0;
}

/* `id`'s reference to `target` (none for 0) into *ref, and whether the file section holds one */
static bool store_ref(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t target, nmo_ref_t *ref,
                      bool *present)
{
    nmo_ref_t stored = nmo_ref_from_id(0);
    if (target != 0 && !nmo_world_ref_to(engine->world, id, target, &stored)) return false;
    *ref = stored;
    *present = target != 0;
    return true;
}

bool eng_2d_set_material(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t material)
{
    nmo_2dentity_state_t *state = eng_2d_mut(engine, id);
    return state != NULL && store_ref(engine, id, material, &state->material, &state->has_material);
}

nmo_rect_t eng_2d_homogeneous(const nmo_2dentity_state_t *state)
{
    return state->has_homogeneous_rect ? state->homogeneous_rect : state->rect;
}

bool eng_2d_set_source(nmo_engine_t *engine, nmo_object_id_t id, nmo_rect_t source)
{
    nmo_2dentity_state_t *state = eng_2d_mut(engine, id);
    if (state == NULL) return false;
    state->source_rect = source;
    state->has_source_rect = true;
    return true;
}

bool eng_2d_set_flags(nmo_engine_t *engine, nmo_object_id_t id, uint32_t flags)
{
    nmo_2dentity_state_t *state = eng_2d_mut(engine, id);
    if (state == NULL) return false;
    state->flags = flags;
    return true;
}

size_t eng_2d_children(const nmo_engine_t *engine, nmo_object_id_t parent, nmo_object_id_t **out)
{
    *out = NULL;
    nmo_object_id_t *ids = NULL;
    size_t count = nmo_world_collect(engine->world,
        &(nmo_world_query_desc_t){.class_id = NMO_CID_2DENTITY, .derived = true}, &ids);
    size_t kept = 0;
    for (size_t i = 0; i < count; i++) {
        if (eng_2d(engine, ids[i]) != NULL && eng_2d_parent(engine, ids[i]) == parent) ids[kept++] = ids[i];
    }
    if (kept == 0) {
        eng_storage_free(engine->host_allocator, ids);
        return 0;
    }
    *out = ids;
    return kept;
}

/* The extents the entity's last render left (RCK2dEntity's m_VtxPos and m_SrcRect), kept for
   the frame's readers; a CK run time member no file holds */
static eng_2d_extents_t *extents_slot(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_entities2d_t *entities = entities2d_state(engine);
    if (entities == NULL) return NULL;
    int32_t at = eng_map_get(&entities->extents_map, id);
    if (at >= 0) return &NMO_ARRAY_DATA(eng_2d_extents_t, &entities->extents)[at];
    eng_2d_extents_t *slot = NULL;
    if (!NMO_ARRAY_PUSH(&entities->extents, engine->world_allocator, slot)) return NULL;
    *slot = (eng_2d_extents_t){.id = id};
    if (!eng_map_put(&entities->extents_map, id, (int32_t)entities->extents.count - 1)) {
        entities->extents.count--;
        return NULL;
    }
    return slot;
}

nmo_rect_t eng_2d_extents(const nmo_engine_t *engine, nmo_object_id_t id)
{
    const eng_entities2d_t *entities = entities2d_state(engine);
    if (entities == NULL) return (nmo_rect_t){0};
    int32_t at = eng_map_get(&entities->extents_map, id);
    return at >= 0 ? NMO_ARRAY_DATA(eng_2d_extents_t, &entities->extents)[at].extents : (nmo_rect_t){0};
}

const char *eng_sprite_text_get(const nmo_engine_t *engine, nmo_object_id_t id)
{
    if (engine == NULL || id == 0) {
        return NULL;
    }
    const nmo_spritetext_state_t *state =
        (const nmo_spritetext_state_t *)nmo_world_get(engine->world, id, NMO_CID_SPRITETEXT);
    return state != NULL ? state->text_content : NULL;
}

bool eng_sprite_text_set(nmo_engine_t *engine, nmo_object_id_t id, const char *text)
{
    eng_entities2d_t *entities = entities2d_state(engine);
    const nmo_spritetext_state_t *state = id != 0 ? nmo_world_get(engine->world, id, NMO_CID_SPRITETEXT) : NULL;
    if (entities == NULL || state == NULL) {
        return false;
    }
    eng_sprite_text_owned_t *owned = NULL;
    for (size_t i = 0; i < entities->sprite_texts.count && owned == NULL; i++) {
        if (NMO_ARRAY_DATA(eng_sprite_text_owned_t, &entities->sprite_texts)[i].id == id) {
            owned = &NMO_ARRAY_DATA(eng_sprite_text_owned_t, &entities->sprite_texts)[i];
        }
    }
    if (owned == NULL) {
        if (!NMO_ARRAY_PUSH(&entities->sprite_texts, engine->world_allocator, owned)) {
            return false;
        }
        owned->id = id;
        owned->text = NULL;
    }
    char *copy = eng_storage_strdup(engine->world_allocator, text != NULL ? text : "");
    if (copy == NULL) {
        return false;
    }
    eng_storage_free(engine->world_allocator, owned->text);
    owned->text = copy;
    nmo_spritetext_state_t *written = nmo_world_get_mut(engine->world, id, NMO_CID_SPRITETEXT);
    if (written != NULL) {
        written->text_content = copy;
    }
    return true;
}

/* A destroyed 2D entity's children go to its parent (RCK2dEntity::PreDelete) */
static void entity_2d_pre_delete(nmo_engine_t *engine, nmo_object_id_t id)
{
    if (eng_2d(engine, id) == NULL) return;
    nmo_object_id_t parent = eng_2d_parent(engine, id);
    nmo_object_id_t *children = NULL;
    size_t count = eng_2d_children(engine, id, &children);
    for (size_t i = 0; i < count; i++) eng_2d_set_parent(engine, children[i], parent);
    eng_storage_free(engine->host_allocator, children);
}

/* RCK2dEntity::GetHomogeneousRelativeRect: the parent's rect, or the render context's */
static nmo_rect_t eng_2d_homogeneous_relative(nmo_engine_t *engine, nmo_object_id_t parent)
{
    const nmo_2dentity_state_t *state = eng_2d(engine, parent);
    if (state != NULL) {
        return state->rect;
    }
    const eng_render_size_t size = eng_render_frame_size(engine);
    nmo_rect_t rect = {0.0f, 0.0f, (float)size.width, (float)size.height};
    return rect;
}

/* One axis of a child's rect when its parent's goes from old to new (the STICK flags) */
static void eng_2d_stick(float child_lo, float child_hi, float old_lo, float old_hi, float new_lo,
                         float new_hi, bool stick_lo, bool stick_hi, float *lo, float *hi)
{
    float size = child_hi - child_lo;
    if (stick_lo) {
        *lo = child_lo - old_lo + new_lo;
        *hi = stick_hi ? new_hi - (old_hi - child_hi) : *lo + size;
    } else if (stick_hi) {
        *hi = new_hi - (old_hi - child_hi);
        *lo = *hi - size;
    } else {
        float parent = old_hi - old_lo;
        float ratio = parent != 0.0f ? ((child_lo + child_hi) * 0.5f - old_lo) / parent : 0.5f;
        float center = (new_hi - new_lo) * ratio + new_lo;
        *lo = center - size * 0.5f;
        *hi = *lo + size;
    }
}

/* RCK2dEntity::SetRect on a 2D entity of the world (its state writable) */
static void eng_2d_set_rect_at(nmo_engine_t *engine, nmo_object_id_t id, nmo_rect_t rect, bool keep_children)
{
    nmo_object_id_t parent = eng_2d_parent(engine, id);
    nmo_rect_t relative = eng_2d_homogeneous_relative(engine, parent);
    nmo_2dentity_state_t *entity = eng_2d_mut(engine, id);
    if (entity == NULL) return;
    nmo_rect_t old = entity->rect;
    if (entity->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) {
        float inv_w = 1.0f / (relative.right - relative.left);
        float inv_h = 1.0f / (relative.bottom - relative.top);
        nmo_rect_t h;
        h.left = (rect.left - relative.left) * inv_w;
        h.top = (rect.top - relative.top) * inv_h;
        h.right = h.left + (rect.right - rect.left) * inv_w;
        h.bottom = h.top + (rect.bottom - rect.top) * inv_h;
        entity->homogeneous_rect = h;
        entity->has_homogeneous_rect = true;
    }
    entity->rect = rect;
    if (keep_children) {
        return;
    }
    nmo_object_id_t *children = NULL;
    size_t count = eng_2d_children(engine, id, &children);
    for (size_t i = 0; i < count; i++) {
        const nmo_2dentity_state_t *child = eng_2d(engine, children[i]);
        nmo_rect_t next;
        if (child->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) {
            const nmo_rect_t ch = eng_2d_homogeneous(child);
            float w = rect.right - rect.left, h = rect.bottom - rect.top;
            next.left = rect.left + ch.left * w;
            next.top = rect.top + ch.top * h;
            next.right = rect.left + ch.right * w;
            next.bottom = rect.top + ch.bottom * h;
        } else {
            eng_2d_stick(child->rect.left, child->rect.right, old.left, old.right, rect.left,
                         rect.right, (child->flags & CK_2DENTITY_STICKLEFT) != 0,
                         (child->flags & CK_2DENTITY_STICKRIGHT) != 0, &next.left, &next.right);
            eng_2d_stick(child->rect.top, child->rect.bottom, old.top, old.bottom, rect.top,
                         rect.bottom, (child->flags & CK_2DENTITY_STICKTOP) != 0,
                         (child->flags & CK_2DENTITY_STICKBOTTOM) != 0, &next.top, &next.bottom);
        }
        eng_2d_set_rect_at(engine, children[i], next, false);
    }
    eng_storage_free(engine->host_allocator, children);
}

bool eng_2d_set_rect(nmo_engine_t *engine, nmo_object_id_t id, nmo_rect_t rect, bool keep_children)
{
    if (eng_2d(engine, id) == NULL) {
        return false;
    }
    eng_2d_set_rect_at(engine, id, rect, keep_children);
    return true;
}

/* RCK2dEntity::SetHomogeneousRect, through SetRect */
static void eng_2d_set_homogeneous_at(nmo_engine_t *engine, nmo_object_id_t id, nmo_rect_t h, bool keep_children)
{
    nmo_rect_t relative = eng_2d_homogeneous_relative(engine, eng_2d_parent(engine, id));
    nmo_2dentity_state_t *entity = eng_2d_mut(engine, id);
    if (entity == NULL) return;
    entity->homogeneous_rect = h;
    entity->has_homogeneous_rect = true;
    float w = relative.right - relative.left, ht = relative.bottom - relative.top;
    nmo_rect_t rect = {relative.left + h.left * w, relative.top + h.top * ht,
                       relative.left + h.right * w, relative.top + h.bottom * ht};
    eng_2d_set_rect_at(engine, id, rect, keep_children);
}

bool eng_2d_set_homogeneous_rect(nmo_engine_t *engine, nmo_object_id_t id, nmo_rect_t rect, bool keep_children)
{
    if (eng_2d(engine, id) == NULL) {
        return false;
    }
    eng_2d_set_homogeneous_at(engine, id, rect, keep_children);
    return true;
}

bool eng_2d_set_position(nmo_engine_t *engine, nmo_object_id_t id, float x, float y, bool homogeneous,
                         bool keep_children, nmo_object_id_t ref)
{
    const nmo_2dentity_state_t *entity = eng_2d(engine, id);
    if (entity == NULL) {
        return false;
    }
    if (homogeneous) {
        if (entity->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) {
            nmo_rect_t h = eng_2d_homogeneous(entity);
            h.right += x - h.left;
            h.bottom += y - h.top;
            h.left = x;
            h.top = y;
            eng_2d_set_homogeneous_at(engine, id, h, keep_children);
        }
        return true;
    }
    if (entity->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) {
        eng_2d_set_flags(engine, id, entity->flags | CK_2DENTITY_UPDATEHOMOGENEOUSCOORD);
    }
    const nmo_2dentity_state_t *reference = ref != 0 ? eng_2d(engine, ref) : NULL;
    if (reference != NULL) {
        x += reference->rect.left;
        y += reference->rect.top;
    }
    nmo_rect_t rect = eng_2d(engine, id)->rect;
    rect.right += x - rect.left;
    rect.bottom += y - rect.top;
    rect.left = x;
    rect.top = y;
    eng_2d_set_rect_at(engine, id, rect, keep_children);
    return true;
}

bool eng_2d_set_size(nmo_engine_t *engine, nmo_object_id_t id, float width, float height, bool homogeneous,
                     bool keep_children)
{
    const nmo_2dentity_state_t *entity = eng_2d(engine, id);
    if (entity == NULL) {
        return false;
    }
    if (homogeneous) {
        if (entity->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) {
            nmo_rect_t h = eng_2d_homogeneous(entity);
            h.right = h.left + width;
            h.bottom = h.top + height;
            eng_2d_set_homogeneous_at(engine, id, h, keep_children);
        }
        return true;
    }
    if (entity->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) {
        eng_2d_set_flags(engine, id, entity->flags | CK_2DENTITY_UPDATEHOMOGENEOUSCOORD);
    }
    nmo_rect_t rect = eng_2d(engine, id)->rect;
    rect.right = rect.left + width;
    rect.bottom = rect.top + height;
    eng_2d_set_rect_at(engine, id, rect, keep_children);
    return true;
}

/* RCK2dEntity::HierarchySetBackground: the entity and every child under it */
static void eng_2d_hierarchy_background(nmo_engine_t *engine, nmo_object_id_t id, bool back, int depth)
{
    const nmo_2dentity_state_t *entity = eng_2d(engine, id);
    if (entity == NULL) return;
    eng_2d_set_flags(engine, id, back ? entity->flags | CK_2DENTITY_BACKGROUND
                                      : entity->flags & ~(uint32_t)CK_2DENTITY_BACKGROUND);
    if (depth >= 1024) return;
    nmo_object_id_t *children = NULL;
    size_t count = eng_2d_children(engine, id, &children);
    for (size_t i = 0; i < count; i++) eng_2d_hierarchy_background(engine, children[i], back, depth + 1);
    eng_storage_free(engine->host_allocator, children);
}

bool eng_2d_set_background(nmo_engine_t *engine, nmo_object_id_t id, bool back)
{
    const nmo_2dentity_state_t *entity = eng_2d(engine, id);
    if (entity == NULL) {
        return false;
    }
    if (eng_2d_parent(engine, id) == 0 && ((entity->flags & CK_2DENTITY_BACKGROUND) != 0) != back) {
        eng_2d_hierarchy_background(engine, id, back, 0);
    }
    return true;
}

bool eng_2d_set_parent(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t parent)
{
    if (eng_2d(engine, id) == NULL) {
        return false;
    }
    const nmo_2dentity_state_t *parent_state = eng_2d(engine, parent);
    /* No cycle: the entity is none of the new parent's ancestors */
    nmo_object_id_t ancestor = parent_state != NULL ? parent : 0;
    for (int depth = 0; ancestor != 0 && depth < 1024; depth++) {
        if (ancestor == id) {
            return false;
        }
        ancestor = eng_2d_parent(engine, ancestor);
    }
    if (parent_state == NULL) {
        /* a child of the background or foreground root, as it is */
        nmo_2dentity_state_t *entity = eng_2d_mut(engine, id);
        return store_ref(engine, id, 0, &entity->parent, &entity->has_parent);
    }
    bool background = (parent_state->flags & CK_2DENTITY_BACKGROUND) != 0;
    nmo_2dentity_state_t *entity = eng_2d_mut(engine, id);
    if (entity == NULL || !store_ref(engine, id, parent, &entity->parent, &entity->has_parent)) return false;
    if (background) {
        entity->flags |= CK_2DENTITY_BACKGROUND;
    } else {
        entity->flags &= ~(uint32_t)CK_2DENTITY_BACKGROUND;
    }
    return true;
}

/* One 2D entity of a render: what the traversal reads, collected once */
typedef struct render_node {
    nmo_object_id_t id, parent;
    int32_t z_order;
    uint32_t flags;
} render_node_t;

typedef struct render_nodes {
    render_node_t *data;
    size_t count;
} render_nodes_t;

/* Every live 2D entity, with its parent, Z order and flags; false out of memory */
static bool collect_nodes(const nmo_engine_t *engine, render_nodes_t *out)
{
    out->data = NULL;
    out->count = 0;
    nmo_object_id_t *ids = NULL;
    size_t count = nmo_world_collect(engine->world,
        &(nmo_world_query_desc_t){.class_id = NMO_CID_2DENTITY, .derived = true}, &ids);
    if (count == 0) {
        eng_storage_free(engine->host_allocator, ids);
        return true;
    }
    out->data = count <= SIZE_MAX / sizeof(*out->data)
        ? eng_storage_alloc(engine->host_allocator, count * sizeof(*out->data))
        : NULL;
    if (out->data == NULL) {
        eng_storage_free(engine->host_allocator, ids);
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        const nmo_2dentity_state_t *state = eng_2d(engine, ids[i]);
        if (state == NULL) continue;
        out->data[out->count++] = (render_node_t){ids[i], eng_2d_parent(engine, ids[i]), state->z_order,
                                                  state->flags};
    }
    eng_storage_free(engine->host_allocator, ids);
    return true;
}

static int node_compare(const render_node_t *a, const render_node_t *b)
{
    if (a->z_order != b->z_order) {
        return a->z_order < b->z_order ? -1 : 1;
    }
    return a->id < b->id ? -1 : a->id > b->id;
}

/* The children of a 2D entity (or of a root, for 0), by Z order, as indices into the nodes, in a
   list the caller frees */
static size_t *node_children(nmo_allocator_t *storage, const render_nodes_t *nodes,
                             nmo_object_id_t parent, bool background, size_t *out_count)
{
    *out_count = 0;
    size_t *children = nodes->count > 0 && nodes->count <= SIZE_MAX / sizeof(*children)
        ? eng_storage_alloc(storage, nodes->count * sizeof(*children))
        : NULL;
    for (size_t i = 0; children != NULL && i < nodes->count; i++) {
        const render_node_t *node = &nodes->data[i];
        if (node->parent != parent ||
            (parent == 0 && ((node->flags & CK_2DENTITY_BACKGROUND) != 0) != background)) {
            continue;
        }
        children[(*out_count)++] = i;
    }
    /* insertion sort: stable, and the lists are short */
    for (size_t i = 1; i < *out_count; i++) {
        size_t item = children[i];
        size_t j = i;
        while (j > 0 && node_compare(&nodes->data[children[j - 1]], &nodes->data[item]) > 0) {
            children[j] = children[j - 1];
            j--;
        }
        children[j] = item;
    }
    return children;
}

/* RCK2dEntity::UpdateExtents with the viewport the whole render context; false when clipped away */
static bool eng_2d_update_extents(nmo_engine_t *engine, nmo_object_id_t id, float width,
                                  float height, const int32_t *sprite_size)
{
    eng_2d_extents_t *slot = extents_slot(engine, id);
    if (slot == NULL) return false;
    slot->extents = slot->source_extents = (nmo_rect_t){0};
    const nmo_2dentity_state_t *entity = eng_2d(engine, id);
    nmo_object_id_t parent = eng_2d_parent(engine, id);
    nmo_rect_t src = entity->source_rect;
    if (!(entity->flags & CK_2DENTITY_USESRCRECT)) {
        /* a sprite's whole bitmap in pixels, another entity's in [0, 1] */
        src.left = src.top = 0.0f;
        src.right = sprite_size != NULL ? (float)sprite_size[0] : 1.0f;
        src.bottom = sprite_size != NULL ? (float)sprite_size[1] : 1.0f;
    }
    nmo_rect_t clip = {0.0f, 0.0f, width, height};
    if ((entity->flags & CK_2DENTITY_CLIPTOPARENT) && parent != 0) {
        const nmo_rect_t parent_extents = eng_2d_extents(engine, parent);
        clip.left = fmaxf(clip.left, parent_extents.left);
        clip.top = fmaxf(clip.top, parent_extents.top);
        clip.right = fminf(clip.right, parent_extents.right);
        clip.bottom = fminf(clip.bottom, parent_extents.bottom);
    }
    float src_width = src.right - src.left;
    float src_height = src.bottom - src.top;
    nmo_rect_t rect = entity->rect;
    if (entity->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) {
        const nmo_2dentity_state_t *parent_state = eng_2d(engine, parent);
        nmo_rect_t relative = parent_state != NULL ? parent_state->rect : (nmo_rect_t){0.0f, 0.0f, width, height};
        const nmo_rect_t h = eng_2d_homogeneous(entity);
        float rw = relative.right - relative.left;
        float rh = relative.bottom - relative.top;
        rect.left = relative.left + h.left * rw;
        rect.right = relative.left + h.right * rw;
        rect.top = relative.top + h.top * rh;
        rect.bottom = relative.top + h.bottom * rh;
        if (memcmp(&rect, &entity->rect, sizeof(rect)) != 0) {
            nmo_2dentity_state_t *written = eng_2d_mut(engine, id);
            if (written != NULL) written->rect = rect;
        }
    }
    float rect_width = rect.right - rect.left;
    float rect_height = rect.bottom - rect.top;
    if (rect.right < rect.left) {
        rect.right = rect.left;
    }
    if (rect.bottom < rect.top) {
        rect.bottom = rect.top;
    }
    float inv_width = rect_width > 0.0f ? 1.0f / rect_width : 0.0f;
    float inv_height = rect_height > 0.0f ? 1.0f / rect_height : 0.0f;
    if (rect.right < clip.left || rect.left > clip.right || rect.bottom < clip.top ||
        rect.top > clip.bottom) {
        return false;
    }
    float src_left = src.left;
    float src_top = src.top;
    if (rect.left < clip.left) {
        src_left += (clip.left - rect.left) * src_width * inv_width;
        rect.left = clip.left;
    }
    if (rect.top < clip.top) {
        src_top += (clip.top - rect.top) * src_height * inv_height;
        rect.top = clip.top;
    }
    if (rect.right > clip.right) {
        src.right = src.left + (rect_width - (rect.right - clip.right)) * src_width * inv_width;
        rect.right = clip.right;
    }
    if (rect.bottom > clip.bottom) {
        src.bottom = src.top + (rect_height - (rect.bottom - clip.bottom)) * src_height * inv_height;
        rect.bottom = clip.bottom;
    }
    slot = extents_slot(engine, id);
    if (slot == NULL) return false;
    slot->extents = rect;
    slot->source_extents = (nmo_rect_t){src_left, src_top, src.right, src.bottom};
    return true;
}

/* RCK2dEntity::Render: itself if shown and in the scene, then its children */
static void eng_render_2d(nmo_engine_t *engine, const render_nodes_t *nodes, size_t index, float width,
                          float height)
{
    nmo_object_id_t id = nodes->data[index].id;
    if (eng_2d(engine, id) == NULL) {
        return; /* destroyed by a render callback */
    }
    int32_t flags = eng_object_flags(engine, id);
    if (flags & OBJECT_HIERARCHICAL_HIDE) {
        return;
    }
    bool visible = (flags & OBJECT_VISIBLE) != 0 && eng_in_scene(engine, id);
    size_t child_count = 0;
    size_t *children = node_children(engine->host_allocator, nodes, id, false, &child_count);
    if (!visible && child_count == 0) {
        eng_storage_free(engine->host_allocator, children);
        return;
    }
    /* A CKSprite draws its own bitmap (RCKSprite::Draw), its material unused */
    eng_texture_t *sprite = eng_object_class(engine, id) == NMO_CID_SPRITE ? eng_texture(engine, id) : NULL;
    int32_t sprite_size[2] = {0, 0};
    bool has_bitmap = sprite != NULL && eng_bitmap_size(engine, sprite, &sprite_size[0], &sprite_size[1]);
    bool clipped = !eng_2d_update_extents(engine, id, width, height, sprite != NULL ? sprite_size : NULL);
    const nmo_2dentity_state_t *entity = eng_2d(engine, id);
    const nmo_rect_t extents = eng_2d_extents(engine, id);
    const eng_entities2d_t *entities = entities2d_state(engine);
    int32_t at = entities != NULL ? eng_map_get(&entities->extents_map, id) : -1;
    const nmo_rect_t source = at >= 0 ? NMO_ARRAY_DATA(eng_2d_extents_t, &entities->extents)[at].source_extents : (nmo_rect_t){0};
    nmo_object_id_t material = eng_2d_material(engine, id);
    nmo_engine_draw_t *draw = NULL;
    if (sprite != NULL) {
        if (!clipped && visible && has_bitmap && eng_push_draw(engine, &draw)) {
            draw->kind = NMO_ENGINE_DRAW_QUAD;
            draw->object = id;
            draw->rect[0] = floorf(extents.left + 0.5f);
            draw->rect[1] = floorf(extents.top + 0.5f);
            draw->rect[2] = floorf(extents.right + 0.5f);
            draw->rect[3] = floorf(extents.bottom + 0.5f);
            /* the source rect is in bitmap pixels */
            draw->uv[0] = source.left / (float)sprite_size[0];
            draw->uv[1] = source.top / (float)sprite_size[1];
            draw->uv[2] = source.right / (float)sprite_size[0];
            draw->uv[3] = source.bottom / (float)sprite_size[1];
            draw->texture = id;
            draw->color = draw->color2 = 0xFFFFFFFFu;
            draw->nearest = true;
            draw->background = (entity->flags & CK_2DENTITY_BACKGROUND) != 0;
            /* transparent: blended and alpha tested; opaque otherwise */
            draw->blend = true;
            const bool keyed = eng_texture_transparent(engine, id);
            draw->source_blend = keyed ? VXBLEND_SRCALPHA : VXBLEND_ONE;
            draw->dest_blend = keyed ? VXBLEND_INVSRCALPHA : VXBLEND_ZERO;
            draw->alpha_test = keyed;
        }
    } else if (!clipped && visible && material != 0 && eng_push_draw(engine, &draw)) {
        const nmo_material_state_t *shade = eng_material(engine, material);
        draw->kind = NMO_ENGINE_DRAW_QUAD;
        draw->object = id;
        draw->rect[0] = floorf(extents.left + 0.5f);
        draw->rect[1] = floorf(extents.top + 0.5f);
        draw->rect[2] = floorf(extents.right + 0.5f);
        draw->rect[3] = floorf(extents.bottom + 0.5f);
        draw->uv[0] = source.left;
        draw->uv[1] = source.top;
        draw->uv[2] = source.right;
        draw->uv[3] = source.bottom;
        draw->material = material;
        draw->texture = eng_material_texture(engine, material);
        draw->color = shade != NULL ? nmo_color_to_argb32(&shade->diffuse) : 0xFFFFFFFFu;
        draw->color2 = draw->color;
        draw->background = (entity->flags & CK_2DENTITY_BACKGROUND) != 0;
    }
    for (size_t i = 0; i < child_count; i++) {
        if (!clipped || !(nodes->data[children[i]].flags & CK_2DENTITY_CLIPTOPARENT)) {
            eng_render_2d(engine, nodes, children[i], width, height);
        }
    }
    eng_storage_free(engine->host_allocator, children);
    if (visible) {
        /* the post render callbacks */
        eng_render_args_t args = {NULL, width, height, id, false};
        eng_managers_render(engine, ENG_RENDER_ENTITY_2D, &args);
    }
}

void eng_render_2d_entity(nmo_engine_t *engine, nmo_object_id_t id, float width, float height)
{
    if (eng_2d(engine, id) == NULL) return;
    render_nodes_t nodes;
    if (!collect_nodes(engine, &nodes)) return;
    for (size_t i = 0; i < nodes.count; i++) {
        if (nodes.data[i].id == id) {
            eng_render_2d(engine, &nodes, i, width, height);
            break;
        }
    }
    eng_storage_free(engine->host_allocator, nodes.data);
}

void eng_render_2d_root(nmo_engine_t *engine, bool background, float width, float height)
{
    render_nodes_t nodes;
    if (!collect_nodes(engine, &nodes)) return;
    size_t count = 0;
    size_t *roots = node_children(engine->host_allocator, &nodes, 0, background, &count);
    for (size_t i = 0; i < count; i++) {
        eng_render_2d(engine, &nodes, roots[i], width, height);
    }
    eng_storage_free(engine->host_allocator, roots);
    eng_storage_free(engine->host_allocator, nodes.data);
}

/* A 2D entity's run time members in a saved object state */
typedef struct entity_2d_saved {
    uint32_t flags;
    nmo_rect_t rect, homogeneous, source;
    int32_t z_order;
    nmo_object_id_t material, parent;
} entity_2d_saved_t;

static nmo_status_t entity_2d_capture(nmo_engine_t *engine, nmo_object_id_t id, void *saved)
{
    const nmo_2dentity_state_t *entity = eng_2d(engine, id);
    if (entity == NULL) return NMO_ERR_NOT_FOUND;
    *(entity_2d_saved_t *)saved = (entity_2d_saved_t){
        entity->flags, entity->rect, eng_2d_homogeneous(entity), entity->source_rect, entity->z_order,
        eng_2d_material(engine, id), eng_2d_parent(engine, id)};
    return NMO_OK;
}

static void entity_2d_apply(nmo_engine_t *engine, nmo_object_id_t id, const void *data)
{
    const entity_2d_saved_t *saved = data;
    nmo_2dentity_state_t *entity = eng_2d_mut(engine, id);
    if (entity == NULL) return;
    entity->flags = saved->flags;
    entity->rect = saved->rect;
    const nmo_rect_t homogeneous = eng_2d_homogeneous(entity);
    if (memcmp(&homogeneous, &saved->homogeneous, sizeof(homogeneous)) != 0) {
        entity->homogeneous_rect = saved->homogeneous;
        entity->has_homogeneous_rect = true;
    }
    if (memcmp(&entity->source_rect, &saved->source, sizeof(saved->source)) != 0) {
        entity->source_rect = saved->source;
        entity->has_source_rect = true;
    }
    entity->z_order = saved->z_order;
    eng_2d_set_material(engine, id, eng_material(engine, saved->material) != NULL ? saved->material : 0);
    /* the parent's background or foreground, as SetParent gives it */
    eng_2d_set_parent(engine, id, eng_2d(engine, saved->parent) != NULL ? saved->parent : 0);
}

/* RCK2dEntity::PrepareDependencies: its material, and its children */
static void entity_2d_prepare_dependencies(nmo_engine_t *engine, eng_copy_prepare_t *prepare,
                                           nmo_object_id_t id, nmo_class_id_t class_id)
{
    (void)class_id;
    uint32_t mask = eng_copy_prepare_dependencies(prepare, NMO_CID_2DENTITY);
    if (eng_2d(engine, id) == NULL) return;
    if (mask & 1u) eng_copy_prepare_object(prepare, eng_2d_material(engine, id));
    if (mask & 2u) {
        nmo_object_id_t *children = NULL;
        size_t count = eng_2d_children(engine, id, &children);
        for (size_t i = 0; i < count; i++) eng_copy_prepare_object(prepare, children[i]);
        eng_storage_free(engine->host_allocator, children);
    }
}

/* The world's copy of the row brings the members, the references to copied objects mapped; a
   reference to an object the copy's options leave uncopied keeps the original's */
static void entity_2d_remap_dependencies(nmo_engine_t *engine, nmo_object_id_t original,
                                         nmo_object_id_t copy, const eng_copy_t *set)
{
    if (eng_2d(engine, copy) == NULL) return;
    uint32_t mask = eng_copy_class_dependencies(set, NMO_CID_2DENTITY);
    nmo_object_id_t parent = eng_copy_remap(set, eng_2d_parent(engine, original), (mask & 2u) != 0);
    nmo_object_id_t material = eng_copy_remap(set, eng_2d_material(engine, original), (mask & 1u) != 0);
    nmo_2dentity_state_t *entity = eng_2d_mut(engine, copy);
    if (entity == NULL) return;
    store_ref(engine, copy, parent, &entity->parent, &entity->has_parent);
    entity = eng_2d_mut(engine, copy);
    store_ref(engine, copy, material, &entity->material, &entity->has_material);
}

static nmo_status_t entity_2d_export_ic(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const void *data,
    void *dst_state,
    uint32_t *io_save_flags,
    const eng_export_context_t *ctx)
{
    (void)engine;
    (void)id;
    (void)class_id;
    const entity_2d_saved_t *saved = (const entity_2d_saved_t *)data;
    nmo_2dentity_state_t *dst = (nmo_2dentity_state_t *)dst_state;
    dst->flags = saved->flags;
    dst->rect = saved->rect;
    dst->homogeneous_rect = saved->homogeneous;
    dst->has_homogeneous_rect = true;
    dst->source_rect = saved->source;
    dst->has_source_rect = true;
    dst->z_order = saved->z_order;
    dst->has_z_order = true;
    nmo_object_id_t mapped_mat = saved->material != 0u
        ? ctx->map_id(ctx->user, saved->material)
        : NMO_OBJECT_ID_NONE;
    dst->material = nmo_ref_from_id(mapped_mat);
    dst->has_material = mapped_mat != NMO_OBJECT_ID_NONE;
    nmo_object_id_t mapped_parent = saved->parent != 0u
        ? ctx->map_id(ctx->user, saved->parent)
        : NMO_OBJECT_ID_NONE;
    dst->parent = nmo_ref_from_id(mapped_parent);
    dst->has_parent = mapped_parent != NMO_OBJECT_ID_NONE;
    *io_save_flags |= CK_STATESAVE_2DENTITYONLY;
    return NMO_OK;
}

static void entity_2d_export_dependencies(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const eng_export_dep_collector_t *deps)
{
    (void)class_id;
    if (eng_2d(engine, id) == NULL) {
        return;
    }
    const uint32_t mask = deps->class_mask(deps->user, NMO_CID_2DENTITY);
    if ((mask & 1u) != 0u) {
        deps->add_id(deps->user, eng_2d_material(engine, id));
    }
    if ((mask & 2u) != 0u) {
        nmo_object_id_t *children = NULL;
        size_t count = eng_2d_children(engine, id, &children);
        for (size_t i = 0u; i < count; ++i) {
            deps->add_id(deps->user, children[i]);
        }
        eng_storage_free(engine->host_allocator, children);
    }
}

const eng_object_kind_t eng_entity_2d_kind = {
    .name = "2d entity",
    .class_id = NMO_CID_2DENTITY,
    .saved_size = sizeof(entity_2d_saved_t),
    .capture = entity_2d_capture,
    .apply = entity_2d_apply,
    .prepare_dependencies = entity_2d_prepare_dependencies,
    .remap_dependencies = entity_2d_remap_dependencies,
    .pre_delete = entity_2d_pre_delete,
    .export_ic = entity_2d_export_ic,
    .export_dependencies = entity_2d_export_dependencies,
};

static void entities2d_init(nmo_engine_t *engine, void *manager_state)
{
    eng_entities2d_t *entities = (eng_entities2d_t *)manager_state;
    entities->extents_map.allocator = engine->world_allocator;
}

static void free_entities2d(nmo_engine_t *engine, void *manager_state)
{
    eng_entities2d_t *entities = (eng_entities2d_t *)manager_state;
    if (entities == NULL) return;
    nmo_array_dispose(&entities->extents);
    eng_map_release(&entities->extents_map);
    for (size_t i = 0; i < entities->sprite_texts.count; i++) {
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_sprite_text_owned_t, &entities->sprite_texts)[i].text);
    }
    nmo_array_dispose(&entities->sprite_texts);
}

#ifdef NMO_COW_ENABLED
static void visit_rectangles(const nmo_engine_t *engine, const void *state, eng_transfer_visitor_t *v)
{
    (void)state;
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world,
                          &(nmo_world_query_desc_t){.class_id = NMO_CID_2DENTITY, .derived = true}, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; ++i) {
            nmo_world_row_t row = nmo_world_iter_row(&it, i);
            const nmo_2dentity_state_t *entity = nmo_world_row_get(&row, NMO_CID_2DENTITY);
            if (!entity) continue;
            ENG_TRANSFER(v, entity->rect);
            ENG_TRANSFER(v, entity->homogeneous_rect);
        }
    }
}
#endif

const eng_manager_desc_t eng_entities2d_desc = {
#ifdef NMO_COW_ENABLED
    .visit_transfer = visit_rectangles,
#endif
    .name = "2d entities",
    .state_size = sizeof(eng_entities2d_t),
    .slot = ENG_MANAGER_SLOT_ENTITIES2D,
    .init = entities2d_init,
    .destroy = free_entities2d,
};
