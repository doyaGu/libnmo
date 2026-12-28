/**
 * @file sound.c
 * @brief Wave sound playback, source lifetime and WAV data.
 */

#include "audio_internal.h"
#include "format/nmo_audio.h"
#include "../../render/context/context.h"

#include "object/builtin/nmo_sound_schemas.h"
#include "object/nmo_class_ids.h"

#include "platform/nmo_platform.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The engine's state of sound `id`, made the first time; NULL when `id` is no CKWaveSound. */
const nmo_wavesound_state_t *eng_sound_state(const nmo_engine_t *engine, nmo_object_id_t id)
{
    /* one resolve: a destroyed (hidden) object resolves to none */
    nmo_world_row_t row;
    return id != 0 && nmo_world_resolve(engine->world, id, &row) && row.class_id == NMO_CID_WAVESOUND
        ? nmo_world_row_get(&row, NMO_CID_WAVESOUND) : NULL;
}

/* The wave file a wave sound's state names: CKSound's file name, else an older wave sound's */
static const char *sound_state_file(const nmo_wavesound_state_t *state)
{
    if (state->base.file_name != NULL && state->base.file_name[0] != '\0') return state->base.file_name;
    return state->has_wave_file_name && state->wave_file_name != NULL && state->wave_file_name[0] != '\0'
        ? state->wave_file_name : NULL;
}

nmo_wavesound_state_t *eng_sound_state_mut(nmo_engine_t *engine, nmo_object_id_t id)
{
    /* only a live CKWaveSound has the layer to write */
    nmo_wavesound_state_t *state = id != 0 ? nmo_world_get_mut(engine->world, id, NMO_CID_WAVESOUND) : NULL;
    if (state != NULL) state->has_data2 = 1;
    return state;
}

float eng_sound_pitch(const nmo_wavesound_state_t *state)
{
    return state->pitch > 0.0f ? state->pitch : 1.0f;
}

uint32_t eng_sound_type(const nmo_wavesound_state_t *state)
{
    return (state->state_flags & CK_WAVESOUND_ALLTYPE) != 0 ? state->state_flags & CK_WAVESOUND_ALLTYPE
                                                            : CK_WAVESOUND_BACKGROUND;
}

nmo_object_id_t eng_sound_attached(const nmo_engine_t *engine, nmo_object_id_t id)
{
    const nmo_wavesound_state_t *state = eng_sound_state(engine, id);
    nmo_object_id_t attached = state != NULL ? nmo_world_ref(engine->world, id, &state->attached_object) : 0;
    return attached != 0 && !eng_destroyed(engine, attached) ? attached : 0;
}

bool eng_sound_set_attached(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t entity)
{
    nmo_wavesound_state_t *state = eng_sound_state_mut(engine, id);
    if (state == NULL) return false;
    nmo_ref_t ref = nmo_ref_from_id(0);
    if (entity != 0 && !nmo_world_ref_to(engine->world, id, entity, &ref)) return false;
    state->attached_object = ref;
    return true;
}

bool eng_sound_set_flag(nmo_engine_t *engine, nmo_object_id_t id, uint32_t flag, bool on)
{
    nmo_wavesound_state_t *state = eng_sound_state_mut(engine, id);
    if (state == NULL) return false;
    state->state_flags = on ? state->state_flags | flag : state->state_flags & ~flag;
    return true;
}

eng_sound_t *eng_sound(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_audio_t *audio = eng_audio_state(engine);
    if (audio == NULL || audio->sound_cid == 0 || id == 0) return NULL;
    /* The dense component lookup already checks the live bit. */
    eng_sound_t *existing = nmo_world_get_mut(engine->world, id, audio->sound_cid);
    if (!existing || existing->id == id) return existing;
    nmo_world_row_t object_row;
    if (!nmo_world_resolve(engine->world, id, &object_row) || object_row.class_id != NMO_CID_WAVESOUND) {
        return NULL;
    }
    const nmo_wavesound_state_t *state = nmo_world_row_get(&object_row, NMO_CID_WAVESOUND);
    eng_sound_t *sound = existing;
    memset(sound, 0, sizeof(*sound));
    sound->id = id;
    sound->manager = eng_sound_manager(engine);
    sound->length = state != NULL && state->has_duration ? (float)state->duration : 0.0f;
    sound->equalization = 1.0f;
    return sound;
}

/* Capture the selected manager as wave objects enter the engine. */
static nmo_status_t load_sounds(nmo_engine_t *engine, void *manager_state, const eng_range_t *range)
{
    (void)manager_state;
    nmo_world_query_desc_t desc = eng_range_query(engine, range, NMO_CID_WAVESOUND, false);
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world, &desc, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            if (eng_sound(engine, it.ids[i]) == NULL) return NMO_ERR_NOMEM;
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

const char *eng_sound_file(const nmo_engine_t *engine, nmo_object_id_t id)
{
    const nmo_wavesound_state_t *state = eng_sound_state(engine, id);
    return state != NULL ? sound_state_file(state) : NULL;
}

void eng_sound_set_file(nmo_engine_t *engine, eng_sound_t *sound, const char *name)
{
    /* CKSound::SetSoundFileName: the world's CKSound names it (the world's arena keeps the name) */
    nmo_object_id_t id = sound->id;
    nmo_arena_t *arena = eng_sound_state(engine, id) != NULL ? nmo_world_arena(engine->world, id) : NULL;
    const char *copy = arena != NULL ? nmo_arena_strdup(arena, name) : NULL;
    nmo_wavesound_state_t *state = copy != NULL ? nmo_world_get_mut(engine->world, id, NMO_CID_WAVESOUND) : NULL;
    if (state != NULL) {
        state->base.file_name = (char *)copy;
        ++sound->source_generation;
    }
}

bool nmo_engine_sound_load(nmo_engine_t *engine, nmo_object_id_t id, const char *name)
{
    if (engine == NULL || eng_sound(engine, id) == NULL) return false;
    float length = name != NULL ? eng_wave_length(engine, name) : -1.0f;
    eng_sound_t *sound = eng_sound(engine, id);
    if (sound == NULL) return false;
    eng_sound_stop(sound, 0.0f);
    if (!(length >= 0.0f)) return false;
    sound->length = length;
    eng_sound_set_file(engine, sound, name);
    /* CKWaveSound's duration, in whole milliseconds as it saves it */
    nmo_wavesound_state_t *state = nmo_world_get_mut(engine->world, id, NMO_CID_WAVESOUND);
    if (state != NULL) {
        state->duration = (int32_t)length;
        state->has_duration = 1;
    }
    return true;
}

static void free_sound_instances(nmo_engine_t *engine, eng_audio_t *audio)
{
    for (size_t i = 0; i < audio->instances.count; ++i) {
        eng_storage_free(engine->world_allocator, NMO_ARRAY_DATA(eng_sound_instance_t, &audio->instances)[i].file);
    }
    audio->instances.count = 0;
}

static void free_sounds(nmo_engine_t *engine, void *manager_state)
{
    eng_audio_t *audio = (eng_audio_t *)manager_state;
    if (audio == NULL) return;
    free_sound_instances(engine, audio);
    nmo_array_dispose(&audio->instances);
    nmo_array_dispose(&audio->voices);
    eng_storage_free(engine->world_allocator, audio->voice_names);
    eng_storage_free(engine->world_allocator, audio->voice_tones);
    eng_wave_cache_release(audio->waves);
}

bool eng_wave_cache_retain(eng_wave_cache_t *cache)
{
    if (!cache || cache->references == SIZE_MAX) return false;
    ++cache->references;
    return true;
}

static eng_wave_cache_t *wave_cache_create(void)
{
    size_t bytes = 0;
    nmo_allocator_t alloc = nmo_allocator_heap_counting(&bytes);
    eng_wave_cache_t *cache =
        (eng_wave_cache_t *)eng_storage_calloc(&alloc, 1u, sizeof(*cache));
    if (cache == NULL) {
        return NULL;
    }
    cache->references = 1;
    cache->bytes = bytes;
    cache->allocator = nmo_allocator_heap_counting(&cache->bytes);
    return cache;
}

void eng_wave_cache_release(eng_wave_cache_t *cache)
{
    while (cache && --cache->references == 0) {
        eng_wave_cache_t *parent = cache->parent;
        nmo_allocator_t alloc = cache->allocator;
        alloc.user_data = NULL;
        eng_wave_t *entries = NMO_ARRAY_DATA(eng_wave_t, &cache->entries);
        for (size_t i = 0; i < cache->entries.count; ++i) {
            nmo_free(&alloc, entries[i].name);
            nmo_free(&alloc, entries[i].data);
        }
        nmo_array_dispose(&cache->entries);
        nmo_free(&alloc, cache);
        cache = parent;
    }
}

/* The common inactive run needs only the playing flags. Keep the tail
   and mixed groups in world order, including paused and fading voices. */
static inline uint32_t skip_idle_sounds(const eng_sound_t *sounds, uint32_t i, uint32_t count)
{
    while (count - i >= 4 && !((unsigned)sounds[i].playing | sounds[i + 1].playing |
                               sounds[i + 2].playing | sounds[i + 3].playing))
        i += 4;
    return i;
}

/* A query range is contiguous. Resolve the read-only wave column once
   per range, but enter the world write barrier for each playing voice.
   Registration uses sizeof(eng_sound_t) and its natural alignment. */
static inline eng_sound_t *playing_sound_mut(nmo_engine_t *engine, const eng_audio_t *audio,
                                            const nmo_world_iter_t *it, const eng_sound_t *sounds,
                                            uint32_t i)
{
    const eng_sound_t *sound = sounds + i;
    if (!sound->playing || sound->paused || !sound->id) return NULL;
    return nmo_world_get_mut(engine->world, it->ids[i], audio->sound_cid);
}

/* The sounds move on by the frame time (the sound manager's frame). */
static void sounds_begin_frame(nmo_engine_t *engine, void *manager_state)
{
    eng_audio_t *audio = (eng_audio_t *)manager_state;
    if (audio->sound_cid != 0) {
        nmo_world_iter_t it;
        nmo_world_query_begin(engine->world,
                              &(nmo_world_query_desc_t){.class_id = NMO_CID_WAVESOUND, .derived = false},
                              &it);
        while (nmo_world_query_next(&it)) {
            const eng_sound_t *sounds = nmo_world_row_get(&it.row, audio->sound_cid);
            if (!sounds) continue;
            for (uint32_t i = 0; i < it.count; i++) {
                i = skip_idle_sounds(sounds, i, it.count);
                if (i == it.count) break;
                eng_sound_t *sound = playing_sound_mut(engine, audio, &it, sounds, i);
                if (!sound) continue;
                sound->position += engine->delta;
                if (sound->fade_left > 0.0f) {
                    sound->fade_left -= engine->delta;
                    if (sound->fade_left <= 0.0f) {
                        sound->fade_left = 0.0f;
                        sound->playing = false;
                    }
                }
                if (sound->position >= sound->length) {
                    const nmo_wavesound_state_t *state = eng_sound_state(engine, sound->id);
                    if (state == NULL || !(state->state_flags & CK_WAVESOUND_LOOPED)) sound->playing = false;
                }
            }
        }
    }
    size_t kept = 0;
    for (size_t i = 0; i < audio->instances.count; i++) {
        eng_sound_instance_t *instance = &NMO_ARRAY_DATA(eng_sound_instance_t, &audio->instances)[i];
        if (!audio->instances_paused) instance->position += engine->delta;
        if (instance->position < instance->length) {
            NMO_ARRAY_DATA(eng_sound_instance_t, &audio->instances)[kept++] = *instance;
        } else {
            eng_storage_free(engine->world_allocator, instance->file);
        }
    }
    audio->instances.count = kept;
}

static void sounds_pause(nmo_engine_t *engine, void *state)
{
    (void)state;
    eng_audio_t *audio = eng_audio_state(engine);
    if (audio == NULL) return;
    if (audio->sound_cid != 0) {
        nmo_world_iter_t it;
        nmo_world_query_begin(engine->world,
                              &(nmo_world_query_desc_t){.class_id = NMO_CID_WAVESOUND, .derived = false},
                              &it);
        while (nmo_world_query_next(&it)) {
            for (uint32_t i = 0; i < it.count; i++) {
                eng_sound_t *sound = nmo_world_get_mut(engine->world, it.ids[i], audio->sound_cid);
                if (sound != NULL && sound->id != 0 && sound->playing) sound->paused = true;
            }
        }
    }
    audio->instances_paused = true;
}

static void sounds_play(nmo_engine_t *engine, void *state)
{
    (void)state;
    eng_audio_t *audio = eng_audio_state(engine);
    if (audio == NULL) return;
    if (audio->sound_cid != 0) {
        nmo_world_iter_t it;
        nmo_world_query_begin(engine->world,
                              &(nmo_world_query_desc_t){.class_id = NMO_CID_WAVESOUND, .derived = false},
                              &it);
        while (nmo_world_query_next(&it)) {
            for (uint32_t i = 0; i < it.count; i++) {
                eng_sound_t *sound = nmo_world_get_mut(engine->world, it.ids[i], audio->sound_cid);
                if (sound != NULL && sound->id != 0 && sound->playing) sound->paused = false;
            }
        }
    }
    audio->instances_paused = false;
}

static void sounds_reset(nmo_engine_t *engine, void *state)
{
    (void)state;
    eng_audio_t *audio = eng_audio_state(engine);
    if (audio == NULL) return;
    if (audio->sound_cid != 0) {
        nmo_world_iter_t it;
        nmo_world_query_begin(engine->world,
                              &(nmo_world_query_desc_t){.class_id = NMO_CID_WAVESOUND, .derived = false},
                              &it);
        while (nmo_world_query_next(&it)) {
            for (uint32_t i = 0; i < it.count; i++) {
                eng_sound_t *sound = nmo_world_get_mut(engine->world, it.ids[i], audio->sound_cid);
                if (sound != NULL && sound->id != 0) {
                    eng_sound_stop(sound, 0);
                    sound->paused = false;
                }
            }
        }
    }
    free_sound_instances(engine, audio);
    audio->instances_paused = false;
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
    eng_audio_t *audio = eng_audio_state(engine);
    if (audio != NULL) audio->sound_provider_active = true;
}

static void sounds_shutdown(nmo_engine_t *engine, void *state)
{
    sounds_reset(engine, state);
    eng_audio_t *audio = eng_audio_state(engine);
    if (audio != NULL) audio->sound_provider_active = false;
}

static void sounds_pre_launch(nmo_engine_t *engine, void *state)
{
    (void)state;
    eng_audio_t *audio = eng_audio_state(engine);
    const eng_scene_t *next = eng_scene_by_id(engine, engine->scene_transition.next);
    if (audio == NULL || next == NULL) return;
    if (audio->sound_cid != 0) {
        nmo_world_iter_t it;
        nmo_world_query_begin(engine->world,
                              &(nmo_world_query_desc_t){.class_id = NMO_CID_WAVESOUND, .derived = false},
                              &it);
        while (nmo_world_query_next(&it)) {
            for (uint32_t i = 0; i < it.count; i++) {
                eng_sound_t *sound = nmo_world_get_mut(engine->world, it.ids[i], audio->sound_cid);
                if (sound != NULL && sound->id != 0 && sound->playing && !eng_scene_contains(next, sound->id)) {
                    sound->paused = true;
                }
            }
        }
    }
    size_t kept = 0;
    for (size_t i = 0; i < audio->instances.count; i++) {
        eng_sound_instance_t instance = NMO_ARRAY_DATA(eng_sound_instance_t, &audio->instances)[i];
        if (eng_scene_contains(next, instance.sound)) {
            NMO_ARRAY_DATA(eng_sound_instance_t, &audio->instances)[kept++] = instance;
        } else {
            eng_storage_free(engine->world_allocator, instance.file);
        }
    }
    audio->instances.count = kept;
}

/* A destroyed wave sound stops, and its instances go */
static void sound_pre_delete(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_audio_t *audio = eng_audio_state(engine);
    if (audio == NULL) return;
    eng_sound_t *sound = audio->sound_cid != 0 ? nmo_world_get_mut(engine->world, id, audio->sound_cid) : NULL;
    if (sound != NULL && sound->id != 0) eng_sound_stop(sound, 0);
    size_t kept = 0;
    for (size_t i = 0; i < audio->instances.count; i++) {
        eng_sound_instance_t instance = NMO_ARRAY_DATA(eng_sound_instance_t, &audio->instances)[i];
        if (instance.sound != id) {
            NMO_ARRAY_DATA(eng_sound_instance_t, &audio->instances)[kept++] = instance;
        } else {
            eng_storage_free(engine->world_allocator, instance.file);
        }
    }
    audio->instances.count = kept;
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
    eng_audio_t *audio = eng_audio_state(engine);
    if (audio == NULL || key == 0) return;
    for (size_t i = audio->instances.count; i != 0; i--) {
        eng_sound_instance_t *instance = &NMO_ARRAY_DATA(eng_sound_instance_t, &audio->instances)[i - 1];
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
        .state_size = sizeof(eng_stock_sound_manager_t), .slot = ENG_MANAGER_SLOT_STOCK_SOUND,
        .service = &stock_sound_interface.base,
        .init = sounds_initialize, .end = sounds_shutdown,
        .reset = sounds_reset, .pause = sounds_pause, .play = sounds_play,
        .pre_launch_scene = sounds_pre_launch,
    };
    eng_audio_t *audio = eng_audio_state(engine);
    if (audio == NULL) return NMO_ERR_INVALID_STATE;
    audio->waves = wave_cache_create();
    if (audio->waves == NULL) return NMO_ERR_NOMEM;
    return eng_add_manager(engine, &sound_manager, NULL);
}

uint32_t eng_sound_play_instance(nmo_engine_t *engine, const eng_sound_t *sound,
                                  float min_delay, const eng_sound_placement_t *placement)
{
    eng_audio_t *audio = eng_audio_state(engine);
    const nmo_wavesound_state_t *state = eng_sound_state(engine, sound->id);
    if (audio == NULL || !audio->sound_provider_active ||
        sound->manager.service != &stock_sound_interface ||
        state == NULL || (state->state_flags & CK_WAVESOUND_NODUPLICATE) != 0 || sound->length <= 0.0f) {
        return 0;
    }
    float now = (float)engine->time;
    if (min_delay > 0.0f) {
        for (size_t i = 0; i < audio->instances.count; ++i) {
            const eng_sound_instance_t *other = &NMO_ARRAY_DATA(eng_sound_instance_t, &audio->instances)[i];
            if (other->sound == sound->id && other->source_generation == sound->source_generation &&
                now - other->started_at < min_delay) {
                return 0;
            }
        }
    }
    const char *name = eng_sound_file(engine, sound->id);
    eng_sound_instance_t *instance = NULL;
    size_t length = name ? strlen(name) + 1 : 0;
    bool small = length && length <= sizeof(instance->short_file);
    char *file = small ? NULL : eng_storage_strdup(engine->world_allocator, name);
    if (name && !small && !file) return 0;
    size_t capacity = audio->instances.capacity;
#ifdef NMO_COW_ENABLED
    /* Keep a bounded prefix of overlapping voices addressable from an
     * early encoding root. The usual grow path remains available. */
    if (!capacity && engine->runtime_region)
        (void)NMO_ARRAY_RESERVE(eng_sound_instance_t, &audio->instances, 32, engine->world_allocator);
#endif
    if (!NMO_ARRAY_PUSH(&audio->instances, engine->world_allocator, instance)) {
        eng_storage_free(engine->world_allocator, file);
        return 0;
    }
    if (audio->instance_keys == UINT32_MAX) audio->instance_keys = 0;
    /* Placement comes from the caller. Its ABI padding can contain
     * stack bytes, which must not become part of a portable sound row. */
    size_t fresh = audio->instances.capacity - capacity;
    memset(instance, 0, (fresh ? fresh : 1) * sizeof(*instance));
    instance->key = ++audio->instance_keys;
    instance->sound = sound->id;
    instance->file = file;
    instance->source_generation = sound->source_generation;
    instance->started_at = now;
    instance->length = sound->length;
    instance->gain = 1.0f;
    instance->pitch = eng_sound_pitch(state);
    instance->pan = state->pan;
    instance->priority = state->priority;
    instance->equalization = sound->equalization;
    instance->cone[0] = state->cone_in_angle;
    instance->cone[1] = state->cone_out_angle;
    instance->cone[2] = state->cone_out_gain;
    instance->min_distance = state->min_distance;
    instance->max_distance = state->max_distance;
    instance->mute_after_max = state->distance_behavior != 0;
    instance->placement.background = !placement || placement->background;
    if (placement) {
        instance->placement.attached = placement->attached;
        instance->placement.position = placement->position;
        instance->placement.direction = placement->direction;
    }
    instance->inline_file = small;
    if (small) memcpy(instance->short_file, name, length);
    return instance->key;
}

/* The gain a sound plays at now: its own, through its fade in and out */
static float eng_sound_gain(const eng_sound_t *sound, const nmo_wavesound_state_t *state)
{
    float gain = state->gain;
    const float faded = sound->position - sound->fade_start;
    if (sound->fade_in > 0.0f && faded < sound->fade_in) {
        gain *= faded / sound->fade_in;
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
    return listener != 0 && eng_entity_index(engine, listener) >= 0 ? listener : eng_render_camera(engine);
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
static void eng_voice_place(nmo_engine_t *engine, const eng_sound_t *sound, const nmo_wavesound_state_t *state,
                            nmo_engine_voice_t *voice, float global_gain)
{
    voice->gain *= global_gain;
    voice->type = eng_sound_type(state);
    voice->priority = state->priority;
    voice->cone[0] = state->cone_in_angle;
    voice->cone[1] = state->cone_out_angle;
    voice->cone[2] = state->cone_out_gain;
    voice->min_distance = state->min_distance;
    voice->max_distance = state->max_distance;
    voice->mute_after_max = state->distance_behavior != 0;
    eng_vector_t position = {state->position.x, state->position.y, state->position.z};
    eng_vector_t direction = {state->direction.x, state->direction.y, state->direction.z};
    eng_place_voice(engine, voice, eng_sound_attached(engine, sound->id), position, direction);
}

/*
 * DX7SoundManager::PostProcess calls CKWaveSound::UpdatePosition with the
 * time manager's delta (ms) for each sound playing that is not a background
 * one; PositionSource sets the source's velocity to the world position's
 * change since the last update divided by the time step in seconds, and
 * keeps the position for the next update.
 */
/* DX7SoundManager::PostProcess: CKWaveSound::UpdatePosition of each playing sound but a background one */
static void sounds_end_frame(nmo_engine_t *engine, void *manager_state)
{
    eng_audio_t *audio = (eng_audio_t *)manager_state;
    const float seconds = engine->delta * 0.001f;
    if (audio->sound_cid == 0) return;
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world,
                          &(nmo_world_query_desc_t){.class_id = NMO_CID_WAVESOUND, .derived = false},
                          &it);
    while (nmo_world_query_next(&it)) {
        const eng_sound_t *sounds = nmo_world_row_get(&it.row, audio->sound_cid);
        if (!sounds) continue;
        for (uint32_t i = 0; i < it.count; i++) {
            i = skip_idle_sounds(sounds, i, it.count);
            if (i == it.count) break;
            eng_sound_t *sound = playing_sound_mut(engine, audio, &it, sounds, i);
            if (!sound) continue;
            const nmo_wavesound_state_t *state = eng_sound_state(engine, sound->id);
            if (state == NULL || (eng_sound_type(state) & 1u) != 0) {
                continue;
            }
            eng_vector_t position = {state->position.x, state->position.y, state->position.z};
            nmo_object_id_t attached_id = eng_sound_attached(engine, sound->id);
            int32_t attached = attached_id != 0 ? eng_entity_index(engine, attached_id) : -1;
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
}

bool nmo_engine_sound_listener(const nmo_engine_t *engine, nmo_object_id_t *out_listener,
                               float *out_distance_factor, float *out_doppler_factor, float *out_global_gain)
{
    if (engine == NULL) {
        return false;
    }
    const eng_listener_settings_t *manager = eng_sound_listener_settings(engine);
    if (out_listener != NULL) {
        *out_listener = manager->listener != 0 ? manager->listener : eng_render_camera(engine);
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

static nmo_engine_voice_t *append_voice(nmo_engine_t *engine, eng_audio_t *media,
                                        bool include_tones, float tone)
{
    size_t index = media->voices.count;
    if (include_tones && !eng_storage_reserve(engine->world_allocator, (void **)&media->voice_tones,
                                              &media->voice_tones_capacity, index + 1u, sizeof(*media->voice_tones))) {
        return NULL;
    }
    nmo_engine_voice_t *voice;
    if (!NMO_ARRAY_PUSH(&media->voices, engine->world_allocator, voice)) return NULL;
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
    eng_audio_t *audio = eng_audio_state(engine);
    if (audio == NULL) {
        return NULL;
    }
    audio->voices.count = 0;
    const float global_gain = eng_sound_listener_settings(engine)->global_gain;
    if (audio->sound_cid != 0) {
        nmo_world_iter_t it;
        nmo_world_query_begin(engine->world,
                              &(nmo_world_query_desc_t){.class_id = NMO_CID_WAVESOUND, .derived = false},
                              &it);
        while (nmo_world_query_next(&it)) {
            for (uint32_t i = 0; i < it.count; i++) {
                const eng_sound_t *sound = nmo_world_get(engine->world, it.ids[i], audio->sound_cid);
                if (sound == NULL || sound->id == 0 || !sound->playing) continue;
                const nmo_wavesound_state_t *state = eng_sound_state(engine, sound->id);
                const char *file = state != NULL ? sound_state_file(state) : NULL;
                if (file == NULL) continue;
                nmo_engine_voice_t *voice = append_voice(engine, audio, out_tones != NULL, sound->equalization);
                if (voice == NULL) continue;
                *voice = (nmo_engine_voice_t){.key = sound->id, .sound = sound->id, .file = file,
                                              .start = sound->starts, .position = sound->position,
                                              .gain = eng_sound_gain(sound, state), .pitch = eng_sound_pitch(state),
                                              .pan = state->pan,
                                              .loop = (state->state_flags & CK_WAVESOUND_LOOPED) != 0,
                                              .paused = sound->paused};
                eng_voice_place(engine, sound, state, voice, global_gain);
            }
        }
    }
    for (size_t i = 0; i < audio->instances.count; i++) {
        const eng_sound_instance_t *instance = &NMO_ARRAY_DATA(eng_sound_instance_t, &audio->instances)[i];
        const char *file = instance->inline_file ? instance->short_file : instance->file;
        if (file == NULL) continue;
        nmo_engine_voice_t *voice = append_voice(engine, audio, out_tones != NULL, instance->equalization);
        if (voice == NULL) continue;
        const eng_sound_placement_t *place = &instance->placement;
        /* Instance keys count apart from object IDs: from the top of the range down. */
        *voice = (nmo_engine_voice_t){
            .key = UINT32_MAX - instance->key, .sound = instance->sound, .file = file,
            .position = instance->position, .gain = instance->gain * global_gain,
            .pitch = instance->pitch, .pan = instance->pan, .priority = instance->priority,
            .paused = audio->instances_paused,
            .type = place->background ? CK_WAVESOUND_BACKGROUND : CK_WAVESOUND_POINT,
            .cone = {instance->cone[0], instance->cone[1], instance->cone[2]},
            .min_distance = instance->min_distance, .max_distance = instance->max_distance,
            .mute_after_max = instance->mute_after_max,
        };
        if (!place->background) {
            eng_place_voice(engine, voice, place->attached, place->position, place->direction);
        }
    }
    /* A host can play more instances or replace a source before its next
     * query. Keep all returned names independent of the live sound rows. */
    nmo_engine_voice_t *voices = audio->voices.data;
    size_t bytes = 0;
    for (size_t i = 0; i < audio->voices.count; ++i) {
        size_t length = strlen(voices[i].file) + 1;
        if (length > SIZE_MAX - bytes) return NULL;
        bytes += length;
    }
    if (bytes && !eng_storage_reserve(engine->world_allocator, (void **)&audio->voice_names,
                                      &audio->voice_names_capacity, bytes, 1)) return NULL;
    char *name = audio->voice_names;
    for (size_t i = 0; i < audio->voices.count; ++i) {
        size_t length = strlen(voices[i].file) + 1;
        memcpy(name, voices[i].file, length);
        voices[i].file = name;
        name += length;
    }
    *out_count = audio->voices.count;
    if (out_tones != NULL && *out_count != 0) *out_tones = audio->voice_tones;
    return audio->voices.data;
}

unsigned char *nmo_engine_read_sound_file(nmo_engine_t *engine, const char *name,
                                          size_t *out_size)
{
    return engine != NULL && name != NULL
               ? eng_read_path_file(engine, engine->host_allocator, name, 2, out_size)
               : NULL;
}

bool nmo_engine_sound_is_playing(const nmo_engine_t *engine, nmo_object_id_t sound_id)
{
    const eng_audio_t *audio = eng_audio_state(engine);
    if (audio == NULL || audio->sound_cid == 0 || sound_id == 0) return false;
    const eng_sound_t *sound = nmo_world_get(engine->world, sound_id, audio->sound_cid);
    return sound != NULL && sound->id == sound_id && sound->playing && !sound->paused;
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
    const eng_wave_t *wave = eng_wave(engine, eng_sound_file(engine, sound_id));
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

/* CKWaveSound::Play rewinds a sound that was stopped, or one that could be restarted when its
   file is not streamed. The buffer of any other goes on, paused or not. */
static bool sound_play_rewinds(nmo_engine_t *engine, const eng_sound_t *sound)
{
    if (!sound->playing) return true;
    const nmo_wavesound_state_t *state = eng_sound_state(engine, sound->id);
    if (state == NULL || (state->state_flags & CK_WAVESOUND_COULDBERESTARTED) == 0) return false;
    return (state->state_flags & CK_WAVESOUND_FILESTREAMED) == 0 ||
           (state->state_flags & CK_WAVESOUND_STREAMFULLYLOADED) != 0;
}

void eng_sound_play(nmo_engine_block_t *b, eng_sound_t *sound, bool loop, float fade_in)
{
    const eng_audio_t *audio = eng_audio_state(b->engine);
    if (audio == NULL || !audio->sound_provider_active ||
        sound->manager.service != &stock_sound_interface) return;
    if (sound_play_rewinds(b->engine, sound)) {
        sound->position = 0.0f;
        sound->starts++;
    } else if (sound->length > 0.0f && sound->position >= sound->length) {
        sound->position = fmodf(sound->position, sound->length); /* where the loop is */
    }
    sound->playing = true;
    sound->paused = false;
    sound->fade_left = 0.0f;
    sound->fade_in = fade_in > 0.0f ? fade_in : 0.0f;
    sound->fade_start = sound->position;
    nmo_object_id_t id = sound->id;
    eng_sound_set_flag(b->engine, id, CK_WAVESOUND_LOOPED, loop); /* CKWaveSound::SetLoopMode */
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
        const eng_wave_t *wave = eng_wave(engine, name);
        if (!wave || !wave->bytes_per_second) return -1.0f;
        return (float)((double)wave->size * 1000.0 / wave->bytes_per_second);
    }
    return (float)((double)data_size * 1000.0 / (double)bytes_per_second);
}

/* The format and data chunks of a RIFF WAVE file read whole */
static bool eng_wave_parse(nmo_allocator_t *allocator, const unsigned char *bytes, size_t size,
                           eng_wave_t *wave)
{
    if (size < 12 || memcmp(bytes, "RIFF", 4) != 0 || memcmp(bytes + 8, "WAVE", 4) != 0) {
        nmo_audio_pcm_t pcm;
        if (!nmo_audio_decode(allocator, bytes, size, &pcm)) return false;
        wave->data = (uint8_t *)pcm.samples;
        wave->sample_rate = pcm.rate;
        wave->channels = pcm.channels;
        wave->bits_per_sample = 16;
        wave->block_align = pcm.channels * 2;
        wave->bytes_per_second = wave->sample_rate * wave->block_align;
        wave->size = pcm.frames * wave->block_align;
        return true;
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
            wave->data = (uint8_t *)eng_storage_alloc(allocator, wave->size > 0 ? wave->size : 1u);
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
    eng_audio_t *audio = eng_audio_state(engine);
    if (audio == NULL || name == NULL) {
        return NULL;
    }
    eng_wave_cache_t *cache = audio->waves;
    for (eng_wave_cache_t *layer = cache; layer; layer = layer->parent) {
        for (size_t i = 0; i < layer->entries.count; ++i) {
            const eng_wave_t *wave = &NMO_ARRAY_DATA(eng_wave_t, &layer->entries)[i];
            if (strcmp(wave->name, name) == 0) return wave->valid ? wave : NULL;
        }
    }

    /* Read and parse before pushing into cache->entries so host read callbacks
     * cannot invalidate wave or mutate the COW cache mid-populate. */
    eng_wave_t parsed = {0};
    size_t size = 0;
    unsigned char *bytes = eng_read_path_file(engine, engine->host_allocator, name, 2, &size);
    parsed.valid = bytes != NULL && eng_wave_parse(engine->host_allocator, bytes, size, &parsed);
    eng_storage_free(engine->host_allocator, bytes);
    if (!parsed.valid) {
        eng_storage_free(engine->host_allocator, parsed.data);
        parsed.data = NULL;
        parsed.size = 0;
    }

    cache = audio->waves;
    for (eng_wave_cache_t *layer = cache; layer; layer = layer->parent) {
        for (size_t i = 0; i < layer->entries.count; ++i) {
            const eng_wave_t *existing = &NMO_ARRAY_DATA(eng_wave_t, &layer->entries)[i];
            if (strcmp(existing->name, name) == 0) {
                eng_storage_free(engine->host_allocator, parsed.data);
                return existing->valid ? existing : NULL;
            }
        }
    }

    if (cache->references > 1) {
        eng_wave_cache_t *child = wave_cache_create();
        if (!child) {
            eng_storage_free(engine->host_allocator, parsed.data);
            return NULL;
        }
        child->parent = cache; /* transfer the world's reference */
        audio->waves = cache = child;
    }
    uint8_t *pcm = NULL;
    if (parsed.valid) {
        size_t alloc_size = parsed.size > 0 ? parsed.size : 1u;
        pcm = (uint8_t *)eng_storage_alloc(&cache->allocator, alloc_size);
        if (pcm == NULL) {
            eng_storage_free(engine->host_allocator, parsed.data);
            return NULL;
        }
        memcpy(pcm, parsed.data, parsed.size);
        eng_storage_free(engine->host_allocator, parsed.data);
        parsed.data = pcm;
    }
    eng_wave_t *wave = NULL;
    char *copy = nmo_strdup(&cache->allocator, name);
    if (copy == NULL || !NMO_ARRAY_PUSH(&cache->entries, &cache->allocator, wave)) {
        nmo_free(&cache->allocator, copy);
        nmo_free(&cache->allocator, pcm);
        return NULL;
    }
    *wave = parsed;
    wave->name = copy;
    return wave->valid ? wave : NULL;
}

uint32_t eng_wave_sample_rate(nmo_engine_t *engine, const char *name)
{
    uint32_t sample_rate, bytes_per_second, data_size;
    return name != NULL && eng_wave_scan(engine, name, &sample_rate, &bytes_per_second, &data_size)
               ? sample_rate
               : 0u;
}

eng_wave_cache_t *eng_audio_wave_cache(const nmo_engine_t *engine)
{
    const eng_audio_t *audio = eng_audio_state(engine);
    return audio != NULL ? audio->waves : NULL;
}

bool eng_audio_reserve_sound(nmo_engine_t *engine)
{
    const eng_audio_t *audio = eng_audio_state(engine);
    return audio != NULL && audio->sound_cid != 0;
}

bool eng_audio_has_active_provider(const nmo_engine_t *engine)
{
    const eng_audio_t *audio = eng_audio_state(engine);
    return audio != NULL && audio->sound_provider_active;
}

size_t eng_audio_instance_count(const nmo_engine_t *engine)
{
    const eng_audio_t *audio = eng_audio_state(engine);
    return audio != NULL ? audio->instances.count : 0u;
}

/* The copy values of a wave sound (its kind's copy) */
static nmo_status_t sounds_copy_values(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy,
                                      const eng_copy_t *set)
{
    (void)set;
    return (nmo_world_class(engine->world, original) != NMO_CID_WAVESOUND ||
           eng_copy_sound_manager(engine, original, copy)) ? NMO_OK : NMO_ERR_NOMEM;
}

#ifdef NMO_HAS_CHECKPOINTS
/* The wave cache: the PCM data of every wave file read, shared, unchanged, with the checkpoints */
static void *sounds_checkpoint_shared(const nmo_engine_t *engine, const void *manager_state)
{
    (void)engine;
    const eng_audio_t *audio = (const eng_audio_t *)manager_state;
    return audio != NULL ? audio->waves : NULL;
}

static bool sounds_retain_shared(void *data)
{
    return eng_wave_cache_retain(data);
}

static void sounds_release_shared(void *data)
{
    eng_wave_cache_release(data);
}

/* The bytes of the waves read since the root image's */
static void sounds_shared_stats(const void *data, const void *root, nmo_engine_checkpoint_stats_t *stats)
{
    size_t bytes = 0;
    for (const eng_wave_cache_t *cache = data; cache && cache != root; cache = cache->parent) {
        bytes += cache->bytes;
    }
    stats->wave_bytes += bytes;
}
#endif

static const eng_engine_hooks_t sounds_engine_hooks = {
    .order = ENG_STAGE_SOUND,
    .begin_frame = sounds_begin_frame,
    .after_post_process = sounds_end_frame,
    .objects_loaded = load_sounds,
};

static void sounds_init(nmo_engine_t *engine, void *manager_state)
{
    eng_audio_t *audio = (eng_audio_t *)manager_state;
    const nmo_class_id_t cls = NMO_CID_WAVESOUND;
    const nmo_component_desc_t desc = {
        .kind = NMO_COMPONENT_COLUMN,
        .size = sizeof(eng_sound_t),
        .align = _Alignof(eng_sound_t),
        .classes = &cls,
        .class_count = 1u,
    };
    (void)nmo_world_register_component(engine->world, &desc, &audio->sound_cid);
}

#ifdef NMO_COW_ENABLED
static void visit_sounds(const nmo_engine_t *engine, const void *state, eng_transfer_visitor_t *v)
{
    const eng_audio_t *audio = state;
    ENG_TRANSFER(v, audio->instance_keys);
    ENG_TRANSFER(v, audio->instances.count);
    ENG_TRANSFER(v, audio->instances_paused);
    const eng_sound_instance_t *instances = NMO_ARRAY_DATA(eng_sound_instance_t, &audio->instances);
    for (size_t i = 0; i < audio->instances.capacity; ++i) {
        ENG_TRANSFER(v, instances[i].key);
        ENG_TRANSFER(v, instances[i].sound);
        v->visit(v, instances[i].short_file,
                 sizeof(*instances) - offsetof(eng_sound_instance_t, short_file));
    }
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world,
                          &(nmo_world_query_desc_t){.class_id = NMO_CID_WAVESOUND}, &it);
    while (nmo_world_query_next(&it)) {
        const eng_sound_t *sounds = nmo_world_row_get(&it.row, audio->sound_cid);
        const nmo_wavesound_state_t *waves = nmo_world_row_get(&it.row, NMO_CID_WAVESOUND);
        for (uint32_t i = 0; i < it.count; ++i) {
            if (sounds) v->visit(v, &sounds[i].length, sizeof(eng_sound_t) - offsetof(eng_sound_t, length));
            if (waves) v->visit(v, &waves[i].state_flags,
                offsetof(nmo_wavesound_state_t, attached_object) - offsetof(nmo_wavesound_state_t, state_flags));
        }
    }
}
#endif

const eng_manager_desc_t eng_sounds_desc = {
#ifdef NMO_COW_ENABLED
    .visit_transfer = visit_sounds,
#endif
    .name = "sounds",
    .state_size = sizeof(eng_audio_t),
    .slot = ENG_MANAGER_SLOT_SOUNDS,
    .init = sounds_init,
    .destroy = free_sounds,
    .engine_hooks = &sounds_engine_hooks,
#ifdef NMO_HAS_CHECKPOINTS
    .checkpoint_shared = sounds_checkpoint_shared,
    .retain_shared = sounds_retain_shared,
    .release_shared = sounds_release_shared,
    .shared_stats = sounds_shared_stats,
#endif
};

/* A wave sound made at run time gets its runtime sound at once */
static void sound_created(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_sound(engine, id);
}

const eng_object_kind_t eng_sound_kind = {
    .name = "wave sound",
    .class_id = NMO_CID_WAVESOUND,
    .pre_delete = sound_pre_delete,
    .prepare_create = eng_audio_reserve_sound,
    .created = sound_created,
    .copy = sounds_copy_values,
};
