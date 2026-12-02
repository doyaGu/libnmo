/** @file entity_queries.c Entity and polyline geometry queries. */

#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_entity_queries.h"
#include "curve.h"
#include "object/nmo_class_ids.h"
#include <math.h>
#include <stdlib.h>

/* The position Scaleable Proximity measures from: the barycenter, or the position. */
nmo_vector_t nmo_engine_entity_proximity_point(nmo_engine_t *engine, nmo_object_id_t id, bool barycenter)
{
    int32_t entity = eng_entity_index(engine, id);
    eng_vector_t p = {0};
    if (entity < 0) return p;
    if (barycenter) {
        /* A character would take its bounding box's center: the engine has no box for it */
        eng_entity_bary_center(engine, entity, &p);
    } else {
        p = eng_entity_position(engine, entity, -1);
    }
    return p;
}

/* CK3dEntity::GetBoundingBox(FALSE): at its position when it has no geometry */
static void entity_world_box(nmo_engine_t *engine, int32_t index, eng_vector_t *min, eng_vector_t *max)
{
    if (!eng_entity_world_box(engine, index, min, max)) {
        *min = *max = eng_entity_position(engine, index, -1);
    }
}


void nmo_engine_group_bounds(nmo_engine_t *engine, nmo_object_id_t group, nmo_box_t *out)
{
    eng_vector_t min = {10000.0f, 10000.0f, 10000.0f}, max = {-10000.0f, -10000.0f, -10000.0f};
    int32_t count = nmo_engine_group_count(engine, group);
    for (int32_t i = 0; i < count; i++) {
        int32_t index = eng_entity_index(engine, nmo_engine_group_object(engine, group, i));
        if (index < 0) {
            continue;
        }
        eng_vector_t emin, emax;
        entity_world_box(engine, index, &emin, &emax);
        min = (eng_vector_t){fminf(min.x, emin.x), fminf(min.y, emin.y), fminf(min.z, emin.z)};
        max = (eng_vector_t){fmaxf(max.x, emax.x), fmaxf(max.y, emax.y), fmaxf(max.z, emax.z)};
    }
    *out = (nmo_box_t){min, max};
}

void nmo_engine_curve_set_endpoints(nmo_engine_t *engine, nmo_object_id_t curve, const nmo_vector_t ends[2])
{
    const eng_curve_points_t *points = eng_curve_points(engine, curve);
    for (size_t i = 0; points != NULL && i < 2 && i < points->count; i++) {
        int32_t point = eng_entity_index(engine, points->ids[i]);
        if (point >= 0) {
            eng_entity_set_position(engine, point, &ends[i], -1, false);
        }
    }
}

bool nmo_engine_curve_has_points(nmo_engine_t *engine, nmo_object_id_t curve)
{
    return curve != 0 && eng_curve_points(engine, curve) != NULL;
}

nmo_object_id_t nmo_engine_curve_named_point(nmo_engine_t *engine, nmo_object_id_t curve, int32_t index, const char *name)
{
    const eng_curve_points_t *points = eng_curve_points(engine, curve);
    if (points == NULL || index < 0 || (size_t)index >= points->count) return 0;
    nmo_object_id_t point = points->ids[index];
    if (name != NULL) (void)eng_set_object_name(engine, point, name);
    return point;
}

static bool project_on_segment_xz(eng_vector_t *out, const eng_vector_t *a, const eng_vector_t *c,
                                  const eng_vector_t *p)
{
    float dx = c->x - a->x, dy = c->y - a->y, dz = c->z - a->z;
    double nx = -(double)dz;
    float nz = dx;
    double length = sqrt(nx * nx + (double)nz * nz);
    if (length != 0.0) {
        double inv = 1.0 / length;
        nx = nx * inv;
        nz = (float)(inv * dx);
    }
    double pz = (double)p->z - a->z, px = (double)p->x - a->x;
    double det = nx * dz - (double)nz * dx;
    float t = (float)((pz * nx - px * nz) / det);
    float s = (float)((pz * dx - px * dz) / det);
    if (t > 1.0f || t < 0.0f) {
        return false;
    }
    double x = nx * s + p->x;
    float z = s * nz + p->z;
    out->x = (float)x;
    out->z = z;
    out->y = dx == 0.0f ? (float)((z - a->z) / (c->z - a->z) * dy + a->y)
                        : (float)((x - a->x) / dx * dy + a->y);
    return true;
}

static float distance_squared(const eng_vector_t *a, const eng_vector_t *c)
{
    float dx = a->x - c->x, dy = a->y - c->y, dz = a->z - c->z;
    return dz * dz + dy * dy + dx * dx;
}


nmo_status_t nmo_engine_curve_nearest_polyline(nmo_engine_t *engine, nmo_object_id_t curve,
    nmo_vector_t pos, float height, nmo_vector_t *out_position, float *out_step)
{
    const eng_curve_points_t *view = eng_curve_points(engine, curve);
    if (view == NULL) return NMO_ERR_NOT_FOUND;
    size_t count = view->count;
    if (count == 0) {
        return NMO_ERR_INVALID_ARGUMENT; /* the DLL reads a point it never found */
    }
    nmo_object_id_t *ids =
        (nmo_object_id_t *)eng_storage_alloc(engine->host_allocator, count * sizeof(*ids));
    eng_vector_t *positions =
        (eng_vector_t *)eng_storage_alloc(engine->host_allocator, count * sizeof(*positions));
    if (ids == NULL || positions == NULL) {
        eng_storage_free(engine->host_allocator, ids);
        eng_storage_free(engine->host_allocator, positions);
        return NMO_ERR_NOMEM;
    }
    memcpy(ids, view->ids, count * sizeof(*ids));
    for (size_t i = 0; i < count; i++) {
        int32_t index = eng_entity_index(engine, ids[i]);
        positions[i] = index >= 0 ? eng_entity_position(engine, index, -1) : (eng_vector_t){0, 0, 0};
    }
    float best_3d = 1000000000.0f, best_xz = 1000000000.0f;
    eng_vector_t near_3d = {0, 0, 0}, from_3d = {0, 0, 0}, near_xz = {0, 0, 0}, from_xz = {0, 0, 0};
    nmo_object_id_t point_3d = 0, point_xz = 0;
    bool found = false;
    for (size_t i = 0; i < count; i++) {
        size_t next = i == count - 1 ? 0 : i + 1;
        const eng_vector_t *p = &positions[i], *q = &positions[next];
        float pxz = (pos.z - p->z) * (pos.z - p->z) + (pos.x - p->x) * (pos.x - p->x);
        float qxz = (pos.z - q->z) * (pos.z - q->z) + (pos.x - q->x) * (pos.x - q->x);
        eng_vector_t proj = {0, 0, 0};
        if (project_on_segment_xz(&proj, p, q, &pos)) {
            float dy = proj.y - pos.y;
            float d3 = distance_squared(&proj, &pos);
            if (best_3d > d3) {
                best_3d = d3;
                near_3d = proj;
                from_3d = *p;
                point_3d = ids[i];
            }
            float dxz = (proj.z - pos.z) * (proj.z - pos.z) + (proj.x - pos.x) * (proj.x - pos.x);
            if (best_xz > dxz && fabsf(dy) < height) {
                best_xz = dxz;
                near_xz = proj;
                from_xz = *p;
                point_xz = ids[i];
                found = true;
            }
        } else {
            float dp = p->y - pos.y, dq = q->y - pos.y;
            float d3 = distance_squared(p, &pos);
            if (best_3d > d3) {
                best_3d = d3;
                near_3d = from_3d = *p;
                point_3d = ids[i];
            }
            d3 = distance_squared(q, &pos);
            if (best_3d > d3) {
                best_3d = d3;
                near_3d = from_3d = *q;
                point_3d = ids[next];
            }
            if (best_xz > pxz && fabsf(dp) < height) {
                best_xz = pxz;
                near_xz = from_xz = *p;
                point_xz = ids[i];
                found = true;
            }
            if (best_xz > qxz && fabsf(dq) < height) {
                best_xz = qxz;
                near_xz = from_xz = *q;
                point_xz = ids[next];
                found = true;
            }
        }
    }
    eng_storage_free(engine->host_allocator, ids);
    eng_storage_free(engine->host_allocator, positions);
    eng_vector_t near = found ? near_xz : near_3d, from = found ? from_xz : from_3d;
    nmo_object_id_t point = found ? point_xz : point_3d;
    float curve_length = 0.0f, point_length = 0.0f;
    eng_curve_length(engine, curve, &curve_length);
    eng_curve_point_length(engine, point, &point_length);
    float step = (float)((sqrt((double)distance_squared(&near, &from)) + point_length) / curve_length);
    *out_position = near;
    *out_step = step;
    return NMO_OK;
}

static void hierarchy_local_box(nmo_engine_t *engine, int32_t index, eng_vector_t box[2])
{
    eng_matrix_t saved = eng_entity_at(engine, index)->world;
    const eng_vector_t dir = {0, 0, 1}, up = {0, 1, 0}, right = {1, 0, 0};
    eng_entity_set_orientation(engine, index, &dir, &up, &right, -1, false);
    eng_vector_t min, max;
    box[0] = box[1] = (eng_vector_t){0, 0, 0};
    if (eng_entity_hierarchical_box(engine, index, &min, &max)) {
        eng_entity_inverse_transform(engine, index, &box[0], &max, -1);
        eng_entity_inverse_transform(engine, index, &box[1], &min, -1);
    }
    eng_entity_set_world_matrix(engine, index, &saved, false);
}

/* CK3dEntity::GetBoundingBox(TRUE), or the hierarchy's local box, as {Max, Min} */
static void entity_local_box(nmo_engine_t *engine, int32_t index, bool hierarchy, eng_vector_t box[2])
{
    if (hierarchy) {
        hierarchy_local_box(engine, index, box);
    } else {
        eng_entity_local_box(engine, index, &box[1], &box[0]);
    }
}


void nmo_engine_entity_threshold_sphere(nmo_engine_t *engine, nmo_object_id_t id, bool hierarchy,
    float threshold, nmo_vector_t *center, float *radius_word)
{
    int32_t entity = eng_entity_index(engine, id);
    if (entity < 0) {
        *center = (nmo_vector_t){0};
        *radius_word = 0;
        return;
    }
    eng_vector_t box[2], world[2];
    entity_local_box(engine, entity, hierarchy, box);
    eng_entity_transform(engine, entity, &world[0], &box[0], -1);
    eng_entity_transform(engine, entity, &world[1], &box[1], -1);
    *radius_word = distance_squared(&world[0], &world[1]) * threshold;
    *center = (eng_vector_t){(world[0].x + world[1].x) * threshold, (world[1].y + world[0].y) * threshold,
                             (world[1].z + world[0].z) * threshold};
}

/* The DLL's segment test against a box ({Max, Min}): separating axes */
static bool segment_box(const eng_vector_t *origin, const eng_vector_t *dir, const eng_vector_t box[2])
{
    float sx = box[1].x + box[0].x, sy = box[1].y + box[0].y, sz = box[1].z + box[0].z;
    float cx = sx == 0.0f ? 0.0f : sx * 0.5f, cy = sy == 0.0f ? 0.0f : sy * 0.5f;
    float cz = sz == 0.0f ? 0.0f : sz * 0.5f;
    float hx = box[0].x - cx, hy = box[0].y - cy, hz = box[0].z - cz;
    float wx = dir->x * 0.5f, wy = dir->y * 0.5f, wz = dir->z * 0.5f;
    float mx = wx + (origin->x - cx), my = (origin->y - cy) + wy, mz = origin->z - cz + wz;
    if (fabsf(wx) + hx < fabsf(mx) || fabsf(wy) + hy < fabsf(my) || fabsf(wz) + hz < fabsf(mz)) {
        return false;
    }
    float ay = fabsf(dir->y), az = fabsf(dir->z), ax = fabsf(dir->x);
    return !(ay * hz + az * hy < fabsf(dir->z * my - mz * dir->y)) &&
           ax * hz + az * hx >= fabsf(mz * dir->x - dir->z * mx) &&
           ax * hy + ay * hx >= fabsf(dir->y * mx - my * dir->x);
}


bool nmo_engine_curve_group_intersects(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t group,
    bool hierarchy, float *out_min_distance)
{
    int32_t target = eng_entity_index(engine, id);
    if (target < 0) return false;
    eng_vector_t box[2];
    entity_local_box(engine, target, hierarchy, box);
    eng_vector_t t = eng_entity_position(engine, target, -1);
    float min_distance = 1.0e12f;
    bool hit = false;
    int32_t count = nmo_engine_group_count(engine, group);
    for (int32_t g = 0; g < count && !hit; g++) {
        const eng_curve_points_t *view = eng_curve_points(engine, nmo_engine_group_object(engine, group, g));
        if (view == NULL || view->count < 2) {
            continue;
        }
        size_t n = view->count;
        nmo_object_id_t *ids =
            (nmo_object_id_t *)eng_storage_alloc(engine->host_allocator, n * sizeof(*ids));
        if (ids == NULL) {
            break;
        }
        memcpy(ids, view->ids, n * sizeof(*ids));
        for (size_t j = 0; j + 1 < n && !hit; j++) {
            int32_t pi = eng_entity_index(engine, ids[j]), qi = eng_entity_index(engine, ids[j + 1]);
            if (pi < 0 || qi < 0) {
                continue;
            }
            eng_vector_t p = eng_entity_position(engine, pi, target), q = eng_entity_position(engine, qi, target);
            if (out_min_distance != NULL) {
                eng_vector_t pw = eng_entity_position(engine, pi, -1), qw = eng_entity_position(engine, qi, -1);
                double d = sqrt((double)distance_squared(&t, &qw)) + sqrt((double)distance_squared(&t, &pw)) -
                           sqrt((double)distance_squared(&qw, &pw));
                if (d < min_distance) {
                    min_distance = (float)d;
                }
            }
            eng_vector_t dir = {q.x - p.x, q.y - p.y, q.z - p.z};
            hit = segment_box(&p, &dir, box);
        }
        eng_storage_free(engine->host_allocator, ids);
    }
    if (out_min_distance != NULL) *out_min_distance = min_distance;
    return hit;
}

static eng_vector_t proximity_point(nmo_engine_t *engine, int32_t entity, nmo_object_id_t id, bool barycenter)
{
    eng_vector_t point;
    if (!barycenter) {
        return eng_entity_position(engine, entity, -1);
    }
    if (nmo_world_class(engine->world, id) == NMO_CID_CHARACTER) {
        eng_vector_t min = {0, 0, 0}, max = {0, 0, 0};
        eng_entity_world_box(engine, entity, &min, &max);
        return (eng_vector_t){(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f, (min.z + max.z) * 0.5f};
    }
    eng_entity_bary_center(engine, entity, &point);
    return point;
}

bool nmo_engine_entity_distance(nmo_engine_t *engine, nmo_object_id_t first,
    nmo_object_id_t second, bool barycenter, float *distance)
{
    if (engine == NULL || distance == NULL) return false;
    int32_t first_entity = eng_entity_index(engine, first);
    int32_t second_entity = eng_entity_index(engine, second);
    if (first_entity < 0 || second_entity < 0) return false;

    eng_vector_t a = proximity_point(engine, first_entity, first, barycenter);
    eng_vector_t b = proximity_point(engine, second_entity, second, barycenter);
    eng_vector_t delta = {a.x - b.x, a.y - b.y, a.z - b.z};
    *distance = nmo_vector_magnitude(&delta);
    return true;
}
