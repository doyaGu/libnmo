/**
 * @file overlay.c
 * @brief Screen-space geometry and drawing.
 */

#include "../../engine_internal.h"
#include "context.h"
#include "engine/sdk/nmo_engine_overlay.h"

#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"

#include <math.h>

void nmo_engine_object_set_visible(nmo_engine_t *engine, nmo_object_id_t id, bool visible)
{
    if (engine != NULL) eng_show(engine, id, visible ? 1 : 0);
}

nmo_rect_t nmo_engine_screen_rect(const nmo_engine_t *engine)
{
    int32_t width = 0, height = 0;
    nmo_engine_screen_mode_info(nmo_engine_screen_mode(engine), &width, &height, NULL);
    return (nmo_rect_t){0.0f, 0.0f, (float)width, (float)height};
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
    nmo_array_t /* view_tint_request_t */ requests;
} view_tints_t;

static void render_view_tints(nmo_engine_t *engine, void *state, eng_render_stage_t stage,
                             const eng_render_args_t *args)
{
    if (stage != ENG_RENDER_OVERLAY) return;
    eng_render_t *render = eng_render_state(engine);
    view_tints_t *tints = state;
    if (render == NULL) {
        tints->requests.count = 0;
        return;
    }
    for (size_t i = 0; i < tints->requests.count; ++i) {
        const view_tint_request_t request = NMO_ARRAY_DATA(view_tint_request_t, &tints->requests)[i];
        nmo_engine_block_t block = {engine, request.node};
        if (render->camera == 0 || nmo_engine_block_target(&block) != render->camera) {
            continue;
        }
        const nmo_engine_view_tint_t tint = request.tint(&block);
        nmo_engine_draw_t *draw;
        if (!NMO_ARRAY_PUSH(&render->draws, engine->world_allocator, draw)) break;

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
    (void)engine;
    view_tints_t *tints = state;
    nmo_array_dispose(&tints->requests);
}

static const eng_manager_desc_t view_tint_manager = {
    .name = "Camera Color Filter",
    .state_size = sizeof(view_tints_t),
    .slot = ENG_MANAGER_SLOT_VIEW_TINT,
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
    view_tints_t *tints = eng_manager_slot_state(engine, ENG_MANAGER_SLOT_VIEW_TINT);
    view_tint_request_t *request;
    if (tints == NULL || !NMO_ARRAY_PUSH(&tints->requests, engine->world_allocator, request)) return false;
    *request = (view_tint_request_t){.node = block->node, .tint = tint};
    return true;
}

void nmo_engine_object_hide_hierarchy(nmo_engine_t *engine, nmo_object_id_t object)
{
    if (engine != NULL) (void)eng_show(engine, object, 2);
}

