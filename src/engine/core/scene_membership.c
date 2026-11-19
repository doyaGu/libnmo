/**
 * @file scene_membership.c
 * @brief Level and additional scene descriptors and their initial conditions.
 */

#include "../engine_internal.h"

#include "format/nmo_object.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_object_repository.h"

#include <stdlib.h>
#include <string.h>

static int compare_members(const void *a, const void *b)
{
    nmo_object_id_t x = ((const eng_scene_member_t *)a)->id;
    nmo_object_id_t y = ((const eng_scene_member_t *)b)->id;
    return x < y ? -1 : x > y;
}

eng_scene_member_t *eng_find_scene_member(const eng_scene_t *scene, nmo_object_id_t id)
{
    eng_scene_member_t key = {.id = id};
    return scene->members.count != 0
        ? bsearch(&key, scene->members.data, scene->members.count, sizeof(key), compare_members)
        : NULL;
}

static const eng_scene_t *find_scene(const nmo_engine_t *engine, nmo_object_id_t id)
{
    if (id == 0 || id == engine->level_scene.id) return &engine->level_scene;
    for (size_t i = 0; i < engine->additional_scenes.count; i++) {
        if (engine->additional_scenes.data[i].id == id) return &engine->additional_scenes.data[i];
    }
    return NULL;
}

eng_scene_t *eng_scene_by_id(nmo_engine_t *engine, nmo_object_id_t id)
{
    return (eng_scene_t *)find_scene(engine, id);
}

eng_scene_t *eng_current_scene(nmo_engine_t *engine)
{
    return eng_scene_by_id(engine, engine->current_scene);
}

nmo_object_id_t eng_current_scene_id(const nmo_engine_t *engine)
{
    return find_scene(engine, engine->current_scene)->id;
}

bool eng_scene_contains(const eng_scene_t *scene, nmo_object_id_t id)
{
    return id != 0 && (id == scene->id || eng_map_get(&scene->objects, id) >= 0);
}

bool eng_in_scene(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return (!engine->has_level_scene && engine->current_scene == 0) ||
           eng_scene_contains(find_scene(engine, engine->current_scene), id);
}

void eng_free_scene(eng_scene_t *scene)
{
    free(scene->members.data);
    free(scene->objects.slots);
    eng_free_ics(&scene->ics);
    *scene = (eng_scene_t){0};
}

static nmo_object_id_t import_ref(const eng_module_t *module, eng_scene_refs_t refs, const nmo_ref_t *ref)
{
    if (refs == ENG_SCENE_REFS_EMBEDDED_FILE_ID) return eng_module_file_object(module, ref->raw_id);
    if (refs == ENG_SCENE_REFS_EMBEDDED_RUNTIME) return eng_module_id(module, ref->raw_id);
    return eng_module_id(module, nmo_ref_runtime_id(ref));
}

nmo_status_t eng_scene_import(eng_scene_t *scene, const nmo_scene_state_t *state,
                              const eng_module_t *module, eng_scene_refs_t refs)
{
    if (!eng_vec_reserve((void **)&scene->members.data, &scene->members.capacity,
                         state->object_descs.count, sizeof(*scene->members.data))) {
        return NMO_ERR_NOMEM;
    }
    const nmo_scene_object_desc_t *descs = state->object_descs.data;
    for (size_t j = 0; j < state->object_descs.count; j++) {
        nmo_object_id_t id = import_ref(module, refs, &descs[j].ref);
        if (id == 0 || eng_map_get(&scene->objects, id) >= 0) continue;
        if (!eng_map_put(&scene->objects, id, 1)) return NMO_ERR_NOMEM;
        scene->members.data[scene->members.count++] = (eng_scene_member_t){
            .id = id, .flags = descs[j].flags, .file_ic = descs[j].initial_value,
        };
    }
    if (scene->members.count > 1) {
        qsort(scene->members.data, scene->members.count, sizeof(*scene->members.data), compare_members);
    }
    scene->environment_settings = state->environment_settings;
    scene->background_color = state->background_color;
    scene->ambient_color = state->ambient_light_color;
    scene->fog_mode = (int32_t)state->fog_mode;
    scene->fog_color = state->fog_color;
    scene->fog_start = state->fog_start;
    scene->fog_end = state->fog_end;
    scene->fog_density = state->fog_density;
    scene->background_texture = import_ref(module, refs, &state->background_texture);
    scene->starting_camera = import_ref(module, refs, &state->starting_camera);
    return NMO_OK;
}

nmo_status_t eng_scene_prepare_ics(nmo_engine_t *engine, eng_scene_t *scene)
{
    for (size_t i = 0; i < scene->members.count; i++) {
        eng_scene_member_t *member = &scene->members.data[i];
        if (member->file_ic == NULL || eng_has_scene_ic(scene, member->id)) continue;
        nmo_status_t status = eng_load_scene_ic(engine, &scene->ics, member->id, member->file_ic);
        if (status != NMO_OK) return status;
    }
    return NMO_OK;
}

void eng_scene_apply_environment(nmo_engine_t *engine, const eng_scene_t *scene)
{
    eng_render_apply_scene(engine, scene->background_color, scene->background_texture,
                           scene->ambient_color, scene->fog_mode, scene->fog_color,
                           scene->fog_start, scene->fog_end, scene->fog_density, scene->starting_camera);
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
        eng_scene_t scene = {.id = eng_module_id(module, local)};
        nmo_status_t status = eng_scene_import(&scene, state, module, ENG_SCENE_REFS_DECODED);
        eng_scene_t *slot = NULL;
        if (status != NMO_OK || !ENG_VEC_PUSH(engine->additional_scenes, slot)) {
            eng_free_scene(&scene);
            return status != NMO_OK ? status : NMO_ERR_NOMEM;
        }
        *slot = scene;
    }
    return NMO_OK;
}

bool eng_scene_insert(eng_scene_t *scene, nmo_object_id_t id, uint32_t flags)
{
    if (eng_find_scene_member(scene, id) != NULL) return true;
    eng_scene_member_t *slot = NULL;
    if (!ENG_VEC_PUSH(scene->members, slot)) return false;
    if (!eng_map_put(&scene->objects, id, 1)) {
        scene->members.count--;
        return false;
    }
    *slot = (eng_scene_member_t){.id = id, .flags = flags};
    qsort(scene->members.data, scene->members.count, sizeof(*slot), compare_members);
    return true;
}

void eng_scene_remove(eng_scene_t *scene, nmo_object_id_t id)
{
    if (eng_map_get(&scene->objects, id) < 0) return;
    eng_map_put(&scene->objects, id, -1);
    eng_remove_ic(&scene->ics, id);
    eng_scene_member_t *member = eng_find_scene_member(scene, id);
    if (member != NULL) {
        size_t i = (size_t)(member - scene->members.data);
        scene->members.count--;
        memmove(member, member + 1, (scene->members.count - i) * sizeof(*member));
    }
}

static eng_scene_t *script_scene(nmo_engine_t *engine, size_t index)
{
    if (index == engine->additional_scenes.count) {
        return engine->has_level_scene ? &engine->level_scene : NULL;
    }
    eng_scene_t *scene = &engine->additional_scenes.data[index];
    return scene->id != engine->level_scene.id ? scene : NULL;
}

bool eng_reserve_script_scene_storage(nmo_engine_t *engine, nmo_object_id_t script,
                                      nmo_object_id_t owner)
{
    int32_t node = eng_map_get(&engine->node_map, script);
    if (node < 0 || (engine->nodes.data[node].flags & CKBEHAVIOR_SCRIPT) == 0) return true;
    uint32_t flags = 0;
    bool capture = eng_saved_activity(engine, script, &flags) && (flags & CK_SCENEOBJECT_INTERNAL_IC) != 0;
    for (size_t i = 0; i <= engine->additional_scenes.count; i++) {
        eng_scene_t *scene = script_scene(engine, i);
        if (scene == NULL || !eng_scene_contains(scene, owner)) continue;
        if (!eng_vec_reserve((void **)&scene->members.data, &scene->members.capacity,
                              scene->members.count + 1u, sizeof(*scene->members.data)) ||
            !eng_map_put(&scene->objects, script, eng_map_get(&scene->objects, script)) ||
            (capture && !eng_reserve_scene_ic(scene, script))) {
            return false;
        }
    }
    return true;
}

bool eng_inherit_script_scene(nmo_engine_t *engine, nmo_object_id_t script, nmo_object_id_t owner)
{
    int32_t node = eng_map_get(&engine->node_map, script);
    if (node < 0 || (engine->nodes.data[node].flags & CKBEHAVIOR_SCRIPT) == 0) return true;
    uint32_t activity = 0;
    bool inherit = eng_saved_activity(engine, script, &activity);
    bool capture = inherit && (activity & CK_SCENEOBJECT_INTERNAL_IC) != 0;
    uint32_t flags = inherit ? activity & ~(uint32_t)(CK_SCENEOBJECT_ACTIVE | CK_SCENEOBJECT_INTERNAL_IC)
                             : CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET;
    if (!eng_reserve_script_scene_storage(engine, script, owner)) return false;

    /* An attach callback may have changed graph locals. Capture their final
       values before adding any new descriptors or publishing activation. */
    struct eng_behavior_snapshot *snapshot = NULL;
    bool activate_current = false;
    for (size_t i = 0; i <= engine->additional_scenes.count; i++) {
        eng_scene_t *scene = script_scene(engine, i);
        if (scene == NULL || !eng_scene_contains(scene, owner) || eng_scene_contains(scene, script)) continue;
        if (capture && snapshot == NULL) {
            snapshot = eng_capture_behavior(engine, node);
            if (snapshot == NULL) return false;
        }
        bool current = scene == eng_current_scene(engine);
        uint32_t initial_flags = flags;
        if (!current && inherit && (activity & CK_SCENEOBJECT_START_ACTIVATE) != 0) {
            initial_flags |= CK_SCENEOBJECT_ACTIVE;
        }
        /* Reserved above. These operations do not reallocate or invoke callbacks. */
        if (!eng_scene_insert(scene, script, initial_flags) ||
            (snapshot != NULL && !eng_store_scene_behavior_ic(scene, script, snapshot))) {
            eng_release_behavior_snapshot(snapshot);
            return false;
        }
        if (current) activate_current = true;
    }
    eng_release_behavior_snapshot(snapshot);
    if (activate_current) {
        engine->nodes.data[node].scene_active = false;
        if (inherit && (activity & CK_SCENEOBJECT_START_ACTIVATE) != 0) {
            nmo_engine_activate_script(engine, script, true, (activity & CK_SCENEOBJECT_START_RESET) != 0);
        } else if (inherit && (activity & CK_SCENEOBJECT_START_DEACTIVATE) != 0) {
            nmo_engine_activate_script(engine, script, false, false);
        }
    }
    return true;
}

static bool copy_script(nmo_engine_t *engine, eng_scene_t *scene, nmo_object_id_t original,
                        nmo_object_id_t copy)
{
    if (!eng_scene_contains(scene, original)) return true;
    const eng_scene_member_t *source = eng_find_scene_member(scene, original);
    uint32_t flags = source != NULL ? source->flags : CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET;
    if (source == NULL && scene == eng_current_scene(engine)) {
        int32_t node = eng_map_get(&engine->node_map, original);
        if (node >= 0 && engine->nodes.data[node].scene_active) flags |= CK_SCENEOBJECT_ACTIVE;
    }
    bool current = scene == eng_current_scene(engine);
    if (!eng_scene_insert(scene, copy, current ? flags & ~(uint32_t)CK_SCENEOBJECT_ACTIVE : flags)) return false;
    if (current && (flags & CK_SCENEOBJECT_ACTIVE) != 0) nmo_engine_activate_script(engine, copy, true, true);
    return true;
}

bool eng_copy_related_script_scenes(nmo_engine_t *engine, nmo_object_id_t original,
                                    nmo_object_id_t copy, bool include_additional)
{
    int32_t node = eng_map_get(&engine->node_map, copy);
    if (node < 0 || (engine->nodes.data[node].flags & CKBEHAVIOR_SCRIPT) == 0) return true;
    for (size_t i = 0; include_additional && i < engine->additional_scenes.count; i++) {
        eng_scene_t *scene = &engine->additional_scenes.data[i];
        if (scene->id != engine->level_scene.id && !copy_script(engine, scene, original, copy)) return false;
    }
    return copy_script(engine, &engine->level_scene, original, copy);
}

static void remove_membership(nmo_engine_t *engine, eng_scene_t *scene,
                              nmo_object_id_t id, nmo_object_id_t owner)
{
    if ((owner != 0 && !eng_scene_contains(scene, owner)) || !eng_scene_contains(scene, id)) return;
    eng_scene_remove(scene, id);
    if (scene == eng_current_scene(engine)) {
        int32_t node = eng_map_get(&engine->node_map, id);
        if (node >= 0) engine->nodes.data[node].scene_active = false;
    }
}

void eng_remove_scene_memberships(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t owner)
{
    remove_membership(engine, &engine->level_scene, id, owner);
    for (size_t i = 0; i < engine->additional_scenes.count;) {
        eng_scene_t *scene = &engine->additional_scenes.data[i];
        if (owner == 0 && scene->id == id) {
            if (engine->current_scene == id) {
                eng_launch_level_scene(engine, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT, CK_SCENEOBJECTRESET_SCENEDEFAULT);
                engine->current_scene = 0;
            }
            eng_free_scene(scene);
            *scene = engine->additional_scenes.data[--engine->additional_scenes.count];
        } else {
            remove_membership(engine, scene, id, owner);
            i++;
        }
    }
}

void eng_free_scene_memberships(nmo_engine_t *engine)
{
    eng_free_scene(&engine->level_scene);
    for (size_t i = 0; i < engine->additional_scenes.count; i++) {
        eng_free_scene(&engine->additional_scenes.data[i]);
    }
    free(engine->additional_scenes.data);
}
