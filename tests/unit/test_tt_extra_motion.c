#include "test_framework.h"
#include "../../src/bb/terratools/gravity/extra_motion.h"

/* The expected values come from exact rational arithmetic, rounded to double
 * after each operation and to float where TT_Gravity_RT.dll stores one. */

TEST(tt_extra_motion, flight_rounds_once)
{
    static const struct { float position, old, away, force, expected; } cases[] = {
        {47.1112976f, 46.6580238f, 27.4744339f, 0.882071972f, 64.6590652f},
        {-210.452789f, -210.657974f, -196.663437f, 0.899719954f, -222.75676f},
        {131.81189f, 131.483719f, 141.026031f, 0.73233813f, 125.228111f},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const double away = (double)cases[i].position - cases[i].away;
        ASSERT_FLOAT_EQ(cases[i].expected,
                        extra_fly(cases[i].position, cases[i].old, away, 0.5f, cases[i].force), 0.0f);
    }
}

/* Identical inputs on all axes isolate the rounding of position - away.
 * Three flight steps, then check for collection before each chase step.
 * The two adjacent targets share the same rounded positions until the first
 * hit. Rounding all distances early gives hits on 6/6, keeping doubles 7/7. */
TEST(tt_extra_motion, flight_rounding_sets_collection_frame)
{
    static const struct { float target; int hit; } cases[] = {{6.64787054f, 6}, {6.64787102f, 7}};
    static const struct { float x, yz; } path[] = {
        {0.243999988f, 0.244000003f}, {0.759199977f, 0.759200037f}, {1.83216f, 1.83216012f},
        {2.80244708f, 2.80244732f}, {3.67939711f, 3.67939734f}, {4.47150183f, 4.4715023f},
        {5.18648529f, 5.18648624f}, {5.83137321f, 5.83137465f}, {6.41255617f, 6.41255808f},
    };
    const nmo_vector_t away = {-0.26f, -0.26f, -0.26f};
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const float t = cases[i].target;
        const nmo_vector_t target = {t, t, t};
        nmo_vector_t pos = {0.02f, 0.02f, 0.02f}, old = pos;
        int frame = 0;
        for (size_t j = 0; j < sizeof(path) / sizeof(path[0]); j++) {
            nmo_vector_t next;
            if (j < 3) {
                next = extra_flight(pos, old, away, 0.5f, 0.8f);
            } else {
                next.x = extra_chase(t, pos.x, old.x, 0.06f, 0.016f, 0.9f);
                next.y = extra_chase(t, pos.y, old.y, 0.06f, 0.016f, 0.9f);
                next.z = extra_chase(t, pos.z, old.z, 0.06f, 0.016f, 0.9f);
            }
            old = pos;
            pos = next;
            ASSERT_TRUE(pos.x == path[j].x && pos.y == path[j].yz && pos.z == path[j].yz);
            if (j >= 2) {
                frame++;
                if (!(extra_distance2(&pos, &target) > 2.0)) {
                    break;
                }
            }
        }
        ASSERT_EQ(cases[i].hit, frame);
        ASSERT_TRUE(extra_distance2(&pos, &target) <= 2.0);
    }
}

TEST(tt_extra_motion, chase_rounds_once)
{
    static const struct { float target, position, old, force, expected; } cases[] = {
        {-3.16697669f, 0.132535249f, -0.161233023f, 0.0634183884f, 0.393578678f},
        {-6.22553301f, -2.65723705f, -2.71671009f, 0.0702680498f, -2.607723f},
        {-2.65490818f, -1.1355921f, -1.59638095f, 0.0787983164f, -0.722797692f},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        ASSERT_FLOAT_EQ(cases[i].expected,
                        extra_chase(cases[i].target, cases[i].position, cases[i].old, cases[i].force,
                                    0.016f, 0.9f), 0.0f);
    }
}

/* A ball is collected unless its squared distance is greater than the limit */
TEST(tt_extra_motion, distance_is_compared_before_it_is_stored)
{
    static const nmo_vector_t from[] = {{-0.716995001f, -0.375879467f, 0.313624799f},
                                        {-0.742117703f, -0.419879586f, -0.522197783f}};
    static const nmo_vector_t to[] = {{-0.932566822f, -1.75593424f, 0.0923156366f},
                                      {-0.957377195f, 0.669748068f, 0.353230685f}};
    for (size_t i = 0; i < 2; i++) {
        ASSERT_TRUE(extra_distance2(&from[i], &to[i]) > 2.0);
    }
}

TEST(tt_extra_motion, orbit_keeps_the_radius_and_leaves_a_nan)
{
    nmo_vector_t p = {0.0200609658f, 1.35625529f, 0.289371073f};
    extra_to_orbit(&p);
    ASSERT_FLOAT_EQ(0.0289286543f, p.x, 0.0f);
    ASSERT_FLOAT_EQ(1.95577025f, p.y, 0.0f);
    ASSERT_FLOAT_EQ(0.417283773f, p.z, 0.0f);

    p = (nmo_vector_t){0.877470315f, -0.372272491f, 0.787504673f};
    extra_to_orbit(&p);
    ASSERT_FLOAT_EQ(1.41938639f, p.x, 0.0f);
    ASSERT_FLOAT_EQ(-0.602183938f, p.y, 0.0f);
    ASSERT_FLOAT_EQ(1.27385902f, p.z, 0.0f);

    /* The comparison with 2 takes an unordered length for equal */
    p = (nmo_vector_t){1.0f, NAN, 3.0f};
    extra_to_orbit(&p);
    ASSERT_TRUE(p.x == 1.0f && isnan(p.y) && p.z == 3.0f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(tt_extra_motion, flight_rounds_once);
REGISTER_TEST(tt_extra_motion, flight_rounding_sets_collection_frame);
REGISTER_TEST(tt_extra_motion, chase_rounds_once);
REGISTER_TEST(tt_extra_motion, distance_is_compared_before_it_is_stored);
REGISTER_TEST(tt_extra_motion, orbit_keeps_the_radius_and_leaves_a_nan);
TEST_MAIN_END()
