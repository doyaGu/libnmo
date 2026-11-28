/** @file floor_motion.c Moving entities against floors and their boundaries. */

#include "collision_internal.h"

#include <math.h>
#include <string.h>

#define FLOOR_FACES_MAX 64 /* FACESMAXNUMBER */

/* VxIntersect::SegmentPlane, the plane VxPlane::Create(n, point) makes */
static bool segment_plane(eng_vector_t o, eng_vector_t d, eng_vector_t n, eng_vector_t point,
                          eng_vector_t *out)
{
    float plane_d = (float)-((double)n.x * point.x + (double)n.y * point.y + (double)n.z * point.z);
    double den = (double)n.x * d.x + (double)n.y * d.y + (double)n.z * d.z;
    if (fabs(den) < VX_EPSILON) {
        return false;
    }
    double t = -((double)n.x * o.x + (double)n.y * o.y + (double)n.z * o.z + plane_d) / den;
    if (t < -VX_EPSILON || t > 1.0 + VX_EPSILON) {
        return false;
    }
    *out = v3((float)(o.x + (double)d.x * t), (float)(o.y + (double)d.y * t), (float)(o.z + (double)d.z * t));
    return true;
}

/* Normalize(v): v by the inverse of its magnitude */

/* CrossedFaces: the faces of the floor whose extents, across its axis nearest its up, meet the segment's */
static int crossed_faces(nmo_engine_t *engine, nmo_object_id_t floor, eng_vector_t a, eng_vector_t b,
                         int32_t *faces, int max)
{
    int32_t index = eng_entity_index(engine, floor);
    entity_faces_t f;
    if (index < 0 || !eng_collision_entity_faces(engine, floor, &f) || f.vertices == f.sprite) {
        return 0;
    }
    eng_vector_t la, lb, up;
    eng_entity_inverse_transform(engine, index, &la, &a, -1);
    eng_entity_inverse_transform(engine, index, &lb, &b, -1);
    eng_entity_orientation(engine, index, NULL, &up, NULL, -1);
    int x = 1, z = 2;
    float most = fabsf(up.x);
    if (fabsf(up.y) > most) {
        most = fabsf(up.y);
        x = 0;
    }
    if (fabsf(up.z) > most) {
        x = 0;
        z = 1;
    }
    float rx0 = fminf(eng_collision_vector_component(&la, x), eng_collision_vector_component(&lb, x)),
          rx1 = fmaxf(eng_collision_vector_component(&la, x), eng_collision_vector_component(&lb, x));
    float rz0 = fminf(eng_collision_vector_component(&la, z), eng_collision_vector_component(&lb, z)),
          rz1 = fmaxf(eng_collision_vector_component(&la, z), eng_collision_vector_component(&lb, z));
    int count = 0;
    for (int32_t i = 0; i < f.face_count; i++) {
        eng_vector_t p0 = eng_collision_face_vertex(&f, f.indices[i * 3]),
                     p1 = eng_collision_face_vertex(&f, f.indices[i * 3 + 1]);
        eng_vector_t p2 = eng_collision_face_vertex(&f, f.indices[i * 3 + 2]);
        float lo =
            fminf(eng_collision_vector_component(&p0, x),
                  fminf(eng_collision_vector_component(&p1, x), eng_collision_vector_component(&p2, x)));
        float hi =
            fmaxf(eng_collision_vector_component(&p0, x),
                  fmaxf(eng_collision_vector_component(&p1, x), eng_collision_vector_component(&p2, x)));
        if (rx1 < lo || rx0 > hi) {
            continue;
        }
        lo = fminf(eng_collision_vector_component(&p0, z),
                   fminf(eng_collision_vector_component(&p1, z), eng_collision_vector_component(&p2, z)));
        hi = fmaxf(eng_collision_vector_component(&p0, z),
                   fmaxf(eng_collision_vector_component(&p1, z), eng_collision_vector_component(&p2, z)));
        if (rz1 < lo || rz0 > hi) {
            continue;
        }
        if (count >= max) {
            return count;
        }
        faces[count++] = i;
    }
    return count;
}

/*
 * RayExtrudedFacesIntersection: the segment through the vertical planes on
 * the face's edges, the crossing nearest its end (the square distance
 * returned) with that edge. As in the DLL, each plane is made with the
 * edge's first vertex as its normal and the edge's normal as its point.
 */
static float ray_extruded_face(nmo_engine_t *engine, nmo_object_id_t floor, eng_vector_t p1, eng_vector_t p2,
                               int32_t face, eng_vector_t *intersection, eng_vector_t *edge1,
                               eng_vector_t *edge2)
{
    int32_t index = eng_entity_index(engine, floor);
    entity_faces_t f;
    float best = 10000000.0f;
    if (index < 0 || !eng_collision_entity_faces(engine, floor, &f)) {
        return best;
    }
    eng_vector_t v[3];
    for (int k = 0; k < 3; k++) {
        eng_vector_t local = eng_collision_face_vertex(&f, f.indices[face * 3 + k]);
        eng_entity_transform(engine, index, &v[k], &local, -1);
    }
    /* (a, b) with a as the plane's normal, (a, c) with c, (b, c) with b */
    const int edges[3][3] = {{0, 1, 0}, {0, 2, 2}, {1, 2, 1}};
    eng_vector_t d = vsub(p2, p1);
    for (int e = 0; e < 3; e++) {
        eng_vector_t a = v[edges[e][0]], c = v[edges[e][1]], inter;
        eng_vector_t norm = v3(c.z - a.z, 0.0f, a.x - c.x);
        eng_vector_normalize(&norm);
        if (!segment_plane(p1, d, v[edges[e][2]], norm, &inter)) {
            continue;
        }
        double lo = fmin(a.x, c.x), hi = fmax(a.x, c.x);
        if (inter.x < lo - 0.001 || inter.x > hi + 0.001) {
            continue;
        }
        eng_vector_t to_end = vsub(p2, inter);
        float sm = to_end.x * to_end.x + to_end.y * to_end.y + to_end.z * to_end.z;
        if (sm < best) {
            best = sm;
            *intersection = inter;
            *edge1 = a;
            *edge2 = c;
        }
    }
    return best;
}

/* CK3dEntity::GetBoundingBox(TRUE): a character's is its hierarchy's; empty at the entity's origin when
   nothing there has geometry */

/* VxBbox::TransformTo: the box's corners through a matrix; 0, 1, 4 and 5 are its bottom ones */
static void box_corners(eng_vector_t min, eng_vector_t max, const eng_matrix_t *m, eng_vector_t pts[8])
{
    eng_vector_transform(&pts[0], m, &min);
    float size[3] = {max.x - min.x, max.y - min.y, max.z - min.z};
    eng_vector_t axis[3];
    for (int k = 0; k < 3; k++) {
        axis[k] = v3(size[k] * m->m[k][0], size[k] * m->m[k][1], size[k] * m->m[k][2]);
    }
    pts[1] = v3(pts[0].x + axis[2].x, pts[0].y + axis[2].y, pts[0].z + axis[2].z);
    pts[2] = v3(pts[0].x + axis[1].x, pts[0].y + axis[1].y, pts[0].z + axis[1].z);
    pts[3] = v3(pts[2].x + axis[2].x, pts[2].y + axis[2].y, pts[2].z + axis[2].z);
    pts[4] = v3(pts[0].x + axis[0].x, pts[0].y + axis[0].y, pts[0].z + axis[0].z);
    pts[5] = v3(pts[4].x + axis[2].x, pts[4].y + axis[2].y, pts[4].z + axis[2].z);
    pts[6] = v3(pts[4].x + axis[1].x, pts[4].y + axis[1].y, pts[4].z + axis[1].z);
    pts[7] = v3(pts[6].x + axis[2].x, pts[6].y + axis[2].y, pts[6].z + axis[2].z);
}

static const int bottom_corners[4] = {0, 1, 4, 5};

/* The bottom corner's bit of the corners off the floors */
static int corner_bit(int i)
{
    return i == 0 ? 1 : i == 1 ? 2 : i == 4 ? 4 : 8;
}

/* Test4Points: the bottom corners' floors, looked for (detection offset) higher on every axis; their
   bits when off the floors */
static int test_4_points(nmo_engine_t *engine, eng_vector_t pts[8], eng_floor_point_t fps[6], int floors[6],
                         float det)
{
    int off = 0;
    for (int k = 0; k < 4; k++) {
        int i = bottom_corners[k];
        pts[i] = v3(det + pts[i].x, det + pts[i].y, det + pts[i].z);
        floors[i] = eng_floor_nearest(engine, &pts[i], &fps[i], 0);
        if (floors[i] == CKFLOOR_UP) {
            fps[i].up_distance -= det;
        } else if (floors[i] == CKFLOOR_DOWN) {
            fps[i].down_distance -= det;
        } else {
            off |= corner_bit(i);
        }
        pts[i] = v3(pts[i].x - det, pts[i].y - det, pts[i].z - det);
    }
    return off;
}

/* The box's bottom orientation from its bottom corners: dir along Z, right along X */
static void corners_orientation(const eng_vector_t pts[8], eng_vector_t *dir, eng_vector_t *up,
                                eng_vector_t *right)
{
    *dir = normalized(v3(pts[5].x + pts[1].x - pts[0].x - pts[4].x, pts[5].y + pts[1].y - pts[0].y - pts[4].y,
                         pts[5].z + (pts[1].z - pts[0].z) - pts[4].z));
    *right =
        normalized(v3(pts[5].x + pts[4].x - pts[0].x - pts[1].x, pts[5].y + pts[4].y - pts[0].y - pts[1].y,
                      pts[5].z + (pts[4].z - pts[0].z) - pts[1].z));
    *up = normalized(eng_vector_cross(dir, right));
}

/* The distance to a corner's floor, the nearest up one winning over any down one */
static void corner_floor(int floorn, const eng_floor_point_t *fp, eng_vector_t *pt, float det, float *distmin,
                         bool *up)
{
    if (floorn == CKFLOOR_DOWN) {
        pt->y = fp->down_distance + pt->y + det;
        if (!*up && fp->down_distance > *distmin) {
            *distmin = fp->down_distance;
        }
    } else if (floorn == CKFLOOR_UP) {
        pt->y = fp->up_distance + pt->y + det;
        if (fp->up_distance > *distmin) {
            *distmin = fp->up_distance;
            *up = true;
        }
    }
}

/* The new up of a followed inclination: right and dir rebuilt around the floor's normal */
static void follow_floor(nmo_engine_t *engine, int32_t entity, eng_vector_t up, eng_vector_t vup,
                         bool keep_children)
{
    eng_vector_t dir, right;
    eng_entity_orientation(engine, entity, &dir, NULL, NULL, -1);
    right = normalized(eng_vector_cross(&up, &dir));
    dir = normalized(eng_vector_cross(&right, &up));
    eng_entity_set_orientation(engine, entity, &dir, &vup, &right, -1, keep_children);
}

/* Object Keep On Floor V2 with Point extents: the floors under the bottom center of the object's box */
static int keep_on_floor_point(nmo_engine_t *engine, int32_t entity, const nmo_engine_floor_fit_t *in,
                               eng_floor_point_t *fp, float *distance, nmo_engine_floor_transition_fn notify,
                               void *user)
{
    eng_vector_t min, max;
    eng_collision_bounding_box(engine, entity, &min, &max);
    eng_vector_t pos = v3((min.x + max.x) * 0.5f, in->det + min.y, (min.z + max.z) * 0.5f);
    int floorn = eng_floor_nearest(engine, &pos, fp, 0);
    if (floorn != CKFLOOR_NOFLOOR) {
        eng_vector_t up = floorn == CKFLOOR_DOWN ? fp->down_normal : fp->up_normal;
        float dist = floorn == CKFLOOR_DOWN ? fp->down_distance : fp->up_distance;
        pos = eng_entity_position(engine, entity, -1);
        pos.y = dist + pos.y + in->det + in->offset;
        eng_entity_set_position(engine, entity, &pos, -1, in->keep_children);
        if (in->follow) {
            eng_vector_t dir, vup, right;
            eng_entity_orientation(engine, entity, &dir, &vup, &right, -1);
            float rest = 1.0f - in->attenuation;
            vup = v3(up.x * in->attenuation + vup.x * rest, up.y * in->attenuation + vup.y * rest,
                     up.z * in->attenuation + vup.z * rest);
            right = normalized(eng_vector_cross(&up, &dir));
            dir = normalized(eng_vector_cross(&right, &up));
            eng_entity_set_orientation(engine, entity, &dir, &vup, &right, -1, in->keep_children);
        }
    } else {
        if (notify != NULL) {
            notify(user, NMO_ENGINE_FLOOR_OUTSIDE);
        }
        /* "Keep In Floor Boundary": back over the edge the bottom center crossed since last frame
           (the DLL's flag test is always true) */
        if (in->keep_in) {
            eng_vector_t newpos = v3((min.x + max.x) * 0.5f, min.y, (min.z + max.z) * 0.5f);
            eng_matrix_t world = engine->entities.data[entity].world;
            eng_matrix_t last = *eng_entity_last_frame_matrix(engine, entity);
            eng_entity_set_world_matrix(engine, entity, &last, false);
            eng_vector_t lmin, lmax;
            eng_collision_bounding_box(engine, entity, &lmin, &lmax);
            eng_vector_t oldpos = v3((lmin.x + lmax.x) * 0.5f, in->det + lmin.y, (lmin.z + lmax.z) * 0.5f);
            eng_entity_set_world_matrix(engine, entity, &world, false);
            floorn = eng_floor_nearest(engine, &oldpos, fp, 0);
            if (floorn == CKFLOOR_NOFLOOR) {
                eng_entity_set_world_matrix(engine, entity, &last, false);
            } else {
                nmo_object_id_t floor = floorn == CKFLOOR_DOWN ? fp->down_floor : fp->up_floor;
                int32_t faces[FLOOR_FACES_MAX];
                for (int failure = 0; failure < 8;) {
                    int count = crossed_faces(engine, floor, oldpos, newpos, faces, FLOOR_FACES_MAX);
                    if (count == 0) {
                        break;
                    }
                    float best = 100000.0f;
                    bool crossed = false;
                    eng_vector_t inter, e1, e2, intersection = v3(0, 0, 0), edge1 = v3(0, 0, 0),
                                                edge2 = v3(0, 0, 0);
                    for (int i = 0; i < count; i++) {
                        float sm =
                            ray_extruded_face(engine, floor, oldpos, newpos, faces[i], &inter, &e1, &e2);
                        if (sm < best) {
                            best = sm;
                            intersection = inter;
                            edge1 = e1;
                            edge2 = e2;
                            crossed = true;
                        }
                    }
                    if (crossed) {
                        eng_vector_t edge = normalized(vsub(edge2, edge1));
                        eng_vector_t from = vsub(newpos, intersection);
                        float ps = edge.x * from.x + edge.y * from.y + edge.z * from.z;
                        newpos = v3(edge.x * ps + intersection.x + (oldpos.x - pos.x) * 0.01f,
                                    edge.y * ps + intersection.y + (oldpos.y - pos.y) * 0.01f,
                                    edge.z * ps + intersection.z + (oldpos.z - pos.z) * 0.01f);
                    } else {
                        newpos = oldpos;
                    }
                    newpos.y = min.y;
                    floorn = eng_floor_nearest(engine, &newpos, fp, 0);
                    failure++;
                    if (floorn != CKFLOOR_NOFLOOR) {
                        break;
                    }
                }
                eng_vector_t up = v3(0.0f, 0.0f, 0.0f);
                if (floorn != CKFLOOR_NOFLOOR) {
                    up = floorn == CKFLOOR_DOWN ? fp->down_normal : fp->up_normal;
                    float dist = floorn == CKFLOOR_DOWN ? fp->down_distance : fp->up_distance;
                    newpos.y = newpos.y + dist + in->det + in->offset;
                }
                newpos.y = (max.y - min.y) * 0.5f + newpos.y;
                eng_entity_set_position(engine, entity, &newpos, -1, in->keep_children);
                if (in->follow) {
                    follow_floor(engine, entity, up, up, in->keep_children);
                }
            }
        }
    }
    *distance = floorn == CKFLOOR_DOWN ? fp->down_distance : floorn == CKFLOOR_UP ? fp->up_distance : 0.0f;
    return floorn;
}

/*
 * Object Keep On Floor V2 with Bounding Box extents: the floors under the
 * four bottom corners of the object's local box, the object raised to the
 * highest; with Keep In Floor Boundary, corners off the floors are pushed
 * back over the edges they crossed since last frame.
 */
static int keep_on_floor_box(nmo_engine_t *engine, int32_t entity, const nmo_engine_floor_fit_t *in,
                             eng_floor_point_t *fp, float *distance, nmo_engine_floor_transition_fn notify,
                             void *user)
{
    eng_vector_t min, max, pts[8];
    eng_collision_local_bounding_box(engine, entity, &min, &max);
    box_corners(min, max, &engine->entities.data[entity].world, pts);
    int off = 0, floorn = CKFLOOR_NOFLOOR;
    bool up = false;
    float distmin = -1000000000.0f;
    for (int k = 0; k < 4; k++) {
        int i = bottom_corners[k];
        pts[i].y = in->det + pts[i].y;
        floorn = eng_floor_nearest(engine, &pts[i], fp, 0);
        if (floorn != CKFLOOR_NOFLOOR) {
            corner_floor(floorn, fp, &pts[i], in->det, &distmin, &up);
        } else {
            off |= corner_bit(i);
        }
        pts[i].y = pts[i].y - in->det;
    }
    eng_vector_t dir, vup, right;
    if (off == 0) {
        corners_orientation(pts, &dir, &vup, &right);
        if (in->follow) {
            eng_entity_set_orientation(engine, entity, &dir, &vup, &right, -1, in->keep_children);
        }
        eng_vector_t move = v3(0.0f, distmin + in->det + in->offset, 0.0f);
        eng_entity_translate(engine, entity, &move, -1, in->keep_children);
        if (floorn == CKFLOOR_UP) {
            fp->up_normal = vup;
        } else if (floorn == CKFLOOR_DOWN) {
            fp->down_normal = vup;
        }
        *distance = distmin;
        return floorn;
    }
    if (notify != NULL) {
        notify(user, NMO_ENGINE_FLOOR_OUTSIDE);
    }
    if (in->keep_in) { /* the DLL's flag test is always true */
        eng_matrix_t old = *eng_entity_last_frame_matrix(engine, entity);
        eng_vector_t oldpts[8];
        eng_floor_point_t oldfps[6], fps[6];
        int oldfloors[6] = {0}, floors[6] = {0};
        memset(oldfps, 0, sizeof(oldfps));
        box_corners(min, max, &old, oldpts);
        for (int k = 0; k < 4; k++) {
            int i = bottom_corners[k];
            floorn = eng_floor_nearest(engine, &oldpts[i], &oldfps[i], 0);
            oldfloors[i] = floorn;
            if (floorn == CKFLOOR_NOFLOOR) {
                break;
            }
        }
        if (floorn != CKFLOOR_NOFLOOR) {
            memset(fps, 0, sizeof(fps));
            bool outside = true;
            int tries = 0;
            int32_t faces[FLOOR_FACES_MAX];
            do {
                float max_distance = 0.0f;
                int max_i = 6;
                eng_vector_t max_edge1 = v3(0, 0, 0), max_edge2 = v3(0, 0, 0), max_intersection = v3(0, 0, 0);
                for (int k = 0; k < 4; k++) {
                    int i = bottom_corners[k];
                    if (!(off & corner_bit(i))) {
                        continue;
                    }
                    nmo_object_id_t floor = oldfloors[i] == CKFLOOR_UP     ? oldfps[i].up_floor
                                            : oldfloors[i] == CKFLOOR_DOWN ? oldfps[i].down_floor
                                                                           : 0;
                    if (eng_entity_index(engine, floor) < 0) {
                        continue;
                    }
                    int count = crossed_faces(engine, floor, oldpts[i], pts[i], faces, FLOOR_FACES_MAX);
                    if (count == 0) {
                        break; /* "No Faces crossed" */
                    }
                    float best = 100000.0f;
                    bool crossed = false;
                    eng_vector_t inter = v3(0, 0, 0), e1 = v3(0, 0, 0), e2 = v3(0, 0, 0),
                                 intersection = v3(0, 0, 0);
                    for (int j = 0; j < count; j++) {
                        float sm =
                            ray_extruded_face(engine, floor, oldpts[i], pts[i], faces[j], &inter, &e1, &e2);
                        if (sm < best) {
                            best = sm;
                            intersection = inter;
                            crossed = true;
                        }
                    }
                    /* The edge kept is the last face's, as in the DLL */
                    if (crossed && best > max_distance) {
                        max_distance = best;
                        max_edge1 = e1;
                        max_edge2 = e2;
                        max_intersection = intersection;
                        max_i = i;
                    }
                }
                if (max_i < 6) {
                    eng_vector_t edge = normalized(vsub(max_edge2, max_edge1));
                    eng_vector_t from = vsub(pts[max_i], max_intersection);
                    float ps = edge.x * from.x + edge.y * from.y + edge.z * from.z;
                    eng_vector_t move = v3(edge.x * ps + max_intersection.x +
                                               (oldpts[max_i].x - pts[max_i].x) * 0.1f - pts[max_i].x,
                                           edge.y * ps + max_intersection.y +
                                               (oldpts[max_i].y - pts[max_i].y) * 0.1f - pts[max_i].y,
                                           edge.z * ps + max_intersection.z +
                                               (oldpts[max_i].z - pts[max_i].z) * 0.1f - pts[max_i].z);
                    for (int k = 0; k < 4; k++) {
                        int j = bottom_corners[k];
                        pts[j] = v3(move.x + pts[j].x, move.y + pts[j].y, move.z + pts[j].z);
                    }
                    eng_entity_translate(engine, entity, &move, -1, in->keep_children);
                    off = test_4_points(engine, pts, fps, floors, in->det);
                    outside = off != 0;
                } else { /* "No Replacement found": back where it was */
                    eng_entity_set_world_matrix(engine, entity, &old, false);
                    memcpy(pts, oldpts, sizeof(oldpts));
                    memcpy(fps, oldfps, sizeof(oldfps));
                    memcpy(floors, oldfloors, sizeof(oldfloors));
                    outside = false;
                }
                tries++;
            } while (outside && tries < 8);
            if (tries < 8) {
                for (int k = 0; k < 4; k++) {
                    int i = bottom_corners[k];
                    corner_floor(floors[i], &fps[i], &pts[i], 0.0f, &distmin, &up);
                }
                corners_orientation(pts, &dir, &vup, &right);
                if (in->follow) {
                    eng_entity_set_orientation(engine, entity, &dir, &vup, &right, -1, in->keep_children);
                }
                eng_vector_t move = v3(0.0f, distmin + in->offset, 0.0f);
                eng_entity_translate(engine, entity, &move, -1, in->keep_children);
                floorn = floors[0];
                /* The DLL takes the floor from past the corners' array: none here */
                if (floorn == CKFLOOR_UP) {
                    fp->up_floor = 0;
                    fp->up_normal = vup;
                } else if (floorn == CKFLOOR_DOWN) {
                    fp->down_floor = 0;
                    fp->down_normal = vup;
                }
            }
        }
    }
    *distance = distmin;
    return floorn;
}

/* Enhanced Character Keep On Floor's last frame (its CKOF2 local) */
struct nmo_engine_character_floor_state {
    eng_vector_t pts[4];
    eng_floor_point_t fps[4];
    int floors[4];
};

/* Test4Points3: the four points' floors, an up floor taken when it is within the detection offset;
   their bits when off the floors */
static int test_4_points_3(nmo_engine_t *engine, const eng_vector_t pts[4], eng_floor_point_t fps[4],
                           int floors[4], float det)
{
    int off = 0;
    for (int i = 0; i < 4; i++) {
        floors[i] = eng_floor_nearest(engine, &pts[i], &fps[i], 0);
        if (floors[i] == CKFLOOR_UP) {
            if (fps[i].down_floor != 0 && fps[i].up_distance > det) {
                floors[i] = CKFLOOR_DOWN;
            }
        } else if (floors[i] == CKFLOOR_DOWN) {
            if (fps[i].up_floor != 0 && fps[i].up_distance < det) {
                floors[i] = CKFLOOR_UP;
            }
        } else {
            off |= 1 << i;
        }
    }
    return off;
}

/* ReturnCharacterDirection, the direction only: the entity's axis the Character Direction picks the way
   the DLL calls GetOrientation (Y for X, X for Y, Z for Z), negated for the negative ones */
static eng_vector_t character_direction(nmo_engine_t *engine, int32_t entity, int direction)
{
    eng_vector_t dir = v3(0.0f, 0.0f, 0.0f);
    if (direction == 1 || direction == 2) {
        eng_entity_orientation(engine, entity, NULL, &dir, NULL, -1);
    } else if (direction == 3 || direction == 4) {
        eng_entity_orientation(engine, entity, NULL, NULL, &dir, -1);
    } else if (direction == 5 || direction == 6) {
        eng_entity_orientation(engine, entity, &dir, NULL, NULL, -1);
    }
    if (direction == 2 || direction == 4 || direction == 6) {
        dir = v3(-dir.x, -dir.y, -dir.z);
    }
    return dir;
}

/*
 * Enhanced Character Keep On Floor: the character falls with its Weight (a
 * Down Velocity) onto the floors under four points around its root's
 * center (Character Extents apart, at its floor reference or its bottom),
 * an upper floor within the Detection Offset stepped onto; with a point off
 * the floors it goes back to last frame's place with Keep In Floor Boundary.
 * The Show Extents entity is not made.
 */
/* The bottom corners of a box: front left, front right, back left, back right */
static void bottom_box_corners(eng_vector_t min, eng_vector_t max, eng_vector_t corners[4])
{
    corners[0] = v3(min.x, min.y, max.z);
    corners[1] = v3(max.x, min.y, max.z);
    corners[2] = v3(min.x, min.y, min.z);
    corners[3] = v3(max.x, min.y, min.z);
}

/* The position, in the floor's space, moved back by each corner past the floor's local box on a side
   with no floor beyond it */
static eng_vector_t limits_inside(nmo_engine_t *engine, nmo_object_id_t floor, const eng_vector_t corners[4],
                                  eng_vector_t pos)
{
    int32_t index = eng_entity_index(engine, floor);
    eng_vector_t min, max, local[4], lpos, out;
    eng_entity_local_box(engine, index, &min, &max);
    for (int k = 0; k < 4; k++) {
        eng_entity_inverse_transform(engine, index, &local[k], &corners[k], -1);
    }
    eng_entity_inverse_transform(engine, index, &lpos, &pos, -1);
    for (int k = 0; k < 4; k++) {
        /* x past the max, x past the min, z past the max, z past the min */
        const float past[4] = {local[k].x - max.x, local[k].x - min.x, local[k].z - max.z,
                               local[k].z - min.z};
        const bool beyond[4] = {local[k].x > max.x, local[k].x<min.x, local[k].z> max.z, local[k].z < min.z};
        for (int side = 0; side < 4; side++) {
            eng_floor_point_t fp;
            if (beyond[side] && eng_floor_nearest(engine, &corners[k], &fp, 0) == CKFLOOR_NOFLOOR) {
                if (side < 2) {
                    lpos.x -= past[side];
                } else {
                    lpos.z -= past[side];
                }
            }
        }
    }
    eng_entity_transform(engine, index, &out, &lpos, -1);
    return out;
}

static nmo_object_id_t nearest_floor(int nearest, const eng_floor_point_t *point, float *distance)
{
    *distance = nearest == CKFLOOR_UP ? point->up_distance : point->down_distance;
    return nearest == CKFLOOR_UP ? point->up_floor : nearest == CKFLOOR_DOWN ? point->down_floor : 0;
}

void nmo_engine_floor_declare(nmo_engine_t *engine, const char *key,
                              const nmo_engine_floor_settings_t *settings)
{
    if (engine == NULL || key == NULL || settings == NULL) {
        return;
    }
    for (size_t i = 0; i < engine->entities.count; i++) {
        const eng_entity_t *entity = &engine->entities.data[i];
        const char *name = entity->destroyed ? NULL : nmo_engine_object_name(engine, entity->id);
        if (name != NULL && strstr(name, key) != NULL) {
            eng_floor_add(engine, entity->id, settings);
        }
    }
}

void nmo_engine_floor_set_limit_angle(nmo_engine_t *engine, float angle)
{
    if (engine != NULL) {
        eng_floor_set_limit_angle(engine, angle);
    }
}

void nmo_engine_floor_set_cache_size(nmo_engine_t *engine, int32_t size)
{
    if (engine != NULL) {
        engine->floors.cache_size = size;
    }
}

void nmo_engine_floor_set_cache_threshold(nmo_engine_t *engine, float threshold)
{
    if (engine != NULL) {
        engine->floors.cache_threshold = threshold;
    }
}

bool nmo_engine_floor_settings(nmo_engine_t *engine, nmo_object_id_t floor,
                               nmo_engine_floor_settings_t *settings)
{
    return engine != NULL && settings != NULL && eng_floor_read(engine, floor, settings);
}

int nmo_engine_floor_nearest(nmo_engine_t *engine, const nmo_vector_t *position, nmo_object_id_t reference,
                             nmo_engine_floor_contact_t *contact)
{
    if (engine == NULL || position == NULL || contact == NULL) {
        return CKFLOOR_NOFLOOR;
    }
    nmo_vector_t world = *position;
    int32_t ref = eng_entity_index(engine, reference);
    if (ref >= 0) {
        eng_entity_transform(engine, ref, &world, position, -1);
    }
    return eng_floor_nearest(engine, &world, contact, 0);
}

void nmo_engine_floor_snap(nmo_engine_t *engine, nmo_object_id_t id, bool character)
{
    int32_t entity = engine != NULL ? eng_entity_index(engine, id) : -1;
    if (entity < 0) {
        return;
    }
    eng_vector_t pos, min, max;
    int32_t reference = character ? eng_entity_index(engine, eng_character_floor_reference(engine, id)) : -1;
    if (reference >= 0) {
        pos = eng_entity_position(engine, reference, -1);
    } else {
        eng_collision_bounding_box(engine, entity, &min, &max);
        pos = v3((max.x + min.x) * 0.5f, min.y, (max.z + min.z) * 0.5f);
    }
    eng_floor_point_t point;
    int nearest = eng_floor_nearest(engine, &pos, &point, 0);
    if (character) {
        if (nearest == CKFLOOR_NOFLOOR) {
            return;
        }
        pos = eng_entity_position(engine, entity, -1);
        if (point.up_floor != 0) {
            pos.y += point.up_distance;
        } else if (point.down_floor != 0) {
            pos.y += point.down_distance;
        }
        eng_entity_set_position(engine, entity, &pos, -1, false);
    } else {
        float distance;
        if (nearest_floor(nearest, &point, &distance) != 0) {
            nmo_vector_t move = v3(0.0f, distance, 0.0f);
            eng_entity_translate(engine, entity, &move, -1, false);
        }
    }
}

bool nmo_engine_floor_slide(nmo_engine_t *engine, nmo_object_id_t id, const nmo_vector_t *previous,
                            const nmo_vector_t *position, float radius, nmo_vector_t *next)
{
    if (position == NULL || next == NULL) {
        return false;
    }
    *next = *position;
    int32_t entity = engine != NULL ? eng_entity_index(engine, id) : -1;
    if (entity < 0 || previous == NULL) {
        return false;
    }
    nmo_vector_t constrained;
    if (!eng_floor_constrain(engine, previous, position, radius, &constrained, -1)) {
        return false;
    }
    eng_entity_set_position(engine, entity, &constrained, -1, false);
    *next = constrained;
    return true;
}

void nmo_engine_floor_track_last_frame(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t entity = engine != NULL ? eng_entity_index(engine, id) : -1;
    if (entity >= 0) {
        engine->entities.data[entity].entity_flags |= CK_3DENTITY_UPDATELASTFRAME;
    }
}

float nmo_engine_floor_slope(const nmo_vector_t *normal)
{
    if (normal == NULL) {
        return 0.0f;
    }
    nmo_vector_t n = normalized(*normal);
    return (float)acos((n.z + n.x) * 0.0f + n.y);
}

int nmo_engine_floor_fit(nmo_engine_t *engine, nmo_object_id_t id, bool corners,
                         const nmo_engine_floor_fit_t *fit, nmo_engine_floor_contact_t *contact,
                         float *distance, nmo_engine_floor_transition_fn notify, void *user)
{
    int32_t entity = engine != NULL ? eng_entity_index(engine, id) : -1;
    if (entity < 0 || fit == NULL || contact == NULL || distance == NULL) {
        return CKFLOOR_NOFLOOR;
    }
    eng_floor_point_clear(contact);
    return corners ? keep_on_floor_box(engine, entity, fit, contact, distance, notify, user)
                   : keep_on_floor_point(engine, entity, fit, contact, distance, notify, user);
}

nmo_engine_character_floor_state_t *nmo_engine_block_character_floor_state(nmo_engine_block_t *block)
{
    return block != NULL ? nmo_engine_block_state(block, sizeof(nmo_engine_character_floor_state_t)) : NULL;
}

bool nmo_engine_floor_character_support(nmo_engine_t *engine, nmo_object_id_t owner,
                                        nmo_engine_floor_support_t *support)
{
    int32_t character = engine != NULL ? eng_entity_index(engine, owner) : -1;
    if (character < 0 || support == NULL) {
        return false;
    }
    int32_t reference = eng_entity_index(engine, eng_character_floor_reference(engine, owner));
    if (reference >= 0) {
        support->basement = eng_entity_position(engine, reference, -1).y;
    } else {
        eng_vector_t min, max;
        eng_collision_bounding_box(engine, character, &min, &max);
        support->basement = min.y;
    }
    support->root = nmo_engine_character_root(engine, owner);
    int32_t root = eng_entity_index(engine, support->root);
    if (root < 0) {
        return false;
    }
    eng_entity_bary_center(engine, root, &support->center);
    return true;
}

void nmo_engine_floor_fit_character(nmo_engine_t *engine, nmo_object_id_t owner,
                                    const nmo_engine_floor_support_t *support,
                                    const nmo_engine_character_floor_fit_t *fit,
                                    nmo_engine_character_floor_state_t *old, nmo_vector_t *velocity_io,
                                    nmo_engine_character_floor_result_t *result,
                                    nmo_engine_floor_transition_fn notify, void *user)
{
    if (result == NULL) {
        return;
    }
    *result = (nmo_engine_character_floor_result_t){0};
    int32_t character = engine != NULL ? eng_entity_index(engine, owner) : -1;
    if (character < 0 || support == NULL || fit == NULL || old == NULL || velocity_io == NULL) {
        return;
    }
    int32_t root = eng_entity_index(engine, support->root);
    if (root < 0) {
        return;
    }
    nmo_vector_t velocity = *velocity_io, move;
    eng_vector_t center = support->center;
    float basement = support->basement;
    eng_vector_t dir = character_direction(engine, root, fit->direction);
    dir.y = 0.0f;
    eng_vector_normalize(&dir);
    const eng_vector_t world_up = v3(0.0f, 1.0f, 0.0f);
    eng_vector_t right = normalized(eng_vector_cross(&world_up, &dir));
    right = v3(right.x * fit->extents.x, right.y * fit->extents.x, right.z * fit->extents.x);
    dir = v3(dir.x * fit->extents.y, dir.y * fit->extents.y, dir.z * fit->extents.y);
    eng_vector_t pts[4] = {
        v3(center.x + dir.x - right.x, basement, center.z + dir.z - right.z),
        v3(center.x + dir.x + right.x, basement, center.z + dir.z + right.z),
        v3(center.x - dir.x + right.x, basement, center.z - dir.z + right.z),
        v3(center.x - dir.x - right.x, basement, center.z - dir.z - right.z),
    };
    eng_floor_point_t fps[4];
    int floors[4];
    int off = test_4_points_3(engine, pts, fps, floors, fit->det);
    bool up = false;
    float higher = -1000000000.0f;
    for (int i = 0; i < 4; i++) {
        if (floors[i] == CKFLOOR_DOWN || floors[i] == CKFLOOR_UP) {
            float distance = floors[i] == CKFLOOR_DOWN ? fps[i].down_distance : fps[i].up_distance;
            if (distance > higher) {
                higher = distance;
            }
            pts[i].y += distance;
            up = up || floors[i] == CKFLOOR_UP;
        }
    }
    if (up) {
        velocity = v3(0.0f, 0.0f, 0.0f);
    }
    if (off == 0) {
        eng_vector_t fdir = normalized(v3(pts[0].x - pts[3].x + pts[1].x - pts[2].x,
                                          pts[0].y - pts[3].y + pts[1].y - pts[2].y,
                                          pts[0].z - pts[3].z + pts[1].z - pts[2].z));
        eng_vector_t fright = normalized(v3(pts[1].x - pts[0].x + pts[2].x - pts[3].x,
                                            pts[1].y - pts[0].y + pts[2].y - pts[3].y,
                                            pts[1].z - pts[0].z + pts[2].z - pts[3].z));
        eng_vector_t vup = normalized(eng_vector_cross(&fdir, &fright));
        if (fit->follow && up) {
            eng_vector_t cup;
            eng_entity_orientation(engine, character, &fdir, &cup, NULL, -1);
            float rest = 1.0f - fit->attenuation;
            vup = v3(cup.x * fit->attenuation + vup.x * rest, cup.y * fit->attenuation + vup.y * rest,
                     cup.z * fit->attenuation + vup.z * rest);
            if ((vup.z + vup.x) * 0.0f + vup.y > 0.8f) {
                fright = normalized(eng_vector_cross(&vup, &fdir));
                fdir = normalized(eng_vector_cross(&fright, &vup));
                eng_entity_set_orientation(engine, character, &fdir, &vup, &fright, -1, false);
            }
        }
        if (fit->weight <= 0.0f || up) {
            move = v3(0.0f, higher, 0.0f);
            eng_entity_translate(engine, character, &move, -1, false);
        }
        result->normal = vup;
        result->floor = floors[0] == CKFLOOR_DOWN ? fps[0].down_floor
                        : floors[0] == CKFLOOR_UP ? fps[0].up_floor
                                                  : 0;
        result->distance = higher + fit->offset;
        if (notify != NULL) {
            notify(user, NMO_ENGINE_FLOOR_SUPPORTED);
        }
    } else if (fit->keep_in) { /* the DLL's flag test is always true */
        if (notify != NULL) {
            notify(user, NMO_ENGINE_FLOOR_OUTSIDE);
        }
        eng_matrix_t last = *eng_entity_last_frame_matrix(engine, character);
        eng_entity_set_world_matrix(engine, character, &last, false);
        memcpy(pts, old->pts, sizeof(pts));
        memcpy(fps, old->fps, sizeof(fps));
        memcpy(floors, old->floors, sizeof(floors));
    } else {
        if (notify != NULL) {
            notify(user, NMO_ENGINE_FLOOR_UNSUPPORTED);
        }
    }
    memcpy(old->pts, pts, sizeof(pts));
    memcpy(old->fps, fps, sizeof(fps));
    memcpy(old->floors, floors, sizeof(floors));
    *velocity_io = velocity;
}

bool nmo_engine_floor_limit_character(nmo_engine_t *engine, nmo_object_id_t owner,
                                      nmo_vector_t *last_position)
{
    int32_t character = engine != NULL ? eng_entity_index(engine, owner) : -1;
    if (character < 0 || last_position == NULL) {
        return false;
    }
    eng_vector_t old = *last_position, min, max, corners[4];
    int32_t reference = eng_entity_index(engine, eng_character_floor_reference(engine, owner));
    eng_floor_point_t fp;
    if (reference >= 0) {
        eng_vector_t pos = eng_entity_position(engine, character, -1);
        eng_vector_t ref = eng_entity_position(engine, reference, -1);
        if (eng_floor_nearest(engine, &ref, &fp, 0) != CKFLOOR_NOFLOOR) {
            float up = fp.up_distance, down = fp.down_distance;
            bool has_up = fp.up_floor != 0, has_down = fp.down_floor != 0;
            eng_collision_bounding_box(engine, character, &min, &max);
            bottom_box_corners(min, max, corners);
            if (has_up || has_down) {
                eng_floor_point_t corner;
                for (int k = 0; k < 4; k++) {
                    if (eng_floor_nearest(engine, &corners[k], &corner, 0) == CKFLOOR_NOFLOOR) {
                        eng_vector_t back = v3((old.x - pos.x) * 1.5f + pos.x, (old.y - pos.y) * 1.5f + pos.y,
                                               (old.z - pos.z) * 1.5f + pos.z);
                        eng_entity_set_position(engine, character, &back, -1, false);
                        return false;
                    }
                }
                pos.y += has_up ? up : down;
            }
            eng_entity_set_position(engine, character, &pos, -1, false);
            *last_position = pos;
            return true;
        }
    } else {
        eng_collision_bounding_box(engine, character, &min, &max);
        eng_vector_t pos = v3((max.x + min.x) * 0.5f, min.y, (max.z + min.z) * 0.5f);
        if (eng_floor_nearest(engine, &pos, &fp, 0) != CKFLOOR_NOFLOOR) {
            nmo_object_id_t floor = fp.up_floor != 0 ? fp.up_floor : fp.down_floor;
            float distance = fp.up_floor != 0 ? fp.up_distance : fp.down_distance;
            bottom_box_corners(min, max, corners);
            pos = eng_entity_position(engine, character, -1);
            if (floor != 0) {
                pos = limits_inside(engine, floor, corners, pos);
                pos.y += distance;
            }
            eng_entity_set_position(engine, character, &pos, -1, false);
        }
    }
    return false;
}
