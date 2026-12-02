/* The scenes' data as the engine looks it up: which scene, its members, its initial
   conditions (the scenes' launching and loading are world/'s) */
#include "../../engine_internal.h"
#include "object/nmo_object_enum_defs.h"

#include <stdlib.h>

int eng_compare_scene_members(const void *a, const void *b)
{
    nmo_object_id_t x = ((const eng_scene_member_t *)a)->id;
    nmo_object_id_t y = ((const eng_scene_member_t *)b)->id;
    return x < y ? -1 : x > y;
}

eng_scene_member_t *eng_find_scene_member(const eng_scene_t *scene, nmo_object_id_t id)
{
    eng_scene_member_t key = {.id = id};
    return scene->members.count != 0
        ? bsearch(&key, scene->members.data, scene->members.count, sizeof(key), eng_compare_scene_members)
        : NULL;
}

const eng_scene_t *eng_find_scene(const nmo_engine_t *engine, nmo_object_id_t id)
{
    if (id == 0 || id == engine->level_scene.id) return &engine->level_scene;
    for (size_t i = 0; i < engine->additional_scenes.count; i++) {
        if (NMO_ARRAY_DATA(eng_scene_t, &engine->additional_scenes)[i].id == id) return &NMO_ARRAY_DATA(eng_scene_t, &engine->additional_scenes)[i];
    }
    return NULL;
}

eng_scene_t *eng_scene_by_id(nmo_engine_t *engine, nmo_object_id_t id)
{
    return (eng_scene_t *)eng_find_scene(engine, id);
}

bool eng_scene_contains(const eng_scene_t *scene, nmo_object_id_t id)
{
    return id != 0 && (id == scene->id || eng_map_get(&scene->objects, id) >= 0);
}

bool eng_in_scene(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return (!engine->has_level_scene && engine->current_scene == 0) ||
           eng_scene_contains(eng_find_scene(engine, engine->current_scene), id);
}

eng_scene_t *eng_current_scene(nmo_engine_t *engine)
{
    return eng_scene_by_id(engine, engine->current_scene);
}

bool eng_current_scene_object_is_active(const nmo_engine_t *engine, nmo_object_id_t id)
{
    const eng_scene_t *scene = eng_find_scene(engine, engine->current_scene);
    if (scene == NULL || id == 0) return false;
    if (id == scene->id) return true;
    const eng_scene_member_t *member = eng_find_scene_member(scene, id);
    return member != NULL && (member->flags & CK_SCENEOBJECT_ACTIVE) != 0;
}

bool eng_has_scene_ic(const eng_scene_t *scene, nmo_object_id_t id)
{
    int32_t index = eng_map_get(&scene->ics.map, id);
    return index >= 0 && NMO_ARRAY_DATA(eng_ic_t, &scene->ics.list)[index].id == id;
}

void eng_scene_script_stopped(nmo_engine_t *engine, int32_t index)
{
    eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index];
    if (!engine->has_level_scene || !eng_in_scene(engine, node->id)) {
        return;
    }
    node->scene_active = false;
    eng_scene_member_t *desc = eng_find_scene_member(eng_current_scene(engine), node->id);
    if (desc != NULL) {
        desc->flags &= ~(uint32_t)CK_SCENEOBJECT_ACTIVE;
    }
}
