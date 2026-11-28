/**
 * @file media.c
 * @brief Sounds and textures in time, without audio or rendering.
 *
 * A sound advances by the frame time while it plays and ends after the length
 * its CKWaveSound records (the sound manager's frame). A texture is its
 * bitmap slots, a movie the frames its AVI file records.
 */

#include "../engine_block_util.h"

#include "object/builtin/nmo_sound_schemas.h"
#include "object/builtin/nmo_sprite_schemas.h"
#include "object/builtin/nmo_texture_schemas.h"
#include "object/nmo_class_ids.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../platform/platform.h"

/* ============================================================================
 * Sounds
 * ============================================================================ */

/* The engine's state of sound `id`, made the first time; NULL when `id` is no CKWaveSound. */
eng_sound_t *eng_sound(nmo_engine_t *engine, nmo_object_id_t id)
{
    if (id == 0 || eng_map_get(&engine->destroyed, id) >= 0) return NULL;
    for (size_t i = 0; i < engine->media.sounds.count; i++) {
        if (engine->media.sounds.data[i].id == id) {
            return &engine->media.sounds.data[i];
        }
    }
    nmo_object_t *object = eng_find_object(engine, id);
    if (object == NULL || nmo_object_get_class_id(object) != NMO_CID_WAVESOUND) {
        return NULL;
    }
    const nmo_wavesound_state_t *state = (const nmo_wavesound_state_t *)nmo_object_get_state(object);
    eng_sound_t *sound = NULL;
    if (!ENG_RUNTIME_PUSH(engine, engine->media.sounds, sound)) {
        return NULL;
    }
    memset(sound, 0, sizeof(*sound));
    sound->id = id;
    sound->manager = eng_sound_manager(engine);
    sound->length = state != NULL && state->has_duration ? (float)state->duration : 0.0f;
    /* CKWaveSound's settings as the file has them, else its defaults */
    bool settings = state != NULL && state->has_data2;
    sound->gain = settings ? state->gain : 1.0f;
    sound->equalization = 1.0f;
    sound->pitch = settings && state->pitch > 0.0f ? state->pitch : 1.0f;
    sound->pan = settings ? state->pan : 0.0f;
    sound->type = settings && (state->state_flags & CK_WAVESOUND_ALLTYPE) != 0
                      ? state->state_flags & CK_WAVESOUND_ALLTYPE
                      : CK_WAVESOUND_BACKGROUND;
    sound->no_duplicate = state != NULL && (state->state_flags & CK_WAVESOUND_NODUPLICATE) != 0;
    sound->priority = settings ? state->priority : 0.5f;
    sound->cone[0] = settings ? state->cone_in_angle : 360.0f;
    sound->cone[1] = settings ? state->cone_out_angle : 360.0f;
    sound->cone[2] = settings ? state->cone_out_gain : 1.0f;
    sound->min_distance = settings ? state->min_distance : 1.0f;
    sound->max_distance = settings ? state->max_distance : 100.0f;
    sound->mute_after_max = settings && state->distance_behavior != 0;
    if (settings) {
        sound->attached = eng_object_ref(engine, id, &state->attached_object);
        memcpy(sound->place, &state->position, sizeof(sound->place));
        memcpy(sound->heading, &state->direction, sizeof(sound->heading));
    } else {
        sound->heading[2] = 1.0f;
    }
    /* CKSound's file name, else the one older wave sounds kept */
    if (state != NULL && state->base.file_name != NULL && state->base.file_name[0] != '\0') {
        eng_sound_set_file(engine, sound, state->base.file_name);
    } else if (state != NULL && state->has_wave_file_name && state->wave_file_name != NULL &&
               state->wave_file_name[0] != '\0') {
        eng_sound_set_file(engine, sound, state->wave_file_name);
    }
    return sound;
}

nmo_status_t eng_load_sounds(nmo_engine_t *engine, const eng_range_t *range)
{
    const eng_module_t *module = &engine->modules.data[range->module];
    size_t count = 0;
    nmo_object_t **objects = nmo_object_repository_get_all(module->repo, &count);
    for (size_t i = 0; objects != NULL && i < count; i++) {
        const nmo_object_t *object = objects[i];
        nmo_object_id_t local = nmo_object_get_id(object);
        if (local >= range->first && local <= range->last &&
            nmo_object_get_class_id(object) == NMO_CID_WAVESOUND &&
            eng_sound(engine, eng_module_id(module, local)) == NULL) {
            return NMO_ERR_NOMEM;
        }
    }
    return NMO_OK;
}

bool eng_copy_sound_manager(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy)
{
    const eng_sound_t *source = eng_sound(engine, original);
    if (source == NULL) return false;
    eng_sound_manager_ref_t manager = source->manager;
    eng_sound_t *sound = eng_sound(engine, copy);
    if (sound == NULL) return false;
    sound->manager = manager;
    return true;
}

void eng_sound_set_file(nmo_engine_t *engine, eng_sound_t *sound, const char *name)
{
    char *copy = eng_storage_strdup(engine->region_storage, name);
    if (copy != NULL) {
        eng_storage_free(engine->region_storage, sound->file);
        sound->file = copy;
        ++sound->source_generation;
    }
}

static void free_sound_instances(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->media.instances.count; ++i) {
        eng_storage_free(engine->region_storage, engine->media.instances.data[i].file);
    }
    engine->media.instances.count = 0;
}

void eng_free_sounds(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->media.sounds.count; i++) {
        eng_storage_free(engine->region_storage, engine->media.sounds.data[i].file);
    }
    eng_storage_free(engine->region_storage, engine->media.sounds.data);
    free_sound_instances(engine);
    eng_storage_free(engine->region_storage, engine->media.instances.data);
    eng_storage_free(engine->region_storage, engine->media.voices.data);
    eng_storage_free(engine->region_storage, engine->media.voice_tones);
    eng_wave_cache_release(engine->media.waves);
}

bool eng_wave_cache_retain(eng_wave_cache_t *cache)
{
    if (!cache || cache->references == SIZE_MAX) return false;
    ++cache->references;
    return true;
}

void eng_wave_cache_release(eng_wave_cache_t *cache)
{
    while (cache && --cache->references == 0) {
        eng_wave_cache_t *parent = cache->parent;
        for (size_t i = 0; i < cache->entries.count; ++i) {
            free(cache->entries.data[i].name);
            free(cache->entries.data[i].data);
        }
        free(cache->entries.data);
        free(cache);
        cache = parent;
    }
}

void eng_sounds_begin_frame(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->media.sounds.count; i++) {
        eng_sound_t *sound = &engine->media.sounds.data[i];
        if (!sound->playing || sound->paused) {
            continue;
        }
        sound->position += engine->delta;
        if (sound->fade_left > 0.0f) {
            sound->fade_left -= engine->delta;
            if (sound->fade_left <= 0.0f) {
                sound->fade_left = 0.0f;
                sound->playing = false;
            }
        }
        if (!sound->loop && sound->position >= sound->length) {
            sound->playing = false;
        }
    }
    size_t kept = 0;
    for (size_t i = 0; i < engine->media.instances.count; i++) {
        eng_sound_instance_t *instance = &engine->media.instances.data[i];
        if (!engine->media.instances_paused) instance->position += engine->delta;
        if (instance->position < instance->length) {
            engine->media.instances.data[kept++] = *instance;
        } else {
            eng_storage_free(engine->region_storage, instance->file);
        }
    }
    engine->media.instances.count = kept;
}

static void sounds_pause(nmo_engine_t *engine, void *state)
{
    (void)state;
    for (size_t i = 0; i < engine->media.sounds.count; i++) {
        eng_sound_t *sound = &engine->media.sounds.data[i];
        if (sound->playing) sound->paused = true;
    }
    engine->media.instances_paused = true;
}

static void sounds_play(nmo_engine_t *engine, void *state)
{
    (void)state;
    for (size_t i = 0; i < engine->media.sounds.count; i++) {
        eng_sound_t *sound = &engine->media.sounds.data[i];
        if (sound->playing) sound->paused = false;
    }
    engine->media.instances_paused = false;
}

static void sounds_reset(nmo_engine_t *engine, void *state)
{
    (void)state;
    for (size_t i = 0; i < engine->media.sounds.count; i++) {
        eng_sound_t *sound = &engine->media.sounds.data[i];
        eng_sound_stop(sound, 0);
        sound->paused = false;
    }
    free_sound_instances(engine);
    engine->media.instances_paused = false;
}

typedef struct eng_stock_sound_manager {
    eng_listener_settings_t listener;
    bool initialized;
} eng_stock_sound_manager_t;

static const eng_listener_settings_t default_listener = {
    .distance_factor = 1.0f, .doppler_factor = 1.0f, .global_gain = 1.0f, .rolloff_factor = 1.0f,
};

static void sounds_initialize(nmo_engine_t *engine, void *state)
{
    eng_stock_sound_manager_t *manager = state;
    if (!manager->initialized) {
        manager->listener = default_listener;
        manager->initialized = true;
    }
    engine->media.sound_provider_active = true;
}

static void sounds_shutdown(nmo_engine_t *engine, void *state)
{
    sounds_reset(engine, state);
    engine->media.sound_provider_active = false;
}

static void sounds_pre_launch(nmo_engine_t *engine, void *state)
{
    (void)state;
    const eng_scene_t *next = eng_scene_by_id(engine, engine->scene_transition.next);
    if (next == NULL) return;
    for (size_t i = 0; i < engine->media.sounds.count; i++) {
        eng_sound_t *sound = &engine->media.sounds.data[i];
        if (sound->playing && !eng_scene_contains(next, sound->id)) sound->paused = true;
    }
    size_t kept = 0;
    for (size_t i = 0; i < engine->media.instances.count; i++) {
        eng_sound_instance_t instance = engine->media.instances.data[i];
        if (eng_scene_contains(next, instance.sound)) {
            engine->media.instances.data[kept++] = instance;
        } else {
            eng_storage_free(engine->region_storage, instance.file);
        }
    }
    engine->media.instances.count = kept;
}

void eng_sound_forget_object(nmo_engine_t *engine, nmo_object_id_t id)
{
    for (size_t i = 0; i < engine->media.sounds.count; i++) {
        eng_sound_t *sound = &engine->media.sounds.data[i];
        if (sound->id == id) eng_sound_stop(sound, 0);
    }
    size_t kept = 0;
    for (size_t i = 0; i < engine->media.instances.count; i++) {
        eng_sound_instance_t instance = engine->media.instances.data[i];
        if (instance.sound != id) {
            engine->media.instances.data[kept++] = instance;
        } else {
            eng_storage_free(engine->region_storage, instance.file);
        }
    }
    engine->media.instances.count = kept;
}

static const eng_listener_settings_t *stock_listener_settings(const void *state)
{
    const eng_stock_sound_manager_t *manager = state;
    return &manager->listener;
}

static void stock_update_listener(void *state, unsigned mask, const eng_listener_settings_t *values)
{
    eng_stock_sound_manager_t *manager = state;
    if (mask & ENG_LISTENER_DISTANCE) manager->listener.distance_factor = values->distance_factor;
    if (mask & ENG_LISTENER_DOPPLER) manager->listener.doppler_factor = values->doppler_factor;
    if (mask & ENG_LISTENER_ROLLOFF) manager->listener.rolloff_factor = values->rolloff_factor;
    if (mask & ENG_LISTENER_GAIN) manager->listener.global_gain = values->global_gain;
}

static void stock_set_listener(void *state, nmo_object_id_t listener)
{
    eng_stock_sound_manager_t *manager = state;
    manager->listener.listener = listener;
}

static void stock_set_instance_gain(nmo_engine_t *engine, void *state, uint32_t key, float gain)
{
    (void)state;
    if (key == 0) return;
    for (size_t i = engine->media.instances.count; i != 0; i--) {
        eng_sound_instance_t *instance = &engine->media.instances.data[i - 1];
        if (instance->key == key) {
            instance->gain = gain;
            return;
        }
    }
}

static void stock_set_source_tone(nmo_engine_t *engine, void *state, nmo_object_id_t id, float tone)
{
    (void)state;
    eng_sound_t *sound = eng_sound(engine, id);
    if (sound != NULL && sound->manager.service != NULL) {
        sound->equalization = tone;
    }
}

static const eng_sound_manager_interface_t stock_sound_interface = {
    .base = {ENG_SOUND_MANAGER_GUID},
    .settings = stock_listener_settings, .update_listener = stock_update_listener,
    .set_listener = stock_set_listener, .set_instance_gain = stock_set_instance_gain,
    .set_source_tone = stock_set_source_tone,
};

nmo_status_t eng_register_sound_lifecycle(nmo_engine_t *engine)
{
    static const eng_manager_desc_t sound_manager = {
        .name = "Sound Manager", .guid = ENG_SOUND_MANAGER_GUID,
        .state_size = sizeof(eng_stock_sound_manager_t), .service = &stock_sound_interface.base,
        .init = sounds_initialize, .end = sounds_shutdown,
        .reset = sounds_reset, .pause = sounds_pause, .play = sounds_play,
        .pre_launch_scene = sounds_pre_launch,
    };
    engine->media.waves = calloc(1, sizeof(*engine->media.waves));
    if (engine->media.waves == NULL) return NMO_ERR_NOMEM;
    engine->media.waves->references = 1;
    return eng_add_manager(engine, &sound_manager, NULL);
}

uint32_t eng_sound_play_instance(nmo_engine_t *engine, const eng_sound_t *sound,
                                  float min_delay, const eng_sound_placement_t *placement)
{
    if (!engine->media.sound_provider_active || sound->manager.service != &stock_sound_interface ||
        sound->no_duplicate || sound->length <= 0.0f) {
        return 0;
    }
    float now = (float)engine->time;
    if (min_delay > 0.0f) {
        for (size_t i = 0; i < engine->media.instances.count; ++i) {
            const eng_sound_instance_t *other = &engine->media.instances.data[i];
            if (other->sound == sound->id && other->source_generation == sound->source_generation &&
                now - other->started_at < min_delay) {
                return 0;
            }
        }
    }
    char *file = eng_storage_strdup(engine->region_storage, sound->file);
    if (sound->file != NULL && file == NULL) {
        return 0;
    }
    eng_sound_instance_t *instance = NULL;
    if (!ENG_RUNTIME_PUSH(engine, engine->media.instances, instance)) {
        eng_storage_free(engine->region_storage, file);
        return 0;
    }
    if (engine->media.instance_keys == UINT32_MAX) engine->media.instance_keys = 0;
    *instance = (eng_sound_instance_t){
        .key = ++engine->media.instance_keys, .sound = sound->id, .file = file,
        .source_generation = sound->source_generation, .started_at = now,
        .length = sound->length, .gain = 1.0f,
        .pitch = sound->pitch, .pan = sound->pan, .priority = sound->priority,
        .equalization = sound->equalization,
        .cone = {sound->cone[0], sound->cone[1], sound->cone[2]},
        .min_distance = sound->min_distance, .max_distance = sound->max_distance,
        .mute_after_max = sound->mute_after_max,
        .placement = placement != NULL ? *placement : (eng_sound_placement_t){.background = true},
    };
    return instance->key;
}

/* The gain a sound plays at now: its own, through its fade in and out */
static float eng_sound_gain(const eng_sound_t *sound)
{
    float gain = sound->gain;
    if (sound->fade_in > 0.0f && sound->position < sound->fade_in) {
        gain *= sound->position / sound->fade_in;
    }
    if (sound->fade_left > 0.0f && sound->fade_out > 0.0f) {
        gain *= sound->fade_left / sound->fade_out;
    }
    return gain;
}

eng_sound_manager_ref_t eng_sound_manager(const nmo_engine_t *engine)
{
    eng_sound_manager_ref_t manager;
    manager.service = (const eng_sound_manager_interface_t *)
        eng_active_manager_interface(engine, (nmo_guid_t)ENG_SOUND_MANAGER_GUID, &manager.state);
    return manager;
}

const eng_listener_settings_t *eng_sound_listener_settings(const nmo_engine_t *engine)
{
    eng_sound_manager_ref_t manager = eng_sound_manager(engine);
    return manager.service != NULL ? manager.service->settings(manager.state) : &default_listener;
}

nmo_object_id_t eng_wave_listener(const nmo_engine_t *engine, const eng_sound_t *sound)
{
    eng_sound_manager_ref_t manager = sound->manager;
    if (manager.service == NULL) return 0;
    nmo_object_id_t listener = manager.service->settings(manager.state)->listener;
    return listener != 0 && eng_entity_index(engine, listener) >= 0 ? listener : engine->render.camera;
}

static void eng_place_voice(nmo_engine_t *engine, nmo_engine_voice_t *voice, nmo_object_id_t object,
                            eng_vector_t position, eng_vector_t direction)
{
    int32_t attached = eng_entity_index(engine, object);
    if (attached >= 0) {
        eng_vector_t local = position;
        eng_entity_transform(engine, attached, &position, &local, -1);
        local = direction;
        eng_entity_transform_vector(engine, attached, &direction, &local, -1, false);
    }
    eng_vector_normalize(&direction);
    voice->world_position[0] = position.x, voice->world_position[1] = position.y;
    voice->world_position[2] = position.z;
    voice->world_direction[0] = direction.x, voice->world_direction[1] = direction.y;
    voice->world_direction[2] = direction.z;
}

/* A voice's 3D settings: its sound's, its position and direction in the world */
static void eng_voice_place(nmo_engine_t *engine, const eng_sound_t *sound, nmo_engine_voice_t *voice,
                            float global_gain)
{
    voice->gain *= global_gain;
    voice->type = sound->type;
    voice->priority = sound->priority;
    memcpy(voice->cone, sound->cone, sizeof(voice->cone));
    voice->min_distance = sound->min_distance;
    voice->max_distance = sound->max_distance;
    voice->mute_after_max = sound->mute_after_max;
    eng_vector_t position = {sound->place[0], sound->place[1], sound->place[2]};
    eng_vector_t direction = {sound->heading[0], sound->heading[1], sound->heading[2]};
    eng_place_voice(engine, voice, sound->attached, position, direction);
}

/*
 * DX7SoundManager::PostProcess calls CKWaveSound::UpdatePosition with the
 * time manager's delta (ms) for each sound playing that is not a background
 * one; PositionSource sets the source's velocity to the world position's
 * change since the last update divided by the time step in seconds, and
 * keeps the position for the next update.
 */
void eng_sounds_end_frame(nmo_engine_t *engine)
{
    const float seconds = engine->delta * 0.001f;
    for (size_t i = 0; i < engine->media.sounds.count; i++) {
        eng_sound_t *sound = &engine->media.sounds.data[i];
        if (!sound->playing || sound->paused || (sound->type & 1u) != 0) {
            continue;
        }
        eng_vector_t position = {sound->place[0], sound->place[1], sound->place[2]};
        int32_t attached = sound->attached != 0 ? eng_entity_index(engine, sound->attached) : -1;
        if (attached >= 0) {
            eng_vector_t local = position;
            eng_entity_transform(engine, attached, &position, &local, -1);
        }
        const float world[3] = {position.x, position.y, position.z};
        for (int c = 0; c < 3; c++) {
            sound->velocity[c] = seconds > 0.0f ? (world[c] - sound->old_place[c]) / seconds : 0.0f;
            sound->old_place[c] = world[c];
        }
    }
}

bool nmo_engine_sound_listener(const nmo_engine_t *engine, nmo_object_id_t *out_listener,
                               float *out_distance_factor, float *out_doppler_factor, float *out_global_gain)
{
    if (engine == NULL) {
        return false;
    }
    const eng_listener_settings_t *manager = eng_sound_listener_settings(engine);
    if (out_listener != NULL) {
        *out_listener = manager->listener != 0 ? manager->listener : engine->render.camera;
    }
    if (out_distance_factor != NULL) {
        *out_distance_factor = manager->distance_factor;
    }
    if (out_doppler_factor != NULL) {
        *out_doppler_factor = manager->doppler_factor;
    }
    if (out_global_gain != NULL) {
        *out_global_gain = manager->global_gain;
    }
    return true;
}

static nmo_engine_voice_t *append_voice(nmo_engine_t *engine, bool include_tones, float tone)
{
    eng_media_t *media = &engine->media;
    size_t index = media->voices.count;
    if (include_tones && !eng_storage_reserve(engine->region_storage, (void **)&media->voice_tones,
                                              &media->voice_tones_capacity, index + 1u, sizeof(*media->voice_tones))) {
        return NULL;
    }
    nmo_engine_voice_t *voice;
    if (!ENG_RUNTIME_PUSH(engine, media->voices, voice)) return NULL;
    if (include_tones) media->voice_tones[index] = tone;
    return voice;
}

const nmo_engine_voice_t *nmo_engine_voices(nmo_engine_t *engine, size_t *out_count)
{
    return nmo_engine_voices_with_tones(engine, out_count, NULL);
}

const nmo_engine_voice_t *nmo_engine_voices_with_tones(nmo_engine_t *engine, size_t *out_count,
                                                      const float **out_tones)
{
    *out_count = 0;
    if (out_tones != NULL) *out_tones = NULL;
    if (engine == NULL) {
        return NULL;
    }
    engine->media.voices.count = 0;
    const float global_gain = eng_sound_listener_settings(engine)->global_gain;
    for (size_t i = 0; i < engine->media.sounds.count; i++) {
        const eng_sound_t *sound = &engine->media.sounds.data[i];
        if (!sound->playing || sound->file == NULL) continue;
        nmo_engine_voice_t *voice = append_voice(engine, out_tones != NULL, sound->equalization);
        if (voice == NULL) continue;
        *voice = (nmo_engine_voice_t){.key = sound->id, .sound = sound->id, .file = sound->file,
                                      .start = sound->starts, .position = sound->position,
                                      .gain = eng_sound_gain(sound), .pitch = sound->pitch,
                                      .pan = sound->pan, .loop = sound->loop, .paused = sound->paused};
        eng_voice_place(engine, sound, voice, global_gain);
    }
    for (size_t i = 0; i < engine->media.instances.count; i++) {
        const eng_sound_instance_t *instance = &engine->media.instances.data[i];
        if (instance->file == NULL) continue;
        nmo_engine_voice_t *voice = append_voice(engine, out_tones != NULL, instance->equalization);
        if (voice == NULL) continue;
        const eng_sound_placement_t *place = &instance->placement;
        /* Instance keys count apart from object IDs: from the top of the range down. */
        *voice = (nmo_engine_voice_t){
            .key = UINT32_MAX - instance->key, .sound = instance->sound, .file = instance->file,
            .position = instance->position, .gain = instance->gain * global_gain,
            .pitch = instance->pitch, .pan = instance->pan, .priority = instance->priority,
            .paused = engine->media.instances_paused,
            .type = place->background ? CK_WAVESOUND_BACKGROUND : CK_WAVESOUND_POINT,
            .cone = {instance->cone[0], instance->cone[1], instance->cone[2]},
            .min_distance = instance->min_distance, .max_distance = instance->max_distance,
            .mute_after_max = instance->mute_after_max,
        };
        if (!place->background) {
            eng_place_voice(engine, voice, place->attached, place->position, place->direction);
        }
    }
    *out_count = engine->media.voices.count;
    if (out_tones != NULL && *out_count != 0) *out_tones = engine->media.voice_tones;
    return engine->media.voices.data;
}

unsigned char *nmo_engine_read_sound_file(nmo_engine_t *engine, const char *name,
                                          size_t *out_size)
{
    return engine != NULL && name != NULL ? eng_read_path_file(engine, name, 2, out_size) : NULL;
}

bool nmo_engine_sound_is_playing(const nmo_engine_t *engine, nmo_object_id_t sound_id)
{
    for (size_t i = 0; engine != NULL && i < engine->media.sounds.count; i++) {
        const eng_sound_t *sound = &engine->media.sounds.data[i];
        if (sound->id == sound_id) {
            return sound->playing && !sound->paused;
        }
    }
    return false;
}

bool nmo_engine_sound_pcm(nmo_engine_t *engine, nmo_object_id_t sound_id,
                          nmo_engine_sound_pcm_view_t *out_view)
{
    if (engine == NULL || out_view == NULL) {
        return false;
    }
    eng_sound_t *sound = eng_sound(engine, sound_id);
    if (sound == NULL) {
        return false;
    }
    nmo_engine_sound_pcm_view_t view = {.position_ms = sound->position};
    const eng_wave_t *wave = eng_wave(engine, sound->file);
    if (wave != NULL) {
        view.data = wave->data;
        view.size = wave->size;
        view.sample_rate = wave->sample_rate;
        view.bytes_per_second = wave->bytes_per_second;
        view.channels = wave->channels;
        view.bits_per_sample = wave->bits_per_sample;
        view.block_align = wave->block_align;
    }
    *out_view = view;
    return true;
}

/* CKWaveSound::Play: from the start, its gain rising from 0 over `fade_in` ms. */
void eng_sound_play(blk_t *b, eng_sound_t *sound, bool loop, float fade_in)
{
    if (!b->engine->media.sound_provider_active || sound->manager.service != &stock_sound_interface) return;
    sound->playing = true;
    sound->paused = false;
    sound->position = 0.0f;
    sound->fade_left = 0.0f;
    sound->fade_in = fade_in > 0.0f ? fade_in : 0.0f;
    sound->loop = loop;
    sound->starts++;
    eng_emit(b->engine, NMO_ENGINE_EVENT_EFFECT, b->node, sound->id, 0);
}

/* CKWaveSound::Stop: now, or once the fade out is over. */
void eng_sound_stop(eng_sound_t *sound, float fade_out)
{
    if (fade_out > 0.0f && sound->playing) {
        sound->fade_left = fade_out;
        sound->fade_out = fade_out;
    } else {
        sound->playing = false;
    }
}

static uint32_t read_le32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* The WAV file `name` names: its format's rate and bytes a second, and its data size */
static bool eng_wave_scan(nmo_engine_t *engine, const char *name, uint32_t *out_sample_rate,
                          uint32_t *out_bytes_per_second, uint32_t *out_data_size)
{
    const char *path = eng_resolve_file(engine, name);
    FILE *file = path != NULL ? nmo_platform_fopen(path, "rb") : NULL;
    if (file == NULL) {
        return false;
    }
    unsigned char header[12];
    uint32_t sample_rate = 0, bytes_per_second = 0, data_size = 0;
    bool has_format = false, has_data = false;
    if (fread(header, 1, sizeof(header), file) == sizeof(header) &&
        memcmp(header, "RIFF", 4) == 0 && memcmp(header + 8, "WAVE", 4) == 0) {
        unsigned char chunk[16];
        while (!(has_format && has_data) && fread(chunk, 1, 8, file) == 8) {
            uint32_t size = read_le32(chunk + 4);
            if (memcmp(chunk, "fmt ", 4) == 0 && size >= 16) {
                if (fread(chunk, 1, 16, file) != 16) {
                    break;
                }
                sample_rate = read_le32(chunk + 4);
                bytes_per_second = read_le32(chunk + 8);
                has_format = true;
                size -= 16;
            } else if (memcmp(chunk, "data", 4) == 0) {
                data_size = size;
                has_data = true;
            }
            /* chunks are word aligned */
            if (fseek(file, (long)size + (long)(size & 1u), SEEK_CUR) != 0) {
                break;
            }
        }
    }
    fclose(file);
    if (!has_format || !has_data) {
        return false;
    }
    *out_sample_rate = sample_rate;
    *out_bytes_per_second = bytes_per_second;
    *out_data_size = data_size;
    return true;
}

/*
 * The length in ms of the WAV file `name` names (its data over the average
 * bytes a second its format records), as the wave reader gives it; -1 when
 * it is no WAV file.
 */
float eng_wave_length(nmo_engine_t *engine, const char *name)
{
    uint32_t sample_rate, bytes_per_second, data_size;
    if (!eng_wave_scan(engine, name, &sample_rate, &bytes_per_second, &data_size) ||
        bytes_per_second == 0) {
        return -1.0f;
    }
    return (float)((double)data_size * 1000.0 / (double)bytes_per_second);
}

/* The format and data chunks of a RIFF WAVE file read whole */
static bool eng_wave_parse(const unsigned char *bytes, size_t size, eng_wave_t *wave)
{
    if (size < 12 || memcmp(bytes, "RIFF", 4) != 0 || memcmp(bytes + 8, "WAVE", 4) != 0) {
        return false;
    }
    bool has_format = false, has_data = false;
    size_t at = 12;
    while (at + 8 <= size && !(has_format && has_data)) {
        uint32_t chunk = read_le32(bytes + at + 4);
        const unsigned char *body = bytes + at + 8;
        size_t left = size - at - 8;
        if (memcmp(bytes + at, "fmt ", 4) == 0 && chunk >= 16 && left >= 16) {
            wave->channels = (uint16_t)(body[2] | body[3] << 8);
            wave->sample_rate = read_le32(body + 4);
            wave->bytes_per_second = read_le32(body + 8);
            wave->block_align = (uint16_t)(body[12] | body[13] << 8);
            wave->bits_per_sample = (uint16_t)(body[14] | body[15] << 8);
            has_format = true;
        } else if (memcmp(bytes + at, "data", 4) == 0) {
            wave->size = chunk < left ? chunk : left;
            wave->data = (uint8_t *)malloc(wave->size > 0 ? wave->size : 1u);
            if (wave->data == NULL) {
                return false;
            }
            memcpy(wave->data, body, wave->size);
            has_data = true;
        }
        if ((size_t)chunk + (chunk & 1u) > left) {
            break;
        }
        at += 8u + chunk + (chunk & 1u);
    }
    return has_format && has_data;
}

const eng_wave_t *eng_wave(nmo_engine_t *engine, const char *name)
{
    if (name == NULL) {
        return NULL;
    }
    eng_wave_cache_t *cache = engine->media.waves;
    for (eng_wave_cache_t *layer = cache; layer; layer = layer->parent) {
        for (size_t i = 0; i < layer->entries.count; ++i) {
            const eng_wave_t *wave = &layer->entries.data[i];
            if (strcmp(wave->name, name) == 0) return wave->valid ? wave : NULL;
        }
    }
    if (cache->references > 1) {
        eng_wave_cache_t *child = calloc(1, sizeof(*child));
        if (!child) return NULL;
        child->references = 1;
        child->parent = cache; /* transfer the world's reference */
        engine->media.waves = cache = child;
    }
    eng_wave_t *wave = NULL;
    char *copy = eng_text_printf("%s", name);
    if (copy == NULL || !ENG_VEC_PUSH(cache->entries, wave)) {
        free(copy);
        return NULL;
    }
    memset(wave, 0, sizeof(*wave));
    wave->name = copy;
    size_t size = 0;
    unsigned char *bytes = nmo_engine_read_sound_file(engine, name, &size);
    wave->valid = bytes != NULL && eng_wave_parse(bytes, size, wave);
    free(bytes);
    if (!wave->valid) {
        free(wave->data);
        wave->data = NULL;
        wave->size = 0;
    }
    return wave->valid ? wave : NULL;
}

uint32_t eng_wave_sample_rate(nmo_engine_t *engine, const char *name)
{
    uint32_t sample_rate, bytes_per_second, data_size;
    return name != NULL && eng_wave_scan(engine, name, &sample_rate, &bytes_per_second, &data_size)
               ? sample_rate
               : 0u;
}

/* ============================================================================
 * Textures and movies
 * ============================================================================ */

const eng_screen_mode_t eng_screen_modes[ENG_SCREEN_MODE_COUNT] = {
    {640, 480, 16}, {640, 480, 32}, {800, 600, 16}, {800, 600, 32}, {1024, 768, 16}, {1024, 768, 32}};

/* The engine's state of texture `id`, made the first time; NULL when `id` is no CKTexture. */
/* A sprite's own state, or that of the sprite it shares its bitmap with (CKSprite::Load:
   CopySpriteData); NULL for none */
static const nmo_sprite_state_t *eng_sprite_bitmap_state(const nmo_engine_t *engine, nmo_object_id_t id)
{
    for (int depth = 0; id != 0 && depth < 8; depth++) {
        nmo_object_t *object = eng_find_object(engine, id);
        if (object == NULL || nmo_object_get_class_id(object) != NMO_CID_SPRITE) {
            return NULL;
        }
        const nmo_sprite_state_t *state = (const nmo_sprite_state_t *)nmo_object_get_state(object);
        if (state == NULL || !state->has_sprite_ref) {
            return state;
        }
        id = eng_object_ref(engine, id, &state->sprite_ref);
    }
    return NULL;
}

bool eng_bitmap_view(const nmo_engine_t *engine, nmo_object_id_t id, nmo_bitmap_slots_t *out)
{
    memset(out, 0, sizeof(*out));
    nmo_object_t *object = id != 0 ? eng_find_object(engine, id) : NULL;
    uint32_t class_id = object != NULL ? nmo_object_get_class_id(object) : 0;
    if (class_id == NMO_CID_TEXTURE) {
        const nmo_texture_state_t *state = (const nmo_texture_state_t *)nmo_object_get_state(object);
        if (state == NULL) {
            return false;
        }
        out->kind = state->bitmap_kind;
        out->slot_count = state->slot_count;
        out->reader_slots = state->reader_slots;
        out->raw_slots = state->raw_slots;
        out->bitmap2_slots = state->bitmap2_slots;
        out->has_slot_filenames = state->has_slot_filenames;
        out->slot_filenames = state->slot_filenames;
        out->has_movie_filename = state->has_movie_filename;
        out->movie_filename = state->movie_filename;
        return true;
    }
    const nmo_sprite_state_t *sprite = class_id == NMO_CID_SPRITE ? eng_sprite_bitmap_state(engine, id) : NULL;
    if (sprite == NULL) {
        return false;
    }
    if (sprite->has_bitmap_data) {
        *out = sprite->bitmap;
    }
    return true;
}

eng_texture_t *eng_texture(nmo_engine_t *engine, nmo_object_id_t id)
{
    for (size_t i = 0; i < engine->media.textures.count; i++) {
        if (engine->media.textures.data[i].id == id) {
            return &engine->media.textures.data[i];
        }
    }
    nmo_object_t *object = id != 0 ? eng_find_object(engine, id) : NULL;
    uint32_t class_id = object != NULL ? nmo_object_get_class_id(object) : 0;
    if (class_id == NMO_CID_SPRITE) {
        /* A sprite's bitmap, as its file or the sprite it shares it with left it */
        const nmo_sprite_state_t *sprite = eng_sprite_bitmap_state(engine, id);
        eng_texture_t *texture = NULL;
        if (sprite == NULL || !ENG_RUNTIME_PUSH(engine, engine->media.textures, texture)) {
            return NULL;
        }
        texture->id = id;
        texture->sprite = true;
        texture->slot_count = sprite->has_bitmap_data ? (int32_t)sprite->bitmap.slot_count : 0;
        texture->current_slot = sprite->has_slot ? (int32_t)sprite->current_slot : 0;
        texture->transparent = sprite->has_transparency && sprite->is_transparent;
        texture->transparent_color = sprite->has_transparency ? sprite->transparent_color : 0u;
        return texture;
    }
    if (class_id != NMO_CID_TEXTURE) {
        return NULL;
    }
    const nmo_texture_state_t *state = (const nmo_texture_state_t *)nmo_object_get_state(object);
    eng_texture_t *texture = NULL;
    if (!ENG_RUNTIME_PUSH(engine, engine->media.textures, texture)) {
        return NULL;
    }
    texture->id = id;
    texture->slot_count = state != NULL ? (int32_t)state->slot_count : 0;
    texture->current_slot = state != NULL && state->has_current_slot ? state->current_slot : 0;
    /* The file's level count (0xFF stands for every level), an old file's mipmap flag, or
       saved levels (CKTexture::Load: SetUserMipMapMode, which uses them) */
    texture->transparent = state != NULL && state->is_transparent;
    texture->transparent_color = state != NULL && state->has_transparent_color ? state->transparent_color : 0u;
    texture->mipmap_level = state == NULL ? 0 : state->mipmap_level == 0xFF ? -1 : state->mipmap_level;
    if (state != NULL && texture->mipmap_level == 0 &&
        ((state->has_legacy_video_format && state->legacy_use_mipmap != 0) ||
         (state->has_user_mipmaps && state->user_mipmap_count > 0))) {
        texture->mipmap_level = -1;
    }
    return texture;
}

bool eng_texture_set_slot(eng_texture_t *texture, int32_t slot)
{
    if (slot < 0 || slot >= texture->slot_count) {
        return false;
    }
    texture->current_slot = slot;
    return true;
}

void eng_texture_use_mipmap(nmo_engine_t *engine, nmo_object_id_t id, int32_t use)
{
    eng_texture_t *texture = eng_texture(engine, id);
    if (texture != NULL) {
        texture->mipmap_level = use == 1 || use < 0 ? -1 : use > 1 ? use : 0;
    }
}

int32_t nmo_engine_texture_current_slot(const nmo_engine_t *engine, nmo_object_id_t texture_id)
{
    for (size_t i = 0; engine != NULL && i < engine->media.textures.count; i++) {
        if (engine->media.textures.data[i].id == texture_id) {
            return engine->media.textures.data[i].current_slot;
        }
    }
    nmo_object_t *object = engine != NULL ? eng_find_object(engine, texture_id) : NULL;
    const nmo_texture_state_t *state =
        object != NULL && nmo_object_get_class_id(object) == NMO_CID_TEXTURE
            ? (const nmo_texture_state_t *)nmo_object_get_state(object)
            : NULL;
    return state != NULL && state->has_current_slot ? state->current_slot : 0;
}

/*
 * The frame count of the AVI movie `name` names (the AVI movie reader's
 * GetMovieFrameCount, from the main header); -1 when it is none.
 */
int32_t eng_movie_frame_count(nmo_engine_t *engine, const char *name)
{
    const char *path = eng_resolve_file(engine, name);
    FILE *file = path != NULL ? nmo_platform_fopen(path, "rb") : NULL;
    if (file == NULL) {
        return -1;
    }
    /* RIFF <size> AVI  LIST <size> hdrl avih <size> MainAVIHeader */
    unsigned char header[52];
    size_t read = fread(header, 1, sizeof(header), file);
    fclose(file);
    if (read != sizeof(header) || memcmp(header, "RIFF", 4) != 0 ||
        memcmp(header + 8, "AVI ", 4) != 0 || memcmp(header + 12, "LIST", 4) != 0 ||
        memcmp(header + 20, "hdrl", 4) != 0 || memcmp(header + 24, "avih", 4) != 0) {
        return -1;
    }
    int32_t frames = 0;
    memcpy(&frames, header + 32 + 16, sizeof(frames)); /* dwTotalFrames */
    return frames > 0 ? frames : -1;
}

/* Whether the file `name` names is there to read. */
bool eng_texture_load(nmo_engine_t *engine, eng_texture_t *texture, const char *name, int32_t slot)
{
    size_t size = 0;
    unsigned char *data = slot >= 0 ? eng_read_path_file(engine, name, 0, &size) : NULL;
    if (data == NULL) {
        return false;
    }
    free(data);
    char *copy = eng_storage_strdup(engine->region_storage, name);
    while (copy != NULL && texture->files.count <= (size_t)slot) {
        char **item = NULL;
        if (!ENG_RUNTIME_PUSH(engine, texture->files, item)) {
            eng_storage_free(engine->region_storage, copy);
            return false;
        }
    }
    if (copy == NULL) {
        return false;
    }
    eng_storage_free(engine->region_storage, texture->files.data[slot]);
    texture->files.data[slot] = copy;
    if ((size_t)slot < texture->surfaces.count) {
        eng_storage_free(engine->region_storage, texture->surfaces.data[slot].rgba); /* the slot is the file's again */
        texture->surfaces.data[slot] = (eng_surface_t){0, 0, NULL};
    }
    if (slot >= texture->slot_count) {
        texture->slot_count = slot + 1;
    }
    eng_texture_changed(engine, texture->id);
    return true;
}

static void release_texture_data(nmo_engine_t *engine, eng_texture_t *texture)
{
    for (size_t f = 0; f < texture->files.count; f++) eng_storage_free(engine->region_storage, texture->files.data[f]);
    for (size_t s = 0; s < texture->surfaces.count; s++) eng_storage_free(engine->region_storage, texture->surfaces.data[s].rgba);
    for (size_t l = 0; l < texture->levels.count; l++) eng_storage_free(engine->region_storage, texture->levels.data[l].rgba);
    eng_storage_free(engine->region_storage, texture->files.data);
    eng_storage_free(engine->region_storage, texture->surfaces.data);
    eng_storage_free(engine->region_storage, texture->levels.data);
    eng_movie_close(texture->movie_reader);
}

static bool copy_texture_surface(nmo_engine_t *engine, eng_surface_t *dest, const eng_surface_t *source)
{
    *dest = (eng_surface_t){.width = source->width, .height = source->height};
    if (source->rgba == NULL) return true;
    if (source->width <= 0 || source->height <= 0 ||
        (size_t)source->width > SIZE_MAX / 4u / (size_t)source->height) return false;
    size_t bytes = (size_t)source->width * (size_t)source->height * 4u;
    dest->rgba = eng_storage_calloc(engine->region_storage, 1, bytes);
    if (dest->rgba == NULL) return false;
    memcpy(dest->rgba, source->rgba, bytes);
    return true;
}

bool eng_copy_texture(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy)
{
    const eng_texture_t *source = NULL;
    for (size_t i = 0; i < engine->media.textures.count; i++) {
        if (engine->media.textures.data[i].id == original) {
            source = &engine->media.textures.data[i];
            break;
        }
    }
    if (source == NULL || source->movie) return true;
    eng_texture_t staged = {
        .id = copy, .slot_count = source->slot_count, .current_slot = source->current_slot,
        .mipmap_level = source->mipmap_level, .transparent = source->transparent,
        .transparent_color = source->transparent_color, .user_levels = source->user_levels,
        .sprite = source->sprite,
    };
    for (size_t i = 0; i < source->files.count; i++) {
        char **slot = NULL;
        if (!ENG_RUNTIME_PUSH(engine, staged.files, slot)) goto fail;
        const char *file = source->files.data[i];
        if (file != NULL && (*slot = eng_storage_strdup(engine->region_storage, file)) == NULL) goto fail;
    }
    for (size_t i = 0; i < source->surfaces.count; i++) {
        eng_surface_t *slot = NULL;
        if (!ENG_RUNTIME_PUSH(engine, staged.surfaces, slot) || !copy_texture_surface(engine, slot, &source->surfaces.data[i])) {
            goto fail;
        }
    }
    for (size_t i = 0; i < source->levels.count; i++) {
        eng_surface_t *slot = NULL;
        if (!ENG_RUNTIME_PUSH(engine, staged.levels, slot) || !copy_texture_surface(engine, slot, &source->levels.data[i])) {
            goto fail;
        }
    }
    eng_texture_t *dest = eng_texture(engine, copy);
    if (dest == NULL) goto fail;
    release_texture_data(engine, dest);
    *dest = staged;
    eng_texture_changed(engine, copy);
    return true;
fail:
    release_texture_data(engine, &staged);
    return false;
}

void eng_free_textures(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->media.textures.count; i++) {
        release_texture_data(engine, &engine->media.textures.data[i]);
    }
    eng_storage_free(engine->region_storage, engine->media.textures.data);
}

bool eng_media_file_exists(nmo_engine_t *engine, const char *name)
{
    const char *path = eng_resolve_file(engine, name);
    FILE *file = path != NULL ? nmo_platform_fopen(path, "rb") : NULL;
    if (file != NULL) {
        fclose(file);
    }
    return file != NULL;
}
