#include "test_framework.h"
#include "../../src/engine/kernel/entity3d/transform.h"
#include "../fixtures/engine_affine_samples.h"

#include <math.h>
#include <string.h>

TEST(engine_affine, missing_channels_match_reference_poses)
{
    for (size_t i = 0; i < sizeof(AffineSamples) / sizeof(AffineSamples[0]); i++) {
        const affine_sample_t *sample = &AffineSamples[i];
        eng_matrix_t matrix, rotation;
        memcpy(&matrix, sample->matrix, sizeof(matrix));
        if (sample->principal) {
            /* Convert the captured right-polar input to the engine's
             * stretch-before-rotation convention. */
            for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) matrix.m[r][c] = sample->matrix[c*4+r];
        }
        eng_matrix_t before = matrix;
        eng_vector_t scale;
        ASSERT_TRUE(eng_matrix_decompose(&matrix, sample->principal, &rotation, &scale));
        const float actual[] = {scale.x, scale.y, scale.z};
        for (int c = 0; c < 3; c++) {
            ASSERT_FLOAT_EQ(sample->scale[c] * sample->reflection, actual[c], 0.00005f * (1 + fabsf(sample->scale[c])));
        }
        /* Independent quaternion rotation through transformed basis vectors. */
        double x = sample->rotation[0], y = sample->rotation[1];
        double z = sample->rotation[2], w = sample->rotation[3];
        double norm = x*x + y*y + z*z + w*w;
        const double expected[3][3] = {
            {1 - 2*(y*y+z*z)/norm, 2*(x*y-w*z)/norm, 2*(x*z+w*y)/norm},
            {2*(x*y+w*z)/norm, 1 - 2*(x*x+z*z)/norm, 2*(y*z-w*x)/norm},
            {2*(x*z-w*y)/norm, 2*(y*z+w*x)/norm, 1 - 2*(x*x+y*y)/norm},
        };
        for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) {
            ASSERT_FLOAT_EQ((float)(sample->principal ? expected[c][r] : expected[r][c]), rotation.m[r][c], 0.00005f);
        }
        ASSERT_EQ(0, memcmp(&matrix, &before, sizeof(matrix)));
        eng_vector_t only_scale;
        ASSERT_TRUE(eng_matrix_decompose(&matrix, sample->principal, NULL, &only_scale));
        ASSERT_EQ(0, memcmp(&scale, &only_scale, sizeof(scale)));
    }
}

TEST(engine_affine, singular_poses_have_finite_channels_and_invalid_inputs_preserve_outputs)
{
    for (int rank = 0; rank <= 2; rank++) {
        eng_matrix_t matrix, rotation;
        eng_matrix_identity(&matrix);
        for (int i = 0; i < 3; i++) matrix.m[i][i] = i < rank ? (float)(i + 2) : 0;
        eng_vector_t scale;
        ASSERT_TRUE(eng_matrix_decompose(&matrix, true, &rotation, &scale));
        ASSERT_FLOAT_EQ(rank >= 1 ? 2 : 0, scale.x, 0.0001f);
        ASSERT_FLOAT_EQ(rank >= 2 ? 3 : 0, scale.y, 0.0001f);
        ASSERT_FLOAT_EQ(0, scale.z, 0.0001f);
        for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) ASSERT_TRUE(isfinite(rotation.m[i][j]));
        ASSERT_TRUE(eng_matrix_decompose(&matrix, false, &rotation, &scale));
        for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) ASSERT_TRUE(isfinite(rotation.m[i][j]));
    }
    eng_matrix_t matrix, before, rotation;
    eng_matrix_identity(&matrix);
    matrix.m[0][1] = NAN;
    eng_matrix_identity(&before);
    before.m[3][0] = 123;
    rotation = before;
    eng_vector_t scale = {2, 3, 4};
    ASSERT_FALSE(eng_matrix_decompose(&matrix, true, &rotation, &scale));
    ASSERT_EQ(0, memcmp(&before, &rotation, sizeof(before)));
    ASSERT_FLOAT_EQ(2, scale.x, 0);
    ASSERT_FLOAT_EQ(3, scale.y, 0);
    ASSERT_FLOAT_EQ(4, scale.z, 0);
}

TEST(engine_affine, matrix_product_rounds_vector_lanes_before_adding_translation)
{
    eng_matrix_t a, b, out;
    eng_matrix_identity(&a);
    eng_matrix_identity(&b);
    a.m[1][0] = 1.0f;
    a.m[3][0] = -16777216.0f;
    b.m[3][0] = 16777216.0f;
    b.m[3][1] = 1.0f;
    eng_matrix_multiply(&out, &a, &b);
    ASSERT_FLOAT_EQ(0.0f, out.m[3][0], 0);
    eng_matrix_multiply(&a, &a, &b);
    ASSERT_FLOAT_EQ(1.0f, a.m[3][0], 0);
}

TEST(engine_affine, normalization_preserves_axes_outside_float_square_range)
{
    eng_vector_t huge_axis = {1.0e30f, 0, 0}, tiny_axis = {0, -1.0e-30f, 0};
    nmo_vector_normalize(&huge_axis);
    nmo_vector_normalize(&tiny_axis);
    ASSERT_FLOAT_EQ(1.0f, huge_axis.x, 0);
    ASSERT_FLOAT_EQ(-1.0f, tiny_axis.y, 0);
}

/* Results of doyaGu/VxMath 9fcdc10 with extended arithmetic. A fused multiply-add
   or a wider sum changes the last bits of each sample. */
TEST(engine_affine, transforms_match_vxmath_bits)
{
    static const nmo_matrix_t turned = {{
        {0x1.49261ep+1f, 0x1.2a228cp-1f, 0x1.1d014cp-5f, 0.0f},
        {-0x1.29b938p-1f, 0x1.491fb8p+1f, -0x1.cbcdfcp-5f, 0.0f},
        {-0x1.7b765p-5f, 0x1.818f68p-5f, 0x1.5167ep+1f, 0.0f},
        {-0x1.d45e2p+3f, 0x1.90719ap-1f, 0x1.2f7906p+4f, 1.0f}}};
    static const eng_vector_t from = {0x1.b83f14p+4f, -0x1.77f44p+2f, 0x1.caee04p+4f};
    static const eng_vector_t moved = {0x1.d1a5bp+5f, 0x1.865e18p+1f, 0x1.7f72eap+6f};
    eng_vector_t point;
    eng_vector_transform(&point, &turned, &from);
    ASSERT_EQ(0, memcmp(&point, &moved, sizeof(point)));

    static const nmo_matrix_t place = {{
        {0x1.dfb3d4p-3f, 0x1.83aeap+0f, 0x1.212e18p+1f, 0.0f},
        {0x1.3412eep+1f, -0x1.2be866p+0f, 0x1.124d9p-1f, 0.0f},
        {0x1.444888p+0f, 0x1.f225dap+0f, -0x1.6f8922p+0f, 0.0f},
        {-0x1.0f2c74p+4f, 0x1.b921dap+3f, 0x1.0623cep+5f, 1.0f}}};
    static const eng_vector_t box_min = {-0x1.c818c4p+4f, 0x1.40f9ecp+2f, 0x1.821bap+2f};
    static const eng_vector_t box_max = {-0x1.b95b7cp+4f, 0x1.6d88a4p+2f, 0x1.0742bcp+3f};
    static const eng_vector_t world_min = {-0x1.f4c7f2p+1f, -0x1.855d88p+4f, -0x1.4610e8p+5f};
    static const eng_vector_t world_max = {0x1.843848p-1f, -0x1.1dafe4p+4f, -0x1.193bdp+5f};
    eng_vector_t low, high;
    eng_box_transform(&place, &box_min, &box_max, &low, &high);
    ASSERT_EQ(0, memcmp(&low, &world_min, sizeof(low)));
    ASSERT_EQ(0, memcmp(&high, &world_max, sizeof(high)));
    low = box_min, high = box_max;
    eng_box_transform(&place, &low, &high, &low, &high);
    ASSERT_EQ(0, memcmp(&low, &world_min, sizeof(low)));
    ASSERT_EQ(0, memcmp(&high, &world_max, sizeof(high)));
}

TEST(engine_affine, full_product_adds_float_pairs)
{
    static const nmo_matrix_t a = {{
        {0x1.dfb3d4p-3f, 0x1.83aeap+0f, 0x1.212e18p+1f, 0x1p-1f},
        {0x1.3412eep+1f, -0x1.2be866p+0f, 0x1.124d9p-1f, -0x1p-2f},
        {0x1.444888p+0f, 0x1.f225dap+0f, -0x1.6f8922p+0f, 0x1p+0f},
        {-0x1.0f2c74p+4f, 0x1.b921dap+3f, 0x1.0623cep+5f, 0x1.99999ap-4f}}};
    static const nmo_matrix_t b = {{
        {0x1.ee689p-1f, -0x1.201f3ap-3f, 0x1.bf7f5ap-3f, 0.0f},
        {0x1.ac65a2p-4f, 0x1.f5cd6cp-1f, 0x1.59bbd8p-3f, 0.0f},
        {-0x1.e7395ap-3f, -0x1.1f0d2cp-3f, 0x1.ec1848p-1f, 0.0f},
        {0x1.12e5e6p+5f, 0x1.13f8cep+5f, -0x1.2fe48ep+4f, 1.0f}}};
    static const nmo_matrix_t expected = {{
        {0x1.509ebp-3f, 0x1.06b372p+1f, 0x1.cae29cp+0f, 0x1.791612p-1f},
        {0x1.4c721cp+1f, -0x1.52959ap-1f, 0x1.09ba8cp-1f, -0x1.87c16p-6f},
        {0x1.a619cap-1f, 0x1.ac961ep+0f, -0x1.fe1044p+0f, 0x1.c121fp-1f},
        {0x1.908b4p+5f, -0x1.719188p+3f, 0x1.384c64p+7f, -0x1.4ac2eap+3f}}};
    eng_matrix_t out;
    eng_matrix_multiply4(&out, &a, &b);
    ASSERT_EQ(0, memcmp(&out, &expected, sizeof(out)));
}

TEST(engine_affine, euler_rotation_keeps_the_last_cosine_wide)
{
    static const struct {
        float angles[3], rows[3][3];
    } samples[] = {
        {{-0x1.00e51ap+1f, 0x1.5aa04cp+0f, -0x1.056bf8p-1f},
         {{0x1.8053e6p-3f, -0x1.ae8c9p-4f, -0x1.f4040cp-1f},
          {-0x1.f51b6ep-1f, 0x1.05f8b8p-4f, -0x1.8f43dcp-3f},
          {0x1.53c6ep-4f, 0x1.fc1c06p-1f, -0x1.743a4p-4f}}},
        {{-0x1.591b14p+1f, -0x1.9e53e2p-1f, -0x1.4c3244p+1f},
         {{-0x1.2de1fap-1f, -0x1.6f1cb8p-2f, 0x1.72907ep-1f},
          {-0x1.78783ep-1f, 0x1.37d5bcp-1f, -0x1.30750ap-2f},
          {-0x1.563c7p-2f, -0x1.6a3abap-1f, -0x1.3ed47p-1f}}},
        {{-0x1.0c01dcp+1f, -0x1.73733cp+0f, -0x1.fe2b6p-1f},
         {{0x1.0a01b2p-4f, -0x1.9b0a7ap-4f, 0x1.fc544p-1f},
          {0x1.88ebd4p-5f, -0x1.fca7acp-1f, -0x1.a827cp-4f},
          {0x1.fe5422p-1f, 0x1.bd321ep-5f, -0x1.e91b6ap-5f}}},
    };
    for (size_t i = 0; i < sizeof(samples) / sizeof(samples[0]); i++) {
        eng_matrix_t m;
        eng_matrix_from_euler(&m, samples[i].angles[0], samples[i].angles[1], samples[i].angles[2]);
        for (int r = 0; r < 3; r++) ASSERT_EQ(0, memcmp(m.m[r], samples[i].rows[r], sizeof(samples[i].rows[r])));
    }
}

TEST(engine_affine, zeros_keep_the_signs_of_the_original_steps)
{
    eng_matrix_t a, b, out;
    eng_matrix_identity(&a);
    eng_matrix_identity(&b);
    b.m[0][0] = b.m[0][1] = b.m[0][2] = -1.0f;
    eng_matrix_multiply(&out, &a, &b);
    ASSERT_TRUE(signbit(out.m[0][3]));
    ASSERT_FALSE(signbit(out.m[1][3]));
    ASSERT_FLOAT_EQ(1.0f, out.m[3][3], 0);
    eng_matrix_multiply(&b, &a, &b); /* in place the column is written */
    ASSERT_FALSE(signbit(b.m[0][3]));

    eng_matrix_inverse(&out, &a);
    for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) {
        ASSERT_FLOAT_EQ(r == c ? 1.0f : 0.0f, out.m[r][c], 0);
        ASSERT_EQ((r + c) & 1, signbit(out.m[r][c]) != 0);
    }
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_affine, transforms_match_vxmath_bits);
REGISTER_TEST(engine_affine, full_product_adds_float_pairs);
REGISTER_TEST(engine_affine, euler_rotation_keeps_the_last_cosine_wide);
REGISTER_TEST(engine_affine, zeros_keep_the_signs_of_the_original_steps);
REGISTER_TEST(engine_affine, matrix_product_rounds_vector_lanes_before_adding_translation);
REGISTER_TEST(engine_affine, normalization_preserves_axes_outside_float_square_range);
REGISTER_TEST(engine_affine, missing_channels_match_reference_poses);
REGISTER_TEST(engine_affine, singular_poses_have_finite_channels_and_invalid_inputs_preserve_outputs);
TEST_MAIN_END()
