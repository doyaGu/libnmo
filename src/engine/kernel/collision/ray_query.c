/** @file ray_query.c Ordered ray and line-segment queries against scene geometry. */

#include "collision_internal.h"
#include "engine/nmo_engine_collision.h"
#include "engine/nmo_engine_render.h"
#include "object/nmo_class_ids.h"

#include <math.h>

void nmo_engine_transform_ray(nmo_engine_t *engine, nmo_object_id_t reference,
    nmo_vector_t *point, nmo_vector_t *direction)
{
    int32_t index = engine != NULL ? eng_entity_index(engine, reference) : -1;
    if (index < 0) return;
    if (point != NULL) eng_entity_transform(engine, index, point, point, -1);
    if (direction != NULL) eng_entity_transform_vector(engine, index, direction, direction, -1, false);
}

typedef struct ray_best {
    eng_vector_t origin, dir, end;
    float depth;
    nmo_object_id_t object;
    eng_ray_hit_t hit;
    float distance2;
} ray_best_t;

static void ray_test(nmo_engine_t *engine, nmo_object_id_t id, ray_best_t *ray)
{
    uint32_t class_id = (uint32_t)nmo_engine_object_class(engine, id);
    int32_t index = eng_entity_index(engine, id);
    if (index < 0 || !nmo_type_registry_is_class_derived_from(engine->types, class_id, NMO_CID_3DENTITY) ||
        !eng_in_scene(engine, id) ||
        nmo_type_registry_is_class_derived_from(engine->types, class_id, NMO_CID_CHARACTER) ||
        nmo_type_registry_is_class_derived_from(engine->types, class_id, NMO_CID_SPRITE3D)) {
        return;
    }
    float radius = eng_entity_radius(engine, index);
    eng_vector_t center;
    eng_entity_bary_center(engine, index, &center);
    float dx = center.x - ray->origin.x, dy = center.y - ray->origin.y, dz = center.z - ray->origin.z;
    float distance2 = dz * dz + dy * dy + dx * dx;
    float reach = radius + ray->depth;
    if (!(distance2 < reach * reach)) {
        return;
    }
    double along = (double)dz * ray->dir.z + (double)dy * ray->dir.y + (double)dx * ray->dir.x;
    if (!(radius + along > 0.0) || !(distance2 - along * along < (double)radius * radius)) {
        return; /* behind the origin, or beside the ray */
    }
    eng_vector_t min, max;
    if (!eng_entity_world_box(engine, index, &min, &max) || !eng_ray_box(&ray->origin, &ray->dir, &min, &max)) {
        return;
    }
    eng_ray_hit_t hit;
    if (eng_entity_ray_intersection(engine, index, &ray->origin, &ray->end, &hit) == 0) {
        return;
    }
    eng_vector_t world;
    eng_entity_transform(engine, index, &world, &hit.point, -1);
    float wx = world.x - ray->origin.x, wy = world.y - ray->origin.y, wz = world.z - ray->origin.z;
    float d2 = wz * wz + wy * wy + wx * wx;
    if (d2 < ray->distance2) {
        ray->distance2 = d2;
        ray->object = id;
        ray->hit = hit;
    }
}

bool nmo_engine_mesh_raycast(nmo_engine_t *engine, nmo_vector_t origin, nmo_vector_t direction,
    float depth, nmo_object_id_t filter, nmo_object_id_t owner, nmo_engine_ray_point_t *out)
{
    if (engine == NULL || out == NULL) return false;
    ray_best_t ray = {
        .origin = origin, .dir = direction, .depth = depth, .distance2 = depth * depth,
        .end = {origin.x + direction.x, origin.y + direction.y, origin.z + direction.z},
    };
    if (filter != 0) {
        int32_t count = nmo_engine_group_count(engine, filter);
        for (int32_t i = 0; i < count; i++) {
            nmo_object_id_t id = nmo_engine_group_object(engine, filter, i);
            if (id != owner) {
                ray_test(engine, id, &ray);
            }
        }
    } else {
        /* The context's 3D objects, then characters, then 3D sprites */
        static const uint32_t classes[3] = {NMO_CID_3DOBJECT, NMO_CID_CHARACTER, NMO_CID_SPRITE3D};
        for (int c = 0; c < 3; c++) {
            for (size_t i = 0; i < engine->entities.count; i++) {
                nmo_object_id_t id = engine->entities.data[i].id;
                if (!engine->entities.data[i].destroyed && id != owner &&
                    (uint32_t)nmo_engine_object_class(engine, id) == classes[c]) {
                    ray_test(engine, id, &ray);
                }
            }
        }
    }
    if (ray.object == 0 || !((double)depth * depth > ray.distance2)) return false;
    /* The face's vertex nearest the hit (the later one on a tie) */
    float distances[3];
    for (int k = 0; k < 3; k++) {
        float x = ray.hit.corners[k].x - ray.hit.point.x, y = ray.hit.corners[k].y - ray.hit.point.y,
              z = ray.hit.corners[k].z - ray.hit.point.z;
        distances[k] = (float)sqrt((double)(z * z + y * y + x * x));
    }
    int32_t nearest;
    if (distances[0] >= distances[1]) {
        nearest = distances[1] >= distances[2] ? ray.hit.vertices[2] : ray.hit.vertices[1];
    } else {
        nearest = distances[0] < distances[2] ? ray.hit.vertices[0] : ray.hit.vertices[2];
    }
    *out = (nmo_engine_ray_point_t){.object = ray.object, .face = ray.hit.face, .vertex = nearest,
        .point = ray.hit.point, .normal = ray.hit.normal, .distance = (float)sqrt((double)ray.distance2)};
    return true;
}

/* All the objects of a group are 3D entities (CKGroup::GetCommonClassID derives from it) */
static bool group_of_entities(nmo_engine_t *engine, nmo_object_id_t group)
{
    int32_t count = nmo_engine_group_count(engine, group);
    if (count <= 0) {
        return false; /* an empty group's class is CKCID_BEOBJECT */
    }
    for (int32_t i = 0; i < count; i++) {
        nmo_object_id_t object = nmo_engine_group_object(engine, group, i);
        if (object != 0 && !eng_is_child_class(engine, eng_object_class(engine, object), NMO_CID_3DENTITY)) {
            return false;
        }
    }
    return true;
}

/*
 * VxIntersect::RayBox with the entry point and normal: 1 for a hit ahead,
 * -1 when the ray starts in the box (or has no direction in it), 0 for none.
 */
static int ray_box(const eng_vector_t *origin, const eng_vector_t *dir, const eng_vector_t *min,
                   const eng_vector_t *max, eng_vector_t *point, eng_vector_t *normal)
{
    const float epsilon = 1.192092896e-07f;
    const float o[3] = {origin->x, origin->y, origin->z}, d[3] = {dir->x, dir->y, dir->z};
    const float lo[3] = {min->x, min->y, min->z}, hi[3] = {max->x, max->y, max->z};
    double near_t = -1.7976931348623157e308, far_t = 1.7976931348623157e308;
    int near_axis = 0;
    bool active = false;
    for (int i = 0; i < 3; i++) {
        if (fabsf(d[i]) < epsilon) {
            if (!(o[i] >= lo[i] && o[i] <= hi[i])) {
                return 0;
            }
            continue;
        }
        active = true;
        double t1 = ((double)lo[i] - o[i]) / (double)d[i], t2 = ((double)hi[i] - o[i]) / (double)d[i];
        if (t1 > t2) {
            double t = t1;
            t1 = t2;
            t2 = t;
        }
        if (t1 > near_t) {
            near_t = t1;
            near_axis = i;
        }
        if (t2 < far_t) {
            far_t = t2;
        }
        if (near_t > far_t || far_t < epsilon) {
            return 0;
        }
    }
    float p[3] = {o[0], o[1], o[2]}, n[3] = {1.0f, 0.0f, 0.0f};
    if (!active) {
        *point = (eng_vector_t){p[0], p[1], p[2]};
        *normal = (eng_vector_t){n[0], n[1], n[2]};
        return -1;
    }
    for (int i = 0; i < 3; i++) {
        p[i] = (float)((double)o[i] + (double)d[i] * near_t);
    }
    p[near_axis] = d[near_axis] > 0.0f ? lo[near_axis] : hi[near_axis];
    n[0] = 0.0f;
    n[near_axis] = d[near_axis] > 0.0f ? -1.0f : 1.0f;
    *point = (eng_vector_t){p[0], p[1], p[2]};
    *normal = (eng_vector_t){n[0], n[1], n[2]};
    return near_t <= epsilon ? -1 : 1;
}

nmo_status_t nmo_engine_box_raycast(nmo_engine_t *engine, nmo_vector_t origin, nmo_vector_t direction,
    float depth, nmo_object_id_t group, nmo_object_id_t owner, nmo_engine_ray_point_t *out)
{
    if (engine == NULL || out == NULL || group == 0 || !group_of_entities(engine, group)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out = (nmo_engine_ray_point_t){0};
    float nearest = 100000.0f;
    int32_t found = -1;
    eng_vector_t found_point = {0, 0, 0}, found_normal = {0, 0, 0};
    for (int32_t i = 0; i < nmo_engine_group_count(engine, group); i++) {
        nmo_object_id_t id = nmo_engine_group_object(engine, group, i);
        int32_t entity = id != 0 && id != owner ? eng_entity_index(engine, id) : -1;
        eng_vector_t min, max;
        if (entity < 0 || !eng_in_scene(engine, id) || !eng_entity_local_box(engine, entity, &min, &max)) {
            continue;
        }
        eng_matrix_t inverse;
        eng_matrix_inverse(&inverse, &engine->entities.data[entity].world);
        eng_vector_t local_origin, local_direction, point, normal;
        eng_vector_transform(&local_origin, &inverse, &origin);
        eng_vector_rotate(&local_direction, &inverse, &direction);
        int hit = ray_box(&local_origin, &local_direction, &min, &max, &point, &normal);
        if (hit == 0) {
            continue;
        }
        if (hit < 0) {
            *out = (nmo_engine_ray_point_t){.object = id, .inside = true};
            return NMO_OK;
        }
        eng_vector_t world;
        eng_vector_transform(&world, &engine->entities.data[entity].world, &point);
        eng_vector_t delta = {world.x - origin.x, world.y - origin.y, world.z - origin.z};
        float d = delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
        if (d < nearest) {
            nearest = d;
            found = entity;
            found_point = world;
            found_normal = normal;
        }
    }
    if (found >= 0 && nearest < depth * depth) {
        *out = (nmo_engine_ray_point_t){
            .object = engine->entities.data[found].id,
            .point = found_point, .normal = found_normal, .distance = sqrtf(nearest),
        };
    }
    return NMO_OK;
}

/* ObjectBetween.cpp's RayBoxIntersection: the segment p0-p1 meets the box */
static bool segment_box(const eng_vector_t *min, const eng_vector_t *max, const eng_vector_t *p0,
                        const eng_vector_t *p1)
{
    const float o[3] = {p0->x, p0->y, p0->z};
    const float dir[3] = {p1->x - p0->x, p1->y - p0->y, p1->z - p0->z};
    const float lo[3] = {min->x, min->y, min->z}, hi[3] = {max->x, max->y, max->z};
    int quadrant[3];
    float candidate[3] = {0, 0, 0}, max_t[3];
    bool inside = true;
    for (int i = 0; i < 3; i++) {
        if (o[i] < lo[i]) {
            quadrant[i] = 1;
            candidate[i] = lo[i];
            inside = false;
        } else if (o[i] > hi[i]) {
            quadrant[i] = 0;
            candidate[i] = hi[i];
            inside = false;
        } else {
            quadrant[i] = 2;
        }
    }
    if (inside) {
        return true;
    }
    for (int i = 0; i < 3; i++) {
        max_t[i] = quadrant[i] != 2 && dir[i] != 0.0f ? (candidate[i] - o[i]) / dir[i] : -1.0f;
    }
    int plane = 0;
    for (int i = 1; i < 3; i++) {
        if (max_t[plane] < max_t[i]) {
            plane = i;
        }
    }
    if (max_t[plane] < 0.0f || max_t[plane] > 1.0f) {
        return false;
    }
    for (int i = 0; i < 3; i++) {
        if (plane != i) {
            float r = o[i] + max_t[plane] * dir[i];
            if (r < lo[i] || r > hi[i]) {
                return false;
            }
        }
    }
    return true;
}

/* ObjectBetween.cpp's RayFaceIntersection: the segment ori-dest crosses the triangle */
static bool segment_face(const eng_vector_t *ori, const eng_vector_t *dest, const eng_vector_t *v1,
                         const eng_vector_t *v2, const eng_vector_t *v3)
{
    eng_vector_t e1 = {v2->x - v1->x, v2->y - v1->y, v2->z - v1->z};
    eng_vector_t e2 = {v3->x - v1->x, v3->y - v1->y, v3->z - v1->z};
    eng_vector_t normal = eng_vector_cross(&e1, &e2);
    eng_vector_t v = {dest->x - ori->x, dest->y - ori->y, dest->z - ori->z};
    eng_vector_t ap = {ori->x - v1->x, ori->y - v1->y, ori->z - v1->z};
    float denom = v.x * normal.x + v.y * normal.y + v.z * normal.z;
    if (denom == 0.0f) {
        return false;
    }
    float t = -(normal.x * ap.x + normal.y * ap.y + normal.z * ap.z) / denom;
    if (t <= 0.0f || t > 1.0f) {
        return false;
    }
    const float res[3] = {ori->x + t * v.x, ori->y + t * v.y, ori->z + t * v.z};
    const float a[3] = {v1->x, v1->y, v1->z}, c1[3] = {v2->x, v2->y, v2->z}, c2[3] = {v3->x, v3->y, v3->z};
    float cmax = fabsf(normal.x);
    int i1 = 1, i2 = 2;
    if (cmax < fabsf(normal.y)) {
        i1 = 0;
        i2 = 2;
        cmax = fabsf(normal.y);
    }
    if (cmax < fabsf(normal.z)) {
        i1 = 0;
        i2 = 1;
    }
    float u0 = res[i1] - a[i1], w0 = res[i2] - a[i2];
    float u1 = c1[i1] - a[i1], w1 = c1[i2] - a[i2];
    float u2 = c2[i1] - a[i1], w2 = c2[i2] - a[i2];
    float alpha, beta;
    if (u1 == 0.0f) {
        beta = u0 / u2;
        if (beta >= 0.0f && beta <= 1.0f) {
            alpha = (w0 - beta * w2) / w1;
            return alpha >= 0.0f && alpha + beta <= 1.0f;
        }
        return false;
    }
    beta = (w0 * u1 - u0 * w1) / (w2 * u1 - u2 * w1);
    if (beta >= 0.0f && beta <= 1.0f) {
        alpha = (u0 - beta * u2) / u1;
        return alpha >= 0.0f && alpha + beta <= 1.0f;
    }
    return false;
}

/* An obstacle between the points: its world box, then (at precision 2) a face of its mesh */
static bool object_between(nmo_engine_t *engine, int32_t entity, int32_t precision,
                           const eng_vector_t *from, const eng_vector_t *to)
{
    eng_vector_t min, max;
    if (!eng_entity_world_box(engine, entity, &min, &max) || !segment_box(&min, &max, from, to)) {
        return false;
    }
    if (precision != 2) {
        return true;
    }
    eng_vector_t local_from, local_to;
    eng_entity_inverse_transform(engine, entity, &local_from, from, -1);
    eng_entity_inverse_transform(engine, entity, &local_to, to, -1);
    nmo_object_id_t mesh_id = nmo_engine_entity_mesh_id(engine, engine->entities.data[entity].id);
    nmo_engine_mesh_t mesh;
    if (mesh_id == 0 || !nmo_engine_mesh(engine, mesh_id, &mesh)) {
        return false; /* no mesh: the next obstacle */
    }
    for (int32_t f = 0; f < mesh.face_count; f++) {
        eng_vector_t v[3];
        for (int k = 0; k < 3; k++) {
            const nmo_vector_t *p = &mesh.vertices[mesh.indices[3 * f + k]].position;
            v[k] = (eng_vector_t){p->x, p->y, p->z};
        }
        if (segment_face(&local_from, &local_to, &v[0], &v[1], &v[2])) {
            return true;
        }
    }
    return false;
}

nmo_object_id_t nmo_engine_object_between(nmo_engine_t *engine, nmo_object_id_t first,
    nmo_object_id_t second, int32_t precision, bool only_obstacles)
{
    if (engine == NULL) return 0;
    int32_t e1 = eng_entity_index(engine, first), e2 = eng_entity_index(engine, second);
    eng_vector_t from = e1 >= 0 ? eng_entity_position(engine, e1, -1) : (eng_vector_t){0, 0, 0};
    eng_vector_t to = e2 >= 0 ? eng_entity_position(engine, e2, -1) : (eng_vector_t){0, 0, 0};
    if (only_obstacles) {
        int32_t attribute = eng_collision_fixed_attribute(engine);
        for (size_t a = 0; attribute >= 0 && a < engine->attributes.values.count; a++) {
            const eng_attribute_t *holder = &engine->attributes.values.data[a];
            if (holder->type != attribute || !eng_in_scene(engine, holder->object) ||
                holder->object == first || holder->object == second) {
                continue;
            }
            int32_t entity = eng_entity_index(engine, holder->object);
            if (entity >= 0 && object_between(engine, entity, precision, &from, &to)) {
                return holder->object;
            }
        }
    } else {
        for (size_t e = 0; e < engine->entities.count; e++) {
            const eng_entity_t *entity = &engine->entities.data[e];
            if (entity->destroyed || entity->id == first || entity->id == second ||
                !eng_is_child_class(engine, eng_object_class(engine, entity->id), NMO_CID_3DOBJECT)) {
                continue;
            }
            if (object_between(engine, (int32_t)e, precision, &from, &to)) {
                return entity->id;
            }
        }
    }
    return 0;
}
