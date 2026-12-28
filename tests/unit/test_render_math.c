#include "test_framework.h"
#include "../../src/render/render_math.h"

/* CKFFStateStore::ComposeTransform: a coefficient's products add up before it rounds */
TEST(render_math, multiply_rounds_each_coefficient_once)
{
    float a[16] = {16777216.0f, 1.0f, -16777216.0f, 0.0f, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const float b[16] = {1, 0, 0, 0, 1, 1, 0, 0, 1, 0, 1, 0, 0, 0, 0, 1};
    float out[16];
    render_multiply(out, a, b);
    ASSERT_FLOAT_EQ(1.0f, out[0], 0.0f);
    ASSERT_FLOAT_EQ(-16777216.0f, out[2], 0.0f);
    /* The result can be an operand */
    render_multiply(a, a, b);
    ASSERT_EQ(0, memcmp(out, a, sizeof(out)));
}

TEST_MAIN_BEGIN()
REGISTER_TEST(render_math, multiply_rounds_each_coefficient_once);
TEST_MAIN_END()
