/**
 * @file entity2d_api.c
 * @brief 2D entities and sprites as hosts and blocks change them (nmo_engine_overlay.h).
 */

#include "../../engine_internal.h"
#include "engine/nmo_engine_overlay.h"
#include "engine/nmo_engine_bitmap.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include <math.h>

bool nmo_engine_entity2d_rect(nmo_engine_t *engine, nmo_object_id_t id, nmo_rect_t *out)
{
    const eng_2d_t *entity = engine != NULL ? eng_2d_entity(engine, id) : NULL;
    if (entity == NULL) return false;
    if (out != NULL) *out = entity->rect;
    return true;
}

bool nmo_engine_entity2d_set_rect(nmo_engine_t *engine, nmo_object_id_t id, nmo_rect_t rect)
{
    return engine != NULL && eng_2d_set_rect(engine, id, rect, false);
}

bool nmo_engine_entity2d_set_position(nmo_engine_t *engine, nmo_object_id_t id, float x, float y)
{
    return engine != NULL && eng_2d_set_position(engine, id, x, y, false, false, 0);
}

bool nmo_engine_entity2d_set_size(nmo_engine_t *engine, nmo_object_id_t id, float width, float height)
{
    return engine != NULL && eng_2d_set_size(engine, id, width, height, false, false);
}

bool nmo_engine_entity2d_set_parent(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t parent)
{
    return engine != NULL && eng_2d_set_parent(engine, id, parent);
}

bool nmo_engine_entity2d_set_z_order(nmo_engine_t *engine, nmo_object_id_t id, int32_t order)
{
    eng_2d_t *entity = engine != NULL ? eng_2d_entity(engine, id) : NULL;
    if (entity == NULL) return false;
    entity->z_order = order;
    return true;
}

void nmo_engine_entity_set_pickable(nmo_engine_t *engine, nmo_object_id_t id, bool pickable)
{
    if (engine == NULL || id == 0) return;
    int32_t entity = eng_entity_index(engine, id);
    if (entity >= 0) {
        uint32_t *flags = &engine->entities.data[entity].moveable_flags;
        *flags = pickable ? (*flags | VX_MOVEABLE_PICKABLE) : (*flags & ~(uint32_t)VX_MOVEABLE_PICKABLE);
    } else {
        eng_2d_t *entity2d = eng_2d_entity(engine, id);
        if (entity2d != NULL) {
            entity2d->flags = pickable ? (entity2d->flags & ~(uint32_t)CK_2DENTITY_NOTPICKABLE)
                                       : (entity2d->flags | CK_2DENTITY_NOTPICKABLE);
        }
    }
}

static eng_surface_t *sprite_surface(nmo_engine_t *engine, nmo_object_id_t sprite)
{
    eng_texture_t *bitmap = sprite != 0 ? eng_texture(engine, sprite) : NULL;
    eng_surface_t *surface = bitmap != NULL ? eng_texture_surface(engine, bitmap, -1) : NULL;
    return surface != NULL && surface->rgba != NULL ? surface : NULL;
}

bool nmo_engine_sprite_image(nmo_engine_t *engine, nmo_object_id_t sprite, nmo_engine_image_t *out)
{
    if (engine == NULL || out == NULL) return false;
    eng_surface_t *surface = sprite_surface(engine, sprite);
    if (surface == NULL) return false;
    *out = (nmo_engine_image_t){.width = surface->width, .height = surface->height, .rgba = surface->rgba};
    return true;
}

void nmo_engine_sprite_paint_columns(nmo_engine_t *engine, nmo_object_id_t sprite,
    const int32_t *columns, size_t count, int32_t height, uint32_t argb)
{
    if (engine == NULL || columns == NULL) return;
    eng_surface_t *surface = sprite_surface(engine, sprite);
    if (surface == NULL) return;
    const uint8_t rgba[] = {(uint8_t)(argb >> 16), (uint8_t)(argb >> 8),
                            (uint8_t)argb, (uint8_t)(argb >> 24)};
    for (size_t i = 0; i < count; ++i) {
        int32_t x = columns[i];
        if (x < 0 || x >= surface->width) continue;
        for (int32_t y = 0; y < height && y < surface->height; ++y) {
            uint8_t *p = &surface->rgba[4 * ((size_t)y * (size_t)surface->width + (size_t)x)];
            memcpy(p, rgba, sizeof(rgba));
        }
    }
    eng_texture_changed(engine, sprite);
}

void nmo_engine_render_sprite_region(nmo_engine_t *engine, nmo_object_id_t sprite,
    nmo_rect_t source, nmo_rect_t destination, float width, float height)
{
    eng_2d_t *entity = engine != NULL ? eng_2d_entity(engine, sprite) : NULL;
    if (entity == NULL) return;
    entity->flags |= CK_2DENTITY_USESRCRECT;
    entity->source = source;
    eng_2d_set_rect(engine, sprite, destination, false);
    eng_render_2d_entity(engine, sprite, width, height);
}

void nmo_engine_sprite_reset_region(nmo_engine_t *engine, nmo_object_id_t sprite)
{
    eng_2d_t *entity = engine != NULL ? eng_2d_entity(engine, sprite) : NULL;
    if (entity == NULL) return;
    entity->flags &= ~(uint32_t)CK_2DENTITY_USESRCRECT;
    eng_show(engine, sprite, 0);
    eng_surface_t *surface = sprite_surface(engine, sprite);
    const nmo_rect_t full = {0.0f, 0.0f, surface != NULL ? (float)surface->width : 0.0f,
                             surface != NULL ? (float)surface->height : 0.0f};
    eng_2d_set_rect(engine, sprite, full, false);
}

static void show_hierarchy(nmo_engine_t *engine, nmo_object_id_t id, int32_t show)
{
    eng_show(engine, id, show);
    int32_t entity = eng_entity_index(engine, id);
    if (entity >= 0) {
        for (int32_t c = engine->entities.data[entity].first_child; c >= 0;
             c = engine->entities.data[c].next_sibling) {
            show_hierarchy(engine, engine->entities.data[c].id, show);
        }
        return;
    }
    if (eng_2d_entity(engine, id) == NULL) {
        return;
    }
    for (size_t i = 0; i < engine->entities2d.entities_2d.count; i++) {
        const eng_2d_t *child = &engine->entities2d.entities_2d.data[i];
        if (child->parent == id && !child->destroyed) {
            show_hierarchy(engine, child->id, show);
        }
    }
}

void nmo_engine_object_show_hierarchy(nmo_engine_t *engine, nmo_object_id_t object, bool visible)
{
    show_hierarchy(engine, object, visible ? 1 : 0);
}

bool nmo_engine_entity2d_flags(nmo_engine_t *engine, nmo_object_id_t id, uint32_t *flags)
{
    const eng_2d_t *entity = eng_2d_entity(engine, id);
    if (entity == NULL) {
        return false;
    }
    if (flags != NULL) {
        *flags = entity->flags;
    }
    return true;
}

void nmo_engine_entity2d_set_material(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t material)
{
    eng_2d_t *entity = eng_2d_entity(engine, id);
    if (entity != NULL) {
        entity->material = material;
    }
}

void nmo_engine_entity2d_place(nmo_engine_t *engine, nmo_object_id_t id, float x, float y,
                               bool homogeneous, nmo_object_id_t relative_to)
{
    eng_2d_set_position(engine, id, x, y, homogeneous, false, relative_to);
}

void nmo_engine_entity2d_resize(nmo_engine_t *engine, nmo_object_id_t id, float x, float y, bool homogeneous)
{
    eng_2d_set_size(engine, id, x, y, homogeneous, false);
}

void nmo_engine_entity2d_set_source_rect(nmo_engine_t *engine, nmo_object_id_t id, nmo_rect_t rect)
{
    eng_2d_t *entity = eng_2d_entity(engine, id);
    if (entity != NULL) {
        entity->source = rect;
    }
}

void nmo_engine_entity2d_set_background(nmo_engine_t *engine, nmo_object_id_t id, bool background)
{
    eng_2d_set_background(engine, id, background);
}

void nmo_engine_entity2d_set_flag(nmo_engine_t *engine, nmo_object_id_t id, uint32_t flag, bool on)
{
    eng_2d_t *entity = eng_2d_entity(engine, id);
    if (entity != NULL) {
        entity->flags = on ? entity->flags | flag : entity->flags & ~flag;
    }
}

bool nmo_engine_entity2d_layout_rect(nmo_engine_t *engine, nmo_object_id_t target, nmo_rect_t *out)
{
    const eng_2d_t *entity = engine != NULL && target != 0 ? eng_2d_entity(engine, target) : NULL;
    if (entity == NULL) return false;
    if (out != NULL) *out = (entity->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) ? entity->homogeneous : entity->rect;
    return true;
}

void nmo_engine_entity2d_fill_rect(nmo_engine_t *engine, nmo_object_id_t target, nmo_rect_t rect,
    float p, int32_t orientation, bool stretch)
{
    eng_2d_t *entity = engine != NULL && target != 0 ? eng_2d_entity(engine, target) : NULL;
    if (entity == NULL) return;
    float w = rect.right - rect.left, h = rect.bottom - rect.top, x = 1.0f, y = 1.0f;
    nmo_rect_t dest = rect;
    switch (orientation) {
    case 1: /* center */
        x = y = p;
        dest.left = (1.0f - p) * w * 0.5f + rect.left;
        dest.top = (1.0f - p) * h * 0.5f + rect.top;
        break;
    case 2: x = -p; break; /* left */
    case 4: x = p; break;  /* right */
    case 8: y = -p; break; /* top */
    case 16: y = p; break; /* bottom */
    case 32: /* vertical center */
        y = p;
        dest.top = (1.0f - p) * h * 0.5f + rect.top;
        break;
    case 64: /* horizontal center */
        x = p;
        dest.left = (1.0f - p) * w * 0.5f + rect.left;
        break;
    default:
        break;
    }
    dest.right = x * w + dest.left;
    dest.bottom = y * h + dest.top;
    if (dest.right < dest.left) {
        float t = dest.right;
        dest.right = dest.left;
        dest.left = t;
    }
    if (dest.bottom < dest.top) {
        float t = dest.top;
        dest.top = dest.bottom;
        dest.bottom = t;
    }
    if (stretch) {
        entity->flags &= ~(uint32_t)CK_2DENTITY_USESRCRECT;
    } else {
        float image_w = 1.0f, image_h = 1.0f;
        nmo_world_row_t object_row;
        bool object_found = nmo_world_resolve(engine->world, target, &object_row);
        eng_texture_t *bitmap = object_found && object_row.class_id == NMO_CID_SPRITE
                                    ? eng_texture(engine, target) : NULL;
        int32_t bw = 0, bh = 0;
        if (bitmap != NULL) {
            eng_bitmap_size(engine, bitmap, &bw, &bh);
            image_w = (float)bw, image_h = (float)bh;
        }
        nmo_rect_t source = {0.0f, 0.0f, 0.0f, 0.0f};
        if (orientation & 32) {
            source.top = (1.0f - y) * image_h * 0.5f;
        }
        if (orientation & 64) {
            source.left = (1.0f - x) * image_w * 0.5f;
        }
        if (orientation & 1) {
            source.left += (1.0f - x) * image_w * 0.5f;
            source.top += (1.0f - y) * image_h * 0.5f;
        }
        source.right = fabsf(x) * image_w + source.left;
        source.bottom = fabsf(y) * image_h + source.top;
        entity->flags |= CK_2DENTITY_USESRCRECT;
        entity->source = source;
    }
    if (entity->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) {
        eng_2d_set_homogeneous_rect(engine, target, dest, false);
    } else {
        eng_2d_set_rect(engine, target, dest, false);
    }
}

/* A sprite (a 2D entity with a bitmap) loads an image and takes its size */
bool nmo_engine_sprite_load_image(nmo_engine_t *engine, nmo_object_id_t sprite,
    const char *name, int32_t slot)
{
    if (engine == NULL || nmo_world_class(engine->world, sprite) != NMO_CID_SPRITE ||
        !nmo_engine_bitmap_load(engine, sprite, name, slot)) return false;
    eng_texture_t *bitmap = eng_texture(engine, sprite);
    if (bitmap == NULL) return false;
    const eng_surface_t *image = eng_texture_surface(engine, bitmap, slot);
    if (image == NULL) return false;
    float width = (float)image->width, height = (float)image->height;
    eng_2d_set_size(engine, sprite, width, height, false, false);
    eng_2d_t *entity = eng_2d_entity(engine, sprite);
    if (slot == 0 && entity != NULL) entity->source = (nmo_rect_t){0.0f, 0.0f, width, height};
    return true;
}
