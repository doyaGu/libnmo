/** Host run state; graph activation and document construction stay independent. */
#include "../engine_internal.h"
#include "format/nmo_object.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_repository.h"

#include <stdlib.h>

void eng_lifecycle_notify(nmo_engine_t *engine, uint32_t message)
{
    size_t count = engine->nodes.count;
    for (size_t i = 0; i < count &&
         (!engine->shutdown_requested || message == NMO_ENGINE_MSG_POSTSAVE); i++) {
        if (engine->nodes.data[i].uses_function && engine->nodes.data[i].owner != 0 &&
            eng_map_get(&engine->destroyed, engine->nodes.data[i].id) < 0) {
            eng_block_callback(engine, (int32_t)i, message);
        }
    }
}

nmo_status_t nmo_engine_save(nmo_engine_t *engine, const nmo_engine_save_callbacks_t *callbacks)
{
    if (engine == NULL || callbacks == NULL || callbacks->capture_objects == NULL ||
        callbacks->write == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (!eng_engine_on_owner_thread(engine) || !engine->started || engine->ending ||
        engine->shutdown_requested || engine->resetting || engine->saving || engine->stepping ||
        engine->owner_change_depth != 0) return NMO_ERR_INVALID_STATE;

    const nmo_engine_save_callbacks_t stages = *callbacks;
    engine->saving = true;
    eng_enter_callback_scope(engine);
    eng_managers_lifecycle(engine, ENG_MANAGER_PRE_SAVE);
    nmo_status_t status = NMO_OK;
    if (!engine->shutdown_requested && stages.prepare != NULL)
        status = stages.prepare(engine, stages.user);
    if (status == NMO_OK && !engine->shutdown_requested) {
        eng_lifecycle_notify(engine, NMO_ENGINE_MSG_PRESAVE);
        if (!engine->shutdown_requested) status = stages.capture_objects(engine, stages.user);
        eng_lifecycle_notify(engine, NMO_ENGINE_MSG_POSTSAVE);
    }
    if (status == NMO_OK && !engine->shutdown_requested) {
        eng_managers_lifecycle(engine, ENG_MANAGER_SAVE_DATA);
        if (!engine->shutdown_requested) status = stages.write(engine, stages.user);
    }
    eng_managers_lifecycle(engine, ENG_MANAGER_POST_SAVE);
    engine->saving = false;
    eng_leave_callback_scope(engine);
    return engine->shutdown_requested ? NMO_ERR_INVALID_STATE : status;
}

static void object_reset(nmo_engine_t *engine, void *state)
{
    (void)state;
    nmo_object_id_t *dynamic = engine->dynamic.objects.data;
    size_t count = engine->dynamic.objects.count;
    engine->dynamic.objects.data = NULL;
    engine->dynamic.objects.count = engine->dynamic.objects.capacity = 0;
    if (count > 0) eng_destroy_objects(engine, dynamic, (int32_t)count, NULL);
    free(dynamic);
}

static void message_reset(nmo_engine_t *engine, void *state)
{
    (void)state;
    eng_reset_messages(engine);
}

static void time_reset(nmo_engine_t *engine, void *state)
{
    (void)state;
    engine->time = 0;
    engine->frame_start_time = 0;
}

static void time_pre_process(nmo_engine_t *engine, void *state)
{
    (void)state;
    engine->time += engine->delta;
}

static void core_pause(nmo_engine_t *engine, void *state)
{
    (void)state;
    eng_lifecycle_notify(engine, NMO_ENGINE_MSG_PAUSE);
}

static void core_play(nmo_engine_t *engine, void *state)
{
    (void)state;
    eng_lifecycle_notify(engine, NMO_ENGINE_MSG_RESUME);
}

nmo_status_t eng_register_lifecycle_managers(nmo_engine_t *engine)
{
    /* These identities participate in CKContext's table even when their hooks
       run in a different layer of the engine. */
    static const eng_manager_desc_t core[] = {
        {.name = "Object Manager", .guid = NMO_GUID_INIT(0x7cbb3b91, 0), .reset = object_reset},
        {.name = "Parameter Manager", .guid = NMO_GUID_INIT(0x9ce57ab6, 0)},
        {.name = "Attribute Manager", .guid = NMO_GUID_INIT(0x3d242466, 0)},
        {.name = "Time Manager", .guid = NMO_GUID_INIT(0x89ce7b32, 0), .reset = time_reset,
         .pre_process = time_pre_process, .lifecycle_priority = {[ENG_MANAGER_PRE_PROCESS] = 30000}},
        {.name = "Message Manager", .guid = NMO_GUID_INIT(0x466a0fac, 0), .reset = message_reset},
        {.name = "Behavior Manager", .guid = NMO_GUID_INIT(0x58d621ae, 0), .pause = core_pause, .play = core_play},
        {.name = "Path Manager", .guid = NMO_GUID_INIT(0x15fd54b9, 0)},
        {.name = "Render Manager", .guid = NMO_GUID_INIT(0xa213c8d5, 0)},
    };
    for (size_t i = 0; i < sizeof(core) / sizeof(core[0]); i++) {
        nmo_status_t status = eng_add_manager(engine, &core[i], NULL);
        if (status != NMO_OK) return status;
    }
    return NMO_OK;
}

bool nmo_engine_is_playing(const nmo_engine_t *engine)
{
    return engine != NULL && engine->started && engine->playing;
}

nmo_status_t nmo_engine_pause(nmo_engine_t *engine)
{
    if (engine == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (!eng_engine_on_owner_thread(engine) || !engine->started || engine->resetting ||
        engine->ending || engine->shutdown_requested) {
        return NMO_ERR_INVALID_STATE;
    }
    if (engine->playing) {
        eng_managers_lifecycle(engine, ENG_MANAGER_PAUSE);
        engine->playing = false;
    }
    return engine->shutdown_requested ? NMO_ERR_INVALID_STATE : NMO_OK;
}

nmo_status_t nmo_engine_play(nmo_engine_t *engine)
{
    if (engine == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (!eng_engine_on_owner_thread(engine) || !engine->started || engine->resetting ||
        engine->ending || engine->shutdown_requested) {
        return NMO_ERR_INVALID_STATE;
    }
    if (!engine->playing) {
        eng_enter_callback_scope(engine);
        if (engine->reset_pending) {
            nmo_status_t status = eng_activate_level_scripts(engine);
            if (status != NMO_OK || engine->shutdown_requested) {
                eng_leave_callback_scope(engine);
                return engine->shutdown_requested ? NMO_ERR_INVALID_STATE : status;
            }
        }
        engine->playing = true;
        eng_managers_lifecycle(engine, ENG_MANAGER_PLAY);
        engine->reset_pending = false;
        eng_leave_callback_scope(engine);
    }
    return engine->shutdown_requested ? NMO_ERR_INVALID_STATE : NMO_OK;
}

static void eng_reset_level_objects(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->characters.entries.count; ++i) {
        nmo_object_id_t id = engine->characters.entries.data[i].id;
        if (eng_object_class(engine, id) == NMO_CID_CHARACTER) eng_character_flush_secondary(engine, id);
    }
    for (size_t i = 0; i < engine->modules.count; ++i) {
        const eng_module_t *module = &engine->modules.data[i];
        size_t count = 0;
        nmo_object_t **objects = nmo_object_repository_get_all(module->repo, &count);
        for (size_t j = 0; objects != NULL && j < count; ++j) {
            const nmo_object_t *object = objects[j];
            nmo_class_id_t cls = nmo_object_get_class_id(object);
            if (cls != NMO_CID_SYNCHRO && cls != NMO_CID_CRITICALSECTION && cls != NMO_CID_STATE) continue;
            nmo_object_id_t id = nmo_object_get_id(object);
            if (!eng_module_has(module, id)) continue;
            id = eng_module_id(module, id);
            if (eng_map_get(&engine->destroyed, id) >= 0) continue;
            eng_synchro_t *state = eng_synchro(engine, id);
            if (state == NULL) continue;
            state->arrived.count = state->passed.count = 0;
            state->in_section = 0;
            state->state_active = false;
        }
    }
}

nmo_status_t nmo_engine_reset(nmo_engine_t *engine)
{
    if (engine == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (!eng_engine_on_owner_thread(engine) || !engine->started || engine->failed ||
        engine->ending || engine->shutdown_requested ||
        engine->dynamic.defer || engine->resetting || engine->saving || engine->messages.dispatching ||
        engine->owner_change_depth != 0)
        return NMO_ERR_INVALID_STATE;

    engine->resetting = true;
    eng_managers_reset(engine);
    engine->playing = false;
    engine->reset_pending = true;
    if (!engine->has_level_scene || engine->shutdown_requested) {
        engine->resetting = false;
        eng_engine_finish_shutdown(engine);
        return engine->shutdown_requested ? NMO_ERR_INVALID_STATE : NMO_ERR_NOT_SUPPORTED;
    }
    eng_lifecycle_notify(engine, NMO_ENGINE_MSG_RESET);
    if (!engine->shutdown_requested) {
        eng_reset_level_objects(engine);
        eng_reset_current_scene(engine);
        eng_managers_lifecycle(engine, ENG_MANAGER_POST_RESET);
    }
    engine->resetting = false;
    eng_engine_finish_shutdown(engine);
    return engine->shutdown_requested ? NMO_ERR_INVALID_STATE : NMO_OK;
}
