#include "engine_fixture.h"
#include "engine/sdk/nmo_engine_physics_blocks.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "../fixtures/physics_provider_legacy.h"
#include "../fixtures/physics_provider_plugin.h"
#include "../../src/platform/platform.h"
#ifdef NMO_COW_ENABLED
#include "engine/nmo_engine_checkpoint_provider.h"
#include "../../src/engine/engine_internal.h"
#include "../../src/engine/motion/physics/physics_internal.h"
#endif

#include "type/nmo_type_guids.h"

static init_physics_provider_fn provider_init_symbol(void *library)
{
    void *symbol = NULL;
    if (nmo_platform_library_symbol(library, "nmo_test_init_physics_provider", &symbol, NULL) != 0) {
        return NULL;
    }
    init_physics_provider_fn init = NULL;
    _Static_assert(sizeof(init) == sizeof(symbol), "dynamic library symbol pointer size");
    memcpy(&init, &symbol, sizeof(init));
    return init;
}

static void count_steps(void *data, nmo_engine_t *engine, float seconds)
{
    (void)engine;
    (void)seconds;
    (*(unsigned *)data)++;
}

TEST(engine_physics_provider, module_publishes_after_the_contact_clock_and_defers_shutdown)
{
    void *library = nmo_platform_library_open(NMO_TEST_PHYSICS_PROVIDER, NULL);
    ASSERT_NOT_NULL(library);
    init_physics_provider_fn init = provider_init_symbol(library);
    ASSERT_NOT_NULL(init);
    for (int stepped = 0; stepped <= 1; stepped++) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t physicalize = fixture_block(&f, NMO_GUID(0x7522370e, 0x37ec15ec), "Physicalize");
        ASSERT_TRUE(physicalize != 0);
        fixture_input_int(&f, fixture_target(&f, physicalize), (int32_t)f.owner_id);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, physicalize, 0), 0);
        fixture_commit(&f, NULL);
        physics_provider_fixture_t loaded = {
            .trace_frame_phases = true, .request_shutdown = nmo_engine_destroy,
        };
        nmo_engine_physics_provider_t provider;
        nmo_engine_physics_world_lifecycle_t lifecycle;
        nmo_engine_physics_provider_extensions_t extensions;
        init(&loaded, &provider, &lifecycle, &extensions);
        if (!stepped) extensions.struct_size = offsetof(nmo_engine_physics_provider_extensions_t, publish_poses);
        ASSERT_EQ(NMO_OK, nmo_engine_replace_physics_provider_ex(f.engine, &provider, &lifecycle, &extensions));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        loaded.event_count = 0;
        loaded.events[0] = '\0';
        ASSERT_EQ(stepped ? NMO_ERR_INVALID_STATE : NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_STR_EQ(stepped ? "STPRXbs" : "ST", loaded.events);
        ASSERT_EQ(stepped ? 0u : 1u, loaded.bodies);
        ASSERT_EQ(!stepped, nmo_engine_physics_object(f.engine, f.owner_id, NULL));
        ASSERT_FALSE(loaded.bad_handle);
        fixture_end(&f);
    }
    nmo_platform_library_close(library);
}

TEST(engine_physics_provider, releases_module_resources_before_replacement_or_shutdown)
{
    for (int mode = 0; mode < 4; mode++) {
        bool paired = mode < 2, replace = (mode & 1) == 0;
        void *library = nmo_platform_library_open(NMO_TEST_PHYSICS_PROVIDER, NULL);
        ASSERT_NOT_NULL(library);
        init_physics_provider_fn init = provider_init_symbol(library);
        ASSERT_NOT_NULL(init);

        engine_fixture_t f;
        fixture_begin(&f);
        const nmo_guid_t types[] = {NMO_GUID(0x7522370e, 0x37ec15ec), NMO_GUID(0x56e20c57, 0x0b926068),
                                    NMO_GUID(0x7435488d, 0x201d1188)};
        const char *names[] = {"Physicalize", "Force", "Detect collision"};
        for (int i = 0; i < 3; i++) {
            nmo_object_id_t block = fixture_block(&f, types[i], names[i]);
            ASSERT_TRUE(block != 0);
            fixture_input_int(&f, fixture_target(&f, block), (int32_t)f.owner_id);
            fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), i == 0 ? 0 : 1);
        }
        fixture_commit(&f, NULL);

        physics_provider_fixture_t loaded = {0};
        nmo_engine_physics_provider_t provider;
        nmo_engine_physics_world_lifecycle_t lifecycle;
        nmo_engine_physics_provider_extensions_t extensions;
        init(&loaded, &provider, &lifecycle, &extensions);
        ASSERT_EQ(NMO_OK, nmo_engine_replace_physics_provider(f.engine, &provider, paired ? &lifecycle : NULL));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1u, loaded.bodies);
        ASSERT_EQ(1u, loaded.constraints);
        ASSERT_EQ(1u, loaded.subscriptions);
        ASSERT_NOT_NULL(loaded.surface);
        ASSERT_EQ(paired, loaded.world != NULL);
        loaded.event_count = 0;
        loaded.events[0] = '\0';

        unsigned steps = 0;
        if (replace) {
            const nmo_engine_physics_provider_t next = {.user_data = &steps, .simulate = count_steps};
            ASSERT_EQ(NMO_OK, nmo_engine_replace_physics_provider(f.engine, &next, NULL));
            ASSERT_EQ(0, nmo_engine_physics_object_count(f.engine));
        } else {
            nmo_engine_destroy(f.engine);
            f.engine = NULL;
        }
        ASSERT_STR_EQ(paired ? "lXcbs" : "lcbs", loaded.events);
        ASSERT_EQ(0u, loaded.bodies);
        ASSERT_EQ(0u, loaded.constraints);
        ASSERT_EQ(0u, loaded.subscriptions);
        ASSERT_NULL(loaded.world);
        ASSERT_NULL(loaded.surface);
        ASSERT_FALSE(loaded.bad_handle);
        nmo_platform_library_close(library);

        if (replace) {
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
            ASSERT_EQ(1u, steps);
        }
        fixture_end(&f);
    }
}

TEST(engine_physics_provider, self_impulse_fallback_preserves_the_lever_arm_for_an_explicit_center)
{
    void *library = nmo_platform_library_open(NMO_TEST_PHYSICS_PROVIDER, NULL);
    ASSERT_NOT_NULL(library);
    const init_physics_provider_fn init = provider_init_symbol(library);
    ASSERT_NOT_NULL(init);
    for (unsigned with_core = 0; with_core <= 1; with_core++) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t physicalize = fixture_block(&f, NMO_GUID(0x7522370e, 0x37ec15ec), "Physicalize");
        nmo_object_id_t impulse = fixture_block(&f, NMO_GUID(0x0c7e39bb, 0x16db20d5), "Impulse");
        nmo_object_id_t done = fixture_block(&f, NMO_GUID(0x302561c4, 0x0d282980), "Done");
        ASSERT_TRUE(physicalize != 0 && impulse != 0 && done != 0);
        fixture_input_int(&f, fixture_target(&f, physicalize), (int32_t)f.owner_id);
        fixture_input_int(&f, BLOCK_PIN(&f, physicalize, 7), 0);
        fixture_input_int(&f, fixture_target(&f, impulse), (int32_t)f.owner_id);
        fixture_input_int(&f, BLOCK_PIN(&f, impulse, 1), (int32_t)f.owner_id);
        const float axis[3] = {1, 0, 0};
        fixture_input_value(&f, BLOCK_PIN(&f, impulse, 0), axis, sizeof(axis));
        fixture_input_value(&f, BLOCK_PIN(&f, impulse, 2), axis, sizeof(axis));
        fixture_input_value(&f, BLOCK_PIN(&f, impulse, 4), &(float){5.0f}, sizeof(float));
        fixture_link(&f, f.script_in, BLOCK_IN(&f, physicalize, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, physicalize, 0), BLOCK_IN(&f, impulse, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, impulse, 0), BLOCK_IN(&f, done, 0), 0);
        const nmo_behavior_state_t *state = fixture_state(&f, physicalize);
        ASSERT_NOT_NULL(state);
        const nmo_object_id_t shift = nmo_behavior_ref_array_get_id(&state->local_parameters, 3);
        fixture_commit(&f, NULL);
        const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, identity, false));
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, shift, (float[3]){0, 1, 0}, sizeof(axis)));

        physics_provider_fixture_t loaded = {0};
        nmo_engine_physics_provider_t provider;
        nmo_engine_physics_world_lifecycle_t lifecycle;
        nmo_engine_physics_provider_extensions_t extensions;
        init(&loaded, &provider, &lifecycle, &extensions);
        ASSERT_EQ(NMO_OK, nmo_engine_replace_physics_provider_ex(f.engine, &provider, &lifecycle,
                                                                with_core ? &extensions : NULL));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1u, runs(&f, done));
        ASSERT_EQ(with_core, loaded.core_pushes);
        ASSERT_EQ(0u, loaded.core_point_queries);
        ASSERT_EQ(1u - with_core, loaded.world_pushes);
        ASSERT_FLOAT_EQ(1.0f, loaded.push_point[0], 0.0f);
        ASSERT_FLOAT_EQ(with_core ? 0.0f : 1.0f, loaded.push_point[1], 0.0f);
        ASSERT_FLOAT_EQ(5.0f, loaded.world_impulse[0], 0.0f);
        ASSERT_FLOAT_EQ(0.0f, loaded.angular_impulse_z, 0.0f);
        fixture_end(&f);
        ASSERT_EQ(0u, loaded.bodies);
        ASSERT_FALSE(loaded.bad_handle);
    }
    nmo_platform_library_close(library);
}

TEST(engine_physics_provider, world_push_uses_the_simulated_core_with_an_automatic_center)
{
    void *library = nmo_platform_library_open(NMO_TEST_PHYSICS_PROVIDER, NULL);
    ASSERT_NOT_NULL(library);
    const init_physics_provider_fn init = provider_init_symbol(library);
    ASSERT_NOT_NULL(init);
    for (int mode = 0; mode < 3; mode++) {
        const bool available = mode == 2;
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t physicalize = fixture_block(&f, NMO_GUID(0x7522370e, 0x37ec15ec), "Physicalize");
        nmo_object_id_t impulse = fixture_block(&f, NMO_GUID(0x0c7e39bb, 0x16db20d5), "Impulse");
        nmo_object_id_t done = fixture_block(&f, NMO_GUID(0x302561c4, 0x0d282980), "Done");
        ASSERT_TRUE(physicalize != 0 && impulse != 0 && done != 0);
        fixture_input_int(&f, fixture_target(&f, physicalize), (int32_t)f.owner_id);
        fixture_input_int(&f, BLOCK_PIN(&f, physicalize, 7), 1);
        nmo_object_id_t center = 0, radius = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, physicalize, NMO_SCRIPT_EDIT_PARAM_IN,
                                                        CKPGUID_VECTOR, "Ball Position", &center));
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, physicalize, NMO_SCRIPT_EDIT_PARAM_IN,
                                                        CKPGUID_FLOAT, "Ball Radius", &radius));
        fixture_input_value(&f, center, (float[3]){0, 1, 0}, 3u * sizeof(float));
        fixture_input_value(&f, radius, &(float){0.5f}, sizeof(float));
        const nmo_behavior_state_t *physical_state = fixture_state(&f, physicalize);
        ASSERT_NOT_NULL(physical_state);
        const nmo_object_id_t balls = nmo_behavior_ref_array_get_id(&physical_state->local_parameters, 1);
        const nmo_behavior_state_t *impulse_state = fixture_state(&f, impulse);
        ASSERT_NOT_NULL(impulse_state);
        const nmo_object_id_t two_points = nmo_behavior_ref_array_get_id(&impulse_state->local_parameters, 0);
        fixture_input_int(&f, fixture_target(&f, impulse), (int32_t)f.owner_id);
        fixture_input_int(&f, BLOCK_PIN(&f, impulse, 1), (int32_t)f.owner_id);
        fixture_input_value(&f, BLOCK_PIN(&f, impulse, 0), (float[3]){1, 0, 0}, 3u * sizeof(float));
        fixture_input_value(&f, BLOCK_PIN(&f, impulse, 2), (float[3]){6, 8, 0}, 3u * sizeof(float));
        fixture_input_value(&f, BLOCK_PIN(&f, impulse, 4), &(float){5.0f}, sizeof(float));
        fixture_link(&f, f.script_in, BLOCK_IN(&f, physicalize, 0), 0);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, impulse, 0), 1);
        fixture_link(&f, BLOCK_OUT(&f, impulse, 0), BLOCK_IN(&f, done, 0), 0);
        fixture_commit(&f, NULL);
        const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, identity, false));
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, balls, &(int32_t){1}, sizeof(int32_t)));
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, two_points, &(int32_t){1}, sizeof(int32_t)));
        physics_provider_fixture_t loaded = {.automatic_center_y = 1.0f, .core_point_available = available};
        nmo_engine_physics_provider_t provider;
        nmo_engine_physics_world_lifecycle_t lifecycle;
        nmo_engine_physics_provider_extensions_t extensions;
        init(&loaded, &provider, &lifecycle, &extensions);
        extensions.push_core = NULL;
        if (mode == 0) extensions.struct_size = offsetof(nmo_engine_physics_provider_extensions_t, core_point_to_world);
        ASSERT_EQ(NMO_OK, nmo_engine_replace_physics_provider_ex(f.engine, &provider, &lifecycle, &extensions));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        nmo_engine_physics_object_t desc;
        ASSERT_TRUE(nmo_engine_physics_object(f.engine, f.owner_id, &desc));
        ASSERT_TRUE(desc.automatic_mass_center);
        ASSERT_EQ(NMO_ENGINE_PHYSICS_COMPOUND_BALLS, desc.shape);

        const float entity_pose[16] = {0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 4, 7, 0, 1};
        ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, entity_pose, false));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1u, runs(&f, done));
        ASSERT_EQ(mode == 0 ? 0u : 1u, loaded.core_point_queries);
        ASSERT_EQ(1u, loaded.world_pushes);
        ASSERT_FLOAT_EQ(available ? 1.0f : 4.0f, loaded.push_point[0], 0.0f);
        ASSERT_FLOAT_EQ(available ? 1.0f : 8.0f, loaded.push_point[1], 0.0f);
        ASSERT_FLOAT_EQ(5.0f, loaded.world_impulse[0], 0.0f);
        ASSERT_FLOAT_EQ(0.0f, loaded.world_impulse[1], 0.0f);
        ASSERT_FLOAT_EQ(available ? 0.0f : -35.0f, loaded.angular_impulse_z, 0.0f);
        fixture_end(&f);
        ASSERT_FALSE(loaded.bad_handle);
    }
    nmo_platform_library_close(library);
}

TEST(engine_physics_provider, loads_the_pre_core_impulse_binary_layout)
{
    void *library = nmo_platform_library_open(NMO_TEST_PHYSICS_PROVIDER_LEGACY, NULL);
    ASSERT_NOT_NULL(library);
    void *symbol = NULL;
    ASSERT_EQ(0, nmo_platform_library_symbol(library, "nmo_test_legacy_physics_provider", &symbol, NULL));
    legacy_physics_provider_fn get_table = NULL;
    _Static_assert(sizeof(get_table) == sizeof(symbol), "dynamic library symbol pointer size");
    memcpy(&get_table, &symbol, sizeof(get_table));
    ASSERT_NOT_NULL(get_table);
    legacy_physics_observation_t observed = {0};
    size_t table_size = 0;
    const void *table = get_table(&observed, &table_size);
    ASSERT_EQ(table_size, sizeof(nmo_engine_physics_provider_t));

    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t other = fixture_create(&f, NMO_CID_3DENTITY, "Other");
    ASSERT_TRUE(other != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t physicalize = fixture_block(&f, NMO_GUID(0x7522370e, 0x37ec15ec), "Physicalize");
    nmo_object_id_t physicalize_other = fixture_block(&f, NMO_GUID(0x7522370e, 0x37ec15ec), "Physicalize other");
    nmo_object_id_t impulse = fixture_block(&f, NMO_GUID(0x0c7e39bb, 0x16db20d5), "Impulse");
    nmo_object_id_t hinge = fixture_block(&f, NMO_GUID(0x41cd3653, 0x0de60c1d), "Hinge");
    ASSERT_TRUE(physicalize != 0 && physicalize_other != 0 && impulse != 0 && hinge != 0);
    fixture_input_int(&f, fixture_target(&f, physicalize), (int32_t)f.owner_id);
    fixture_input_int(&f, fixture_target(&f, physicalize_other), (int32_t)other);
    fixture_input_int(&f, fixture_target(&f, impulse), (int32_t)f.owner_id);
    fixture_input_int(&f, fixture_target(&f, hinge), (int32_t)f.owner_id);
    fixture_input_int(&f, BLOCK_PIN(&f, hinge, 0), (int32_t)other);
    fixture_input_int(&f, BLOCK_PIN(&f, hinge, 1), (int32_t)f.owner_id);
    fixture_input_int(&f, BLOCK_PIN(&f, hinge, 2), 1);
    fixture_input_value(&f, BLOCK_PIN(&f, hinge, 3), &(float){-90.0f}, sizeof(float));
    fixture_input_value(&f, BLOCK_PIN(&f, hinge, 4), &(float){45.0f}, sizeof(float));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, physicalize, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, physicalize_other, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, impulse, 0), 1);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, hinge, 0), 1);
    fixture_commit(&f, NULL);
    const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, identity, false));

    nmo_engine_set_physics_provider(f.engine, table);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, observed.pushes);
    ASSERT_EQ(1u, observed.wakes);
    ASSERT_EQ(2u, observed.steps);
    ASSERT_TRUE(observed.limited);
    ASSERT_FLOAT_EQ(-1.5707963f, observed.lower, 0.000001f);
    ASSERT_FLOAT_EQ(0.78539816f, observed.upper, 0.000001f);
    fixture_end(&f);
    ASSERT_EQ(2u, observed.destroyed);
    ASSERT_EQ(1u, observed.surfaces);
    nmo_platform_library_close(library);
}

typedef struct body_step_probe {
    nmo_engine_t *engine;
    nmo_status_t step, elapsed;
    unsigned *ended;
    unsigned ended_in_release;
    unsigned calls, simulations;
    bool sampling;
} body_step_probe_t;

static nmo_status_t step_during_create(void *user, const nmo_engine_physics_object_t *desc,
                                       void **handle)
{
    (void)desc;
    body_step_probe_t *probe = user;
    probe->step = nmo_engine_step(probe->engine, 16);
    probe->elapsed = nmo_engine_step_elapsed(probe->engine, 16);
    *handle = probe;
    return NMO_OK;
}

static void step_during_release(void *user, void *handle)
{
    (void)handle;
    body_step_probe_t *probe = user;
    probe->step = nmo_engine_step(probe->engine, 16);
    probe->elapsed = nmo_engine_step_elapsed(probe->engine, 16);
    nmo_engine_destroy(probe->engine);
    probe->ended_in_release = *probe->ended;
}

static void record_provider_end(nmo_engine_t *engine, void *state)
{
    (void)engine;
    ++*(unsigned *)state;
}

TEST(engine_physics_provider, body_changes_exclude_reentrant_steps)
{
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit(&f, NULL);
    body_step_probe_t probe = {.engine = f.engine};
    static const nmo_engine_manager_desc_t observer = {
        .name = "Body release", .end = record_provider_end, .state_size = sizeof(unsigned),
    };
    void *state = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_register_manager(f.engine, &observer, NULL, &state));
    probe.ended = state;
    nmo_engine_physics_provider_t provider = {
        .user_data = &probe, .create_object = step_during_create, .destroy_object = step_during_release,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_replace_physics_provider(f.engine, &provider, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_set_key(f.engine, 30, true);
    const nmo_engine_physics_object_t body = {.entity = f.owner_id};
    const nmo_engine_physics_shapes_t shapes = {0};
    ASSERT_EQ(NMO_ENGINE_BR_OK, nmo_engine_physics_create_body(f.engine, body, &shapes));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, probe.step);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, probe.elapsed);
    ASSERT_EQ(0u, nmo_engine_frame(f.engine));
    ASSERT_FLOAT_EQ(0, nmo_engine_time(f.engine), 0);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1, nmo_engine_key_buffer_count(f.engine));
    probe.step = probe.elapsed = NMO_OK;
    nmo_engine_physics_remove_body(f.engine, f.owner_id);
    ASSERT_EQ(0u, probe.ended_in_release);
    ASSERT_EQ(1u, *probe.ended);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, probe.step);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, probe.elapsed);
    ASSERT_EQ(1u, nmo_engine_frame(f.engine));
    ASSERT_FLOAT_EQ(16, nmo_engine_time(f.engine), 0);
    fixture_end(&f);
}

static void check_provider_boundary(body_step_probe_t *probe)
{
    if (!probe->sampling) return;
    ++probe->calls;
    nmo_engine_t *engine = probe->engine;
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_step(engine, 16));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_step_elapsed(engine, 16));
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *image = NULL;
    ASSERT_FALSE(nmo_engine_at_checkpoint_boundary(engine));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_checkpoint_capture(engine, 0, &image));
    ASSERT_NULL(image);
#endif
}

static void check_gravity(void *user, const float gravity[3])
{
    (void)gravity;
    check_provider_boundary(user);
}

static void check_wake(void *user, void *handle)
{
    (void)handle;
    check_provider_boundary(user);
}

static void check_push(void *user, void *handle, const float position[3], const float impulse[3])
{
    (void)handle;
    (void)position;
    (void)impulse;
    check_provider_boundary(user);
}

static void count_simulation(void *user, nmo_engine_t *engine, float seconds)
{
    (void)engine;
    (void)seconds;
    ++((body_step_probe_t *)user)->simulations;
}

TEST(engine_physics_provider, direct_provider_calls_exclude_steps_and_checkpoints)
{
    engine_fixture_t f;
    fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    fixture_commit(&f, NULL);
    body_step_probe_t probe = {.engine = f.engine};
    nmo_engine_physics_provider_t provider = {
        .user_data = &probe, .create_object = step_during_create,
        .wake_up = check_wake, .push = check_push, .set_gravity = check_gravity, .simulate = count_simulation,
    };
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_engine_replace_physics_checkpoint_provider(
                          f.engine, &provider, NULL, NULL, fixture_checkpoint_ops()));
#else
    ASSERT_EQ(NMO_OK, nmo_engine_replace_physics_provider(f.engine, &provider, NULL));
#endif
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    const nmo_engine_physics_object_t body = {.entity = f.owner_id};
    ASSERT_EQ(NMO_ENGINE_BR_OK, nmo_engine_physics_create_body(
                  f.engine, body, &(nmo_engine_physics_shapes_t){0}));
    probe.sampling = true;
    nmo_engine_set_key(f.engine, 30, true);
    nmo_engine_physics_set_globals(f.engine, &(nmo_vector_t){0, -10, 0}, 1);
    const nmo_engine_physics_push_t push = {.direction = {1, 0, 0}, .magnitude = 1};
    ASSERT_TRUE(nmo_engine_physics_apply_impulse(f.engine, f.owner_id, &push, false, false));
    ASSERT_EQ(3u, probe.calls);
    nmo_engine_physics_reset(f.engine);
    ASSERT_EQ(4u, probe.calls);
    probe.sampling = false;
    ASSERT_EQ(0u, probe.simulations);
    ASSERT_EQ(0u, nmo_engine_frame(f.engine));
    ASSERT_FLOAT_EQ(0, nmo_engine_time(f.engine), 0);
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_TRUE(nmo_engine_at_checkpoint_boundary(f.engine));
#endif
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, probe.simulations);
    ASSERT_EQ(1, nmo_engine_key_buffer_count(f.engine));
    ASSERT_EQ(1u, nmo_engine_frame(f.engine));
    ASSERT_FLOAT_EQ(16, nmo_engine_time(f.engine), 0);
    fixture_end(&f);
}

#ifdef NMO_HAS_CHECKPOINTS
typedef struct body_probe {
    nmo_engine_t *engine;
    nmo_status_t capture;
    void *released;
    bool reject;
} body_probe_t;

static nmo_status_t capture_during_create(void *user, const nmo_engine_physics_object_t *desc,
                                         void **handle)
{
    (void)desc;
    body_probe_t *probe = user;
    nmo_engine_checkpoint_t *image = NULL;
    probe->capture = nmo_engine_checkpoint_capture(probe->engine, 0, &image);
    if (image) nmo_engine_checkpoint_destroy(image);
    *handle = probe;
    return probe->reject ? NMO_ERR_INVALID_ARGUMENT : NMO_OK;
}

static void record_body_release(void *user, void *handle)
{
    ((body_probe_t *)user)->released = handle;
}

TEST(engine_physics_provider, checkpoint_requires_a_fully_installed_body)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 8u * 1024u * 1024u;
    fixture_commit(&f, NULL);
    body_probe_t probe = {.engine = f.engine, .reject = true};
    nmo_engine_physics_provider_t provider = {
        .user_data = &probe, .create_object = capture_during_create,
        .destroy_object = record_body_release,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_replace_physics_checkpoint_provider(
                          f.engine, &provider, NULL, NULL, fixture_checkpoint_ops()));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    const nmo_engine_physics_object_t body = {.entity = f.owner_id};
    const nmo_engine_physics_shapes_t shapes = {0};
    ASSERT_TRUE(nmo_engine_physics_create_body(f.engine, body, &shapes) != NMO_ENGINE_BR_OK);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, probe.capture);
    ASSERT_TRUE(probe.released == &probe);
    ASSERT_EQ(0, nmo_engine_physics_object_count(f.engine));
    ASSERT_TRUE(nmo_engine_at_checkpoint_boundary(f.engine));

    probe = (body_probe_t){.engine = f.engine};
    ASSERT_EQ(NMO_ENGINE_BR_OK, nmo_engine_physics_create_body(f.engine, body, &shapes));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, probe.capture);
    nmo_engine_checkpoint_t *image = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0, &image));
    nmo_engine_physics_remove_body(f.engine, f.owner_id);
    ASSERT_TRUE(probe.released == &probe);
    probe.released = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, image));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    nmo_engine_physics_remove_body(f.engine, f.owner_id);
    ASSERT_TRUE(probe.released == &probe);
    nmo_engine_checkpoint_destroy(image);
    fixture_end(&f);
}
#endif

#ifdef NMO_COW_ENABLED
TEST(engine_physics_provider, full_surface_name_table_still_shares_bodies_of_known_surfaces)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 8u * 1024u * 1024u;
    fixture_commit(&f, NULL);
    nmo_engine_t *e = f.engine;
    ASSERT_EQ(NMO_OK, nmo_engine_start(e, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
    eng_physics_t *physics = eng_physics_of(e);
    const nmo_object_id_t mesh = 1;
    const nmo_engine_physics_shapes_t shapes = {.concave = &mesh, .concave_count = 1};
    /* A world has bodies before its root, so the body list has room by then. */
    const nmo_engine_physics_object_t floor = {.entity = f.owner_id, .collision_surface = "Surface_0"};
    ASSERT_EQ(NMO_ENGINE_BR_OK, nmo_engine_physics_create_body(e, floor, &shapes));
    ASSERT_TRUE(physics->objects.capacity > 1);
    for (size_t i = 0; i < ENG_PHYSICS_SURFACE_NAMES; ++i)
        snprintf(physics->cached_names[i], sizeof(physics->cached_names[i]), "Surface_%zu", i);
    physics->cached_count = ENG_PHYSICS_SURFACE_NAMES;
    nmo_engine_checkpoint_t *root = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_sector_root(e, 0, &root));

    const char *names[] = {"Surface_7", "Unseen"};
    for (int unseen = 0; unseen < 2; ++unseen) {
        nmo_engine_transfer_begin(e);
        const nmo_engine_physics_object_t desc = {.entity = f.owner_id, .collision_surface = names[unseen]};
        ASSERT_EQ(NMO_ENGINE_BR_OK, nmo_engine_physics_create_body(e, desc, &shapes));
        ASSERT_EQ(2u, physics->objects.count);
        ASSERT_EQ((size_t)ENG_PHYSICS_SURFACE_NAMES, physics->cached_count);
        ASSERT_TRUE(eng_physics_has_surface(e, names[unseen]));
        size_t bytes = 0;
        nmo_engine_transfer_status_t status;
        nmo_engine_checkpoint_stats_t stats;
        nmo_engine_transfer_t *packet = nmo_engine_transfer_publish(e, root, 5, NULL, &bytes,
                                                                   &status, &stats, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
        ASSERT_EQ(1u, physics->objects.count);
        ASSERT_FALSE(eng_physics_has_surface(e, "Unseen"));
        if (unseen) {
            /* No room to remember it: it allocates, and other workers replay. */
            ASSERT_NULL(packet);
            ASSERT_TRUE(status != NMO_ENGINE_TRANSFER_OK);
            continue;
        }
        ASSERT_EQ(NMO_ENGINE_TRANSFER_OK, status);
        ASSERT_NOT_NULL(packet);
        ASSERT_TRUE(nmo_engine_transfer_apply(e, root, 5, packet));
        nmo_engine_transfer_release(packet);
        ASSERT_EQ(2u, physics->objects.count);
        const eng_physics_object_t *body = NMO_ARRAY_DATA(eng_physics_object_t, &physics->objects) + 1;
        ASSERT_EQ(f.owner_id, body->desc.entity);
        ASSERT_TRUE(body->shape_slot != 0);
        ASSERT_STR_EQ("Surface_7", physics->shape_slots[body->shape_slot - 1].surface);
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
        ASSERT_TRUE(nmo_engine_checkpoint_matches(e, root));
    }
    nmo_engine_checkpoint_destroy(root);
    fixture_end(&f);
}
#endif

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_physics_provider, body_changes_exclude_reentrant_steps);
REGISTER_TEST(engine_physics_provider, direct_provider_calls_exclude_steps_and_checkpoints);
#ifdef NMO_HAS_CHECKPOINTS
REGISTER_TEST(engine_physics_provider, checkpoint_requires_a_fully_installed_body);
#endif
REGISTER_TEST(engine_physics_provider, releases_module_resources_before_replacement_or_shutdown);
REGISTER_TEST(engine_physics_provider, module_publishes_after_the_contact_clock_and_defers_shutdown);
REGISTER_TEST(engine_physics_provider, self_impulse_fallback_preserves_the_lever_arm_for_an_explicit_center);
REGISTER_TEST(engine_physics_provider, world_push_uses_the_simulated_core_with_an_automatic_center);
REGISTER_TEST(engine_physics_provider, loads_the_pre_core_impulse_binary_layout);
#ifdef NMO_COW_ENABLED
REGISTER_TEST(engine_physics_provider, full_surface_name_table_still_shares_bodies_of_known_surfaces);
#endif
TEST_MAIN_END()
