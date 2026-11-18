/* Baseline audit sampler. Compile with the fixed NeMo2 ParameterOperations.cpp
 * and ParameterOperationFunctions.cpp, CK_LIB, and fixed CK2/VxMath static
 * libraries. See docs/behavior-parameter-audit.md. This is not a formula
 * reimplementation. */
#include "CKAll.h"
#include "ParameterOperationTypes.h"
#include <cmath>
#include <cstdio>
#include <cstring>
extern void CKParamOpInitializeOperationTypes(CKContext *);
extern void CKParamOpInitializeOperationFunctions(CKContext *);
static void run(CKContext *c, const char *n, CKGUID op, CKGUID t1, const void *a, int as, CKGUID t2,
                const void *b, int bs, CKGUID tr, int os)
{
    CKParameterOperation q(c, (char *)n, op, tr, t1, t2);
    CKParameterLocal *x = c->CreateCKParameterLocal(NULL, t1),
                     *y = c->CreateCKParameterLocal(NULL, t2);
    if (as)
        x->SetValue(a, as);
    if (bs)
        y->SetValue(b, bs);
    q.GetInParameter1()->SetDirectSource(x);
    q.GetInParameter2()->SetDirectSource(y);
    unsigned char v[128];
    memset(v, 0xa5, sizeof(v));
    q.GetOutParameter()->SetValue(v, os);
    int s = q.DoOperation();
    const unsigned char *d = (const unsigned char *)q.GetOutParameter()->GetReadDataPtr(FALSE);
    int size = q.GetOutParameter()->GetDataSize();
    unsigned u = 0;
    float f = 0;
    if (size >= 4) {
        memcpy(&u, d, 4);
        memcpy(&f, d, 4);
    }
    printf("%s status=%d size=%d bits=%08x int=%d float=%.9g bytes=", n, s, size, u, (int)u, f);
    for (int j = 0; j < size; j++)
        printf("%02x", d[j]);
    puts("");
}
int main()
{
    CKStartUp();
    CKContext *c = 0;
    int s = CKCreateContext(&c, 0, 0, 0);
    printf("context=%d\n", s);
    if (!c)
        return 1;
    CKParamOpInitializeOperationTypes(c);
    CKParamOpInitializeOperationFunctions(c);
    float f = -16777216.f, g = -.75f, two = 2.f, z = 0, one = 1;
    int i = 16777217, j = 1, k = 0, m = -1, three = 3;
    run(c, "mixed_float_add", CKOGUID_ADDITION, CKPGUID_FLOAT, &f, 4, CKPGUID_INT, &i, 4,
        CKPGUID_FLOAT, 4);
    run(c, "mixed_int_add", CKOGUID_ADDITION, CKPGUID_INT, &j, 4, CKPGUID_FLOAT, &g, 4, CKPGUID_INT,
        4);
    run(c, "mixed_inferior_fi", CKOGUID_INFERIOR, CKPGUID_FLOAT, &one, 4, CKPGUID_INT, &k, 4,
        CKPGUID_BOOL, 4);
    run(c, "asin_domain", CKOGUID_ARC_SINE, CKPGUID_FLOAT, &two, 4, CKPGUID_NONE, 0, 0,
        CKPGUID_FLOAT, 4);
    run(c, "negative_modulo", CKOGUID_MODULO, CKPGUID_INT, &m, 4, CKPGUID_INT, &three, 4,
        CKPGUID_INT, 4);
    run(c, "zero_modulo", CKOGUID_MODULO, CKPGUID_INT, &j, 4, CKPGUID_INT, &k, 4, CKPGUID_INT, 4);
    float va[3] = {1, 2, 3}, vb[3] = {0, 1, 1};
    run(c, "vector_div_zero", CKOGUID_DIVISION, CKPGUID_VECTOR, va, 12, CKPGUID_VECTOR, vb, 12,
        CKPGUID_VECTOR, 12);
    float na[3] = {NAN, 2, 3}, nb[3] = {1, 2, 3};
    run(c, "vector_max_nan", CKOGUID_MAX, CKPGUID_VECTOR, na, 12, CKPGUID_VECTOR, nb, 12,
        CKPGUID_VECTOR, 12);
    run(c, "float_equal_zero", CKOGUID_EQUAL, CKPGUID_FLOAT, &z, 4, CKPGUID_FLOAT, &z, 4,
        CKPGUID_BOOL, 4);
    int bytezero = 256;
    run(c, "bool_not_first_byte", CKOGUID_NOT, CKPGUID_BOOL, &bytezero, 4, CKPGUID_NONE, 0, 0,
        CKPGUID_BOOL, 4);
    float boxa[6] = {3, 3, 3, 0, 0, 0}, boxb[6] = {2, 2, 2, 1, 1, 1};
    run(c, "box_add_order", CKOGUID_ADDITION, CKPGUID_BOX, boxa, 24, CKPGUID_BOX, boxb, 24,
        CKPGUID_BOX, 24);
    float singular[16] = {0};
    run(c, "singular_matrix_inverse", CKOGUID_INVERSE, CKPGUID_MATRIX, singular, 64, CKPGUID_NONE,
        0, 0, CKPGUID_MATRIX, 64);
    float nonsingular[16] = {3416, -4467, -1700, 0, 4557, -1909, 810, 0,
                             4690, -1435, 2740,  0, 0,    0,     0,   1};
    run(c, "matrix_inverse_rounding", CKOGUID_INVERSE, CKPGUID_MATRIX, nonsingular, 64,
        CKPGUID_NONE, 0, 0, CKPGUID_MATRIX, 64);
    float phi = 1.0471975512f;
    run(c, "spheric_x", CKOGUID_SPHERIC_TO_CARTESIAN, CKPGUID_FLOAT, &z, 4, CKPGUID_FLOAT, &phi, 4,
        CKPGUID_VECTOR, 12);
    float tau = 6.283185307179586f;
    CKParameterLocal *angle = c->CreateCKParameterLocal(NULL, CKPGUID_ANGLE);
    angle->SetValue(&tau, 4);
    char angle_text[128] = {0};
    angle->GetStringValue(angle_text, FALSE);
    printf("angle_full_turn_text value=%s\n", angle_text);
    CKParameterLocal *quaternion = c->CreateCKParameterLocal(NULL, CKPGUID_QUATERNION);
    CKERROR text_status = quaternion->SetStringValue((char *)"1,2,3");
    float quat[4] = {0};
    quaternion->GetValue(quat, FALSE);
    printf("quaternion_partial_text status=%d w=%g\n", text_status, quat[3]);
    CKCloseContext(c);
    CKShutdown();
    return 0;
}
