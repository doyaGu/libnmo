/**
 * @file entities2d.c
 * @brief 2D entities: their rects, parents and Z order, and how a frame draws
 *        each 2D tree (CK2dEntity).
 */

#include "../engine_internal.h"
#include "../engine_block_util.h"
#include "object/builtin/nmo_mesh_schemas.h"

#include "object/builtin/nmo_2dentity_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/builtin/nmo_spritetext_schemas.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * 2D entities
 * ============================================================================ */

static void eng_load_2d_class(nmo_engine_t *engine, uint32_t class_id);

/* CK2dEntity::Load: the rects, Z order, parent, material and flags */
eng_2d_t *eng_2d_entity(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t at = eng_map_get(&engine->entities2d.entity_2d_map, id);
    if (at >= 0) {
        return &engine->entities2d.entities_2d.data[at];
    }
    const nmo_2dentity_state_t *state =
        (const nmo_2dentity_state_t *)eng_object_typed_state(engine, id, CKPGUID_2DENTITY);
    if (state == NULL) {
        return NULL;
    }
    eng_2d_t *entity = NULL;
    if (!ENG_RUNTIME_PUSH(engine, engine->entities2d.entities_2d, entity)) {
        return NULL;
    }
    entity->id = id;
    entity->flags = state->flags;
    entity->rect = state->rect;
    entity->homogeneous = state->has_homogeneous_rect ? state->homogeneous_rect : state->rect;
    if (state->has_source_rect) {
        entity->source = state->source_rect;
    } else {
        entity->source.right = entity->source.bottom = 1.0f;
    }
    entity->z_order = state->has_z_order ? state->z_order : 0;
    entity->material = state->has_material ? eng_object_ref(engine, id, &state->material) : 0;
    entity->parent = state->has_parent ? eng_object_ref(engine, id, &state->parent) : 0;
    entity->destroyed = eng_map_get(&engine->destroyed, id) >= 0;
    if (!eng_map_put(&engine->entities2d.entity_2d_map, id,
                     (int32_t)engine->entities2d.entities_2d.count - 1)) {
        engine->entities2d.entities_2d.count--;
        return NULL;
    }
    return entity;
}

const char *eng_sprite_text_get(const nmo_engine_t *engine, nmo_object_id_t id)
{
    if (engine == NULL || id == 0) {
        return NULL;
    }
    for (size_t i = 0; i < engine->entities2d.sprite_texts.count; i++) {
        if (engine->entities2d.sprite_texts.data[i].id == id) {
            return engine->entities2d.sprite_texts.data[i].text;
        }
    }
    const nmo_spritetext_state_t *state =
        (const nmo_spritetext_state_t *)eng_object_typed_state(engine, id, CKPGUID_SPRITETEXT);
    return state != NULL ? state->text_content : NULL;
}

bool eng_sprite_text_set(nmo_engine_t *engine, nmo_object_id_t id, const char *text)
{
    const eng_module_t *module = id != 0 ? eng_module_of(engine, id, NULL) : NULL;
    nmo_object_t *object = id != 0 ? eng_find_object(engine, id) : NULL;
    const nmo_spritetext_state_t *state =
        object != NULL ? (const nmo_spritetext_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(
                             engine->types, object, CKPGUID_SPRITETEXT)
                       : NULL;
    if (state == NULL) {
        return false;
    }
    eng_sprite_text_owned_t *owned = NULL;
    for (size_t i = 0; i < engine->entities2d.sprite_texts.count && owned == NULL; i++) {
        if (engine->entities2d.sprite_texts.data[i].id == id) {
            owned = &engine->entities2d.sprite_texts.data[i];
        }
    }
    if (owned == NULL) {
        if (!ENG_RUNTIME_PUSH(engine, engine->entities2d.sprite_texts, owned)) {
            return false;
        }
        owned->id = id;
        owned->text = NULL;
    }
    char *copy = eng_storage_strdup(engine->region_storage, text != NULL ? text : "");
    if (copy == NULL) {
        return false;
    }
    eng_storage_free(engine->region_storage, owned->text);
    owned->text = copy;
    if (module != NULL && engine->modules.data[eng_module_owner_index(engine, module)].live != NULL) {
        ((nmo_spritetext_state_t *)state)->text_content = copy;
    }
    return true;
}

/* The 2D entity drawn no more: the object was destroyed */
/* A destroyed 2D entity is drawn no more; its children go to its parent */
static void entity_2d_pre_delete(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t at = eng_map_get(&engine->entities2d.entity_2d_map, id);
    if (at >= 0) {
        eng_2d_t *removed = &engine->entities2d.entities_2d.data[at];
        nmo_object_id_t parent = removed->parent;
        removed->destroyed = true;
        for (size_t i = 0; i < engine->entities2d.entities_2d.count; i++) {
            eng_2d_t *child = &engine->entities2d.entities_2d.data[i];
            if (!child->destroyed && child->parent == id) {
                eng_2d_set_parent(engine, child->id, parent);
            }
        }
    }
}

static void eng_load_2d_class(nmo_engine_t *engine, uint32_t class_id)
{
    nmo_object_id_t *ids = NULL;
    size_t count = eng_objects_of_class(engine, class_id, &ids);
    for (size_t i = 0; i < count; i++) {
        eng_2d_entity(engine, ids[i]);
    }
    free(ids);
}

/* The 2D entities of every file loaded so far */
void eng_load_2d_entities(nmo_engine_t *engine)
{
    if (engine->entities2d.entities_2d_modules != engine->modules.count) {
        engine->entities2d.entities_2d_modules = engine->modules.count;
        eng_load_2d_class(engine, NMO_CID_2DENTITY);
    }
}

/* RCK2dEntity::GetHomogeneousRelativeRect: the parent's rect, or the render context's */
static nmo_rect_t eng_2d_homogeneous_relative(nmo_engine_t *engine, nmo_object_id_t parent)
{
    int32_t at = parent != 0 ? eng_map_get(&engine->entities2d.entity_2d_map, parent) : -1;
    if (at >= 0) {
        return engine->entities2d.entities_2d.data[at].rect;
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

static void eng_2d_set_rect_at(nmo_engine_t *engine, int32_t index, nmo_rect_t rect, bool keep_children)
{
    eng_2d_t *entity = &engine->entities2d.entities_2d.data[index];
    nmo_rect_t old = entity->rect;
    if (entity->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) {
        nmo_rect_t relative = eng_2d_homogeneous_relative(engine, entity->parent);
        float inv_w = 1.0f / (relative.right - relative.left);
        float inv_h = 1.0f / (relative.bottom - relative.top);
        nmo_rect_t h;
        h.left = (rect.left - relative.left) * inv_w;
        h.top = (rect.top - relative.top) * inv_h;
        h.right = h.left + (rect.right - rect.left) * inv_w;
        h.bottom = h.top + (rect.bottom - rect.top) * inv_h;
        entity->homogeneous = h;
    }
    entity->rect = rect;
    if (keep_children) {
        return;
    }
    nmo_object_id_t id = entity->id;
    for (size_t i = 0; i < engine->entities2d.entities_2d.count; i++) {
        const eng_2d_t *child = &engine->entities2d.entities_2d.data[i];
        if (child->parent != id || child->destroyed) {
            continue;
        }
        nmo_rect_t next;
        if (child->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) {
            float w = rect.right - rect.left, h = rect.bottom - rect.top;
            next.left = rect.left + child->homogeneous.left * w;
            next.top = rect.top + child->homogeneous.top * h;
            next.right = rect.left + child->homogeneous.right * w;
            next.bottom = rect.top + child->homogeneous.bottom * h;
        } else {
            eng_2d_stick(child->rect.left, child->rect.right, old.left, old.right, rect.left,
                         rect.right, (child->flags & CK_2DENTITY_STICKLEFT) != 0,
                         (child->flags & CK_2DENTITY_STICKRIGHT) != 0, &next.left, &next.right);
            eng_2d_stick(child->rect.top, child->rect.bottom, old.top, old.bottom, rect.top,
                         rect.bottom, (child->flags & CK_2DENTITY_STICKTOP) != 0,
                         (child->flags & CK_2DENTITY_STICKBOTTOM) != 0, &next.top, &next.bottom);
        }
        eng_2d_set_rect_at(engine, (int32_t)i, next, false);
    }
}

static int32_t eng_2d_index(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_load_2d_entities(engine);
    return eng_2d_entity(engine, id) != NULL ? eng_map_get(&engine->entities2d.entity_2d_map, id) : -1;
}

bool eng_2d_set_rect(nmo_engine_t *engine, nmo_object_id_t id, nmo_rect_t rect, bool keep_children)
{
    int32_t at = eng_2d_index(engine, id);
    if (at < 0) {
        return false;
    }
    eng_2d_set_rect_at(engine, at, rect, keep_children);
    return true;
}

/* RCK2dEntity::SetHomogeneousRect, through SetRect */
static void eng_2d_set_homogeneous_at(nmo_engine_t *engine, int32_t index, nmo_rect_t h, bool keep_children)
{
    eng_2d_t *entity = &engine->entities2d.entities_2d.data[index];
    entity->homogeneous = h;
    nmo_rect_t relative = eng_2d_homogeneous_relative(engine, entity->parent);
    float w = relative.right - relative.left, ht = relative.bottom - relative.top;
    nmo_rect_t rect = {relative.left + h.left * w, relative.top + h.top * ht,
                       relative.left + h.right * w, relative.top + h.bottom * ht};
    eng_2d_set_rect_at(engine, index, rect, keep_children);
}

void eng_render_push_quads(nmo_engine_t *engine, nmo_object_id_t object, const eng_vector_t *corners,
                           const float (*uvs)[2], const uint32_t *colors, int32_t quads,
                           nmo_object_id_t texture, int32_t source_blend, int32_t dest_blend)
{
    eng_render_t *render = &engine->render;
    int32_t first = (int32_t)render->vertices.count;
    eng_vector_t centre = {0.0f, 0.0f, 0.0f};
    for (int32_t q = 0; q < quads; q++) {
        static const int order[6] = {0, 1, 2, 0, 2, 3};
        for (int i = 0; i < 6; i++) {
            const eng_vector_t *p = &corners[4 * q + order[i]];
            nmo_engine_vertex_t *vertex = NULL;
            if (!ENG_RUNTIME_PUSH(engine, render->vertices, vertex)) {
                return;
            }
            *vertex = (nmo_engine_vertex_t){p->x, p->y, p->z, uvs[4 * q + order[i]][0], uvs[4 * q + order[i]][1],
                                            colors[q], 0.0f, 0.0f, 0.0f};
        }
        centre = corners[4 * q];
    }
    int32_t count = (int32_t)render->vertices.count - first;
    nmo_engine_draw_t *draw = count > 0 ? eng_render_push(engine) : NULL;
    if (draw == NULL) {
        return;
    }
    draw->kind = NMO_ENGINE_DRAW_TRIANGLES;
    draw->object = object;
    draw->first_vertex = first;
    draw->vertex_count = count;
    draw->texture = texture;
    draw->source_blend = source_blend;
    draw->dest_blend = dest_blend;
    draw->blend = true;
    draw->transparent = true;
    draw->no_z_test = true;
    draw->no_z_write = true;
    draw->world[0] = draw->world[5] = draw->world[10] = draw->world[15] = 1.0f;
    draw->world[12] = centre.x, draw->world[13] = centre.y, draw->world[14] = centre.z;
}

bool eng_2d_set_homogeneous_rect(nmo_engine_t *engine, nmo_object_id_t id, nmo_rect_t rect, bool keep_children)
{
    int32_t at = eng_2d_index(engine, id);
    if (at < 0) {
        return false;
    }
    eng_2d_set_homogeneous_at(engine, at, rect, keep_children);
    return true;
}

bool eng_2d_set_position(nmo_engine_t *engine, nmo_object_id_t id, float x, float y, bool homogeneous,
                         bool keep_children, nmo_object_id_t ref)
{
    int32_t at = eng_2d_index(engine, id);
    if (at < 0) {
        return false;
    }
    eng_2d_t *entity = &engine->entities2d.entities_2d.data[at];
    if (homogeneous) {
        if (entity->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) {
            nmo_rect_t h = entity->homogeneous;
            h.right += x - h.left;
            h.bottom += y - h.top;
            h.left = x;
            h.top = y;
            eng_2d_set_homogeneous_at(engine, at, h, keep_children);
        }
        return true;
    }
    if (entity->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) {
        entity->flags |= CK_2DENTITY_UPDATEHOMOGENEOUSCOORD;
    }
    int32_t ref_at = ref != 0 ? eng_2d_index(engine, ref) : -1;
    if (ref_at >= 0) {
        x += engine->entities2d.entities_2d.data[ref_at].rect.left;
        y += engine->entities2d.entities_2d.data[ref_at].rect.top;
    }
    nmo_rect_t rect = engine->entities2d.entities_2d.data[at].rect;
    rect.right += x - rect.left;
    rect.bottom += y - rect.top;
    rect.left = x;
    rect.top = y;
    eng_2d_set_rect_at(engine, at, rect, keep_children);
    return true;
}

bool eng_2d_set_size(nmo_engine_t *engine, nmo_object_id_t id, float width, float height, bool homogeneous,
                     bool keep_children)
{
    int32_t at = eng_2d_index(engine, id);
    if (at < 0) {
        return false;
    }
    eng_2d_t *entity = &engine->entities2d.entities_2d.data[at];
    if (homogeneous) {
        if (entity->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) {
            nmo_rect_t h = entity->homogeneous;
            h.right = h.left + width;
            h.bottom = h.top + height;
            eng_2d_set_homogeneous_at(engine, at, h, keep_children);
        }
        return true;
    }
    if (entity->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) {
        entity->flags |= CK_2DENTITY_UPDATEHOMOGENEOUSCOORD;
    }
    nmo_rect_t rect = entity->rect;
    rect.right = rect.left + width;
    rect.bottom = rect.top + height;
    eng_2d_set_rect_at(engine, at, rect, keep_children);
    return true;
}

/* RCK2dEntity::HierarchySetBackground: the entity and every child under it */
static void eng_2d_hierarchy_background(nmo_engine_t *engine, int32_t index, bool back, int depth)
{
    eng_2d_t *entity = &engine->entities2d.entities_2d.data[index];
    if (back) {
        entity->flags |= CK_2DENTITY_BACKGROUND;
    } else {
        entity->flags &= ~(uint32_t)CK_2DENTITY_BACKGROUND;
    }
    nmo_object_id_t id = entity->id;
    for (size_t i = 0; depth < 1024 && i < engine->entities2d.entities_2d.count; i++) {
        if (engine->entities2d.entities_2d.data[i].parent == id) {
            eng_2d_hierarchy_background(engine, (int32_t)i, back, depth + 1);
        }
    }
}

bool eng_2d_set_background(nmo_engine_t *engine, nmo_object_id_t id, bool back)
{
    int32_t at = eng_2d_index(engine, id);
    if (at < 0) {
        return false;
    }
    const eng_2d_t *entity = &engine->entities2d.entities_2d.data[at];
    if (entity->parent == 0 && ((entity->flags & CK_2DENTITY_BACKGROUND) != 0) != back) {
        eng_2d_hierarchy_background(engine, at, back, 0);
    }
    return true;
}

bool eng_2d_set_parent(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t parent)
{
    int32_t at = eng_2d_index(engine, id);
    int32_t parent_at = parent != 0 ? eng_2d_index(engine, parent) : -1;
    if (at < 0) {
        return false;
    }
    /* No cycle: the entity is none of the new parent's ancestors */
    for (int32_t p = parent_at, depth = 0; p >= 0 && depth < 1024; depth++) {
        const eng_2d_t *ancestor = &engine->entities2d.entities_2d.data[p];
        if (ancestor->id == id) {
            return false;
        }
        p = ancestor->parent != 0 ? eng_map_get(&engine->entities2d.entity_2d_map, ancestor->parent) : -1;
    }
    eng_2d_t *entity = &engine->entities2d.entities_2d.data[at];
    if (parent_at < 0) {
        entity->parent = 0; /* a child of the background or foreground root, as it is */
        return true;
    }
    entity->parent = parent;
    if (engine->entities2d.entities_2d.data[parent_at].flags & CK_2DENTITY_BACKGROUND) {
        entity->flags |= CK_2DENTITY_BACKGROUND;
    } else {
        entity->flags &= ~(uint32_t)CK_2DENTITY_BACKGROUND;
    }
    return true;
}

/* The rect homogeneous coordinates are relative to: the parent's, or the render context's */
static nmo_rect_t eng_2d_relative_rect(nmo_engine_t *engine, const eng_2d_t *entity,
                                       float width, float height)
{
    if (entity->parent != 0) {
        eng_2d_t *parent = eng_2d_entity(engine, entity->parent);
        if (parent != NULL) {
            return parent->rect;
        }
    }
    nmo_rect_t rect = {0.0f, 0.0f, width, height};
    return rect;
}

/* RCK2dEntity::UpdateExtents with the viewport the whole render context; false when clipped away */
static bool eng_2d_update_extents(nmo_engine_t *engine, eng_2d_t *entity, float width,
                                  float height, const int32_t *sprite_size)
{
    nmo_rect_t src = entity->source;
    if (!(entity->flags & CK_2DENTITY_USESRCRECT)) {
        /* a sprite's whole bitmap in pixels, another entity's in [0, 1] */
        src.left = src.top = 0.0f;
        src.right = sprite_size != NULL ? (float)sprite_size[0] : 1.0f;
        src.bottom = sprite_size != NULL ? (float)sprite_size[1] : 1.0f;
    }
    memset(&entity->extents, 0, sizeof(entity->extents));
    memset(&entity->source_extents, 0, sizeof(entity->source_extents));
    nmo_rect_t clip = {0.0f, 0.0f, width, height};
    if ((entity->flags & CK_2DENTITY_CLIPTOPARENT) && entity->parent != 0) {
        eng_2d_t *parent = eng_2d_entity(engine, entity->parent);
        if (parent != NULL) {
            clip.left = fmaxf(clip.left, parent->extents.left);
            clip.top = fmaxf(clip.top, parent->extents.top);
            clip.right = fminf(clip.right, parent->extents.right);
            clip.bottom = fminf(clip.bottom, parent->extents.bottom);
        }
    }
    float src_width = src.right - src.left;
    float src_height = src.bottom - src.top;
    nmo_rect_t rect = entity->rect;
    if (entity->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) {
        nmo_rect_t relative = eng_2d_relative_rect(engine, entity, width, height);
        float rw = relative.right - relative.left;
        float rh = relative.bottom - relative.top;
        rect.left = relative.left + entity->homogeneous.left * rw;
        rect.right = relative.left + entity->homogeneous.right * rw;
        rect.top = relative.top + entity->homogeneous.top * rh;
        rect.bottom = relative.top + entity->homogeneous.bottom * rh;
        entity->rect = rect;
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
    entity->extents = rect;
    entity->source_extents.left = src_left;
    entity->source_extents.top = src_top;
    entity->source_extents.right = src.right;
    entity->source_extents.bottom = src.bottom;
    return true;
}

static int eng_2d_compare(const nmo_engine_t *engine, const int32_t *a, const int32_t *b)
{
    const eng_2d_t *ea = &engine->entities2d.entities_2d.data[*a];
    const eng_2d_t *eb = &engine->entities2d.entities_2d.data[*b];
    if (ea->z_order != eb->z_order) {
        return ea->z_order < eb->z_order ? -1 : 1;
    }
    return ea->id < eb->id ? -1 : ea->id > eb->id;
}

/* The children of a 2D entity (or of a root, for 0), by Z order, in a list the caller frees */
static int32_t *eng_2d_children(nmo_engine_t *engine, nmo_object_id_t parent, bool background,
                                size_t *out_count)
{
    *out_count = 0;
    size_t count = engine->entities2d.entities_2d.count;
    int32_t *children = count > 0 ? (int32_t *)malloc(count * sizeof(int32_t)) : NULL;
    for (size_t i = 0; children != NULL && i < count; i++) {
        const eng_2d_t *entity = &engine->entities2d.entities_2d.data[i];
        if (entity->destroyed || entity->parent != parent ||
            (parent == 0 && ((entity->flags & CK_2DENTITY_BACKGROUND) != 0) != background)) {
            continue;
        }
        children[(*out_count)++] = (int32_t)i;
    }
    /* insertion sort: stable, and the lists are short */
    for (size_t i = 1; i < *out_count; i++) {
        int32_t item = children[i];
        size_t j = i;
        while (j > 0 && eng_2d_compare(engine, &children[j - 1], &item) > 0) {
            children[j] = children[j - 1];
            j--;
        }
        children[j] = item;
    }
    return children;
}

int32_t eng_render_first_free_stencil_bit(nmo_engine_t *engine)
{
    for (int32_t bit = 0; bit < 8; bit++) {
        if (!(engine->render.stencil_used & (1u << bit))) {
            return bit;
        }
    }
    engine->render.stencil_used = 0;
    return 0;
}

void eng_render_use_stencil_bits(nmo_engine_t *engine, uint32_t bits)
{
    engine->render.stencil_used |= bits;
}

/* RCK2dEntity::Render: itself if shown and in the scene, then its children */
static void eng_render_2d(nmo_engine_t *engine, int32_t index, float width, float height)
{
    eng_2d_t *entity = &engine->entities2d.entities_2d.data[index];
    nmo_object_id_t id = entity->id;
    int32_t flags = eng_object_flags(engine, entity->id);
    if (flags & OBJECT_HIERARCHICAL_HIDE) {
        return;
    }
    bool visible = (flags & OBJECT_VISIBLE) != 0 && eng_in_scene(engine, entity->id);
    size_t child_count = 0;
    int32_t *children = eng_2d_children(engine, entity->id, false, &child_count);
    if (!visible && child_count == 0) {
        free(children);
        return;
    }
    /* A CKSprite draws its own bitmap (RCKSprite::Draw), its material unused */
    eng_texture_t *sprite = eng_object_class(engine, id) == NMO_CID_SPRITE ? eng_texture(engine, id) : NULL;
    int32_t sprite_size[2] = {0, 0};
    bool has_bitmap = sprite != NULL && eng_bitmap_size(engine, sprite, &sprite_size[0], &sprite_size[1]);
    entity = &engine->entities2d.entities_2d.data[index];
    bool clipped = !eng_2d_update_extents(engine, entity, width, height, sprite != NULL ? sprite_size : NULL);
    entity = &engine->entities2d.entities_2d.data[index];
    nmo_engine_draw_t *draw = NULL;
    if (sprite != NULL) {
        if (!clipped && visible && has_bitmap && eng_push_draw(engine, &draw)) {
            draw->kind = NMO_ENGINE_DRAW_QUAD;
            draw->object = id;
            draw->rect[0] = floorf(entity->extents.left + 0.5f);
            draw->rect[1] = floorf(entity->extents.top + 0.5f);
            draw->rect[2] = floorf(entity->extents.right + 0.5f);
            draw->rect[3] = floorf(entity->extents.bottom + 0.5f);
            /* the source rect is in bitmap pixels */
            draw->uv[0] = entity->source_extents.left / (float)sprite_size[0];
            draw->uv[1] = entity->source_extents.top / (float)sprite_size[1];
            draw->uv[2] = entity->source_extents.right / (float)sprite_size[0];
            draw->uv[3] = entity->source_extents.bottom / (float)sprite_size[1];
            draw->texture = id;
            draw->color = draw->color2 = 0xFFFFFFFFu;
            draw->nearest = true;
            draw->background = (entity->flags & CK_2DENTITY_BACKGROUND) != 0;
            /* transparent: blended and alpha tested; opaque otherwise */
            draw->blend = true;
            draw->source_blend = sprite->transparent ? VXBLEND_SRCALPHA : VXBLEND_ONE;
            draw->dest_blend = sprite->transparent ? VXBLEND_INVSRCALPHA : VXBLEND_ZERO;
            draw->alpha_test = sprite->transparent;
        }
    } else if (!clipped && visible && entity->material != 0 && eng_push_draw(engine, &draw)) {
        eng_material_t *material = eng_material(engine, entity->material);
        draw->kind = NMO_ENGINE_DRAW_QUAD;
        draw->object = entity->id;
        draw->rect[0] = floorf(entity->extents.left + 0.5f);
        draw->rect[1] = floorf(entity->extents.top + 0.5f);
        draw->rect[2] = floorf(entity->extents.right + 0.5f);
        draw->rect[3] = floorf(entity->extents.bottom + 0.5f);
        draw->uv[0] = entity->source_extents.left;
        draw->uv[1] = entity->source_extents.top;
        draw->uv[2] = entity->source_extents.right;
        draw->uv[3] = entity->source_extents.bottom;
        draw->material = entity->material;
        draw->texture = material != NULL ? material->desc.texture : 0;
        draw->color = material != NULL ? eng_color_argb(material->desc.diffuse) : 0xFFFFFFFFu;
        draw->color2 = draw->color;
        draw->background = (entity->flags & CK_2DENTITY_BACKGROUND) != 0;
    }
    for (size_t i = 0; i < child_count; i++) {
        const eng_2d_t *child = &engine->entities2d.entities_2d.data[children[i]];
        if (!clipped || !(child->flags & CK_2DENTITY_CLIPTOPARENT)) {
            eng_render_2d(engine, children[i], width, height);
        }
    }
    free(children);
    if (visible) {
        /* the post render callbacks */
        eng_render_args_t args = {NULL, width, height, id, false};
        eng_managers_render(engine, ENG_RENDER_ENTITY_2D, &args);
    }
}

void eng_render_2d_entity(nmo_engine_t *engine, nmo_object_id_t id, float width, float height)
{
    int32_t at = eng_2d_index(engine, id);
    if (at >= 0 && !engine->entities2d.entities_2d.data[at].destroyed) {
        eng_render_2d(engine, at, width, height);
    }
}

void eng_render_2d_root(nmo_engine_t *engine, bool background, float width, float height)
{
    size_t count = 0;
    int32_t *roots = eng_2d_children(engine, 0, background, &count);
    for (size_t i = 0; i < count; i++) {
        eng_render_2d(engine, roots[i], width, height);
    }
    free(roots);
}

/* A 2D entity's run time state in a saved object state */
static nmo_status_t entity_2d_capture(nmo_engine_t *engine, nmo_object_id_t id, void *saved)
{
    const eng_2d_t *entity = eng_2d_entity(engine, id);
    if (entity == NULL) return NMO_ERR_NOT_FOUND;
    *(eng_2d_t *)saved = *entity;
    return NMO_OK;
}

static void entity_2d_apply(nmo_engine_t *engine, nmo_object_id_t id, const void *saved)
{
    eng_2d_t *entity = eng_2d_entity(engine, id);
    if (entity == NULL) return;
    nmo_object_id_t old_parent = entity->parent;
    *entity = *(const eng_2d_t *)saved;
    entity->id = id;
    nmo_object_id_t parent = eng_find_object(engine, entity->parent) != NULL ? entity->parent : 0;
    entity->parent = old_parent;
    if (eng_find_object(engine, entity->material) == NULL) entity->material = 0;
    eng_2d_set_parent(engine, id, parent);
}

/* RCK2dEntity::PrepareDependencies: its material, and its children */
static void entity_2d_prepare_dependencies(nmo_engine_t *engine, eng_copy_prepare_t *prepare,
                                           nmo_object_id_t id, nmo_object_t *object)
{
    (void)object;
    uint32_t mask = eng_copy_prepare_dependencies(prepare, NMO_CID_2DENTITY);
    const eng_2d_t *entity = eng_2d_entity(engine, id);
    if (entity != NULL && (mask & 1u)) eng_copy_prepare_object(prepare, entity->material);
    if (mask & 2u) {
        eng_load_2d_entities(engine);
        for (size_t i = 0; i < engine->entities2d.entities_2d.count; i++) {
            const eng_2d_t *child = &engine->entities2d.entities_2d.data[i];
            if (!child->destroyed && child->parent == id) eng_copy_prepare_object(prepare, child->id);
        }
    }
}

static void entity_2d_remap_dependencies(nmo_engine_t *engine, nmo_object_id_t original,
                                         nmo_object_id_t copy, const eng_copy_t *set)
{
    const eng_2d_t *entity = eng_2d_entity(engine, original);
    if (entity == NULL) return;
    eng_2d_t state = *entity;
    eng_2d_t *dest = eng_2d_entity(engine, copy);
    if (dest == NULL) return;
    uint32_t mask = eng_copy_class_dependencies(set, NMO_CID_2DENTITY);
    state.id = copy;
    state.parent = eng_copy_remap(set, state.parent, (mask & 2u) != 0);
    state.material = eng_copy_remap(set, state.material, (mask & 1u) != 0);
    *dest = state;
}

const eng_object_kind_t eng_entity_2d_kind = {
    .name = "2d entity",
    .class_id = NMO_CID_2DENTITY,
    .saved_size = sizeof(eng_2d_t),
    .capture = entity_2d_capture,
    .apply = entity_2d_apply,
    .prepare_dependencies = entity_2d_prepare_dependencies,
    .remap_dependencies = entity_2d_remap_dependencies,
    .pre_delete = entity_2d_pre_delete,
};

const eng_2d_t *eng_2d_list(nmo_engine_t *engine, size_t *count)
{
    eng_load_2d_entities(engine);
    *count = engine->entities2d.entities_2d.count;
    return engine->entities2d.entities_2d.data;
}

static void entities2d_init(nmo_engine_t *engine, void *manager_state)
{
    (void)manager_state;
    engine->entities2d.entity_2d_map.allocator = engine->region_storage;
}

static void free_entities2d(nmo_engine_t *engine, void *manager_state)
{
    (void)manager_state;
    eng_entities2d_t *entities = &engine->entities2d;
    eng_storage_free(engine->region_storage, entities->entities_2d.data);
    eng_map_release(&entities->entity_2d_map);
    for (size_t i = 0; i < entities->sprite_texts.count; i++) {
        eng_storage_free(engine->region_storage, entities->sprite_texts.data[i].text);
    }
    eng_storage_free(engine->region_storage, entities->sprite_texts.data);
}

const eng_manager_desc_t eng_entities2d_desc = {
    .name = "2d entities",
    .init = entities2d_init,
    .destroy = free_entities2d,
};
