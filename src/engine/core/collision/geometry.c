/** @file geometry.c Runtime bounding volumes and mesh intersection. */

#include "collision_internal.h"

#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* VxOBB: a local box through a world matrix (unit axes, extents scaled by the axes' lengths) */
typedef struct obb {
    float center[3];
    float axis[3][3];
    float extent[3];
} obb_t;

static void obb_create(eng_vector_t min, eng_vector_t max, const eng_matrix_t *m, obb_t *out);

static void obb_from(nmo_engine_t *engine, int32_t entity, obb_t *out)
{
    eng_vector_t min, max;
    eng_entity_local_box(engine, entity, &min, &max);
    obb_create(min, max, &engine->entities.data[entity].world, out);
}

static double dot3(const float *a, const float *b)
{
    return (double)a[0] * b[0] + (double)a[1] * b[1] + (double)a[2] * b[2];
}

/* VxIntersect::OBBOBB: no separating axis among the fifteen */
static bool obb_overlap(const obb_t *a, const obb_t *b)
{
    const float t[3] = {b->center[0] - a->center[0], b->center[1] - a->center[1],
                        b->center[2] - a->center[2]};
    float r[3][3], abs_r[3][3], ta[3];
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            r[i][j] = (float)dot3(a->axis[i], b->axis[j]);
            abs_r[i][j] = fabsf(r[i][j]);
        }
        ta[i] = (float)dot3(t, a->axis[i]);
        if (fabsf(ta[i]) > a->extent[i] + dot3(abs_r[i], b->extent)) {
            return false;
        }
    }
    for (int j = 0; j < 3; j++) {
        const float projection[] = {abs_r[0][j], abs_r[1][j], abs_r[2][j]};
        if (fabs(dot3(t, b->axis[j])) > b->extent[j] + dot3(projection, a->extent)) {
            return false;
        }
    }
    for (int i = 0; i < 3; i++) {
        int i1 = (i + 1) % 3, i2 = (i + 2) % 3;
        for (int j = 0; j < 3; j++) {
            int j1 = (j + 1) % 3, j2 = (j + 2) % 3;
            double distance = fabs((double)ta[i2] * r[i1][j] - (double)ta[i1] * r[i2][j]);
            double reach_a = (double)a->extent[i1] * abs_r[i2][j] + (double)a->extent[i2] * abs_r[i1][j];
            double reach_b = (double)b->extent[j1] * abs_r[i][j2] + (double)b->extent[j2] * abs_r[i][j1];
            if (distance > reach_a + reach_b) {
                return false;
            }
        }
    }
    return true;
}

float eng_collision_vector_component(const eng_vector_t *v, int i)
{
    return i == 0 ? v->x : i == 1 ? v->y : v->z;
}

/* VxBbox::TransformFrom: the world-aligned box of a box through a matrix */
void eng_collision_box_transform_from(eng_vector_t *min, eng_vector_t *max, eng_vector_t smin,
                                      eng_vector_t smax, const eng_matrix_t *m)
{
    eng_vector_t center = v3((smin.x + smax.x) * 0.5f, (smin.y + smax.y) * 0.5f, (smin.z + smax.z) * 0.5f), c;
    float size[3] = {smax.x - smin.x, smax.y - smin.y, smax.z - smin.z};
    eng_vector_transform(&c, m, &center);
    float half[3];
    for (int k = 0; k < 3; k++) {
        half[k] =
            (fabsf(size[0] * m->m[0][k]) + fabsf(size[1] * m->m[1][k]) + fabsf(size[2] * m->m[2][k])) * 0.5f;
    }
    *min = v3(c.x - half[0], c.y - half[1], c.z - half[2]);
    *max = v3(c.x + half[0], c.y + half[1], c.z + half[2]);
}

/* VxIntersect::SegmentBox: the segment from `o` along `d` (t in [0, 1]) meets the box */
static bool eng_collision_segment_box(eng_vector_t o, eng_vector_t d, eng_vector_t min, eng_vector_t max)
{
    double near_t = 0.0, far_t = 1.0;
    for (int i = 0; i < 3; i++) {
        double origin = eng_collision_vector_component(&o, i),
               direction = eng_collision_vector_component(&d, i),
               lo = eng_collision_vector_component(&min, i), hi = eng_collision_vector_component(&max, i);
        if (direction == 0.0) {
            if (origin < lo || origin > hi) {
                return false;
            }
            continue;
        }
        double end = origin + direction;
        if ((origin < lo && end < lo) || (origin > hi && end > hi)) {
            return false;
        }
        double t0 = (lo - origin) / direction, t1 = (hi - origin) / direction;
        if (t0 > t1) {
            double t = t0;
            t0 = t1;
            t1 = t;
        }
        if (t0 > near_t) {
            near_t = t0;
        }
        if (t1 < far_t) {
            far_t = t1;
        }
    }
    return near_t <= far_t;
}

/* VxIntersect::PointInFace: inside the triangle as projected on its two minor axes */
static bool point_in_face(eng_vector_t p, eng_vector_t a0, eng_vector_t a1, eng_vector_t a2, eng_vector_t n)
{
    int first = 1, second = 2;
    float most = fabsf(n.x);
    if (most < fabsf(n.y)) {
        first = 0;
        second = 2;
        most = fabsf(n.y);
    }
    if (most < fabsf(n.z)) {
        first = 0;
        second = 1;
    }
    const eng_vector_t *v[3] = {&a0, &a1, &a2};
    bool positive = false, negative = false;
    for (int e = 0; e < 3; e++) {
        const eng_vector_t *a = v[e], *b = v[(e + 1) % 3];
        double px = (double)eng_collision_vector_component(&p, first) -
                    eng_collision_vector_component(a, first),
               py = (double)eng_collision_vector_component(&p, second) -
                    eng_collision_vector_component(a, second);
        double dx = (double)eng_collision_vector_component(b, first) -
                    eng_collision_vector_component(a, first),
               dy = (double)eng_collision_vector_component(b, second) -
                    eng_collision_vector_component(a, second);
        double side = px * dy - py * dx;
        positive = positive || side > 0.0;
        negative = negative || side < 0.0;
        if (positive && negative) {
            return false;
        }
    }
    if (positive || negative) {
        return true;
    }
    for (int k = 0; k < 2; k++) {
        int axis = k == 0 ? first : second;
        float x = eng_collision_vector_component(&p, axis),
              lo = fminf(eng_collision_vector_component(&a0, axis),
                         fminf(eng_collision_vector_component(&a1, axis),
                               eng_collision_vector_component(&a2, axis)));
        float hi = fmaxf(
            eng_collision_vector_component(&a0, axis),
            fmaxf(eng_collision_vector_component(&a1, axis), eng_collision_vector_component(&a2, axis)));
        if (x < lo || x > hi) {
            return false;
        }
    }
    return true;
}

/* VxIntersect::SegmentFace: the segment from `o` along `d` crosses the face's plane (t in
   [-EPSILON, 1 + EPSILON]) inside the face */
static bool eng_collision_segment_face(eng_vector_t o, eng_vector_t d, eng_vector_t a0, eng_vector_t a1,
                                       eng_vector_t a2, eng_vector_t n)
{
    double den = (double)n.x * d.x + (double)n.y * d.y + (double)n.z * d.z;
    if (fabs(den) < VX_EPSILON) {
        return false;
    }
    double num = (double)n.x * ((double)a0.x - o.x) + (double)n.y * ((double)a0.y - o.y) +
                 (double)n.z * ((double)a0.z - o.z);
    double t = num / den;
    if (t < -VX_EPSILON || t > 1.0 + VX_EPSILON) {
        return false;
    }
    eng_vector_t p = v3((float)(o.x + d.x * t), (float)(o.y + d.y * t), (float)(o.z + d.z * t));
    return point_in_face(p, a0, a1, a2, n);
}

/* Moller's coplanar triangle test (coplanar_tri_tri), relative to V0 in doubles */
static bool coplanar_tri_tri(eng_vector_t n, const eng_vector_t vi[3], const eng_vector_t ui[3])
{
    float a[3] = {fabsf(n.x), fabsf(n.y), fabsf(n.z)};
    int i0, i1;
    if (a[0] > a[1]) {
        if (a[0] > a[2]) {
            i0 = 1, i1 = 2;
        } else {
            i0 = 0, i1 = 1;
        }
    } else if (a[2] > a[1]) {
        i0 = 0, i1 = 1;
    } else {
        i0 = 0, i1 = 2;
    }
    double v[3][2], u[3][2];
    for (int i = 0; i < 3; i++) {
        v[i][0] =
            (double)eng_collision_vector_component(&vi[i], i0) - eng_collision_vector_component(&vi[0], i0);
        v[i][1] =
            (double)eng_collision_vector_component(&vi[i], i1) - eng_collision_vector_component(&vi[0], i1);
        u[i][0] =
            (double)eng_collision_vector_component(&ui[i], i0) - eng_collision_vector_component(&vi[0], i0);
        u[i][1] =
            (double)eng_collision_vector_component(&ui[i], i1) - eng_collision_vector_component(&vi[0], i1);
    }
    for (int e = 0; e < 3; e++) { /* EDGE_AGAINST_TRI_EDGES */
        const double *p0 = v[e], *p1 = v[(e + 1) % 3];
        double ax = p1[0] - p0[0], ay = p1[1] - p0[1];
        for (int k = 0; k < 3; k++) { /* EDGE_EDGE_TEST */
            const double *q0 = u[k], *q1 = u[(k + 1) % 3];
            double bx = q0[0] - q1[0], by = q0[1] - q1[1], cx = p0[0] - q0[0], cy = p0[1] - q0[1];
            double f = ay * bx - ax * by, d = by * cx - bx * cy;
            if ((f > 0 && d >= 0 && d <= f) || (f < 0 && d <= 0 && d >= f)) {
                double g = ax * cy - ay * cx;
                if (f > 0 ? (g >= 0 && g <= f) : (g <= 0 && g >= f)) {
                    return true;
                }
            }
        }
    }
    for (int pass = 0; pass < 2; pass++) { /* POINT_IN_TRI both ways */
        const double *p = pass == 0 ? v[0] : u[0];
        double (*t)[2] = pass == 0 ? u : v;
        double d[3];
        for (int k = 0; k < 3; k++) {
            const double *q0 = t[k], *q1 = t[(k + 1) % 3];
            double a1 = q1[1] - q0[1], b1 = -(q1[0] - q0[0]), c1 = -a1 * q0[0] - b1 * q0[1];
            d[k] = a1 * p[0] + b1 * p[1] + c1;
        }
        if (d[0] * d[1] > 0.0 && d[0] * d[2] > 0.0) {
            return true;
        }
    }
    return false;
}

/* The interval a triangle's edges cut on the line of the two planes (FaceFaceFromDistances) */
static bool face_interval(const double v[3], const double dist[3], double *base, double *num0, double *num1,
                          double *den0, double *den1)
{
    int k;
    double d01 = dist[0] * dist[1], d02 = dist[0] * dist[2];
    if (d01 > 0.0) {
        k = 2;
    } else if (d02 > 0.0) {
        k = 1;
    } else if (dist[1] * dist[2] > 0.0 || dist[0] != 0.0) {
        k = 0;
    } else if (dist[1] != 0.0) {
        k = 1;
    } else if (dist[2] != 0.0) {
        k = 2;
    } else {
        return false; /* coplanar */
    }
    int o0 = k == 0 ? 1 : 0, o1 = k == 2 ? 1 : 2;
    *base = v[k];
    *num0 = (v[o0] - v[k]) * dist[k];
    *num1 = (v[o1] - v[k]) * dist[k];
    *den0 = dist[k] - dist[o0];
    *den1 = dist[k] - dist[o1];
    return true;
}

/* VxIntersect::FaceFace: Moller's triangle-triangle test, without divisions */
static bool face_face(eng_vector_t a0, eng_vector_t a1, eng_vector_t a2, eng_vector_t n0, eng_vector_t b0,
                      eng_vector_t b1, eng_vector_t b2, eng_vector_t n1)
{
    const eng_vector_t a[3] = {a0, a1, a2}, b[3] = {b0, b1, b2};
    double dist_a[3], dist_b[3];
    for (int i = 0; i < 3; i++) {
        dist_b[i] =
            ((double)b[i].x - a0.x) * n0.x + ((double)b[i].y - a0.y) * n0.y + ((double)b[i].z - a0.z) * n0.z;
        dist_a[i] =
            ((double)a[i].x - b0.x) * n1.x + ((double)a[i].y - b0.y) * n1.y + ((double)a[i].z - b0.z) * n1.z;
        if (fabs(dist_b[i]) < VX_EPSILON) {
            dist_b[i] = 0.0;
        }
        if (fabs(dist_a[i]) < VX_EPSILON) {
            dist_a[i] = 0.0;
        }
    }
    if (dist_b[0] * dist_b[1] > 0.0 && dist_b[0] * dist_b[2] > 0.0) {
        return false;
    }
    if (dist_a[0] * dist_a[1] > 0.0 && dist_a[0] * dist_a[2] > 0.0) {
        return false;
    }
    double d[3] = {(double)n0.y * n1.z - (double)n0.z * n1.y, (double)n0.z * n1.x - (double)n0.x * n1.z,
                   (double)n0.x * n1.y - (double)n0.y * n1.x};
    /* binary rescaling, keeping the products in range */
    double scale_a = 0.0, scale_b = 0.0;
    for (int i = 0; i < 3; i++) {
        scale_a = fmax(scale_a, fabs(dist_a[i]));
        scale_b = fmax(scale_b, fabs(dist_b[i]));
    }
    if (scale_a == 0.0 || scale_b == 0.0) {
        return coplanar_tri_tri(n0, a, b);
    }
    int ea, eb;
    frexp(scale_a, &ea);
    frexp(scale_b, &eb);
    for (int i = 0; i < 3; i++) {
        dist_a[i] = ldexp(dist_a[i], -ea);
        dist_b[i] = ldexp(dist_b[i], -eb);
    }
    if (dist_a[0] * dist_a[1] > 0.0 && dist_a[0] * dist_a[2] > 0.0) {
        return false;
    }
    int maxc = 0;
    double most = fabs(d[0]);
    if (fabs(d[1]) > most) {
        maxc = 1;
        most = fabs(d[1]);
    }
    if (fabs(d[2]) > most) {
        maxc = 2;
    }
    const double va[3] = {
        0.0, (double)eng_collision_vector_component(&a1, maxc) - eng_collision_vector_component(&a0, maxc),
        (double)eng_collision_vector_component(&a2, maxc) - eng_collision_vector_component(&a0, maxc)};
    const double vb[3] = {
        (double)eng_collision_vector_component(&b0, maxc) - eng_collision_vector_component(&a0, maxc),
        (double)eng_collision_vector_component(&b1, maxc) - eng_collision_vector_component(&a0, maxc),
        (double)eng_collision_vector_component(&b2, maxc) - eng_collision_vector_component(&a0, maxc)};
    double abase, anum0, anum1, aden0, aden1, bbase, bnum0, bnum1, bden0, bden1;
    if (!face_interval(va, dist_a, &abase, &anum0, &anum1, &aden0, &aden1) ||
        !face_interval(vb, dist_b, &bbase, &bnum0, &bnum1, &bden0, &bden1)) {
        return coplanar_tri_tri(n0, a, b);
    }
    double aprod = aden0 * aden1, bprod = bden0 * bden1, prod = aprod * bprod;
    double ia0 = bprod * (aden1 * anum0) + abase * prod, ia1 = bprod * (aden0 * anum1) + abase * prod;
    double ib0 = aprod * (bden1 * bnum0) + bbase * prod, ib1 = aprod * (bden0 * bnum1) + bbase * prod;
    if (ia0 > ia1) {
        double t = ia0;
        ia0 = ia1;
        ia1 = t;
    }
    if (ib0 > ib1) {
        double t = ib0;
        ib0 = ib1;
        ib1 = t;
    }
    return ia1 >= ib0 && ib1 >= ia0;
}

static double dot3d(const double *a, const double *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross3d(const double *a, const double *b, double *out)
{
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

/* VxDistance::SegmentSegmentSquareDistance of the segments from o0 along d0 and o1 along d1 */
static float eng_collision_segment_segment_square_distance(eng_vector_t o0, eng_vector_t d0, eng_vector_t o1,
                                                           eng_vector_t d1)
{
    const double u[3] = {d0.x, d0.y, d0.z}, v[3] = {d1.x, d1.y, d1.z};
    const double w[3] = {(double)o0.x - o1.x, (double)o0.y - o1.y, (double)o0.z - o1.z};
    double normal[3];
    cross3d(u, v, normal);
    double den = dot3d(normal, normal), a = dot3d(u, u), c = dot3d(v, v), d = dot3d(w, u), square = 0.0;
    if (a == 0.0) {
        return (float)dot3d(w, w);
    }
    int begin = 0, end = 4;
    if (den == 0.0) {
        begin = d > 0.0 ? 2 : -d >= a ? 3 : 0;
        end = begin + 1;
    }
    square = HUGE_VAL;
    for (int boundary = begin; boundary < end; boundary++) {
        double fixed_s = boundary == 3 ? 1.0 : 0.0, fixed_t = boundary == 1 ? 1.0 : 0.0;
        const double *direction = boundary < 2 ? u : v, *other = boundary < 2 ? v : u;
        double length = boundary < 2 ? a : c, relative[3];
        for (int j = 0; j < 3; j++) {
            relative[j] = w[j] + fixed_s * u[j] - fixed_t * v[j];
        }
        double sign = boundary < 2 ? -1.0 : 1.0, projection = sign * dot3d(relative, direction), candidate,
               gradient;
        if (projection <= 0.0) {
            gradient = dot3d(relative, other);
            candidate = dot3d(relative, relative);
        } else if (projection >= length) {
            for (int j = 0; j < 3; j++) {
                relative[j] -= sign * direction[j];
            }
            gradient = dot3d(relative, other);
            candidate = dot3d(relative, relative);
        } else {
            double cr[3], ocr[3];
            cross3d(relative, direction, cr);
            candidate = dot3d(cr, cr) / length;
            cross3d(other, direction, ocr);
            gradient = dot3d(cr, ocr) / length;
        }
        bool at_minimum = boundary == 0 || boundary == 3 ? gradient <= 0.0 : gradient >= 0.0;
        if (den == 0.0 || at_minimum) {
            square = candidate;
            break;
        }
    }
    if (den != 0.0) {
        double vw[3], uw[3], end_s[3], end_t[3], cs[3], ct[3];
        cross3d(v, w, vw);
        cross3d(u, w, uw);
        double s = dot3d(vw, normal) / den, t = dot3d(uw, normal) / den;
        for (int j = 0; j < 3; j++) {
            end_s[j] = w[j] + u[j];
            end_t[j] = w[j] - v[j];
        }
        cross3d(v, end_s, cs);
        cross3d(u, end_t, ct);
        if (s >= 0.0 && t >= 0.0 && dot3d(cs, normal) <= 0.0 && dot3d(ct, normal) <= 0.0) {
            double height = dot3d(w, normal);
            square = height * height / den;
        }
    }
    return (float)square;
}

/* ============================================================================
 * Geometry of the entities
 * ============================================================================ */

/* The descendants' boxes of `parent`, in the space `inverse` takes the world to, added to the box */
static void add_child_boxes(nmo_engine_t *engine, int32_t parent, const eng_matrix_t *inverse, bool *any,
                            eng_vector_t *min, eng_vector_t *max)
{
    for (int32_t child = engine->entities.data[parent].first_child; child >= 0;
         child = engine->entities.data[child].next_sibling) {
        eng_vector_t lmin, lmax, bmin, bmax;
        if (eng_entity_local_box(engine, child, &lmin, &lmax)) {
            eng_matrix_t to_root;
            eng_matrix_multiply(&to_root, inverse, &engine->entities.data[child].world);
            eng_collision_box_transform_from(&bmin, &bmax, lmin, lmax, &to_root);
            if (!*any) {
                *min = bmin;
                *max = bmax;
                *any = true;
            } else {
                *min = v3(fminf(min->x, bmin.x), fminf(min->y, bmin.y), fminf(min->z, bmin.z));
                *max = v3(fmaxf(max->x, bmax.x), fmaxf(max->y, bmax.y), fmaxf(max->z, bmax.z));
            }
        }
        add_child_boxes(engine, child, inverse, any, min, max);
    }
}

/* GetHierarchicalBox(TRUE): the entity's and its descendants' boxes in its space */
bool eng_collision_local_hierarchical_box(nmo_engine_t *engine, int32_t root, eng_vector_t *min,
                                          eng_vector_t *max)
{
    bool any = eng_entity_local_box(engine, root, min, max);
    eng_matrix_t inverse;
    eng_matrix_inverse(&inverse, &engine->entities.data[root].world);
    add_child_boxes(engine, root, &inverse, &any, min, max);
    return any;
}

/* A 3D entity's faces (and lines) in its space: its mesh's, or a 3D sprite's two triangles */
bool eng_collision_entity_faces(nmo_engine_t *engine, nmo_object_id_t id, entity_faces_t *out)
{
    memset(out, 0, sizeof(*out));
    eng_sprite3d_t *sprite = eng_sprite3d(engine, id);
    if (sprite != NULL) {
        const float corners[4][2] = {{sprite->min.x, sprite->min.y},
                                     {sprite->min.x, sprite->max.y},
                                     {sprite->max.x, sprite->max.y},
                                     {sprite->max.x, sprite->min.y}};
        for (int k = 0; k < 4; k++) {
            out->sprite[k].position = (nmo_vector_t){corners[k][0], corners[k][1], 0.0f};
        }
        const uint16_t indices[6] = {0, 1, 2, 0, 2, 3};
        memcpy(out->sprite_indices, indices, sizeof(indices));
        out->vertex_count = 4;
        out->face_count = 2;
        out->vertices = out->sprite;
        out->indices = out->sprite_indices;
        return true;
    }
    nmo_object_id_t mesh_id = nmo_engine_entity_mesh_id(engine, id);
    nmo_engine_mesh_t mesh;
    if (mesh_id == 0 || !nmo_engine_mesh(engine, mesh_id, &mesh) || mesh.vertex_count == 0) {
        return false;
    }
    out->vertex_count = mesh.vertex_count;
    out->face_count = mesh.face_count;
    out->vertices = mesh.vertices;
    out->indices = mesh.indices;
    out->faces = mesh.faces;
    nmo_object_t *object = eng_find_object(engine, mesh_id);
    const nmo_mesh_state_t *state =
        object != NULL ? (const nmo_mesh_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(
                             engine->types, object, CKPGUID_MESH)
                       : NULL;
    if (state != NULL && state->line_indices != NULL) {
        out->line_count = (int32_t)state->line_count;
        out->lines = state->line_indices;
    }
    return true;
}

eng_vector_t eng_collision_face_vertex(const entity_faces_t *f, int32_t i)
{
    const nmo_vector_t *p = &f->vertices[i].position;
    return v3(p->x, p->y, p->z);
}

/* CKMesh::GetFaceNormal: the one the mesh keeps, built from the face when it keeps none */
eng_vector_t eng_collision_face_normal(const entity_faces_t *f, int32_t face)
{
    if (f->faces != NULL) {
        const nmo_vector_t *n = &f->faces[face].normal;
        if (n->x != 0.0f || n->y != 0.0f || n->z != 0.0f) {
            return v3(n->x, n->y, n->z);
        }
    }
    if (f->vertices == f->sprite) {
        return v3(0.0f, 0.0f, 1.0f);
    }
    eng_vector_t p0 = eng_collision_face_vertex(f, f->indices[face * 3]),
                 p1 = eng_collision_face_vertex(f, f->indices[face * 3 + 1]);
    eng_vector_t p2 = eng_collision_face_vertex(f, f->indices[face * 3 + 2]);
    eng_vector_t e1 = vsub(p1, p0), e2 = vsub(p2, p0), n = eng_vector_cross(&e1, &e2);
    eng_vector_normalize(&n);
    return n;
}

uint32_t eng_collision_box_flags(eng_vector_t p, eng_vector_t min, eng_vector_t max)
{
    uint32_t flags = 0;
    flags |= p.x < min.x ? V_LEFT : p.x > max.x ? V_RIGHT : 0u;
    flags |= p.y < min.y ? V_BOTTOM : p.y > max.y ? V_TOP : 0u;
    flags |= p.z < min.z ? V_FRONT : p.z > max.z ? V_BACK : 0u;
    return flags;
}

/* CKCollisionManager::BoxFaceIntersection: the first entity's box (a character's root body part's
   hierarchy, or with `hierarchy` its own; local or world) against the second's faces */
bool eng_collision_box_face_intersection(nmo_engine_t *engine, int32_t first, bool hierarchy, bool local,
                                         int32_t second)
{
    eng_matrix_t inverse;
    eng_matrix_identity(&inverse);
    eng_vector_t min, max;
    nmo_object_id_t id = engine->entities.data[first].id;
    if (nmo_engine_object_class(engine, id) == NMO_CID_CHARACTER) {
        int32_t root = eng_entity_index(engine, nmo_engine_character_root(engine, id));
        if (root < 0) {
            return false;
        }
        first = root;
        hierarchy = true;
    }
    if (local) {
        eng_matrix_inverse(&inverse, &engine->entities.data[first].world);
        if (hierarchy) {
            eng_collision_local_hierarchical_box(engine, first, &min, &max);
        } else {
            eng_entity_local_box(engine, first, &min, &max);
        }
    } else if (hierarchy) {
        eng_entity_hierarchical_box(engine, first, &min, &max);
    } else {
        eng_entity_world_box(engine, first, &min, &max);
    }
    eng_vector_t pts[8];
    for (int k = 0; k < 8; k++) {
        pts[k] = v3((k & 4) ? max.x : min.x, (k & 2) ? max.y : min.y, (k & 1) ? max.z : min.z);
    }
    entity_faces_t faces;
    if (!eng_collision_entity_faces(engine, engine->entities.data[second].id, &faces) ||
        faces.vertices == faces.sprite || faces.face_count == 0) {
        return false;
    }
    eng_matrix_t m;
    eng_matrix_multiply(&m, &inverse, &engine->entities.data[second].world);
    eng_vector_t *av = (eng_vector_t *)malloc((size_t)faces.vertex_count * sizeof(eng_vector_t));
    uint32_t *flags = (uint32_t *)malloc((size_t)faces.vertex_count * sizeof(uint32_t));
    bool hit = false;
    uint32_t all = V_ALL;
    for (int32_t v = 0; av != NULL && flags != NULL && v < faces.vertex_count; v++) {
        eng_vector_t p = eng_collision_face_vertex(&faces, v);
        eng_vector_transform(&av[v], &m, &p);
        flags[v] = eng_collision_box_flags(av[v], min, max);
        all &= flags[v];
    }
    for (int32_t i = 0; av != NULL && flags != NULL && !all && !hit && i < faces.face_count; i++) {
        const uint16_t *k = &faces.indices[i * 3];
        if (!flags[k[0]] || !flags[k[1]] || !flags[k[2]]) {
            hit = true;
            break;
        }
        if (flags[k[0]] & flags[k[1]] & flags[k[2]]) {
            continue;
        }
        eng_vector_t p0 = av[k[0]], p1 = av[k[1]], p2 = av[k[2]];
        if (eng_collision_segment_box(p0, vsub(p1, p0), min, max) ||
            eng_collision_segment_box(p1, vsub(p2, p1), min, max) ||
            eng_collision_segment_box(p0, vsub(p2, p0), min, max)) {
            hit = true;
            break;
        }
        eng_vector_t n0 = eng_collision_face_normal(&faces, i), normal;
        eng_vector_rotate(&normal, &m, &n0);
        /* the box's diagonal most along the normal */
        int i0 = 0, i1 = 7;
        eng_vector_t diag = vsub(pts[0], pts[7]);
        float most = fabsf(normal.x * diag.x + normal.y * diag.y + normal.z * diag.z);
        for (int pair = 1; pair < 4; pair++) {
            diag = vsub(pts[pair], pts[7 - pair]);
            float dp = fabsf(normal.x * diag.x + normal.y * diag.y + normal.z * diag.z);
            if (dp > most) {
                most = dp;
                i0 = pair;
                i1 = 7 - pair;
            }
        }
        if (eng_collision_segment_face(pts[i0], vsub(pts[i1], pts[i0]), p0, p1, p2, normal)) {
            hit = true;
        }
    }
    free(av);
    free(flags);
    return hit;
}

/* CKCollisionManager::FaceFaceIntersection: a face (or line) of one entity across one of the other; on a
   face against a face, the first's face in `touching` and the second's in `touched` when given */
#define FACE_EPSILON 0.001f
bool eng_collision_face_face_intersection(nmo_engine_t *engine, int32_t first, int32_t second,
                                          int32_t *touching, int32_t *touched)
{
    eng_vector_t wmin1, wmax1, wmin2, wmax2;
    eng_entity_world_box(engine, first, &wmin1, &wmax1);
    eng_entity_world_box(engine, second, &wmin2, &wmax2);
    if (wmin1.x > wmax2.x + FACE_EPSILON || wmin1.y > wmax2.y + FACE_EPSILON ||
        wmin1.z > wmax2.z + FACE_EPSILON || wmax1.x < wmin2.x - FACE_EPSILON ||
        wmax1.y < wmin2.y - FACE_EPSILON || wmax1.z < wmin2.z - FACE_EPSILON) {
        return false;
    }
    entity_faces_t f1, f2;
    if (!eng_collision_entity_faces(engine, engine->entities.data[first].id, &f1) ||
        !eng_collision_entity_faces(engine, engine->entities.data[second].id, &f2)) {
        return false;
    }
    eng_matrix_t inv1, inv2, m21, m12;
    eng_matrix_inverse(&inv1, &engine->entities.data[first].world);
    eng_matrix_inverse(&inv2, &engine->entities.data[second].world);
    eng_matrix_multiply(&m21, &inv1, &engine->entities.data[second].world);
    eng_matrix_multiply(&m12, &inv2, &engine->entities.data[first].world);
    eng_vector_t lmin1, lmax1, lmin2, lmax2, imin1, imax1, imin2, imax2;
    eng_entity_local_box(engine, first, &lmin1, &lmax1);
    eng_entity_local_box(engine, second, &lmin2, &lmax2);
    if (f1.vertices == f1.sprite) {
        lmin1 = v3(f1.sprite[0].position.x, f1.sprite[0].position.y, 0.0f);
        lmax1 = v3(f1.sprite[2].position.x, f1.sprite[2].position.y, 0.0f);
    }
    if (f2.vertices == f2.sprite) {
        lmin2 = v3(f2.sprite[0].position.x, f2.sprite[0].position.y, 0.0f);
        lmax2 = v3(f2.sprite[2].position.x, f2.sprite[2].position.y, 0.0f);
    }
    const eng_vector_t eps = {FACE_EPSILON, FACE_EPSILON, FACE_EPSILON};
    lmin1 = vsub(lmin1, eps), lmax1 = v3(lmax1.x + eps.x, lmax1.y + eps.y, lmax1.z + eps.z);
    lmin2 = vsub(lmin2, eps), lmax2 = v3(lmax2.x + eps.x, lmax2.y + eps.y, lmax2.z + eps.z);
    eng_collision_box_transform_from(&imin1, &imax1, lmin1, lmax1,
                                     &m12); /* the first's box in the second's space */
    eng_collision_box_transform_from(&imin2, &imax2, lmin2, lmax2, &m21);
    int32_t most = f1.vertex_count > f2.vertex_count ? f1.vertex_count : f2.vertex_count;
    /* One flag array for both: the original indexes the first's vertices and the second's alike */
    uint32_t *flags = (uint32_t *)calloc((size_t)most, sizeof(uint32_t));
    eng_vector_t *bv = (eng_vector_t *)malloc((size_t)f2.vertex_count * sizeof(eng_vector_t));
    if (flags == NULL || bv == NULL) {
        free(flags);
        free(bv);
        return false;
    }
    for (int32_t x = 0; x < f2.vertex_count; x++) {
        eng_vector_t p = eng_collision_face_vertex(&f2, x);
        eng_vector_transform(&bv[x], &m21, &p);
    }
    for (int32_t x = 0; x < f1.vertex_count; x++) {
        flags[x] |= eng_collision_box_flags(eng_collision_face_vertex(&f1, x), imin2, imax2);
    }
    for (int32_t x = 0; x < f2.vertex_count; x++) {
        flags[x] |= eng_collision_box_flags(eng_collision_face_vertex(&f2, x), imin1, imax1)
                    << 8; /* the second's own, against the first's box */
    }
    bool hit = false;
    for (int32_t i = 0; !hit && i < f2.face_count; i++) {
        const uint16_t *bk = &f2.indices[i * 3];
        if ((flags[bk[0]] & flags[bk[1]] & flags[bk[2]]) & (V_ALL << 8)) {
            continue;
        }
        eng_vector_t n2 = eng_collision_face_normal(&f2, i), bn;
        eng_vector_rotate(&bn, &m21, &n2);
        for (int32_t j = 0; j < f1.face_count; j++) {
            const uint16_t *ak = &f1.indices[j * 3];
            if ((flags[ak[0]] & flags[ak[1]] & flags[ak[2]]) & V_ALL) {
                continue;
            }
            if (face_face(eng_collision_face_vertex(&f1, ak[0]), eng_collision_face_vertex(&f1, ak[1]),
                          eng_collision_face_vertex(&f1, ak[2]), eng_collision_face_normal(&f1, j), bv[bk[0]],
                          bv[bk[1]], bv[bk[2]], bn)) {
                if (touching != NULL) {
                    *touching = j;
                    *touched = i;
                }
                hit = true;
                break;
            }
        }
    }
    for (int32_t i = 0; !hit && f2.line_count > 0 && i < f1.face_count; i++) {
        const uint16_t *ak = &f1.indices[i * 3];
        if ((flags[ak[0]] & flags[ak[1]] & flags[ak[2]]) & V_ALL) {
            continue;
        }
        eng_vector_t a0 = eng_collision_face_vertex(&f1, ak[0]);
        for (int32_t j = 0; j < f2.line_count; j++) {
            const uint16_t *bk = &f2.lines[j * 2];
            if ((flags[bk[0]] & flags[bk[1]]) & (V_ALL << 8)) {
                continue;
            }
            if (eng_collision_segment_face(
                    bv[bk[0]], vsub(bv[bk[1]], bv[bk[0]]), a0, eng_collision_face_vertex(&f1, ak[1]),
                    eng_collision_face_vertex(&f1, ak[2]), eng_collision_face_normal(&f1, i))) {
                hit = true;
                break;
            }
        }
    }
    for (int32_t i = 0; !hit && f1.line_count > 0 && i < f2.face_count; i++) {
        const uint16_t *bk = &f2.indices[i * 3];
        if ((flags[bk[0]] & flags[bk[1]] & flags[bk[2]]) & (V_ALL << 8)) {
            continue;
        }
        eng_vector_t n2 = eng_collision_face_normal(&f2, i), bn;
        eng_vector_rotate(&bn, &m21, &n2);
        for (int32_t j = 0; j < f1.line_count; j++) {
            const uint16_t *ak = &f1.lines[j * 2];
            if ((flags[ak[0]] & flags[ak[1]]) & V_ALL) {
                continue;
            }
            eng_vector_t a0 = eng_collision_face_vertex(&f1, ak[0]);
            if (eng_collision_segment_face(a0, vsub(eng_collision_face_vertex(&f1, ak[1]), a0), bv[bk[0]],
                                           bv[bk[1]], bv[bk[2]], bn)) {
                hit = true;
                break;
            }
        }
    }
    if (!hit && f1.line_count > 0 && f2.line_count > 0) {
        eng_vector_t size = vsub(wmax1, wmin1);
        float threshold = (size.x * size.x + size.y * size.y + size.z * size.z) * 0.0001f;
        for (int32_t i = 0; !hit && i < f2.line_count; i++) {
            const uint16_t *bk = &f2.lines[i * 2];
            if ((flags[bk[0]] & flags[bk[1]]) & (V_ALL << 8)) {
                continue;
            }
            for (int32_t j = 0; j < f1.line_count; j++) {
                const uint16_t *ak = &f1.lines[j * 2];
                if ((flags[ak[0]] & flags[ak[1]]) & V_ALL) {
                    continue;
                }
                eng_vector_t a0 = eng_collision_face_vertex(&f1, ak[0]);
                if (eng_collision_segment_segment_square_distance(
                        a0, vsub(eng_collision_face_vertex(&f1, ak[1]), a0), bv[bk[0]],
                        vsub(bv[bk[1]], bv[bk[0]])) < threshold) {
                    hit = true;
                    break;
                }
            }
        }
    }
    free(flags);
    free(bv);
    return hit;
}

/* The VxFrustum of a camera (VxFrustum::Update's planes): the five plane normals FrustumOBB tests */
typedef struct frustum {
    eng_vector_t origin, right, up, dir;
    float rbound, ubound, dmin, dmax, dratio;
    eng_vector_t normals[5]; /* far, bottom, up, left, right */
} frustum_t;

static eng_vector_t plane_normal(eng_vector_t b, eng_vector_t c) /* VxPlane(0, b, c) */
{
    double nx = (double)b.y * c.z - (double)b.z * c.y, ny = (double)b.z * c.x - (double)b.x * c.z;
    double nz = (double)b.x * c.y - (double)b.y * c.x, length = nx * nx + ny * ny + nz * nz;
    if (length == 0.0) {
        return v3(0.0f, 0.0f, 0.0f);
    }
    double inverse = 1.0 / sqrt(length);
    return v3((float)(nx * inverse), (float)(ny * inverse), (float)(nz * inverse));
}

static void frustum_make(frustum_t *f, eng_vector_t origin, eng_vector_t right, eng_vector_t up,
                         eng_vector_t dir, float near_plane, float far_plane, float fov, float aspect)
{
    f->origin = origin, f->right = right, f->up = up, f->dir = dir;
    f->rbound = tanf(fov * 0.5f) * near_plane;
    f->ubound = tanf(fov * 0.5f) * near_plane * aspect;
    f->dmin = near_plane;
    f->dmax = far_plane;
    f->dratio = far_plane / near_plane;
    eng_vector_t n = v3(dir.x * f->dmin, dir.y * f->dmin, dir.z * f->dmin);
    eng_vector_t u = v3(up.x * f->ubound, up.y * f->ubound, up.z * f->ubound);
    eng_vector_t r = v3(right.x * f->rbound, right.y * f->rbound, right.z * f->rbound);
    eng_vector_t nbl = vsub(vsub(n, r), u), ntl = v3(n.x - r.x + u.x, n.y - r.y + u.y, n.z - r.z + u.z);
    eng_vector_t nbr = v3(n.x + r.x - u.x, n.y + r.y - u.y, n.z + r.z - u.z);
    eng_vector_t ntr = v3(n.x + r.x + u.x, n.y + r.y + u.y, n.z + r.z + u.z);
    f->normals[0] = dir;
    f->normals[1] = plane_normal(nbr, nbl);
    f->normals[2] = plane_normal(ntl, ntr);
    f->normals[3] = plane_normal(nbl, ntl);
    f->normals[4] = plane_normal(ntr, nbr);
}

static double ddot(eng_vector_t a, eng_vector_t b)
{
    return (double)a.x * b.x + (double)a.y * b.y + (double)a.z * b.z;
}

/* VxIntersect::FrustumOBB: no separating axis among the box's three and the frustum's five */
static bool frustum_obb(const frustum_t *f, eng_vector_t min, eng_vector_t max, const eng_matrix_t *m)
{
    eng_vector_t half = v3((max.x - min.x) * 0.5f, (max.y - min.y) * 0.5f, (max.z - min.z) * 0.5f);
    eng_vector_t center = v3((max.x + min.x) * 0.5f, (max.y + min.y) * 0.5f, (max.z + min.z) * 0.5f), world;
    eng_vector_transform(&world, m, &center);
    eng_vector_t rel = vsub(world, f->origin);
    eng_vector_t axes[3];
    float halves[3] = {half.x, half.y, half.z};
    for (int i = 0; i < 3; i++) {
        double x = m->m[i][0], y = m->m[i][1], z = m->m[i][2], length = sqrt(x * x + y * y + z * z);
        axes[i] = length != 0.0 ? v3((float)(x / length), (float)(y / length), (float)(z / length))
                                : v3((float)x, (float)y, (float)z);
        halves[i] = (float)((double)halves[i] * length);
    }
    const eng_vector_t tests[8] = {axes[0],       axes[1],       axes[2],       f->normals[0],
                                   f->normals[1], f->normals[2], f->normals[3], f->normals[4]};
    for (int t = 0; t < 8; t++) {
        eng_vector_t axis = tests[t];
        double c = ddot(axis, rel);
        double r = fabs(ddot(axis, axes[0])) * halves[0] + fabs(ddot(axis, axes[1])) * halves[1] +
                   fabs(ddot(axis, axes[2])) * halves[2];
        double bound = fabs(ddot(axis, f->up)) * f->ubound + fabs(ddot(axis, f->right)) * f->rbound;
        double d = ddot(axis, f->dir) * f->dmin, lo = d - bound, hi = d + bound;
        if (lo < 0.0) {
            lo *= f->dratio;
        }
        if (hi > 0.0) {
            hi *= f->dratio;
        }
        if (c + r < lo || c - r > hi) {
            return false;
        }
    }
    return true;
}

/* ============================================================================
 * The blocks
 * ============================================================================ */

/*
 * Sphere Sphere Intersection: True when the two entities' spheres meet: each
 * its mesh's sphere in the world (CK3dEntity::GetBaryCenter and GetRadius),
 * or with its Hierarchy input the sphere around its hierarchy's world box.
 */
static void entity_sphere(nmo_engine_t *engine, int32_t index, bool hierarchy, eng_vector_t *center,
                          float *radius)
{
    if (hierarchy) {
        eng_vector_t min, max;
        eng_entity_hierarchical_box(engine, index, &min, &max);
        eng_vector_t size = vsub(max, min);
        *radius = 0.5f * eng_vector_magnitude(&size);
        *center = v3((max.x + min.x) * 0.5f, (max.y + min.y) * 0.5f, (max.z + min.z) * 0.5f);
    } else {
        *radius = eng_entity_radius(engine, index);
        eng_entity_bary_center(engine, index, center);
    }
}

void eng_collision_bounding_box(nmo_engine_t *engine, int32_t index, eng_vector_t *min, eng_vector_t *max)
{
    bool valid = nmo_engine_object_class(engine, engine->entities.data[index].id) == NMO_CID_CHARACTER
                     ? eng_entity_hierarchical_box(engine, index, min, max)
                     : eng_entity_world_box(engine, index, min, max);
    if (!valid) {
        *min = *max = eng_entity_position(engine, index, -1);
    }
}

void eng_collision_local_bounding_box(nmo_engine_t *engine, int32_t index, eng_vector_t *min,
                                      eng_vector_t *max)
{
    bool valid = nmo_engine_object_class(engine, engine->entities.data[index].id) == NMO_CID_CHARACTER
                     ? eng_collision_local_hierarchical_box(engine, index, min, max)
                     : eng_entity_local_box(engine, index, min, max);
    if (!valid) {
        *min = *max = v3(0.0f, 0.0f, 0.0f);
    }
}

bool eng_collision_boxes_meet(eng_vector_t amin, eng_vector_t amax, eng_vector_t bmin, eng_vector_t bmax)
{
    return amin.x <= bmax.x && amax.x >= bmin.x && amin.y <= bmax.y && amax.y >= bmin.y && amin.z <= bmax.z &&
           amax.z >= bmin.z;
}

static bool manager_box(nmo_engine_t *engine, int32_t *index, bool hierarchy, bool local, eng_vector_t *min,
                        eng_vector_t *max)
{
    nmo_object_id_t id = engine->entities.data[*index].id;
    if (nmo_engine_object_class(engine, id) == NMO_CID_CHARACTER) {
        *index = eng_entity_index(engine, nmo_engine_character_root(engine, id));
        if (*index < 0) {
            return false;
        }
        hierarchy = true;
    }
    bool valid = hierarchy ? (local ? eng_collision_local_hierarchical_box(engine, *index, min, max)
                                    : eng_entity_hierarchical_box(engine, *index, min, max))
                           : (local ? eng_entity_local_box(engine, *index, min, max)
                                    : eng_entity_world_box(engine, *index, min, max));
    if (!valid) {
        *min = *max = local ? v3(0.0f, 0.0f, 0.0f) : eng_entity_position(engine, *index, -1);
    }
    return true;
}

static float box_midpoint(float a, float b)
{
    return (float)(((double)a + b) * 0.5);
}

static void obb_create(eng_vector_t min, eng_vector_t max, const eng_matrix_t *m, obb_t *out)
{
    eng_vector_t center =
                     v3(box_midpoint(min.x, max.x), box_midpoint(min.y, max.y), box_midpoint(min.z, max.z)),
                 c;
    eng_vector_transform(&c, m, &center);
    out->center[0] = c.x;
    out->center[1] = c.y;
    out->center[2] = c.z;
    const double half[3] = {((double)max.x - min.x) * 0.5, ((double)max.y - min.y) * 0.5,
                            ((double)max.z - min.z) * 0.5};
    for (int i = 0; i < 3; i++) {
        double length = sqrt(dot3(m->m[i], m->m[i]));
        for (int k = 0; k < 3; k++) {
            out->axis[i][k] = length > 0.0 ? (float)(m->m[i][k] / length) : 0.0f;
        }
        out->extent[i] = (float)(half[i] * length);
    }
}

static void obb_aligned(eng_vector_t min, eng_vector_t max, obb_t *out)
{
    memset(out, 0, sizeof(*out));
    out->center[0] = box_midpoint(min.x, max.x);
    out->center[1] = box_midpoint(min.y, max.y);
    out->center[2] = box_midpoint(min.z, max.z);
    out->axis[0][0] = out->axis[1][1] = out->axis[2][2] = 1.0f;
    out->extent[0] = (float)(((double)max.x - min.x) * 0.5);
    out->extent[1] = (float)(((double)max.y - min.y) * 0.5);
    out->extent[2] = (float)(((double)max.z - min.z) * 0.5);
}

bool eng_collision_manager_boxes(nmo_engine_t *engine, int32_t e1, bool h1, bool l1, int32_t e2, bool h2,
                                 bool l2)
{
    eng_vector_t min1, max1, min2, max2;
    if (!manager_box(engine, &e1, h1, l1, &min1, &max1) || !manager_box(engine, &e2, h2, l2, &min2, &max2)) {
        return false;
    }
    if (!l1 && !l2) {
        return eng_collision_boxes_meet(min1, max1, min2, max2);
    }
    obb_t a, b;
    if (l1) {
        obb_create(min1, max1, &engine->entities.data[e1].world, &a);
    } else {
        obb_aligned(min1, max1, &a);
    }
    if (l2) {
        obb_create(min2, max2, &engine->entities.data[e2].world, &b);
    } else {
        obb_aligned(min2, max2, &b);
    }
    return obb_overlap(&a, &b);
}

int32_t eng_collision_nearest_vertex(nmo_engine_t *engine, int32_t index, eng_vector_t world)
{
    entity_faces_t f;
    if (!eng_collision_entity_faces(engine, engine->entities.data[index].id, &f) || f.vertices == f.sprite ||
        f.vertex_count == 0) {
        return -1;
    }
    eng_vector_t pos;
    eng_entity_inverse_transform(engine, index, &pos, &world, -1);
    float best = 10000000.0f;
    int32_t nearest = -1;
    for (int32_t i = 0; i < f.vertex_count; i++) {
        eng_vector_t d = vsub(eng_collision_face_vertex(&f, i), pos);
        float d2 = d.x * d.x + d.y * d.y + d.z * d.z;
        if (d2 < best) {
            best = d2;
            nearest = i;
        }
    }
    return nearest;
}

bool nmo_engine_collision_boxes(nmo_engine_t *engine, nmo_object_id_t first, nmo_object_id_t second)
{
    if (engine == NULL) {
        return false;
    }
    int32_t a = eng_entity_index(engine, first), b = eng_entity_index(engine, second);
    if (a < 0 || b < 0) {
        return false;
    }
    obb_t first_box, second_box;
    obb_from(engine, a, &first_box);
    obb_from(engine, b, &second_box);
    return obb_overlap(&first_box, &second_box);
}

bool nmo_engine_collision_sphere(nmo_engine_t *engine, nmo_object_id_t entity, bool hierarchy,
                                 nmo_engine_collision_sphere_t *sphere)
{
    int32_t index = engine != NULL ? eng_entity_index(engine, entity) : -1;
    if (index < 0 || sphere == NULL) {
        return false;
    }
    entity_sphere(engine, index, hierarchy, &sphere->center, &sphere->radius);
    return true;
}

bool nmo_engine_collision_spheres(const nmo_engine_collision_sphere_t *a,
                                  const nmo_engine_collision_sphere_t *b)
{
    if (a == NULL || b == NULL) {
        return false;
    }
    nmo_vector_t d = vsub(b->center, a->center);
    float reach = (a->radius + b->radius) * (a->radius + b->radius);
    return !(reach < d.x * d.x + d.y * d.y + d.z * d.z);
}

nmo_engine_vertical_overlap_t
nmo_engine_collision_vertical_overlap(nmo_engine_t *engine, nmo_object_id_t first, nmo_object_id_t second)
{
    if (engine == NULL) {
        return NMO_ENGINE_HEIGHT_CONTAINED;
    }
    int32_t a = eng_entity_index(engine, first), c = eng_entity_index(engine, second);
    if (a < 0 || c < 0) {
        return NMO_ENGINE_HEIGHT_CONTAINED;
    }
    nmo_vector_t amin, amax, bmin, bmax;
    eng_entity_world_box(engine, a, &amin, &amax);
    eng_entity_world_box(engine, c, &bmin, &bmax);
    if (amin.y > bmax.y) {
        return NMO_ENGINE_FIRST_ABOVE;
    }
    if (bmin.y > amax.y) {
        return NMO_ENGINE_SECOND_ABOVE;
    }
    if (amin.y > bmin.y && amax.y > bmax.y) {
        return NMO_ENGINE_FIRST_OVERLAPS_ABOVE;
    }
    if (bmin.y > amin.y && bmax.y > amax.y) {
        return NMO_ENGINE_SECOND_OVERLAPS_ABOVE;
    }
    return NMO_ENGINE_HEIGHT_CONTAINED;
}

bool nmo_engine_collision_frustum(nmo_engine_t *engine, nmo_object_id_t camera, nmo_object_id_t entity,
                                  bool local, bool hierarchy)
{
    if (engine == NULL) {
        return false;
    }
    int32_t cam = eng_entity_index(engine, camera), ent = eng_entity_index(engine, entity);
    if (cam < 0 || ent < 0) {
        return false;
    }
    eng_vector_t dir, up, right, pos = eng_entity_position(engine, cam, -1);
    eng_entity_orientation(engine, cam, &dir, &up, &right, -1);
    float fov = 0.5f, near_plane = 1.0f, far_plane = 4000.0f;
    eng_camera_fov(engine, camera, &fov);
    eng_camera_planes(engine, camera, &near_plane, &far_plane);
    nmo_object_t *object = eng_find_object(engine, camera);
    const nmo_camera_state_t *state =
        object != NULL ? (const nmo_camera_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(
                             engine->types, object, CKPGUID_CAMERA)
                       : NULL;
    int32_t width = state != NULL ? state->aspect_width : 4,
            height = state != NULL ? state->aspect_height : 3;
    frustum_t frustum;
    frustum_make(&frustum, pos, right, up, dir, near_plane, far_plane, fov, (float)height / (float)width);
    eng_vector_t min, max;
    eng_matrix_t identity;
    eng_matrix_identity(&identity);
    if (local) {
        if (hierarchy) {
            eng_collision_local_hierarchical_box(engine, ent, &min, &max);
        } else {
            eng_entity_local_box(engine, ent, &min, &max);
        }
    } else if (hierarchy) {
        eng_entity_hierarchical_box(engine, ent, &min, &max);
    } else {
        eng_entity_world_box(engine, ent, &min, &max);
    }
    return frustum_obb(&frustum, min, max, local ? &engine->entities.data[ent].world : &identity);
}

bool nmo_engine_collision_box_faces(nmo_engine_t *engine, nmo_object_id_t first, nmo_object_id_t second,
                                    bool hierarchy)
{
    if (engine == NULL) {
        return false;
    }
    int32_t a = eng_entity_index(engine, first), b = eng_entity_index(engine, second);
    return a >= 0 && b >= 0 && eng_collision_box_face_intersection(engine, a, hierarchy, true, b);
}

bool nmo_engine_collision_faces(nmo_engine_t *engine, nmo_object_id_t first, nmo_object_id_t second)
{
    if (engine == NULL) {
        return false;
    }
    int32_t a = eng_entity_index(engine, first), b = eng_entity_index(engine, second);
    return a >= 0 && b >= 0 && eng_collision_face_face_intersection(engine, a, b, NULL, NULL);
}
