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

static void node_drawn(nmo_engine_t *engine, node_list_t *list, int32_t node, bool drawn)
{
    for (size_t i = 0; i < list->count; i++) {
        if (list->data[i] == node) {
            if (!drawn) {
                list->data[i] = list->data[--list->count];
            }
            return;
        }
    }
    int32_t *slot = NULL;
    if (drawn && ENG_RUNTIME_PUSH(engine, *list, slot)) {
        *slot = node;
    }
}

static void callback_drawn(nmo_engine_t *engine, callback_list_t *list, int32_t node, nmo_object_id_t target, bool drawn)
{
    for (size_t i = 0; i < list->count; i++) {
        if (list->data[i].node == node && list->data[i].target == target) {
            if (!drawn) {
                list->data[i] = list->data[--list->count];
            }
            return;
        }
    }
    visuals_callback_t *slot = NULL;
    if (drawn && ENG_RUNTIME_PUSH(engine, *list, slot)) {
        slot->node = node;
        slot->target = target;
    }
}

nmo_status_t nmo_engine_render_effects_register(nmo_engine_t *engine, const nmo_engine_render_effect_ports_t *ports)
{
    if (ports == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    void *state = NULL;
    nmo_status_t status = eng_add_manager(engine, &visuals_manager, &state);
    if (status == NMO_OK) {
        ((visuals_t *)state)->ports = *ports;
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
    if (visuals->passes.count > 0 && visuals->passes.data[0].frame != engine->frame) {
        visuals->passes.count = 0; /* asked in a frame no render followed */
    }
    visuals_pass_request_t *slot = NULL;
    if (!ENG_RUNTIME_PUSH(engine, visuals->passes, slot)) {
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
            visuals_pass_request_t request = visuals->passes.data[i];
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
            eng_visuals_draw_global_blur(engine, visuals->global_blurs.data[i], args->width, args->height);
        }
        return;
    }
    if (stage == ENG_RENDER_SCENE) {
        for (size_t i = 0; i < visuals->curves.count; i++) {
            eng_visuals_draw_curve(engine, &visuals->curves.data[i], args);
        }
        for (size_t i = 0; i < visuals->marks.count; i++) {
            eng_visuals_draw_marks(engine, &visuals->marks.data[i], false);
        }
        for (size_t i = 0; i < visuals->infos.count; i++) {
            eng_visuals_draw_info(engine, visuals->infos.data[i].node);
        }
        if (!args->pass) { /* temporary callbacks, the frame's */
            visuals->curves.count = 0;
            visuals->marks.count = 0;
            visuals->infos.count = 0;
        }
    } else if (stage == ENG_RENDER_OVERLAY) {
        for (size_t i = 0; i < visuals->scores.count; i++) {
            eng_visuals_draw_score(engine, visuals->scores.data[i], args->width, args->height);
        }
    } else if (stage == ENG_RENDER_POST) {
        eng_visuals_draw_filters(engine, visuals, args->width, args->height);
        for (size_t i = 0; i < visuals->bars.count; i++) {
            eng_visuals_draw_bar(engine, visuals->bars.data[i], args->width, args->height);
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
        eng_storage_free(engine->world_allocator, ((visuals_t *)state)->mark_systems.data[i].pool);
        eng_storage_free(engine->world_allocator, ((visuals_t *)state)->mark_systems.data[i].lists.data);
    }
    eng_storage_free(engine->world_allocator, ((visuals_t *)state)->mark_systems.data);
    eng_storage_free(engine->world_allocator, ((visuals_t *)state)->marks.data);
    eng_storage_free(engine->world_allocator, ((visuals_t *)state)->blurs.data);
    eng_storage_free(engine->world_allocator, ((visuals_t *)state)->passes.data);
    eng_storage_free(engine->world_allocator, ((visuals_t *)state)->casters.data);
    eng_storage_free(engine->world_allocator, ((visuals_t *)state)->global_blurs.data);
}
