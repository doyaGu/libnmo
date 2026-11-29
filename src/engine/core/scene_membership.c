/**
 * @file scene_membership.c
 * @brief Level and additional scene descriptors and their initial conditions.
 */

#include "../engine_internal.h"
#include "engine/nmo_engine_scene.h"

#include "format/nmo_chunk_api.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_level_schemas.h"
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

bool eng_current_scene_object_is_active(const nmo_engine_t *engine, nmo_object_id_t id)
{
    const eng_scene_t *scene = find_scene(engine, engine->current_scene);
    if (scene == NULL || id == 0) return false;
    if (id == scene->id) return true;
    const eng_scene_member_t *member = eng_find_scene_member(scene, id);
    return member != NULL && (member->flags & CK_SCENEOBJECT_ACTIVE) != 0;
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
    eng_storage_free(scene->objects.allocator, scene->members.data);
    eng_map_release(&scene->objects);
    eng_free_ics(&scene->ics);
    *scene = (eng_scene_t){.objects.allocator = scene->objects.allocator, .ics.map.allocator = scene->objects.allocator};
}

nmo_status_t eng_scene_import(eng_scene_t *scene, const nmo_scene_state_t *state,
                              const eng_module_t *module, eng_saved_refs_t refs)
{
    if (!eng_storage_reserve(scene->objects.allocator, (void **)&scene->members.data, &scene->members.capacity,
                         state->object_descs.count, sizeof(*scene->members.data))) {
        return NMO_ERR_NOMEM;
    }
    const nmo_scene_object_desc_t *descs = state->object_descs.data;
    for (size_t j = 0; j < state->object_descs.count; j++) {
        nmo_object_id_t id = eng_resolve_saved_ref(module, refs, &descs[j].ref);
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
    scene->background_texture = eng_resolve_saved_ref(module, refs, &state->background_texture);
    scene->starting_camera = eng_resolve_saved_ref(module, refs, &state->starting_camera);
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

static nmo_status_t ensure_level_scene_object(nmo_engine_t *engine, nmo_object_id_t level,
                                               eng_scene_t *scene)
{
    if (scene->id != 0) return NMO_OK;
    scene->id = eng_create_runtime_object(engine, NMO_CID_SCENE, nmo_engine_object_name(engine, level));
    return scene->id != 0 ? NMO_OK : NMO_ERR_NOMEM;
}

nmo_status_t eng_read_level_scene(nmo_engine_t *engine, nmo_object_id_t level_id,
                                  const nmo_level_state_t *level, eng_scene_t *scene)
{
    const eng_module_t *module = eng_module_of(engine, level_id, NULL);
    scene->objects.allocator = engine->region_storage;
    scene->ics.map.allocator = engine->region_storage;
    scene->id = eng_module_id(module, nmo_ref_runtime_id(&level->level_scene));
    nmo_chunk_t *chunk = level->level_scene_chunk;
    if (chunk == NULL) {
        nmo_object_t *object = eng_find_object(engine, scene->id);
        const nmo_scene_state_t *state = nmo_object_get_state(object);
        if (state == NULL || nmo_object_get_class_id(object) != NMO_CID_SCENE) return NMO_OK;
        nmo_status_t status = eng_scene_import(scene, state, module, ENG_SAVED_REFS_DECODED);
        return status == NMO_OK ? eng_scene_prepare_ics(engine, scene) : status;
    }
    nmo_scene_state_t state = {0};
    nmo_status_t status = nmo_scene_vtable.create(&state, NULL, NULL);
    if (status != NMO_OK) return status;
    nmo_arena_t *chunk_arena = nmo_arena_create(NULL, 4096u);
    nmo_chunk_t *read_chunk = chunk_arena != NULL ? nmo_chunk_clone(chunk, chunk_arena) : NULL;
    if (read_chunk == NULL) {
        nmo_arena_destroy(chunk_arena);
        nmo_scene_vtable.destroy(&state, NULL, NULL);
        return NMO_ERR_NOMEM;
    }
    status = nmo_chunk_start_read(read_chunk);
    if (status == NMO_OK) status = nmo_scene_deserialize(&state, read_chunk, NULL, NULL);
    eng_saved_refs_t refs = (read_chunk->chunk_options & NMO_CHUNK_OPTION_FILE) == 0
        ? ENG_SAVED_REFS_EMBEDDED_FILE_ID : ENG_SAVED_REFS_EMBEDDED_RUNTIME;
    if (status == NMO_OK) {
        status = eng_scene_import(scene, &state, module, refs);
    }
    if (status == NMO_OK) status = eng_scene_prepare_ics(engine, scene);
    for (size_t i = 0; i < scene->members.count; i++) {
        scene->members.data[i].file_ic = NULL; /* owned by the temporary decoded scene */
    }
    if (status == NMO_OK && (state.base.attributes.count != 0 || state.base.legacy_attributes.count != 0)) {
        status = ensure_level_scene_object(engine, level_id, scene);
        if (status == NMO_OK) {
            module = eng_module_of(engine, level_id, NULL);
            status = eng_load_object_attributes(engine, module, scene->id, &state.base, refs);
        }
    }
    nmo_scene_vtable.destroy(&state, NULL, NULL);
    nmo_arena_destroy(chunk_arena);
    return status;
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
    size_t count = module->repo != NULL ? nmo_object_repository_get_count(module->repo) : 0u;
    for (size_t i = 0; i < count; i++) {
        const nmo_object_t *object = nmo_object_repository_get_by_index(module->repo, i);
        if (object == NULL) continue;
        nmo_object_id_t local = nmo_object_get_id(object);
        if (local < range->first || local > range->last ||
            nmo_object_get_class_id(object) != NMO_CID_SCENE) continue;
        const nmo_scene_state_t *state = nmo_object_get_state(object);
        if (state == NULL) continue;
        eng_scene_t scene = {.id = eng_module_id(module, local), .objects.allocator = engine->region_storage,
                             .ics.map.allocator = engine->region_storage};
        nmo_status_t status = eng_scene_import(&scene, state, module, ENG_SAVED_REFS_DECODED);
        eng_scene_t *slot = NULL;
        if (status != NMO_OK || !ENG_RUNTIME_PUSH(engine, engine->additional_scenes, slot)) {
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
    if (!eng_storage_reserve(scene->objects.allocator, (void **)&scene->members.data,
                             &scene->members.capacity, scene->members.count + 1, sizeof(*scene->members.data))) {
        return false;
    }
    eng_scene_member_t *slot = &scene->members.data[scene->members.count++];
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
        if (!eng_storage_reserve(scene->objects.allocator, (void **)&scene->members.data, &scene->members.capacity,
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

/* CKScene::AddObject can inherit single-object activity and an initial value. */
static nmo_status_t join_loaded_member(nmo_engine_t *engine, nmo_object_id_t scene_id,
                                       nmo_object_id_t id, bool script)
{
    eng_scene_t *scene = eng_scene_by_id(engine, scene_id);
    if (scene == NULL) return NMO_ERR_NOT_FOUND;
    if (eng_scene_contains(scene, id)) return NMO_OK;
    uint32_t saved = 0;
    bool inherited = eng_saved_activity(engine, id, &saved);
    uint32_t flags = inherited ? saved & ~(uint32_t)(CK_SCENEOBJECT_ACTIVE | CK_SCENEOBJECT_INTERNAL_IC)
                               : CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET;
    bool current = scene == eng_current_scene(engine);
    if (!current && inherited && (saved & CK_SCENEOBJECT_START_ACTIVATE) != 0) flags |= CK_SCENEOBJECT_ACTIVE;
    if (!eng_scene_insert(scene, id, flags)) return NMO_ERR_NOMEM;
    if ((saved & CK_SCENEOBJECT_INTERNAL_IC) != 0 && !eng_capture_scene_ic(engine, scene, id)) {
        eng_scene_remove(scene, id);
        return NMO_ERR_NOMEM;
    }
    if (current && inherited && (saved & (CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_DEACTIVATE))) {
        bool active = (saved & CK_SCENEOBJECT_START_ACTIVATE) != 0;
        bool reset = (saved & CK_SCENEOBJECT_START_RESET) != 0;
        return script ? nmo_engine_activate_script(engine, id, active, reset)
                      : nmo_engine_activate_object_ex(engine, id, active, reset);
    }
    return NMO_OK;
}

/* CKBeObject::AddToScene with dependencies joins its scripts after the owner. */
static nmo_status_t join_loaded_object(nmo_engine_t *engine, nmo_object_id_t scene,
                                       nmo_object_id_t owner)
{
    if (owner == 0) return NMO_OK;
    nmo_status_t status = join_loaded_member(engine, scene, owner, false);
    int32_t index = eng_map_get(&engine->object_map, owner);
    for (uint32_t s = 0; status == NMO_OK && index >= 0 && s < engine->objects.data[index].script_count; s++) {
        int32_t node = *eng_index(engine, engine->objects.data[index].first_script + s);
        if ((engine->nodes.data[node].flags & CKBEHAVIOR_SCRIPT) != 0) {
            status = join_loaded_member(engine, scene, engine->nodes.data[node].id, true);
        }
    }
    return status;
}

static nmo_status_t join_loaded_scene(nmo_engine_t *engine, nmo_object_id_t scene)
{
    if (scene == 0 || eng_scene_by_id(engine, scene) == NULL) return NMO_OK;
    return join_loaded_object(engine, scene, engine->level_id);
}

static nmo_status_t move_loaded_scripts(nmo_engine_t *engine, nmo_object_id_t source,
                                        nmo_object_id_t target)
{
    if (source == 0 || target == 0 || source == target || eng_find_object(engine, target) == NULL) return NMO_OK;
    int32_t index = eng_map_get(&engine->object_map, source);
    if (index < 0) return NMO_OK;
    const eng_object_t *object = &engine->objects.data[index];
    size_t count = object->script_count;
    if (count == 0) return NMO_OK;
    nmo_object_id_t *scripts = malloc(count * sizeof(*scripts));
    if (scripts == NULL) return NMO_ERR_NOMEM;
    for (size_t i = 0; i < count; i++) {
        int32_t node = *eng_index(engine, object->first_script + (uint32_t)i);
        scripts[i] = engine->nodes.data[node].id;
    }
    for (size_t i = 0; i < count; i++) {
        int32_t node = eng_map_get(&engine->node_map, scripts[i]);
        if (node >= 0 && engine->nodes.data[node].owner == source &&
            !eng_attach_script(engine, scripts[i], target) && engine->nodes.data[node].owner == 0) {
            eng_add_script(engine, scripts[i], source);
        }
    }
    free(scripts);
    return NMO_OK;
}

static void sync_merged_activity(nmo_engine_t *engine, const eng_scene_member_t *member)
{
    bool active = (member->flags & CK_SCENEOBJECT_ACTIVE) != 0;
    int32_t index = eng_map_get(&engine->object_map, member->id);
    if (index >= 0) engine->objects.data[index].active = active;
    index = eng_entity_index(engine, member->id);
    if (index >= 0) engine->entities.data[index].scene_active = active;
    index = eng_map_get(&engine->node_map, member->id);
    if (index >= 0) engine->nodes.data[index].scene_active = active;
}

static nmo_status_t join_level_scenes(nmo_engine_t *engine, int32_t module,
                                       const nmo_level_state_t *level, nmo_object_id_t default_scene)
{
    const nmo_ref_t *refs = level->scene_ids.data;
    for (size_t i = 0; i < level->scene_ids.count; i++) {
        nmo_object_id_t scene = eng_module_id(&engine->modules.data[module], nmo_ref_runtime_id(&refs[i]));
        if (scene == default_scene) continue;
        nmo_status_t status = join_loaded_scene(engine, scene);
        if (status != NMO_OK) return status;
    }
    return NMO_OK;
}

static nmo_status_t merge_loaded_level(nmo_engine_t *engine, int32_t module, nmo_object_id_t source)
{
    const nmo_level_state_t *level = nmo_object_get_state(eng_find_object(engine, source));
    if (level == NULL) return NMO_ERR_INVALID_STATE;
    eng_scene_t incoming = {0};
    nmo_status_t status = eng_read_level_scene(engine, source, level, &incoming);
    eng_scene_t *target = &engine->level_scene;
    if (status == NMO_OK && incoming.id != 0) status = ensure_level_scene_object(engine, engine->level_id, target);
    if (status == NMO_OK) status = move_loaded_scripts(engine, source, engine->level_id);
    if (status == NMO_OK) status = move_loaded_scripts(engine, incoming.id, target->id);
    if (status == NMO_OK) eng_merge_attributes(engine, incoming.id, target->id);
    for (size_t i = 0; status == NMO_OK && i < incoming.members.count; i++) {
        const eng_scene_member_t *member = &incoming.members.data[i];
        if (member->id == incoming.id || member->id == source || eng_find_object(engine, member->id) == NULL) continue;
        eng_scene_member_t *existing = eng_find_scene_member(target, member->id);
        if (existing == NULL && !eng_scene_insert(target, member->id, member->flags)) {
            status = NMO_ERR_NOMEM;
            break;
        }
        /* The source descriptor can carry a script's initial value even when
           moving its host has already provisioned a destination descriptor. */
        if (existing != NULL) {
            existing->flags = member->flags;
        } else {
            /* CKScene::Merge remaps descriptors it adds. CKMoveScript has
               already reserved the descriptors of scripts the Level moved. */
            status = eng_remap_scene_ic(engine, &incoming, member->id, incoming.id, target->id);
            if (status != NMO_OK) break;
        }
        status = eng_move_scene_ic(&incoming, target, member->id);
        if (status == NMO_OK && eng_current_scene(engine) == target) sync_merged_activity(engine, member);
    }
    if (status == NMO_OK) {
        eng_remap_object_outputs(engine, incoming.id, target->id, NMO_CID_OBJECT);
        if (incoming.id != 0 && incoming.id != target->id) nmo_engine_destroy_object(engine, incoming.id);
        eng_merge_attributes(engine, source, engine->level_id);
        eng_remap_object_outputs(engine, source, engine->level_id, NMO_CID_OBJECT);
        status = join_level_scenes(engine, module, level, incoming.id);
    }
    eng_free_scene(&incoming);
    return status;
}

static nmo_status_t merge_level_as_scene(nmo_engine_t *engine, int32_t module, nmo_object_id_t source)
{
    const nmo_level_state_t *level = nmo_object_get_state(eng_find_object(engine, source));
    if (level == NULL) return NMO_ERR_INVALID_STATE;
    eng_scene_t incoming = {0};
    nmo_status_t status = eng_read_level_scene(engine, source, level, &incoming);
    if (status == NMO_OK) status = ensure_level_scene_object(engine, source, &incoming);
    if (status == NMO_OK) status = move_loaded_scripts(engine, source, incoming.id);
    nmo_object_id_t scene = incoming.id;
    if (status == NMO_OK && eng_find_object(engine, scene) == NULL) status = NMO_ERR_INVALID_STATE;
    if (status == NMO_OK && nmo_engine_object_name(engine, scene) == NULL) {
        status = eng_set_object_name(engine, scene, "Merged Scene");
    }
    if (status == NMO_OK) {
        eng_scene_t *retained = eng_scene_by_id(engine, scene);
        if (retained != NULL) {
            eng_free_scene(retained);
        } else if (!ENG_RUNTIME_PUSH(engine, engine->additional_scenes, retained)) {
            status = NMO_ERR_NOMEM;
        }
        if (status == NMO_OK) {
            *retained = incoming;
            incoming = (eng_scene_t){0};
            eng_merge_attributes(engine, source, scene);
            status = join_loaded_object(engine, scene, scene);
            if (status == NMO_OK) status = join_loaded_scene(engine, scene);
        }
    }
    if (status == NMO_OK) {
        /* CKLevel::Merge(asScene) makes two passes over the output parameters. */
        eng_remap_object_outputs(engine, source, engine->level_id, NMO_CID_LEVEL);
        eng_remap_object_outputs(engine, source, scene, NMO_CID_OBJECT);
        status = join_level_scenes(engine, module, level, scene);
    }
    eng_free_scene(&incoming);
    return status;
}

nmo_status_t eng_place_loaded_objects(nmo_engine_t *engine, int32_t module, bool add_to_scene, bool merge_as_scene)
{
    int32_t count = nmo_engine_loaded_object_count(engine, module);
    nmo_object_id_t level = 0;
    for (int32_t i = 0; i < count; i++) {
        nmo_object_id_t id = nmo_engine_loaded_object(engine, module, i);
        if (eng_object_class(engine, id) == NMO_CID_LEVEL) level = id;
    }
    if (level != 0) return merge_as_scene ? merge_level_as_scene(engine, module, level)
                                         : merge_loaded_level(engine, module, level);
    if (merge_as_scene) return NMO_ERR_NOT_FOUND;

    nmo_object_id_t current = eng_current_scene_id(engine);
    nmo_object_id_t global = engine->level_scene.id;
    for (int32_t i = 0; i < count; i++) {
        nmo_object_id_t id = nmo_engine_loaded_object(engine, module, i);
        nmo_class_id_t type = eng_object_class(engine, id);
        nmo_status_t status = NMO_OK;
        if (eng_is_child_class(engine, type, NMO_CID_SCENE)) {
            status = join_loaded_scene(engine, id);
        } else if (type == NMO_CID_BEHAVIOR) {
            uint32_t flags = nmo_engine_behavior_flags(engine, id);
            if ((flags & (CKBEHAVIOR_SCRIPT | CKBEHAVIOR_TOPMOST)) == 0) continue;
            bool script = (flags & CKBEHAVIOR_SCRIPT) != 0;
            status = join_loaded_member(engine, global, id, script);
            if (status == NMO_OK && add_to_scene && current != global) {
                status = join_loaded_member(engine, current, id, script);
            }
        } else if (eng_is_child_class(engine, type, NMO_CID_SCENEOBJECT)) {
            status = join_loaded_object(engine, global, id);
            if (status == NMO_OK && add_to_scene && current != global) {
                status = join_loaded_object(engine, current, id);
            }
        }
        if (status != NMO_OK) return status;
    }
    return NMO_OK;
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
    eng_storage_free(engine->region_storage, engine->additional_scenes.data);
}

nmo_object_id_t nmo_engine_current_scene(const nmo_engine_t *engine)
{
    return engine != NULL ? eng_current_scene_id(engine) : 0;
}

bool nmo_engine_scene_exists(const nmo_engine_t *engine, nmo_object_id_t scene)
{
    return engine != NULL && find_scene(engine, scene != 0 ? scene : engine->current_scene) != NULL;
}

static void set_scene_member(nmo_engine_t *engine, eng_scene_t *scene, nmo_object_id_t id,
    bool add, bool copy_activity)
{
    if (add) {
        uint32_t flags = CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET;
        if (eng_scene_insert(scene, id, flags) && copy_activity) {
            const eng_scene_member_t *current = eng_find_scene_member(eng_current_scene(engine), id);
            eng_find_scene_member(scene, id)->flags = current != NULL ? current->flags : 0;
        }
    } else {
        eng_scene_remove(scene, id);
        if (scene == eng_current_scene(engine)) {
            int32_t node = eng_map_get(&engine->node_map, id);
            if (node >= 0) engine->nodes.data[node].scene_active = false;
        }
    }
}

void nmo_engine_scene_set_membership(nmo_engine_t *engine, nmo_object_id_t scene_id,
    nmo_object_id_t id, bool add, bool copy_activity)
{
    if (engine == NULL || id == 0) return;
    eng_scene_t *scene = eng_scene_by_id(engine, scene_id != 0 ? scene_id : engine->current_scene);
    if (scene == NULL) return;
    if (add) set_scene_member(engine, scene, id, true, copy_activity);
    int32_t object = eng_map_get(&engine->object_map, id);
    for (uint32_t s = 0; object >= 0 && s < engine->objects.data[object].script_count; ++s) {
        int32_t node = *eng_index(engine, engine->objects.data[object].first_script + s);
        if ((engine->nodes.data[node].flags & CKBEHAVIOR_SCRIPT) != 0) {
            set_scene_member(engine, scene, engine->nodes.data[node].id, add, copy_activity);
        }
    }
    if (!add) set_scene_member(engine, scene, id, false, false);
}

void nmo_engine_scene_set_start_activity(nmo_engine_t *engine, nmo_object_id_t scene_id,
    nmo_object_id_t id, int32_t activity)
{
    if (engine == NULL) return;
    eng_scene_t *scene = eng_scene_by_id(engine, scene_id != 0 ? scene_id : engine->current_scene);
    if (scene == NULL) return;
    eng_scene_member_t *member = eng_find_scene_member(scene, id);
    uint32_t flag = activity == CK_SCENEOBJECTACTIVITY_ACTIVATE ? CK_SCENEOBJECT_START_ACTIVATE :
                    activity == CK_SCENEOBJECTACTIVITY_DEACTIVATE ? CK_SCENEOBJECT_START_DEACTIVATE :
                    activity == CK_SCENEOBJECTACTIVITY_DONOTHING ? CK_SCENEOBJECT_START_LEAVE : 0;
    const uint32_t mask = CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_DEACTIVATE |
                          CK_SCENEOBJECT_START_LEAVE;
    if (flag != 0 && member != NULL) member->flags = (member->flags & ~mask) | flag;
}

void nmo_engine_scene_add_created_object(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_add_to_level_scene(engine, id);
}
