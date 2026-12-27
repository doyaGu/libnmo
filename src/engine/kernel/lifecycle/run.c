/**
 * @file run.c
 * @brief Starting the engine, activating scripts, and running frames.
 */

#include "../../engine_internal.h"
#include "engine/nmo_engine_render.h"
#include "engine/sdk/nmo_engine_scene.h"

#include "format/nmo_chunk_api.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_object_repository.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* CKSceneObjectDesc::Init: a new scene object activates and resets at start. */
#define ENG_DEFAULT_SCENE_FLAGS (CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET)

/* The scene activity flags of a script: the ones the file records, else the default. */
static uint32_t eng_script_scene_flags(nmo_engine_t *engine, const eng_node_t *node)
{
    const eng_module_t *graph = NULL;
    const nmo_behavior_state_t *state =
        nmo_world_class(engine->world, node->id) == NMO_CID_BEHAVIOR
            ? eng_graph_state(engine, node->id, NMO_CID_BEHAVIOR, &graph) : NULL;
    if (state != NULL && state->has_single_activity) {
        return state->single_activity_flags;
    }
    return ENG_DEFAULT_SCENE_FLAGS;
}

/*
 * Whether an object is active in the scene at a level launch: its activity
 * flags say whether it starts active (by default it does). A level is always.
 */
static bool eng_object_starts_active(nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_world_row_t row;
    if (!nmo_world_resolve(engine->world, id, &row) || row.class_id == NMO_CID_LEVEL) {
        return true;
    }
    const nmo_beobject_state_t *be = nmo_world_row_get(&row, NMO_CID_BEOBJECT);
    uint32_t flags = be != NULL && be->has_single_activity ? be->single_activity_flags
                                                           : ENG_DEFAULT_SCENE_FLAGS;
    return (flags & CK_SCENEOBJECT_START_ACTIVATE) != 0;
}

static nmo_status_t eng_load_level_scene(nmo_engine_t *engine)
{
    const eng_range_t range = eng_module_range(engine, 0);
    nmo_world_query_desc_t desc = eng_range_query(engine, &range, NMO_CID_LEVEL, false);
    const nmo_level_state_t *level = NULL;
    bool found = false;
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world, &desc, &it);
    while (!found && nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count && !found; i++) {
            nmo_world_row_t row = nmo_world_iter_row(&it, i);
            level = nmo_world_row_get(&row, NMO_CID_LEVEL);
            if (level != NULL && level->level_scene_chunk != NULL) {
                engine->level_id = it.ids[i];
                found = true;
            }
        }
    }
    if (level == NULL || level->level_scene_chunk == NULL) return NMO_OK;
    nmo_object_id_t saved = nmo_ref_runtime_id(&level->current_scene);
    nmo_status_t status = eng_read_level_scene(engine, engine->level_id, level, &engine->level_scene);
    if (status == NMO_OK) {
        eng_scene_t *current = eng_scene_by_id(engine, saved);
        if (current != NULL && current != &engine->level_scene) {
            status = eng_scene_prepare_ics(engine, current);
            if (status == NMO_OK) engine->current_scene = saved;
        }
    }
    if (status != NMO_OK) {
        eng_free_scene(&engine->level_scene);
        return status;
    }
    engine->has_level_scene = true;
    return NMO_OK;
}

static bool eng_scene_starts_active(const eng_scene_t *scene, nmo_object_id_t id)
{
    const eng_scene_member_t *entry = eng_find_scene_member(scene, id);
    return entry != NULL && (entry->flags & CK_SCENEOBJECT_START_ACTIVATE) != 0;
}

static bool eng_list_object(nmo_engine_t *engine, eng_object_t *entry)
{
    if (entry->listed) {
        return true;
    }
    eng_listed_t *slot = NULL;
    if (!NMO_ARRAY_PUSH(&engine->listed, engine->world_allocator, slot)) {
        return false;
    }
    *slot = (eng_listed_t){.id = entry->id};
    entry->listed = true;
    return true;
}

static void eng_warn_new_scene(nmo_engine_t *engine);
static nmo_status_t eng_launch_pending_scene(nmo_engine_t *engine);

nmo_status_t nmo_engine_start(nmo_engine_t *engine, nmo_engine_start_mode_t mode)
{
    if (engine == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (!eng_engine_on_owner_thread(engine) || engine->started || engine->ending || engine->shutdown_requested) {
        return NMO_ERR_INVALID_STATE;
    }
    uint32_t object_count = 0;
    (void)eng_beobjects_slice(engine, &object_count);
    if (object_count > 0 && !NMO_ARRAY_RESERVE(eng_listed_t, &engine->listed, object_count, engine->world_allocator)) {
        return NMO_ERR_NOMEM;
    }
    eng_enter_callback_scope(engine);
    engine->started = true;
    eng_bind_blocks(engine, 0);

    /* CKFile sends CKM_BEHAVIORLOAD after a load, CKContext::Reset CKM_BEHAVIORRESET */
    for (size_t i = 0; i < engine->nodes.count && !engine->shutdown_requested; i++) {
        if (NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[i].uses_function) {
            eng_block_callback(engine, (int32_t)i, NMO_ENGINE_MSG_LOAD);
        }
    }
    if (engine->shutdown_requested) {
        eng_leave_callback_scope(engine);
        return NMO_ERR_INVALID_STATE;
    }
    /*
     * CKLevel launches its scene with CK_SCENEOBJECTRESET_RESET: every script
     * resets, and the ones whose flags in the level scene say so activate
     * (CKScene::Init); what is not in the scene stays inactive. A document
     * without a level scene uses the flags its objects were saved with.
     */
    nmo_status_t scene_status = eng_load_level_scene(engine);
    if (scene_status != NMO_OK) {
        engine->started = false;
        eng_leave_callback_scope(engine);
        return scene_status;
    }
    engine->resetting = true;
    eng_managers_reset(engine);
    engine->reset_pending = true;
    nmo_status_t reset_status = eng_finish_context_reset(engine);
    engine->resetting = false;
    if (engine->shutdown_requested) {
        eng_leave_callback_scope(engine);
        return NMO_ERR_INVALID_STATE;
    }
    if (reset_status != NMO_OK) {
        engine->started = false;
        eng_leave_callback_scope(engine);
        return reset_status;
    }
    eng_scene_t *scene = eng_current_scene(engine);
    if (engine->has_level_scene) {
        engine->scene_transition.previous = scene->id;
        engine->scene_transition.next = scene->id;
        eng_managers_lifecycle(engine, ENG_MANAGER_PRE_LAUNCH_SCENE);
        if (engine->shutdown_requested) {
            eng_leave_callback_scope(engine);
            return NMO_ERR_INVALID_STATE;
        }
        eng_scene_apply_environment(engine, scene);
    }
    for (size_t i = 0; i < engine->listed.count; i++) {
        eng_object_t *entry = eng_beobject_held(engine, NMO_ARRAY_DATA(eng_listed_t, &engine->listed)[i].id);
        if (entry != NULL) entry->listed = false;
    }
    engine->listed.count = 0;
    for (size_t i = 0; i < scene->members.count; i++) eng_restore_ic(engine, NMO_ARRAY_DATA(eng_scene_member_t, &scene->members)[i].id);
    bool has_scene = mode == NMO_ENGINE_START_SCENE_DEFAULT && engine->has_level_scene;
    for (size_t i = 0; i < eng_entity_count(engine); i++) {
        eng_entity_t *entity = eng_entity_at(engine, i);
        entity->scene_active = mode != NMO_ENGINE_START_SCENE_DEFAULT ||
            (has_scene ? eng_scene_starts_active(scene, entity->id) : eng_object_starts_active(engine,entity->id));
    }
    eng_object_t *objects = eng_beobjects_slice(engine, &object_count);
    for (uint32_t o = 0; o < object_count; o++) {
        eng_object_t *object = &objects[o];
        object->active = mode != NMO_ENGINE_START_SCENE_DEFAULT ||
                         (has_scene ? (scene->id != 0 && object->id == scene->id) ||
                                          eng_scene_starts_active(scene, object->id) ||
                                          !nmo_world_has(engine->world, object->id) ||
                                          nmo_world_class(engine->world, object->id) == NMO_CID_LEVEL
                                    : eng_object_starts_active(engine, object->id));
        bool any_active = false;
        for (uint32_t s = 0; s < object->script_count; s++) {
            int32_t script = *eng_index(engine, object->first_script + s);
            bool active = false;
            switch (mode) {
            case NMO_ENGINE_START_SCENE_DEFAULT:
                active = has_scene
                             ? eng_scene_starts_active(scene,
                                                       NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[script].id)
                             : (eng_script_scene_flags(engine, &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[script]) &
                                CK_SCENEOBJECT_START_ACTIVATE) != 0;
                break;
            case NMO_ENGINE_START_ALL:
                active = true;
                break;
            case NMO_ENGINE_START_NONE:
                break; /* reset all the same, so a later activation without reset starts it */
            }
            eng_behavior_activate(engine, script, active, true);
            NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[script].scene_active = active; /* CKScene::Launch: no callback */
            if (active) {
                any_active = true;
                eng_emit(engine, NMO_ENGINE_EVENT_ACTIVATE, script, 0, 1);
            }
        }
        if ((any_active || eng_object_kinds_automatic(engine, object->id)) && object->active) {
            if (!eng_list_object(engine, object)) {
                engine->started = false;
                eng_leave_callback_scope(engine);
                return NMO_ERR_NOMEM;
            }
        }
    }
    for (size_t i = 0; i < scene->members.count; i++) {
        eng_scene_member_t *member = &NMO_ARRAY_DATA(eng_scene_member_t, &scene->members)[i];
        member->flags &= ~(uint32_t)CK_SCENEOBJECT_ACTIVE;
        if (mode == NMO_ENGINE_START_ALL ||
            (mode == NMO_ENGINE_START_SCENE_DEFAULT &&
             (member->flags & CK_SCENEOBJECT_START_ACTIVATE) != 0)) {
            member->flags |= CK_SCENEOBJECT_ACTIVE;
        }
    }
    eng_sort_listed(engine);
    eng_warn_new_scene(engine);
    if (engine->has_level_scene) eng_managers_lifecycle(engine, ENG_MANAGER_POST_LAUNCH_SCENE);
    if (!engine->shutdown_requested) {
        engine->playing = true;
        eng_managers_lifecycle(engine, ENG_MANAGER_PLAY);
    }
    if (!engine->shutdown_requested) eng_vm_prepare_scripts(engine);
    engine->reset_pending = false;
    eng_leave_callback_scope(engine);
    return engine->shutdown_requested ? NMO_ERR_INVALID_STATE : NMO_OK;
}

/* CKContext::WarnAllBehaviors(CKM_BEHAVIORNEWSCENE), as CKLevel::LaunchScene ends: every block
   that has an owner hears of the scene */
static void eng_warn_new_scene(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->nodes.count && !engine->shutdown_requested; i++) {
        if (NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[i].uses_function && NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[i].owner != 0) {
            eng_block_callback(engine, (int32_t)i, NMO_ENGINE_MSG_NEWSCENE);
        }
    }
}

static void eng_queue_scene(nmo_engine_t *engine, nmo_object_id_t id, int32_t activity, int32_t reset)
{
    engine->scene_launch = true;
    engine->scene_launch_id = id;
    engine->scene_launch_activity = activity;
    engine->scene_launch_reset = reset;
}

void eng_launch_level_scene(nmo_engine_t *engine, int32_t activity, int32_t reset)
{
    eng_queue_scene(engine, 0, activity, reset);
}

void eng_request_scene(nmo_engine_t *engine, nmo_object_id_t id, int32_t activity, int32_t reset)
{
    const eng_scene_t *scene = eng_scene_by_id(engine, id);
    if (scene != NULL && (scene->id != eng_current_scene_id(engine) || reset == CK_SCENEOBJECTRESET_RESET)) {
        eng_queue_scene(engine, scene->id, activity, reset);
    }
}

void nmo_engine_request_scene(nmo_engine_t *engine, nmo_object_id_t scene, int32_t activity, int32_t reset)
{
    if (engine != NULL) eng_request_scene(engine, scene, activity, reset);
}

/* CKContext::Reset calls Scene::Launch, which updates descriptors and
 * restores initial values, without structurally activating the scripts. */
nmo_status_t eng_reset_current_scene(nmo_engine_t *engine)
{
    uint32_t object_count = 0;
    (void)eng_beobjects_slice(engine, &object_count);
    if (object_count > 0 && !NMO_ARRAY_RESERVE(eng_listed_t, &engine->listed, object_count, engine->world_allocator)) {
        return NMO_ERR_NOMEM;
    }
    engine->scene_launch = false;
    const eng_scene_t *scene = eng_current_scene(engine);
    for (size_t i = 0; i < scene->members.count; i++) {
        eng_scene_member_t *entry = &NMO_ARRAY_DATA(eng_scene_member_t, &scene->members)[i];
        nmo_object_id_t id = entry->id;
        if (!nmo_world_has(engine->world, id)) continue;
        uint32_t flags = entry->flags;
        bool listed = false;
        if ((flags & CK_SCENEOBJECT_START_ACTIVATE) != 0) {
            flags |= CK_SCENEOBJECT_ACTIVE;
            listed = true;
        } else if ((flags & CK_SCENEOBJECT_START_DEACTIVATE) != 0) {
            flags &= ~(uint32_t)CK_SCENEOBJECT_ACTIVE;
        } else if ((flags & CK_SCENEOBJECT_START_LEAVE) != 0) {
            listed = (flags & CK_SCENEOBJECT_ACTIVE) != 0;
        }
        entry->flags = flags;
        bool active = (flags & CK_SCENEOBJECT_ACTIVE) != 0;
        int32_t node = eng_map_get(&engine->node_map, id);
        int32_t entity = eng_entity_index(engine, id);
        eng_object_t *object = eng_beobject_find(engine, id);
        if (node >= 0) NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].scene_active = active;
        if (entity >= 0) eng_entity_at(engine, entity)->scene_active = active;
        if (object != NULL) {
            object->active = active;
            if (listed && object->script_count > 0 &&
                !eng_list_object(engine, object)) {
                return NMO_ERR_NOMEM;
            }
        }
        if ((flags & CK_SCENEOBJECT_START_RESET) != 0) eng_restore_ic(engine, id);
    }
    eng_sort_listed(engine);
    return NMO_OK;
}

nmo_status_t eng_activate_level_scripts(nmo_engine_t *engine)
{
    uint32_t object_count = 0;
    eng_object_t *objects = eng_beobjects_slice(engine, &object_count);
    for (uint32_t i = 0; i < object_count; ++i) {
        const eng_object_t *owner = &objects[i];
        if (owner->destroyed) continue;
        if (owner->id != engine->level_id && !eng_scene_contains(&engine->level_scene, owner->id) &&
            eng_object_class(engine, owner->id) != NMO_CID_SCENE) continue;
        for (uint32_t s = 0; s < owner->script_count; ++s) {
            int32_t script = *eng_index(engine, owner->first_script + s);
            if ((NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[script].flags & CKBEHAVIOR_SCRIPT) != 0)
                eng_behavior_activate(engine, script, true, true);
        }
    }
    eng_queue_scene(engine, eng_current_scene_id(engine),
                    CK_SCENEOBJECTACTIVITY_SCENEDEFAULT, CK_SCENEOBJECTRESET_RESET);
    return eng_launch_pending_scene(engine);
}

/*
 * CKLevel::LaunchScene of the level scene (CKScene::Init): the behavior
 * manager empties; each object of the scene resets to its initial value and
 * becomes active or not as the options say (the scene's flags for their
 * defaults); a script activates or deactivates so, keeping its activity
 * with Do Nothing; the active objects with scripts are processed again.
 */
static bool eng_list_scene_host(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_object_t *owner = eng_beobject_find(engine, id);
    if (owner != NULL && !owner->destroyed && owner->script_count > 0) {
        owner->active = true;
        return eng_list_object(engine, owner);
    }
    return true;
}

static nmo_status_t eng_launch_pending_scene(nmo_engine_t *engine)
{
    engine->scene_launch = false;
    eng_scene_t *scene = eng_scene_by_id(engine, engine->scene_launch_id);
    if (scene == NULL) return NMO_OK; /* The requested scene was deleted before PreProcess. */
    nmo_status_t status = eng_scene_prepare_ics(engine, scene);
    if (status != NMO_OK) return status;
    uint32_t object_count = 0;
    (void)eng_beobjects_slice(engine, &object_count);
    if (object_count > 0 && !NMO_ARRAY_RESERVE(eng_listed_t, &engine->listed, object_count, engine->world_allocator)) {
        return NMO_ERR_NOMEM;
    }

    int32_t activity = engine->scene_launch_activity;
    int32_t reset_mode = engine->scene_launch_reset;
    engine->scene_transition.previous = eng_current_scene_id(engine);
    engine->scene_transition.next = scene->id;
    eng_managers_lifecycle(engine, ENG_MANAGER_PRE_LAUNCH_SCENE);
    if (engine->shutdown_requested) return NMO_ERR_INVALID_STATE;
    scene = eng_scene_by_id(engine, engine->scene_transition.next);
    if (scene == NULL) return NMO_OK;
    bool switching = scene != eng_current_scene(engine);
    engine->current_scene = scene == &engine->level_scene ? 0 : scene->id;
    for (size_t k = 0; k < engine->listed.count; k++) {
        eng_object_t *entry = eng_beobject_held(engine, NMO_ARRAY_DATA(eng_listed_t, &engine->listed)[k].id);
        if (entry != NULL) entry->listed = false;
    }
    engine->listed.count = 0;
    engine->pending_objects.count = 0;
    /* CKLevel::LaunchScene clears both the behavior list and pending object requests. */
    eng_object_t *objects = eng_beobjects_slice(engine, &object_count);
    for (uint32_t i = 0; i < object_count; i++) {
        eng_object_t *object = &objects[i];
        object->next_frame = 0;
        object->next_frame_asked = false;
        if (switching && !eng_scene_contains(scene, object->id)) object->active = false;
    }
    if (switching) {
        for (size_t i = 0; i < engine->nodes.count; i++) NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[i].scene_active = false;
        for (size_t i = 0; i < eng_entity_count(engine); i++) {
            eng_entity_t *entity = eng_entity_at(engine, i);
            if (!eng_scene_contains(scene, entity->id)) entity->scene_active = false;
        }
    }
    if (!eng_list_scene_host(engine, engine->level_id) ||
        !eng_list_scene_host(engine, scene->id)) {
        return NMO_ERR_NOMEM;
    }
    if ((scene->environment_settings & CK_SCENE_USEENVIRONMENTSETTINGS) != 0) {
        eng_scene_apply_environment(engine, scene);
    }

    for (size_t i = 0; i < eng_current_scene(engine)->members.count; i++) {
        eng_scene_member_t *desc = &NMO_ARRAY_DATA(eng_scene_member_t, &eng_current_scene(engine)->members)[i];
        nmo_object_id_t id = desc->id;
        if (!nmo_world_has(engine->world, id)) continue;
        uint32_t flags = desc->flags;
        bool active = activity == CK_SCENEOBJECTACTIVITY_ACTIVATE;
        bool nothing = activity == CK_SCENEOBJECTACTIVITY_DONOTHING;
        bool reset = reset_mode == CK_SCENEOBJECTRESET_RESET ||
                     (reset_mode == CK_SCENEOBJECTRESET_SCENEDEFAULT && (flags & CK_SCENEOBJECT_START_RESET) != 0);
        if (activity == CK_SCENEOBJECTACTIVITY_SCENEDEFAULT) {
            active = (flags & CK_SCENEOBJECT_START_ACTIVATE) != 0;
            nothing = (flags & CK_SCENEOBJECT_START_LEAVE) != 0;
        }
        if (reset) {
            eng_restore_ic(engine, id);
            if (engine->shutdown_requested) return NMO_ERR_INVALID_STATE;
            /* READSTATE can change the descriptor list. */
            desc = eng_find_scene_member(eng_current_scene(engine), id);
            if (desc == NULL) continue;
        }
        bool now_active = nothing ? (desc->flags & CK_SCENEOBJECT_ACTIVE) != 0 : active;
        int32_t node = eng_map_get(&engine->node_map, id);
        if (node >= 0) {
            if (nothing) {
                reset = false;
                now_active = nmo_engine_behavior_is_active(engine, id);
            }
            eng_clear_script_request(engine, &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node]);
            eng_behavior_activate(engine, node, now_active, reset);
            NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].scene_active = now_active;
        } else {
            int32_t entity = eng_entity_index(engine, id);
            if (entity >= 0) eng_entity_at(engine, entity)->scene_active = now_active;
            eng_object_t *object = eng_beobject_find(engine, id);
            if (object != NULL) {
                object->active = now_active;
                if (now_active && object->script_count > 0 &&
                    !eng_list_object(engine, object)) {
                    return NMO_ERR_NOMEM;
                }
            }
        }
        desc->flags = now_active ? desc->flags | CK_SCENEOBJECT_ACTIVE : desc->flags & ~(uint32_t)CK_SCENEOBJECT_ACTIVE;
    }
    eng_sort_listed(engine);
    eng_warn_new_scene(engine);
    if (engine->shutdown_requested) return NMO_ERR_INVALID_STATE;
    eng_managers_lifecycle(engine, ENG_MANAGER_POST_LAUNCH_SCENE);
    return engine->shutdown_requested ? NMO_ERR_INVALID_STATE : NMO_OK;
}

nmo_status_t nmo_engine_activate_script(nmo_engine_t *engine, nmo_object_id_t script_id,
                                        bool active, bool reset)
{
    if (engine == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (engine->shutdown_requested) return NMO_ERR_INVALID_STATE;
    int32_t index = eng_map_get(&engine->node_map, script_id);
    if (index < 0 || eng_destroyed(engine, script_id) ||
        (NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index].flags & CKBEHAVIOR_SCRIPT) == 0) {
        return NMO_ERR_NOT_FOUND;
    }
    if (!eng_in_scene(engine, script_id)) return NMO_OK;
    eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index];
    const eng_object_t *object = eng_beobject_find(engine, node->owner);
    /*
     * CKScene::ActivateScript in the current scene: its owner joins if active
     * there; the script's blocks hear of it when its activity in the scene changes.
     */
    if (!(node->flags & ENG_NEXT_FRAME_FLAGS)) ++engine->pending_scripts;
    if (active) {
        if (object != NULL && (object->active ||
                               eng_object_class(engine, node->owner) == NMO_CID_LEVEL) &&
            !object->destroyed) {
            eng_object_next_frame(engine, node->owner, 1);
        }
        node->flags |= CKBEHAVIOR_ACTIVATENEXTFRAME;
        if (reset) {
            node->flags |= CKBEHAVIOR_RESETNEXTFRAME;
        }
        node->flags &= ~(uint32_t)CKBEHAVIOR_DEACTIVATENEXTFRAME;
    } else {
        node->flags |= CKBEHAVIOR_DEACTIVATENEXTFRAME;
        node->flags &= ~(uint32_t)(CKBEHAVIOR_ACTIVATENEXTFRAME | CKBEHAVIOR_RESETNEXTFRAME);
    }
    eng_scene_member_t *desc = eng_find_scene_member(eng_current_scene(engine), script_id);
    if (desc != NULL) desc->flags = active ? desc->flags | CK_SCENEOBJECT_ACTIVE
                                         : desc->flags & ~(uint32_t)CK_SCENEOBJECT_ACTIVE;
    if (node->scene_active != active) {
        node->scene_active = active;
        eng_enter_callback_scope(engine);
        eng_graph_callback(engine, index,
                           active ? NMO_ENGINE_MSG_ACTIVATESCRIPT : NMO_ENGINE_MSG_DEACTIVATESCRIPT);
        eng_leave_callback_scope(engine);
        if (engine->shutdown_requested) return NMO_ERR_INVALID_STATE;
    }
    return NMO_OK;
}

void nmo_engine_activate_object_scripts(nmo_engine_t *engine, nmo_object_id_t id, bool reset)
{
    const eng_object_t *object = eng_beobject_find(engine, id);
    if (object == NULL) return;
    for (uint32_t i = 0; !engine->shutdown_requested && i < object->script_count; ++i) {
        int32_t script = *eng_index(engine, object->first_script + i);
        nmo_engine_activate_script(engine, NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[script].id, true, reset);
        if (engine->shutdown_requested) break;
        object = eng_beobject_find(engine, id);
        if (object == NULL) break;
    }
}

nmo_status_t nmo_engine_activate_object_ex(nmo_engine_t *engine, nmo_object_id_t object_id,
                                          bool active, bool reset)
{
    if (engine == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (engine->shutdown_requested) return NMO_ERR_INVALID_STATE;
    if (!eng_in_scene(engine, object_id)) return NMO_OK;
    if (eng_destroyed(engine, object_id)) return NMO_ERR_NOT_FOUND;
    eng_scene_member_t *desc = eng_find_scene_member(eng_current_scene(engine), object_id);
    bool was_active = desc != NULL ? (desc->flags & CK_SCENEOBJECT_ACTIVE) != 0
                                   : nmo_engine_object_is_active(engine, object_id);
    if (desc != NULL) desc->flags = active ? desc->flags | CK_SCENEOBJECT_ACTIVE
                                         : desc->flags & ~(uint32_t)CK_SCENEOBJECT_ACTIVE;
    int32_t entity = eng_entity_index(engine,object_id);
    if (entity >= 0) eng_entity_at(engine, entity)->scene_active = active;
    if (active && !was_active && reset && desc != NULL &&
        (desc->flags & CK_SCENEOBJECT_START_RESET) != 0) {
        eng_restore_ic(engine, object_id);
    }
    eng_object_t *object = eng_beobject_find(engine, object_id);
    if (object == NULL) {
        return NMO_OK; /* An entity without scripts still has scene activity. */
    }
    /* CKScene::ActivateBeObject in the current scene: its scripts' blocks hear of it */
    if (object->active != active && !object->destroyed) {
        object->active = active;
        eng_object_next_frame(engine, object_id, active ? 1 : -1);
        eng_enter_callback_scope(engine);
        for (uint32_t s = 0; s < object->script_count; s++) {
            int32_t script = *eng_index(engine, object->first_script + s);
            eng_graph_callback(engine, script,
                               active ? NMO_ENGINE_MSG_ACTIVATESCRIPT
                                      : NMO_ENGINE_MSG_DEACTIVATESCRIPT);
            if (engine->shutdown_requested) break;
            object = eng_beobject_find(engine, object_id);
            if (object == NULL) break;
        }
        eng_leave_callback_scope(engine);
        if (engine->shutdown_requested) return NMO_ERR_INVALID_STATE;
    }
    return NMO_OK;
}

nmo_status_t nmo_engine_activate_object(nmo_engine_t *engine, nmo_object_id_t object_id, bool active)
{
    return nmo_engine_activate_object_ex(engine, object_id, active, false);
}

bool nmo_engine_object_is_active(const nmo_engine_t *engine, nmo_object_id_t object_id)
{
    if (engine == NULL || !nmo_world_has(engine->world, object_id)) return false;
    if (engine->has_level_scene || engine->current_scene != 0)
        return eng_current_scene_object_is_active(engine, object_id);

    const eng_object_t *object = eng_beobject_find(engine, object_id);
    if (object != NULL) return object->active;
    int32_t entity = eng_entity_index(engine,object_id);
    return entity < 0 || eng_entity_at(engine, entity)->scene_active;
}

/* The activity flags an object or script was saved with; false when it has none. */
bool eng_saved_activity(nmo_engine_t *engine, nmo_object_id_t id, uint32_t *out_flags)
{
    nmo_world_row_t row;
    if (!nmo_world_resolve(engine->world, id, &row)) {
        return false;
    }
    if (row.class_id == NMO_CID_BEHAVIOR) {
        const eng_module_t *graph = NULL;
        const nmo_behavior_state_t *state = eng_graph_state(engine, id, NMO_CID_BEHAVIOR, &graph);
        *out_flags = state != NULL ? state->single_activity_flags : 0u;
        return state != NULL && state->has_single_activity;
    }
    const nmo_beobject_state_t *be = nmo_world_row_get(&row, NMO_CID_BEOBJECT);
    *out_flags = be != NULL ? be->single_activity_flags : 0u;
    return be != NULL && be->has_single_activity;
}

/*
 * CKScene::AddObject in the level scene: an object (or script) saved with
 * activity flags activates when they say START_ACTIVATE, a reset with
 * START_RESET, or deactivates with START_DEACTIVATE.
 */
static void eng_add_to_scene(nmo_engine_t *engine, nmo_object_id_t id, bool script)
{
    uint32_t flags = 0;
    if (!eng_saved_activity(engine, id, &flags)) {
        return;
    }
    bool reset = (flags & CK_SCENEOBJECT_START_RESET) != 0;
    if (flags & CK_SCENEOBJECT_START_ACTIVATE) {
        if (script) {
            nmo_engine_activate_script(engine, id, true, reset);
        } else {
            nmo_engine_activate_object(engine, id, true);
        }
    } else if (flags & CK_SCENEOBJECT_START_DEACTIVATE) {
        if (script) {
            nmo_engine_activate_script(engine, id, false, false);
        } else {
            nmo_engine_activate_object(engine, id, false);
        }
    }
}

bool nmo_engine_parent_script_is_active(const nmo_engine_t *engine, nmo_object_id_t behavior_id)
{
    int32_t index = engine != NULL ? eng_map_get(&engine->node_map, behavior_id) : -1;
    const eng_node_t *node = index >= 0 ? &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index] : NULL;
    if (node == NULL || eng_destroyed(engine, behavior_id) || node->owner == 0) {
        return false;
    }
    if (nmo_world_class(engine->world, node->owner) == NMO_CID_LEVEL) {
        return true;
    }
    if (!eng_in_scene(engine, node->owner)) {
        return false;
    }
    while (node->parent >= 0) {
        node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node->parent];
    }
    return node->scene_active;
}

void eng_remove_from_level_scene(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_scene_remove(&engine->level_scene, id);
    int32_t node = eng_map_get(&engine->node_map, id);
    if (node >= 0 && engine->has_level_scene && engine->current_scene == 0) {
        NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].scene_active = false;
    }
}

/* CKLevel::AddObject: the object is in the Level scene from now on. */
void eng_add_to_level_scene(nmo_engine_t *engine, nmo_object_id_t id)
{
    if (id != 0 && !eng_scene_contains(&engine->level_scene, id)) {
        if (!engine->has_level_scene) {
            eng_map_put(&engine->level_scene.objects, id, 1);
            return;
        }
        uint32_t flags = 0;
        if (!eng_saved_activity(engine, id, &flags)) {
            flags = CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET;
        }
        eng_scene_insert(&engine->level_scene, id, flags);
    }
}

void eng_add_module_to_level(nmo_engine_t *engine, int32_t module)
{
    /* CKBeObject::AddToScene: the object, then its scripts */
    int32_t count = nmo_engine_loaded_object_count(engine, module);
    for (int32_t i = 0; i < count; i++) {
        nmo_object_id_t id = nmo_engine_loaded_object(engine, module, i);
        eng_add_to_level_scene(engine, id);
        /* CKScene::AddObject: an object saved with an initial value keeps its state now as one */
        uint32_t flags = 0;
        if (eng_saved_activity(engine, id, &flags) && (flags & CK_SCENEOBJECT_INTERNAL_IC) != 0) {
            eng_capture_scene_ic(engine, &engine->level_scene, id);
        }
        if (engine->current_scene == 0) eng_add_to_scene(engine, id, false);
        const eng_object_t *object = eng_beobject_find(engine, id);
        if (object == NULL) {
            continue; /* no script: nothing for the behavior manager */
        }
        for (uint32_t s = 0; s < object->script_count; s++) {
            int32_t script = *eng_index(engine, object->first_script + s);
            eng_add_to_scene(engine, NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[script].id, true);
        }
    }
}

void nmo_engine_destroy_object(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_destroy_objects(engine, &id, 1, NULL);
}

void eng_destroy_object_now(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_bump_vm_epoch(engine);
    if (engine == NULL || id == 0 || eng_destroyed(engine, id)) {
        return;
    }
    eng_notify_parameter_delete(engine, id);
    eng_param_t *value = eng_live_value_parameter(engine, id);
    if (value != NULL && value->array_value) eng_param_release_data(engine, value);
    eng_retire_object_attributes(engine, id);
    eng_array_t *array = eng_find_array(engine, id);
    if (array != NULL) eng_retire_array(engine, array);
    /* The references to it go, then its own state: the modules' (CKObject::PreDelete), then
       the kernel's 3D entity */
    eng_managers_forget_object(engine, id);
    nmo_class_id_t class_id = nmo_world_class(engine->world, id);
    eng_object_kinds_pre_delete(engine, class_id, id);
    eng_entity_pre_delete(engine, id);
    eng_retire_graph_object(engine, id, class_id);
    eng_forget_object(engine, id);
    eng_remove_scene_memberships(engine, id, 0);
    eng_object_t *object = eng_beobject_find(engine, id);
    if (object != NULL) {
        if (object->listed) {
            eng_object_next_frame(engine, id, -1);
        }
        object->active = false;
        object->destroyed = true;
        while (object->script_count > 0) {
            int32_t script = *eng_index(engine, object->first_script);
            eng_destroy_object_now(engine, NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[script].id);
            object = eng_beobject_held(engine, id);
            if (object == NULL) break;
        }
        if (!eng_discard_object(engine, id)) eng_set_hidden(engine, id, true);
        eng_unmark_dynamic(engine, id);
        eng_entities_sync(engine);
        eng_forget_messages_for_object(engine, id);
        return;
    }
    int32_t node = eng_map_get(&engine->node_map, id);
    if (node >= 0) eng_retire_behavior(engine, node);
    if (!eng_discard_object(engine, id)) eng_set_hidden(engine, id, true);
    eng_unmark_dynamic(engine, id);
    eng_entities_sync(engine);
    eng_forget_messages_for_object(engine, id);
}

/*
 * CKObjectManager::PostProcess: the objects behaviors destroyed this frame,
 * then the dynamic objects, when Delete Dynamic Objects asked for it.
 */
static nmo_status_t eng_delete_dynamic_objects(nmo_engine_t *engine)
{
    nmo_status_t status = eng_finish_deferred_deletions(engine);
    if (status != NMO_OK) return status;
    if (!engine->dynamic.delete_all) {
        return NMO_OK;
    }
    engine->dynamic.delete_all = false;
    status = eng_destroy_dynamic_objects(engine);
    if (status != NMO_OK) engine->dynamic.delete_all = true;
    return status;
}

nmo_status_t eng_destroy_dynamic_objects(nmo_engine_t *engine)
{
    if (eng_should_defer_deletion(engine)) return NMO_ERR_INVALID_STATE;
    nmo_status_t status = NMO_OK;
    nmo_array_t batch = engine->dynamic.objects;
    eng_map_t batch_map = engine->dynamic.object_map;
    size_t batch_dead = engine->dynamic.dead_count;
    engine->dynamic.objects = (nmo_array_t){0};
    engine->dynamic.object_map = (eng_map_t){.allocator = engine->world_allocator};
    engine->dynamic.dead_count = 0u;
    nmo_object_id_t *ids = NMO_ARRAY_DATA(nmo_object_id_t, &batch);
    if (batch_dead > 0u) {
        size_t write = 0u;
        for (size_t i = 0u; i < batch.count; i++) {
            if (ids[i] != 0u) {
                ids[write] = ids[i];
                (void)eng_map_put(&batch_map, ids[i], (int32_t)write);
                write++;
            }
        }
        batch.count = write;
    }
    engine->dynamic.deleting_map = batch_map;
    engine->dynamic.deleting_ids = ids;
    engine->dynamic.deleting_count = batch.count;
    if (batch.count != 0) status = eng_destroy_objects(engine, ids, (int32_t)batch.count, NULL);
    batch_map = engine->dynamic.deleting_map;
    engine->dynamic.deleting_map = (eng_map_t){.allocator = engine->world_allocator};
    engine->dynamic.deleting_ids = NULL;
    engine->dynamic.deleting_count = 0;
    if (status != NMO_OK) {
        if (engine->dynamic.objects.count == 0u) {
            eng_map_release(&engine->dynamic.object_map);
            engine->dynamic.objects = batch;
            engine->dynamic.object_map = batch_map;
            engine->dynamic.dead_count = 0u;
        } else {
            for (size_t i = 0u; i < batch.count; i++) {
                eng_mark_dynamic(engine, ids[i]);
            }
            eng_map_release(&batch_map);
            nmo_array_dispose(&batch);
        }
        return status;
    }
    eng_map_release(&batch_map);
    nmo_array_dispose(&batch);
    return NMO_OK;
}

bool nmo_engine_exit_requested(const nmo_engine_t *engine)
{
    return engine != NULL && (engine->host.exit_requested || engine->shutdown_requested);
}

static nmo_status_t step_frame(nmo_engine_t *engine, float raw_ms, float delta_ms)
{
    if (!engine->started || engine->ending || engine->shutdown_requested || engine->resetting ||
        engine->stepping || engine->saving || engine->callback_depth || engine->owner_change_depth != 0) {
        return NMO_ERR_INVALID_STATE;
    }
    if (engine->failed) return NMO_ERR_VALIDATION_FAILED;
    if (!engine->playing) return NMO_OK;
    nmo_array_t calls = {0};
    nmo_status_t status = eng_prepare_frame_calls(engine, &calls);
    if (status != NMO_OK) return status;
    engine->stepping = true;
    engine->frame_calls = &calls;
    eng_entities_sync(engine);
    engine->delta = delta_ms;
    engine->raw_delta = raw_ms;
    /* CKTimeManager::PreProcess: the last frame's statistics become the profile's */
    engine->profile.last = engine->profile.frame;
    engine->profile.last.frame_time = raw_ms;
    memset(&engine->profile.frame, 0, sizeof(engine->profile.frame));
    status = eng_managers_begin_frame(engine); /* input, sound and MIDI */
    if (status == NMO_OK) {
        eng_clear_console(engine);
        eng_entities_save_last_frame(engine); /* CKRenderManager::PreProcess */
        status = eng_managers_pre_process(engine);
    }
    /* A failed begin/pre schedule snapshot ran no Time Manager. Do not
       publish a frame end or advance the frame number on a retry. */
    if (status == NMO_ERR_NOMEM) goto finish_step;
    if (status == NMO_OK) status = eng_managers_after_pre_process(engine);
    if (status == NMO_OK && engine->scene_launch) status = eng_launch_pending_scene(engine);
    if (status == NMO_OK && !engine->shutdown_requested) {
        eng_emit(engine, NMO_ENGINE_EVENT_FRAME_BEGIN, -1, 0, 0);
        engine->dynamic.defer = true;
        if (!engine->shutdown_requested) {
            status = engine->failed ? NMO_ERR_VALIDATION_FAILED : eng_manager_execute(engine);
        }
        engine->dynamic.defer = false;
    }
    if (status == NMO_OK && !engine->shutdown_requested) {
        eng_dispatch_messages(engine); /* CKMessageManager::PostProcess */
        status = eng_managers_post_process(engine);
    }
    if (status == NMO_OK) status = eng_managers_after_post_process(engine);
    if (status == NMO_OK) status = eng_delete_dynamic_objects(engine);
    if (status == NMO_OK && !engine->failed) status = eng_managers_end_frame(engine);
    if (engine->failed) {
        status = NMO_ERR_VALIDATION_FAILED;
    }
    if (engine->shutdown_requested) status = NMO_ERR_INVALID_STATE;
    eng_emit(engine, NMO_ENGINE_EVENT_FRAME_END, -1, 0, (int32_t)status);
    engine->frame++;
    engine->frame_start_time = engine->time;
    if (ENG_UNLIKELY(engine->options.exec_flags & NMO_ENGINE_EXEC_VERIFY_VM)) {
        engine->vm_host->verification_size = 0;
        if (status == NMO_OK && !engine->shutdown_requested) status = eng_vm_capture(engine);
    }
finish_step:
#ifdef NMO_COW_ENABLED
    if (ENG_UNLIKELY(engine->param_borrow_count)) eng_param_release_borrows(engine);
#endif
    engine->frame_calls = NULL;
    if (calls.data) nmo_array_dispose(&calls);
    engine->stepping = false;
    eng_engine_finish_shutdown(engine);
    return engine->shutdown_requested ? NMO_ERR_INVALID_STATE : status;
}

nmo_status_t nmo_engine_step(nmo_engine_t *engine, float delta_ms)
{
    if (engine == NULL || !isfinite(delta_ms) || delta_ms < 0.0f) return NMO_ERR_INVALID_ARGUMENT;
    if (!eng_engine_on_owner_thread(engine)) return NMO_ERR_INVALID_STATE;
    return step_frame(engine, delta_ms, delta_ms);
}

nmo_status_t nmo_engine_step_elapsed(nmo_engine_t *engine, float elapsed_ms)
{
    if (engine == NULL || !isfinite(elapsed_ms) || elapsed_ms < 0.0f) return NMO_ERR_INVALID_ARGUMENT;
    if (!eng_engine_on_owner_thread(engine)) return NMO_ERR_INVALID_STATE;
    float delta_ms = nmo_engine_frame_delta(engine, elapsed_ms);
    if (!isfinite(delta_ms)) return NMO_ERR_INVALID_ARGUMENT;
    return step_frame(engine, elapsed_ms, delta_ms);
}

void nmo_engine_render_profile(nmo_engine_t *engine, bool enable)
{
    engine->profile.enabled = enable;
}

nmo_engine_behavior_statistics_t nmo_engine_behavior_statistics(const nmo_engine_t *engine)
{
    const eng_stats_t *stats = &engine->profile.last;
    return (nmo_engine_behavior_statistics_t){
        .frame_time = stats->frame_time,
        .active_objects_executed = stats->active_objects_executed,
        .behaviors_executed = stats->behaviors_executed,
        .building_blocks_executed = stats->building_blocks_executed,
        .links_parsed = stats->links_parsed,
        .links_delayed = stats->links_delayed,
    };
}
