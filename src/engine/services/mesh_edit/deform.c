/** @file mesh_deform.c Runtime vertex deformation and texture sampling. */

#include "mesh_edit.h"
#include "engine/sdk/nmo_engine_mesh_edit.h"

#include <math.h>

#define MM_PI 3.1415926535897932f
#define MM_HALFPI 1.5707963267948966f

static float axis_of(const eng_vector_t *v, int axis)
{
    return axis == 0 ? v->x : axis == 1 ? v->y : v->z;
}

/* The first axis of `axis` that is not 0 (Z when none) */
static int main_axis(const eng_vector_t *axis)
{
    int n = 0;
    while (n < 3 && axis_of(axis, n) == 0.0f) {
        n++;
    }
    return n == 3 ? 2 : n;
}

/* The rotation of `angle` about (x, y, z) (Vx3DMatrixFromRotation), identity for no axis */
static eng_matrix_t rotation(float x, float y, float z, float angle)
{
    eng_matrix_t m;
    eng_matrix_identity(&m);
    if (x != 0.0f || y != 0.0f || z != 0.0f) {
        eng_vector_t axis = {x, y, z};
        eng_matrix_from_rotation(&m, &axis, angle);
    }
    return m;
}

void nmo_engine_mesh_sine(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_vector_t *input_axis,
                          float magnitude, float length, float time)
{
    if (engine == NULL || input_axis == NULL) {
        return;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL) {
        return;
    }
    const nmo_vector_t axis = *input_axis;
    uint32_t count = eng_mesh_edit_vertex_count(engine, copy->mesh);
    for (uint32_t i = 0; i < count; i++) {
        nmo_vector_t *v = &copy->vertices[i].position;
        v->x = v->x + v->x * axis.x * magnitude * (float)cos((double)(length * time + v->x));
        v->y = v->y + v->y * axis.y * magnitude * (float)cos((double)(length * time + v->y));
        v->z = v->z + v->z * axis.z * magnitude * (float)cos((double)(length * time + v->z));
    }
}

/* Ken Perlin's coherent noise in three dimensions (Logics' perlin.cpp, a copy in the DLL with
   tables of its own); the tables come from MSVC's rand() from its first seed */
#define MM_B 0x100
#define MM_BM 0xff
#define MM_N 0x1000

typedef struct mm_perlin {
    int32_t p[MM_B + MM_B + 2];
    float g3[MM_B + MM_B + 2][3];
} mm_perlin_t;

static const mm_perlin_t mm_noise_tables = {
    .p = {
          0, 253, 163, 241,  54, 174, 119, 152, 255,   6,  73, 148, 187, 200, 106,  80,
        115,  32, 205, 160,  64, 121,  51, 112, 125,  97,   5,  63, 221, 193, 251, 235,
        114,  79, 217, 120,  49, 110, 171,  90, 191,  69, 154, 134,  46, 189,  34,  53,
         85, 195, 185, 237,   9, 183, 168, 167,   3,  98,  61, 179, 170, 223,  43,  30,
        145,  56,  94, 219,  86, 140, 190,  44,  72,  68, 207,  35,  38,  52, 103,  25,
        232,  26,  71, 107,  33, 212, 209, 199, 243,  31, 157,  55,  29, 214,  20,  47,
        204, 246,  57, 180, 194,  88, 141, 181, 111,  14, 213, 226, 142, 165,  77,  84,
         17, 173, 188,  42, 216,  50,  78, 113, 245, 126,  18, 131,  87,  83, 144,  10,
        225,  16, 105,   4, 158, 198,  66, 143, 162,  75, 135, 101, 247, 238,  70,  48,
        236, 117, 224, 177, 176, 234,  22, 116,   1, 215, 147, 164, 211,  67,  76,  11,
        218, 184, 159, 197,  93, 172, 182, 146, 138, 153, 104,  36, 139,  27, 155, 228,
        122, 169, 233,  62, 242, 127, 130,  45,  41, 186,  81,  13, 252,  23, 248, 102,
        250,  65,  60,  39,  24,  82, 240,  15, 137, 118,  37, 192, 202, 108,  59,   2,
        254, 151, 249,  99, 196, 231,  91, 150, 124, 123,  96, 210, 128, 109, 175,  40,
        220, 229, 149,  89, 203, 239, 244,  19,  92,  12, 230,   7, 156, 161, 132, 178,
        227,  28,  58,  21, 136,   8,  74, 166, 100, 201, 208, 133, 129,  95, 206, 222,
          0, 253, 163, 241,  54, 174, 119, 152, 255,   6,  73, 148, 187, 200, 106,  80,
        115,  32, 205, 160,  64, 121,  51, 112, 125,  97,   5,  63, 221, 193, 251, 235,
        114,  79, 217, 120,  49, 110, 171,  90, 191,  69, 154, 134,  46, 189,  34,  53,
         85, 195, 185, 237,   9, 183, 168, 167,   3,  98,  61, 179, 170, 223,  43,  30,
        145,  56,  94, 219,  86, 140, 190,  44,  72,  68, 207,  35,  38,  52, 103,  25,
        232,  26,  71, 107,  33, 212, 209, 199, 243,  31, 157,  55,  29, 214,  20,  47,
        204, 246,  57, 180, 194,  88, 141, 181, 111,  14, 213, 226, 142, 165,  77,  84,
         17, 173, 188,  42, 216,  50,  78, 113, 245, 126,  18, 131,  87,  83, 144,  10,
        225,  16, 105,   4, 158, 198,  66, 143, 162,  75, 135, 101, 247, 238,  70,  48,
        236, 117, 224, 177, 176, 234,  22, 116,   1, 215, 147, 164, 211,  67,  76,  11,
        218, 184, 159, 197,  93, 172, 182, 146, 138, 153, 104,  36, 139,  27, 155, 228,
        122, 169, 233,  62, 242, 127, 130,  45,  41, 186,  81,  13, 252,  23, 248, 102,
        250,  65,  60,  39,  24,  82, 240,  15, 137, 118,  37, 192, 202, 108,  59,   2,
        254, 151, 249,  99, 196, 231,  91, 150, 124, 123,  96, 210, 128, 109, 175,  40,
        220, 229, 149,  89, 203, 239, 244,  19,  92,  12, 230,   7, 156, 161, 132, 178,
        227,  28,  58,  21, 136,   8,  74, 166, 100, 201, 208, 133, 129,  95, 206, 222,
          0, 253,
    },
    .g3 = {
        {0x1.85e0ccp-1f, -0x1.6e3fc8p-3f, 0x1.3efdbep-1f},
        {0x1.b80226p-2f, -0x1.1796b2p-1f, 0x1.703394p-1f},
        {0x1.859eacp-1f, 0x1.28c634p-1f, -0x1.2a6ea4p-2f},
        {0x1.96d39ep-4f, 0x1.06be02p-1f, -0x1.b47db8p-1f},
        {0x1.35968p-3f, 0x1.095c6ep-5f, 0x1.f9d832p-1f},
        {0x1.56d12ep-4f, 0x1.6e9fb6p-2f, 0x1.dc2288p-1f},
        {-0x1.7c4662p-2f, -0x1.db57fap-1f, 0x1.95a068p-7f},
        {-0x1.519d24p-1f, 0x1.f3ab2p-4f, -0x1.7bd0c8p-1f},
        {0x1.51a34p-1f, 0x1.91f31cp-2f, 0x1.484246p-1f},
        {-0x1.bdb70ep-1f, 0x1.f6936ap-2f, 0x1.257996p-5f},
        {0x1.3637b4p-2f, 0x1.8d141ap-3f, 0x1.ddbc3p-1f},
        {-0x1.dbc2dcp-1f, 0x1.79cf72p-2f, -0x1.4fd4d8p-6f},
        {0x1.ae2184p-1f, -0x1.56b4b8p-2f, 0x1.b51ffap-2f},
        {0x1.d214d4p-3f, -0x1.5c1608p-1f, 0x1.64ef8ap-1f},
        {-0x1.2530aep-2f, -0x1.c70e3ap-1f, -0x1.6e7cdap-2f},
        {-0x1.2ab70cp-1f, 0x1.e8414ap-2f, -0x1.509f7ep-1f},
        {-0x1.243e4ap-1f, -0x1.6e0ac8p-3f, 0x1.9a5248p-1f},
        {-0x1.db66ep-2f, -0x1.c5647ap-1f, 0x1.19b838p-6f},
        {-0x1.9ba40ep-1f, 0x1.8be52p-3f, -0x1.1fec74p-1f},
        {-0x1.47030ap-3f, 0x1.bafcacp-1f, -0x1.e6b72p-2f},
        {-0x1.c4fb54p-2f, 0x1.6983a8p-1f, -0x1.1b1d14p-1f},
        {0x1.28a7e6p-3f, -0x1.377d18p-2f, -0x1.e210d6p-1f},
        {0x1.66eacep-2f, 0x1.ccf65ap-2f, 0x1.a47f04p-1f},
        {0x1.9ba4e8p-1f, -0x1.e7840cp-2f, -0x1.6cd468p-2f},
        {-0x1.b2a2d2p-1f, -0x1.7cc98ep-2f, -0x1.80a236p-2f},
        {-0x1.4161ecp-4f, -0x1.5ebd54p-1f, 0x1.72d372p-1f},
        {-0x1.e147b6p-2f, -0x1.be2672p-1f, -0x1.2010c2p-3f},
        {0x1.1db2f8p-2f, 0x1.5d6106p-1f, 0x1.59efd6p-1f},
        {-0x1.a26a9cp-1f, -0x1.24e43ap-1f, 0x1.1eea04p-4f},
        {-0x1.fbef0cp-2f, -0x1.ccce4ep-3f, 0x1.ad6326p-1f},
        {0x1.eb766ep-1f, 0x1.dad7d6p-3f, 0x1.42e4bp-3f},
        {0x1.52f32cp-1f, -0x1.67d542p-2f, -0x1.52f32cp-1f},
        {0x1.6357c6p-2f, 0x1.5d44c6p-1f, 0x1.498702p-1f},
        {0x1.03bd02p-1f, 0x1.4e247cp-1f, -0x1.2025aep-1f},
        {0x1.8d254ep-2f, 0x1.470fa8p-4f, -0x1.d62682p-1f},
        {0x1.99da14p-2f, -0x1.e5e826p-2f, 0x1.9166bcp-1f},
        {-0x1.84d276p-1f, 0x1.7085acp-3f, -0x1.401d56p-1f},
        {-0x1.041554p-1f, -0x1.8d597ap-2f, 0x1.89bcbcp-1f},
        {0x1.94107ep-1f, -0x1.18ca6p-1f, 0x1.1b12cap-2f},
        {-0x1.1239f4p-1f, -0x1.ba4cf6p-2f, -0x1.738854p-1f},
        {0x1.6fcb12p-1f, 0x1.2a4d68p-4f, -0x1.623beap-1f},
        {-0x1.76df5cp-5f, 0x1.81492p-2f, -0x1.d9cc16p-1f},
        {-0x1.f9265cp-1f, -0x1.5f689ap-5f, 0x1.421fe2p-3f},
        {-0x1.01d3eep-1f, 0x1.c4c556p-3f, 0x1.ab9deep-1f},
        {-0x1.826564p-3f, 0x1.826564p-3f, -0x1.ed702ep-1f},
        {0x1.c83adap-3f, 0x1.5cc8d2p-1f, 0x1.650caap-1f},
        {-0x1.9aadd4p-5f, 0x1.cbae36p-1f, 0x1.c00374p-2f},
        {-0x1.98470ap-1f, 0x1.03a454p-1f, 0x1.4ee684p-2f},
        {-0x1.25544cp-2f, 0x1.db7a3p-1f, -0x1.e292fp-3f},
        {-0x1.7653b4p-1f, -0x1.50e4eep-1f, 0x1.7156p-3f},
        {-0x1.91a556p-1f, 0x1.2d3cp-1f, 0x1.91a556p-3f},
        {0x1.6631acp-3f, 0x1.b0125p-1f, -0x1.03b0dp-1f},
        {-0x1.03649p-1f, 0x1.43b482p-1f, 0x1.2c1fbap-1f},
        {-0x1.8abb26p-1f, 0x1.0bca86p-1f, -0x1.742014p-2f},
        {0x1.a5e3d8p-1f, -0x1.1da79ap-1f, -0x1.944fbp-4f},
        {-0x1.134756p-1f, -0x1.17ca9cp-2f, 0x1.9867bep-1f},
        {0x1.f3504ap-1f, -0x1.5132e6p-3f, 0x1.2e9d44p-3f},
        {-0x1.5ea664p-1f, 0x1.18851ep-3f, 0x1.6e6de2p-1f},
        {-0x1.4d1012p-1f, -0x1.5e5d6p-1f, 0x1.516366p-2f},
        {-0x1.f856eap-8f, 0x1.ab81acp-1f, -0x1.19b88cp-1f},
        {-0x1.21b2p-2f, 0x1.cf8334p-4f, -0x1.e7a76p-1f},
        {-0x1.540568p-1f, -0x1.6bd294p-1f, 0x1.dc079p-3f},
        {-0x1.3eb706p-1f, 0x1.20061cp-1f, 0x1.169498p-1f},
        {-0x1.596684p-2f, -0x1.dc90bp-1f, -0x1.208ffap-3f},
        {0x1.6f942ep-2f, -0x1.d45dd6p-1f, -0x1.7b6faap-3f},
        {-0x1.f2407cp-3f, -0x1.7d5ab6p-1f, 0x1.3e1d5ap-1f},
        {0x1.582f46p-1f, 0x1.37565p-2f, -0x1.599ce2p-1f},
        {-0x1.8978e6p-2f, -0x1.d4066p-1f, 0x1.091378p-3f},
        {-0x1.90ca66p-1f, 0x1.8f34dcp-3f, -0x1.2e92bap-1f},
        {0x1.8d5a08p-3f, 0x1.8d5a08p-5f, 0x1.f5a81p-1f},
        {0x1.e7cfbp-1f, -0x1.1e6074p-2f, -0x1.e56266p-4f},
        {-0x1.f7acdp-1f, 0x1.3f2912p-5f, -0x1.670e34p-3f},
        {-0x1.a9ffbp-8f, 0x1.3c2bc4p-1f, 0x1.92b3b4p-1f},
        {-0x1.455bbep-2f, 0x1.6078b8p-1f, -0x1.4dd4ccp-1f},
        {0x1.236598p-1f, -0x1.17d56p-1f, -0x1.3a860ap-1f},
        {-0x1.af0146p-2f, -0x1.9b69fp-1f, -0x1.af0146p-2f},
        {-0x1.964deep-1f, 0x1.6de3p-3f, 0x1.29d094p-1f},
        {-0x1.b198bap-1f, -0x1.816b5p-4f, -0x1.0bfc9ep-1f},
        {-0x1.f0db72p-2f, 0x1.8ab31cp-1f, 0x1.a68f9p-2f},
        {-0x1.2e2dbap-4f, 0x1.6e19dep-1f, 0x1.63ee7ap-1f},
        {0x1.521aa6p-1f, 0x1.23528ap-1f, -0x1.f5d70ep-2f},
        {-0x1.ee5fa6p-2f, 0x1.0f3808p-1f, 0x1.650c3p-1f},
        {-0x1.6f1eap-1f, -0x1.4073aep-2f, 0x1.3ee572p-1f},
        {-0x1.2655bp-1f, -0x1.35fda6p-1f, 0x1.19cf5p-1f},
        {-0x1.6b8b7cp-1f, 0x1.381dd8p-5f, 0x1.67ff82p-1f},
        {-0x1.367c72p-1f, 0x1.9714f2p-1f, 0x1.4b2f6ap-7f},
        {-0x1.e1b18ap-1f, -0x1.23b3eep-2f, 0x1.7824a4p-3f},
        {-0x1.e635p-2f, -0x1.aaabe6p-2f, -0x1.8ce758p-1f},
        {0x1.9cffbep-1f, 0x1.2c3068p-1f, 0x1.31ecd8p-4f},
        {-0x1.c7fee8p-1f, 0x1.760ae8p-2f, 0x1.156142p-2f},
        {-0x1.07dc8cp-5f, 0x1.a69738p-1f, 0x1.20993ap-1f},
        {-0x1.363744p-1f, 0x1.6de548p-1f, -0x1.65f0fep-2f},
        {-0x1.7924aep-2f, -0x1.87494p-1f, -0x1.0f125cp-1f},
        {-0x1.f19a84p-3f, 0x1.2f89c6p-1f, -0x1.891b5ap-1f},
        {0x1.305194p-1f, 0x1.9b4e44p-1f, 0x1.305194p-5f},
        {-0x1.45bc82p-1f, -0x1.366334p-2f, 0x1.6b4176p-1f},
        {-0x1.cf5fp-2f, 0x1.914512p-4f, -0x1.c5d12ap-1f},
        {-0x1.03d3cep-1f, 0x1.2db03ep-1f, -0x1.41e5b2p-1f},
        {0x1.65831ap-1f, 0x1.1d9c38p-1f, 0x1.cb5f82p-2f},
        {-0x1.387764p-1f, -0x1.acfabp-2f, -0x1.583e1cp-1f},
        {-0x1.73d1cap-3f, 0x1.90466ap-1f, 0x1.316c54p-1f},
        {-0x1.1033bcp-2f, 0x1.a08d3ap-2f, -0x1.bf7bd4p-1f},
        {-0x1.43c52ep-2f, 0x1.3a04a4p-1f, 0x1.729494p-1f},
        {0x1.455438p-1f, 0x1.36c314p-1f, -0x1.e8cd82p-2f},
        {0x1.e8dbfp-3f, -0x1.f13124p-1f, 0x1.6388aep-8f},
        {-0x1.e07248p-3f, 0x1.c5865cp-1f, -0x1.9a0942p-2f},
        {-0x1.9fadcap-1f, -0x1.973214p-2f, 0x1.b5bc3cp-2f},
        {-0x1.e1001p-2f, -0x1.789294p-1f, -0x1.f3fcb2p-2f},
        {0x1.ca178p-1f, 0x1.c02d28p-2f, 0x1.6ce312p-4f},
        {-0x1.53d916p-2f, -0x1.4c1fcap-1f, -0x1.5ea94ep-1f},
        {0x1.3cb53ep-1f, -0x1.9b2a2cp-3f, -0x1.84f08ap-1f},
        {-0x1.3a95bp-1f, 0x1.1ffa62p-1f, 0x1.1b4862p-1f},
        {-0x1.53ae26p-4f, -0x1.fd853ap-3f, -0x1.ee1496p-1f},
        {0x1.a45128p-2f, 0x1.89242ep-1f, 0x1.f7a7dep-2f},
        {-0x1.5fc2d6p-1f, -0x1.0225b2p-2f, 0x1.5cec9ep-1f},
        {0x1.3cbc16p-1f, -0x1.3cbc16p-1f, 0x1.effe3ap-2f},
        {0x1.57c092p-1f, -0x1.5ef6bcp-1f, 0x1.2076a2p-2f},
        {0x1.e65decp-2f, -0x1.24d00ep-1f, 0x1.567126p-1f},
        {0x1.c997f4p-1f, -0x1.9029acp-4f, -0x1.c0549ep-2f},
        {-0x1.4fdcfp-1f, 0x1.428fcp-1f, 0x1.a9a5fp-2f},
        {0x1.1b163p-1f, 0x1.0b17d4p-1f, -0x1.4caab4p-1f},
        {-0x1.cc398ap-2f, 0x1.6f8484p-2f, -0x1.a2d67p-1f},
        {0x1.e48cp-1f, 0x1.03819cp-4f, 0x1.446202p-2f},
        {0x1.b7bc76p-3f, -0x1.60c5fep-1f, -0x1.626a0ap-1f},
        {0x1.9979bp-1f, 0x1.70026ep-2f, -0x1.ec6836p-2f},
        {-0x1.4e3afap-1f, -0x1.ccb228p-3f, 0x1.725d06p-1f},
        {-0x1.bfe39ap-2f, -0x1.175422p-1f, 0x1.6e0452p-1f},
        {-0x1.df8694p-1f, -0x1.02caaap-2f, -0x1.f1493p-3f},
        {0x1.a08df6p-2f, -0x1.3039a8p-2f, 0x1.ba4bf2p-1f},
        {-0x1.9dc81ap-1f, 0x1.e6939ap-2f, 0x1.644fdep-2f},
        {-0x1.1eb84ap-1f, -0x1.3f9f46p-1f, -0x1.16e2dp-1f},
        {-0x1.bf055p-3f, 0x1.a4b9b4p-7f, 0x1.f39c86p-1f},
        {-0x1.29b55ap-1f, 0x1.fcc28ap-2f, -0x1.49daf6p-1f},
        {0x1.63dae4p-3f, -0x1.0ae42cp-1f, 0x1.abc88p-1f},
        {-0x1.55d26ep-1f, 0x1.454206p-1f, 0x1.8d8996p-2f},
        {-0x1.7447c2p-2f, 0x1.c33fb4p-2f, -0x1.a439bap-1f},
        {-0x1.b76a3p-1f, 0x1.0221aep-1f, 0x1.8a181p-4f},
        {0x1.8e33d8p-3f, -0x1.eacecap-1f, 0x1.a9fbeep-3f},
        {0x1.2b9bbep-1f, 0x1.00076ap-1f, 0x1.46d872p-1f},
        {0x1.b12c76p-2f, -0x1.ad331ap-2f, -0x1.9b50f8p-1f},
        {0x1.87b05ep-1f, -0x1.a0b0bap-2f, -0x1.ff23e2p-2f},
        {0x1.44e982p-2f, -0x1.264294p-1f, 0x1.823762p-1f},
        {0x1.0c0266p-2f, -0x1.a04edp-1f, -0x1.0a38fep-1f},
        {0x1.736938p-1f, 0x1.a7fc36p-2f, -0x1.1986b2p-1f},
        {-0x1.21d044p-1f, -0x1.08832ap-1f, -0x1.48ea56p-1f},
        {-0x1.c2d448p-1f, -0x1.b221cp-3f, 0x1.b221cp-2f},
        {0x1.7c777ap-1f, -0x1.d2efbap-2f, 0x1.f5863ap-2f},
        {0x1.3373c2p-1f, -0x1.4f6702p-1f, -0x1.d59034p-2f},
        {-0x1.41b794p-1f, -0x1.ef3fd8p-2f, 0x1.37f7d6p-1f},
        {0x1.7f816cp-4f, -0x1.4dea12p-1f, 0x1.81289ap-1f},
        {0x1.683b9p-2f, 0x1.bcfe4ap-1f, -0x1.63fea2p-2f},
        {0x1.e9a20ap-1f, 0x1.b86144p-3f, 0x1.959cf6p-3f},
        {0x1.75e664p-3f, 0x1.531372p-1f, -0x1.74113p-1f},
        {-0x1.a25754p-4f, -0x1.68fce6p-1f, 0x1.674d1p-1f},
        {0x1.e63bf4p-5f, -0x1.483544p-3f, -0x1.f877cep-1f},
        {0x1.693cfap-2f, 0x1.c8673p-1f, -0x1.235234p-2f},
        {0x1.2a4e22p-1f, -0x1.2d113ap-1f, -0x1.1f41c2p-1f},
        {-0x1.a179f4p-2f, 0x1.09aab2p-1f, 0x1.80b306p-1f},
        {0x1.e903f4p-1f, -0x1.0399cep-2f, -0x1.39ef94p-3f},
        {-0x1.414064p-1f, 0x1.bd8802p-2f, 0x1.4aa19p-1f},
        {0x1.799802p-3f, -0x1.f535f8p-1f, 0x1.679cf6p-4f},
        {-0x1.5d4e76p-1f, -0x1.74b0e8p-1f, 0x1.189d4cp-4f},
        {0x1.86c7ecp-2f, -0x1.836202p-1f, -0x1.0fd8fcp-1f},
        {0x1.300318p-2f, 0x1.5dc7p-1f, -0x1.559aep-1f},
        {0x1.7f8d3cp-1f, 0x1.2bb49cp-1f, 0x1.3d8b8cp-2f},
        {-0x1.91e85p-1f, -0x1.183aa4p-4f, -0x1.3b41f8p-1f},
        {0x1.1b2776p-1f, -0x1.15ef4ap-1f, 0x1.439adp-1f},
        {-0x1.0278a2p-2f, -0x1.92bbf8p-1f, -0x1.2086aap-1f},
        {0x1.b578d4p-2f, -0x1.32c7dap-1f, 0x1.5aad0ap-1f},
        {0x1.1741d6p-1f, 0x1.fb61fcp-2f, 0x1.5a1f1ep-1f},
        {-0x1.014aa4p-1f, -0x1.6cc48ep-3f, 0x1.b12968p-1f},
        {0x1.fc678cp-2f, -0x1.a847aep-3f, 0x1.af985cp-1f},
        {-0x1.5b7b26p-5f, 0x1.350ec4p-1f, 0x1.979f3cp-1f},
        {-0x1.964c96p-3f, 0x1.5d12eep-1f, -0x1.6884dcp-1f},
        {0x1.686c9ep-1f, -0x1.6ba472p-1f, 0x1.9be9d8p-9f},
        {0x1.c2c69p-2f, -0x1.7f78eap-1f, 0x1.fb1f62p-2f},
        {-0x1.6df944p-1f, 0x1.e9eebcp-3f, -0x1.5075aep-1f},
        {0x1.704b1cp-2f, 0x1.76fd5ap-4f, -0x1.db6eeep-1f},
        {-0x1.a13548p-3f, 0x1.30e202p-3f, -0x1.ef6f44p-1f},
        {0x1.dad97p-1f, -0x1.4e273cp-4f, 0x1.75b95ap-2f},
        {-0x1.13a082p-1f, -0x1.9e4186p-1f, -0x1.e2c146p-3f},
        {0x1.ba3be8p-3f, 0x1.34dca2p-1f, 0x1.8918cep-1f},
        {0x1.6cccdp-1f, -0x1.43e736p-1f, 0x1.36d0f2p-2f},
        {0x1.404db8p-1f, -0x1.83d3b8p-4f, -0x1.8c7bep-1f},
        {-0x1.ca22dap-1f, -0x1.bc0234p-2f, -0x1.b3ef8ap-4f},
        {0x1.7be02cp-3f, -0x1.91f624p-1f, -0x1.2e934ep-1f},
        {-0x1.4ebccp-1f, -0x1.494b6p-1f, -0x1.98375ap-2f},
        {-0x1.b0803p-2f, 0x1.1f535ep-1f, -0x1.6c732ep-1f},
        {0x1.733d72p-1f, -0x1.b1f6p-9f, -0x1.6097ep-1f},
        {-0x1.9c784ap-5f, -0x1.f379aap-1f, 0x1.b63fdp-3f},
        {-0x1.c110a8p-1f, 0x1.54d43p-2f, -0x1.62a572p-2f},
        {-0x1.b1e34ep-2f, 0x1.babe26p-4f, 0x1.cc73d6p-1f},
        {0x1.0686e2p-1f, 0x1.359568p-1f, -0x1.380f6ep-1f},
        {0x1.4f5f82p-1f, -0x1.816dc2p-1f, 0x1.0af6bp-4f},
        {-0x1.a9e4bep-5f, -0x1.d78664p-1f, 0x1.8b78fap-2f},
        {0x1.f9deb8p-2f, 0x1.2f0228p-1f, -0x1.461e86p-1f},
        {0x1.5d7ec4p-1f, -0x1.64945cp-1f, 0x1.c5662ep-3f},
        {0x1.0a4f98p-1f, 0x1.90cfb6p-1f, 0x1.5db382p-2f},
        {0x1.b7eedcp-1f, 0x1.e0ebacp-2f, -0x1.9f572cp-3f},
        {0x1.3ef01p-1f, 0x1.87b482p-1f, -0x1.4e6b9p-3f},
        {0x1.5cffd6p-1f, -0x1.752ffcp-3f, 0x1.6ad234p-1f},
        {0x1.27e238p-1f, -0x1.52271cp-2f, 0x1.7e1cd4p-1f},
        {-0x1.213e2ep-1f, -0x1.a5e11p-3f, -0x1.99184cp-1f},
        {-0x1.5a0168p-1f, 0x1.27c766p-1f, 0x1.d4c818p-2f},
        {0x1.dda688p-1f, 0x1.06ed48p-2f, -0x1.028b76p-2f},
        {-0x1.f31542p-2f, -0x1.413468p-1f, 0x1.36f794p-1f},
        {-0x1.7c0f46p-5f, 0x1.2c50a4p-1f, 0x1.9dfe5ap-1f},
        {0x1.9f094p-4f, -0x1.dfe2b2p-1f, 0x1.558a46p-2f},
        {0x1.19e558p-2f, 0x1.da7564p-1f, 0x1.060b48p-2f},
        {0x1.cb7a04p-1f, 0x1.13af9cp-2f, -0x1.65e87ap-2f},
        {0x1.d4b246p-3f, 0x1.c3f50cp-3f, 0x1.e56f8p-1f},
        {0x1.4f79b6p-1f, 0x1.c945b2p-2f, -0x1.37f886p-1f},
        {0x1.fee81ap-3f, 0x1.5038bep-1f, -0x1.6c658ap-1f},
        {0x1.2a67cap-1f, 0x1.924b72p-1f, 0x1.a8661ap-3f},
        {0x1.de48aep-2f, -0x1.854d04p-3f, -0x1.ba227p-1f},
        {-0x1.b0ed76p-2f, 0x1.575b3ap-2f, 0x1.af0fbep-1f},
        {-0x1.444382p-1f, -0x1.5b8946p-5f, 0x1.8ba1fcp-1f},
        {0x1.7e2dfap-4f, -0x1.199b24p-1f, 0x1.a8ec6p-1f},
        {-0x1.4875eap-1f, 0x1.28cd4p-1f, 0x1.013a6ap-1f},
        {-0x1.1aa242p-1f, -0x1.cec20cp-2f, 0x1.66c8acp-1f},
        {-0x1.6ece8ap-1f, 0x1.33c7cap-1f, 0x1.6a9734p-2f},
        {0x1.e13184p-2f, 0x1.bb99a4p-1f, 0x1.59db96p-3f},
        {-0x1.c3a2a6p-1f, -0x1.7eaa98p-2f, -0x1.25ac98p-2f},
        {-0x1.8f81eap-1f, -0x1.86c258p-2f, 0x1.fb6756p-2f},
        {0x1.060a7cp-3f, 0x1.c7b93p-5f, -0x1.fafe06p-1f},
        {0x1.efa946p-4f, -0x1.f7ec18p-1f, 0x1.085a46p-3f},
        {-0x1.aa9808p-1f, -0x1.f647a6p-2f, 0x1.0575f4p-2f},
        {0x1.48702ap-1f, -0x1.82380cp-1f, -0x1.1ddce2p-3f},
        {0x1.1e8456p-2f, -0x1.2fe1b2p-1f, 0x1.825d2p-1f},
        {-0x1.f4a02cp-2f, 0x1.d34028p-3f, -0x1.af1826p-1f},
        {0x1.50b934p-3f, -0x1.5ba2c2p-1f, 0x1.6e57b8p-1f},
        {0x1.3b821ap-1f, -0x1.329428p-1f, -0x1.05ee6cp-1f},
        {0x1.a451bcp-2f, -0x1.c09c2ap-1f, 0x1.02a874p-2f},
        {0x1.45b392p-2f, -0x1.91f92ap-1f, 0x1.101ae2p-1f},
        {-0x1.0b8f78p-1f, -0x1.b0596cp-1f, 0x1.e1f692p-4f},
        {-0x1.6f8a8p-1f, 0x1.8f39cp-3f, -0x1.56318p-1f},
        {-0x1.67f0ap-1f, 0x1.67f0ap-1f, -0x1.b865aap-4f},
        {0x1.8ee496p-1f, 0x1.ba4038p-3f, 0x1.2d566cp-1f},
        {-0x1.9b84eap-1f, 0x1.305a4cp-1f, 0x1.9b84eap-6f},
        {-0x1.b1e8aep-1f, -0x1.074b52p-1f, 0x1.0d9dp-3f},
        {0x1.ac48c8p-1f, 0x1.d9fd92p-4f, 0x1.123cc4p-1f},
        {0x1.f5df3ep-2f, -0x1.453c4ap-1f, 0x1.319bf6p-1f},
        {-0x1.8ec7f2p-1f, 0x1.04d682p-2f, 0x1.257152p-1f},
        {-0x1.760f0cp-4f, -0x1.bfe2dap-1f, 0x1.e742c2p-2f},
        {-0x1.a16408p-4f, -0x1.217b0ep-1f, 0x1.a312e2p-1f},
        {0x1.89afb8p-1f, 0x1.5a1912p-5f, 0x1.46a142p-1f},
        {0x1.255256p-1f, -0x1.3ffcbap-1f, 0x1.0f811ap-1f},
        {0x1.7d982ap-1f, 0x1.06589cp-2f, -0x1.3b27f4p-1f},
        {0x1.f0ded2p-3f, 0x1.c776eap-1f, 0x1.8c5034p-2f},
        {-0x1.4efba8p-1f, 0x1.795c42p-1f, 0x1.5b1742p-3f},
        {-0x1.f4b606p-2f, 0x1.2c6d36p-1f, -0x1.4a7822p-1f},
        {-0x1.cc05ap-2f, -0x1.8b640ap-2f, -0x1.9c7fcp-1f},
        {0x1.257ddcp-1f, -0x1.8bd3dap-1f, 0x1.160b72p-2f},
        {0x1.81094ep-1f, -0x1.a04168p-5f, 0x1.507924p-1f},
        {0x1.6fa83p-2f, 0x1.c7cb4p-1f, -0x1.1f131cp-2f},
        {0x1.4d42d4p-1f, 0x1.2e5704p-5f, 0x1.843b6p-1f},
        {0x1.85e0ccp-1f, -0x1.6e3fc8p-3f, 0x1.3efdbep-1f},
        {0x1.b80226p-2f, -0x1.1796b2p-1f, 0x1.703394p-1f},
        {0x1.859eacp-1f, 0x1.28c634p-1f, -0x1.2a6ea4p-2f},
        {0x1.96d39ep-4f, 0x1.06be02p-1f, -0x1.b47db8p-1f},
        {0x1.35968p-3f, 0x1.095c6ep-5f, 0x1.f9d832p-1f},
        {0x1.56d12ep-4f, 0x1.6e9fb6p-2f, 0x1.dc2288p-1f},
        {-0x1.7c4662p-2f, -0x1.db57fap-1f, 0x1.95a068p-7f},
        {-0x1.519d24p-1f, 0x1.f3ab2p-4f, -0x1.7bd0c8p-1f},
        {0x1.51a34p-1f, 0x1.91f31cp-2f, 0x1.484246p-1f},
        {-0x1.bdb70ep-1f, 0x1.f6936ap-2f, 0x1.257996p-5f},
        {0x1.3637b4p-2f, 0x1.8d141ap-3f, 0x1.ddbc3p-1f},
        {-0x1.dbc2dcp-1f, 0x1.79cf72p-2f, -0x1.4fd4d8p-6f},
        {0x1.ae2184p-1f, -0x1.56b4b8p-2f, 0x1.b51ffap-2f},
        {0x1.d214d4p-3f, -0x1.5c1608p-1f, 0x1.64ef8ap-1f},
        {-0x1.2530aep-2f, -0x1.c70e3ap-1f, -0x1.6e7cdap-2f},
        {-0x1.2ab70cp-1f, 0x1.e8414ap-2f, -0x1.509f7ep-1f},
        {-0x1.243e4ap-1f, -0x1.6e0ac8p-3f, 0x1.9a5248p-1f},
        {-0x1.db66ep-2f, -0x1.c5647ap-1f, 0x1.19b838p-6f},
        {-0x1.9ba40ep-1f, 0x1.8be52p-3f, -0x1.1fec74p-1f},
        {-0x1.47030ap-3f, 0x1.bafcacp-1f, -0x1.e6b72p-2f},
        {-0x1.c4fb54p-2f, 0x1.6983a8p-1f, -0x1.1b1d14p-1f},
        {0x1.28a7e6p-3f, -0x1.377d18p-2f, -0x1.e210d6p-1f},
        {0x1.66eacep-2f, 0x1.ccf65ap-2f, 0x1.a47f04p-1f},
        {0x1.9ba4e8p-1f, -0x1.e7840cp-2f, -0x1.6cd468p-2f},
        {-0x1.b2a2d2p-1f, -0x1.7cc98ep-2f, -0x1.80a236p-2f},
        {-0x1.4161ecp-4f, -0x1.5ebd54p-1f, 0x1.72d372p-1f},
        {-0x1.e147b6p-2f, -0x1.be2672p-1f, -0x1.2010c2p-3f},
        {0x1.1db2f8p-2f, 0x1.5d6106p-1f, 0x1.59efd6p-1f},
        {-0x1.a26a9cp-1f, -0x1.24e43ap-1f, 0x1.1eea04p-4f},
        {-0x1.fbef0cp-2f, -0x1.ccce4ep-3f, 0x1.ad6326p-1f},
        {0x1.eb766ep-1f, 0x1.dad7d6p-3f, 0x1.42e4bp-3f},
        {0x1.52f32cp-1f, -0x1.67d542p-2f, -0x1.52f32cp-1f},
        {0x1.6357c6p-2f, 0x1.5d44c6p-1f, 0x1.498702p-1f},
        {0x1.03bd02p-1f, 0x1.4e247cp-1f, -0x1.2025aep-1f},
        {0x1.8d254ep-2f, 0x1.470fa8p-4f, -0x1.d62682p-1f},
        {0x1.99da14p-2f, -0x1.e5e826p-2f, 0x1.9166bcp-1f},
        {-0x1.84d276p-1f, 0x1.7085acp-3f, -0x1.401d56p-1f},
        {-0x1.041554p-1f, -0x1.8d597ap-2f, 0x1.89bcbcp-1f},
        {0x1.94107ep-1f, -0x1.18ca6p-1f, 0x1.1b12cap-2f},
        {-0x1.1239f4p-1f, -0x1.ba4cf6p-2f, -0x1.738854p-1f},
        {0x1.6fcb12p-1f, 0x1.2a4d68p-4f, -0x1.623beap-1f},
        {-0x1.76df5cp-5f, 0x1.81492p-2f, -0x1.d9cc16p-1f},
        {-0x1.f9265cp-1f, -0x1.5f689ap-5f, 0x1.421fe2p-3f},
        {-0x1.01d3eep-1f, 0x1.c4c556p-3f, 0x1.ab9deep-1f},
        {-0x1.826564p-3f, 0x1.826564p-3f, -0x1.ed702ep-1f},
        {0x1.c83adap-3f, 0x1.5cc8d2p-1f, 0x1.650caap-1f},
        {-0x1.9aadd4p-5f, 0x1.cbae36p-1f, 0x1.c00374p-2f},
        {-0x1.98470ap-1f, 0x1.03a454p-1f, 0x1.4ee684p-2f},
        {-0x1.25544cp-2f, 0x1.db7a3p-1f, -0x1.e292fp-3f},
        {-0x1.7653b4p-1f, -0x1.50e4eep-1f, 0x1.7156p-3f},
        {-0x1.91a556p-1f, 0x1.2d3cp-1f, 0x1.91a556p-3f},
        {0x1.6631acp-3f, 0x1.b0125p-1f, -0x1.03b0dp-1f},
        {-0x1.03649p-1f, 0x1.43b482p-1f, 0x1.2c1fbap-1f},
        {-0x1.8abb26p-1f, 0x1.0bca86p-1f, -0x1.742014p-2f},
        {0x1.a5e3d8p-1f, -0x1.1da79ap-1f, -0x1.944fbp-4f},
        {-0x1.134756p-1f, -0x1.17ca9cp-2f, 0x1.9867bep-1f},
        {0x1.f3504ap-1f, -0x1.5132e6p-3f, 0x1.2e9d44p-3f},
        {-0x1.5ea664p-1f, 0x1.18851ep-3f, 0x1.6e6de2p-1f},
        {-0x1.4d1012p-1f, -0x1.5e5d6p-1f, 0x1.516366p-2f},
        {-0x1.f856eap-8f, 0x1.ab81acp-1f, -0x1.19b88cp-1f},
        {-0x1.21b2p-2f, 0x1.cf8334p-4f, -0x1.e7a76p-1f},
        {-0x1.540568p-1f, -0x1.6bd294p-1f, 0x1.dc079p-3f},
        {-0x1.3eb706p-1f, 0x1.20061cp-1f, 0x1.169498p-1f},
        {-0x1.596684p-2f, -0x1.dc90bp-1f, -0x1.208ffap-3f},
        {0x1.6f942ep-2f, -0x1.d45dd6p-1f, -0x1.7b6faap-3f},
        {-0x1.f2407cp-3f, -0x1.7d5ab6p-1f, 0x1.3e1d5ap-1f},
        {0x1.582f46p-1f, 0x1.37565p-2f, -0x1.599ce2p-1f},
        {-0x1.8978e6p-2f, -0x1.d4066p-1f, 0x1.091378p-3f},
        {-0x1.90ca66p-1f, 0x1.8f34dcp-3f, -0x1.2e92bap-1f},
        {0x1.8d5a08p-3f, 0x1.8d5a08p-5f, 0x1.f5a81p-1f},
        {0x1.e7cfbp-1f, -0x1.1e6074p-2f, -0x1.e56266p-4f},
        {-0x1.f7acdp-1f, 0x1.3f2912p-5f, -0x1.670e34p-3f},
        {-0x1.a9ffbp-8f, 0x1.3c2bc4p-1f, 0x1.92b3b4p-1f},
        {-0x1.455bbep-2f, 0x1.6078b8p-1f, -0x1.4dd4ccp-1f},
        {0x1.236598p-1f, -0x1.17d56p-1f, -0x1.3a860ap-1f},
        {-0x1.af0146p-2f, -0x1.9b69fp-1f, -0x1.af0146p-2f},
        {-0x1.964deep-1f, 0x1.6de3p-3f, 0x1.29d094p-1f},
        {-0x1.b198bap-1f, -0x1.816b5p-4f, -0x1.0bfc9ep-1f},
        {-0x1.f0db72p-2f, 0x1.8ab31cp-1f, 0x1.a68f9p-2f},
        {-0x1.2e2dbap-4f, 0x1.6e19dep-1f, 0x1.63ee7ap-1f},
        {0x1.521aa6p-1f, 0x1.23528ap-1f, -0x1.f5d70ep-2f},
        {-0x1.ee5fa6p-2f, 0x1.0f3808p-1f, 0x1.650c3p-1f},
        {-0x1.6f1eap-1f, -0x1.4073aep-2f, 0x1.3ee572p-1f},
        {-0x1.2655bp-1f, -0x1.35fda6p-1f, 0x1.19cf5p-1f},
        {-0x1.6b8b7cp-1f, 0x1.381dd8p-5f, 0x1.67ff82p-1f},
        {-0x1.367c72p-1f, 0x1.9714f2p-1f, 0x1.4b2f6ap-7f},
        {-0x1.e1b18ap-1f, -0x1.23b3eep-2f, 0x1.7824a4p-3f},
        {-0x1.e635p-2f, -0x1.aaabe6p-2f, -0x1.8ce758p-1f},
        {0x1.9cffbep-1f, 0x1.2c3068p-1f, 0x1.31ecd8p-4f},
        {-0x1.c7fee8p-1f, 0x1.760ae8p-2f, 0x1.156142p-2f},
        {-0x1.07dc8cp-5f, 0x1.a69738p-1f, 0x1.20993ap-1f},
        {-0x1.363744p-1f, 0x1.6de548p-1f, -0x1.65f0fep-2f},
        {-0x1.7924aep-2f, -0x1.87494p-1f, -0x1.0f125cp-1f},
        {-0x1.f19a84p-3f, 0x1.2f89c6p-1f, -0x1.891b5ap-1f},
        {0x1.305194p-1f, 0x1.9b4e44p-1f, 0x1.305194p-5f},
        {-0x1.45bc82p-1f, -0x1.366334p-2f, 0x1.6b4176p-1f},
        {-0x1.cf5fp-2f, 0x1.914512p-4f, -0x1.c5d12ap-1f},
        {-0x1.03d3cep-1f, 0x1.2db03ep-1f, -0x1.41e5b2p-1f},
        {0x1.65831ap-1f, 0x1.1d9c38p-1f, 0x1.cb5f82p-2f},
        {-0x1.387764p-1f, -0x1.acfabp-2f, -0x1.583e1cp-1f},
        {-0x1.73d1cap-3f, 0x1.90466ap-1f, 0x1.316c54p-1f},
        {-0x1.1033bcp-2f, 0x1.a08d3ap-2f, -0x1.bf7bd4p-1f},
        {-0x1.43c52ep-2f, 0x1.3a04a4p-1f, 0x1.729494p-1f},
        {0x1.455438p-1f, 0x1.36c314p-1f, -0x1.e8cd82p-2f},
        {0x1.e8dbfp-3f, -0x1.f13124p-1f, 0x1.6388aep-8f},
        {-0x1.e07248p-3f, 0x1.c5865cp-1f, -0x1.9a0942p-2f},
        {-0x1.9fadcap-1f, -0x1.973214p-2f, 0x1.b5bc3cp-2f},
        {-0x1.e1001p-2f, -0x1.789294p-1f, -0x1.f3fcb2p-2f},
        {0x1.ca178p-1f, 0x1.c02d28p-2f, 0x1.6ce312p-4f},
        {-0x1.53d916p-2f, -0x1.4c1fcap-1f, -0x1.5ea94ep-1f},
        {0x1.3cb53ep-1f, -0x1.9b2a2cp-3f, -0x1.84f08ap-1f},
        {-0x1.3a95bp-1f, 0x1.1ffa62p-1f, 0x1.1b4862p-1f},
        {-0x1.53ae26p-4f, -0x1.fd853ap-3f, -0x1.ee1496p-1f},
        {0x1.a45128p-2f, 0x1.89242ep-1f, 0x1.f7a7dep-2f},
        {-0x1.5fc2d6p-1f, -0x1.0225b2p-2f, 0x1.5cec9ep-1f},
        {0x1.3cbc16p-1f, -0x1.3cbc16p-1f, 0x1.effe3ap-2f},
        {0x1.57c092p-1f, -0x1.5ef6bcp-1f, 0x1.2076a2p-2f},
        {0x1.e65decp-2f, -0x1.24d00ep-1f, 0x1.567126p-1f},
        {0x1.c997f4p-1f, -0x1.9029acp-4f, -0x1.c0549ep-2f},
        {-0x1.4fdcfp-1f, 0x1.428fcp-1f, 0x1.a9a5fp-2f},
        {0x1.1b163p-1f, 0x1.0b17d4p-1f, -0x1.4caab4p-1f},
        {-0x1.cc398ap-2f, 0x1.6f8484p-2f, -0x1.a2d67p-1f},
        {0x1.e48cp-1f, 0x1.03819cp-4f, 0x1.446202p-2f},
        {0x1.b7bc76p-3f, -0x1.60c5fep-1f, -0x1.626a0ap-1f},
        {0x1.9979bp-1f, 0x1.70026ep-2f, -0x1.ec6836p-2f},
        {-0x1.4e3afap-1f, -0x1.ccb228p-3f, 0x1.725d06p-1f},
        {-0x1.bfe39ap-2f, -0x1.175422p-1f, 0x1.6e0452p-1f},
        {-0x1.df8694p-1f, -0x1.02caaap-2f, -0x1.f1493p-3f},
        {0x1.a08df6p-2f, -0x1.3039a8p-2f, 0x1.ba4bf2p-1f},
        {-0x1.9dc81ap-1f, 0x1.e6939ap-2f, 0x1.644fdep-2f},
        {-0x1.1eb84ap-1f, -0x1.3f9f46p-1f, -0x1.16e2dp-1f},
        {-0x1.bf055p-3f, 0x1.a4b9b4p-7f, 0x1.f39c86p-1f},
        {-0x1.29b55ap-1f, 0x1.fcc28ap-2f, -0x1.49daf6p-1f},
        {0x1.63dae4p-3f, -0x1.0ae42cp-1f, 0x1.abc88p-1f},
        {-0x1.55d26ep-1f, 0x1.454206p-1f, 0x1.8d8996p-2f},
        {-0x1.7447c2p-2f, 0x1.c33fb4p-2f, -0x1.a439bap-1f},
        {-0x1.b76a3p-1f, 0x1.0221aep-1f, 0x1.8a181p-4f},
        {0x1.8e33d8p-3f, -0x1.eacecap-1f, 0x1.a9fbeep-3f},
        {0x1.2b9bbep-1f, 0x1.00076ap-1f, 0x1.46d872p-1f},
        {0x1.b12c76p-2f, -0x1.ad331ap-2f, -0x1.9b50f8p-1f},
        {0x1.87b05ep-1f, -0x1.a0b0bap-2f, -0x1.ff23e2p-2f},
        {0x1.44e982p-2f, -0x1.264294p-1f, 0x1.823762p-1f},
        {0x1.0c0266p-2f, -0x1.a04edp-1f, -0x1.0a38fep-1f},
        {0x1.736938p-1f, 0x1.a7fc36p-2f, -0x1.1986b2p-1f},
        {-0x1.21d044p-1f, -0x1.08832ap-1f, -0x1.48ea56p-1f},
        {-0x1.c2d448p-1f, -0x1.b221cp-3f, 0x1.b221cp-2f},
        {0x1.7c777ap-1f, -0x1.d2efbap-2f, 0x1.f5863ap-2f},
        {0x1.3373c2p-1f, -0x1.4f6702p-1f, -0x1.d59034p-2f},
        {-0x1.41b794p-1f, -0x1.ef3fd8p-2f, 0x1.37f7d6p-1f},
        {0x1.7f816cp-4f, -0x1.4dea12p-1f, 0x1.81289ap-1f},
        {0x1.683b9p-2f, 0x1.bcfe4ap-1f, -0x1.63fea2p-2f},
        {0x1.e9a20ap-1f, 0x1.b86144p-3f, 0x1.959cf6p-3f},
        {0x1.75e664p-3f, 0x1.531372p-1f, -0x1.74113p-1f},
        {-0x1.a25754p-4f, -0x1.68fce6p-1f, 0x1.674d1p-1f},
        {0x1.e63bf4p-5f, -0x1.483544p-3f, -0x1.f877cep-1f},
        {0x1.693cfap-2f, 0x1.c8673p-1f, -0x1.235234p-2f},
        {0x1.2a4e22p-1f, -0x1.2d113ap-1f, -0x1.1f41c2p-1f},
        {-0x1.a179f4p-2f, 0x1.09aab2p-1f, 0x1.80b306p-1f},
        {0x1.e903f4p-1f, -0x1.0399cep-2f, -0x1.39ef94p-3f},
        {-0x1.414064p-1f, 0x1.bd8802p-2f, 0x1.4aa19p-1f},
        {0x1.799802p-3f, -0x1.f535f8p-1f, 0x1.679cf6p-4f},
        {-0x1.5d4e76p-1f, -0x1.74b0e8p-1f, 0x1.189d4cp-4f},
        {0x1.86c7ecp-2f, -0x1.836202p-1f, -0x1.0fd8fcp-1f},
        {0x1.300318p-2f, 0x1.5dc7p-1f, -0x1.559aep-1f},
        {0x1.7f8d3cp-1f, 0x1.2bb49cp-1f, 0x1.3d8b8cp-2f},
        {-0x1.91e85p-1f, -0x1.183aa4p-4f, -0x1.3b41f8p-1f},
        {0x1.1b2776p-1f, -0x1.15ef4ap-1f, 0x1.439adp-1f},
        {-0x1.0278a2p-2f, -0x1.92bbf8p-1f, -0x1.2086aap-1f},
        {0x1.b578d4p-2f, -0x1.32c7dap-1f, 0x1.5aad0ap-1f},
        {0x1.1741d6p-1f, 0x1.fb61fcp-2f, 0x1.5a1f1ep-1f},
        {-0x1.014aa4p-1f, -0x1.6cc48ep-3f, 0x1.b12968p-1f},
        {0x1.fc678cp-2f, -0x1.a847aep-3f, 0x1.af985cp-1f},
        {-0x1.5b7b26p-5f, 0x1.350ec4p-1f, 0x1.979f3cp-1f},
        {-0x1.964c96p-3f, 0x1.5d12eep-1f, -0x1.6884dcp-1f},
        {0x1.686c9ep-1f, -0x1.6ba472p-1f, 0x1.9be9d8p-9f},
        {0x1.c2c69p-2f, -0x1.7f78eap-1f, 0x1.fb1f62p-2f},
        {-0x1.6df944p-1f, 0x1.e9eebcp-3f, -0x1.5075aep-1f},
        {0x1.704b1cp-2f, 0x1.76fd5ap-4f, -0x1.db6eeep-1f},
        {-0x1.a13548p-3f, 0x1.30e202p-3f, -0x1.ef6f44p-1f},
        {0x1.dad97p-1f, -0x1.4e273cp-4f, 0x1.75b95ap-2f},
        {-0x1.13a082p-1f, -0x1.9e4186p-1f, -0x1.e2c146p-3f},
        {0x1.ba3be8p-3f, 0x1.34dca2p-1f, 0x1.8918cep-1f},
        {0x1.6cccdp-1f, -0x1.43e736p-1f, 0x1.36d0f2p-2f},
        {0x1.404db8p-1f, -0x1.83d3b8p-4f, -0x1.8c7bep-1f},
        {-0x1.ca22dap-1f, -0x1.bc0234p-2f, -0x1.b3ef8ap-4f},
        {0x1.7be02cp-3f, -0x1.91f624p-1f, -0x1.2e934ep-1f},
        {-0x1.4ebccp-1f, -0x1.494b6p-1f, -0x1.98375ap-2f},
        {-0x1.b0803p-2f, 0x1.1f535ep-1f, -0x1.6c732ep-1f},
        {0x1.733d72p-1f, -0x1.b1f6p-9f, -0x1.6097ep-1f},
        {-0x1.9c784ap-5f, -0x1.f379aap-1f, 0x1.b63fdp-3f},
        {-0x1.c110a8p-1f, 0x1.54d43p-2f, -0x1.62a572p-2f},
        {-0x1.b1e34ep-2f, 0x1.babe26p-4f, 0x1.cc73d6p-1f},
        {0x1.0686e2p-1f, 0x1.359568p-1f, -0x1.380f6ep-1f},
        {0x1.4f5f82p-1f, -0x1.816dc2p-1f, 0x1.0af6bp-4f},
        {-0x1.a9e4bep-5f, -0x1.d78664p-1f, 0x1.8b78fap-2f},
        {0x1.f9deb8p-2f, 0x1.2f0228p-1f, -0x1.461e86p-1f},
        {0x1.5d7ec4p-1f, -0x1.64945cp-1f, 0x1.c5662ep-3f},
        {0x1.0a4f98p-1f, 0x1.90cfb6p-1f, 0x1.5db382p-2f},
        {0x1.b7eedcp-1f, 0x1.e0ebacp-2f, -0x1.9f572cp-3f},
        {0x1.3ef01p-1f, 0x1.87b482p-1f, -0x1.4e6b9p-3f},
        {0x1.5cffd6p-1f, -0x1.752ffcp-3f, 0x1.6ad234p-1f},
        {0x1.27e238p-1f, -0x1.52271cp-2f, 0x1.7e1cd4p-1f},
        {-0x1.213e2ep-1f, -0x1.a5e11p-3f, -0x1.99184cp-1f},
        {-0x1.5a0168p-1f, 0x1.27c766p-1f, 0x1.d4c818p-2f},
        {0x1.dda688p-1f, 0x1.06ed48p-2f, -0x1.028b76p-2f},
        {-0x1.f31542p-2f, -0x1.413468p-1f, 0x1.36f794p-1f},
        {-0x1.7c0f46p-5f, 0x1.2c50a4p-1f, 0x1.9dfe5ap-1f},
        {0x1.9f094p-4f, -0x1.dfe2b2p-1f, 0x1.558a46p-2f},
        {0x1.19e558p-2f, 0x1.da7564p-1f, 0x1.060b48p-2f},
        {0x1.cb7a04p-1f, 0x1.13af9cp-2f, -0x1.65e87ap-2f},
        {0x1.d4b246p-3f, 0x1.c3f50cp-3f, 0x1.e56f8p-1f},
        {0x1.4f79b6p-1f, 0x1.c945b2p-2f, -0x1.37f886p-1f},
        {0x1.fee81ap-3f, 0x1.5038bep-1f, -0x1.6c658ap-1f},
        {0x1.2a67cap-1f, 0x1.924b72p-1f, 0x1.a8661ap-3f},
        {0x1.de48aep-2f, -0x1.854d04p-3f, -0x1.ba227p-1f},
        {-0x1.b0ed76p-2f, 0x1.575b3ap-2f, 0x1.af0fbep-1f},
        {-0x1.444382p-1f, -0x1.5b8946p-5f, 0x1.8ba1fcp-1f},
        {0x1.7e2dfap-4f, -0x1.199b24p-1f, 0x1.a8ec6p-1f},
        {-0x1.4875eap-1f, 0x1.28cd4p-1f, 0x1.013a6ap-1f},
        {-0x1.1aa242p-1f, -0x1.cec20cp-2f, 0x1.66c8acp-1f},
        {-0x1.6ece8ap-1f, 0x1.33c7cap-1f, 0x1.6a9734p-2f},
        {0x1.e13184p-2f, 0x1.bb99a4p-1f, 0x1.59db96p-3f},
        {-0x1.c3a2a6p-1f, -0x1.7eaa98p-2f, -0x1.25ac98p-2f},
        {-0x1.8f81eap-1f, -0x1.86c258p-2f, 0x1.fb6756p-2f},
        {0x1.060a7cp-3f, 0x1.c7b93p-5f, -0x1.fafe06p-1f},
        {0x1.efa946p-4f, -0x1.f7ec18p-1f, 0x1.085a46p-3f},
        {-0x1.aa9808p-1f, -0x1.f647a6p-2f, 0x1.0575f4p-2f},
        {0x1.48702ap-1f, -0x1.82380cp-1f, -0x1.1ddce2p-3f},
        {0x1.1e8456p-2f, -0x1.2fe1b2p-1f, 0x1.825d2p-1f},
        {-0x1.f4a02cp-2f, 0x1.d34028p-3f, -0x1.af1826p-1f},
        {0x1.50b934p-3f, -0x1.5ba2c2p-1f, 0x1.6e57b8p-1f},
        {0x1.3b821ap-1f, -0x1.329428p-1f, -0x1.05ee6cp-1f},
        {0x1.a451bcp-2f, -0x1.c09c2ap-1f, 0x1.02a874p-2f},
        {0x1.45b392p-2f, -0x1.91f92ap-1f, 0x1.101ae2p-1f},
        {-0x1.0b8f78p-1f, -0x1.b0596cp-1f, 0x1.e1f692p-4f},
        {-0x1.6f8a8p-1f, 0x1.8f39cp-3f, -0x1.56318p-1f},
        {-0x1.67f0ap-1f, 0x1.67f0ap-1f, -0x1.b865aap-4f},
        {0x1.8ee496p-1f, 0x1.ba4038p-3f, 0x1.2d566cp-1f},
        {-0x1.9b84eap-1f, 0x1.305a4cp-1f, 0x1.9b84eap-6f},
        {-0x1.b1e8aep-1f, -0x1.074b52p-1f, 0x1.0d9dp-3f},
        {0x1.ac48c8p-1f, 0x1.d9fd92p-4f, 0x1.123cc4p-1f},
        {0x1.f5df3ep-2f, -0x1.453c4ap-1f, 0x1.319bf6p-1f},
        {-0x1.8ec7f2p-1f, 0x1.04d682p-2f, 0x1.257152p-1f},
        {-0x1.760f0cp-4f, -0x1.bfe2dap-1f, 0x1.e742c2p-2f},
        {-0x1.a16408p-4f, -0x1.217b0ep-1f, 0x1.a312e2p-1f},
        {0x1.89afb8p-1f, 0x1.5a1912p-5f, 0x1.46a142p-1f},
        {0x1.255256p-1f, -0x1.3ffcbap-1f, 0x1.0f811ap-1f},
        {0x1.7d982ap-1f, 0x1.06589cp-2f, -0x1.3b27f4p-1f},
        {0x1.f0ded2p-3f, 0x1.c776eap-1f, 0x1.8c5034p-2f},
        {-0x1.4efba8p-1f, 0x1.795c42p-1f, 0x1.5b1742p-3f},
        {-0x1.f4b606p-2f, 0x1.2c6d36p-1f, -0x1.4a7822p-1f},
        {-0x1.cc05ap-2f, -0x1.8b640ap-2f, -0x1.9c7fcp-1f},
        {0x1.257ddcp-1f, -0x1.8bd3dap-1f, 0x1.160b72p-2f},
        {0x1.81094ep-1f, -0x1.a04168p-5f, 0x1.507924p-1f},
        {0x1.6fa83p-2f, 0x1.c7cb4p-1f, -0x1.1f131cp-2f},
        {0x1.4d42d4p-1f, 0x1.2e5704p-5f, 0x1.843b6p-1f},
        {0x1.85e0ccp-1f, -0x1.6e3fc8p-3f, 0x1.3efdbep-1f},
        {0x1.b80226p-2f, -0x1.1796b2p-1f, 0x1.703394p-1f},
    },
};

static float mm_lerp(float t, float a, float b)
{
    return a + t * (b - a);
}

static float mm_noise3(const mm_perlin_t *tab, const float vec[3])
{
    int32_t b0[3], b1[3];
    float r0[3], r1[3];
    for (int i = 0; i < 3; i++) {
        float t = vec[i] + MM_N;
        b0[i] = ((int32_t)t) & MM_BM;
        b1[i] = (b0[i] + 1) & MM_BM;
        r0[i] = t - (float)(int32_t)t;
        r1[i] = r0[i] - 1.0f;
    }
    int32_t i = tab->p[b0[0]], j = tab->p[b1[0]];
    int32_t b00 = tab->p[i + b0[1]], b10 = tab->p[j + b0[1]], b01 = tab->p[i + b1[1]],
            b11 = tab->p[j + b1[1]];
    float t = r0[0] * r0[0] * (3.0f - 2.0f * r0[0]);
    float sy = r0[1] * r0[1] * (3.0f - 2.0f * r0[1]);
    float sz = r0[2] * r0[2] * (3.0f - 2.0f * r0[2]);
#define MM_AT3(q, rx, ry, rz) ((rx) * (q)[0] + (ry) * (q)[1] + (rz) * (q)[2])
    float u = MM_AT3(tab->g3[b00 + b0[2]], r0[0], r0[1], r0[2]);
    float v = MM_AT3(tab->g3[b10 + b0[2]], r1[0], r0[1], r0[2]);
    float a = mm_lerp(t, u, v);
    u = MM_AT3(tab->g3[b01 + b0[2]], r0[0], r1[1], r0[2]);
    v = MM_AT3(tab->g3[b11 + b0[2]], r1[0], r1[1], r0[2]);
    float bb = mm_lerp(t, u, v);
    float c = mm_lerp(sy, a, bb);
    u = MM_AT3(tab->g3[b00 + b1[2]], r0[0], r0[1], r1[2]);
    v = MM_AT3(tab->g3[b10 + b1[2]], r1[0], r0[1], r1[2]);
    a = mm_lerp(t, u, v);
    u = MM_AT3(tab->g3[b01 + b1[2]], r0[0], r1[1], r1[2]);
    v = MM_AT3(tab->g3[b11 + b1[2]], r1[0], r1[1], r1[2]);
    bb = mm_lerp(t, u, v);
    float d = mm_lerp(sy, a, bb);
#undef MM_AT3
    return mm_lerp(sz, c, d);
}

void nmo_engine_mesh_noise(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_vector_t *input_axis,
                           float scale, float seed)
{
    if (engine == NULL || input_axis == NULL) {
        return;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL) {
        return;
    }
    const nmo_vector_t axis = *input_axis;
    uint32_t count = eng_mesh_edit_vertex_count(engine, copy->mesh);
    for (uint32_t i = 0; i < count; i++) {
        nmo_vector_t *v = &copy->vertices[i].position;
        float sp[3] = {v->x * scale + 0.5f, v->y * scale + 0.5f, v->z * scale + 0.5f};
        float noise[3] = {sp[1], sp[2], seed};
        float dx = mm_noise3(&mm_noise_tables, noise);
        noise[0] = sp[0];
        float dy = mm_noise3(&mm_noise_tables, noise);
        noise[1] = sp[1];
        float dz = mm_noise3(&mm_noise_tables, noise);
        v->x = v->x + dx * axis.x;
        v->y = v->y + dy * axis.y;
        v->z = v->z + dz * axis.z;
    }
}

bool nmo_engine_mesh_taper(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_box_t *limits,
                           const nmo_vector_t *axis, float amount, float curve, bool symmetry, bool first,
                           bool second)
{
    if (engine == NULL || limits == NULL || axis == NULL) {
        return false;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL) {
        return false;
    }
    const nmo_box_t box = *limits;
    int naxis = main_axis(axis);
    float l = axis_of(&box.max, naxis) - axis_of(&box.min, naxis);
    if (l == 0.0f) {
        return false;
    }
    l = -l;
    eng_matrix_t mat = naxis == 0   ? rotation(0.0f, 1.0f, 0.0f, -MM_HALFPI)
                       : naxis == 1 ? rotation(1.0f, 0.0f, 0.0f, -MM_HALFPI)
                                    : rotation(0.0f, 0.0f, 0.0f, 0.0f);
    eng_matrix_t inv;
    eng_matrix_inverse(&inv, &mat);
    uint32_t count = eng_mesh_edit_vertex_count(engine, copy->mesh);
    for (uint32_t i = 0; i < count; i++) {
        eng_vector_t p = copy->vertices[i].position, v;
        eng_vector_transform(&v, &mat, &p);
        float z = v.z / l;
        if (symmetry && z < 0.0f) {
            z = -z;
        }
        float f = 1.0f + z * amount + curve * z * (1.0f - z);
        if (first) {
            v.x *= f;
        }
        if (second) {
            v.y *= f;
        }
        eng_vector_transform(&p, &inv, &v);
        copy->vertices[i].position = p;
    }
    return true;
}

void nmo_engine_mesh_twist(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_box_t *limits,
                           const nmo_vector_t *axis, float angle, float bias)
{
    if (engine == NULL || limits == NULL || axis == NULL) {
        return;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL) {
        return;
    }
    const nmo_box_t box = *limits;
    int naxis = main_axis(axis);
    bool do_bias = bias != 0.0f;
    if (do_bias) {
        bias = 1.0f - (bias + 100.0f) / 200.0f;
        bias = bias < 0.00001f ? 0.00001f : bias > 0.99999f ? 0.99999f : bias;
        bias = (float)(log((double)bias) / log(0.5));
    } else {
        bias = 1.0f;
    }
    eng_matrix_t mat = naxis == 0   ? rotation(0.0f, 1.0f, 0.0f, -MM_HALFPI)
                       : naxis == 1 ? rotation(1.0f, 0.0f, 0.0f, MM_HALFPI)
                                    : rotation(0.0f, 0.0f, 0.0f, 0.0f);
    eng_matrix_t inv;
    eng_matrix_inverse(&inv, &mat);
    float height = axis_of(&box.max, naxis) - axis_of(&box.min, naxis), per_height = 0.0f;
    if (height == 0.0f) {
        angle = 0.0f;
    } else {
        per_height = angle / height;
    }
    uint32_t count = eng_mesh_edit_vertex_count(engine, copy->mesh);
    for (uint32_t i = 0; i < count; i++) {
        eng_vector_t p = copy->vertices[i].position, v;
        eng_vector_transform(&v, &mat, &p);
        float x = v.x, y = v.y, z = v.z, a = 0.0f;
        if (do_bias) {
            float u = z / height;
            a = angle * (float)pow(fabs((double)u), (double)bias);
            if (u < 0.0f) {
                a = -a;
            }
        } else {
            a = z * per_height;
        }
        float c = (float)cos((double)a), s = (float)sin((double)a);
        v.x = c * x + s * y;
        v.y = -s * x + c * y;
        eng_vector_transform(&p, &inv, &v);
        copy->vertices[i].position = p;
    }
}

void nmo_engine_mesh_bend(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_box_t *limits,
                          const nmo_vector_t *axis, float angle, float direction, bool normals)
{
    if (engine == NULL || limits == NULL || axis == NULL || fabs((double)angle) < 0.0001) {
        return;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL) {
        return;
    }
    const nmo_box_t box = *limits;
    int naxis = main_axis(axis);
    eng_matrix_t mat = naxis == 0   ? rotation(0.0f, 1.0f, 0.0f, -MM_HALFPI)
                       : naxis == 1 ? rotation(0.0f, 0.0f, 1.0f, -MM_HALFPI)
                                    : rotation(0.0f, 0.0f, 0.0f, 0.0f);
    if (direction != 0.0f) {
        eng_matrix_t turn = rotation(0.0f, 0.0f, 1.0f, direction);
        eng_matrix_multiply(&mat, &turn, &mat);
    }
    float len = axis_of(&box.max, naxis) - axis_of(&box.min, naxis);
    float r = len / angle, inv_r = 1.0f / r;
    eng_matrix_t inv;
    eng_matrix_inverse(&inv, &mat);
    uint32_t count = eng_mesh_edit_vertex_count(engine, copy->mesh);
    for (uint32_t i = 0; i < count; i++) {
        eng_vector_t p = copy->vertices[i].position, v, n;
        eng_vector_transform(&v, &mat, &p);
        float x = v.x, y = v.y, yr = y * inv_r;
        float c = (float)cos((double)(MM_PI - yr)), s = (float)sin((double)(MM_PI - yr));
        v.x = r * c + r - x * c;
        v.y = r * s - x * s;
        eng_vector_transform(&p, &inv, &v);
        copy->vertices[i].position = p;
        if (normals) {
            const nmo_vector_t *fn = &copy->vertices[i].normal;
            eng_vector_t normal = {fn->x, fn->y, fn->z};
            eng_vector_rotate(&n, &mat, &normal);
            n.x += x;
            n.y += y;
            x = n.x;
            y = n.y;
            yr = y * inv_r;
            c = (float)cos((double)(MM_PI - yr));
            s = (float)sin((double)(MM_PI - yr));
            n.x = r * c + r - x * c;
            n.y = r * s - x * s;
            n.x -= v.x;
            n.y -= v.y;
            eng_vector_rotate(&normal, &inv, &n);
            copy->vertices[i].normal = (nmo_vector_t){normal.x, normal.y, normal.z};
        }
    }
}

void nmo_engine_mesh_stretch(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_box_t *limits,
                             const nmo_vector_t *axis, float stretch, float amplify)
{
    if (engine == NULL || limits == NULL || axis == NULL) {
        return;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL) {
        return;
    }
    const nmo_box_t box = *limits;
    int naxis = main_axis(axis);
    amplify = amplify >= 0.0f ? amplify + 1.0f : 1.0f / (-amplify + 1.0f);
    float height_max = axis_of(&box.max, naxis), height_min = axis_of(&box.min, naxis);
    eng_matrix_t mat = naxis == 0   ? rotation(0.0f, 1.0f, 0.0f, -MM_HALFPI)
                       : naxis == 1 ? rotation(1.0f, 0.0f, 0.0f, -MM_HALFPI)
                                    : rotation(0.0f, 0.0f, 0.0f, 0.0f);
    eng_matrix_t inv;
    eng_matrix_inverse(&inv, &mat);
    float xy_scale = 0.0f, z_scale = 0.0f;
    if (stretch < 0.0f) {
        xy_scale = amplify * -stretch + 1.0f;
        z_scale = -1.0f / (stretch - 1.0f);
    } else {
        xy_scale = 1.0f / (amplify * stretch + 1.0f);
        z_scale = stretch + 1.0f;
    }
    float a = 4.0f * (1.0f - xy_scale), bb = -4.0f * (1.0f - xy_scale), c = 1.0f;
    uint32_t count = eng_mesh_edit_vertex_count(engine, copy->mesh);
    for (uint32_t i = 0; i < count; i++) {
        eng_vector_t p = copy->vertices[i].position, v;
        eng_vector_transform(&v, &mat, &p);
        float height = (v.z - height_min) / (height_max - height_min);
        float fraction = ((a * height) + bb) * height + c;
        v.x *= fraction;
        v.y *= fraction;
        v.z *= z_scale;
        eng_vector_transform(&p, &inv, &v);
        copy->vertices[i].position = p;
    }
}

bool nmo_engine_mesh_displacement_image(nmo_engine_t *engine, nmo_object_id_t texture,
                                        nmo_engine_displacement_image_t *image)
{
    if (engine == NULL || image == NULL) {
        return false;
    }
    eng_texture_t *bitmap = eng_texture(engine, texture);
    if (bitmap == NULL) {
        return false;
    }
    *image = (nmo_engine_displacement_image_t){0};
    eng_bitmap_size(engine, bitmap, &image->width, &image->height);
    bitmap = eng_texture(engine, texture);
    if (bitmap == NULL || eng_texture_current_slot(engine, texture) < 0) {
        return false;
    }
    image->slot = eng_texture_current_slot(engine, texture);
    return eng_texture_surface(engine, bitmap, image->slot) != NULL && image->width > 0 && image->height > 0;
}

bool nmo_engine_mesh_displace(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_object_id_t texture,
                              const nmo_engine_displacement_image_t *image, const nmo_color_t *scale,
                              const nmo_vector2_t *min, const nmo_vector2_t *max, bool reset, bool rebuild,
                              bool displace_3d)
{
    if (engine == NULL || image == NULL || image->width <= 0 || image->height <= 0 || image->slot < 0 ||
        scale == NULL || min == NULL || max == NULL || !isfinite(min->x) || !isfinite(min->y) ||
        !isfinite(max->x) || !isfinite(max->y)) {
        return false;
    }
    const int32_t width = image->width, height = image->height;
    eng_texture_t *bitmap = eng_texture(engine, texture);
    const eng_surface_t *surface = bitmap != NULL ? eng_texture_surface(engine, bitmap, image->slot) : NULL;
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (surface == NULL || copy == NULL || copy->vertices == NULL) {
        return false;
    }
    const float red = scale->r, green = scale->g, blue = scale->b, alpha = scale->a;
    float tmin[2] = {min->x, min->y}, tmax[2] = {max->x, max->y};
    if (reset && eng_in_scene(engine, copy->mesh)) {
        eng_mesh_reset_vertices(engine, copy);
        if (displace_3d) {
            eng_mesh_vertices_moved(engine, copy, true);
        }
    }
    const float size[2] = {(float)width, (float)height};
    for (int k = 0; k < 2; k++) {
        while (tmin[k] < 0.0f) {
            tmin[k] += size[k];
        }
        while (tmin[k] > size[k]) {
            tmin[k] -= size[k];
        }
        while (tmax[k] < 0.0f) {
            tmax[k] += size[k];
        }
        while (tmax[k] > size[k]) {
            tmax[k] -= size[k];
        }
    }
    float start[2], len[2];
    for (int k = 0; k < 2; k++) {
        start[k] = tmin[k];
        len[k] = tmax[k] - tmin[k];
        if (tmin[k] > tmax[k]) {
            start[k] = 0.0f;
            len[k] = tmin[k] - tmax[k];
        }
    }
    uint32_t count = eng_mesh_edit_vertex_count(engine, copy->mesh);
    for (uint32_t i = 0; i < count; i++) {
        nmo_vertex_t *vertex = &copy->vertices[i];
        float u = vertex->uv.x, v = vertex->uv.y;
        u -= (float)(int32_t)u;
        if (u < 0.0f) {
            u += 1.0f;
        }
        v -= (float)(int32_t)v;
        if (v < 0.0f) {
            v += 1.0f;
        }
        int32_t x = (int32_t)(start[0] + u * len[0]), y = (int32_t)(start[1] + v * len[1]);
        int64_t texel = (int64_t)x + (int64_t)width * y;
        if (x < 0 || y < 0 || texel >= (int64_t)surface->width * surface->height) {
            continue;
        }
        const uint8_t *rgba = &surface->rgba[4 * (size_t)texel];
        float amount = rgba[0] * red + rgba[1] * green + rgba[2] * blue + rgba[3] * alpha;
        if (displace_3d) {
            vertex->position.x += vertex->normal.x * amount;
            vertex->position.y += vertex->normal.y * amount;
            vertex->position.z += vertex->normal.z * amount;
        } else {
            vertex->position.y = amount;
        }
    }
    if (rebuild && !eng_mesh_prelit(engine, copy->mesh)) {
        eng_mesh_vertices_moved(engine, copy, true);
    } else {
        if (rebuild) {
            eng_mesh_build_face_normals(engine, copy);
        }
        eng_mesh_vertices_moved(engine, copy, false);
    }
    return true;
}

bool nmo_engine_mesh_translate_vertices(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t start,
                                        int32_t count, const nmo_vector_t *translation,
                                        nmo_object_id_t entity, nmo_object_id_t reference)
{
    if (engine == NULL || translation == NULL) {
        return false;
    }
    int32_t index = eng_entity_index(engine, entity);
    if (index < 0) {
        return false;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL) {
        return false;
    }
    eng_vector_t move = *translation;
    if (reference != entity) {
        eng_entity_transform_vector(engine, index, &move, &move, eng_entity_index(engine, reference), true);
    }
    int32_t vertices = (int32_t)eng_mesh_edit_vertex_count(engine, mesh);
    if (start < 0 || count < 0 || start > vertices || count > vertices - start) {
        return false;
    }
    for (int32_t i = start; i < start + count; ++i) {
        copy->vertices[i].position.x += move.x;
        copy->vertices[i].position.y += move.y;
        copy->vertices[i].position.z += move.z;
    }
    return true;
}

/* rand() % 100 / 100, as the DLL takes it */
static float explode_random(nmo_engine_t *engine)
{
    return (float)(eng_random_u15(engine) % 100u) * 0.01f;
}

void nmo_engine_mesh_spread_faces(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_vector_t *origin,
                                  const nmo_vector_t *spreading, float max_distance, float delta, bool rotate,
                                  bool deform)
{
    if (engine == NULL || origin == NULL || spreading == NULL) {
        return;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL) {
        return;
    }
    const nmo_vector_t center = *origin, direction = *spreading;
    eng_vector_t sphere_center;
    float radius = 0.0f;
    eng_mesh_sphere(engine, mesh, &sphere_center, &radius);
    float effect = max_distance * radius;
    const nmo_mesh_state_t *state = eng_mesh_edit_state(engine, mesh);
    uint32_t count = state->vertex_count;
    for (uint32_t f = 0; state->face_vertex_indices != NULL && f < state->face_count; f++) {
        const uint16_t *k = &state->face_vertex_indices[3u * f];
        if (k[0] >= count || k[1] >= count || k[2] >= count) {
            continue;
        }
        nmo_vector_t *corner[3] = {&copy->vertices[k[0]].position, &copy->vertices[k[1]].position,
                                   &copy->vertices[k[2]].position};
        eng_vector_t from = {corner[0]->x - center.x, corner[0]->y - center.y, corner[0]->z - center.z};
        float distance = nmo_vector_magnitude(&from);
        eng_vector_normalize(&from);
        for (int c = 0; c < 3; c++) {
            if (c > 0 && !deform) {
                break;
            }
            float push = delta * effect * explode_random(engine);
            eng_vector_t step = {from.x * push + direction.x * distance * 0.1f,
                                 from.y * push + direction.y * distance * 0.1f,
                                 from.z * push + direction.z * distance * 0.1f};
            for (int v = deform ? c : 0; v < (deform ? c + 1 : 3); v++) {
                corner[v]->x += step.x, corner[v]->y += step.y, corner[v]->z += step.z;
            }
        }
        if (rotate) {
            eng_vector_t axis = {(corner[0]->x + corner[1]->x + corner[2]->x) * 0.33333333f,
                                 (corner[0]->y + corner[1]->y + corner[2]->y) * 0.33333333f,
                                 (corner[0]->z + corner[1]->z + corner[2]->z) * 0.33333333f};
            eng_matrix_t turn = rotation(axis.x, axis.y, axis.z, delta * 10.0f);
            for (int v = 0; v < 3; v++) {
                eng_vector_t p = {corner[v]->x, corner[v]->y, corner[v]->z}, moved;
                eng_vector_transform(&moved, &turn, &p);
                *corner[v] = (nmo_vector_t){moved.x, moved.y, moved.z};
            }
        }
    }
    eng_mesh_vertices_moved(engine, copy, false);
}
