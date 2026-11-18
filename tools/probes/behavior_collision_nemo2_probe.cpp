/* Bounded sampler; actual fixed VxMath helpers. Exit zero means sampled. */
#include "CKAll.h"
#include "CalcCollision.h"
#include "VxDistance.h"
#include "VxIntersect.h"
#include "VxOBB.h"
#include "behavior_collision_cases.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
int main()
{
    if (CKStartUp() != CK_OK)
        return 2;
    VxMatrix identity;
    identity.SetIdentity();
    for (const auto &s : behavior_collision_cases) {
        VxBbox a, b;
        a.SetCorners(VxVector(s.amin), VxVector(s.amax));
        b.SetCorners(VxVector(s.bmin), VxVector(s.bmax));
        VxOBB oa(a, identity), ob(b, identity);
        printf("%s overlap=%d\n", s.name, (int)VxIntersect::OBBOBB(oa, ob));
    }
    for (const auto &s : behavior_segment_cases) {
        VxRay a(VxVector(s.o0), VxVector(s.d0), nullptr),
            b(VxVector(s.o1), VxVector(s.d1), nullptr);
        float value = VxDistance::SegmentSegmentSquareDistance(a, b);
        uint32_t bits;
        memcpy(&bits, &value, 4);
        printf("%s bits=%08x\n", s.name, bits);
    }
    for (const auto &s : behavior_face_cases) {
        printf("%s overlap=%d\n", s.name,
               (int)VxIntersect::FaceFace(VxVector(s.a[0]), VxVector(s.a[1]), VxVector(s.a[2]),
                                          VxVector(s.na), VxVector(s.b[0]), VxVector(s.b[1]),
                                          VxVector(s.b[2]), VxVector(s.nb)));
    }
    for (const auto &s : behavior_ball_cases) {
        VxVector vertices[3] = {VxVector(s.vertices[0]), VxVector(s.vertices[1]),
                                VxVector(s.vertices[2])};
        VxVector normal(0, 0, 1), ball(s.ball), contact(-9, -9, -9);
        CKWORD indices[3] = {0, 1, 2};
        CollBallFace cf(s.radius, &ball, nullptr);
        cf.face = 0;
        cf.positions = XPtrStrided<VxVector>(vertices, sizeof(VxVector));
        cf.normals = XPtrStrided<VxVector>(&normal, sizeof(VxVector));
        cf.faceindices = indices;
        cf.contact = &contact;
        int hit = cf.DetectCollisionWithBallAndFace() != 0;
        printf("%s overlap=%d", s.name, hit);
        if (hit) {
            uint32_t bits[3];
            memcpy(bits, &contact, 12);
            printf(" contact=%08x%08x%08x", bits[0], bits[1], bits[2]);
        }
        puts("");
    }
    CKShutdown();
    return 0;
}
