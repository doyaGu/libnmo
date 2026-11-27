/* Bounded audit sampler; actual fixed NeMo2 operations and CK2dCurve.
 * Exit zero means sampling completed, not conformance. No default CI integration. */
#include "CKAll.h"
#include "ParameterOperationTypes.h"
#include "behavior_math_cases.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
extern void CKParamOpInitializeOperationTypes(CKContext *);
extern void CKParamOpInitializeOperationFunctions(CKContext *);
static CKGUID guid(const uint32_t g[2])
{
    return (g[0] || g[1]) ? CKGUID(g[0], g[1]) : CKPGUID_NONE;
}
static void dump(const char *name, int status, const void *data, unsigned size)
{
    printf("%s status=%d size=%u bytes=", name, status, size);
    const unsigned char *p = (const unsigned char *)data;
    for (unsigned i = 0; i < size; i++)
        printf("%02x", p[i]);
    puts("");
}
static void operation(CKContext *c, const behavior_math_case_t &t)
{
    CKParameterOperation op(c, (char *)t.name, guid(t.op), guid(t.result), guid(t.input1),
                            guid(t.input2));
    CKParameterLocal *a = c->CreateCKParameterLocal(NULL, guid(t.input1));
    CKParameterLocal *b = c->CreateCKParameterLocal(NULL, guid(t.input2));
    if (t.n1)
        a->SetValue(t.a, t.n1);
    if (t.n2)
        b->SetValue(t.b, t.n2);
    op.GetInParameter1()->SetDirectSource(a);
    op.GetInParameter2()->SetDirectSource(b);
    unsigned char poison[64];
    memset(poison, 0xa5, sizeof(poison));
    op.GetOutParameter()->SetValue(poison, t.result_size);
    int s = op.DoOperation();
    dump(t.name, s, op.GetOutParameter()->GetReadDataPtr(FALSE),
         op.GetOutParameter()->GetDataSize());
}
static void curve_samples(const char *prefix, CK2dCurve &curve)
{
    const float xs[] = {0, .1f, .2f, .3f, .4f, .5f, .75f, .9f, 1};
    char name[128];
    for (unsigned i = 0; i < sizeof(xs) / sizeof(xs[0]); i++) {
        float y = curve.GetY(xs[i]);
        snprintf(name, sizeof(name), "%s_y_%u", prefix, i);
        dump(name, 0, &y, 4);
    }
    float len = curve.GetLength();
    snprintf(name, sizeof(name), "%s_length", prefix);
    dump(name, 0, &len, 4);
    const float ts[] = {0, .25f, .5f, 1};
    for (unsigned i = 0; i < 4; i++) {
        Vx2DVector p(-9, -9);
        int s = curve.GetPos(ts[i], &p);
        snprintf(name, sizeof(name), "%s_pos_%u", prefix, i);
        dump(name, s, &p, 8);
    }
}

extern int InterpolatorFloat(const CKBehaviorContext &);
extern int InterpolatorQuaternion(const CKBehaviorContext &);
extern int SetComponent(const CKBehaviorContext &);
static CKParameterIn *bind_input(CKContext *c, CKBehavior *b, CKGUID type, const void *v, int size)
{
    CKParameterIn *pin = b->CreateInputParameter(NULL, type);
    CKParameterLocal *source = c->CreateCKParameterLocal(NULL, type);
    source->SetValue(v, size);
    pin->SetDirectSource(source);
    return pin;
}
static CKBehaviorContext context_for(CKContext *c, CKBehavior *b)
{
    CKBehaviorContext bc = {};
    bc.Context = c;
    bc.Behavior = b;
    bc.ParameterManager = c->GetParameterManager();
    return bc;
}
static void bb_samples(CKContext *c)
{
    CKBehavior box(c);
    VxVector lo(1, 2, 3), hi(4, 5, 6);
    bind_input(c, &box, CKPGUID_VECTOR, &lo, 12);
    bind_input(c, &box, CKPGUID_VECTOR, &hi, 12);
    box.CreateOutputParameter(NULL, CKPGUID_BOX);
    int mode = 1;
    box.CreateLocalParameter(NULL, CKPGUID_INT)->SetValue(&mode, 4);
    auto bc = context_for(c, &box);
    int status = SetComponent(bc);
    dump("bb_set_component_box", status, box.GetOutputParameter(0)->GetReadDataPtr(FALSE), 24);
    for (int i = 0; i < 12; i++) {
        CKBehavior b(c);
        VxQuaternion a(0.18257418f, 0.36514837f, 0.54772258f, 0.73029673f),
            q(-0.51639777f, 0.25819889f, 0.25819889f, 0.77459669f);
        volatile float scaled = (float)i * .131f;
        float t = scaled - .1f;
        bind_input(c, &b, CKPGUID_QUATERNION, &a, 16);
        bind_input(c, &b, CKPGUID_QUATERNION, &q, 16);
        bind_input(c, &b, CKPGUID_PERCENTAGE, &t, 4);
        b.CreateOutputParameter(NULL, CKPGUID_QUATERNION);
        auto cx = context_for(c, &b);
        int st = InterpolatorQuaternion(cx);
        char name[64];
        snprintf(name, sizeof(name), "bb_slerp_%d", i);
        dump(name, st, b.GetOutputParameter(0)->GetReadDataPtr(FALSE), 16);
    }
}
static std::string trace_text;
static CK_ID trace_outs[3];
static CK_PARAMETEROPERATION actual_add;
static void traced_add(CKContext *c, CKParameterOut *r, CKParameterIn *a, CKParameterIn *b)
{
    actual_add(c, r, a, b);
    for (int i = 0; i < 3; i++)
        if (r->GetID() == trace_outs[i])
            trace_text.push_back("ABT"[i]);
}
static void bb_read_order(CKContext *c)
{
    auto *pm = c->GetParameterManager();
    actual_add =
        pm->GetOperationFunction(CKOGUID_ADDITION, CKPGUID_FLOAT, CKPGUID_FLOAT, CKPGUID_FLOAT);
    pm->RegisterOperationFunction(CKOGUID_ADDITION, CKPGUID_FLOAT, CKPGUID_FLOAT, CKPGUID_FLOAT,
                                  traced_add);
    CKBehavior b(c);
    float zero = 0;
    for (int i = 0; i < 3; i++) {
        auto *op = new CKParameterOperation(c, NULL, CKOGUID_ADDITION, CKPGUID_FLOAT, CKPGUID_FLOAT,
                                            CKPGUID_FLOAT);
        auto *source = c->CreateCKParameterLocal(NULL, CKPGUID_FLOAT);
        source->SetValue(&zero, 4);
        op->GetInParameter1()->SetDirectSource(source);
        op->GetInParameter2()->SetDirectSource(source);
        trace_outs[i] = op->GetOutParameter()->GetID();
        b.CreateInputParameter(NULL, i == 2 ? CKPGUID_PERCENTAGE : CKPGUID_FLOAT)
            ->SetDirectSource(op->GetOutParameter());
    }
    b.CreateOutputParameter(NULL, CKPGUID_FLOAT);
    trace_text.clear();
    auto bc = context_for(c, &b);
    InterpolatorFloat(bc);
    printf("bb_interpolator_read_order trace=%s\n", trace_text.c_str());
    pm->RegisterOperationFunction(CKOGUID_ADDITION, CKPGUID_FLOAT, CKPGUID_FLOAT, CKPGUID_FLOAT,
                                  actual_add);
}
int main()
{
    if (CKStartUp() != CK_OK)
        return 2;
    CKContext *c = NULL;
    if (CKCreateContext(&c, NULL, 0, 0) != CK_OK)
        return 3;
    CKParamOpInitializeOperationTypes(c);
    CKParamOpInitializeOperationFunctions(c);
    for (const auto &t : behavior_math_cases)
        operation(c, t);
    CK2dCurve def;
    curve_samples("curve_default", def);
    CK2dCurve mixed;
    CKStateChunk *saved = CreateCKStateChunk(CKCHNK_2DCURVE, nullptr);
    if (saved == nullptr)
        return 4;
    saved->StartWrite();
    saved->SetDataVersion(7);
    saved->WriteIdentifier(0x100);
    XSObjectArray points;
    points.Resize(3);
    points.Fill(0);
    points.Save(saved, nullptr);
    saved->WriteFloat(0.0f);
    const float xy[3][2] = {{0, 0}, {.4f, .9f}, {1, 1}};
    for (int i = 0; i < 3; i++) {
        saved->WriteDword(0x10000001u | (i == 0 ? 2u : 0u));
        const float record[] = {xy[i][0], xy[i][1], 0, 0, 0, 0, 0, .3f, .7f, .3f, -.5f};
        for (float value : record)
            saved->WriteFloat(value);
    }
    saved->CloseChunk();
    const CKERROR loaded = mixed.Read(saved);
    DeleteCKStateChunk(saved);
    if (loaded != CK_OK)
        return 4;
    curve_samples("curve_mixed", mixed);
    VxVector magnitude_sample(1.0e20f, 1.0e20f, 1.0e20f);
    float magnitude_result = Magnitude(magnitude_sample);
    dump("free_magnitude_large", 0, &magnitude_result, 4);
    bb_samples(c);
    bb_read_order(c);
    CKCloseContext(c);
    CKShutdown();
    return 0;
}
