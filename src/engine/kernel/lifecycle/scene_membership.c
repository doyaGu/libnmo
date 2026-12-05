/**
 * @file scene_membership.c
 * @brief Level and additional scene descriptors and their initial conditions.
 */

#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_scene.h"

#include "format/nmo_chunk_api.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_object_repository.h"

#include <stdlib.h>
#include <string.h>

nmo_object_id_t eng_current_scene_id(const nmo_engine_t *engine)
{
    return eng_find_scene(engine, engine->current_scene)->id;
}

void eng_free_scene(eng_scene_t *scene)
{
    nmo_array_dispose(&scene->members);
    eng_map_release(&scene->objects);
    eng_free_ics(&scene->ics);
    *scene = (eng_scene_t){.objects.allocator = scene->objects.allocator, .ics.map.allocator = scene->objects.allocator};
}

nmo_status_t eng_scene_import(eng_scene_t *scene, const nmo_scene_state_t *state,
                              const eng_module_t *module, eng_saved_refs_t refs)
{
    if (!NMO_ARRAY_RESERVE(eng_scene_member_t, &scene->members, state->object_descs.count,
                           scene->objects.allocator)) {
        return NMO_ERR_NOMEM;
    }
    const nmo_scene_object_desc_t *descs = state->object_descs.data;
    eng_scene_member_t *members = NMO_ARRAY_DATA(eng_scene_member_t, &scene->members);
    for (size_t j = 0; j < state->object_descs.count; j++) {
        nmo_object_id_t id = eng_resolve_saved_ref(module, refs, &descs[j].ref);
        if (id == 0 || eng_map_get(&scene->objects, id) >= 0) continue;
        if (!eng_map_put(&scene->objects, id, 1)) return NMO_ERR_NOMEM;
        members[scene->members.count++] = (eng_scene_member_t){
            .id = id,
            .flags = descs[j].flags,
            .file_ic = descs[j].initial_value,
            .had_file_ic = descs[j].initial_value != NULL,
        };
    }
    if (scene->members.count > 1) {
        qsort(members, scene->members.count, sizeof(*members), eng_compare_scene_members);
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
        eng_scene_member_t *member = &NMO_ARRAY_DATA(eng_scene_member_t, &scene->members)[i];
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

eng_saved_refs_t eng_level_scene_refs(const nmo_level_state_t *level)
{
    const nmo_chunk_t *chunk = level->level_scene_chunk;
    if ((chunk->chunk_options & NMO_CHUNK_OPTION_FILE) == 0u) {
        return ENG_SAVED_REFS_EMBEDDED_FILE_ID;
    }
    /* A loaded chunk whose layout could not be normalized still contains
       file indices. nmo_ref_read has decoded those through the file context. */
    if (level->level_scene_id_count == 0u &&
        (chunk->chunk_options & NMO_CHUNK_OPTION_FILE_KEPT) != 0u) {
        return ENG_SAVED_REFS_DOCUMENT;
    }
    return ENG_SAVED_REFS_EMBEDDED_RUNTIME;
}

nmo_status_t eng_read_level_scene(nmo_engine_t *engine, nmo_object_id_t level_id,
                                  const nmo_level_state_t *level, eng_scene_t *scene)
{
    const eng_module_t *module = eng_module_of(engine, level_id, NULL);
    scene->objects.allocator = engine->world_allocator;
    scene->ics.map.allocator = engine->world_allocator;
    scene->id = nmo_ref_runtime_id(&level->level_scene);
    nmo_chunk_t *chunk = level->level_scene_chunk;
    if (chunk == NULL) {
        nmo_world_row_t row;
        nmo_world_resolve(engine->world, scene->id, &row);
        const nmo_scene_state_t *state = nmo_world_row_get(&row, NMO_CID_SCENE);
        if (state == NULL || row.class_id != NMO_CID_SCENE) return NMO_OK;
        nmo_status_t status = eng_scene_import(scene, state, module, ENG_SAVED_REFS_LIVE);
        return status == NMO_OK ? eng_scene_prepare_ics(engine, scene) : status;
    }
    nmo_scene_state_t state = {0};
    nmo_status_t status = nmo_scene_vtable.create(&state, NULL, NULL);
    if (status != NMO_OK) return status;
    nmo_arena_t *chunk_arena = nmo_arena_create(engine->host_allocator, 4096u);
    nmo_chunk_t *read_chunk = chunk_arena != NULL ? nmo_chunk_clone(chunk, chunk_arena) : NULL;
    if (read_chunk == NULL) {
        nmo_arena_destroy(chunk_arena);
        nmo_scene_vtable.destroy(&state, NULL, NULL);
        return NMO_ERR_NOMEM;
    }
    status = nmo_chunk_start_read(read_chunk);
    if (status == NMO_OK) status = nmo_scene_deserialize(&state, read_chunk, NULL, NULL);
    const eng_saved_refs_t refs = eng_level_scene_refs(level);
    if (status == NMO_OK) {
        status = eng_scene_import(scene, &state, module, refs);
    }
    if (status == NMO_OK) status = eng_scene_prepare_ics(engine, scene);
    for (size_t i = 0; i < scene->members.count; i++) {
        NMO_ARRAY_DATA(eng_scene_member_t, &scene->members)[i].file_ic = NULL; /* owned by the temporary decoded scene */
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
    eng_managers_apply_scene_environment(engine, scene);
}

nmo_status_t eng_load_scene_memberships(nmo_engine_t *engine, const eng_range_t *range)
{
    const eng_module_t *module = &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[range->module];
    nmo_world_query_desc_t desc = eng_range_query(engine, range, NMO_CID_SCENE, false);
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world, &desc, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            nmo_world_row_t row = nmo_world_iter_row(&it, i);
            const nmo_scene_state_t *state = nmo_world_row_get(&row, NMO_CID_SCENE);
            if (state == NULL) continue;
            eng_scene_t scene = {.id = it.ids[i], .objects.allocator = engine->world_allocator,
                                 .ics.map.allocator = engine->world_allocator};
            nmo_status_t status = eng_scene_import(&scene, state, module, ENG_SAVED_REFS_LIVE);
            eng_scene_t *slot = NULL;
            if (status != NMO_OK || !NMO_ARRAY_PUSH(&engine->additional_scenes, engine->world_allocator, slot)) {
                eng_free_scene(&scene);
                return status != NMO_OK ? status : NMO_ERR_NOMEM;
            }
            *slot = scene;
        }
    }
    return NMO_OK;
}

bool eng_scene_insert(eng_scene_t *scene, nmo_object_id_t id, uint32_t flags)
{
    /* The implicit Level scene can already index an object without a descriptor. */
    if (eng_map_get(&scene->objects, id) >= 0 && eng_find_scene_member(scene, id) != NULL) {
        return true;
    }
    size_t count = scene->members.count;
    if (!NMO_ARRAY_RESERVE(eng_scene_member_t, &scene->members, count + 1u,
                           scene->objects.allocator)) {
        return false;
    }
    if (!eng_map_put(&scene->objects, id, 1)) {
        return false;
    }
    eng_scene_member_t *members = NMO_ARRAY_DATA(eng_scene_member_t, &scene->members);
    size_t pos = count;
    if (count > 0u && members[count - 1u].id > id) {
        size_t lo = 0u, hi = count;
        while (lo < hi) {
            size_t mid = lo + (hi - lo) / 2u;
            if (members[mid].id < id) {
                lo = mid + 1u;
            } else {
                hi = mid;
            }
        }
        pos = lo;
        memmove(&members[pos + 1u], &members[pos], (count - pos) * sizeof(*members));
    }
    members[pos] = (eng_scene_member_t){.id = id, .flags = flags};
    scene->members.count = count + 1u;
    return true;
}

void eng_scene_remove(eng_scene_t *scene, nmo_object_id_t id)
{
    if (eng_map_get(&scene->objects, id) < 0) return;
    eng_map_remove(&scene->objects, id);
    eng_remove_ic(&scene->ics, id);
    eng_scene_member_t *member = eng_find_scene_member(scene, id);
    if (member != NULL) {
        eng_scene_member_t *members = NMO_ARRAY_DATA(eng_scene_member_t, &scene->members);
        size_t i = (size_t)(member - members);
        scene->members.count--;
        memmove(member, member + 1, (scene->members.count - i) * sizeof(*member));
    }
}

static eng_scene_t *script_scene(nmo_engine_t *engine, size_t index)
{
    if (index == engine->additional_scenes.count) {
        return engine->has_level_scene ? &engine->level_scene : NULL;
    }
    eng_scene_t *scene = &NMO_ARRAY_DATA(eng_scene_t, &engine->additional_scenes)[index];
    return scene->id != engine->level_scene.id ? scene : NULL;
}

bool eng_reserve_script_scene_storage(nmo_engine_t *engine, nmo_object_id_t script,
                                      nmo_object_id_t owner)
{
    int32_t node = eng_map_get(&engine->node_map, script);
    if (node < 0 || (NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].flags & CKBEHAVIOR_SCRIPT) == 0) return true;
    uint32_t flags = 0;
    bool capture = eng_saved_activity(engine, script, &flags) && (flags & CK_SCENEOBJECT_INTERNAL_IC) != 0;
    for (size_t i = 0; i <= engine->additional_scenes.count; i++) {
        eng_scene_t *scene = script_scene(engine, i);
        if (scene == NULL || !eng_scene_contains(scene, owner)) continue;
        if (!NMO_ARRAY_RESERVE(eng_scene_member_t, &scene->members, scene->members.count + 1u,
                               scene->objects.allocator) ||
            !eng_map_reserve(&scene->objects, 1u) ||
            (capture && !eng_reserve_scene_ic(scene, script))) {
            return false;
        }
    }
    return true;
}

bool eng_inherit_script_scene(nmo_engine_t *engine, nmo_object_id_t script, nmo_object_id_t owner)
{
    int32_t node = eng_map_get(&engine->node_map, script);
    if (node < 0 || (NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].flags & CKBEHAVIOR_SCRIPT) == 0) return true;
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
        NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].scene_active = false;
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
        if (node >= 0 && NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].scene_active) flags |= CK_SCENEOBJECT_ACTIVE;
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
    if (node < 0 || (NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].flags & CKBEHAVIOR_SCRIPT) == 0) return true;
    for (size_t i = 0; include_additional && i < engine->additional_scenes.count; i++) {
        eng_scene_t *scene = &NMO_ARRAY_DATA(eng_scene_t, &engine->additional_scenes)[i];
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
    const eng_object_t *object = eng_beobject_find(engine, owner);
    for (uint32_t s = 0; status == NMO_OK && object != NULL && s < object->script_count; s++) {
        int32_t node = *eng_index(engine, object->first_script + s);
        if ((NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].flags & CKBEHAVIOR_SCRIPT) != 0) {
            status = join_loaded_member(engine, scene, NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].id, true);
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
    if (source == 0 || target == 0 || source == target || !nmo_world_has(engine->world, target)) return NMO_OK;
    const eng_object_t *object = eng_beobject_find(engine, source);
    if (object == NULL) return NMO_OK;
    size_t count = object->script_count;
    if (count == 0) return NMO_OK;
    nmo_object_id_t *scripts =
        (nmo_object_id_t *)eng_storage_alloc(engine->host_allocator, count * sizeof(*scripts));
    if (scripts == NULL) return NMO_ERR_NOMEM;
    for (size_t i = 0; i < count; i++) {
        int32_t node = *eng_index(engine, object->first_script + (uint32_t)i);
        scripts[i] = NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].id;
    }
    for (size_t i = 0; i < count; i++) {
        int32_t node = eng_map_get(&engine->node_map, scripts[i]);
        if (node >= 0 && NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].owner == source &&
            !eng_attach_script(engine, scripts[i], target) && NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].owner == 0) {
            eng_add_script(engine, scripts[i], source);
        }
    }
    eng_storage_free(engine->host_allocator, scripts);
    return NMO_OK;
}

static void sync_merged_activity(nmo_engine_t *engine, const eng_scene_member_t *member)
{
    bool active = (member->flags & CK_SCENEOBJECT_ACTIVE) != 0;
    eng_object_t *object = eng_beobject_find(engine, member->id);
    if (object != NULL) object->active = active;
    int32_t index = eng_entity_index(engine, member->id);
    if (index >= 0) eng_entity_at(engine, index)->scene_active = active;
    index = eng_map_get(&engine->node_map, member->id);
    if (index >= 0) NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index].scene_active = active;
}

/* The scenes of a level whose state is `level` */
static nmo_status_t join_level_scenes(nmo_engine_t *engine, const nmo_level_state_t *level,
                                       nmo_object_id_t default_scene)
{
    const nmo_ref_t *refs = level->scene_ids.data;
    for (size_t i = 0; i < level->scene_ids.count; i++) {
        nmo_object_id_t scene = nmo_ref_runtime_id(&refs[i]);
        if (scene == default_scene) continue;
        nmo_status_t status = join_loaded_scene(engine, scene);
        if (status != NMO_OK) return status;
    }
    return NMO_OK;
}

static nmo_status_t merge_loaded_level(nmo_engine_t *engine, nmo_object_id_t source)
{
    const nmo_level_state_t *level = nmo_world_get(engine->world, source, NMO_CID_LEVEL);
    if (level == NULL) return NMO_ERR_INVALID_STATE;
    eng_scene_t incoming = {0};
    nmo_status_t status = eng_read_level_scene(engine, source, level, &incoming);
    eng_scene_t *target = &engine->level_scene;
    if (status == NMO_OK && incoming.id != 0) status = ensure_level_scene_object(engine, engine->level_id, target);
    if (status == NMO_OK) status = move_loaded_scripts(engine, source, engine->level_id);
    if (status == NMO_OK) status = move_loaded_scripts(engine, incoming.id, target->id);
    if (status == NMO_OK) eng_merge_attributes(engine, incoming.id, target->id);
    for (size_t i = 0; status == NMO_OK && i < incoming.members.count; i++) {
        const eng_scene_member_t *member = &NMO_ARRAY_DATA(eng_scene_member_t, &incoming.members)[i];
        if (member->id == incoming.id || member->id == source || !nmo_world_has(engine->world, member->id)) continue;
        eng_scene_member_t *existing = eng_find_scene_member(target, member->id);
        if (existing == NULL && !eng_scene_insert(target, member->id, member->flags)) {
            status = NMO_ERR_NOMEM;
            break;
        }
        /* The source descriptor can carry a script's initial value even when
           moving its host has already provisioned a destination descriptor. */
        if (existing != NULL) {
            existing->flags = member->flags;
            if (eng_has_scene_ic(&incoming, member->id)) {
                existing->file_ic = NULL;
                existing->had_file_ic = false;
            }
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
        status = join_level_scenes(engine, level, incoming.id);
    }
    eng_free_scene(&incoming);
    return status;
}

static nmo_status_t merge_level_as_scene(nmo_engine_t *engine, nmo_object_id_t source)
{
    const nmo_level_state_t *level = nmo_world_get(engine->world, source, NMO_CID_LEVEL);
    if (level == NULL) return NMO_ERR_INVALID_STATE;
    eng_scene_t incoming = {0};
    nmo_status_t status = eng_read_level_scene(engine, source, level, &incoming);
    if (status == NMO_OK) status = ensure_level_scene_object(engine, source, &incoming);
    if (status == NMO_OK) status = move_loaded_scripts(engine, source, incoming.id);
    nmo_object_id_t scene = incoming.id;
    if (status == NMO_OK && !nmo_world_has(engine->world, scene)) status = NMO_ERR_INVALID_STATE;
    if (status == NMO_OK && nmo_engine_object_name(engine, scene) == NULL) {
        status = eng_set_object_name(engine, scene, "Merged Scene");
    }
    if (status == NMO_OK) {
        eng_scene_t *retained = eng_scene_by_id(engine, scene);
        if (retained != NULL) {
            eng_free_scene(retained);
        } else if (!NMO_ARRAY_PUSH(&engine->additional_scenes, engine->world_allocator, retained)) {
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
        status = join_level_scenes(engine, level, scene);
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
    if (level != 0) return merge_as_scene ? merge_level_as_scene(engine, level)
                                         : merge_loaded_level(engine, level);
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
        if (node >= 0) NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].scene_active = false;
    }
}

void eng_remove_scene_memberships(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t owner)
{
    remove_membership(engine, &engine->level_scene, id, owner);
    for (size_t i = 0; i < engine->additional_scenes.count;) {
        eng_scene_t *scene = &NMO_ARRAY_DATA(eng_scene_t, &engine->additional_scenes)[i];
        if (owner == 0 && scene->id == id) {
            if (engine->current_scene == id) {
                eng_launch_level_scene(engine, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT, CK_SCENEOBJECTRESET_SCENEDEFAULT);
                engine->current_scene = 0;
            }
            eng_free_scene(scene);
            *scene = NMO_ARRAY_DATA(eng_scene_t, &engine->additional_scenes)[--engine->additional_scenes.count];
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
        eng_free_scene(&NMO_ARRAY_DATA(eng_scene_t, &engine->additional_scenes)[i]);
    }
    nmo_array_dispose(&engine->additional_scenes);
}

nmo_object_id_t nmo_engine_current_scene(const nmo_engine_t *engine)
{
    return engine != NULL ? eng_current_scene_id(engine) : 0;
}

bool nmo_engine_scene_exists(const nmo_engine_t *engine, nmo_object_id_t scene)
{
    return engine != NULL && eng_find_scene(engine, scene != 0 ? scene : engine->current_scene) != NULL;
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
            if (node >= 0) NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].scene_active = false;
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
    const eng_object_t *object = eng_beobject_find(engine, id);
    for (uint32_t s = 0; object != NULL && s < object->script_count; ++s) {
        int32_t node = *eng_index(engine, object->first_script + s);
        if ((NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].flags & CKBEHAVIOR_SCRIPT) != 0) {
            set_scene_member(engine, scene, NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].id, add, copy_activity);
        }
    }
    if (!add) set_scene_member(engine, scene, id, false, false);
}

nmo_object_id_t nmo_engine_array_create(nmo_engine_t *engine, const char *name,
                                        uint32_t scene_flags)
{
    if (engine == NULL) return 0;
    nmo_object_id_t id = eng_create_runtime_object(engine, NMO_CID_DATAARRAY, name);
    if (id == 0) return 0;
    if (eng_add_array(engine, id) != NMO_OK ||
        !eng_scene_insert(eng_current_scene(engine), id, scene_flags)) {
        nmo_engine_destroy_object(engine, id);
        return 0;
    }
    return id;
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
