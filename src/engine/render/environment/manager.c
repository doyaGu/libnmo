/** @file manager.c Scene effect scheduling and region ownership. */

#include "environment_internal.h"

static void scene_effects_destroy(nmo_engine_t *engine, void *state)
{
    (void)engine;
    scene_effects_t *effects = state;
    nmo_array_dispose(&effects->prisms);
    nmo_array_dispose(&effects->floor_shadows);
    nmo_array_dispose(&effects->floor_projections);
}

static void scene_effects_render(nmo_engine_t *engine, void *state, eng_render_stage_t stage,
                                 const eng_render_args_t *args)
{
    scene_effects_t *effects = state;
    if (stage == ENG_RENDER_PREPARE) {
        eng_scene_update_floor_shadows(engine, effects);
        eng_scene_update_floor_projections(engine, effects);
    } else if (stage == ENG_RENDER_BACKGROUND) {
        eng_scene_draw_prisms(engine, effects, args->view);
    }
}

#ifdef NMO_COW_ENABLED
static void visit_floor_shadows(const nmo_engine_t *engine, const void *state, eng_transfer_visitor_t *v)
{
    (void)engine;
    const scene_effects_t *effects = state;
    const scene_floor_shadow_t *items = NMO_ARRAY_DATA(scene_floor_shadow_t, &effects->floor_shadows);
    for (size_t i = 0; i < effects->floor_shadows.count; ++i)
        v->visit(v, &items[i], offsetof(scene_floor_shadow_t, read));
}
#endif

static const eng_manager_desc_t scene_effects_manager = {
#ifdef NMO_COW_ENABLED
    .visit_transfer = visit_floor_shadows,
#endif
    .name = "Scene Effects",
    .state_size = sizeof(scene_effects_t),
    .slot = ENG_MANAGER_SLOT_SCENE_EFFECTS,
    .destroy = scene_effects_destroy,
    .render = scene_effects_render,
};

scene_effects_t *eng_scene_effects(nmo_engine_t *engine)
{
    return eng_manager_slot_state(engine, ENG_MANAGER_SLOT_SCENE_EFFECTS);
}

nmo_status_t nmo_engine_scene_effects_register(nmo_engine_t *engine)
{
    return eng_add_manager(engine, &scene_effects_manager, NULL);
}
