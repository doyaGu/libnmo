/**
 * @file scene_membership.c
 * @brief Scene descriptors outside the running Level scene.
 */

#include "../engine_internal.h"

#include "format/nmo_object.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_object_repository.h"

#include <stdlib.h>

static size_t member_index(const eng_inactive_scene_t *scene, nmo_object_id_t id)
{
    for (size_t i = 0; i < scene->members.count; i++) {
        if (scene->members.data[i].id == id) return i;
    }
    return scene->members.count;
}

const eng_scene_member_t *eng_find_scene_member(const eng_inactive_scene_t *scene, nmo_object_id_t id)
{
    size_t i = member_index(scene, id);
    return i < scene->members.count ? &scene->members.data[i] : NULL;
}

static void free_members(eng_inactive_scene_t *scene)
{
    for (size_t i = 0; i < scene->members.count; i++) {
        eng_release_behavior_snapshot(scene->members.data[i].behavior_ic);
    }
    free(scene->members.data);
}

nmo_status_t eng_load_scene_memberships(nmo_engine_t *engine, const eng_range_t *range)
{
    const eng_module_t *module = &engine->modules.data[range->module];
    size_t count = 0;
    nmo_object_t **objects = nmo_object_repository_get_all(module->repo, &count);
    for (size_t i = 0; objects != NULL && i < count; i++) {
        nmo_object_id_t local = nmo_object_get_id(objects[i]);
        if (local < range->first || local > range->last ||
            nmo_object_get_class_id(objects[i]) != NMO_CID_SCENE) continue;
        const nmo_scene_state_t *state = nmo_object_get_state(objects[i]);
        if (state == NULL) continue;
        eng_inactive_scene_t *scene = NULL;
        if (!ENG_VEC_PUSH(engine->inactive_scenes, scene)) return NMO_ERR_NOMEM;
        *scene = (eng_inactive_scene_t){.id = eng_module_id(module, local)};
        if (!eng_vec_reserve((void **)&scene->members.data, &scene->members.capacity,
                             state->object_descs.count, sizeof(*scene->members.data))) {
            return NMO_ERR_NOMEM;
        }
        const nmo_scene_object_desc_t *descs = state->object_descs.data;
        for (size_t j = 0; j < state->object_descs.count; j++) {
            nmo_object_id_t id = eng_module_id(module, descs[j].ref.raw_id);
            if (id == 0) continue;
            scene->members.data[scene->members.count++] = (eng_scene_member_t){
                .id = id, .flags = descs[j].flags, .file_ic = descs[j].initial_value,
            };
        }
    }
    return NMO_OK;
}

static bool add_member(nmo_engine_t *engine, eng_inactive_scene_t *scene, int32_t node,
                       uint32_t flags, bool capture)
{
    eng_scene_member_t entry = {
        .id = engine->nodes.data[node].id,
        .flags = flags,
    };
    if (capture) {
        entry.behavior_ic = eng_capture_behavior(engine, node);
        if (entry.behavior_ic == NULL) return false;
    }
    eng_scene_member_t *slot = NULL;
    if (!ENG_VEC_PUSH(scene->members, slot)) {
        eng_release_behavior_snapshot(entry.behavior_ic);
        return false;
    }
    *slot = entry;
    return true;
}

bool eng_inherit_inactive_scenes(nmo_engine_t *engine, nmo_object_id_t script, nmo_object_id_t owner)
{
    int32_t node = eng_map_get(&engine->node_map, script);
    if (node < 0 || (engine->nodes.data[node].flags & CKBEHAVIOR_SCRIPT) == 0) return true;
    uint32_t activity = 0;
    uint32_t flags = CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET;
    bool capture = false;
    if (eng_saved_activity(engine, script, &activity)) {
        capture = (activity & CK_SCENEOBJECT_INTERNAL_IC) != 0;
        flags = activity & ~(uint32_t)(CK_SCENEOBJECT_ACTIVE | CK_SCENEOBJECT_INTERNAL_IC);
        /* CKScene::ActivateScript only edits the descriptor in a noncurrent scene. */
        if ((activity & CK_SCENEOBJECT_START_ACTIVATE) != 0) flags |= CK_SCENEOBJECT_ACTIVE;
    }
    for (size_t i = 0; i < engine->inactive_scenes.count; i++) {
        eng_inactive_scene_t *scene = &engine->inactive_scenes.data[i];
        if (eng_find_scene_member(scene, owner) != NULL && eng_find_scene_member(scene, script) == NULL &&
            !add_member(engine, scene, node, flags, capture)) return false;
    }
    return true;
}

bool eng_copy_inactive_script_scenes(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy)
{
    int32_t node = eng_map_get(&engine->node_map, copy);
    if (node < 0 || (engine->nodes.data[node].flags & CKBEHAVIOR_SCRIPT) == 0) return true;
    for (size_t i = 0; i < engine->inactive_scenes.count; i++) {
        eng_inactive_scene_t *scene = &engine->inactive_scenes.data[i];
        const eng_scene_member_t *source = eng_find_scene_member(scene, original);
        /* The copied descriptor takes the source's activity, with a fresh IC slot. */
        if (source != NULL && !add_member(engine, scene, node, source->flags, false)) return false;
    }
    return true;
}

void eng_remove_inactive_scene_memberships(nmo_engine_t *engine, nmo_object_id_t id,
                                            nmo_object_id_t owner)
{
    for (size_t i = 0; i < engine->inactive_scenes.count;) {
        eng_inactive_scene_t *scene = &engine->inactive_scenes.data[i];
        if (owner == 0 && scene->id == id) {
            free_members(scene);
            *scene = engine->inactive_scenes.data[--engine->inactive_scenes.count];
            continue;
        }
        if (owner == 0 || eng_find_scene_member(scene, owner) != NULL) {
            size_t j = member_index(scene, id);
            if (j < scene->members.count) {
                eng_release_behavior_snapshot(scene->members.data[j].behavior_ic);
                scene->members.data[j] = scene->members.data[--scene->members.count];
            }
        }
        i++;
    }
}

void eng_free_scene_memberships(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->inactive_scenes.count; i++) {
        free_members(&engine->inactive_scenes.data[i]);
    }
    free(engine->inactive_scenes.data);
}
