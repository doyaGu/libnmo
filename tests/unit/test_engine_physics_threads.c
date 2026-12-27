#include "engine_fixture.h"

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <pthread.h>
#endif

typedef struct physics_thread_test {
    nmo_engine_t *engine;
    unsigned opened, closed, steps;
    nmo_status_t replacement, release, step, pause;
    bool rejected_at_frame_begin, rejected_during_step;
    bool changed_delta;
    float simulated_delta;
} physics_thread_test_t;

#ifdef _WIN32
static unsigned __stdcall call_from_worker(void *user)
#else
static void *call_from_worker(void *user)
#endif
{
    physics_thread_test_t *test = user;
    const nmo_engine_physics_provider_t replacement = {0};
#ifdef NMO_HAS_CHECKPOINTS
    if (nmo_engine_checkpoint_status(test->engine, 0) != NMO_ERR_INVALID_STATE) return 0;
#endif
    test->replacement = nmo_engine_replace_physics_provider(test->engine, &replacement, NULL);
    test->release = nmo_engine_release_physics_provider(test->engine, test);
    test->changed_delta = nmo_engine_set_physics_delta(test->engine, test, 40.0f);
    test->step = nmo_engine_step(test->engine, 20.0f);
    test->pause = nmo_engine_pause(test->engine);
    return 0;
}

static bool foreign_thread_rejected(physics_thread_test_t *test)
{
#ifdef _WIN32
    HANDLE worker = (HANDLE)_beginthreadex(NULL, 0, call_from_worker, test, 0, NULL);
    if (worker == NULL) return false;
    DWORD joined = WaitForSingleObject(worker, INFINITE);
    CloseHandle(worker);
    if (joined != WAIT_OBJECT_0) return false;
#else
    pthread_t worker;
    if (pthread_create(&worker, NULL, call_from_worker, test) != 0) return false;
    if (pthread_join(worker, NULL) != 0) return false;
#endif
    return !test->changed_delta && test->replacement == NMO_ERR_INVALID_STATE && test->release == NMO_ERR_INVALID_STATE &&
           test->step == NMO_ERR_INVALID_STATE && test->pause == NMO_ERR_INVALID_STATE &&
           test->closed == 0;
}

static void open_world(void *user)
{
    ((physics_thread_test_t *)user)->opened++;
}

static void close_world(void *user)
{
    ((physics_thread_test_t *)user)->closed++;
}

static void set_delta_in_frame(const nmo_engine_event_t *event, void *user)
{
    physics_thread_test_t *test = user;
    if (event->kind == NMO_ENGINE_EVENT_FRAME_BEGIN) {
        test->rejected_at_frame_begin = !nmo_engine_set_physics_delta(test->engine, test, 40.0f);
    }
}

static void simulate(void *user, nmo_engine_t *engine, float seconds)
{
    physics_thread_test_t *test = user;
    test->simulated_delta = seconds;
    test->steps++;
    test->rejected_during_step = !nmo_engine_set_physics_delta(engine, test, 40.0f) &&
                                 foreign_thread_rejected(test);
}

TEST(engine_physics_threads, only_the_owner_thread_can_replace_a_provider)
{
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit(&f, NULL);
    physics_thread_test_t test = {.engine = f.engine};
    const nmo_engine_physics_provider_t provider = {.user_data = &test, .simulate = simulate};
    const nmo_engine_physics_world_lifecycle_t hooks = {close_world, open_world};
    ASSERT_EQ(NMO_OK, nmo_engine_replace_physics_provider(f.engine, &provider, &hooks));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(1u, test.opened);

    ASSERT_TRUE(nmo_engine_set_physics_delta(f.engine, &test, 12.0f));
    ASSERT_FALSE(nmo_engine_set_physics_delta(f.engine, &provider, 40.0f));
    ASSERT_FALSE(nmo_engine_set_physics_delta(f.engine, &test, 0.0f));
    ASSERT_TRUE(foreign_thread_rejected(&test));
    ASSERT_TRUE(nmo_engine_is_playing(f.engine));
    nmo_engine_set_trace(f.engine, set_delta_in_frame, &test);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, test.steps);
    ASSERT_TRUE(test.rejected_at_frame_begin);
    ASSERT_TRUE(test.simulated_delta > 0.01399f && test.simulated_delta < 0.01401f);
    ASSERT_TRUE(test.rejected_during_step);

    ASSERT_EQ(NMO_OK, nmo_engine_release_physics_provider(f.engine, &test));
    ASSERT_EQ(1u, test.closed);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_physics_threads, only_the_owner_thread_can_replace_a_provider);
TEST_MAIN_END()
