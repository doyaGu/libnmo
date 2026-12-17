/** @file manager.c TT Toolbox and TT Time Manager state, residency and motor settings. */

#include "toolbox_manager.h"
#include "bb/nmo_bb_terratools.h"

#include "core/nmo_allocator.h"
#include "engine/nmo_engine_render.h"
#include "engine/nmo_world.h"
#include "engine/sdk/nmo_engine_files.h"
#include "object/nmo_class_ids.h"

#include <stdlib.h>
#include <string.h>

#define TT_TOOLBOX_MANAGER_GUID NMO_GUID_INIT(0x6d344882, 0x164151e7)

typedef struct tt_toolbox_state {
    bool debug_mode;
    bool chrono_on;
    nmo_object_id_t *video_textures;
    size_t video_texture_count;
    size_t video_texture_capacity;
    uint32_t flush_generation;
    float motor_volume;
    float motor_global_volume;
    tt_motor_band_t motor_bands[3];
} tt_toolbox_state_t;

static void tt_toolbox_destroy(nmo_engine_t *runtime, void *state)
{
    tt_toolbox_state_t *tt = (tt_toolbox_state_t *)state;
    nmo_free(nmo_engine_world_allocator(runtime), tt->video_textures);
    tt->video_textures = NULL;
    tt->video_texture_count = 0;
    tt->video_texture_capacity = 0;
}

static const nmo_engine_manager_service_t tt_toolbox_service = {
    .guid = TT_TOOLBOX_MANAGER_GUID,
};

static const nmo_engine_manager_desc_t tt_toolbox_manager_desc = {
    .name = "TT Toolbox",
    .guid = TT_TOOLBOX_MANAGER_GUID,
    .state_size = sizeof(tt_toolbox_state_t),
    .destroy = tt_toolbox_destroy,
    .service = &tt_toolbox_service,
};

static tt_clock_t *stock_tt_clock(void *state)
{
    return (tt_clock_t *)state;
}

static const tt_time_service_t tt_time_service = {
    .base = {TT_TIME_MANAGER_GUID_INIT},
    .clock = stock_tt_clock,
};

static const nmo_engine_manager_desc_t tt_time_manager_desc = {
    .name = "TT Time Manager",
    .guid = TT_TIME_MANAGER_GUID_INIT,
    .state_size = sizeof(tt_clock_t),
#ifdef NMO_COW_ENABLED
    .transfer_value = true,
#endif
    .service = &tt_time_service.base,
};

static tt_toolbox_state_t *active_toolbox_state(const nmo_engine_t *runtime)
{
    void *state = NULL;
    const nmo_engine_manager_service_t *service =
        nmo_engine_active_manager_service(runtime, tt_toolbox_manager_desc.guid, &state);
    return service == &tt_toolbox_service ? (tt_toolbox_state_t *)state : NULL;
}

nmo_status_t tt_toolbox_register_manager(nmo_engine_t *runtime)
{
    if (active_toolbox_state(runtime) == NULL) {
        tt_toolbox_state_t *tt = NULL;
        nmo_status_t status = nmo_engine_register_manager(
            runtime, &tt_toolbox_manager_desc, NULL, (void **)&tt);
        if (status != NMO_OK) {
            return status;
        }
        /* Initialize the DLL's motor settings. */
        tt->motor_volume = 1.0f;
        tt->motor_global_volume = 1.0f;
        tt->motor_bands[0] = (tt_motor_band_t){2.0f, 0.5f, 5.0f, 0.0f, 0.0f, 0.0f};
        tt->motor_bands[1] = (tt_motor_band_t){2.0f, 0.5f, 10.0f, 5.0f, 0.0f, 0.0f};
        tt->motor_bands[2] = (tt_motor_band_t){2.0f, 0.5f, 20.0f, 10.0f, 0.0f, 0.0f};
        tt->flush_generation = nmo_engine_texture_flush_generation(runtime);
    }

    void *clock_state = NULL;
    if (nmo_engine_active_manager_service(runtime, TT_TIME_MANAGER_GUID, &clock_state) == NULL) {
        nmo_status_t status = nmo_engine_register_manager(
            runtime, &tt_time_manager_desc, NULL, &clock_state);
        if (status != NMO_OK && status != NMO_ERR_ALREADY_EXISTS) {
            return status;
        }
        if (clock_state != NULL) {
            ((tt_clock_t *)clock_state)->running = true;
        }
    }
    return NMO_OK;
}

bool tt_toolbox_debug_mode(const nmo_engine_t *runtime)
{
    const tt_toolbox_state_t *state = active_toolbox_state(runtime);
    return state != NULL && state->debug_mode;
}

void tt_toolbox_set_debug_mode(nmo_engine_t *runtime, bool enabled)
{
    tt_toolbox_state_t *state = active_toolbox_state(runtime);
    if (state != NULL) {
        state->debug_mode = enabled;
    }
}

tt_clock_t *tt_clock_active(nmo_engine_t *runtime)
{
    void *state = NULL;
    const tt_time_service_t *provider = (const tt_time_service_t *)
        nmo_engine_active_manager_service(runtime, TT_TIME_MANAGER_GUID, &state);
    return provider != NULL ? provider->clock(state) : NULL;
}

bool nmo_bb_terratools_elapsed_ms(nmo_engine_t *engine, float *elapsed)
{
    if (!engine || !elapsed) return false;
    const tt_clock_t *clock = tt_clock_active(engine);
    if (!clock) return false;
    *elapsed = tt_clock_elapsed(clock);
    return true;
}

void tt_clock_reset(tt_clock_t *clock)
{
    if (clock != NULL) {
        clock->running = true;
        clock->elapsed = 0.0f;
    }
}

void tt_clock_set_running(tt_clock_t *clock, bool running)
{
    if (clock != NULL) {
        clock->running = running;
    }
}

float tt_clock_step(tt_clock_t *clock, float delta)
{
    if (clock == NULL) {
        return 0.0f;
    }
    float elapsed = clock->elapsed + delta;
    if (clock->running) {
        clock->elapsed = elapsed;
    }
    return elapsed;
}

float tt_clock_elapsed(const tt_clock_t *clock)
{
    return clock != NULL ? clock->elapsed : 0.0f;
}

bool tt_toolbox_chronometer_resume(nmo_engine_t *runtime)
{
    tt_toolbox_state_t *state = active_toolbox_state(runtime);
    if (state == NULL || !state->chrono_on) {
        return false;
    }
    state->chrono_on = false;
    return true;
}

void tt_toolbox_chronometer_pause(nmo_engine_t *runtime)
{
    tt_toolbox_state_t *state = active_toolbox_state(runtime);
    if (state != NULL) {
        state->chrono_on = true;
    }
}

void tt_format_elapsed_time(float milliseconds, char text[9])
{
    memcpy(text, "00:00:00", 9);
    if (milliseconds < 3600000.0f && milliseconds > 0.0f) {
        int64_t ms = (int64_t)milliseconds;
        int32_t seconds = (int32_t)(int64_t)((double)(ms - ms % 1000) * 0.001) % 60;
        int32_t minutes = (int32_t)(ms / 60000);
        if (minutes > 59) {
            minutes = 0;
        }
        int32_t centi = (int32_t)(int64_t)((double)(ms % 1000) * 0.1);
        text[0] = (char)('0' + minutes / 10);
        text[1] = (char)('0' + minutes % 10);
        text[3] = (char)('0' + seconds / 10);
        text[4] = (char)('0' + seconds % 10);
        text[6] = (char)('0' + centi / 10);
        text[7] = (char)('0' + centi % 10);
    }
}

static void sync_video_textures(const nmo_engine_t *runtime, tt_toolbox_state_t *state)
{
    uint32_t generation = nmo_engine_texture_flush_generation(runtime);
    if (state->flush_generation != generation) {
        state->video_texture_count = 0;
        state->flush_generation = generation;
    }
}

static bool has_video_texture(const tt_toolbox_state_t *state, nmo_object_id_t id)
{
    for (size_t i = 0; i < state->video_texture_count; i++) {
        if (state->video_textures[i] == id) {
            return true;
        }
    }
    return false;
}

static bool add_video_texture(nmo_engine_t *runtime, tt_toolbox_state_t *state, nmo_object_id_t id)
{
    if (has_video_texture(state, id)) {
        return false;
    }
    if (state->video_texture_count == state->video_texture_capacity) {
        size_t next_cap = state->video_texture_capacity > 0 ? state->video_texture_capacity * 2u : 16u;
        nmo_allocator_t *storage = nmo_engine_world_allocator(runtime);
        nmo_object_id_t *grown = (nmo_object_id_t *)nmo_alloc(
            storage, next_cap * sizeof(*grown), _Alignof(nmo_object_id_t));
        if (grown == NULL) {
            return false;
        }
        if (state->video_texture_count > 0) {
            memcpy(grown, state->video_textures, state->video_texture_count * sizeof(*grown));
        }
        nmo_free(storage, state->video_textures);
        state->video_textures = grown;
        state->video_texture_capacity = next_cap;
    }
    state->video_textures[state->video_texture_count++] = id;
    return true;
}

void tt_toolbox_texture_residency(nmo_engine_t *runtime, int32_t *total, int32_t *resident)
{
    tt_toolbox_state_t *state = active_toolbox_state(runtime);
    if (state == NULL) {
        *total = 0;
        *resident = 0;
        return;
    }
    sync_video_textures(runtime, state);
    nmo_world_query_desc_t of_class = {.class_id = NMO_CID_TEXTURE};
    nmo_world_iter_t it;
    nmo_world_query_begin(nmo_engine_world(runtime), &of_class, &it);
    int32_t count = 0;
    int32_t in_video = 0;
    while (nmo_world_query_next(&it)) {
        count += (int32_t)it.count;
        for (uint32_t i = 0; i < it.count; i++) {
            if (has_video_texture(state, it.ids[i])) {
                in_video++;
            }
        }
    }
    *total = count;
    *resident = in_video;
}

int32_t tt_toolbox_preload_textures_rt(nmo_engine_t *runtime)
{
    tt_toolbox_state_t *state = active_toolbox_state(runtime);
    if (state == NULL) {
        return 0;
    }
    sync_video_textures(runtime, state);
    nmo_world_query_desc_t of_class = {.class_id = NMO_CID_TEXTURE};
    nmo_world_iter_t it;
    nmo_world_query_begin(nmo_engine_world(runtime), &of_class, &it);
    int32_t moved = 0;
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            if (add_video_texture(runtime, state, it.ids[i])) {
                moved++;
            }
        }
    }
    return moved;
}

static void motor_scan(const char **text, const char *format, float *const *out)
{
    const char *s = *text;
    int n = 0;
    for (const char *f = format; *f != '\0'; f++) {
        if (*f == ' ' || *f == '\n') {
            while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') {
                s++;
            }
        } else if (f[0] == '%' && f[1] == 'f') {
            f++;
            while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') {
                s++;
            }
            char *end = NULL;
            double value = strtod(s, &end);
            if (end == s) {
                break;
            }
            *out[n++] = (float)value;
            s = end;
        } else if (*s == *f) {
            s++;
        } else {
            break;
        }
    }
    *text = s;
}

bool tt_toolbox_load_motor_config(nmo_engine_t *runtime, const char *name)
{
    tt_toolbox_state_t *tt = active_toolbox_state(runtime);
    if (tt == NULL || name == NULL) {
        return false;
    }
    size_t size = 0;
    unsigned char *data = nmo_engine_read_file(runtime, name, &size);
    nmo_allocator_t *scratch = nmo_engine_host_allocator(runtime);
    char *text = data != NULL ? (char *)nmo_alloc(scratch, size + 1u, _Alignof(char)) : NULL;
    if (text == NULL) {
        nmo_free(scratch, data);
        return false;
    }
    if (size > 0) {
        memcpy(text, data, size);
    }
    text[size] = '\0';
    nmo_free(scratch, data);
    const char *p = text;
    float *volume[1] = {&tt->motor_volume};
    motor_scan(&p, "Volume:%f\n", volume);
    for (int i = 0; i < 3; i++) {
        tt_motor_band_t *band = &tt->motor_bands[i];
        float *fields[6] = {&band->pitch_max, &band->pitch_min, &band->speed_max,
                            &band->speed_min, &band->fade_in, &band->fade_out};
        motor_scan(&p, "PitchMax:%f PitchMin:%f vMax:%f vMin:%f vFadeIn:%f vFadeOut:%f\n", fields);
    }
    nmo_free(scratch, text);
    return true;
}

void tt_toolbox_set_motor_global_volume(nmo_engine_t *runtime, float gain)
{
    tt_toolbox_state_t *tt = active_toolbox_state(runtime);
    if (tt != NULL) {
        tt->motor_global_volume = gain;
    }
}

bool tt_toolbox_read_motor_config(const nmo_engine_t *runtime, float *out_volume,
                                  float *out_global_volume, tt_motor_band_t out_bands[3])
{
    const tt_toolbox_state_t *tt = active_toolbox_state(runtime);
    if (tt == NULL) {
        return false;
    }
    if (out_volume != NULL) {
        *out_volume = tt->motor_volume;
    }
    if (out_global_volume != NULL) {
        *out_global_volume = tt->motor_global_volume;
    }
    if (out_bands != NULL) {
        memcpy(out_bands, tt->motor_bands, sizeof(tt->motor_bands));
    }
    return true;
}
