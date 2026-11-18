/* Bounded sampler of actual private collision helpers, not a conformance test.
 * Compile in an external directory. Renaming the public registration avoids
 * replacing the engine's normal provider while exposing this TU's static helpers. */
#define eng_register_collisions behavior_collision_probe_unused_register
#include "../../src/bb/virtools/collisions.c"
#undef eng_register_collisions
#include "behavior_collision_cases.h"
#include <stdio.h>
int main(void)
{
    eng_matrix_t identity;
    eng_matrix_identity(&identity);
    for (unsigned i = 0; i < sizeof(behavior_collision_cases) / sizeof(behavior_collision_cases[0]);
         i++) {
        const behavior_collision_case_t *s = &behavior_collision_cases[i];
        eng_vector_t amin = {s->amin[0], s->amin[1], s->amin[2]},
                     amax = {s->amax[0], s->amax[1], s->amax[2]};
        eng_vector_t bmin = {s->bmin[0], s->bmin[1], s->bmin[2]},
                     bmax = {s->bmax[0], s->bmax[1], s->bmax[2]};
        obb_t a, b;
        obb_create(amin, amax, &identity, &a);
        obb_create(bmin, bmax, &identity, &b);
        printf("%s overlap=%d\n", s->name, (int)obb_overlap(&a, &b));
    }
    for (unsigned i = 0; i < sizeof(behavior_segment_cases) / sizeof(behavior_segment_cases[0]);
         i++) {
        const behavior_segment_case_t *s = &behavior_segment_cases[i];
        eng_vector_t o0 = {s->o0[0], s->o0[1], s->o0[2]}, d0 = {s->d0[0], s->d0[1], s->d0[2]};
        eng_vector_t o1 = {s->o1[0], s->o1[1], s->o1[2]}, d1 = {s->d1[0], s->d1[1], s->d1[2]};
        float value = segment_segment_square_distance(o0, d0, o1, d1);
        uint32_t bits;
        memcpy(&bits, &value, 4);
        printf("%s bits=%08x\n", s->name, bits);
    }
    for (unsigned i = 0; i < sizeof(behavior_face_cases) / sizeof(behavior_face_cases[0]); i++) {
        const behavior_face_case_t *s = &behavior_face_cases[i];
        eng_vector_t a[3], b[3], na, nb;
        memcpy(a, s->a, sizeof(a));
        memcpy(b, s->b, sizeof(b));
        memcpy(&na, s->na, sizeof(na));
        memcpy(&nb, s->nb, sizeof(nb));
        printf("%s overlap=%d\n", s->name,
               (int)face_face(a[0], a[1], a[2], na, b[0], b[1], b[2], nb));
    }
    for (unsigned i = 0; i < sizeof(behavior_ball_cases) / sizeof(behavior_ball_cases[0]); i++) {
        const behavior_ball_case_t *s = &behavior_ball_cases[i];
        nmo_vertex_t vertices[3] = {0};
        for (int j = 0; j < 3; j++)
            memcpy(&vertices[j].position, s->vertices[j], 12);
        const uint16_t indices[3] = {0, 1, 2};
        nmo_face_t normal = {0};
        normal.normal = (nmo_vector_t){0, 0, 1};
        entity_faces_t faces = {0};
        faces.vertex_count = 3;
        faces.face_count = 1;
        faces.vertices = vertices;
        faces.indices = indices;
        faces.faces = &normal;
        eng_vector_t ball = {s->ball[0], s->ball[1], s->ball[2]}, contact;
        int hit = ball_face(&faces, 0, ball, s->radius, &contact);
        printf("%s overlap=%d", s->name, hit);
        if (hit) {
            uint32_t bits[3];
            memcpy(bits, &contact, 12);
            printf(" contact=%08x%08x%08x", bits[0], bits[1], bits[2]);
        }
        puts("");
    }
    return 0;
}
