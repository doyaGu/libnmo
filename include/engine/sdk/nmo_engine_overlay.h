/** @file nmo_engine_overlay.h Screen-space geometry and drawing. */

#ifndef NMO_ENGINE_OVERLAY_H
#define NMO_ENGINE_OVERLAY_H

#include "engine/sdk/nmo_engine_block.h"
#include "engine/nmo_engine_render.h"

#define NMO_ENGINE_OVERLAY_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_OVERLAY_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Read the rectangle in screen pixels. A null output checks for the entity alone. */
NMO_API bool nmo_engine_entity2d_rect(nmo_engine_t *engine, nmo_object_id_t entity, nmo_rect_t *out);
/** Set the rectangle in screen pixels. Children move with the entity. */
NMO_API bool nmo_engine_entity2d_set_rect(nmo_engine_t *engine, nmo_object_id_t entity, nmo_rect_t rect);
/** Move the entity in screen pixels, preserving its size. */
NMO_API bool nmo_engine_entity2d_set_position(nmo_engine_t *engine, nmo_object_id_t entity, float x, float y);
/** Resize the entity in screen pixels, preserving its top-left position. */
NMO_API bool nmo_engine_entity2d_set_size(nmo_engine_t *engine, nmo_object_id_t entity,
    float width, float height);
/** Reparent a 2D entity. Parent 0 detaches it. */
NMO_API bool nmo_engine_entity2d_set_parent(nmo_engine_t *engine, nmo_object_id_t entity,
    nmo_object_id_t parent);
/** Set the entity's 2D draw order. */
NMO_API bool nmo_engine_entity2d_set_z_order(nmo_engine_t *engine, nmo_object_id_t entity,
    int32_t order);
NMO_API void nmo_engine_object_set_visible(nmo_engine_t *engine, nmo_object_id_t object, bool visible);
NMO_API void nmo_engine_entity_set_pickable(nmo_engine_t *engine, nmo_object_id_t entity, bool pickable);
/** Read the selected display mode's rectangle in pixels. */
NMO_API nmo_rect_t nmo_engine_screen_rect(const nmo_engine_t *engine);
/** Project a curve sample and return its depth in the selected camera's space. */
NMO_API bool nmo_engine_curve_project(nmo_engine_t *engine, nmo_object_id_t curve, float step,
    nmo_vector_t *screen, float *camera_depth);

NMO_API uint32_t nmo_engine_render_options(nmo_engine_t *engine);
/** Queue an additional view, replacing an undrawn request by the same block. */
NMO_API void nmo_engine_block_request_view(nmo_engine_block_t *block, nmo_object_id_t camera,
    nmo_rect_t region, uint32_t options, bool over_2d);
/** Set the view rectangle, or restore the whole screen and camera ratio with NULL. */
NMO_API void nmo_engine_render_resize_view(nmo_engine_t *engine, const nmo_rect_t *region);

/** Borrow the current sprite surface until the next engine call. */
NMO_API bool nmo_engine_sprite_image(nmo_engine_t *engine, nmo_object_id_t sprite, nmo_engine_image_t *out);
/** Set the selected sprite columns, then invalidate the image once. */
NMO_API void nmo_engine_sprite_paint_columns(nmo_engine_t *engine, nmo_object_id_t sprite,
    const int32_t *columns, size_t count, int32_t height, uint32_t argb);
/** Draw a sprite using the given source and destination rectangles. */
NMO_API void nmo_engine_render_sprite_region(nmo_engine_t *engine, nmo_object_id_t sprite,
    nmo_rect_t source, nmo_rect_t destination, float width, float height);
/** Hide the sprite, clear its source rectangle override and reset its rectangle to the image size. */
NMO_API void nmo_engine_sprite_reset_region(nmo_engine_t *engine, nmo_object_id_t sprite);

/**
 * Append a quad while rendering, using screen pixels and optional texture coordinates.
 * Without a material, blend using the packed color's alpha or the force_blend flag.
 */
NMO_API void nmo_engine_render_screen_quad(nmo_engine_t *engine, const nmo_rect_t *rect,
    const nmo_rect_t *uv, nmo_object_id_t texture, nmo_object_id_t material,
    uint32_t argb, bool force_blend);
typedef struct nmo_engine_screen_rectangle {
    uint32_t in_color, border_color;
    nmo_object_id_t material;
    float border_size;
    nmo_rect_t screen, uvs;
} nmo_engine_screen_rectangle_t;
/** Queue a rectangle for the next render, after the sprites. */
NMO_API bool nmo_engine_queue_screen_rectangle(nmo_engine_t *engine,
    const nmo_engine_screen_rectangle_t *rectangle);

typedef void (*nmo_engine_overlay_draw_fn)(nmo_engine_block_t *block, float width, float height);
/** The post-sprite lanes after queued rectangles, in draw order. */
typedef enum nmo_engine_overlay_lane {
    NMO_ENGINE_OVERLAY_TEXT,
    NMO_ENGINE_OVERLAY_CURSOR
} nmo_engine_overlay_lane_t;
/**
 * Register a live draw callback by block. A null callback removes the entry.
 * Cursor entries expire after the main pass. Callback code must remain loaded
 * while the engine or any of its checkpoints can use the registration.
 */
NMO_API bool nmo_engine_block_set_overlay(nmo_engine_block_t *block, nmo_engine_overlay_lane_t lane,
    nmo_engine_overlay_draw_fn draw);

typedef struct nmo_engine_view_tint {
    uint32_t argb;
    bool additive;
} nmo_engine_view_tint_t;

typedef nmo_engine_view_tint_t (*nmo_engine_view_tint_fn)(nmo_engine_block_t *block);

/** Install the camera tint queue in post-render order. */
NMO_API nmo_status_t nmo_engine_view_tints_register(nmo_engine_t *engine);
/**
 * Queue a full-view tint for the next post-render phase, in submission order.
 * Read the tint only when the pass uses the block's target camera. Each request
 * expires after that phase. Keep the callback loaded while the engine or any
 * of its checkpoints can use the request.
 */
NMO_API bool nmo_engine_block_queue_view_tint(nmo_engine_block_t *block, nmo_engine_view_tint_fn tint);

NMO_API void nmo_engine_object_show_hierarchy(nmo_engine_t *engine, nmo_object_id_t object, bool visible);
NMO_API void nmo_engine_object_hide_hierarchy(nmo_engine_t *engine, nmo_object_id_t object);
NMO_API bool nmo_engine_entity2d_flags(nmo_engine_t *engine, nmo_object_id_t id, uint32_t *flags);
NMO_API void nmo_engine_entity2d_set_material(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t material);
NMO_API void nmo_engine_entity2d_place(nmo_engine_t *engine, nmo_object_id_t id, float x, float y,
                               bool homogeneous, nmo_object_id_t relative_to);
NMO_API void nmo_engine_entity2d_resize(nmo_engine_t *engine, nmo_object_id_t id, float x, float y, bool homogeneous);
NMO_API void nmo_engine_entity2d_set_source_rect(nmo_engine_t *engine, nmo_object_id_t id, nmo_rect_t rect);
NMO_API void nmo_engine_entity2d_set_background(nmo_engine_t *engine, nmo_object_id_t id, bool background);
NMO_API void nmo_engine_entity2d_set_flag(nmo_engine_t *engine, nmo_object_id_t id, uint32_t flag, bool on);

typedef struct nmo_engine_sprite_rect_desc {
    bool has_position;
    bool has_size;
    bool has_uv;
    float position[2];
    float size[2];
    nmo_rect_t uv;
} nmo_engine_sprite_rect_desc_t;

NMO_API bool nmo_engine_entity2d_exists(const nmo_engine_t *engine, nmo_object_id_t entity);
NMO_API bool nmo_engine_entity2d_source_rect(nmo_engine_t *engine, nmo_object_id_t entity, nmo_rect_t *out);
NMO_API bool nmo_engine_apply_sprite_rect(nmo_engine_t *engine, nmo_object_id_t entity,
    const nmo_engine_sprite_rect_desc_t *desc);
NMO_API void nmo_engine_sprite3d_set_offset(nmo_engine_t *engine, nmo_object_id_t sprite, nmo_vector2_t offset);
NMO_API void nmo_engine_sprite3d_set_uv_rect(nmo_engine_t *engine, nmo_object_id_t sprite, nmo_rect_t rect);

/** Read the rectangle in the entity's current coordinate mode. */
NMO_API bool nmo_engine_entity2d_layout_rect(nmo_engine_t *engine, nmo_object_id_t target, nmo_rect_t *out);
/** Set the fill rectangle and source crop from the original layout rectangle. */
NMO_API void nmo_engine_entity2d_fill_rect(nmo_engine_t *engine, nmo_object_id_t target, nmo_rect_t rect,
    float progress, int32_t orientation, bool stretch);

#ifdef __cplusplus
}
#endif
#endif
