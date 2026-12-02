/** @file overlays.c Screen-space filters and sprite overlays. */

#include "effects_internal.h"

void eng_visuals_draw_filters(nmo_engine_t *engine, const visuals_t *visuals, float width, float height)
{
    for (size_t i = 0; i < visuals->filters.count; i++) {
        nmo_engine_block_t handle = {engine, NMO_ARRAY_DATA(int32_t, &visuals->filters)[i]};
        nmo_engine_draw_t *draw = eng_render_add_draw(engine);
        if (draw == NULL) {
            return;
        }
        const nmo_engine_screen_filter_params_t params = visuals->callbacks->screen_filter(&handle);
        memset(draw, 0, sizeof(*draw));
        draw->kind = NMO_ENGINE_DRAW_QUAD;
        draw->rect[2] = width;
        draw->rect[3] = height;
        draw->uv[2] = draw->uv[3] = 1.0f;
        draw->texture = params.texture;
        uint32_t argb = 0;
        for (int c = 0; c < 4; c++) {
            float v = params.tint[c] < 0.0f ? 0.0f : params.tint[c] > 1.0f ? 1.0f : params.tint[c];
            argb |= (uint32_t)(v * 255.0f + 0.5f) << (c == 3 ? 24 : 16 - 8 * c);
        }
        draw->color = draw->color2 = argb;
        const nmo_color_t additional = {params.additional_color[0], params.additional_color[1],
                                        params.additional_color[2], params.additional_color[3]};
        draw->specular = nmo_color_to_argb32_truncated(&additional);
        draw->blend = true;
        draw->source_blend = params.source_blend;
        draw->dest_blend = params.dest_blend;
        draw->nearest = params.nearest;
    }
}

static void restore_initial_size(nmo_engine_t *engine, nmo_object_id_t sprite)
{
    eng_texture_t *bitmap = eng_texture(engine, sprite);
    int32_t w = 0, h = 0;
    if (bitmap != NULL && eng_2d(engine, sprite) != NULL) {
        eng_bitmap_size(engine, bitmap, &w, &h);
        nmo_2dentity_state_t *entity = eng_2d_mut(engine, sprite);
        entity->rect.right = entity->rect.left + (float)w;
        entity->rect.bottom = entity->rect.top + (float)h;
    }
}

static void use_source_rect(nmo_engine_t *engine, nmo_object_id_t id, bool use)
{
    const nmo_2dentity_state_t *entity = eng_2d(engine, id);
    if (entity != NULL) {
        eng_2d_set_flags(engine, id, use ? entity->flags | CK_2DENTITY_USESRCRECT
                                         : entity->flags & ~(uint32_t)CK_2DENTITY_USESRCRECT);
    }
}

static void render_shown(nmo_engine_t *engine, nmo_object_id_t id, float width, float height)
{
    eng_show(engine, id, 1);
    eng_render_2d_entity(engine, id, width, height);
    eng_show(engine, id, 0);
}

void eng_visuals_draw_bar(nmo_engine_t *engine, int32_t node, float width, float height)
{
    nmo_engine_block_t handle = {engine, node};
    const nmo_engine_progress_bar_params_t params = eng_visuals_state(engine)->callbacks->progress_bar(&handle);
    nmo_object_id_t full = params.full, empty = params.empty;
    int32_t x = params.x, y = params.y;
    float p = params.fraction;
    p = p < 0.0f ? 0.0f : p > 1.0f ? 1.0f : p;
    eng_texture_t *bitmap = full != 0 ? eng_texture(engine, full) : NULL;
    if (bitmap != NULL) {
        int32_t sw = 0, sh = 0;
        eng_bitmap_size(engine, bitmap, &sw, &sh);
        float shown = (float)(int)(int64_t)((double)sw * (double)p);
        eng_2d_set_source(engine, full, (nmo_rect_t){0.0f, 0.0f, shown, (float)sh});
        use_source_rect(engine, full, true);
        eng_2d_set_rect(engine, full, (nmo_rect_t){(float)x, (float)y, (float)x + shown, (float)(y + sh)}, false);
    }
    if (eng_2d(engine, empty) != NULL) {
        eng_show(engine, empty, 1);
        restore_initial_size(engine, empty);
        use_source_rect(engine, empty, false);
        eng_2d_set_position(engine, empty, (float)x, (float)y, false, false, 0);
        eng_render_2d_entity(engine, empty, width, height);
        eng_show(engine, empty, 0);
    }
    if (bitmap != NULL) {
        render_shown(engine, full, width, height);
    }
}

void eng_visuals_draw_score(nmo_engine_t *engine, int32_t node, float width, float height)
{
    nmo_engine_block_t handle = {engine, node};
    const nmo_engine_sprite_score_params_t params = eng_visuals_state(engine)->callbacks->sprite_score(&handle);
    int32_t score = params.score < 0 ? 0 : params.score;
    int32_t x = params.x, y = params.y;
    char *digits = nmo_alloc_printf(engine->host_allocator, "%d", score);
    for (size_t i = 0; digits != NULL && digits[i] != '\0'; i++) {
        int digit = digits[i] - '0';
        nmo_object_id_t sprite = (digit >= 0 && digit < 10) ? params.digits[digit] : 0;
        if (eng_2d(engine, sprite) == NULL) {
            break;
        }
        eng_2d_set_position(engine, sprite, (float)x, (float)y, false, false, 0);
        eng_render_2d_entity(engine, sprite, width, height);
        const nmo_2dentity_state_t *entity = eng_2d(engine, sprite);
        if (entity == NULL) {
            break;
        }
        x += (int32_t)(int64_t)(entity->rect.right - entity->rect.left);
    }
    eng_storage_free(engine->host_allocator, digits);
}

void eng_visuals_draw_global_blur(nmo_engine_t *engine, int32_t node, float width, float height)
{
    nmo_engine_block_t handle = {engine, node};
    nmo_object_id_t material_id = eng_visuals_state(engine)->callbacks->background_blur(&handle);
    const nmo_material_state_t *material = eng_material(engine, material_id);
    float color[4];
    nmo_object_id_t texture;
    if (material != NULL) {
        memcpy(color, &material->diffuse, sizeof(color));
        texture = eng_material_texture(engine, material_id);
    } else { /* the background material */
        uint32_t argb = 0;
        eng_render_background(engine, &argb, &texture);
        color[0] = (float)((argb >> 16) & 0xFF) / 255.0f;
        color[1] = (float)((argb >> 8) & 0xFF) / 255.0f;
        color[2] = (float)(argb & 0xFF) / 255.0f;
    }
    color[3] = (float)(eng_random_u15(engine) & 0x3FFu) * 0.00019999999f + 0.0099999998f;
    nmo_engine_draw_t *draw = eng_render_push(engine);
    if (draw == NULL) {
        return;
    }
    draw->kind = NMO_ENGINE_DRAW_QUAD;
    draw->background = true; /* before the 3D, without Z */
    draw->rect[2] = width;
    draw->rect[3] = height;
    draw->uv[2] = draw->uv[3] = 1.0f;
    draw->texture = texture;
    const nmo_color_t tint = {color[0], color[1], color[2], color[3]};
    draw->color = draw->color2 = nmo_color_to_argb32_truncated(&tint);
    draw->blend = true;
    draw->source_blend = VXBLEND_SRCALPHA;
    draw->dest_blend = VXBLEND_INVSRCALPHA;
}
