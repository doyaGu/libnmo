#include "engine_fixture.h"
#include "fail_once_allocator.h"
#include "../../src/engine/engine_internal.h"
#include "../../src/engine/io/audio/audio_internal.h"
#include "../../src/engine/render/context/context.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"

#include "engine/sdk/nmo_engine_object.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "engine/sdk/nmo_engine_scene.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "engine/nmo_engine_render.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_save.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_light_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_object_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "object/builtin/nmo_synchro_schemas.h"

#define GUID_RESTORE_IC NMO_GUID(0x766e4e44, 0x4fac6d52)
#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)

static void make_other_scene(engine_fixture_t *f, const nmo_object_id_t *ids, size_t count,
                             uint32_t flags, nmo_chunk_t *ic, nmo_object_id_t *out);

static void place(engine_fixture_t *f, nmo_object_id_t id, float x, nmo_object_id_t parent)
{
    nmo_3dentity_state_t *state = fixture_state(f, id);
    ASSERT_NOT_NULL(state);
    memset(state->world_matrix, 0, sizeof(state->world_matrix));
    state->world_matrix[0] = state->world_matrix[5] = state->world_matrix[10] = state->world_matrix[15] = 1;
    state->world_matrix[12] = x;
    state->parent = nmo_ref_from_id(parent);
}

static void save_ic(engine_fixture_t *f, nmo_class_id_t class_id, const void *state,
                     const nmo_type_vtable_t *vtable, nmo_chunk_t **out)
{
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = class_id;
    nmo_serialize_context_t context = nmo_serialize_context_create_nonfile(arena, f->repo, CK_STATESAVE_ALL);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, vtable->serialize(state, chunk, NULL, &context));
    nmo_chunk_close(chunk);
    *out = chunk;
}

static void save_entity_ic(engine_fixture_t *f, nmo_object_id_t id, float x,
                            nmo_object_id_t parent, bool visible, nmo_chunk_t **out)
{
    nmo_3dentity_state_t saved = *(nmo_3dentity_state_t *)fixture_state(f, id);
    saved.world_matrix[12] = x;
    saved.parent = nmo_ref_from_id(parent);
    saved.base.base.base.base.visibility_flags = visible ? NMO_CKOBJECT_VISIBLE : 0;
    save_ic(f, NMO_CID_3DENTITY, &saved, &nmo_3dentity_vtable, out);
}

static void install_scene_with_flags(engine_fixture_t *f, const nmo_object_id_t *ids,
    nmo_chunk_t *const *ics, size_t count, nmo_object_id_t *out_level, uint32_t flags)
{
    nmo_object_id_t level_id = fixture_create(f, NMO_CID_LEVEL, "Level");
    nmo_level_state_t *level = fixture_state(f, level_id);
    ASSERT_NOT_NULL(level);
    nmo_scene_state_t scene;
    memset(&scene, 0, sizeof(scene));
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&scene, NULL, NULL));
    scene.level = nmo_ref_from_id(level_id);
    nmo_scene_object_desc_t *descs = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&scene.object_descs, count, (void **)&descs));
    for (size_t i = 0; i < count; i++) {
        descs[i].ref = nmo_ref_from_id(ids[i]);
        descs[i].flags = flags;
        descs[i].initial_value = ics[i];
        nmo_object_t *object = nmo_object_repository_find_by_id(f->repo, ids[i]);
        if (object != NULL && object->class_id == NMO_CID_CAMERA) scene.starting_camera = descs[i].ref;
    }
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_SCENE;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_serialize_context_t context = nmo_serialize_context_create(arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_scene_serialize(&scene, chunk, NULL, &context));
    nmo_chunk_close(chunk);
    level->level_scene_chunk = chunk;
    nmo_scene_vtable.destroy(&scene, NULL, NULL);
    if (out_level != NULL) *out_level = level_id;
}

static void install_scene(engine_fixture_t *f, const nmo_object_id_t *ids,
    nmo_chunk_t *const *ics, size_t count, nmo_object_id_t *out_level)
{
    install_scene_with_flags(f, ids, ics, count, out_level, CK_SCENEOBJECT_START_ACTIVATE);
}

static int finish_function(nmo_engine_block_t *block)
{
    nmo_engine_block_activate_input(block, 0, false);
    return NMO_ENGINE_BR_OK;
}

static int count_scene_activation(nmo_engine_block_t *block, uint32_t message)
{
    unsigned *counts = nmo_engine_block_user_data(block);
    if (message == NMO_ENGINE_MSG_ACTIVATESCRIPT) counts[0]++;
    if (message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) counts[1]++;
    return NMO_ENGINE_BR_OK;
}

typedef struct lifecycle_entry {
    char mark;
    bool playing, reset;
    float position;
} lifecycle_entry_t;

typedef struct lifecycle_log {
    nmo_object_id_t owner;
    lifecycle_entry_t entries[32];
    size_t count;
} lifecycle_log_t;

typedef struct lifecycle_state {
    lifecycle_log_t *log;
    char mark;
} lifecycle_state_t;

static void record_lifecycle(nmo_engine_t *engine, lifecycle_log_t *log, char mark)
{
    float matrix[16];
    ASSERT_TRUE(log->count < sizeof(log->entries) / sizeof(*log->entries));
    ASSERT_TRUE(nmo_engine_entity_world_matrix(engine, log->owner, matrix));
    log->entries[log->count++] = (lifecycle_entry_t){
        mark, nmo_engine_is_playing(engine), engine->reset_pending, matrix[12],
    };
}

static void record_manager(nmo_engine_t *engine, void *state)
{
    lifecycle_state_t *observer = state;
    record_lifecycle(engine, observer->log, observer->mark);
}

static int record_behavior_lifecycle(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_RESET || message == NMO_ENGINE_MSG_PAUSE || message == NMO_ENGINE_MSG_RESUME) {
        record_lifecycle(b->engine, nmo_engine_block_user_data(b), 's');
    }
    return NMO_ENGINE_BR_OK;
}

static void expect_lifecycle(const lifecycle_log_t *log, const char *marks,
                             const bool *playing, const bool *reset, const float *pos)
{
    ASSERT_EQ(strlen(marks), log->count);
    for (size_t i = 0; i < log->count; i++) {
        ASSERT_EQ(marks[i], log->entries[i].mark);
        ASSERT_EQ(playing[i], log->entries[i].playing);
        ASSERT_EQ(reset[i], log->entries[i].reset);
        ASSERT_FLOAT_EQ(pos[i], log->entries[i].position, 0);
    }
}

static void pause_again(nmo_engine_t *engine, void *state)
{
    unsigned *notifications = state;
    if (++*notifications == 1) {
        ASSERT_TRUE(nmo_engine_is_playing(engine));
        ASSERT_EQ(NMO_OK, nmo_engine_pause(engine));
    }
}

TEST(engine_scene, pause_from_pause_is_idempotent)
{
    static const nmo_engine_manager_desc_t manager = {
        .name = "Pause again", .state_size = sizeof(unsigned), .pause = pause_again,
    };
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit_bare(&f, NULL);
    void *state = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_register_manager(f.engine, &manager, NULL, &state));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_pause(f.engine));
    ASSERT_EQ(1u, *(unsigned *)state);
    ASSERT_FALSE(nmo_engine_is_playing(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_pause(f.engine));
    ASSERT_EQ(2u, *(unsigned *)state);
    fixture_end(&f);
}

typedef struct shutdown_log {
    unsigned later, ended;
    bool ended_in_callback;
} shutdown_log_t;

static void stop_frame(nmo_engine_t *engine, void *state)
{
    (void)state;
    nmo_engine_destroy(engine);
}

static void stop_render(nmo_engine_t *engine, void *state, nmo_engine_render_stage_t stage,
                        const nmo_engine_render_args_t *args)
{
    (void)args;
    if (stage == NMO_ENGINE_RENDER_PREPARE) nmo_engine_destroy(engine);
    else ((shutdown_log_t *)state)->later++;
}

static void record_late_frame(nmo_engine_t *engine, void *state)
{
    (void)engine;
    ((shutdown_log_t *)state)->later++;
}

static void record_shutdown(nmo_engine_t *engine, void *state)
{
    (void)engine;
    ((shutdown_log_t *)state)->ended++;
}

typedef struct direct_call_probe {
    unsigned calls;
    nmo_status_t step, elapsed, capture;
    bool boundary;
} direct_call_probe_t;

static int step_inside_behavior(nmo_engine_block_t *block)
{
    direct_call_probe_t *probe = nmo_engine_block_user_data(block);
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    ++probe->calls;
    probe->step = nmo_engine_step(engine, 16);
    probe->elapsed = nmo_engine_step_elapsed(engine, 16);
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *image = NULL;
    probe->boundary = nmo_engine_at_checkpoint_boundary(engine);
    probe->capture = nmo_engine_checkpoint_capture(engine, 0, &image);
    if (image) nmo_engine_checkpoint_destroy(image);
#endif
    return NMO_ENGINE_BR_OK;
}

TEST(engine_scene, direct_behavior_call_excludes_steps_and_checkpoints)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t leaf = fixture_block(&f, GUID_NOP, "Direct");
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    fixture_commit(&f, NULL);
    direct_call_probe_t probe = {0};
    const nmo_engine_block_desc_t desc = {
        .guid = GUID_NOP, .name = "Direct", .function = step_inside_behavior, .user_data = &probe,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block_ex(f.engine, &desc, NMO_ENGINE_BLOCK_CHECKPOINT_SAFE));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    for (int wait = 0; wait < 2; ++wait) {
        nmo_engine_call_behavior(f.engine, leaf, wait != 0);
        ASSERT_EQ((unsigned)wait + 1, probe.calls);
        ASSERT_EQ(NMO_ERR_INVALID_STATE, probe.step);
        ASSERT_EQ(NMO_ERR_INVALID_STATE, probe.elapsed);
#ifdef NMO_HAS_CHECKPOINTS
        ASSERT_FALSE(probe.boundary);
        ASSERT_EQ(NMO_ERR_INVALID_STATE, probe.capture);
        ASSERT_TRUE(nmo_engine_at_checkpoint_boundary(f.engine));
#endif
        ASSERT_EQ(0u, nmo_engine_frame(f.engine));
        ASSERT_FLOAT_EQ(0, nmo_engine_time(f.engine), 0);
    }
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    fixture_end(&f);
}

static int stop_on_deactivation(nmo_engine_block_t *block, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        shutdown_log_t *log = nmo_engine_block_user_data(block);
        if (++log->later == 1) {
            nmo_engine_destroy(nmo_engine_block_engine(block));
            log->ended_in_callback = log->ended != 0;
        }
    }
    return NMO_ENGINE_BR_OK;
}

TEST(engine_scene, shutdown_stops_script_notifications_before_manager_end)
{
    static const nmo_engine_manager_desc_t observer = {
        .name = "Observer", .state_size = sizeof(shutdown_log_t), .end = record_shutdown,
    };
    for (int object = 0; object < 2; ++object) {
        engine_fixture_t f;
        fixture_begin(&f);
        ASSERT_TRUE(fixture_block(&f, GUID_NOP, "First") != 0);
        ASSERT_TRUE(fixture_block(&f, GUID_NOP, "Second") != 0);
        fixture_commit(&f, NULL);
        void *state = NULL;
        ASSERT_EQ(NMO_OK, nmo_engine_register_manager(f.engine, &observer, NULL, &state));
        shutdown_log_t *log = state;
        const nmo_engine_block_desc_t desc = {
            .guid = GUID_NOP, .name = "Stop", .callback = stop_on_deactivation, .user_data = log,
        };
        ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        nmo_status_t status = object ? nmo_engine_activate_object(f.engine, f.owner_id, false)
                                     : nmo_engine_activate_script(f.engine, f.script_id, false, false);
        ASSERT_EQ(1u, log->later);
        ASSERT_FALSE(log->ended_in_callback);
        ASSERT_EQ(1u, log->ended);
        ASSERT_EQ(NMO_ERR_INVALID_STATE, status);
        fixture_end(&f);
    }
}

TEST(engine_scene, shutdown_stops_remaining_frame_and_render_hooks)
{
    static const nmo_engine_manager_desc_t stop = {
        .name = "Stop", .stage_order = 1, .begin_frame = stop_frame,
        .state_size = sizeof(shutdown_log_t), .render = stop_render, .end = record_shutdown,
    };
    static const nmo_engine_manager_desc_t later = {
        .name = "Later", .stage_order = 2, .state_size = sizeof(shutdown_log_t),
        .begin_frame = record_late_frame, .after_pre_process = record_late_frame,
        .end = record_shutdown,
    };
    for (int render = 0; render <= 1; render++) {
        engine_fixture_t f;
        fixture_begin(&f);
        fixture_commit(&f, NULL);
        void *first = NULL, *second = NULL;
        ASSERT_EQ(NMO_OK, nmo_engine_register_manager(f.engine, &stop, NULL, &first));
        ASSERT_EQ(NMO_OK, nmo_engine_register_manager(f.engine, &later, NULL, &second));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        nmo_engine_frame_t frame;
        nmo_status_t status = render ? nmo_engine_render_frame(f.engine, &frame)
                                     : nmo_engine_step(f.engine, 16);
        ASSERT_EQ(NMO_ERR_INVALID_STATE, status);
        ASSERT_EQ(0u, ((shutdown_log_t *)first)->later);
        ASSERT_EQ(0u, ((shutdown_log_t *)second)->later);
        ASSERT_EQ(1u, ((shutdown_log_t *)first)->ended);
        ASSERT_EQ(1u, ((shutdown_log_t *)second)->ended);
        ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_render_frame(f.engine, &frame));
        fixture_end(&f);
    }
}

static void stop_before_draw(nmo_engine_block_t *block, nmo_object_id_t entity)
{
    (void)entity;
    nmo_engine_destroy(nmo_engine_block_engine(block));
}

static void record_draw(nmo_engine_block_t *block, nmo_object_id_t entity)
{
    (void)entity;
    ++*(unsigned *)nmo_engine_block_user_data(block);
}

TEST(engine_scene, shutdown_in_pre_draw_skips_the_entity_draw)
{
    engine_fixture_t f;
    fixture_begin(&f);
    unsigned draws = 0;
    const nmo_engine_block_desc_t desc = {
        .guid = NMO_GUID(0x302561c4, 0x0d282980), .name = "Draw",
        .function = finish_function, .user_data = &draws,
    };
    nmo_object_id_t hook = fixture_block(&f, desc.guid, desc.name);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_object_set_visible(f.engine, f.owner_id, true);
    nmo_engine_block_t block = {f.engine, eng_map_get(&f.engine->node_map, hook)};
    ASSERT_TRUE(nmo_engine_block_set_entity_pre_draw(&block, f.owner_id, stop_before_draw));
    ASSERT_TRUE(nmo_engine_block_set_entity_draw(&block, f.owner_id, record_draw));
    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_EQ(0u, draws);
    fixture_end(&f);
}

TEST(engine_scene, shutdown_in_pre_launch_preserves_the_current_scene)
{
    static const nmo_engine_manager_desc_t observer = {
        .name = "Stop launch", .pre_launch_scene = stop_frame,
    };
    engine_fixture_t f;
    fixture_begin(&f);
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {NULL, NULL};
    nmo_object_id_t other;
    install_scene(&f, ids, ics, 2, NULL);
    make_other_scene(&f, ids, 2, 0, NULL, &other);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_EQ(NMO_OK, nmo_engine_register_manager(f.engine, &observer, NULL, NULL));
    nmo_object_id_t previous = nmo_engine_current_scene(f.engine);
    ASSERT_TRUE(previous != other);
    nmo_engine_request_scene(f.engine, other, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT,
                             CK_SCENEOBJECTRESET_SCENEDEFAULT);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(previous, nmo_engine_current_scene(f.engine));
    fixture_end(&f);
}

static void count_phase(nmo_engine_t *engine, void *state)
{
    (void)engine;
    ++*(unsigned *)state;
}

static const nmo_engine_manager_desc_t late_counter = {
    .name = "Late counter", .state_size = sizeof(unsigned), .pre_process = count_phase,
};

static void grow_pre_process(nmo_engine_t *engine, void *state)
{
    if (!*(unsigned *)state)
        ASSERT_EQ(NMO_OK, nmo_engine_register_manager(engine, &late_counter, NULL, NULL));
    count_phase(engine, state);
}

TEST(engine_scene, a_failed_schedule_snapshot_reports_the_error)
{
    fail_once_state_t faults = {0};
    nmo_allocator_t allocator = fail_once_allocator(&faults);
    engine_fixture_t f;
    fixture_begin_document_with_allocator(&f, &allocator);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    static const nmo_engine_manager_desc_t begin_counter = {
        .name = "Frame counter", .state_size = sizeof(unsigned), .begin_frame = count_phase,
    };
    void *begun = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_register_manager(f.engine, &begin_counter, NULL, &begun));
    nmo_engine_manager_desc_t managers[65] = {0};
    void *states[65];
    for (size_t i = 0; i < 65; i++) {
        managers[i].name = "Count";
        managers[i].state_size = sizeof(unsigned);
        managers[i].pre_process = i == 0 ? grow_pre_process : count_phase;
        ASSERT_EQ(NMO_OK, nmo_engine_register_manager(f.engine, &managers[i], NULL, &states[i]));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    /* Growing the snapshot in a hook leaves this phase's call list intact. */
    unsigned *late = nmo_engine_manager_state(f.engine, &late_counter);
    ASSERT_NOT_NULL(late);
    ASSERT_EQ(0u, *late);
    nmo_engine_set_key(f.engine, 30, true);
    nmo_engine_add_mouse_wheel(f.engine, 120);
    faults.fail_at = faults.calls + 1;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, nmo_engine_frame(f.engine));
    ASSERT_TRUE(nmo_engine_time(f.engine) == 16.0);
    ASSERT_EQ(1u, *(unsigned *)begun);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(2u, nmo_engine_frame(f.engine));
    ASSERT_TRUE(nmo_engine_time(f.engine) == 32.0);
    ASSERT_EQ(2u, *(unsigned *)begun);
    ASSERT_EQ(1u, *late);
    ASSERT_EQ(1, nmo_engine_key_buffer_count(f.engine));
    float wheel;
    nmo_engine_mouse_relative(f.engine, NULL, NULL, &wheel);
    ASSERT_FLOAT_EQ(120, wheel, 0);
    for (size_t i = 0; i < 65; i++) ASSERT_EQ(2u, *(unsigned *)states[i]);
    fixture_end(&f);
}

TEST(engine_scene, managers_observe_lifecycle_phases_and_per_hook_priorities)
{
    static const eng_manager_desc_t manager_a = {
        .name = "Lifecycle A", .state_size = sizeof(lifecycle_state_t),
        .reset = record_manager, .post_reset = record_manager,
        .pause = record_manager, .play = record_manager,
        .lifecycle_priority = {10, -10, 10, -10},
    };
    static const eng_manager_desc_t manager_b = {
        .name = "Lifecycle B", .state_size = sizeof(lifecycle_state_t),
        .reset = record_manager, .post_reset = record_manager,
        .pause = record_manager, .play = record_manager,
        .lifecycle_priority = {-10, 10, -10, 10},
    };
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_guid_t guid = NMO_GUID(0x302561c4, 0x0d282980);
    nmo_object_id_t child = fixture_block(&f, guid, "Lifecycle");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, child, 0), 0);
    place(&f, f.owner_id, 7, 0);
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[2] = {NULL, NULL};
    save_entity_ic(&f, f.owner_id, 3, 0, true, &ics[0]);
    install_scene_with_flags(&f, ids, ics, 2, NULL,
                             CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET);
    lifecycle_log_t log = {.owner = f.owner_id};
    fixture_commit(&f, NULL);
    nmo_engine_block_desc_t block = {guid, "Lifecycle", finish_function, record_behavior_lifecycle, &log};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &block));
    void *a = NULL, *b = NULL;
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &manager_a, &a));
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &manager_b, &b));
    *(lifecycle_state_t *)a = (lifecycle_state_t){&log, 'A'};
    *(lifecycle_state_t *)b = (lifecycle_state_t){&log, 'B'};

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    expect_lifecycle(&log, "ABsBABsA", (bool[]){0,0,0,0,0,1,1,1},
                     (bool[]){1,1,1,1,1,1,1,1}, (float[]){7,7,7,3,3,3,3,3});

    log.count = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_pause(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_pause(f.engine));
    ASSERT_FALSE(nmo_engine_is_playing(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    expect_lifecycle(&log, "AsBBsA", (bool[]){1,1,1,1,1,1},
                     (bool[]){0,0,0,0,0,0}, (float[]){3,3,3,3,3,3});

    float matrix[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, f.owner_id, matrix));
    matrix[12] = 9;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, matrix, true));
    log.count = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_reset(f.engine));
    ASSERT_FALSE(nmo_engine_is_playing(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    expect_lifecycle(&log, "ABsBABsA", (bool[]){1,1,0,0,0,1,1,1},
                     (bool[]){0,0,1,1,1,1,1,1}, (float[]){9,9,9,3,3,3,3,3});
    fixture_end(&f);
}

typedef struct physics_lifecycle_log {
    unsigned created, destroyed, resets, simulated, opened, closed;
    float seconds;
    nmo_engine_t *engine;
    bool reset_from_simulate, reset_from_constraint;
    unsigned constraints, constraints_destroyed, closed_before_return;
    int32_t bodies_before_return;
    nmo_status_t reset_result, play_result;
} physics_lifecycle_log_t;

static nmo_status_t record_physics_body(void *user, const nmo_engine_physics_object_t *desc, void **out)
{
    (void)desc;
    physics_lifecycle_log_t *log = user;
    log->created++;
    *out = log;
    return NMO_OK;
}

static void release_physics_body(void *user, void *handle)
{
    physics_lifecycle_log_t *log = user;
    ASSERT_TRUE(handle == log);
    log->destroyed++;
}

static void reset_physics_provider(void *user)
{
    ((physics_lifecycle_log_t *)user)->resets++;
}

static void open_physics_world(void *user)
{
    ((physics_lifecycle_log_t *)user)->opened++;
}

static void close_physics_world(void *user)
{
    ((physics_lifecycle_log_t *)user)->closed++;
}

static void reset_during_physics_callback(physics_lifecycle_log_t *log, bool replay)
{
    log->reset_result = nmo_engine_reset(log->engine);
    if (replay) log->play_result = nmo_engine_play(log->engine);
    log->closed_before_return = log->closed;
    log->bodies_before_return = nmo_engine_physics_object_count(log->engine);
}

static nmo_status_t record_physics_constraint(void *user, const nmo_engine_physics_constraint_t *desc,
                                              void *first, void *second, void **out)
{
    (void)desc;
    (void)second;
    physics_lifecycle_log_t *log = user;
    if (first != log) return NMO_ERR_INVALID_ARGUMENT;
    log->constraints++;
    if (log->reset_from_constraint) {
        log->reset_from_constraint = false;
        reset_during_physics_callback(log, true);
    }
    *out = log;
    return NMO_OK;
}

static void release_physics_constraint(void *user, void *handle)
{
    physics_lifecycle_log_t *log = user;
    ASSERT_TRUE(handle == log);
    log->constraints_destroyed++;
}

static void simulate_physics_world(void *user, nmo_engine_t *engine, float seconds)
{
    (void)engine;
    physics_lifecycle_log_t *log = user;
    log->simulated++;
    log->seconds = seconds;
    if (log->reset_from_simulate) {
        log->reset_from_simulate = false;
        reset_during_physics_callback(log, false);
    }
}

static void check_context_physics_lifecycle(bool paired_hooks)
{
    engine_fixture_t f;
    fixture_begin(&f);
    place(&f, f.owner_id, 2, 0);
    nmo_object_id_t body = fixture_block(&f, NMO_GUID(0x7522370e, 0x37ec15ec), "Physicalize");
    ASSERT_TRUE(body != 0);
    fixture_input_int(&f, fixture_target(&f, body), (int32_t)f.owner_id);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, body, 0), 0);
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {NULL, NULL};
    install_scene_with_flags(&f, ids, ics, 2, NULL, CK_SCENEOBJECT_START_ACTIVATE);
    fixture_commit(&f, NULL);
    physics_lifecycle_log_t log = {0};
    const nmo_engine_physics_provider_t provider = {
        .user_data = &log, .create_object = record_physics_body, .destroy_object = release_physics_body,
        .reset = reset_physics_provider, .simulate = simulate_physics_world,
    };
    const nmo_engine_physics_world_lifecycle_t hooks = {close_physics_world, open_physics_world};
    if (paired_hooks) nmo_engine_set_physics_provider_with_lifecycle(f.engine, &provider, &hooks);
    else nmo_engine_set_physics_provider(f.engine, &provider);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_EQ(paired_hooks ? 1u : 0u, log.opened);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, log.created);
    ASSERT_EQ(2u, log.simulated);
    ASSERT_FLOAT_EQ(0.00875f, log.seconds, 0.00001f);

    ASSERT_EQ(NMO_OK, nmo_engine_pause(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, f.owner_id, NULL));
    ASSERT_EQ(0u, log.resets);
    ASSERT_EQ(2u, log.simulated);
    ASSERT_EQ(paired_hooks ? 1u : 0u, log.opened);
    ASSERT_EQ(0u, log.closed);

    ASSERT_EQ(NMO_OK, nmo_engine_reset(f.engine));
    ASSERT_FALSE(nmo_engine_is_playing(f.engine));
    ASSERT_EQ(1u, log.destroyed);
    ASSERT_EQ(0, nmo_engine_physics_object_count(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_reset(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(0u, log.resets);
    ASSERT_EQ(2u, log.simulated);
    ASSERT_EQ(paired_hooks ? 1u : 0u, log.closed);
    ASSERT_EQ(paired_hooks ? 1u : 0u, log.opened);

    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    ASSERT_EQ(paired_hooks ? 0u : 1u, log.resets);
    ASSERT_EQ(paired_hooks ? 2u : 0u, log.opened);
    ASSERT_EQ(0, nmo_engine_physics_object_count(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2u, log.created);
    ASSERT_EQ(3u, log.simulated);
    ASSERT_FLOAT_EQ(0.0115625f, log.seconds, 0.00001f);
    fixture_end(&f);
}

TEST(engine_scene, context_reset_retires_the_physics_world_until_play)
{
    check_context_physics_lifecycle(true);
    check_context_physics_lifecycle(false);
}

static void check_physics_callback_reset(bool from_constraint)
{
    engine_fixture_t f;
    fixture_begin(&f);
    place(&f, f.owner_id, 2, 0);
    nmo_object_id_t body = fixture_block(&f, NMO_GUID(0x7522370e, 0x37ec15ec), "Physicalize");
    ASSERT_TRUE(body != 0);
    fixture_input_int(&f, fixture_target(&f, body), (int32_t)f.owner_id);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, body, 0), from_constraint ? 1 : 0);
    if (from_constraint) {
        nmo_object_id_t force = fixture_block(&f, NMO_GUID(0x56e20c57, 0x0b926068), "Pending force");
        ASSERT_TRUE(force != 0);
        fixture_input_int(&f, fixture_target(&f, force), (int32_t)f.owner_id);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, force, 0), 0);
    }
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {NULL, NULL};
    install_scene_with_flags(&f, ids, ics, 2, NULL, CK_SCENEOBJECT_START_ACTIVATE);
    fixture_commit(&f, NULL);
    physics_lifecycle_log_t log = {
        .engine = f.engine, .reset_from_constraint = from_constraint, .reset_from_simulate = !from_constraint,
        .reset_result = NMO_ERR_INVALID_STATE, .play_result = NMO_ERR_INVALID_STATE,
    };
    const nmo_engine_physics_provider_t provider = {
        .user_data = &log, .create_object = record_physics_body, .destroy_object = release_physics_body,
        .create_constraint = record_physics_constraint, .destroy_constraint = release_physics_constraint,
        .simulate = simulate_physics_world,
    };
    const nmo_engine_physics_world_lifecycle_t hooks = {close_physics_world, open_physics_world};
    nmo_engine_set_physics_provider_with_lifecycle(f.engine, &provider, &hooks);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    if (from_constraint) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, log.reset_result);
    ASSERT_EQ(0u, log.closed_before_return);
    ASSERT_EQ(1, log.bodies_before_return);
    ASSERT_EQ(1u, log.simulated);
    ASSERT_EQ(1u, log.closed);
    ASSERT_EQ(1u, log.destroyed);
    ASSERT_EQ(0, nmo_engine_physics_object_count(f.engine));
    ASSERT_EQ(0, nmo_engine_physics_constraint_count(f.engine));
    if (from_constraint) {
        ASSERT_EQ(NMO_OK, log.play_result);
        ASSERT_TRUE(nmo_engine_is_playing(f.engine));
        ASSERT_EQ(1u, log.constraints_destroyed);
    } else {
        ASSERT_FALSE(nmo_engine_is_playing(f.engine));
        ASSERT_EQ(1u, log.opened);
        ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    }
    ASSERT_EQ(2u, log.opened);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    if (from_constraint) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2u, log.created);
    ASSERT_EQ(from_constraint ? 2u : 0u, log.constraints);
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, f.owner_id, NULL));
    fixture_end(&f);
}

TEST(engine_scene, reset_from_physics_simulation_waits_for_the_provider)
{
    check_physics_callback_reset(false);
}

TEST(engine_scene, reset_and_play_from_a_waiting_constraint_reopens_after_the_callback)
{
    check_physics_callback_reset(true);
}

typedef struct level_less_reset_log {
    unsigned manager_resets;
    unsigned behavior_resets;
} level_less_reset_log_t;

static void record_level_less_manager_reset(nmo_engine_t *engine, void *state)
{
    (void)engine;
    ((level_less_reset_log_t *)state)->manager_resets++;
}

static int record_level_less_behavior_reset(nmo_engine_block_t *block, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_RESET) {
        ((level_less_reset_log_t *)nmo_engine_block_user_data(block))->behavior_resets++;
    }
    return NMO_ENGINE_BR_OK;
}

TEST(engine_scene, reset_without_a_level_runs_managers_before_reporting_the_missing_level)
{
    static const eng_manager_desc_t manager = {
        .name = "Level-less reset observer", .state_size = sizeof(level_less_reset_log_t),
        .reset = record_level_less_manager_reset,
    };
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t block = fixture_block(&f, NMO_GUID(0x302561c4, 0x0d282980), "Reset observer");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 0);
    fixture_commit_bare(&f, NULL);
    level_less_reset_log_t behavior = {0};
    void *manager_state = NULL;
    const nmo_engine_block_desc_t desc = {
        .guid = NMO_GUID(0x302561c4, 0x0d282980), .name = "Reset observer",
        .function = finish_function, .callback = record_level_less_behavior_reset,
        .user_data = &behavior};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &manager, &manager_state));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    level_less_reset_log_t *manager_log = manager_state;
    manager_log->manager_resets = 0;
    behavior.behavior_resets = 0;

    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED, nmo_engine_reset(f.engine));
    ASSERT_EQ(1u, manager_log->manager_resets);
    ASSERT_EQ(0u, behavior.behavior_resets);
    ASSERT_FALSE(nmo_engine_is_playing(f.engine));
    ASSERT_TRUE(f.engine->reset_pending);
    fixture_end(&f);
}

static size_t render_callbacks(const nmo_engine_t *engine, nmo_object_id_t entity)
{
    const eng_render_t *render = eng_render_state(engine);
    size_t count = 0;
    for (size_t i = 0; render != NULL && i < render->entity_callbacks.count; i++) {
        if (NMO_ARRAY_DATA(eng_entity_callback_t, &render->entity_callbacks)[i].entity == entity) count++;
    }
    return count;
}

TEST(engine_scene, lod_callbacks_follow_play_pause_and_post_reset_without_a_step)
{
    engine_fixture_t f;
    fixture_begin(&f);
    /* Callback attachment looks up the attribute by name and does not read its value. */
    nmo_manager_entry_create_options_t options = {
        .enabled = true, .attribute_type_guid = CKPGUID_INT,
        .category = "LOD (Level Of Detail)", .has_compatible_class_id = true,
        .compatible_class_id = NMO_CID_3DENTITY, .has_flags = true,
    };
    uint32_t attribute = 0;
    ASSERT_EQ(NMO_OK, nmo_object_edit_ensure_attribute_manager_entry(
        nmo_script_edit_document_edit(f.tx), "LOD Object", &options, &attribute));
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {NULL, NULL};
    install_scene(&f, ids, ics, 2, NULL);
    fixture_commit(&f, NULL);
    ASSERT_TRUE(nmo_engine_object_set_attribute(f.engine, f.owner_id, (int32_t)attribute));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(2u, render_callbacks(f.engine, f.owner_id));
    ASSERT_EQ(NMO_OK, nmo_engine_pause(f.engine));
    ASSERT_EQ(0u, render_callbacks(f.engine, f.owner_id));
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    ASSERT_EQ(2u, render_callbacks(f.engine, f.owner_id));
    ASSERT_EQ(NMO_OK, nmo_engine_reset(f.engine));
    ASSERT_EQ(0u, render_callbacks(f.engine, f.owner_id));
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    ASSERT_EQ(2u, render_callbacks(f.engine, f.owner_id));
    fixture_end(&f);
}

TEST(engine_scene, sound_manager_pauses_resumes_and_resets_voices)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t sound_id = fixture_create(&f, NMO_CID_WAVESOUND, "Wave");
    nmo_object_id_t player = fixture_block(&f, NMO_GUID(0x5bde0e45, 0x2e2107d5), "Player");
    ASSERT_TRUE(sound_id && player);
    fixture_input_int(&f, fixture_target(&f, player), (int32_t)sound_id);
    fixture_input_int(&f, BLOCK_PIN(&f, player, 2), 1); /* Loop */
    fixture_link(&f, f.script_in, BLOCK_IN(&f, player, 0), 0);
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id, sound_id};
    nmo_chunk_t *ics[] = {NULL, NULL, NULL};
    install_scene(&f, ids, ics, 3, NULL);
    nmo_object_id_t other_scene = 0;
    make_other_scene(&f, ids, 2, 0, NULL, &other_scene);
    fixture_commit(&f, NULL);
    eng_sound_t *sound = eng_sound(f.engine, sound_id);
    ASSERT_NOT_NULL(sound);
    sound->length = 1000;
    eng_sound_set_file(f.engine, sound, "wave.wav");
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_TRUE(nmo_engine_sound_is_playing(f.engine, sound_id));
    eng_sound_play_instance(f.engine, sound, 0, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    size_t count = 0;
    const nmo_engine_voice_t *voices = nmo_engine_voices(f.engine, &count);
    ASSERT_EQ(2u, count);
    float position = voices[0].position, instance_position = voices[1].position;

    ASSERT_EQ(NMO_OK, nmo_engine_pause(f.engine));
    ASSERT_FALSE(nmo_engine_sound_is_playing(f.engine, sound_id));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 100));
    voices = nmo_engine_voices(f.engine, &count);
    ASSERT_EQ(2u, count);
    ASSERT_TRUE(voices[0].paused && voices[1].paused);
    ASSERT_FLOAT_EQ(position, voices[0].position, 0);
    ASSERT_FLOAT_EQ(instance_position, voices[1].position, 0);
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    ASSERT_TRUE(nmo_engine_sound_is_playing(f.engine, sound_id));
    voices = nmo_engine_voices(f.engine, &count);
    ASSERT_EQ(2u, count);
    ASSERT_FALSE(voices[0].paused || voices[1].paused);
    eng_request_scene(f.engine, other_scene, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT,
                      CK_SCENEOBJECTRESET_DONOTHING);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    voices = nmo_engine_voices(f.engine, &count);
    ASSERT_EQ(1u, count);
    ASSERT_TRUE(voices[0].paused);
    eng_request_scene(f.engine, 0, CK_SCENEOBJECTACTIVITY_DONOTHING, CK_SCENEOBJECTRESET_DONOTHING);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_FALSE(nmo_engine_sound_is_playing(f.engine, sound_id));
    ASSERT_EQ(NMO_OK, nmo_engine_reset(f.engine));
    ASSERT_FALSE(nmo_engine_sound_is_playing(f.engine, sound_id));
    nmo_engine_voices(f.engine, &count);
    ASSERT_EQ(0u, count);
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    ASSERT_FALSE(nmo_engine_sound_is_playing(f.engine, sound_id));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_TRUE(nmo_engine_sound_is_playing(f.engine, sound_id));
    nmo_engine_destroy_object(f.engine, sound_id);
    nmo_engine_voices(f.engine, &count);
    ASSERT_EQ(0u, count);
    fixture_end(&f);
}

TEST(engine_scene, input_lifecycle_discards_old_events_and_restores_reset_cursor)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {NULL, NULL};
    install_scene(&f, ids, ics, 2, NULL);
    fixture_commit(&f, NULL);
    const uint32_t key = 30;
    nmo_engine_set_key(f.engine, key, true);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1, nmo_engine_key_buffer_count(f.engine));
    ASSERT_TRUE(nmo_engine_is_key_down(f.engine, key));
    nmo_engine_set_cursor_hidden(f.engine, true);
    ASSERT_EQ(NMO_OK, nmo_engine_pause(f.engine));
    nmo_engine_set_key(f.engine, key + 1, true);
    nmo_engine_set_mouse_button(f.engine, 0, true);
    nmo_engine_add_mouse_wheel(f.engine, 120);
    ASSERT_FALSE(nmo_engine_cursor_is_visible(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    ASSERT_FALSE(nmo_engine_cursor_is_visible(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(0, nmo_engine_key_buffer_count(f.engine));
    ASSERT_FALSE(nmo_engine_is_key_down(f.engine, key));
    ASSERT_FALSE(nmo_engine_is_key_down(f.engine, key + 1));
    ASSERT_FALSE(nmo_engine_is_mouse_button_down(f.engine, 0));
    float wheel = -1;
    nmo_engine_mouse_relative(f.engine, NULL, NULL, &wheel);
    ASSERT_FLOAT_EQ(0, wheel, 0);
    nmo_engine_set_key(f.engine, key, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1, nmo_engine_key_buffer_count(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_reset(f.engine));
    ASSERT_TRUE(nmo_engine_cursor_is_visible(f.engine));
    ASSERT_EQ(0, nmo_engine_key_buffer_count(f.engine));
    ASSERT_FALSE(nmo_engine_is_key_down(f.engine, key));
    fixture_end(&f);
}

typedef struct manager_registration_log {
    char events[24];
    size_t count;
    nmo_object_id_t owner, secondary;
} manager_registration_log_t;

static manager_registration_log_t registration_log;

static void manager_registration_event(char event)
{
    ASSERT_TRUE(registration_log.count + 1 < sizeof(registration_log.events));
    registration_log.events[registration_log.count++] = event;
}

static void manager_init(nmo_engine_t *engine, void *state)
{
    ASSERT_EQ(0, *(int *)state);
    ASSERT_TRUE(nmo_world_has(engine->world, registration_log.owner));
    *(int *)state = 3;
    manager_registration_event('I');
}

static void manager_init_late(nmo_engine_t *engine, void *state)
{
    (void)state;
    ASSERT_TRUE(nmo_engine_is_playing(engine));
    manager_registration_event('J');
}

static void manager_post_reset(nmo_engine_t *engine, void *state)
{
    (void)engine;
    (void)state;
    manager_registration_event('R');
}

static void manager_pre_launch(nmo_engine_t *engine, void *state)
{
    (void)state;
    ASSERT_EQ(engine->scene_transition.previous, eng_current_scene_id(engine));
    manager_registration_event(engine->scene_transition.next == registration_log.secondary ? 'p' : 'P');
}

static void manager_post_launch(nmo_engine_t *engine, void *state)
{
    (void)state;
    ASSERT_EQ(engine->scene_transition.next, eng_current_scene_id(engine));
    manager_registration_event(engine->scene_transition.next == registration_log.secondary ? 'q' : 'Q');
}

static void manager_end(nmo_engine_t *engine, void *state)
{
    ASSERT_EQ(3, *(int *)state);
    ASSERT_NULL(nmo_engine_object_name(engine, registration_log.owner));
    manager_registration_event('a');
}

static void manager_end_late(nmo_engine_t *engine, void *state)
{
    (void)engine;
    (void)state;
    manager_registration_event('b');
}

static void manager_destroy(nmo_engine_t *engine, void *state)
{
    (void)engine;
    ASSERT_EQ(3, *(int *)state);
    manager_registration_event('d');
}

static void record_tied_manager(nmo_engine_t *engine, void *state)
{
    (void)engine;
    manager_registration_event(*(char *)state);
}

static void init_manager_a(nmo_engine_t *engine, void *state)
{
    *(char *)state = 'A';
    record_tied_manager(engine, state);
}

static void init_manager_b(nmo_engine_t *engine, void *state)
{
    *(char *)state = 'B';
    record_tied_manager(engine, state);
}

static void lowercase_manager(nmo_engine_t *engine, void *state)
{
    (void)engine;
    manager_registration_event((char)(*(char *)state - 'A' + 'a'));
}

TEST(engine_scene, duplicate_managers_stay_inactive_until_replaced_and_join_ordered_frames)
{
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit(&f, NULL);
    registration_log = (manager_registration_log_t){0};
    eng_manager_desc_t a = {.name = "A", .guid = NMO_GUID(0x9a71, 1), .state_size = 1,
                            .init = init_manager_a, .end = lowercase_manager,
                            .pre_process = record_tied_manager, .post_process = lowercase_manager};
    eng_manager_desc_t b = a;
    b.name = "B";
    b.init = init_manager_b;
    eng_manager_desc_t c = {.name = "C", .guid = NMO_GUID(0x9a72, 1), .state_size = 1,
                            .pre_process = record_tied_manager, .post_process = lowercase_manager,
                            .lifecycle_priority = {[ENG_MANAGER_PRE_PROCESS] = 1, [ENG_MANAGER_POST_PROCESS] = -1}};
    char *c_state = NULL;
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &a, NULL));
    ASSERT_EQ(NMO_ERR_ALREADY_EXISTS, eng_add_manager(f.engine, &b, NULL));
    void *state = eng_manager_state(f.engine, &b);
    ASSERT_NOT_NULL(state);
    void *output = NULL;
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &c, &output));
    c_state = output;
    *c_state = 'C';
    ASSERT_STR_EQ("A", registration_log.events);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_STR_EQ("ACAac", registration_log.events);
    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, &b, true));
    ASSERT_TRUE(state == eng_manager_state(f.engine, &b));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_STR_EQ("ACAacaBCBbc", registration_log.events);
    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, &b, false));
    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, &b, false));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, &a, true));
    fixture_end(&f);
    ASSERT_STR_EQ("ACAacaBCBbcbCcAaBb", registration_log.events);
}

TEST(engine_scene, equal_manager_priorities_follow_native_buckets_and_rehash)
{
    static const eng_manager_desc_t padding = {.name = "Input", .guid = NMO_GUID_INIT(0xf787c904, 0)};
    static const eng_manager_desc_t observers[] = {
        {.name = "A", .guid = NMO_GUID_INIT(0x100, 3), .state_size = 1, .pause = record_tied_manager},
        {.name = "B", .guid = NMO_GUID_INIT(0x200, 1), .state_size = 1, .pause = record_tied_manager},
        {.name = "C", .guid = NMO_GUID_INIT(0x103, 2), .state_size = 1, .pause = record_tied_manager},
    };
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit_bare(&f, NULL);
    if (f.engine->native_manager_count == 9) ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &padding, NULL));
    ASSERT_EQ(10u, f.engine->native_manager_count);
    registration_log = (manager_registration_log_t){0};
    for (int i = 0; i < 2; i++) {
        void *state = NULL;
        ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &observers[i], &state));
        *(char *)state = (char)('A' + i);
    }
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(16u, f.engine->manager_bucket_count);
    ASSERT_EQ(NMO_OK, nmo_engine_pause(f.engine));
    ASSERT_EQ(0, strcmp(registration_log.events, "BA"));
    void *last = NULL;
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &observers[2], &last));
    *(char *)last = 'C';
    ASSERT_EQ(32u, f.engine->manager_bucket_count);
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_pause(f.engine));
    ASSERT_EQ(0, strcmp(registration_log.events, "BAABC"));
    fixture_end(&f);
}

TEST(engine_scene, large_lifecycle_dispatch_keeps_bucket_order_without_allocating)
{
    engine_fixture_t f;
    fail_once_state_t faults = {0};
    nmo_allocator_t allocator = fail_once_allocator(&faults);
    fixture_begin_document_with_allocator(&f, &allocator);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    nmo_engine_manager_desc_t managers[65] = {0};
    for (unsigned i = 0; i < 65; ++i) {
        managers[i].name = "Padding";
        if (i < 2) {
            managers[i].guid = NMO_GUID((i + 1) * 0x100, 1);
            managers[i].state_size = 1;
            managers[i].pause = record_tied_manager;
            managers[i].end = record_tied_manager;
        }
        void *state = NULL;
        ASSERT_EQ(NMO_OK, nmo_engine_register_manager(f.engine, &managers[i], NULL, &state));
        if (i < 2) *(char *)state = (char)('A' + i);
    }
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    registration_log = (manager_registration_log_t){0};
    ASSERT_EQ(NMO_OK, nmo_engine_pause(f.engine));
    ASSERT_STR_EQ("BA", registration_log.events);
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    faults.fail_at = faults.calls + 1;
    ASSERT_EQ(NMO_OK, nmo_engine_pause(f.engine));
    ASSERT_STR_EQ("BABA", registration_log.events);
    ASSERT_FALSE(nmo_engine_is_playing(f.engine));
    ASSERT_EQ(faults.fail_at - 1, faults.calls);
    fixture_end(&f);
    ASSERT_STR_EQ("BABABA", registration_log.events);
}

static void register_during_pause(nmo_engine_t *engine, void *state)
{
    static const nmo_engine_manager_desc_t added = {
        .name = "C", .guid = NMO_GUID_INIT(0x103, 2), .state_size = 1, .pause = record_tied_manager,
    };
    record_tied_manager(engine, state);
    void *next = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_register_manager(engine, &added, NULL, &next));
    *(char *)next = 'C';
}

static void pause_during_play(nmo_engine_t *engine, void *state)
{
    lowercase_manager(engine, state);
    ASSERT_EQ(NMO_OK, nmo_engine_pause(engine));
}

TEST(engine_scene, rehash_during_nested_pause_only_changes_the_next_notification)
{
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit_bare(&f, NULL);
    static const nmo_engine_manager_desc_t managers[] = {
        {.name = "A", .guid = NMO_GUID_INIT(0x100, 3), .state_size = 1,
         .play = lowercase_manager, .pause = record_tied_manager},
        {.name = "B", .guid = NMO_GUID_INIT(0x200, 1), .state_size = 1,
         .play = pause_during_play, .pause = register_during_pause},
    };
    static const nmo_engine_manager_desc_t padding = {.name = "Input", .guid = NMO_GUID_INIT(0xf787c904, 0)};
    if (f.engine->native_manager_count == 9)
        ASSERT_EQ(NMO_OK, nmo_engine_register_manager(f.engine, &padding, NULL, NULL));
    for (int i = 0; i < 2; ++i) {
        void *state = NULL;
        ASSERT_EQ(NMO_OK, nmo_engine_register_manager(f.engine, &managers[i], NULL, &state));
        *(char *)state = (char)('A' + i);
    }
    registration_log = (manager_registration_log_t){0};
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    /* Lowercase is Play. Register C during the nested Pause (uppercase).
       Both active notifications finish in BA order, then both see the rehash. */
    ASSERT_STR_EQ("bBAa", registration_log.events);
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    ASSERT_STR_EQ("bBAaabABC", registration_log.events);
    fixture_end(&f);
}

TEST(engine_scene, managers_initialize_and_end_around_scene_launch_phases)
{
    static const eng_manager_desc_t observer = {
        .name = "Observer", .state_size = sizeof(int), .init = manager_init,
        .post_reset = manager_post_reset, .pre_launch_scene = manager_pre_launch,
        .post_launch_scene = manager_post_launch, .end = manager_end, .destroy = manager_destroy,
    };
    static const eng_manager_desc_t late = {
        .name = "Late observer", .init = manager_init_late, .end = manager_end_late,
        .lifecycle_priority = {[ENG_MANAGER_END] = 10},
    };
    engine_fixture_t f;
    fixture_begin(&f);
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {NULL, NULL};
    install_scene(&f, ids, ics, 2, NULL);
    registration_log = (manager_registration_log_t){.owner = f.owner_id};
    make_other_scene(&f, ids, 2, 0, NULL, &registration_log.secondary);
    fixture_commit(&f, NULL);
    void *state = NULL, *again = NULL;
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &observer, &state));
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &observer, &again));
    ASSERT_TRUE(state == again);
    ASSERT_EQ(1u, registration_log.count);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &late, NULL));
    eng_request_scene(f.engine, registration_log.secondary, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT,
                      CK_SCENEOBJECTRESET_SCENEDEFAULT);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(NMO_OK, nmo_engine_reset(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    fixture_end(&f);
    ASSERT_EQ(13u, registration_log.count);
    ASSERT_EQ(0, strcmp(registration_log.events, "IRPQJpqRpqbad"));
}

TEST(engine_scene, relaunch_without_reset_discards_a_pending_script_deactivation)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t child = fixture_block(&f, NMO_GUID(0x302561c4, 0x0d282980), "Child");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, child, 0), 0);
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {NULL, NULL};
    install_scene(&f, ids, ics, 2, NULL);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, false, false));
    ASSERT_TRUE(nmo_engine_behavior_flags(f.engine, f.script_id) & CKBEHAVIOR_DEACTIVATENEXTFRAME);
    eng_launch_level_scene(f.engine, CK_SCENEOBJECTACTIVITY_ACTIVATE, CK_SCENEOBJECTRESET_DONOTHING);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, runs(&f, child));
    fixture_end(&f);
}

TEST(engine_scene, only_graph_completion_clears_scene_activity_without_callbacks)
{
    const nmo_guid_t guid = NMO_GUID(0x302561c4, 0x0d282980);
    for (int function_mode = 0; function_mode < 2; function_mode++) {
        engine_fixture_t f;
        fixture_begin(&f);
        const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
        nmo_chunk_t *ics[] = {NULL, NULL};
        install_scene(&f, ids, ics, 2, NULL);
        nmo_object_id_t observer = f.script_id;
        if (function_mode) {
            nmo_behavior_state_t *script = fixture_state(&f, f.script_id);
            script->flags |= CKBEHAVIOR_BUILDINGBLOCK | CKBEHAVIOR_USEFUNCTION;
            script->block_guid = guid;
        } else {
            observer = fixture_block(&f, guid, "Observer");
            fixture_link(&f, f.script_in, BLOCK_IN(&f, observer, 0), 0);
        }
        fixture_commit_bare(&f, NULL);
        unsigned counts[2] = {0};
        const nmo_engine_block_desc_t desc = {
            .guid = guid, .name = "Observer", .function = finish_function,
            .callback = count_scene_activation, .user_data = counts,
        };
        ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
        ASSERT_TRUE(nmo_engine_parent_script_is_active(f.engine, observer));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, f.script_id));
        ASSERT_EQ(function_mode != 0,
                  nmo_engine_parent_script_is_active(f.engine, observer));
        ASSERT_EQ(0u, counts[0]);
        ASSERT_EQ(0u, counts[1]);
        ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
        ASSERT_EQ(function_mode ? 0u : 1u, counts[0]);
        ASSERT_EQ(0u, counts[1]);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        ASSERT_EQ(2u, runs(&f, observer));
        ASSERT_EQ(0u, counts[1]);
        fixture_end(&f);
    }
}

TEST(engine_scene, running_child_keeps_script_scene_activity_until_completion)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {NULL, NULL};
    install_scene(&f, ids, ics, 2, NULL);
    nmo_object_id_t wait = fixture_block(&f, NMO_GUID(0x15d472a5, 0x3bea409f), "Wait");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, wait, 0), 0);
    float duration = 32;
    fixture_input_value(&f, BLOCK_PIN(&f, wait, 0), &duration, sizeof(duration));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_TRUE(nmo_engine_parent_script_is_active(f.engine, wait));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_FALSE(nmo_engine_parent_script_is_active(f.engine, wait));
    fixture_end(&f);
}

TEST(engine_scene, activation_ignores_nonmembers_until_they_join)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t member = fixture_create(&f, NMO_CID_3DENTITY, "Member");
    nmo_object_id_t observer = fixture_block(&f, NMO_GUID(0x302561c4, 0x0d282980), "Observer");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, observer, 0), 0);
    const nmo_object_id_t ids[] = {member};
    nmo_chunk_t *ics[] = {NULL};
    install_scene(&f, ids, ics, 1, NULL);
    fixture_commit_bare(&f, NULL);
    unsigned counts[2] = {0};
    const nmo_engine_block_desc_t desc = {
        .guid = NMO_GUID(0x302561c4, 0x0d282980), .name = "Observer", .function = finish_function,
        .callback = count_scene_activation, .user_data = counts,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    int32_t script = eng_map_get(&f.engine->node_map, f.script_id);
    const eng_object_t *owner = eng_beobject_find(f.engine, f.owner_id);
    ASSERT_NOT_NULL(owner);
    uint32_t flags = NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[script].flags;
    for (int active = 0; active < 2; active++) {
        ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, active != 0, true));
        ASSERT_EQ(NMO_OK, nmo_engine_activate_object(f.engine, f.owner_id, active != 0));
        ASSERT_EQ(flags, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[script].flags);
        ASSERT_FALSE(nmo_engine_parent_script_is_active(f.engine, observer));
        ASSERT_FALSE(nmo_engine_object_is_active(f.engine, f.owner_id));
        ASSERT_FALSE(owner->next_frame_asked);
        ASSERT_EQ(0u, counts[0] + counts[1]);
    }
    eng_add_to_level_scene(f.engine, f.owner_id);
    eng_add_to_level_scene(f.engine, f.script_id);
    ASSERT_EQ(NMO_OK, nmo_engine_activate_object(f.engine, f.owner_id, true));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_TRUE(nmo_engine_object_is_active(f.engine, f.owner_id));
    ASSERT_EQ(2u, counts[0]); /* owner transition, then script transition */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, runs(&f, observer));
    fixture_end(&f);
}

TEST(engine_scene, current_scene_activity_uses_descriptors_for_scriptless_objects)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t array = fixture_create(&f, NMO_CID_DATAARRAY, "Table");
    nmo_object_id_t outside = fixture_create(&f, NMO_CID_DATAARRAY, "Outside");
    nmo_object_id_t scene = fixture_create(&f, NMO_CID_SCENE, "Main Scene");
    const nmo_object_id_t ids[] = {array};
    nmo_chunk_t *ics[] = {NULL};
    nmo_object_id_t level = 0;
    install_scene(&f, ids, ics, 1, &level);
    ((nmo_level_state_t *)fixture_state(&f, level))->level_scene = nmo_ref_from_id(scene);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_TRUE(nmo_engine_object_is_active(f.engine, scene));
    ASSERT_TRUE(nmo_engine_object_is_active(f.engine, array));
    ASSERT_FALSE(nmo_engine_object_is_active(f.engine, outside));
    ASSERT_FALSE(nmo_engine_object_is_active(f.engine, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_object(f.engine, array, false));
    ASSERT_TRUE(eng_in_scene(f.engine, array));
    ASSERT_FALSE(nmo_engine_object_is_active(f.engine, array));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_object(f.engine, array, true));
    ASSERT_TRUE(nmo_engine_object_is_active(f.engine, array));
    eng_remove_from_level_scene(f.engine, array);
    ASSERT_FALSE(nmo_engine_object_is_active(f.engine, array));
    fixture_end(&f);
}

TEST(engine_scene, inactive_objects_retain_only_messages_with_explicit_waits)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t group = fixture_create(&f, NMO_CID_GROUP, "Group");
    nmo_object_id_t wait = fixture_block(&f, NMO_GUID(0x4587ffee, 0x4587ffdd), "Wait");
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {NULL, NULL};
    install_scene(&f, ids, ics, 2, NULL);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_TRUE(eng_group_add(f.engine, group, f.owner_id));
    nmo_engine_block_t observer = {.engine = f.engine};
    nmo_engine_block_set_waiting_for_messages(&observer, f.owner_id, true);
    int32_t type = nmo_engine_register_message_type(f.engine, "Scene Message");
    ASSERT_TRUE(type >= 0);
    const nmo_engine_message_route_t modes[] = {NMO_ENGINE_MESSAGE_SINGLE,
        NMO_ENGINE_MESSAGE_GROUP, NMO_ENGINE_MESSAGE_BROADCAST};
    const nmo_object_id_t recipients[] = {f.owner_id, group, NMO_CID_BEOBJECT};
    for (int active = 0; active < 2; ++active) {
        ASSERT_EQ(NMO_OK, nmo_engine_activate_object(f.engine, f.owner_id, active != 0));
        for (size_t i = 0; i < 3; ++i) {
            nmo_engine_message_t *message = NULL;
            ASSERT_EQ(NMO_OK, nmo_engine_message_create(f.engine, type, modes[i], recipients[i], 0, &message));
            ASSERT_EQ(NMO_OK, nmo_engine_message_send(message));
            nmo_engine_message_release(message);
        }
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1.0f));
        ASSERT_EQ(active ? 3 : 0, nmo_engine_block_last_frame_message_count(&observer, f.owner_id));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_activate_object(f.engine, f.owner_id, false));
    int32_t node = eng_map_get(&f.engine->node_map, wait);
    ASSERT_TRUE(node >= 0);
    ASSERT_EQ(NMO_OK, eng_register_wait(f.engine, type, node, 0, f.owner_id));
    ASSERT_EQ(NMO_OK, nmo_engine_send_message(f.engine, type, f.owner_id, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1.0f));
    ASSERT_EQ(1, nmo_engine_block_last_frame_message_count(&observer, f.owner_id));
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, BLOCK_OUT(&f, wait, 0)));
    fixture_end(&f);
}

TEST(engine_scene, activating_a_level_script_lists_its_inactive_owner)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t observer = fixture_block(&f, NMO_GUID(0x302561c4, 0x0d282980), "Observer");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, observer, 0), 0);
    const nmo_object_id_t ids[] = {f.script_id};
    nmo_chunk_t *ics[] = {NULL};
    nmo_object_id_t level = 0;
    install_scene(&f, ids, ics, 1, &level);
    nmo_beobject_state_t *old = fixture_state(&f, f.owner_id);
    old->scripts.count = 0;
    nmo_level_state_t *state = fixture_state(&f, level);
    ASSERT_EQ(NMO_OK, nmo_beobject_script_array_append(&state->base.scripts, f.script_id));
    nmo_behavior_set_owner_id(fixture_state(&f, f.script_id), level);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    eng_add_to_level_scene(f.engine, level);
    ASSERT_EQ(NMO_OK, nmo_engine_activate_object(f.engine, level, false));
    ASSERT_FALSE(nmo_engine_object_is_active(f.engine, level));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, runs(&f, observer));
    ASSERT_FALSE(nmo_engine_object_is_active(f.engine, level));
    fixture_end(&f);
}

TEST(engine_scene, attach_inherits_membership_without_forcing_activity)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t receiver = fixture_create(&f, NMO_CID_3DENTITY, "Receiver");
    nmo_object_id_t observer = fixture_block(&f, NMO_GUID(0x302561c4, 0x0d282980), "Observer");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, observer, 0), 0);
    const nmo_object_id_t ids[] = {receiver};
    nmo_chunk_t *ics[] = {NULL};
    install_scene(&f, ids, ics, 1, NULL);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_FALSE(eng_in_scene(f.engine, f.script_id));
    ASSERT_TRUE(eng_attach_script(f.engine, f.script_id, receiver));
    ASSERT_TRUE(eng_in_scene(f.engine, f.script_id));
    ASSERT_FALSE(nmo_engine_parent_script_is_active(f.engine, observer));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(0u, runs(&f, observer));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, runs(&f, observer));
    eng_launch_level_scene(f.engine, 0, 0); /* new descriptor keeps default start flags */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(2u, runs(&f, observer));
    fixture_end(&f);
}

TEST(engine_scene, transferred_scripts_leave_the_old_level_scene_and_join_the_new_owner)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t outside = fixture_create(&f, NMO_CID_3DENTITY, "Outside");
    nmo_object_id_t observer = fixture_block(&f, NMO_GUID(0x302561c4, 0x0d282980), "Observer");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, observer, 0), 0);
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {NULL, NULL};
    install_scene(&f, ids, ics, 2, NULL);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_TRUE(eng_attach_script(f.engine, f.script_id, outside));
    ASSERT_FALSE(eng_in_scene(f.engine, f.script_id));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(0u, runs(&f, observer));
    ASSERT_TRUE(eng_attach_script(f.engine, f.script_id, f.owner_id));
    ASSERT_TRUE(eng_in_scene(f.engine, f.script_id));
    eng_launch_level_scene(f.engine, 0, 0);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, runs(&f, observer));
    fixture_end(&f);
}

static void make_other_scene(engine_fixture_t *f, const nmo_object_id_t *ids, size_t count,
                             uint32_t flags, nmo_chunk_t *ic, nmo_object_id_t *out)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_SCENE, "Other Scene");
    nmo_scene_state_t *state = fixture_state(f, id);
    nmo_scene_object_desc_t *descs = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&state->object_descs, count, (void **)&descs));
    for (size_t i = 0; i < count; i++) {
        descs[i].ref = nmo_ref_from_id(ids[i]);
        descs[i].flags = flags;
        descs[i].initial_value = i == count - 1 ? ic : NULL;
    }
    *out = id;
}

static const eng_scene_member_t *scene_member(const engine_fixture_t *f, nmo_object_id_t scene,
                                               nmo_object_id_t object)
{
    const eng_scene_t *entry = eng_scene_by_id(f->engine, scene);
    return entry != NULL ? eng_find_scene_member(entry, object) : NULL;
}

TEST(engine_scene, file_saved_current_scene_is_selected_on_start)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t shared = fixture_create(&f, NMO_CID_3DENTITY, "Shared");
    place(&f, shared, 1, 0);
    nmo_chunk_t *level_ic = NULL, *other_ic = NULL;
    save_entity_ic(&f, shared, 3, 0, true, &level_ic);
    save_entity_ic(&f, shared, 9, 0, true, &other_ic);
    nmo_object_id_t level = 0, secondary = 0;
    const uint32_t flags = CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET;
    const nmo_object_id_t level_ids[] = {f.owner_id, f.script_id, shared};
    nmo_chunk_t *level_ics[] = {NULL, NULL, level_ic};
    install_scene_with_flags(&f, level_ids, level_ics, 3, &level, flags);
    make_other_scene(&f, &shared, 1, flags, other_ic, &secondary);
    nmo_level_state_t *level_state = fixture_state(&f, level);
    nmo_scene_state_t *other_state = fixture_state(&f, secondary);
    nmo_ref_t *scenes = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&level_state->scene_ids, 1, (void **)&scenes));
    scenes[0] = nmo_ref_from_id(secondary);
    level_state->current_scene = scenes[0];
    other_state->level = nmo_ref_from_id(level);
    fixture_commit(&f, NULL);
    const char *path = NMO_TEST_SCRATCH_FILE("engine_scene_saved_current.cmo");
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(f.document, path, NULL, NULL));
    nmo_engine_destroy(f.engine);
    nmo_document_release(f.document);
    f.engine = NULL;
    f.document = NULL;

    ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, path, NULL, &f.document));
    ASSERT_EQ(NMO_OK, nmo_engine_create(f.document, NULL, &f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    shared = nmo_engine_object_named(f.engine, "Shared", NMO_CID_3DENTITY);
    secondary = nmo_engine_object_named(f.engine, "Other Scene", NMO_CID_SCENE);
    nmo_object_id_t owner = nmo_engine_object_named(f.engine, "Owner", NMO_CID_3DENTITY);
    ASSERT_TRUE(shared != 0 && secondary != 0 && owner != 0);
    ASSERT_EQ(secondary, eng_current_scene_id(f.engine));
    ASSERT_FALSE(eng_in_scene(f.engine, owner));
    float matrix[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, shared, matrix));
    ASSERT_FLOAT_EQ(9, matrix[12], 0);
    eng_request_scene(f.engine, 0, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT, CK_SCENEOBJECTRESET_SCENEDEFAULT);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_TRUE(eng_in_scene(f.engine, owner));
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, shared, matrix));
    ASSERT_FLOAT_EQ(3, matrix[12], 0);
    fixture_end(&f);
    remove(path);
}

TEST(engine_scene, launch_block_switches_scenes_and_replays_independent_initial_values)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t level_owner = f.owner_id;
    nmo_object_id_t level_script = fixture_add_script(&f, "Level driver", &f.script_in);
    nmo_object_id_t level_in = f.script_in;
    nmo_object_id_t actor = fixture_create(&f, NMO_CID_3DENTITY, "Shared actor");
    nmo_object_id_t prop = fixture_create(&f, NMO_CID_3DENTITY, "Shared prop");
    nmo_object_id_t other_owner = fixture_create(&f, NMO_CID_3DENTITY, "Secondary owner");
    f.owner_id = other_owner;
    f.script_id = fixture_add_script(&f, "Secondary script", &f.script_in);
    place(&f, actor, 1, 0);
    nmo_chunk_t *level_ic = NULL, *secondary_ic = NULL;
    save_entity_ic(&f, actor, 3, 0, true, &level_ic);
    save_entity_ic(&f, actor, 8, 0, true, &secondary_ic);
    const nmo_object_id_t level_ids[] = {level_owner, level_script, prop, actor};
    nmo_chunk_t *level_ics[] = {NULL, NULL, NULL, level_ic};
    const uint32_t flags = CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET;
    install_scene_with_flags(&f, level_ids, level_ics, 4, NULL, flags);
    const nmo_object_id_t secondary_ids[] = {other_owner, f.script_id, prop, actor};
    nmo_object_id_t secondary = 0;
    make_other_scene(&f, secondary_ids, 4, flags, secondary_ic, &secondary);
    fixture_begin_edit(&f);
    nmo_guid_t launch_guid = NMO_GUID(0x188d6d43, 0x169613dd);
    nmo_object_id_t launch = fixture_block_in(&f, level_script, launch_guid, "Switch");
    nmo_object_id_t current = fixture_block(&f, NMO_GUID(0x00dc125f, 0x592b00a8), "Current");
    nmo_object_id_t remove = fixture_block(&f, NMO_GUID(0x683925f3, 0x6fdd3f16), "Remove prop");
    ASSERT_TRUE(launch && current && remove);
    fixture_link_in(&f, level_script, level_in, BLOCK_IN(&f, launch, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, launch, 0), (int32_t)secondary);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, current, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, current, 0), BLOCK_IN(&f, remove, 0), 0);
    fixture_input_int(&f, fixture_target(&f, remove), (int32_t)prop);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));

    float world[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, actor, world));
    ASSERT_FLOAT_EQ(3, world[12], 0);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(0u, eng_current_scene_id(f.engine));
    ASSERT_EQ(0u, runs(&f, current));
    ASSERT_TRUE(eng_in_scene(f.engine, prop));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    nmo_object_id_t reported = 0;
    read_value(&f, BLOCK_POUT(&f, current, 0), &reported, sizeof(reported));
    ASSERT_EQ(secondary, reported);
    ASSERT_FALSE(eng_in_scene(f.engine, level_owner));
    ASSERT_TRUE(eng_in_scene(f.engine, other_owner));
    ASSERT_FALSE(eng_in_scene(f.engine, prop));
    ASSERT_TRUE(eng_scene_contains(&f.engine->level_scene, prop));
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, actor, world));
    ASSERT_FLOAT_EQ(8, world[12], 0);

    world[12] = 12;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, actor, world, true));
    eng_save_ic(f.engine, actor);
    world[12] = 99;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, actor, world, true));
    ASSERT_EQ(NMO_OK, nmo_engine_reset(f.engine));
    ASSERT_EQ(secondary, eng_current_scene_id(f.engine));
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, actor, world));
    ASSERT_FLOAT_EQ(12, world[12], 0);
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    eng_request_scene(f.engine, 0, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT, CK_SCENEOBJECTRESET_SCENEDEFAULT);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(0u, eng_current_scene_id(f.engine));
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, actor, world));
    ASSERT_FLOAT_EQ(3, world[12], 0);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(secondary, eng_current_scene_id(f.engine));
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, actor, world));
    ASSERT_FLOAT_EQ(12, world[12], 0);
    fixture_end(&f);
}

TEST(engine_scene, transfer_preserves_independent_scene_descriptors)
{
    enum { old_flags = CK_SCENEOBJECT_START_DEACTIVATE | CK_SCENEOBJECT_ACTIVE };
    const uint32_t new_flags = CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET;
    for (int inherit = 0; inherit < 2; inherit++) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t target = fixture_create(&f, NMO_CID_3DENTITY, "New Owner");
        nmo_behavior_state_t *script = fixture_state(&f, f.script_id);
        script->has_single_activity = inherit != 0;
        script->single_activity_flags = new_flags | CK_SCENEOBJECT_INTERNAL_IC;
        nmo_chunk_t *saved = NULL;
        nmo_chunk_t *retained = NULL;
        save_ic(&f, NMO_CID_BEHAVIOR, script, &nmo_behavior_vtable, &saved);
        save_ic(&f, NMO_CID_BEHAVIOR, script, &nmo_behavior_vtable, &retained);
        const nmo_object_id_t old_ids[] = {f.owner_id, f.script_id};
        const nmo_object_id_t shared_ids[] = {f.owner_id, target, f.script_id};
        nmo_object_id_t old = 0, shared = 0, joined = 0, unrelated = 0;
        make_other_scene(&f, old_ids, 2, old_flags, NULL, &old);
        make_other_scene(&f, shared_ids, 3, old_flags, saved, &shared);
        make_other_scene(&f, &target, 1, 0, NULL, &joined);
        make_other_scene(&f, &f.script_id, 1, old_flags, retained, &unrelated);
        nmo_chunk_t *level_ics[] = {NULL, NULL};
        install_scene(&f, old_ids, level_ics, 2, NULL);
        nmo_object_id_t local = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                       CKPGUID_INT, "Capture", &local));
        fixture_commit(&f, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
        int32_t value = 5;
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local, &value, sizeof(value)));

        ASSERT_TRUE(eng_attach_script(f.engine, f.script_id, target));
        ASSERT_FALSE(eng_in_scene(f.engine, f.script_id));
        ASSERT_FALSE(nmo_engine_parent_script_is_active(f.engine, f.script_id));
        ASSERT_NULL(scene_member(&f, old, f.script_id));
        const eng_scene_member_t *a = scene_member(&f, shared, f.script_id);
        const eng_scene_member_t *b = scene_member(&f, joined, f.script_id);
        const eng_scene_member_t *c = scene_member(&f, unrelated, f.script_id);
        ASSERT_NOT_NULL(a);
        ASSERT_NOT_NULL(b);
        ASSERT_NOT_NULL(c);
        uint32_t expected = new_flags | (inherit ? CK_SCENEOBJECT_ACTIVE : 0);
        ASSERT_EQ(expected, a->flags);
        ASSERT_EQ(expected, b->flags);
        ASSERT_NULL(a->file_ic);
        ASSERT_NULL(b->file_ic);
        ASSERT_EQ(inherit != 0, eng_has_scene_ic(eng_scene_by_id(f.engine, shared), f.script_id));
        ASSERT_EQ(inherit != 0, eng_has_scene_ic(eng_scene_by_id(f.engine, joined), f.script_id));
        ASSERT_EQ(old_flags, c->flags);
        ASSERT_NOT_NULL(c->file_ic);

        for (int copy_scenes = 0; copy_scenes < 2; copy_scenes++) {
            eng_dependencies_t deps;
            eng_default_copy_dependencies(&deps);
            deps.classes[NMO_CID_SCENEOBJECT] = (uint32_t)copy_scenes;
            nmo_object_id_t copy = 0;
            ASSERT_EQ(NMO_OK, eng_copy_objects(f.engine, &f.script_id, 1, &deps, false, false, &copy));
            const eng_scene_member_t *copied = scene_member(&f, unrelated, copy);
            if (copy_scenes) {
                ASSERT_NOT_NULL(copied);
                ASSERT_EQ(old_flags, copied->flags);
                ASSERT_NULL(copied->file_ic);
                ASSERT_FALSE(eng_has_scene_ic(eng_scene_by_id(f.engine, unrelated), copy));
                ASSERT_FALSE(nmo_engine_parent_script_is_active(f.engine, copy));
            } else {
                ASSERT_NULL(copied);
            }
            nmo_engine_destroy_object(f.engine, copy);
            ASSERT_NULL(scene_member(&f, unrelated, copy));
        }
        value = 17;
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local, &value, sizeof(value)));
        eng_request_scene(f.engine, joined, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT, CK_SCENEOBJECTRESET_SCENEDEFAULT);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        read_value(&f, local, &value, sizeof(value));
        ASSERT_EQ(inherit ? 5 : 17, value);
        nmo_engine_destroy_object(f.engine, f.script_id);
        ASSERT_NULL(scene_member(&f, joined, f.script_id));
        ASSERT_NULL(scene_member(&f, unrelated, f.script_id));
        fixture_end(&f);
    }
}

typedef struct migration_log {
    nmo_object_id_t script, old_owner, new_owner, old_scene, new_scene;
    nmo_object_id_t rejected_node, nodes[4], owners[4];
    uint32_t reject_message, messages[4];
    bool old_membership[4], new_membership[4];
    uint32_t old_scripts[4], new_scripts[4];
    size_t count;
} migration_log_t;

static int observe_migration(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_DETACH && message != NMO_ENGINE_MSG_ATTACH) return NMO_ENGINE_BR_OK;
    migration_log_t *log = nmo_engine_block_user_data(b);
    if (log->count >= 4) return NMO_ENGINE_BR_GENERICERROR;
    size_t i = log->count++;
    log->nodes[i] = nmo_engine_block_id(b);
    log->owners[i] = nmo_engine_block_owner(b);
    log->messages[i] = message;
    log->old_membership[i] = eng_find_scene_member(eng_scene_by_id(b->engine, log->old_scene), log->script) != NULL;
    log->new_membership[i] = eng_find_scene_member(eng_scene_by_id(b->engine, log->new_scene), log->script) != NULL;
    const eng_object_t *old_obj = eng_beobject_find(b->engine, log->old_owner);
    const eng_object_t *next_obj = eng_beobject_find(b->engine, log->new_owner);
    log->old_scripts[i] = old_obj != NULL ? old_obj->script_count : 0;
    log->new_scripts[i] = next_obj != NULL ? next_obj->script_count : 0;
    return log->nodes[i] == log->rejected_node && message == log->reject_message
        ? NMO_ENGINE_BR_GENERICERROR : NMO_ENGINE_BR_OK;
}

TEST(engine_scene, migration_finishes_detach_before_new_owner_callbacks)
{
    for (int mode = 0; mode < 3; mode++) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t target = fixture_create(&f, NMO_CID_3DENTITY, "Target");
        nmo_guid_t guid = NMO_GUID(0x302561c4, 0x0d282980);
        nmo_object_id_t first = fixture_block(&f, guid, "First");
        nmo_object_id_t second = fixture_block(&f, guid, "Second");
        ASSERT_TRUE(first != 0 && second != 0);
        migration_log_t log = {.script = f.script_id, .old_owner = f.owner_id, .new_owner = target,
                               .rejected_node = mode != 0 ? first : 0,
                               .reject_message = mode == 1 ? NMO_ENGINE_MSG_DETACH : NMO_ENGINE_MSG_ATTACH};
        const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
        make_other_scene(&f, ids, 2, 0, NULL, &log.old_scene);
        make_other_scene(&f, &target, 1, 0, NULL, &log.new_scene);
        fixture_commit(&f, NULL);
        nmo_engine_block_desc_t desc = {guid, "Migration observer", finish_function, observe_migration, &log};
        ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
        ASSERT_EQ(mode == 0, eng_attach_script(f.engine, f.script_id, target));
        const size_t counts[] = {4, 1, 3};
        ASSERT_EQ(counts[mode], log.count);
        for (size_t i = 0; i < log.count; i++) {
            bool detach = i < 2;
            ASSERT_EQ(i % 2 == 0 ? first : second, log.nodes[i]);
            ASSERT_EQ(detach ? NMO_ENGINE_MSG_DETACH : NMO_ENGINE_MSG_ATTACH, log.messages[i]);
            ASSERT_EQ(detach ? f.owner_id : target, log.owners[i]);
            ASSERT_EQ(detach, log.old_membership[i]);
            ASSERT_FALSE(log.new_membership[i]);
            ASSERT_EQ(detach ? 1u : 0u, log.old_scripts[i]);
            ASSERT_EQ(0u, log.new_scripts[i]);
        }
        int32_t script = eng_map_get(&f.engine->node_map, f.script_id);
        ASSERT_EQ(mode == 0 ? target : mode == 1 ? f.owner_id : 0, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[script].owner);
        ASSERT_EQ(mode == 1, scene_member(&f, log.old_scene, f.script_id) != NULL);
        ASSERT_EQ(mode == 0, scene_member(&f, log.new_scene, f.script_id) != NULL);
        fixture_end(&f);
    }
}

typedef struct nested_migration {
    nmo_object_id_t main_script, main_owner, destination, other_script, other_destination, victim;
    unsigned detaches;
    bool same_rejected, attach_rejected, other_moved, deletion_deferred;
} nested_migration_t;

static int reenter_migration(nmo_engine_block_t *block, uint32_t message)
{
    nested_migration_t *log = nmo_engine_block_user_data(block);
    if (message == NMO_ENGINE_MSG_ATTACH) {
        if (nmo_engine_block_owner(block) == log->destination) {
            log->attach_rejected = !eng_add_script(block->engine, log->main_script, log->destination);
        }
        return NMO_ENGINE_BR_OK;
    }
    if (message != NMO_ENGINE_MSG_DETACH) return NMO_ENGINE_BR_OK;
    if (log->detaches++ != 0) return NMO_ENGINE_BR_OK;
    nmo_engine_t *engine = block->engine;
    log->same_rejected = !eng_remove_script(engine, log->main_owner, log->main_script) &&
                         !eng_add_script(engine, log->main_script, log->destination);
    log->other_moved = eng_attach_script(engine, log->other_script, log->other_destination);
    nmo_engine_destroy_object(engine, log->victim);
    log->deletion_deferred = nmo_world_has(engine->world, log->victim);
    return NMO_ENGINE_BR_OK;
}

typedef struct single_detach_log {
    nmo_object_id_t owner, script;
    unsigned calls;
    bool inner_removed, veto;
} single_detach_log_t;

static int reenter_single_detach(nmo_engine_block_t *block, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_DETACH) return NMO_ENGINE_BR_OK;
    single_detach_log_t *log = nmo_engine_block_user_data(block);
    if (log->calls++ == 0) log->inner_removed = eng_remove_script(block->engine, log->owner, log->script);
    return log->veto ? NMO_ENGINE_BR_GENERICERROR : NMO_ENGINE_BR_OK;
}

static void *fail_scene_alloc(void *user, size_t size, size_t alignment);
static void fail_scene_free(void *user, void *ptr);

TEST(engine_scene, single_script_detach_reentry_preserves_owner_after_veto)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const nmo_guid_t guid = NMO_GUID(0x302561c4, 0x0d282980);
    ASSERT_TRUE(fixture_block(&f, guid, "Reentrant Detach") != 0);
    nmo_object_id_t target = fixture_create(&f, NMO_CID_3DENTITY, "Destination");
    fixture_commit(&f, NULL);
    single_detach_log_t log = {.owner = f.owner_id, .script = f.script_id, .veto = true};
    nmo_engine_block_desc_t desc = {guid, "Reentrant Detach", finish_function, reenter_single_detach, &log};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    const eng_object_t *owner = eng_beobject_find(f.engine, f.owner_id);
    ASSERT_NOT_NULL(owner);
    int32_t root = eng_map_get(&f.engine->node_map, f.script_id);
    ASSERT_EQ(1u, owner->script_count);
    ASSERT_FALSE(eng_attach_script(f.engine, f.script_id, target));
    ASSERT_EQ(1u, log.calls);
    ASSERT_FALSE(log.inner_removed);
    ASSERT_EQ(f.owner_id, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[root].owner);
    ASSERT_EQ(1u, owner->script_count);

    log.calls = 0;
    log.veto = false;
    ASSERT_TRUE(eng_attach_script(f.engine, f.script_id, target));
    ASSERT_EQ(1u, log.calls);
    ASSERT_FALSE(log.inner_removed);
    ASSERT_EQ(target, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[root].owner);
    ASSERT_EQ(0u, owner->script_count);
    ASSERT_EQ(0u, f.engine->owner_change_depth);
    fixture_end(&f);
}

TEST(engine_scene, migration_reserves_script_storage_and_guards_nested_ownership)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nested_migration_t log = {.main_owner = f.owner_id};
    log.main_script = fixture_add_script(&f, "Main", &f.script_in);
    nmo_object_id_t sibling = fixture_add_script(&f, "Sibling", NULL);
    log.destination = fixture_create(&f, NMO_CID_3DENTITY, "Destination");
    log.other_destination = fixture_create(&f, NMO_CID_3DENTITY, "Nested destination");
    log.victim = fixture_create(&f, NMO_CID_3DENTITY, "Victim");
    f.owner_id = fixture_create(&f, NMO_CID_3DENTITY, "Other");
    log.other_script = fixture_add_script(&f, "Other", NULL);
    f.script_id = log.main_script;
    const nmo_object_id_t ids[] = {log.main_owner, log.main_script, sibling};
    nmo_chunk_t *ics[] = {NULL, NULL, NULL};
    install_scene(&f, ids, ics, 3, NULL);
    nmo_object_id_t destination_scene = 0;
    make_other_scene(&f, &log.destination, 1, 0, NULL, &destination_scene);
    fixture_begin_edit(&f);
    nmo_guid_t guid = NMO_GUID(0x302561c4, 0x0d282980);
    ASSERT_TRUE(fixture_block(&f, guid, "Reentry") != 0);
    fixture_commit(&f, NULL);
    nmo_engine_block_desc_t desc = {guid, "Reentry", finish_function, reenter_migration, &log};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    size_t index_count = f.engine->indexes.count;
    ASSERT_NULL(eng_beobject_find(f.engine, log.destination));
    nmo_object_id_t fillers[8] = {0};
    size_t filler_count = 0;
    for (;;) {
        uint32_t be_count = 0;
        (void)eng_beobjects_slice(f.engine, &be_count);
        if (be_count >= 8u && (be_count & (be_count - 1u)) == 0u) break;
        ASSERT_TRUE(filler_count < sizeof(fillers) / sizeof(fillers[0]));
        nmo_object_id_t filler = eng_create_runtime_object(f.engine, NMO_CID_OBJECT, "BeObject OOM filler");
        ASSERT_TRUE(filler != 0);
        ASSERT_NOT_NULL(eng_beobject_ensure(f.engine, filler));
        fillers[filler_count++] = filler;
    }
    nmo_allocator_t fail_alloc = {.alloc = fail_scene_alloc, .free = fail_scene_free};
    nmo_allocator_t *saved_world_alloc = f.engine->world->allocator;
    f.engine->world->allocator = &fail_alloc;
    bool host_reserved = eng_attach_script(f.engine, log.main_script, log.destination);
    f.engine->world->allocator = saved_world_alloc;
    for (size_t i = 0; i < filler_count; i++) {
        (void)eng_discard_object(f.engine, fillers[i]);
    }
    ASSERT_FALSE(host_reserved);
    ASSERT_EQ(index_count, f.engine->indexes.count);
    ASSERT_EQ(0u, log.detaches);
    f.engine->indexes.count = UINT32_MAX; /* the next behavior index range cannot be allocated */
    bool moved = eng_attach_script(f.engine, log.main_script, log.destination);
    eng_attach_copied_script(f.engine, log.main_script, log.destination);
    f.engine->indexes.count = index_count;
    ASSERT_FALSE(moved);
    ASSERT_EQ(0u, log.detaches);
    ASSERT_TRUE(eng_in_scene(f.engine, log.main_script));
    int32_t main = eng_map_get(&f.engine->node_map, log.main_script);
    ASSERT_EQ(log.main_owner, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[main].owner);

    eng_scene_t *scene = eng_scene_by_id(f.engine, destination_scene);
    size_t member_count = scene->members.count;
    scene->members.count = SIZE_MAX / sizeof(eng_scene_member_t);
    moved = eng_attach_script(f.engine, log.main_script, log.destination);
    eng_attach_copied_script(f.engine, log.main_script, log.destination);
    scene->members.count = member_count;
    ASSERT_FALSE(moved);
    ASSERT_EQ(0u, log.detaches);
    ASSERT_TRUE(eng_in_scene(f.engine, log.main_script));
    ASSERT_EQ(log.main_owner, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[main].owner);

    ASSERT_TRUE(eng_attach_script(f.engine, log.main_script, log.destination));
    ASSERT_TRUE(log.same_rejected && log.attach_rejected && log.other_moved && log.deletion_deferred);
    ASSERT_EQ(1u, log.detaches);
    ASSERT_EQ(log.destination, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[main].owner);
    const eng_object_t *destination = eng_beobject_find(f.engine, log.destination);
    ASSERT_NOT_NULL(destination);
    ASSERT_EQ(1u, destination->script_count);
    ASSERT_TRUE(eng_scene_contains(scene, log.main_script));
    const eng_object_t *source = eng_beobject_find(f.engine, log.main_owner);
    ASSERT_NOT_NULL(source);
    ASSERT_EQ(1u, source->script_count);
    ASSERT_EQ(sibling, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[NMO_ARRAY_DATA(int32_t, &f.engine->indexes)[source->first_script]].id);
    ASSERT_TRUE(eng_in_scene(f.engine, sibling));
    int32_t other = eng_map_get(&f.engine->node_map, log.other_script);
    ASSERT_EQ(log.other_destination, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[other].owner);
    ASSERT_FALSE(nmo_world_has(f.engine->world, log.victim));
    ASSERT_EQ(0u, f.engine->owner_change_depth);
    fixture_end(&f);
}

typedef struct late_attach_failure {
    nmo_object_id_t destination, nested_script, scene, self;
    nmo_object_id_t source_seen;
    size_t saved_count;
    unsigned rollbacks;
    bool fail_indexes, veto, armed, nested_moved;
} late_attach_failure_t;

static int fail_after_nested_attach(nmo_engine_block_t *block, uint32_t message)
{
    late_attach_failure_t *log = nmo_engine_block_user_data(block);
    nmo_engine_t *engine = block->engine;
    if (nmo_engine_block_owner(block) != log->destination) {
        if (message == NMO_ENGINE_MSG_DETACH) {
            const void *value = NULL;
            size_t size = 0;
            if (nmo_engine_param_value(engine, log->self, &value, &size, NULL) == NMO_OK &&
                size == sizeof(log->source_seen)) {
                memcpy(&log->source_seen, value, size);
            }
        }
        return NMO_ENGINE_BR_OK;
    }
    if (message == NMO_ENGINE_MSG_ATTACH && !log->armed) {
        log->armed = true;
        log->nested_moved = eng_attach_script(engine, log->nested_script, log->destination);
        if (log->fail_indexes) {
            log->saved_count = engine->indexes.count;
            engine->indexes.count = UINT32_MAX;
        } else {
            eng_scene_t *scene = eng_scene_by_id(engine, log->scene);
            log->saved_count = scene->members.count;
            scene->members.count = SIZE_MAX / sizeof(eng_scene_member_t);
        }
    } else if (message == NMO_ENGINE_MSG_DETACH) {
        log->rollbacks++;
        return log->veto ? NMO_ENGINE_BR_GENERICERROR : NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_OK;
}

TEST(engine_scene, late_attach_failures_restore_detached_tree_even_when_a_callback_vetoes)
{
    for (unsigned mode = 0; mode < 4; mode++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t old_owner = f.owner_id;
        nmo_object_id_t script = fixture_add_script(&f, "Moving", &f.script_in);
        nmo_object_id_t self = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "Myself");
        nmo_behavior_state_t *moving = fixture_state(&f, script);
        nmo_parameterlocal_state_t *local = fixture_state(&f, self);
        ASSERT_NOT_NULL(moving);
        ASSERT_NOT_NULL(local);
        local->is_myself = true;
        ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&moving->local_parameters, self, NULL));
        late_attach_failure_t log = {.fail_indexes = (mode & 1u) != 0, .veto = (mode & 2u) != 0};
        log.destination = fixture_create(&f, NMO_CID_3DENTITY, "Destination");
        f.owner_id = fixture_create(&f, NMO_CID_3DENTITY, "Nested source");
        log.nested_script = fixture_add_script(&f, "Nested", NULL);
        f.script_id = script;
        nmo_object_id_t ids[] = {old_owner, script};
        nmo_chunk_t *ics[] = {NULL, NULL};
        install_scene(&f, ids, ics, 2, NULL);
        make_other_scene(&f, &log.destination, 1, 0, NULL, &log.scene);
        fixture_begin_edit(&f);
        const nmo_guid_t guid = NMO_GUID(0x302561c4, 0x0d282980);
        nmo_object_id_t child = fixture_block(&f, guid, "Nested migration observer");
        ASSERT_TRUE(child != 0);
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, child, NMO_SCRIPT_EDIT_PARAM_THIS,
                                                       NMO_GUID_NULL, "Child Myself", &log.self));
        fixture_commit(&f, NULL);
        nmo_engine_block_desc_t desc = {guid, "Nested migration observer", finish_function, fail_after_nested_attach, &log};
        ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
        int32_t self_index = eng_map_get(&f.engine->param_map, log.self);
        ASSERT_TRUE(self_index >= 0);
        ASSERT_TRUE(eng_param_resize(f.engine, &NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[self_index], 0));
        bool moved = eng_attach_script(f.engine, script, log.destination);
        eng_scene_t *scene = eng_scene_by_id(f.engine, log.scene);
        if (log.fail_indexes) f.engine->indexes.count = log.saved_count;
        else scene->members.count = log.saved_count;

        ASSERT_FALSE(moved);
        ASSERT_TRUE(log.armed && log.nested_moved);
        ASSERT_EQ(old_owner, log.source_seen);
        ASSERT_EQ(1u, log.rollbacks);
        ASSERT_EQ(0u, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[eng_map_get(&f.engine->node_map, script)].owner);
        ASSERT_EQ(0u, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[eng_map_get(&f.engine->node_map, child)].owner);
        uint32_t self_value = UINT32_MAX;
        read_value(&f, self, &self_value, sizeof(self_value));
        ASSERT_EQ(0u, self_value);
        ASSERT_FALSE(eng_in_scene(f.engine, script));
        ASSERT_FALSE(eng_scene_contains(scene, script));
        ASSERT_TRUE(eng_scene_contains(scene, log.nested_script));
        ASSERT_EQ(0u, f.engine->owner_change_depth);
        const eng_object_t *destination = eng_beobject_find(f.engine, log.destination);
        ASSERT_NOT_NULL(destination);
        ASSERT_EQ(1u, destination->script_count);
        ASSERT_EQ(log.nested_script, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[NMO_ARRAY_DATA(int32_t, &f.engine->indexes)[destination->first_script]].id);

        ASSERT_TRUE(eng_attach_script(f.engine, script, log.destination));
        ASSERT_TRUE(eng_scene_contains(scene, script));
        read_value(&f, self, &self_value, sizeof(self_value));
        ASSERT_EQ(log.destination, self_value);
        fixture_end(&f);
    }
}

TEST(engine_scene, inherited_script_ic_is_captured_at_join_and_released_at_removal)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t in_scene = f.owner_id;
    f.owner_id = fixture_create(&f, NMO_CID_3DENTITY, "Outside");
    nmo_object_id_t outside = f.owner_id;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    nmo_behavior_state_t *script = fixture_state(&f, f.script_id);
    script->has_single_activity = true;
    script->single_activity_flags = CK_SCENEOBJECT_START_DEACTIVATE | CK_SCENEOBJECT_START_RESET |
                                    CK_SCENEOBJECT_INTERNAL_IC;
    const nmo_object_id_t ids[] = {in_scene};
    nmo_chunk_t *ics[] = {NULL};
    install_scene(&f, ids, ics, 1, NULL);
    fixture_begin_edit(&f);
    nmo_object_id_t local = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                   CKPGUID_INT, "Value", &local));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    int32_t value = 3;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local, &value, sizeof(value)));
    ASSERT_TRUE(eng_attach_script(f.engine, f.script_id, in_scene));
    ASSERT_TRUE(eng_in_scene(f.engine, f.script_id));
    ASSERT_FALSE(nmo_engine_parent_script_is_active(f.engine, f.script_id));
    value = 9;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local, &value, sizeof(value)));
    eng_launch_level_scene(f.engine, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT, CK_SCENEOBJECTRESET_SCENEDEFAULT);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    read_value(&f, local, &value, sizeof(value));
    ASSERT_EQ(3, value);

    ASSERT_TRUE(eng_attach_script(f.engine, f.script_id, outside));
    ASSERT_FALSE(eng_in_scene(f.engine, f.script_id));
    ASSERT_FALSE(eng_has_scene_ic(eng_current_scene(f.engine), f.script_id));
    fixture_end(&f);
}

TEST(engine_scene, object_reset_requires_transition_request_and_start_reset_flag)
{
    for (unsigned mode = 0; mode < 3; mode++) {
        engine_fixture_t f;
        fixture_begin(&f);
        place(&f, f.owner_id, 7, 0);
        nmo_chunk_t *ic = NULL;
        save_entity_ic(&f, f.owner_id, 3, 0, true, &ic);
        const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
        nmo_chunk_t *ics[] = {ic, NULL};
        uint32_t flags = CK_SCENEOBJECT_START_ACTIVATE | (mode == 1 ? 0 : CK_SCENEOBJECT_START_RESET);
        install_scene_with_flags(&f, ids, ics, 2, NULL, flags);
        fixture_commit(&f, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
        float world[16];
        ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, f.owner_id, world));
        world[12] = 9;
        ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, world, true));
        ASSERT_EQ(NMO_OK, nmo_engine_activate_object(f.engine, f.owner_id, false));
        ASSERT_EQ(NMO_OK, nmo_engine_activate_object_ex(f.engine, f.owner_id, true, mode != 0));
        ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, f.owner_id, world));
        ASSERT_FLOAT_EQ(mode == 2 ? 3 : 9, world[12], 0);
        world[12] = 11;
        ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, world, true));
        ASSERT_EQ(NMO_OK, nmo_engine_activate_object_ex(f.engine, f.owner_id, true, true));
        ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, f.owner_id, world));
        ASSERT_FLOAT_EQ(11, world[12], 0); /* already active: no additional reset */
        fixture_end(&f);
    }
}

TEST(engine_scene, runtime_saved_ic_is_available_to_activation_and_relaunch)
{
    engine_fixture_t f;
    fixture_begin(&f);
    place(&f, f.owner_id, 3, 0);
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {NULL, NULL};
    install_scene_with_flags(&f, ids, ics, 2, NULL,
                             CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    eng_save_ic(f.engine, f.owner_id);
    float world[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, f.owner_id, world));
    world[12] = 9;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, world, true));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_object(f.engine, f.owner_id, false));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_object_ex(f.engine, f.owner_id, true, true));
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, f.owner_id, world));
    ASSERT_FLOAT_EQ(3, world[12], 0);
    world[12] = 11;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, world, true));
    eng_launch_level_scene(f.engine, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT, CK_SCENEOBJECTRESET_SCENEDEFAULT);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, f.owner_id, world));
    ASSERT_FLOAT_EQ(3, world[12], 0);
    fixture_end(&f);
}

TEST(engine_scene, reset_launch_restores_ic_and_play_reactivates_level_scripts)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t state = fixture_create(&f, NMO_CID_STATE, "State");
    nmo_object_id_t dynamic = fixture_create(&f, NMO_CID_BEOBJECT, "Dynamic");
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    nmo_chunk_t *ic = NULL;
    save_entity_ic(&f, f.owner_id, 3, 0, true, &ic);
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {ic, NULL};
    install_scene_with_flags(&f, ids, ics, 2, NULL,
                             CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET);
    fixture_begin_edit(&f);
    nmo_object_id_t child = fixture_block(&f, NMO_GUID(0x302561c4, 0x0d282980), "Child");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, child, 0), 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, runs(&f, child));
    float world[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, f.owner_id, world));
    world[12] = 9;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, world, true));
    eng_synchro(f.engine, state)->state_active = true;
    eng_mark_dynamic(f.engine, dynamic);

    ASSERT_EQ(NMO_OK, nmo_engine_reset(f.engine));
    ASSERT_FALSE(nmo_engine_is_playing(f.engine));
    ASSERT_FLOAT_EQ(0, nmo_engine_time(f.engine), 0);
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, f.script_id));
    ASSERT_TRUE(nmo_engine_parent_script_is_active(f.engine, f.script_id));
    ASSERT_FALSE(eng_synchro(f.engine, state)->state_active);
    ASSERT_FALSE(nmo_world_has(f.engine->world, dynamic));
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, f.owner_id, world));
    ASSERT_FLOAT_EQ(3, world[12], 0);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, runs(&f, child));

    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, f.script_id));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(2u, runs(&f, child));
    fixture_end(&f);
}

TEST(engine_scene, attach_copy_respects_template_and_destination_membership)
{
    for (unsigned mode = 0; mode < 8; mode++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t main_owner = f.owner_id;
        f.owner_id = fixture_create(&f, NMO_CID_3DENTITY, "Template Owner");
        nmo_object_id_t template_owner = f.owner_id;
        nmo_object_id_t template = fixture_add_script(&f, "Template", NULL);
        bool template_inside = (mode & 4u) != 0;
        if (template_inside) {
            nmo_behavior_state_t *source = fixture_state(&f, template);
            source->flags |= CKBEHAVIOR_BUILDINGBLOCK | CKBEHAVIOR_USEFUNCTION;
            source->block_guid = NMO_GUID(0x302561c4, 0x0d282980);
        }
        f.owner_id = main_owner;
        f.script_id = fixture_add_script(&f, "Main", &f.script_in);
        nmo_object_id_t receiver = fixture_create(&f, NMO_CID_3DENTITY, "Receiver");
        bool inside = (mode & 2u) == 0, activate = (mode & 1u) != 0;
        nmo_object_id_t ids[5] = {main_owner, f.script_id};
        nmo_chunk_t *ics[5] = {NULL};
        size_t count = 2;
        if (inside) ids[count++] = receiver;
        if (template_inside) {
            ids[count++] = template_owner;
            ids[count++] = template;
        }
        install_scene(&f, ids, ics, count, NULL);
        fixture_begin_edit(&f);
        nmo_object_id_t attach = fixture_block(&f, NMO_GUID(0x1dba5f4a, 0x14481212), "Attach");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, attach, 0), 0);
        fixture_input_int(&f, fixture_target(&f, attach), (int32_t)receiver);
        fixture_input_int(&f, BLOCK_PIN(&f, attach, 0), 0);
        fixture_input_int(&f, BLOCK_PIN(&f, attach, 1), (int32_t)template);
        fixture_input_int(&f, BLOCK_PIN(&f, attach, 2), activate);
        fixture_commit(&f, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        nmo_object_id_t copy = 0;
        read_value(&f, BLOCK_POUT(&f, attach, 0), &copy, sizeof(copy));
        ASSERT_TRUE(copy != 0 && copy != template);
        int32_t node = eng_map_get(&f.engine->node_map, copy);
        ASSERT_TRUE(node >= 0);
        ASSERT_EQ(receiver, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[node].owner);
        ASSERT_EQ(inside || template_inside, eng_in_scene(f.engine, copy));
        ASSERT_EQ(template_inside || (inside && activate), NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[node].scene_active);
        if (inside && template_inside) {
            ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, copy, false, false));
            eng_launch_level_scene(f.engine, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT,
                                   CK_SCENEOBJECTRESET_RESET);
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
            ASSERT_EQ(1u, runs(&f, copy));
        }
        fixture_end(&f);
    }
}

TEST(engine_scene, launch_and_restore_use_the_saved_initial_value)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    place(&f, f.owner_id, 50, 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    nmo_chunk_t *ic = NULL;
    save_entity_ic(&f, f.owner_id, 3, 0, false, &ic);
    nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {ic, NULL};
    install_scene(&f, ids, ics, 2, NULL);
    fixture_begin_edit(&f);
    nmo_object_id_t restore = fixture_block(&f, GUID_RESTORE_IC, "Restore");
    ASSERT_TRUE(restore != 0);
    fixture_input_int(&f, fixture_target(&f, restore), (int32_t)f.owner_id);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, restore, 0), 0);
    fixture_commit(&f, NULL);

    float world[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, f.owner_id, world));
    ASSERT_FLOAT_EQ(50, world[12], 0.0001f);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, f.owner_id, world));
    ASSERT_FLOAT_EQ(3, world[12], 0.0001f);
    ASSERT_FALSE(nmo_engine_object_is_visible(f.engine, f.owner_id));
    world[12] = 100;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, world, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10));
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, f.owner_id, world));
    ASSERT_FLOAT_EQ(3, world[12], 0.0001f);
    const nmo_3dentity_state_t *loaded = fixture_state(&f, f.owner_id);
    ASSERT_FLOAT_EQ(50, loaded->world_matrix[12], 0.0001f);
    fixture_end(&f);
}

TEST(engine_scene, partial_initial_value_keeps_unsaved_transform_members)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t child = fixture_create(&f, NMO_CID_3DENTITY, "Child");
    place(&f, f.owner_id, 50, 0);
    place(&f, child, 51, f.owner_id);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    nmo_chunk_t *ic = nmo_chunk_create(nmo_document_internal_arena(f.document));
    ASSERT_NOT_NULL(ic);
    ic->class_id = NMO_CID_3DENTITY;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(ic));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(ic, CK_STATESAVE_OBJECTHIDDEN));
    nmo_chunk_close(ic);
    nmo_object_id_t ids[] = {f.owner_id, child, f.script_id};
    nmo_chunk_t *ics[] = {NULL, ic, NULL};
    install_scene(&f, ids, ics, 3, NULL);
    fixture_begin_edit(&f);
    nmo_object_id_t restore = fixture_block(&f, GUID_RESTORE_IC, "Restore");
    fixture_input_int(&f, fixture_target(&f, restore), (int32_t)child);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, restore, 0), 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_FALSE(nmo_engine_object_is_visible(f.engine, child));
    ASSERT_EQ(f.owner_id, nmo_engine_entity_parent(f.engine, child));
    float world[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, child, world));
    ASSERT_FLOAT_EQ(51, world[12], 0.0001f);
    world[12] = 90;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, child, world, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10));
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, child, world));
    ASSERT_FLOAT_EQ(90, world[12], 0.0001f);
    ASSERT_EQ(f.owner_id, nmo_engine_entity_parent(f.engine, child));
    fixture_end(&f);
}

TEST(engine_scene, malformed_initial_value_fails_start_without_changing_the_object)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    place(&f, f.owner_id, 50, 0);
    nmo_chunk_t *ic = nmo_chunk_create(nmo_document_internal_arena(f.document));
    ASSERT_NOT_NULL(ic);
    ic->class_id = NMO_CID_3DENTITY;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(ic));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(ic, CK_STATESAVE_3DENTITYNDATA));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(ic, 0));
    nmo_chunk_close(ic);
    nmo_object_id_t ids[] = {f.owner_id};
    nmo_chunk_t *ics[] = {ic};
    install_scene(&f, ids, ics, 1, NULL);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    ASSERT_NE(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_step(f.engine, 10));
    float world[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, f.owner_id, world));
    ASSERT_FLOAT_EQ(50, world[12], 0.0001f);
    fixture_end(&f);
}

TEST(engine_scene, saved_file_initial_values_restore_references_arrays_and_render_members)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t child = fixture_create(&f, NMO_CID_3DENTITY, "Child");
    nmo_object_id_t array = fixture_create(&f, NMO_CID_DATAARRAY, "Table");
    nmo_object_id_t camera = fixture_create(&f, NMO_CID_CAMERA, "Camera");
    nmo_object_id_t material = fixture_create(&f, NMO_CID_MATERIAL, "Material");
    nmo_object_id_t light = fixture_create(&f, NMO_CID_LIGHT, "Light");
    place(&f, f.owner_id, 50, 0);
    place(&f, child, 51, f.owner_id);
    place(&f, camera, 0, 0);
    place(&f, light, 0, 0);
    nmo_object_id_t ids[] = {f.owner_id, child, array, camera, material, light};
    nmo_chunk_t *ics[6] = {0};
    save_entity_ic(&f, f.owner_id, 3, 0, true, &ics[0]);
    save_entity_ic(&f, child, 4, f.owner_id, true, &ics[1]);
    nmo_dataarray_state_t table = *(nmo_dataarray_state_t *)fixture_state(&f, array);
    nmo_dataarray_column_format_t columns[] = {
        {.name = "Value", .type = CKARRAYTYPE_INT}, {.name = "Object", .type = CKARRAYTYPE_OBJECT},
    };
    nmo_dataarray_cell_t cells[2] = {0};
    cells[0].int_value = 7;
    cells[1].object_ref = nmo_ref_from_id(child);
    nmo_dataarray_row_t row = {.column_count = 2, .cells = cells};
    table.column_count = 2;
    table.column_formats = columns;
    table.row_count = 1;
    table.rows = &row;
    table.key_column = -1;
    save_ic(&f, NMO_CID_DATAARRAY, &table, &nmo_dataarray_vtable, &ics[2]);
    nmo_camera_state_t saved_camera = *(nmo_camera_state_t *)fixture_state(&f, camera);
    saved_camera.projection_type = CK_ORTHOGRAPHICPROJECTION;
    saved_camera.orthographic_zoom = 2.5f;
    saved_camera.near_plane = 2;
    saved_camera.far_plane = 333;
    save_ic(&f, NMO_CID_CAMERA, &saved_camera, &nmo_camera_vtable, &ics[3]);
    nmo_material_state_t *loaded_material = fixture_state(&f, material);
    nmo_color_from_argb32(0xff0000ffu, &loaded_material->diffuse);
    nmo_material_state_t saved_material = *loaded_material;
    nmo_color_from_argb32(0xffff0000u, &saved_material.diffuse);
    save_ic(&f, NMO_CID_MATERIAL, &saved_material, &nmo_material_vtable, &ics[4]);
    nmo_light_state_t *loaded_light = fixture_state(&f, light);
    loaded_light->flags &= ~NMO_LIGHT_FLAG_ACTIVE;
    nmo_light_state_t saved_light = *loaded_light;
    saved_light.flags |= NMO_LIGHT_FLAG_ACTIVE;
    saved_light.light_data.diffuse = (nmo_color_t){.r = 0, .g = 1, .b = 0, .a = 1};
    save_ic(&f, NMO_CID_LIGHT, &saved_light, &nmo_light_vtable, &ics[5]);
    install_scene(&f, ids, ics, 6, NULL);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    const char *path = NMO_TEST_SCRATCH_FILE("engine_scene_initial_values.cmo");
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(f.document, path, NULL, NULL));
    nmo_engine_destroy(f.engine);
    f.engine = NULL;
    nmo_document_release(f.document);
    f.document = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, path, NULL, &f.document));
    ASSERT_EQ(NMO_OK, nmo_engine_create(f.document, NULL, &f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    nmo_object_id_t owner_id = nmo_engine_object_named(f.engine, "Owner", NMO_CID_3DENTITY);
    nmo_object_id_t child_id = nmo_engine_object_named(f.engine, "Child", NMO_CID_3DENTITY);
    nmo_object_id_t table_id = nmo_engine_object_named(f.engine, "Table", NMO_CID_DATAARRAY);
    nmo_object_id_t material_id = nmo_engine_object_named(f.engine, "Material", NMO_CID_MATERIAL);
    ASSERT_TRUE(owner_id != 0 && child_id != 0 && table_id != 0 && material_id != 0);
    ASSERT_EQ(owner_id, nmo_engine_entity_parent(f.engine, child_id));
    float world[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, child_id, world));
    ASSERT_FLOAT_EQ(4, world[12], 0.0001f);
    ASSERT_EQ(1, nmo_engine_array_row_count(f.engine, table_id));
    nmo_engine_cell_t cell;
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, table_id, 0, 0, &cell));
    ASSERT_EQ(7u, cell.value);
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, table_id, 0, 1, &cell));
    ASSERT_EQ(child_id, cell.value);
    nmo_engine_material_t out_material;
    ASSERT_TRUE(nmo_engine_material(f.engine, material_id, &out_material));
    ASSERT_FLOAT_EQ(1, out_material.diffuse[0], 0.0001f);
    ASSERT_FLOAT_EQ(0, out_material.diffuse[2], 0.0001f);
    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_FLOAT_EQ(2, frame.near_plane, 0.0001f);
    ASSERT_FLOAT_EQ(333, frame.far_plane, 0.0001f);
    ASSERT_FLOAT_EQ(2.5f, frame.zoom, 0);
    ASSERT_TRUE(frame.orthographic);
    ASSERT_EQ(1, frame.light_count);
    ASSERT_FLOAT_EQ(0, frame.lights[0].color[0], 0.0001f);
    ASSERT_FLOAT_EQ(1, frame.lights[0].color[1], 0.0001f);
    nmo_object_t *source = nmo_object_repository_find_by_id(nmo_document_get_repository(f.document), table_id);
    ASSERT_NOT_NULL(source);
    ASSERT_EQ(0u, ((const nmo_dataarray_state_t *)nmo_object_get_state(source))->row_count);
    source = nmo_object_repository_find_by_id(nmo_document_get_repository(f.document), material_id);
    ASSERT_NOT_NULL(source);
    ASSERT_EQ(0xff0000ffu, nmo_material_color_argb(&((const nmo_material_state_t *)nmo_object_get_state(source))->diffuse));
    source = nmo_object_repository_find_by_id(nmo_document_get_repository(f.document), frame.camera);
    ASSERT_NOT_NULL(source);
    ASSERT_FLOAT_EQ(1, ((const nmo_camera_state_t *)nmo_object_get_state(source))->orthographic_zoom, 0);
    ASSERT_EQ(CK_PERSPECTIVEPROJECTION, ((const nmo_camera_state_t *)nmo_object_get_state(source))->projection_type);
    fixture_end(&f);
    remove(path);
}

static void exercise_legacy_attribute_initial_values(bool rewind)
{
    engine_fixture_t f;
    fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
    if (rewind) f.region_capacity = 2u * 1024u * 1024u;
#else
    (void)rewind;
#endif
    nmo_object_id_t group = fixture_create(&f, NMO_CID_GROUP, "Old Attribute Owner");
    ASSERT_TRUE(group != 0);
    nmo_manager_entry_create_options_t options = {
        .enabled = true, .attribute_type_guid = CKPGUID_INT, .has_flags = true,
        .category = "Initial State", .has_compatible_class_id = true, .compatible_class_id = NMO_CID_BEOBJECT,
    };
    uint32_t other = 0;
    ASSERT_EQ(NMO_OK, nmo_object_edit_ensure_attribute_manager_entry(
        nmo_script_edit_document_edit(f.tx), "Unrelated", &options, &other));

    nmo_object_id_t backing = 0, destination = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_OUT,
                                                   CKPGUID_INT, "Legacy Parameter", &backing));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                   CKPGUID_INT, "Legacy Destination", &destination));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, backing, destination));

    nmo_parameter_state_t value = {0};
    ASSERT_EQ(NMO_OK, nmo_parameter_vtable.create(&value, NULL, NULL));
    value.type_guid = CKPGUID_INT;
    value.mode = CKPARAM_MODE_BUFFER;
    value.has_state = true;
    const int32_t expected = 137;
    void *bytes = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&value.buffer_data, sizeof(expected), &bytes));
    memcpy(bytes, &expected, sizeof(expected));
    nmo_chunk_t *number = NULL, *reference = NULL;
    save_ic(&f, NMO_CID_PARAMETEROUT, &value, &nmo_parameter_vtable, &number);
    value.type_guid = CKPGUID_GROUP;
    value.mode = CKPARAM_MODE_OBJECT;
    value.object_ref = nmo_ref_from_id(group);
    save_ic(&f, NMO_CID_PARAMETEROUT, &value, &nmo_parameter_vtable, &reference);
    nmo_parameter_vtable.destroy(&value, NULL, NULL);

    nmo_beobject_state_t snapshot = {0};
    ASSERT_EQ(NMO_OK, nmo_beobject_vtable.create(&snapshot, NULL, NULL));
    snapshot.has_legacy_attributes = true;
    snapshot.legacy_attr_old_version = true;
    const nmo_beobject_legacy_attribute_t attributes[] = {
        {.name = "Old Number", .category = "Initial State", .parameter_guid = CKPGUID_INT,
         .parameter = nmo_ref_from_id(backing), .chunk = number},
        {.name = "Old Group", .category = "Initial State", .parameter_guid = CKPGUID_GROUP, .chunk = reference},
    };
    for (size_t i = 0; i < sizeof(attributes) / sizeof(attributes[0]); i++) {
        ASSERT_EQ(NMO_OK, nmo_array_append(&snapshot.legacy_attributes, &attributes[i]));
    }
    nmo_chunk_t *initial = NULL;
    save_ic(&f, NMO_CID_GROUP, &snapshot, &nmo_beobject_vtable, &initial);
    nmo_beobject_vtable.destroy(&snapshot, NULL, NULL);
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id, group};
    nmo_chunk_t *ics[] = {NULL, NULL, initial};
    install_scene(&f, ids, ics, 3, NULL);
    fixture_commit(&f, NULL);
    ASSERT_TRUE(nmo_engine_object_set_attribute(f.engine, group, (int32_t)other));
    ASSERT_EQ(1u, f.engine->attributes.types.count);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_EQ(3u, f.engine->attributes.types.count);

#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *root = rewind ? nmo_region_image_create(f.engine->runtime_region) : NULL;
    if (rewind) ASSERT_NOT_NULL(root);
#endif
    for (unsigned reset = 0; reset < 2; reset++) {
        const int32_t before = -1;
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, backing, &before, sizeof(before)));
        eng_restore_ic(f.engine, group);
        int32_t live = 0;
        read_value(&f, backing, &live, sizeof(live));
        ASSERT_EQ(expected, live);
        read_value(&f, destination, &live, sizeof(live));
        ASSERT_EQ(expected, live);
        ASSERT_EQ(3u, f.engine->attributes.types.count);
        ASSERT_TRUE(nmo_engine_object_has_attribute(f.engine, group, (int32_t)other));
        for (int32_t type = 1; type <= 2; type++) {
            const void *data = NULL;
            size_t size = 0;
            ASSERT_EQ(NMO_OK, nmo_engine_object_attribute_value(f.engine, group, type, &data, &size, NULL));
            ASSERT_EQ(sizeof(uint32_t), size);
            uint32_t actual = 0;
            memcpy(&actual, data, size);
            ASSERT_EQ(type == 1 ? (uint32_t)expected : group, actual);
            if (type == 2) ASSERT_TRUE(nmo_engine_object_remove_attribute(f.engine, group, type));
        }
#ifdef NMO_HAS_CHECKPOINTS
        if (rewind) {
            eng_remove_ic(&eng_current_scene(f.engine)->ics, group);
            ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, root));
        }
#endif
    }
#ifdef NMO_HAS_CHECKPOINTS
    if (rewind) nmo_region_image_destroy(root);
#endif
    fixture_end(&f);
}

TEST(engine_scene, legacy_attribute_initial_values_apply_inline_payloads_on_each_reset)
{
    exercise_legacy_attribute_initial_values(false);
#ifdef NMO_HAS_CHECKPOINTS
    exercise_legacy_attribute_initial_values(true);
#endif
}

static int record_saved_behavior_read(nmo_engine_block_t *block, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_READSTATE) {
        unsigned *reads = nmo_engine_block_user_data(block);
        ++*reads;
    }
    return NMO_ENGINE_BR_OK;
}

TEST(engine_scene, file_saved_behavior_ic_restores_locals_and_sends_readstate)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const nmo_guid_t guid = NMO_GUID(0x302561c4, 0x0d282980);
    nmo_object_id_t child = fixture_block(&f, guid, "Observer");
    nmo_object_id_t local = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                   CKPGUID_INT, "Saved Local", &local));
    const int32_t live = 9, saved = 3;
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(f.tx, local, (const uint8_t *)&live, sizeof(live)));
    nmo_behavior_state_t snapshot = {0};
    nmo_parameterlocal_state_t saved_local = {0};
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(&snapshot, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_parameterlocal_vtable.create(&saved_local, NULL, NULL));
    saved_local.base.type_guid = CKPGUID_INT;
    saved_local.base.mode = CKPARAM_MODE_BUFFER;
    saved_local.base.has_state = true;
    void *bytes = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&saved_local.base.buffer_data, sizeof(saved), &bytes));
    memcpy(bytes, &saved, sizeof(saved));
    nmo_chunk_t *local_ic = NULL, *child_ic = NULL, *script_ic = NULL;
    save_ic(&f, NMO_CID_PARAMETERLOCAL, &saved_local, &nmo_parameterlocal_vtable, &local_ic);
    save_ic(&f, NMO_CID_BEHAVIOR, fixture_state(&f, child), &nmo_behavior_vtable, &child_ic);
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&snapshot.sub_behaviors, child, child_ic));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&snapshot.local_parameters, local, local_ic));
    save_ic(&f, NMO_CID_BEHAVIOR, &snapshot, &nmo_behavior_vtable, &script_ic);
    nmo_parameterlocal_vtable.destroy(&saved_local, NULL, NULL);
    nmo_behavior_vtable.destroy(&snapshot, NULL, NULL);
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {NULL, script_ic};
    install_scene_with_flags(&f, ids, ics, 2, NULL,
                             CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET);
    fixture_commit(&f, NULL);
    const char *path = NMO_TEST_SCRATCH_FILE("engine_scene_behavior_ic.cmo");
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(f.document, path, NULL, NULL));
    nmo_engine_destroy(f.engine);
    nmo_document_release(f.document);
    f.engine = NULL;
    f.document = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, path, NULL, &f.document));
    ASSERT_EQ(NMO_OK, nmo_engine_create(f.document, NULL, &f.engine));
    local = nmo_engine_object_named(f.engine, "Saved Local", NMO_CID_PARAMETERLOCAL);
    ASSERT_TRUE(local != 0);
    unsigned reads = 0;
    const nmo_engine_block_desc_t desc = {.guid = guid, .name = "Observer",
        .callback = record_saved_behavior_read, .user_data = &reads};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_configure_block_callback(f.engine, guid, NMO_ENGINE_CB_READSTATE, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    int32_t value = 0;
    read_value(&f, local, &value, sizeof(value));
    ASSERT_EQ(saved, value);
    ASSERT_EQ(2u, reads); /* Reset and the subsequent forced launch each restore the saved state. */
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local, &live, sizeof(live)));
    eng_launch_level_scene(f.engine, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT, CK_SCENEOBJECTRESET_SCENEDEFAULT);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    read_value(&f, local, &value, sizeof(value));
    ASSERT_EQ(saved, value);
    ASSERT_EQ(3u, reads);
    fixture_end(&f);
    remove(path);
}

TEST(engine_scene, runtime_behavior_snapshot_restores_local_flags_and_leaves_block_storage)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const nmo_guid_t guid = NMO_GUID(0x302561c4, 0x0d282980);
    nmo_object_id_t observer = fixture_block(&f, guid, "Observer");
    nmo_object_id_t local = 0, child_local = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Saved Graph Value", &local));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, observer, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Live Block Value", &child_local));
    fixture_commit(&f, NULL);
    unsigned reads = 0;
    const nmo_engine_block_desc_t desc = {.guid = guid, .name = "Snapshot observer",
        .callback = record_saved_behavior_read, .user_data = &reads};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_configure_block_callback(f.engine, guid, NMO_ENGINE_CB_READSTATE, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    const int32_t before = 17, after = 39;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local, &before, sizeof(before)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, child_local, &before, sizeof(before)));
    eng_param_t *parameter = eng_live_value_parameter(f.engine, local);
    ASSERT_NOT_NULL(parameter);
    parameter->setting = true;
    uint32_t saved = eng_save_state(f.engine, f.script_id, 0);
    ASSERT_TRUE(saved != 0);
    ASSERT_EQ(0u, reads);

    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local, &after, sizeof(after)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, child_local, &after, sizeof(after)));
    parameter->setting = false;
    parameter->disabled = true;
    parameter->message_delete_after_use = true;
    ASSERT_TRUE(eng_read_state(f.engine, f.script_id, saved));
    ASSERT_EQ(1u, reads);
    ASSERT_TRUE(parameter->setting);
    ASSERT_FALSE(parameter->disabled);
    ASSERT_FALSE(parameter->message_delete_after_use);
    int32_t actual = 0;
    read_value(&f, local, &actual, sizeof(actual));
    ASSERT_EQ(before, actual);
    read_value(&f, child_local, &actual, sizeof(actual));
    ASSERT_EQ(after, actual);
    fixture_end(&f);
}

typedef struct running_save_log {
    unsigned events[8];
    size_t count;
    int32_t captured;
    nmo_object_id_t local;
    bool reject_open, reject_capture;
} running_save_log_t;

static void running_save_pre(nmo_engine_t *engine, void *state)
{
    (void)engine;
    running_save_log_t *log = *(running_save_log_t **)state;
    log->events[log->count++] = 1;
}

static void running_save_data(nmo_engine_t *engine, void *state)
{
    (void)engine;
    running_save_log_t *log = *(running_save_log_t **)state;
    log->events[log->count++] = 6;
}

static void running_save_post(nmo_engine_t *engine, void *state)
{
    (void)engine;
    running_save_log_t *log = *(running_save_log_t **)state;
    log->events[log->count++] = 8;
}

static int running_save_block(nmo_engine_block_t *block, uint32_t message)
{
    running_save_log_t *log = nmo_engine_block_user_data(block);
    bool prepare = message == NMO_ENGINE_MSG_PRESAVE;
    log->events[log->count++] = prepare ? 3 : 5;
    int32_t value = prepare ? 23 : 17;
    nmo_engine_set_param_value(nmo_engine_block_engine(block), log->local, &value, sizeof(value));
    return NMO_ENGINE_BR_OK;
}

static nmo_status_t running_save_open(const nmo_engine_t *engine, void *user)
{
    (void)engine;
    running_save_log_t *log = user;
    log->events[log->count++] = 2;
    return log->reject_open ? NMO_ERR_CANT_OPEN_FILE : NMO_OK;
}

static nmo_status_t running_save_capture(const nmo_engine_t *engine, void *user)
{
    running_save_log_t *log = user;
    log->events[log->count++] = 4;
    if (log->reject_capture) return NMO_ERR_NOMEM;
    const void *data = NULL;
    size_t size = 0;
    nmo_status_t status = nmo_engine_param_value(engine, log->local, &data, &size, NULL);
    if (status != NMO_OK) return status;
    if (size != sizeof(log->captured)) return NMO_ERR_INVALID_STATE;
    memcpy(&log->captured, data, size);
    return NMO_OK;
}

static nmo_status_t running_save_write(const nmo_engine_t *engine, void *user)
{
    running_save_log_t *log = user;
    log->events[log->count++] = 7;
    const void *data = NULL;
    size_t size = 0;
    nmo_status_t status = nmo_engine_param_value(engine, log->local, &data, &size, NULL);
    if (status != NMO_OK) return status;
    int32_t value = 0;
    if (size != sizeof(value)) return NMO_ERR_INVALID_STATE;
    memcpy(&value, data, size);
    return value == 17 && log->captured == 23 ? NMO_OK : NMO_ERR_VALIDATION_FAILED;
}

TEST(engine_scene, runtime_save_brackets_capture_with_behavior_callbacks_and_manager_phases)
{
    engine_fixture_t f;
    fixture_begin(&f);
    running_save_log_t log = {0};
    const nmo_guid_t guid = NMO_GUID(0x302561c4, 0x0d282980);
    ASSERT_TRUE(fixture_block(&f, guid, "Save Observer") != 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Value", &log.local));
    fixture_commit(&f, NULL);
    const nmo_engine_block_desc_t block = {.guid = guid, .name = "Save Observer",
        .callback = running_save_block, .user_data = &log};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &block));
    ASSERT_EQ(NMO_OK, nmo_engine_configure_block_callback(f.engine, guid,
        NMO_ENGINE_CB_PRESAVE | NMO_ENGINE_CB_POSTSAVE, NULL));
    const eng_manager_desc_t manager = {.name = "Save Manager", .guid = NMO_GUID_INIT(0x35427b91, 0x723451c1),
        .state_size = sizeof(running_save_log_t *), .pre_save = running_save_pre,
        .save_data = running_save_data, .post_save = running_save_post};
    void *state = NULL;
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &manager, &state));
    *(running_save_log_t **)state = &log;
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    const nmo_engine_save_callbacks_t writer = {running_save_open, running_save_capture,
                                                running_save_write, &log};
    log.reject_open = true;
    ASSERT_EQ(NMO_ERR_CANT_OPEN_FILE, nmo_engine_save(f.engine, &writer));
    const unsigned open_error[] = {1, 2, 8};
    ASSERT_EQ(sizeof(open_error) / sizeof(*open_error), log.count);
    ASSERT_EQ(0, memcmp(open_error, log.events, sizeof(open_error)));

    log.count = 0;
    log.reject_open = false;
    log.reject_capture = true;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_engine_save(f.engine, &writer));
    const unsigned capture_error[] = {1, 2, 3, 4, 5, 8};
    ASSERT_EQ(sizeof(capture_error) / sizeof(*capture_error), log.count);
    ASSERT_EQ(0, memcmp(capture_error, log.events, sizeof(capture_error)));

    log.count = 0;
    log.reject_capture = false;
    ASSERT_EQ(NMO_OK, nmo_engine_save(f.engine, &writer));
    const unsigned success[] = {1, 2, 3, 4, 5, 6, 7, 8};
    ASSERT_EQ(sizeof(success) / sizeof(*success), log.count);
    ASSERT_EQ(0, memcmp(success, log.events, sizeof(success)));
    fixture_end(&f);
}

#ifdef NMO_HAS_CHECKPOINTS
TEST(engine_scene, checkpoints_restore_nested_behavior_saves_and_scene_initial_conditions)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 2u * 1024u * 1024u;
    ASSERT_TRUE(fixture_block(&f, NMO_GUID(0x302561c4, 0x0d282980), "Child") != 0);
    nmo_object_id_t local = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Saved", &local));
    fixture_commit(&f, NULL);
    nmo_engine_t *engine = f.engine;
    ASSERT_EQ(NMO_OK, nmo_engine_start(engine, NMO_ENGINE_START_NONE));
    uint32_t handle = 0;
    nmo_region_image_t *frames[2];
    for (int32_t i = 0; i < 2; i++) {
        int32_t saved = 10 + i, initial = 20 + i, live = 30 + i;
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(engine, local, &saved, sizeof(saved)));
        uint32_t next = eng_save_state(engine, f.script_id, handle);
        ASSERT_TRUE(next != 0 && (i == 0 || next == handle));
        handle = next;
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(engine, local, &initial, sizeof(initial)));
        ASSERT_TRUE(eng_capture_scene_ic(engine, eng_current_scene(engine), f.script_id));
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(engine, local, &live, sizeof(live)));
        frames[i] = nmo_region_image_create(engine->runtime_region);
        ASSERT_NOT_NULL(frames[i]);
    }
    for (int pass = 0; pass < 4; pass++) {
        int i = pass % 2;
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(engine->runtime_region, frames[i]));
        int32_t value = 0;
        read_value(&f, local, &value, sizeof(value));
        ASSERT_EQ(30 + i, value);
        ASSERT_TRUE(eng_read_state(engine, f.script_id, handle));
        read_value(&f, local, &value, sizeof(value));
        ASSERT_EQ(10 + i, value);
        eng_restore_ic(engine, f.script_id);
        read_value(&f, local, &value, sizeof(value));
        ASSERT_EQ(20 + i, value);
        eng_remove_ic(&eng_current_scene(engine)->ics, f.script_id);
        ASSERT_EQ(handle, eng_save_state(engine, f.script_id, handle));
    }
    nmo_region_image_destroy(frames[0]);
    nmo_region_image_destroy(frames[1]);
    fixture_end(&f);
}
#endif

static void populate_saved_synchros(engine_fixture_t *f, nmo_object_id_t waiter_a,
                                    nmo_object_id_t waiter_b, nmo_object_id_t *out_synchro,
                                    nmo_object_id_t *out_section, nmo_object_id_t *out_state)
{
    nmo_object_id_t synchro_id = fixture_create(f, NMO_CID_SYNCHRO, "Synchro");
    nmo_object_id_t section_id = fixture_create(f, NMO_CID_CRITICALSECTION, "Section");
    nmo_object_id_t state_id = fixture_create(f, NMO_CID_STATE, "State");
    ASSERT_TRUE(synchro_id != 0 && section_id != 0 && state_id != 0);

    nmo_synchro_state_t *synchro = fixture_state(f, synchro_id);
    nmo_criticalsection_state_t *section = fixture_state(f, section_id);
    nmo_state_state_t *state = fixture_state(f, state_id);
    ASSERT_TRUE(synchro != NULL && section != NULL && state != NULL);

    synchro->max_waiters = 2;
    nmo_ref_t ref_a = nmo_ref_from_id(waiter_a);
    nmo_ref_t ref_b = nmo_ref_from_id(waiter_b);
    ASSERT_EQ(NMO_OK, nmo_array_append(&synchro->arrived_ids, &ref_a));
    ASSERT_EQ(NMO_OK, nmo_array_append(&synchro->passed_ids, &ref_b));
    section->object_in_section = ref_a;
    state->event_flag = 1;

    *out_synchro = synchro_id;
    *out_section = section_id;
    *out_state = state_id;
}

TEST(engine_scene, start_clears_saved_synchro_state_without_eager_materialization)
{
    for (int mode = 0; mode < 2; mode++) {
        bool with_scene = mode == 0;
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t other = fixture_create(&f, NMO_CID_3DENTITY, "Other");
        ASSERT_TRUE(other != 0);
        nmo_object_id_t synchro_id = 0, section_id = 0, state_id = 0;
        populate_saved_synchros(&f, f.owner_id, other, &synchro_id, &section_id, &state_id);
        if (with_scene) {
            const nmo_object_id_t ids[] = {f.owner_id, other, f.script_id};
            nmo_chunk_t *ics[] = {NULL, NULL, NULL};
            install_scene(&f, ids, ics, 3, NULL);
        }
        fixture_commit(&f, NULL);

        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, with_scene ? NMO_ENGINE_START_SCENE_DEFAULT
                                                                : NMO_ENGINE_START_ALL));
        ASSERT_EQ(0u, eng_synchro_count(f.engine));

        const nmo_synchro_state_t *doc_synchro = fixture_file_state(f.engine, synchro_id);
        const nmo_criticalsection_state_t *doc_section = fixture_file_state(f.engine, section_id);
        const nmo_state_state_t *doc_state = fixture_file_state(f.engine, state_id);
        ASSERT_TRUE(doc_synchro != NULL && doc_section != NULL && doc_state != NULL);
        ASSERT_EQ(1u, doc_synchro->arrived_ids.count);
        ASSERT_EQ(1u, doc_synchro->passed_ids.count);
        ASSERT_EQ(f.owner_id, nmo_ref_runtime_id(&doc_section->object_in_section));
        ASSERT_EQ(1, doc_state->event_flag);

        const nmo_object_id_t src_ids[] = {synchro_id, section_id, state_id};
        nmo_object_id_t copies[3] = {0};
        ASSERT_EQ(NMO_OK, eng_copy_objects(f.engine, src_ids, 3, NULL, false, false, copies));
        ASSERT_EQ(0u, eng_synchro_count(f.engine));

        for (int set = 0; set < 2; set++) {
            nmo_object_id_t s_id = set == 0 ? synchro_id : copies[0];
            nmo_object_id_t c_id = set == 0 ? section_id : copies[1];
            nmo_object_id_t g_id = set == 0 ? state_id : copies[2];
            eng_synchro_t *s = eng_synchro(f.engine, s_id);
            eng_synchro_t *c = eng_synchro(f.engine, c_id);
            bool active = true;
            ASSERT_TRUE(s != NULL && c != NULL);
            ASSERT_EQ(2, s->max_waiters);
            ASSERT_EQ(0u, s->arrived.count);
            ASSERT_EQ(0u, s->passed.count);
            ASSERT_EQ(0u, c->in_section);
            ASSERT_TRUE(nmo_engine_global_state(f.engine, g_id, &active));
            ASSERT_FALSE(active);
        }

        eng_synchro_t *s = eng_synchro(f.engine, synchro_id);
        eng_synchro_t *c = eng_synchro(f.engine, section_id);
        ASSERT_FALSE(eng_rendezvous_pass(f.engine, s, f.owner_id));
        ASSERT_EQ(1u, s->arrived.count);
        ASSERT_TRUE(eng_rendezvous_pass(f.engine, s, other));
        ASSERT_EQ(1u, s->passed.count);
        ASSERT_TRUE(eng_rendezvous_pass(f.engine, s, f.owner_id));
        ASSERT_EQ(0u, s->arrived.count);
        ASSERT_EQ(0u, s->passed.count);
        ASSERT_TRUE(eng_critical_enter(c, f.owner_id));
        ASSERT_EQ(f.owner_id, c->in_section);
        fixture_end(&f);
    }
}

typedef struct synchro_reset_observer {
    nmo_object_id_t synchro_id;
    nmo_object_id_t section_id;
    nmo_object_id_t state_id;
    nmo_object_id_t actor;
    unsigned behavior_resets;
    unsigned post_resets;
    bool mutate_failed;
    int32_t observed_waiters;
    size_t observed_arrived;
    size_t observed_passed;
    nmo_object_id_t observed_in_section;
    bool observed_state_active;
} synchro_reset_observer_t;

static int synchro_reset_mutator_cb(nmo_engine_block_t *block, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_RESET) {
        synchro_reset_observer_t *obs = nmo_engine_block_user_data(block);
        obs->behavior_resets++;
        eng_synchro_t *s = eng_synchro(block->engine, obs->synchro_id);
        eng_synchro_t *c = eng_synchro(block->engine, obs->section_id);
        if (s == NULL || c == NULL ||
            eng_rendezvous_pass(block->engine, s, obs->actor) ||
            !eng_critical_enter(c, obs->actor) ||
            !nmo_engine_set_global_state(block->engine, obs->state_id, true)) {
            obs->mutate_failed = true;
        }
    }
    return NMO_ENGINE_BR_OK;
}

static void synchro_reset_post_reset_hook(nmo_engine_t *engine, void *state)
{
    synchro_reset_observer_t *obs = *(synchro_reset_observer_t **)state;
    obs->post_resets++;
    const eng_synchro_t *s = eng_synchro(engine, obs->synchro_id);
    const eng_synchro_t *c = eng_synchro(engine, obs->section_id);
    bool active = true;
    ASSERT_TRUE(s != NULL && c != NULL);
    ASSERT_TRUE(nmo_engine_global_state(engine, obs->state_id, &active));
    obs->observed_waiters = s->max_waiters;
    obs->observed_arrived = s->arrived.count;
    obs->observed_passed = s->passed.count;
    obs->observed_in_section = c->in_section;
    obs->observed_state_active = active;
}

TEST(engine_scene, start_and_reset_clear_synchro_objects_after_behavior_reset_and_before_post_reset)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t synchro_id = fixture_create(&f, NMO_CID_SYNCHRO, "Synchro");
    nmo_object_id_t section_id = fixture_create(&f, NMO_CID_CRITICALSECTION, "Section");
    nmo_object_id_t state_id = fixture_create(&f, NMO_CID_STATE, "State");
    ASSERT_TRUE(synchro_id != 0 && section_id != 0 && state_id != 0);
    nmo_synchro_state_t *synchro = fixture_state(&f, synchro_id);
    ASSERT_NOT_NULL(synchro);
    synchro->max_waiters = 2;

    const nmo_guid_t guid = NMO_GUID(0x302561c4, 0x0d282980);
    nmo_object_id_t child = fixture_block(&f, guid, "Synchro Mutator");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, child, 0), 0);
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {NULL, NULL};
    install_scene(&f, ids, ics, 2, NULL);
    fixture_commit(&f, NULL);

    synchro_reset_observer_t obs = {
        .synchro_id = synchro_id,
        .section_id = section_id,
        .state_id = state_id,
        .actor = f.owner_id,
    };
    const nmo_engine_block_desc_t block = {
        .guid = guid,
        .name = "Synchro Mutator",
        .function = finish_function,
        .callback = synchro_reset_mutator_cb,
        .user_data = &obs,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &block));
    const eng_manager_desc_t observer_mgr = {
        .name = "Synchro Reset Observer",
        .state_size = sizeof(synchro_reset_observer_t *),
        .post_reset = synchro_reset_post_reset_hook,
    };
    void *mgr_state = NULL;
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &observer_mgr, &mgr_state));
    *(synchro_reset_observer_t **)mgr_state = &obs;

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_FALSE(obs.mutate_failed);
    ASSERT_EQ(1u, obs.behavior_resets);
    ASSERT_EQ(1u, obs.post_resets);
    ASSERT_EQ(2, obs.observed_waiters);
    ASSERT_EQ(0u, obs.observed_arrived);
    ASSERT_EQ(0u, obs.observed_passed);
    ASSERT_EQ(0u, obs.observed_in_section);
    ASSERT_FALSE(obs.observed_state_active);

    ASSERT_EQ(NMO_OK, nmo_engine_reset(f.engine));
    ASSERT_FALSE(obs.mutate_failed);
    ASSERT_EQ(2u, obs.behavior_resets);
    ASSERT_EQ(2u, obs.post_resets);
    ASSERT_EQ(2, obs.observed_waiters);
    ASSERT_EQ(0u, obs.observed_arrived);
    ASSERT_EQ(0u, obs.observed_passed);
    ASSERT_EQ(0u, obs.observed_in_section);
    ASSERT_FALSE(obs.observed_state_active);

    nmo_engine_destroy_object(f.engine, synchro_id);
    nmo_engine_destroy_object(f.engine, section_id);
    nmo_engine_destroy_object(f.engine, state_id);
    ASSERT_NULL(eng_synchro(f.engine, synchro_id));
    ASSERT_NULL(eng_synchro(f.engine, section_id));
    ASSERT_NULL(eng_synchro(f.engine, state_id));
    bool active = true;
    ASSERT_FALSE(nmo_engine_global_state(f.engine, state_id, &active));
    fixture_end(&f);
}

static const char *resolve_scene_test_asset(void *user_data, const char *name)
{
    (void)name;
    return (const char *)user_data;
}

TEST(engine_scene, reset_clears_lazy_loaded_and_cached_synchros_and_respects_checkpoints)
{
    const char *path = NMO_TEST_SCRATCH_FILE("engine_scene_loaded_synchros.cmo");
    engine_fixture_t ext;
    fixture_begin_document(&ext);
    nmo_object_id_t ext_actor_a = fixture_create(&ext, NMO_CID_3DENTITY, "ExtActorA");
    nmo_object_id_t ext_actor_b = fixture_create(&ext, NMO_CID_3DENTITY, "ExtActorB");
    ASSERT_TRUE(ext_actor_a != 0 && ext_actor_b != 0);
    nmo_object_id_t ext_synchro_src = 0, ext_section_src = 0, ext_state_src = 0;
    populate_saved_synchros(&ext, ext_actor_a, ext_actor_b, &ext_synchro_src,
                            &ext_section_src, &ext_state_src);
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(ext.document, path, NULL, NULL));
    fixture_end(&ext);

    engine_fixture_t f;
    fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 4u * 1024u * 1024u;
#endif
    nmo_object_id_t host_synchro = fixture_create(&f, NMO_CID_SYNCHRO, "HostSynchro");
    nmo_object_id_t host_section = fixture_create(&f, NMO_CID_CRITICALSECTION, "HostSection");
    nmo_object_id_t host_state = fixture_create(&f, NMO_CID_STATE, "HostState");
    ASSERT_TRUE(host_synchro != 0 && host_section != 0 && host_state != 0);
    nmo_synchro_state_t *hs = fixture_state(&f, host_synchro);
    ASSERT_NOT_NULL(hs);
    hs->max_waiters = 2;
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {NULL, NULL};
    install_scene(&f, ids, ics, 2, NULL);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    eng_synchro_t *cached_synchro = eng_synchro(f.engine, host_synchro);
    eng_synchro_t *cached_section = eng_synchro(f.engine, host_section);
    ASSERT_TRUE(cached_synchro != NULL && cached_section != NULL);
    ASSERT_FALSE(eng_rendezvous_pass(f.engine, cached_synchro, f.owner_id));
    ASSERT_TRUE(eng_critical_enter(cached_section, f.owner_id));
    ASSERT_TRUE(nmo_engine_set_global_state(f.engine, host_state, true));
    ASSERT_EQ(3u, eng_synchro_count(f.engine));

    nmo_engine_set_file_resolver(f.engine, resolve_scene_test_asset, (void *)path);
    int32_t file = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_load(f.engine, "engine_scene_loaded_synchros.cmo", false, &file));
    nmo_object_id_t loaded_actor_a = nmo_engine_object_named(f.engine, "ExtActorA", NMO_CID_3DENTITY);
    nmo_object_id_t loaded_synchro = nmo_engine_object_named(f.engine, "Synchro", NMO_CID_SYNCHRO);
    nmo_object_id_t loaded_section = nmo_engine_object_named(f.engine, "Section", NMO_CID_CRITICALSECTION);
    nmo_object_id_t loaded_state = nmo_engine_object_named(f.engine, "State", NMO_CID_STATE);
    ASSERT_TRUE(loaded_actor_a != 0 && loaded_synchro != 0 &&
                loaded_section != 0 && loaded_state != 0);
    ASSERT_EQ(3u, eng_synchro_count(f.engine));

#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *before_reset = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(before_reset);
#endif

    ASSERT_EQ(NMO_OK, nmo_engine_reset(f.engine));
    ASSERT_EQ(3u, eng_synchro_count(f.engine));

    cached_synchro = eng_synchro(f.engine, host_synchro);
    cached_section = eng_synchro(f.engine, host_section);
    bool active = true;
    ASSERT_EQ(2, cached_synchro->max_waiters);
    ASSERT_EQ(0u, cached_synchro->arrived.count);
    ASSERT_EQ(0u, cached_synchro->passed.count);
    ASSERT_EQ(0u, cached_section->in_section);
    ASSERT_TRUE(nmo_engine_global_state(f.engine, host_state, &active));
    ASSERT_FALSE(active);

    eng_synchro_t *ls = eng_synchro(f.engine, loaded_synchro);
    eng_synchro_t *lc = eng_synchro(f.engine, loaded_section);
    ASSERT_TRUE(ls != NULL && lc != NULL);
    ASSERT_EQ(2, ls->max_waiters);
    ASSERT_EQ(0u, ls->arrived.count);
    ASSERT_EQ(0u, ls->passed.count);
    ASSERT_EQ(0u, lc->in_section);
    active = true;
    ASSERT_TRUE(nmo_engine_global_state(f.engine, loaded_state, &active));
    ASSERT_FALSE(active);

#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, before_reset));
    ASSERT_EQ(3u, eng_synchro_count(f.engine));

    cached_synchro = eng_synchro(f.engine, host_synchro);
    cached_section = eng_synchro(f.engine, host_section);
    ASSERT_EQ(1u, cached_synchro->arrived.count);
    ASSERT_EQ(f.owner_id, NMO_ARRAY_DATA(nmo_object_id_t, &cached_synchro->arrived)[0]);
    ASSERT_EQ(f.owner_id, cached_section->in_section);
    active = false;
    ASSERT_TRUE(nmo_engine_global_state(f.engine, host_state, &active));
    ASSERT_TRUE(active);

    ls = eng_synchro(f.engine, loaded_synchro);
    lc = eng_synchro(f.engine, loaded_section);
    ASSERT_TRUE(ls != NULL && lc != NULL);
    ASSERT_EQ(2, ls->max_waiters);
    ASSERT_EQ(1u, ls->arrived.count);
    ASSERT_EQ(loaded_actor_a, NMO_ARRAY_DATA(nmo_object_id_t, &ls->arrived)[0]);
    ASSERT_EQ(1u, ls->passed.count);
    ASSERT_EQ(loaded_actor_a, lc->in_section);
    active = false;
    ASSERT_TRUE(nmo_engine_global_state(f.engine, loaded_state, &active));
    ASSERT_TRUE(active);
    nmo_region_image_destroy(before_reset);
#endif
    fixture_end(&f);
    remove(path);
}

typedef struct shutdown_on_reset_log {
    unsigned resets;
    unsigned behavior_resets;
    unsigned post_resets;
} shutdown_on_reset_log_t;

static void shutdown_in_reset_hook(nmo_engine_t *engine, void *state)
{
    shutdown_on_reset_log_t *log = *(shutdown_on_reset_log_t **)state;
    log->resets++;
    nmo_engine_destroy(engine);
}

static void record_unexpected_post_reset_hook(nmo_engine_t *engine, void *state)
{
    (void)engine;
    shutdown_on_reset_log_t *log = *(shutdown_on_reset_log_t **)state;
    log->post_resets++;
}

static int record_unexpected_behavior_reset(nmo_engine_block_t *block, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_RESET) {
        shutdown_on_reset_log_t *log = nmo_engine_block_user_data(block);
        log->behavior_resets++;
    }
    return NMO_ENGINE_BR_OK;
}

TEST(engine_scene, start_aborts_reset_sequence_when_callback_requests_shutdown)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const nmo_guid_t guid = NMO_GUID(0x302561c4, 0x0d282980);
    nmo_object_id_t child = fixture_block(&f, guid, "Observer");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, child, 0), 0);
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {NULL, NULL};
    install_scene(&f, ids, ics, 2, NULL);
    fixture_commit(&f, NULL);

    shutdown_on_reset_log_t log = {0};
    const nmo_engine_block_desc_t block = {
        .guid = guid,
        .name = "Observer",
        .function = finish_function,
        .callback = record_unexpected_behavior_reset,
        .user_data = &log,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &block));
    const eng_manager_desc_t shutdown_mgr = {
        .name = "Shutdown On Reset",
        .state_size = sizeof(shutdown_on_reset_log_t *),
        .reset = shutdown_in_reset_hook,
        .post_reset = record_unexpected_post_reset_hook,
    };
    void *mgr_state = NULL;
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &shutdown_mgr, &mgr_state));
    *(shutdown_on_reset_log_t **)mgr_state = &log;

    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_EQ(1u, log.resets);
    ASSERT_EQ(0u, log.behavior_resets);
    ASSERT_EQ(0u, log.post_resets);
    fixture_end(&f);
}

static void *fail_scene_alloc(void *user, size_t size, size_t alignment)
{
    (void)user;
    (void)size;
    (void)alignment;
    return NULL;
}

static void fail_scene_free(void *user, void *ptr)
{
    (void)user;
    (void)ptr;
}

TEST(engine_scene, start_and_reset_propagate_object_listing_oom)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const nmo_guid_t guid = NMO_GUID(0x302561c4, 0x0d282980);
    nmo_object_id_t child = fixture_block(&f, guid, "Noop");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, child, 0), 0);
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {NULL, NULL};
    install_scene(&f, ids, ics, 2, NULL);
    fixture_commit(&f, NULL);

    nmo_allocator_t fail_allocator = {.alloc = fail_scene_alloc, .free = fail_scene_free};
    nmo_allocator_t *saved_storage = f.engine->world_allocator;
    uint32_t obj_count = 0;
    eng_object_t *objs = eng_beobjects_slice(f.engine, &obj_count);
    ASSERT_NULL(f.engine->listed.data);
    ASSERT_TRUE(obj_count > 0u);

    f.engine->world_allocator = &fail_allocator;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_FALSE(f.engine->started);

    f.engine->world_allocator = saved_storage;
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_TRUE(f.engine->started);
    ASSERT_TRUE(f.engine->listed.count > 0u);

    nmo_array_dispose(&f.engine->listed);
    f.engine->listed.data = NULL;
    f.engine->listed.count = 0;
    f.engine->listed.capacity = 0;
    objs = eng_beobjects_slice(f.engine, &obj_count);
    for (uint32_t i = 0; i < obj_count; ++i) {
        objs[i].listed = false;
    }

    f.engine->world_allocator = &fail_allocator;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_engine_reset(f.engine));
    ASSERT_EQ(0u, f.engine->listed.count);

    f.engine->world_allocator = saved_storage;
    ASSERT_EQ(NMO_OK, nmo_engine_reset(f.engine));
    ASSERT_TRUE(f.engine->listed.count > 0u);
    fixture_end(&f);
}

static void cycle_output_name(uint32_t index, char *buf, size_t cap)
{
    snprintf(buf, cap, "Out%u", index);
}

TEST(engine_scene, recycled_index_slices_hold_steady_watermark_across_edits)
{
    engine_fixture_t f;
    fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 4u * 1024u * 1024u;
#endif
    nmo_guid_t guid = NMO_GUID(0x302561c4, 0x0d282980);
    nmo_object_id_t blk_id = fixture_block(&f, guid, "PortRecycler");
    nmo_object_id_t other_owner = fixture_create(&f, NMO_CID_3DENTITY, "AltOwner");
    ASSERT_TRUE(blk_id != 0 && other_owner != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, blk_id, 0), 0);
    fixture_commit(&f, NULL);

    nmo_engine_block_desc_t desc = {guid, "PortRecycler", finish_function, NULL, NULL};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    int32_t node_idx = eng_map_get(&f.engine->node_map, blk_id);
    int32_t script_idx = eng_map_get(&f.engine->node_map, f.script_id);
    ASSERT_TRUE(node_idx >= 0 && script_idx >= 0);
    nmo_engine_block_t block = {f.engine, node_idx};

    const char *one_in[] = {"In0"};
    const char *two_in[] = {"In0", "In1"};
    const char *one_out[] = {"Out0"};
    const char *two_out[] = {"Out0", "Out1"};
    nmo_engine_block_output_parameter_t metrics[2] = {
        {.name = "M0", .type = CKPGUID_INT},
        {.name = "M1", .type = CKPGUID_FLOAT},
    };

    /* Warm up delayed-link growth, port replacements, and script attachment migrations */
    for (int i = 0; i < 40; i++) {
        ASSERT_TRUE(eng_append_delayed_link(f.engine, &NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[script_idx], 0));
    }
    for (int round = 0; round < 30; round++) {
        ASSERT_TRUE(nmo_engine_block_replace_ports(
            &block,
            (round & 1) ? one_in : two_in, (round & 1) ? 1u : 2u, (uint32_t)nmo_engine_block_input_count(&block),
            (round & 1) ? one_out : two_out, (round & 1) ? 1u : 2u, (uint32_t)nmo_engine_block_output_count(&block),
            (round & 1) ? NULL : metrics, (round & 1) ? 0u : 2u,
            (uint32_t)nmo_engine_block_output_parameter_count(&block)));
        ASSERT_TRUE(nmo_engine_block_replace_outputs(&block, (round & 1) ? 3u : 1u, cycle_output_name));
        ASSERT_TRUE(eng_attach_script(f.engine, f.script_id, (round & 1) ? f.owner_id : other_owner));
    }

    size_t warmup_count = f.engine->indexes.count;

#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *snap = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(snap);
#endif

    for (int round = 0; round < 40; round++) {
        ASSERT_TRUE(nmo_engine_block_replace_ports(
            &block,
            (round & 1) ? one_in : two_in, (round & 1) ? 1u : 2u, (uint32_t)nmo_engine_block_input_count(&block),
            (round & 1) ? one_out : two_out, (round & 1) ? 1u : 2u, (uint32_t)nmo_engine_block_output_count(&block),
            (round & 1) ? NULL : metrics, (round & 1) ? 0u : 2u,
            (uint32_t)nmo_engine_block_output_parameter_count(&block)));
        ASSERT_TRUE(nmo_engine_block_replace_outputs(&block, (round & 1) ? 3u : 1u, cycle_output_name));
        ASSERT_TRUE(eng_attach_script(f.engine, f.script_id, (round & 1) ? f.owner_id : other_owner));
    }
    ASSERT_EQ(warmup_count, f.engine->indexes.count);

    /* Recycling slices freed during earlier growth reuses bins instead of bumping indexes.count */
    uint32_t s1 = eng_alloc_indexes(f.engine, 2);
    uint32_t s2 = eng_alloc_indexes(f.engine, 8);
    ASSERT_TRUE(s1 != UINT32_MAX && s2 != UINT32_MAX);
    ASSERT_EQ(warmup_count, f.engine->indexes.count);
    eng_free_indexes(f.engine, s1);
    eng_free_indexes(f.engine, s2);
    ASSERT_TRUE(nmo_engine_block_replace_outputs(&block, 1u, cycle_output_name));
    uint32_t s3 = eng_alloc_indexes(f.engine, 4);
    ASSERT_TRUE(s3 != UINT32_MAX);
    ASSERT_EQ(warmup_count, f.engine->indexes.count);
    eng_free_indexes(f.engine, s3);

#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, snap));
    ASSERT_EQ(warmup_count, f.engine->indexes.count);
    nmo_region_image_destroy(snap);
#endif

    /* Tail slice allocation followed by free trims engine->indexes.count back cleanly */
    uint32_t tail = eng_alloc_indexes(f.engine, 64);
    ASSERT_TRUE(tail != UINT32_MAX);
    ASSERT_TRUE(f.engine->indexes.count > warmup_count);
    eng_free_indexes(f.engine, tail);
    ASSERT_EQ(warmup_count, f.engine->indexes.count);

    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_scene, recycled_index_slices_hold_steady_watermark_across_edits);
    REGISTER_TEST(engine_scene, start_and_reset_propagate_object_listing_oom);
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_scene, checkpoints_restore_nested_behavior_saves_and_scene_initial_conditions);
#endif
    REGISTER_TEST(engine_scene, start_clears_saved_synchro_state_without_eager_materialization);
    REGISTER_TEST(engine_scene, start_and_reset_clear_synchro_objects_after_behavior_reset_and_before_post_reset);
    REGISTER_TEST(engine_scene, reset_clears_lazy_loaded_and_cached_synchros_and_respects_checkpoints);
    REGISTER_TEST(engine_scene, start_aborts_reset_sequence_when_callback_requests_shutdown);
    REGISTER_TEST(engine_scene, runtime_save_brackets_capture_with_behavior_callbacks_and_manager_phases);
    REGISTER_TEST(engine_scene, runtime_behavior_snapshot_restores_local_flags_and_leaves_block_storage);
    REGISTER_TEST(engine_scene, legacy_attribute_initial_values_apply_inline_payloads_on_each_reset);
REGISTER_TEST(engine_scene, file_saved_behavior_ic_restores_locals_and_sends_readstate);
    REGISTER_TEST(engine_scene, reset_without_a_level_runs_managers_before_reporting_the_missing_level);
    REGISTER_TEST(engine_scene, pause_from_pause_is_idempotent);
    REGISTER_TEST(engine_scene, shutdown_stops_remaining_frame_and_render_hooks);
    REGISTER_TEST(engine_scene, direct_behavior_call_excludes_steps_and_checkpoints);
    REGISTER_TEST(engine_scene, shutdown_stops_script_notifications_before_manager_end);
    REGISTER_TEST(engine_scene, shutdown_in_pre_draw_skips_the_entity_draw);
    REGISTER_TEST(engine_scene, shutdown_in_pre_launch_preserves_the_current_scene);
    REGISTER_TEST(engine_scene, a_failed_schedule_snapshot_reports_the_error);
    REGISTER_TEST(engine_scene, managers_observe_lifecycle_phases_and_per_hook_priorities);
    REGISTER_TEST(engine_scene, context_reset_retires_the_physics_world_until_play);
    REGISTER_TEST(engine_scene, reset_from_physics_simulation_waits_for_the_provider);
    REGISTER_TEST(engine_scene, reset_and_play_from_a_waiting_constraint_reopens_after_the_callback);
    REGISTER_TEST(engine_scene, lod_callbacks_follow_play_pause_and_post_reset_without_a_step);
    REGISTER_TEST(engine_scene, sound_manager_pauses_resumes_and_resets_voices);
    REGISTER_TEST(engine_scene, input_lifecycle_discards_old_events_and_restores_reset_cursor);
    REGISTER_TEST(engine_scene, managers_initialize_and_end_around_scene_launch_phases);
    REGISTER_TEST(engine_scene, equal_manager_priorities_follow_native_buckets_and_rehash);
    REGISTER_TEST(engine_scene, large_lifecycle_dispatch_keeps_bucket_order_without_allocating);
    REGISTER_TEST(engine_scene, rehash_during_nested_pause_only_changes_the_next_notification);
    REGISTER_TEST(engine_scene, duplicate_managers_stay_inactive_until_replaced_and_join_ordered_frames);
    REGISTER_TEST(engine_scene, only_graph_completion_clears_scene_activity_without_callbacks);
    REGISTER_TEST(engine_scene, relaunch_without_reset_discards_a_pending_script_deactivation);
    REGISTER_TEST(engine_scene, running_child_keeps_script_scene_activity_until_completion);
    REGISTER_TEST(engine_scene, activation_ignores_nonmembers_until_they_join);
    REGISTER_TEST(engine_scene, current_scene_activity_uses_descriptors_for_scriptless_objects);
    REGISTER_TEST(engine_scene, inactive_objects_retain_only_messages_with_explicit_waits);
    REGISTER_TEST(engine_scene, activating_a_level_script_lists_its_inactive_owner);
    REGISTER_TEST(engine_scene, attach_inherits_membership_without_forcing_activity);
    REGISTER_TEST(engine_scene, transferred_scripts_leave_the_old_level_scene_and_join_the_new_owner);
    REGISTER_TEST(engine_scene, transfer_preserves_independent_scene_descriptors);
    REGISTER_TEST(engine_scene, migration_finishes_detach_before_new_owner_callbacks);
    REGISTER_TEST(engine_scene, migration_reserves_script_storage_and_guards_nested_ownership);
    REGISTER_TEST(engine_scene, single_script_detach_reentry_preserves_owner_after_veto);
    REGISTER_TEST(engine_scene, late_attach_failures_restore_detached_tree_even_when_a_callback_vetoes);
    REGISTER_TEST(engine_scene, launch_block_switches_scenes_and_replays_independent_initial_values);
    REGISTER_TEST(engine_scene, file_saved_current_scene_is_selected_on_start);
    REGISTER_TEST(engine_scene, inherited_script_ic_is_captured_at_join_and_released_at_removal);
    REGISTER_TEST(engine_scene, object_reset_requires_transition_request_and_start_reset_flag);
    REGISTER_TEST(engine_scene, reset_launch_restores_ic_and_play_reactivates_level_scripts);
    REGISTER_TEST(engine_scene, runtime_saved_ic_is_available_to_activation_and_relaunch);
    REGISTER_TEST(engine_scene, attach_copy_respects_template_and_destination_membership);
REGISTER_TEST(engine_scene, launch_and_restore_use_the_saved_initial_value);
REGISTER_TEST(engine_scene, partial_initial_value_keeps_unsaved_transform_members);
REGISTER_TEST(engine_scene, malformed_initial_value_fails_start_without_changing_the_object);
REGISTER_TEST(engine_scene, saved_file_initial_values_restore_references_arrays_and_render_members);
TEST_MAIN_END()
