/** @file manager.c Render effect staging and lifetime. */

#include "effects_internal.h"

static void visuals_destroy(nmo_engine_t *engine, void *state);
static void visuals_render(nmo_engine_t *engine, void *state, eng_render_stage_t stage,
                           const eng_render_args_t *args);

static const eng_manager_desc_t visuals_manager = {
    .name = "Visuals Render",
    .state_size = sizeof(visuals_t),
    .slot = ENG_MANAGER_SLOT_VISUALS,
    .destroy = visuals_destroy,
    .render = visuals_render,
};

visuals_t *eng_visuals_state(nmo_engine_t *engine)
{
    return (visuals_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_VISUALS);
}

static void node_drawn(nmo_engine_t *engine, nmo_array_t *list, int32_t node, bool drawn)
{
    int32_t *nodes = NMO_ARRAY_DATA(int32_t, list);
    for (size_t i = 0; i < list->count; i++) {
        if (nodes[i] == node) {
            if (!drawn) {
                nodes[i] = nodes[--list->count];
            }
            return;
        }
    }
    int32_t *slot = NULL;
    if (drawn && NMO_ARRAY_PUSH(list, engine->world_allocator, slot)) {
        *slot = node;
    }
}

static void callback_drawn(nmo_engine_t *engine, nmo_array_t *list, int32_t node, nmo_object_id_t target, bool drawn)
{
    visuals_callback_t *callbacks = NMO_ARRAY_DATA(visuals_callback_t, list);
    for (size_t i = 0; i < list->count; i++) {
        if (callbacks[i].node == node && callbacks[i].target == target) {
            if (!drawn) {
                callbacks[i] = callbacks[--list->count];
            }
            return;
        }
    }
    visuals_callback_t *slot = NULL;
    if (drawn && NMO_ARRAY_PUSH(list, engine->world_allocator, slot)) {
        slot->node = node;
        slot->target = target;
    }
}

nmo_status_t nmo_engine_render_effects_register(nmo_engine_t *engine,
    const nmo_engine_render_effect_callbacks_t *callbacks)
{
    if (callbacks == NULL || callbacks->screen_filter == NULL || callbacks->progress_bar == NULL ||
        callbacks->sprite_score == NULL || callbacks->background_blur == NULL || callbacks->curve == NULL ||
        callbacks->object_info.show_box == NULL || callbacks->object_info.read_box == NULL ||
        callbacks->object_info.read_box_color == NULL || callbacks->object_info.show_normals == NULL ||
        callbacks->object_info.read_normals == NULL || callbacks->object_info.show_sphere == NULL ||
        callbacks->object_info.read_sphere_color == NULL || callbacks->marks_depth_bias == NULL ||
        callbacks->vertex_sprites.read_config == NULL || callbacks->vertex_sprites.read_size == NULL ||
        callbacks->vertex_sprites.read_fog == NULL || callbacks->reflection == NULL ||
        callbacks->planar_shadow == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    void *state = NULL;
    nmo_status_t status = eng_add_manager(engine, &visuals_manager, &state);
    if (status == NMO_OK) {
        ((visuals_t *)state)->callbacks = callbacks;
    }
    return status;
}

void nmo_engine_block_show_filter(nmo_engine_block_t *block, bool drawn)
{
    nmo_engine_t *engine = block->engine;
    node_drawn(engine, &eng_visuals_state(engine)->filters, block->node, drawn);
}

void nmo_engine_block_show_progress(nmo_engine_block_t *block, bool drawn)
{
    nmo_engine_t *engine = block->engine;
    node_drawn(engine, &eng_visuals_state(engine)->bars, block->node, drawn);
}

void nmo_engine_block_show_score(nmo_engine_block_t *block, bool drawn)
{
    nmo_engine_t *engine = block->engine;
    node_drawn(engine, &eng_visuals_state(engine)->scores, block->node, drawn);
}

void nmo_engine_block_queue_curve(nmo_engine_block_t *block, nmo_object_id_t target, bool drawn)
{
    nmo_engine_t *engine = block->engine;
    callback_drawn(engine, &eng_visuals_state(engine)->curves, block->node, target, drawn);
}

void nmo_engine_block_queue_object_info(nmo_engine_block_t *block)
{
    nmo_engine_t *engine = block->engine;
    callback_drawn(engine, &eng_visuals_state(engine)->infos, block->node, 0, true);
}

void nmo_engine_block_queue_marks(nmo_engine_block_t *block)
{
    nmo_engine_t *engine = block->engine;
    callback_drawn(engine, &eng_visuals_state(engine)->marks, block->node, 0, true);
}

void nmo_engine_block_show_background_blur(nmo_engine_block_t *block, bool drawn)
{
    nmo_engine_t *engine = block->engine;
    nmo_engine_render_clear_background(engine, !drawn);
    node_drawn(engine, &eng_visuals_state(engine)->global_blurs, block->node, drawn);
}

bool eng_visuals_request_pass(nmo_engine_t *engine, const visuals_pass_request_t *request)
{
    visuals_t *visuals = eng_visuals_state(engine);
    if (visuals->passes.count > 0 && NMO_ARRAY_DATA(struct visuals_pass_request, &visuals->passes)[0].frame != engine->frame) {
        visuals->passes.count = 0; /* asked in a frame no render followed */
    }
    visuals_pass_request_t *slot = NULL;
    if (!NMO_ARRAY_PUSH(&visuals->passes, engine->world_allocator, slot)) {
        return false;
    }
    *slot = *request;
    slot->frame = engine->frame;
    return true;
}

static void visuals_render(nmo_engine_t *engine, void *state, eng_render_stage_t stage,
                           const eng_render_args_t *args)
{
    visuals_t *visuals = (visuals_t *)state;
    if (stage == ENG_RENDER_PASSES) {
        for (size_t i = 0; i < visuals->passes.count; i++) {
            visuals_pass_request_t request = NMO_ARRAY_DATA(struct visuals_pass_request, &visuals->passes)[i];
            if (request.shadow) {
                eng_visuals_shadow_caster_pass(engine, request.node);
            } else {
                eng_render_scene_pass(engine, request.texture, request.slot, &request.view);
            }
        }
        visuals->passes.count = 0;
        return;
    }
    if (stage == ENG_RENDER_PRE) {
        for (size_t i = 0; i < visuals->global_blurs.count; i++) {
            eng_visuals_draw_global_blur(engine, NMO_ARRAY_DATA(int32_t, &visuals->global_blurs)[i], args->width, args->height);
        }
        return;
    }
    if (stage == ENG_RENDER_SCENE) {
        for (size_t i = 0; i < visuals->curves.count; i++) {
            eng_visuals_draw_curve(engine, &NMO_ARRAY_DATA(visuals_callback_t, &visuals->curves)[i], args);
        }
        for (size_t i = 0; i < visuals->marks.count; i++) {
            eng_visuals_draw_marks(engine, &NMO_ARRAY_DATA(visuals_callback_t, &visuals->marks)[i], false);
        }
        for (size_t i = 0; i < visuals->infos.count; i++) {
            eng_visuals_draw_info(engine, NMO_ARRAY_DATA(visuals_callback_t, &visuals->infos)[i].node);
        }
        if (!args->pass) { /* temporary callbacks, the frame's */
            visuals->curves.count = 0;
            visuals->marks.count = 0;
            visuals->infos.count = 0;
        }
    } else if (stage == ENG_RENDER_OVERLAY) {
        for (size_t i = 0; i < visuals->scores.count; i++) {
            eng_visuals_draw_score(engine, NMO_ARRAY_DATA(int32_t, &visuals->scores)[i], args->width, args->height);
        }
    } else if (stage == ENG_RENDER_POST) {
        eng_visuals_draw_filters(engine, visuals, args->width, args->height);
        for (size_t i = 0; i < visuals->bars.count; i++) {
            eng_visuals_draw_bar(engine, NMO_ARRAY_DATA(int32_t, &visuals->bars)[i], args->width, args->height);
        }
    }
}

static void visuals_destroy(nmo_engine_t *engine, void *state)
{
    eng_storage_free(engine->world_allocator, ((visuals_t *)state)->filters.data);
    eng_storage_free(engine->world_allocator, ((visuals_t *)state)->bars.data);
    eng_storage_free(engine->world_allocator, ((visuals_t *)state)->scores.data);
    eng_storage_free(engine->world_allocator, ((visuals_t *)state)->curves.data);
    eng_storage_free(engine->world_allocator, ((visuals_t *)state)->infos.data);
    eng_storage_free(engine->world_allocator, ((visuals_t *)state)->shadows.data);
    for (size_t i = 0; i < ((visuals_t *)state)->mark_systems.count; i++) {
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(visuals_marks_t, &((visuals_t *)state)->mark_systems)[i].pool);
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(visuals_marks_t, &((visuals_t *)state)->mark_systems)[i].lists.data);
    }
    eng_storage_free(engine->world_allocator, ((visuals_t *)state)->mark_systems.data);
    eng_storage_free(engine->world_allocator, ((visuals_t *)state)->marks.data);
    eng_storage_free(engine->world_allocator, ((visuals_t *)state)->blurs.data);
    eng_storage_free(engine->world_allocator, ((visuals_t *)state)->passes.data);
    eng_storage_free(engine->world_allocator, ((visuals_t *)state)->casters.data);
    eng_storage_free(engine->world_allocator, ((visuals_t *)state)->global_blurs.data);
}
