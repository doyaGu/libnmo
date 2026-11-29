/**
 * @file environment.c
 * @brief Live render environment settings shared by scenes and building blocks.
 */

#include "../engine_internal.h"
#include "engine/nmo_engine_environment.h"

#include "core/nmo_color.h"

void nmo_engine_render_set_background_color(nmo_engine_t *engine, uint32_t argb)
{
    if (engine != NULL) engine->render.background_color = argb;
}

void nmo_engine_render_set_background_texture(nmo_engine_t *engine, nmo_object_id_t texture)
{
    if (engine != NULL) engine->render.background_texture = texture;
}

bool nmo_engine_render_set_background_material(nmo_engine_t *engine, nmo_object_id_t material)
{
    nmo_engine_material_t settings;
    if (material == 0 || !nmo_engine_material(engine, material, &settings)) return false;
    const nmo_color_t diffuse = {settings.diffuse[0], settings.diffuse[1],
                                 settings.diffuse[2], settings.diffuse[3]};
    nmo_engine_render_set_background_color(engine, nmo_color_to_argb32(&diffuse));
    nmo_engine_render_set_background_texture(engine, settings.texture);
    return true;
}

void nmo_engine_render_set_ambient_light(nmo_engine_t *engine, uint32_t argb)
{
    if (engine != NULL) engine->render.ambient_light = argb;
}

void nmo_engine_render_set_fog_range(nmo_engine_t *engine, int32_t mode, float start, float end)
{
    if (engine == NULL) return;
    engine->render.fog_mode = mode;
    engine->render.fog_start = start;
    engine->render.fog_end = end;
}

void nmo_engine_render_set_fog_appearance(nmo_engine_t *engine, float density, uint32_t argb)
{
    if (engine == NULL) return;
    engine->render.fog_density = density;
    engine->render.fog_color = argb;
}

void eng_render_apply_scene(nmo_engine_t *engine, uint32_t background_color,
    nmo_object_id_t background_texture, uint32_t ambient_light, int32_t fog_mode,
    uint32_t fog_color, float fog_start, float fog_end, float fog_density, nmo_object_id_t camera)
{
    if (camera != 0) engine->render.camera = camera;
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

const eng_manager_desc_t eng_environment_desc = {
    .name = "environment",
    .apply_scene_environment = environment_apply_scene,
};
