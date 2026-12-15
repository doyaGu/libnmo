/**
 * @file sound_control.c
 * @brief Wave sound controls and sound manager updates.
 */

#include "audio_internal.h"
#include "engine/sdk/nmo_engine_sound.h"

#include "object/builtin/nmo_sound_schemas.h"
#include "object/nmo_class_ids.h"

#include <stdlib.h>
#include <string.h>

bool nmo_engine_sound_get_settings(nmo_engine_t *engine, nmo_object_id_t id,
    nmo_engine_sound_settings_t *out)
{
    const nmo_wavesound_state_t *state = engine != NULL && eng_sound(engine, id) != NULL
        ? eng_sound_state(engine, id) : NULL;
    if (state == NULL) return false;
    if (out != NULL) {
        *out = (nmo_engine_sound_settings_t){
            .pitch = eng_sound_pitch(state),
            .priority = state->priority,
            .cone = {state->cone_in_angle, state->cone_out_angle, state->cone_out_gain},
            .type = eng_sound_type(state),
            .looped = (state->state_flags & CK_WAVESOUND_LOOPED) != 0,
        };
    }
    return true;
}

void nmo_engine_block_play_sound(nmo_engine_block_t *block, nmo_object_id_t id,
    bool loop, float fade_in)
{
    eng_sound_t *sound = block != NULL ? eng_sound(block->engine, id) : NULL;
    if (sound != NULL) eng_sound_play(block, sound, loop, fade_in);
}

void nmo_engine_sound_stop(nmo_engine_t *engine, nmo_object_id_t id, float fade_out)
{
    eng_sound_t *sound = engine != NULL ? eng_sound(engine, id) : NULL;
    if (sound != NULL) eng_sound_stop(sound, fade_out);
}

bool nmo_engine_sound_pause(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_sound_t *sound = engine != NULL ? eng_sound(engine, id) : NULL;
    if (sound == NULL || !sound->playing || sound->paused) return false;
    sound->paused = true;
    return true;
}

bool nmo_engine_sound_resume(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_sound_t *sound = engine != NULL ? eng_sound(engine, id) : NULL;
    if (sound == NULL || !sound->paused) return false;
    sound->paused = false;
    return true;
}

bool nmo_engine_sound_read_control(nmo_engine_t *engine, nmo_object_id_t id,
    nmo_engine_sound_control_t control, float *value)
{
    const nmo_wavesound_state_t *state = engine != NULL && eng_sound(engine, id) != NULL
        ? eng_sound_state(engine, id) : NULL;
    if (state == NULL || value == NULL) {
        return false;
    }
    switch (control) {
    case NMO_ENGINE_SOUND_GAIN: *value = state->gain; return true;
    case NMO_ENGINE_SOUND_PITCH: *value = eng_sound_pitch(state); return true;
    case NMO_ENGINE_SOUND_PAN: *value = state->pan; return true;
    case NMO_ENGINE_SOUND_PRIORITY: *value = state->priority; return true;
    default: return false;
    }
}

/* A wave sound's settings to write, made the first time; NULL for no wave sound */
static nmo_wavesound_state_t *settings_mut(nmo_engine_t *engine, nmo_object_id_t id)
{
    return engine != NULL && eng_sound(engine, id) != NULL ? eng_sound_state_mut(engine, id) : NULL;
}

bool nmo_engine_sound_try_set_control(nmo_engine_t *engine, nmo_object_id_t id,
    nmo_engine_sound_control_t control, float value)
{
    nmo_wavesound_state_t *state = settings_mut(engine, id);
    if (state == NULL) return false;
    switch (control) {
    case NMO_ENGINE_SOUND_GAIN: state->gain = value; break;
    case NMO_ENGINE_SOUND_PITCH: state->pitch = value; break;
    case NMO_ENGINE_SOUND_PAN: state->pan = value; break;
    case NMO_ENGINE_SOUND_PRIORITY: state->priority = value; break;
    default: return false;
    }
    return true;
}

void nmo_engine_sound_set_control(nmo_engine_t *engine, nmo_object_id_t id,
    nmo_engine_sound_control_t control, float value)
{
    (void)nmo_engine_sound_try_set_control(engine, id, control, value);
}

void nmo_engine_sound_attach(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t entity)
{
    if (engine != NULL && eng_sound(engine, id) != NULL) eng_sound_set_attached(engine, id, entity);
}

void nmo_engine_sound_set_pose(nmo_engine_t *engine, nmo_object_id_t id,
    const float position[3], const float direction[3])
{
    if (position == NULL || direction == NULL) return;
    nmo_wavesound_state_t *state = settings_mut(engine, id);
    if (state == NULL) return;
    state->position = (nmo_vector_t){position[0], position[1], position[2]};
    state->direction = (nmo_vector_t){direction[0], direction[1], direction[2]};
}

void nmo_engine_sound_set_cone(nmo_engine_t *engine, nmo_object_id_t id,
    float inner, float outer, float outside_gain)
{
    nmo_wavesound_state_t *state = settings_mut(engine, id);
    if (state == NULL) return;
    state->cone_out_gain = outside_gain;
    state->cone_in_angle = inner;
    state->cone_out_angle = outer;
}

void nmo_engine_sound_set_min_distance(nmo_engine_t *engine, nmo_object_id_t id, float distance)
{
    nmo_wavesound_state_t *state = settings_mut(engine, id);
    if (state != NULL) state->min_distance = distance;
}

void nmo_engine_sound_set_max_distance(nmo_engine_t *engine, nmo_object_id_t id,
    float distance, bool mute_after_max)
{
    nmo_wavesound_state_t *state = settings_mut(engine, id);
    if (state == NULL) return;
    state->max_distance = distance;
    state->distance_behavior = mute_after_max ? 1u : 0u;
}

void nmo_engine_sound_set_type(nmo_engine_t *engine, nmo_object_id_t id, uint32_t type)
{
    nmo_wavesound_state_t *state = settings_mut(engine, id);
    if (state != NULL) {
        state->state_flags = (state->state_flags & ~(uint32_t)CK_WAVESOUND_ALLTYPE) | (type & CK_WAVESOUND_ALLTYPE);
    }
}

bool nmo_engine_sound_manager_capture(const nmo_engine_t *engine,
    nmo_engine_sound_manager_handle_t *out)
{
    if (out != NULL) *out = (nmo_engine_sound_manager_handle_t){0};
    if (engine == NULL) return false;
    const eng_sound_manager_ref_t mgr = eng_sound_manager(engine);
    if (mgr.service == NULL) return false;
    if (out != NULL) {
        out->service = mgr.service;
        out->state = mgr.state;
    }
    return true;
}

bool nmo_engine_play_sound_instance(nmo_engine_t *engine, nmo_object_id_t id,
    float min_delay, const nmo_engine_sound_placement_t *placement, uint32_t *out_instance_key)
{
    if (out_instance_key != NULL) *out_instance_key = 0;
    if (engine == NULL) return false;
    const eng_sound_t *sound = eng_sound(engine, id);
    if (sound == NULL) return false;
    uint32_t key = eng_sound_play_instance(engine, sound, min_delay, placement);
    if (out_instance_key != NULL) *out_instance_key = key;
    return true;
}

static eng_sound_manager_ref_t manager_ref_from_handle(const nmo_engine_sound_manager_handle_t *handle)
{
    if (handle == NULL || handle->service == NULL) {
        return (eng_sound_manager_ref_t){0};
    }
    return (eng_sound_manager_ref_t){
        .service = (const eng_sound_manager_interface_t *)handle->service,
        .state = handle->state,
    };
}

void nmo_engine_set_sound_manager_instance_gain(nmo_engine_t *engine,
    const nmo_engine_sound_manager_handle_t *handle, uint32_t instance_key, float gain)
{
    const eng_sound_manager_ref_t manager = manager_ref_from_handle(handle);
    if (engine == NULL || manager.service == NULL) return;
    manager.service->set_instance_gain(engine, manager.state, instance_key, gain);
}

bool nmo_engine_set_sound_manager_listener(const nmo_engine_sound_manager_handle_t *handle,
    nmo_object_id_t listener)
{
    const eng_sound_manager_ref_t manager = manager_ref_from_handle(handle);
    if (manager.service == NULL) return false;
    manager.service->set_listener(manager.state, listener);
    return true;
}

static void set_source_tone(nmo_engine_t *engine, eng_sound_manager_ref_t manager, float tone)
{
    if (manager.service->set_source_tone == NULL) return;
    nmo_object_id_t *ids = NULL;
    nmo_world_query_desc_t of_class = {.class_id = NMO_CID_WAVESOUND};
    size_t count = nmo_world_collect(engine->world, &of_class, &ids);
    for (size_t i = 0; i < count; ++i) {
        const eng_sound_t *sound = eng_sound(engine, ids[i]);
        if (sound != NULL && eng_sound_file(engine, ids[i]) != NULL && sound->length > 0.0f &&
            sound->manager.service != NULL) {
            manager.service->set_source_tone(engine, manager.state, ids[i], tone);
        }
    }
    eng_storage_free(engine->host_allocator, ids);
}

void nmo_engine_set_sound_manager_source_tone(nmo_engine_t *engine,
    const nmo_engine_sound_manager_handle_t *handle, float tone)
{
    const eng_sound_manager_ref_t manager = manager_ref_from_handle(handle);
    if (engine == NULL || manager.service == NULL) return;
    set_source_tone(engine, manager, tone);
}

bool nmo_engine_update_sound_manager_listener(const nmo_engine_sound_manager_handle_t *handle,
    uint32_t mask, const nmo_engine_sound_listener_settings_t *settings)
{
    const eng_sound_manager_ref_t manager = manager_ref_from_handle(handle);
    if (manager.service == NULL) return false;
    if (settings == NULL || mask == 0) return true;

    eng_listener_settings_t values = {0};
    unsigned eng_mask = 0;
    if ((mask & NMO_ENGINE_SOUND_LISTENER_DISTANCE) != 0) {
        values.distance_factor = settings->distance_factor;
        eng_mask |= ENG_LISTENER_DISTANCE;
    }
    if ((mask & NMO_ENGINE_SOUND_LISTENER_ROLLOFF) != 0) {
        values.rolloff_factor = settings->rolloff_factor;
        eng_mask |= ENG_LISTENER_ROLLOFF;
    }
    if ((mask & NMO_ENGINE_SOUND_LISTENER_GAIN) != 0) {
        values.global_gain = settings->global_gain;
        eng_mask |= ENG_LISTENER_GAIN;
    }
    if ((mask & NMO_ENGINE_SOUND_LISTENER_DOPPLER) != 0) {
        values.doppler_factor = settings->doppler_factor;
        eng_mask |= ENG_LISTENER_DOPPLER;
    }
    if (eng_mask != 0) manager.service->update_listener(manager.state, eng_mask, &values);
    return true;
}

bool nmo_engine_block_update_sound_gain(nmo_engine_block_t *block, nmo_engine_sound_gain_fn gain, void *data)
{
    if (block == NULL || gain == NULL) return false;
    const eng_sound_manager_ref_t manager = eng_sound_manager(block->engine);
    if (manager.service == NULL) return false;
    const eng_listener_settings_t values = {.global_gain = gain(block, data)};
    manager.service->update_listener(manager.state, ENG_LISTENER_GAIN, &values);
    return true;
}
