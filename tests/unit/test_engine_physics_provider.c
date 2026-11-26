#include "engine_fixture.h"
#include "../fixtures/physics_provider_plugin.h"
#include "../../src/platform/platform.h"

static void count_steps(void *data, nmo_engine_t *engine, float seconds)
{
    (void)engine;
    (void)seconds;
    (*(unsigned *)data)++;
}

TEST(engine_physics_provider, releases_module_resources_before_replacement_or_shutdown)
{
    for (int mode = 0; mode < 4; mode++) {
        bool paired = mode < 2, replace = (mode & 1) == 0;
        void *library = nmo_platform_library_open(NMO_TEST_PHYSICS_PROVIDER, NULL);
        ASSERT_NOT_NULL(library);
        void *symbol = NULL;
        ASSERT_EQ(0, nmo_platform_library_symbol(library, "nmo_test_init_physics_provider", &symbol, NULL));
        init_physics_provider_fn init = NULL;
        _Static_assert(sizeof(init) == sizeof(symbol), "dynamic library symbol pointer size");
        memcpy(&init, &symbol, sizeof(init));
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
        init(&loaded, &provider, &lifecycle);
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

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_physics_provider, releases_module_resources_before_replacement_or_shutdown);
TEST_MAIN_END()
