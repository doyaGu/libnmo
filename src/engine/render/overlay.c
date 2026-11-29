/**
 * @file render_overlay.c
 * @brief Screen-space geometry and drawing.
 */

#include "../engine_internal.h"
#include "engine/nmo_engine_overlay.h"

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

void nmo_engine_object_set_visible(nmo_engine_t *engine, nmo_object_id_t id, bool visible)
{
    if (engine != NULL) eng_show(engine, id, visible ? 1 : 0);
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

nmo_rect_t nmo_engine_screen_rect(const nmo_engine_t *engine)
{
    int32_t width = 0, height = 0;
    nmo_engine_screen_mode_info(nmo_engine_screen_mode(engine), &width, &height, NULL);
    return (nmo_rect_t){0.0f, 0.0f, (float)width, (float)height};
}

bool nmo_engine_curve_project(nmo_engine_t *engine, nmo_object_id_t curve, float step,
    nmo_vector_t *screen, float *camera_depth)
{
    if (engine == NULL || screen == NULL || camera_depth == NULL) return false;
    int32_t entity = eng_entity_index(engine, curve);
    if (entity < 0) return false;
    int32_t camera = eng_entity_index(engine, engine->render.camera);
    nmo_vector_t local = {0}, world, in_camera;
    eng_curve_local_position(engine, curve, step, &local);
    eng_entity_transform(engine, entity, &world, &local, -1);
    eng_render_project(engine, &world, screen);
    eng_entity_transform(engine, entity, &in_camera, &local, camera);
    *camera_depth = in_camera.z;
    return true;
}

uint32_t nmo_engine_render_options(nmo_engine_t *engine)
{
    return engine != NULL ? eng_render_settings(engine)->render_options : 0;
}

void nmo_engine_block_request_view(nmo_engine_block_t *block, nmo_object_id_t camera,
    nmo_rect_t rect, uint32_t options, bool over_2d)
{
    if (block == NULL) return;
    const eng_view_request_t request = {block->node, camera, rect, options, over_2d};
    eng_render_request_view(block->engine, &request);
}

void nmo_engine_render_resize_view(nmo_engine_t *engine, const nmo_rect_t *region)
{
    if (engine == NULL) return;
    eng_render_t *render = eng_render_settings(engine);
    if (region != NULL) {
        eng_render_set_view_rect(engine, region);
        render->render_options &= ~(uint32_t)CK_RENDER_USECAMERARATIO;
    } else {
        const nmo_rect_t screen = nmo_engine_screen_rect(engine);
        eng_render_set_view_rect(engine, &screen);
        render->render_options |= CK_RENDER_USECAMERARATIO;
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

void nmo_engine_render_screen_quad(nmo_engine_t *engine, const nmo_rect_t *rect, const nmo_rect_t *uv,
                                   nmo_object_id_t texture, nmo_object_id_t material,
                                   uint32_t color, bool force_blend)
{
    nmo_engine_draw_t *draw = eng_render_push(engine);
    if (draw == NULL) {
        return;
    }
    draw->kind = NMO_ENGINE_DRAW_QUAD;
    draw->rect[0] = rect->left;
    draw->rect[1] = rect->top;
    draw->rect[2] = rect->right;
    draw->rect[3] = rect->bottom;
    if (uv != NULL) {
        draw->uv[0] = uv->left;
        draw->uv[1] = uv->top;
        draw->uv[2] = uv->right;
        draw->uv[3] = uv->bottom;
    }
    draw->texture = texture;
    draw->material = material;
    draw->color = color;
    draw->color2 = color;
    if (material == 0) {
        bool blend = force_blend || (color & 0xFF000000u) != 0xFF000000u;
        draw->blend = blend;
        draw->source_blend = blend ? VXBLEND_SRCALPHA : VXBLEND_ONE;
        draw->dest_blend = blend ? VXBLEND_INVSRCALPHA : VXBLEND_ZERO;
    }
}

typedef struct view_tint_request {
    int32_t node;
    nmo_engine_view_tint_fn tint;
} view_tint_request_t;

typedef struct view_tints {
    ENG_VEC(view_tint_request_t) requests;
} view_tints_t;

static void render_view_tints(nmo_engine_t *engine, void *state, eng_render_stage_t stage,
                             const eng_render_args_t *args)
{
    if (stage != ENG_RENDER_OVERLAY) return;
    view_tints_t *tints = state;
    for (size_t i = 0; i < tints->requests.count; ++i) {
        const view_tint_request_t request = tints->requests.data[i];
        nmo_engine_block_t block = {engine, request.node};
        if (engine->render.camera == 0 || nmo_engine_block_target(&block) != engine->render.camera) {
            continue;
        }
        const nmo_engine_view_tint_t tint = request.tint(&block);
        nmo_engine_draw_t *draw;
        if (!ENG_RUNTIME_PUSH(engine, engine->render.draws, draw)) break;

        /* The tint covers the whole pass and bypasses depth and stencil tests. */
        *draw = (nmo_engine_draw_t){
            .kind = NMO_ENGINE_DRAW_QUAD,
            .rect = {0.0f, 0.0f, args->width, args->height},
            .color = tint.argb,
            .color2 = tint.argb,
            .blend = true,
            .source_blend = tint.additive ? VXBLEND_ONE : VXBLEND_SRCALPHA,
            .dest_blend = tint.additive ? VXBLEND_ONE : VXBLEND_INVSRCALPHA,
        };
    }
    tints->requests.count = 0;
}

static void destroy_view_tints(nmo_engine_t *engine, void *state)
{
    view_tints_t *tints = state;
    eng_storage_free(engine->region_storage, tints->requests.data);
}

static const eng_manager_desc_t view_tint_manager = {
    .name = "Camera Color Filter",
    .state_size = sizeof(view_tints_t),
    .destroy = destroy_view_tints,
    .render = render_view_tints,
};

nmo_status_t nmo_engine_view_tints_register(nmo_engine_t *engine)
{
    return eng_add_manager(engine, &view_tint_manager, NULL);
}

bool nmo_engine_block_queue_view_tint(nmo_engine_block_t *block, nmo_engine_view_tint_fn tint)
{
    if (block == NULL || tint == NULL) return false;
    nmo_engine_t *engine = block->engine;
    view_tints_t *tints = eng_manager_state(engine, &view_tint_manager);
    view_tint_request_t *request;
    if (tints == NULL || !ENG_RUNTIME_PUSH(engine, tints->requests, request)) return false;
    *request = (view_tint_request_t){.node = block->node, .tint = tint};
    return true;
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
    for (size_t i = 0; i < engine->render.entities_2d.count; i++) {
        const eng_2d_t *child = &engine->render.entities_2d.data[i];
        if (child->parent == id && !child->destroyed) {
            show_hierarchy(engine, child->id, show);
        }
    }
}

void nmo_engine_object_show_hierarchy(nmo_engine_t *engine, nmo_object_id_t object, bool visible)
{
    show_hierarchy(engine, object, visible ? 1 : 0);
}

void nmo_engine_object_hide_hierarchy(nmo_engine_t *engine, nmo_object_id_t object)
{
    eng_show(engine, object, 2);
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
        nmo_object_t *object = eng_find_object(engine, target);
        eng_texture_t *bitmap = object != NULL && nmo_object_get_class_id(object) == NMO_CID_SPRITE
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
