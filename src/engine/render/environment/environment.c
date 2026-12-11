/**
 * @file environment.c
 * @brief Live render environment settings shared by scenes and building blocks.
 */

#include "../../engine_internal.h"
#include "../context/context.h"
#include "engine/sdk/nmo_engine_environment.h"

#include "core/nmo_color.h"

void eng_render_apply_scene(nmo_engine_t *engine, uint32_t background_color,
    nmo_object_id_t background_texture, uint32_t ambient_light, int32_t fog_mode,
    uint32_t fog_color, float fog_start, float fog_end, float fog_density, nmo_object_id_t camera)
{
    if (camera != 0) eng_render_attach_camera(engine, camera);
    nmo_engine_render_set_background_color(engine, background_color);
    nmo_engine_render_set_background_texture(engine, background_texture);
    nmo_engine_render_set_fog_range(engine, fog_mode, fog_start, fog_end);
    nmo_engine_render_set_fog_appearance(engine, fog_density, fog_color);
    nmo_engine_render_set_ambient_light(engine, ambient_light);
}

static void environment_apply_scene(nmo_engine_t *engine, void *manager_state, const eng_scene_t *scene)
{
    (void)manager_state;
    eng_render_apply_scene(engine, scene->background_color, scene->background_texture,
                           scene->ambient_color, scene->fog_mode, scene->fog_color,
                           scene->fog_start, scene->fog_end, scene->fog_density, scene->starting_camera);
}

static const eng_engine_hooks_t environment_engine_hooks = {
    .order = ENG_STAGE_ENVIRONMENT,
    .apply_scene_environment = environment_apply_scene,
};

const eng_manager_desc_t eng_environment_desc = {
    .name = "environment",
    .slot = ENG_MANAGER_SLOT_ENVIRONMENT,
    .engine_hooks = &environment_engine_hooks,
};
