#include "bb_fixture.h"
#include "engine_scene_fixture.h"
#include "engine/engine_internal.h"
#include "engine/io/audio/audio_internal.h"
#include "engine/render/context/context.h"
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

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_scene, context_reset_retires_the_physics_world_until_play);
    REGISTER_TEST(engine_scene, reset_from_physics_simulation_waits_for_the_provider);
    REGISTER_TEST(engine_scene, reset_and_play_from_a_waiting_constraint_reopens_after_the_callback);
    REGISTER_TEST(engine_scene, lod_callbacks_follow_play_pause_and_post_reset_without_a_step);
    REGISTER_TEST(engine_scene, sound_manager_pauses_resumes_and_resets_voices);
    REGISTER_TEST(engine_scene, running_child_keeps_script_scene_activity_until_completion);
    REGISTER_TEST(engine_scene, inactive_objects_retain_only_messages_with_explicit_waits);
    REGISTER_TEST(engine_scene, launch_block_switches_scenes_and_replays_independent_initial_values);
    REGISTER_TEST(engine_scene, attach_copy_respects_template_and_destination_membership);
REGISTER_TEST(engine_scene, launch_and_restore_use_the_saved_initial_value);
REGISTER_TEST(engine_scene, partial_initial_value_keeps_unsaved_transform_members);
TEST_MAIN_END()
