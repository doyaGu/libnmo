/** @file render/environment/toolbox_scene.c Scene visibility and antialiasing helpers. */

#include "../../engine_internal.h"
#include "../context/context.h"
#include "../view/view.h"
#include "engine/sdk/nmo_engine_scene_effects.h"

void nmo_engine_set_antialiasing(nmo_engine_t *engine, bool enabled)
{
    if (engine != NULL) eng_render_settings(engine)->antialias = enabled;
}

void nmo_engine_clip_scene_visibility(nmo_engine_t *engine, nmo_object_id_t camera)
{
    if (engine == NULL || camera == 0) return;
    eng_matrix_t view;
    if (!eng_camera_view_projection(engine, camera, &view, NULL)) {
        return;
    }
    int32_t viewport[4];
    eng_render_viewport(engine, viewport);
    for (size_t i = 0; i < eng_entity_count(engine); i++) {
        nmo_object_id_t id = eng_entity_at(engine, i)->id;
        if (eng_entity_at(engine, i)->destroyed || !eng_in_scene(engine, id)) {
            continue;
        }
        /* IsInViewFrustrum(rc, 255): the render extents updated too */
        eng_show(engine, id, eng_entity_in_view_frustum(engine, (int32_t)i, &view, viewport, true) ? 1 : 0);
    }
}

void nmo_engine_show_scene_entities(nmo_engine_t *engine)
{
    for (size_t i = 0; i < eng_entity_count(engine); i++) {
        const eng_entity_t *entity = eng_entity_at(engine, i);
        if (!entity->destroyed && eng_in_scene(engine, entity->id)) {
            eng_show(engine, entity->id, 1);
        }
    }
}
