#include "engine_scene_fixture.h"
#include "fail_once_allocator.h"

#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "engine/sdk/nmo_engine_object.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "engine/sdk/nmo_engine_scene.h"
#include "engine/nmo_engine_render.h"

#include <math.h>

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)

typedef struct frame_reentry {
    nmo_engine_t *engine;
    unsigned frames;
    nmo_status_t status;
} frame_reentry_t;

static void try_nested_step(const nmo_engine_event_t *event, void *user_data)
{
    frame_reentry_t *frame = user_data;
    if (event->kind == NMO_ENGINE_EVENT_FRAME_BEGIN && frame->frames++ == 0) {
        frame->status = nmo_engine_step(frame->engine, 1.0f);
    }
}

TEST(engine_lifecycle, frame_steps_reject_invalid_deltas_and_reentry)
{
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit_nop(&f, NULL);
    frame_reentry_t reentry = {.engine = f.engine};
    nmo_engine_set_trace(f.engine, try_nested_step, &reentry);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_engine_step(f.engine, NAN));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_engine_step(f.engine, INFINITY));
    ASSERT_EQ(0u, nmo_engine_frame(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, reentry.status);
    ASSERT_EQ(1u, reentry.frames);
    ASSERT_EQ(1u, nmo_engine_frame(f.engine));
    fixture_end(&f);
}

static void pause_again(nmo_engine_t *engine, void *state)
{
    unsigned *notifications = state;
    if (++*notifications == 1) {
        ASSERT_TRUE(nmo_engine_is_playing(engine));
        ASSERT_EQ(NMO_OK, nmo_engine_pause(engine));
    }
}

TEST(engine_lifecycle, pause_from_pause_is_idempotent)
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
    nmo_status_t step, elapsed, reset, capture;
    bool boundary;
} direct_call_probe_t;

static int step_inside_behavior(nmo_engine_block_t *block)
{
    direct_call_probe_t *probe = nmo_engine_block_user_data(block);
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    ++probe->calls;
    probe->step = nmo_engine_step(engine, 16);
    probe->elapsed = nmo_engine_step_elapsed(engine, 16);
    probe->reset = nmo_engine_reset(engine);
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *image = NULL;
    probe->boundary = nmo_engine_at_checkpoint_boundary(engine);
    probe->capture = nmo_engine_checkpoint_capture(engine, 0, &image);
    if (image) nmo_engine_checkpoint_destroy(image);
#endif
    return NMO_ENGINE_BR_OK;
}

TEST(engine_lifecycle, direct_behavior_call_excludes_steps_and_checkpoints)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t leaf = fixture_block(&f, GUID_NOP, "Direct");
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    fixture_commit_nop(&f, NULL);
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
        ASSERT_EQ(NMO_ERR_INVALID_STATE, probe.reset);
        ASSERT_TRUE(nmo_engine_is_playing(f.engine));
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

TEST(engine_lifecycle, shutdown_stops_script_notifications_before_manager_end)
{
    static const nmo_engine_manager_desc_t observer = {
        .name = "Observer", .state_size = sizeof(shutdown_log_t), .end = record_shutdown,
    };
    for (int object = 0; object < 2; ++object) {
        engine_fixture_t f;
        fixture_begin(&f);
        ASSERT_TRUE(fixture_block(&f, GUID_NOP, "First") != 0);
        ASSERT_TRUE(fixture_block(&f, GUID_NOP, "Second") != 0);
        fixture_commit_nop(&f, NULL);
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

TEST(engine_lifecycle, shutdown_stops_remaining_frame_and_render_hooks)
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
        fixture_commit_nop(&f, NULL);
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

TEST(engine_lifecycle, shutdown_in_pre_draw_skips_the_entity_draw)
{
    engine_fixture_t f;
    fixture_begin(&f);
    unsigned draws = 0;
    const nmo_engine_block_desc_t desc = {
        .guid = NMO_GUID(0x302561c4, 0x0d282980), .name = "Draw",
        .function = finish_function, .user_data = &draws,
    };
    nmo_object_id_t hook = fixture_block(&f, desc.guid, desc.name);
    fixture_commit_nop(&f, NULL);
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

TEST(engine_lifecycle, shutdown_in_pre_launch_preserves_the_current_scene)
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
    ASSERT_TRUE(other != 0);
    fixture_commit_nop(&f, NULL);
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

TEST(engine_lifecycle, a_failed_schedule_snapshot_reports_the_error)
{
    fail_once_state_t faults = {0};
    nmo_allocator_t allocator = fail_once_allocator(&faults);
    engine_fixture_t f;
    fixture_begin_document_with_allocator(&f, &allocator);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);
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

TEST(engine_lifecycle, start_aborts_reset_sequence_when_callback_requests_shutdown)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const nmo_guid_t guid = NMO_GUID(0x302561c4, 0x0d282980);
    nmo_object_id_t child = fixture_block(&f, guid, "Observer");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, child, 0), 0);
    const nmo_object_id_t ids[] = {f.owner_id, f.script_id};
    nmo_chunk_t *ics[] = {NULL, NULL};
    install_scene(&f, ids, ics, 2, NULL);
    fixture_commit_nop(&f, NULL);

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

TEST(engine_lifecycle, duplicate_managers_stay_inactive_until_replaced_and_join_ordered_frames)
{
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit_nop(&f, NULL);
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

TEST(engine_lifecycle, equal_manager_priorities_follow_native_buckets_and_rehash)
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

TEST(engine_lifecycle, large_lifecycle_dispatch_keeps_bucket_order_without_allocating)
{
    engine_fixture_t f;
    fail_once_state_t faults = {0};
    nmo_allocator_t allocator = fail_once_allocator(&faults);
    fixture_begin_document_with_allocator(&f, &allocator);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);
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

TEST(engine_lifecycle, rehash_during_nested_pause_only_changes_the_next_notification)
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

TEST(engine_lifecycle, managers_initialize_and_end_around_scene_launch_phases)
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
    fixture_commit_nop(&f, NULL);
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

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_lifecycle, frame_steps_reject_invalid_deltas_and_reentry);
    REGISTER_TEST(engine_lifecycle, pause_from_pause_is_idempotent);
    REGISTER_TEST(engine_lifecycle, direct_behavior_call_excludes_steps_and_checkpoints);
    REGISTER_TEST(engine_lifecycle, shutdown_stops_script_notifications_before_manager_end);
    REGISTER_TEST(engine_lifecycle, shutdown_stops_remaining_frame_and_render_hooks);
    REGISTER_TEST(engine_lifecycle, shutdown_in_pre_draw_skips_the_entity_draw);
    REGISTER_TEST(engine_lifecycle, shutdown_in_pre_launch_preserves_the_current_scene);
    REGISTER_TEST(engine_lifecycle, a_failed_schedule_snapshot_reports_the_error);
    REGISTER_TEST(engine_lifecycle, start_aborts_reset_sequence_when_callback_requests_shutdown);
    REGISTER_TEST(engine_lifecycle, duplicate_managers_stay_inactive_until_replaced_and_join_ordered_frames);
    REGISTER_TEST(engine_lifecycle, equal_manager_priorities_follow_native_buckets_and_rehash);
    REGISTER_TEST(engine_lifecycle, large_lifecycle_dispatch_keeps_bucket_order_without_allocating);
    REGISTER_TEST(engine_lifecycle, rehash_during_nested_pause_only_changes_the_next_notification);
    REGISTER_TEST(engine_lifecycle, managers_initialize_and_end_around_scene_launch_phases);
TEST_MAIN_END()
