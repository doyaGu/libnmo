/** @file motion.c Object sliding, steering and homing. */

#include "collision_internal.h"

#include <math.h>
#include <stdlib.h>

/*
 * CollBallFace::DetectCollisionWithBallAndFace: the ball (in the
 * face's space) within its radius above the face; the contact on the face,
 * an edge or a corner. Each corner has its own eligibility flag.
 */
static bool ball_face(const entity_faces_t *f, int32_t face, eng_vector_t ball, float radius,
                      eng_vector_t *contact)
{
    eng_vector_t norm = eng_collision_face_normal(f, face),
                 posa = eng_collision_face_vertex(f, f->indices[face * 3]);
    eng_vector_t pos_posa = vsub(ball, posa);
    float y = norm.x * pos_posa.x + norm.y * pos_posa.y + norm.z * pos_posa.z;
    if (y >= radius || y <= 0.0f) {
        return false;
    }
    eng_vector_t posb = eng_collision_face_vertex(f, f->indices[face * 3 + 1]),
                 posc = eng_collision_face_vertex(f, f->indices[face * 3 + 2]);
    eng_vector_t n_ab = vsub(posb, posa);
    float mab = eng_vector_magnitude_rounded_square(&n_ab);
    const float inv_ab = 1.0f / mab;
    n_ab = v3(n_ab.x * inv_ab, n_ab.y * inv_ab, n_ab.z * inv_ab);
    eng_vector_t e_ab = eng_vector_cross(&n_ab, &norm);
    float ab = pos_posa.x * e_ab.x + pos_posa.y * e_ab.y + pos_posa.z * e_ab.z;
    if (ab >= radius) {
        return false;
    }
    eng_vector_t n_ac = vsub(posc, posa);
    float mac = eng_vector_magnitude_rounded_square(&n_ac);
    const float inv_ac = 1.0f / mac;
    n_ac = v3(n_ac.x * inv_ac, n_ac.y * inv_ac, n_ac.z * inv_ac);
    eng_vector_t e_ac = eng_vector_cross(&norm, &n_ac);
    float ac = pos_posa.x * e_ac.x + pos_posa.y * e_ac.y + pos_posa.z * e_ac.z;
    if (ac >= radius) {
        return false;
    }
    eng_vector_t n_bc = vsub(posc, posb);
    float mbc = eng_vector_magnitude_rounded_square(&n_bc);
    const float inv_bc = 1.0f / mbc;
    n_bc = v3(n_bc.x * inv_bc, n_bc.y * inv_bc, n_bc.z * inv_bc);
    eng_vector_t e_bc = eng_vector_cross(&n_bc, &norm), pos_posb = vsub(ball, posb);
    float bc = pos_posb.x * e_bc.x + pos_posb.y * e_bc.y + pos_posb.z * e_bc.z;
    if (bc >= radius) {
        return false;
    }
    float radius2 = radius * radius, s;
    if (ab <= 0.0f && bc <= 0.0f && ac <= 0.0f) { /* over the face */
        s = pos_posa.x * n_ab.x + pos_posa.y * n_ab.y + pos_posa.z * n_ab.z;
        *contact = v3(posa.x + n_ab.x * s + ab * e_ab.x, posa.y + n_ab.y * s + ab * e_ab.y,
                      posa.z + n_ab.z * s + ab * e_ab.z);
        return true;
    }
    uint32_t corners = 0x111;
    if (bc > 0.0f) {
        s = pos_posb.x * n_bc.x + pos_posb.y * n_bc.y + pos_posb.z * n_bc.z;
        if (s < mbc) {
            if (s > 0.0f) {
                if (bc * bc + y * y >= radius2) {
                    return false;
                }
                *contact = v3(posb.x + s * n_bc.x, posb.y + s * n_bc.y, posb.z + s * n_bc.z);
                return true;
            }
            corners &= 0x110;
        }
    }
    if (ab > 0.0f) {
        s = pos_posa.x * n_ab.x + pos_posa.y * n_ab.y + pos_posa.z * n_ab.z;
        if (s < mab) {
            if (s > 0.0f) {
                if (ab * ab + y * y >= radius2) {
                    return false;
                }
                *contact = v3(posa.x + s * n_ab.x, posa.y + s * n_ab.y, posa.z + s * n_ab.z);
                return true;
            }
            corners &= 0x101;
        }
    }
    if (ac > 0.0f) {
        s = pos_posa.x * n_ac.x + pos_posa.y * n_ac.y + pos_posa.z * n_ac.z;
        if (s > 0.0f) {
            if (s < mac) {
                if (ac * ac + y * y >= radius2) {
                    return false;
                }
                *contact = v3(posa.x + s * n_ac.x, posa.y + s * n_ac.y, posa.z + s * n_ac.z);
                return true;
            }
            corners &= 0x011;
        }
    }
    if ((corners & 0x100) && eng_vector_magnitude_rounded_square(&pos_posa) < radius) {
        *contact = posa;
        return true;
    }
    if ((corners & 0x010) && eng_vector_magnitude_rounded_square(&pos_posb) < radius) {
        *contact = posb;
        return true;
    }
    eng_vector_t pos_posc = vsub(ball, posc);
    if ((corners & 0x001) && eng_vector_magnitude_rounded_square(&pos_posc) < radius) {
        *contact = posc;
        return true;
    }
    return false;
}

/*
 * ThreadObjectOBS: the ball (the target) pushed off each face of the object
 * it is within its radius of, in the object's space (the radius not scaled);
 * the faces of a mesh over 64 vertices culled when wholly on a side of the
 * ball's box (along its longest axis only when it has many vertices a face).
 */
static void slide_on_object(nmo_engine_t *engine, nmo_object_id_t object, int32_t ball, eng_vector_t ball_pos,
                            float radius, int32_t *steps, nmo_object_id_t touched_group, bool *touched)
{
    int32_t index = eng_entity_index(engine, object);
    if (index < 0 || index == ball) {
        return;
    }
    eng_vector_t min, max;
    eng_collision_bounding_box(engine, index, &min, &max);
    if (!(min.x - radius <= ball_pos.x && max.x + radius >= ball_pos.x && min.y - radius <= ball_pos.y &&
          max.y + radius >= ball_pos.y && min.z - radius <= ball_pos.z && max.z + radius >= ball_pos.z)) {
        return;
    }
    entity_faces_t f;
    if (!eng_collision_entity_faces(engine, object, &f) || f.vertices == f.sprite) {
        return;
    }
    eng_vector_t local = eng_entity_position(engine, ball, index), contact;
    bool hit = false;
    uint32_t *flags = NULL;
    if (f.vertex_count > 64) {
        flags = (uint32_t *)eng_storage_calloc(engine->host_allocator, (size_t)f.vertex_count, sizeof(uint32_t));
        eng_vector_t bmin = v3(local.x - radius, local.y - radius, local.z - radius);
        eng_vector_t bmax = v3(local.x + radius, local.y + radius, local.z + radius);
        uint32_t mask = V_ALL;
        if (f.vertex_count > f.face_count * 2) {
            eng_vector_t lmin, lmax;
            eng_entity_local_box(engine, index, &lmin, &lmax);
            eng_vector_t d = vsub(lmax, lmin);
            int axis = 0;
            float most = d.x;
            if (most < d.y) {
                most = d.y;
                axis = 1;
            }
            if (most < d.z) {
                axis = 2;
            }
            mask = axis == 0 ? (V_LEFT | V_RIGHT) : axis == 1 ? (V_TOP | V_BOTTOM) : (V_FRONT | V_BACK);
        }
        for (int32_t v = 0; flags != NULL && v < f.vertex_count; v++) {
            flags[v] = eng_collision_box_flags(eng_collision_face_vertex(&f, v), bmin, bmax) & mask;
        }
    }
    for (int32_t face = 0; face < f.face_count; face++) {
        const uint16_t *k = &f.indices[face * 3];
        if (flags != NULL && (flags[k[0]] & flags[k[1]] & flags[k[2]])) {
            continue;
        }
        if (ball_face(&f, face, local, radius, &contact)) {
            eng_vector_t dif = vsub(local, contact);
            float scale = radius / nmo_vector_magnitude(&dif) - 1.0f;
            dif = v3(dif.x * scale, dif.y * scale, dif.z * scale);
            eng_entity_translate(engine, ball, &dif, index, false);
            local = v3(local.x + dif.x, local.y + dif.y, local.z + dif.z);
            *steps = 0;
            hit = true;
        }
    }
    eng_storage_free(engine->host_allocator, flags);
    if (hit) {
        if (touched_group != 0) {
            if (!*touched) {
                eng_group_clear(engine, touched_group);
            }
            eng_group_add(engine, touched_group, object);
        }
        *touched = true;
    }
}

static bool in_group(const nmo_engine_t *engine, nmo_object_id_t group, nmo_object_id_t object)
{
    int32_t count = nmo_engine_group_count(engine, group);
    for (int32_t i = 0; i < count; i++) {
        if (nmo_engine_group_object(engine, group, i) == object) {
            return true;
        }
    }
    return false;
}

/* ParseHierarchyChildOBS: the children (last first) of an entity whose hierarchy box is near the ball,
   those in the group slid on */
static void slide_on_children(nmo_engine_t *engine, int32_t entity, int32_t ball, eng_vector_t ball_pos,
                              float radius, int32_t *steps, nmo_object_id_t touched_group, bool *touched,
                              nmo_object_id_t group)
{
    eng_vector_t min, max;
    if (!eng_entity_hierarchical_box(engine, entity, &min, &max)) {
        min = max = eng_entity_position(engine, entity, -1);
    }
    if (!(min.x - radius <= ball_pos.x && max.x + radius >= ball_pos.x && min.y - radius <= ball_pos.y &&
          max.y + radius >= ball_pos.y && min.z - radius <= ball_pos.z && max.z + radius >= ball_pos.z)) {
        return;
    }
    for (int32_t child = eng_entity_at(engine, entity)->last_child; child >= 0;
         child = eng_entity_at(engine, child)->prev_sibling) {
        nmo_object_id_t id = eng_entity_at(engine, child)->id;
        if (in_group(engine, group, id)) {
            slide_on_object(engine, id, ball, ball_pos, radius, steps, touched_group, touched);
        }
        if (eng_entity_at(engine, child)->first_child >= 0) {
            slide_on_children(engine, child, ball, ball_pos, radius, steps, touched_group, touched, group);
        }
    }
}

bool nmo_engine_collision_slide(nmo_engine_t *engine, nmo_object_id_t id,
                                const nmo_engine_object_slide_t *settings, nmo_vector_t *reaction)
{
    if (reaction != NULL) {
        *reaction = (nmo_vector_t){0};
    }
    int32_t ball = engine != NULL ? eng_entity_index(engine, id) : -1;
    if (ball < 0 || settings == NULL || settings->obstacles == 0 || reaction == NULL) {
        return false;
    }
    nmo_vector_t init = settings->initial;
    float radius = settings->radius;
    nmo_object_id_t group = settings->obstacles, touched_group = settings->contacts;
    bool places = settings->use_places;
    int32_t accuracy = settings->accuracy > 0 ? settings->accuracy : 0;
    int32_t steps = accuracy;
    eng_vector_t ball_pos = init, step = v3(0.0f, 0.0f, 0.0f);
    if (accuracy != 0) {
        eng_vector_t d = vsub(init, settings->previous);
        steps = (int32_t)(sqrt((double)(d.z * d.z + d.y * d.y + d.x * d.x)) / (radius - 0.1));
        if (steps > accuracy) {
            steps = accuracy;
        }
        float inv = (float)(1.0 / ((double)steps + 1.0));
        step = v3(inv * d.x, d.y * inv, d.z * inv);
        ball_pos = settings->previous;
    }
    bool touched = false;
    do {
        if (accuracy != 0) {
            ball_pos = v3(step.x + ball_pos.x, ball_pos.y + step.y, ball_pos.z + step.z);
            eng_entity_set_position(engine, ball, &ball_pos, -1, false);
        }
        if (places) {
            for (size_t i = 0; i < eng_entity_count(engine); i++) {
                if (!eng_entity_at(engine, i)->destroyed &&
                    nmo_world_class(engine->world, eng_entity_at(engine, i)->id) == NMO_CID_PLACE) {
                    slide_on_children(engine, (int32_t)i, ball, ball_pos, radius, &steps, touched_group,
                                      &touched, group);
                }
            }
        } else {
            int32_t count = nmo_engine_group_count(engine, group);
            for (int32_t i = 0; i < count; i++) {
                slide_on_object(engine, nmo_engine_group_object(engine, group, i), ball, ball_pos, radius,
                                &steps, touched_group, &touched);
            }
        }
    } while (steps-- != 0);
    *reaction = vsub(eng_entity_position(engine, ball, -1), ball_pos);
    return touched;
}
/* GetObstacleCount and GetObstacle: the fixed obstacles then the moving ones, in their attributes' order */
static size_t obstacles_listed(nmo_engine_t *engine, nmo_object_id_t **out)
{
    int32_t types[2] = {eng_collision_fixed_attribute(engine), eng_collision_moving_attribute(engine)};
    size_t total = eng_attributes_total_count(engine);
    *out = (nmo_object_id_t *)eng_storage_calloc(engine->host_allocator, total + 1u, sizeof(nmo_object_id_t));
    size_t count = 0;
    for (int t = 0; *out != NULL && t < 2; t++) {
        eng_attr_iter_t it = eng_attr_iter_init(engine);
        for (const eng_attribute_t *attribute; types[t] >= 0 && (attribute = eng_attr_iter_next(&it)) != NULL;) {
            if (attribute->type == types[t] && eng_entity_index(engine, attribute->object) >= 0) {
                (*out)[count++] = attribute->object;
            }
        }
    }
    return count;
}

/* The push away from the obstacles near a point, within Factor times their radius */
static eng_vector_t obstacle_push(nmo_engine_t *engine, nmo_object_id_t obstacle, eng_vector_t center,
                                  float factor, bool *near)
{
    int32_t index = eng_entity_index(engine, obstacle);
    eng_vector_t oc;
    eng_entity_bary_center(engine, index, &oc);
    float reach = eng_entity_radius(engine, index) * factor;
    eng_vector_t d = vsub(oc, center);
    float dist = (float)sqrt((double)(d.z * d.z + d.y * d.y + d.x * d.x));
    *near = dist < reach;
    if (!*near) {
        return v3(0.0f, 0.0f, 0.0f);
    }
    float amplitude = (1.0f - dist / reach) * 10.0f / dist;
    return normalized(
        v3((center.x - oc.x) * amplitude, (center.y - oc.y) * amplitude, (center.z - oc.z) * amplitude));
}

void nmo_engine_collision_avoid(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t reference,
                                nmo_vector_t *direction, float inertia, float factor, bool keep)
{
    int32_t entity = engine != NULL ? eng_entity_index(engine, id) : -1;
    if (entity < 0 || direction == NULL) {
        return;
    }
    int32_t ref = eng_entity_index(engine, reference);
    nmo_vector_t dir = *direction, local;
    if (keep) {
        eng_vector_t min, max;
        eng_collision_bounding_box(engine, entity, &min, &max);
        eng_vector_t pos = v3((max.x + min.x) * 0.5f, min.y, (max.z + min.z) * 0.5f);
        eng_floor_point_t fp;
        if (eng_floor_nearest(engine, &pos, &fp, 0) != CKFLOOR_NOFLOOR) {
            pos = eng_entity_position(engine, entity, -1);
            if (fp.up_floor != 0) {
                pos.y += fp.up_distance;
            } else if (fp.down_floor != 0) {
                pos.y += fp.down_distance;
            }
            eng_entity_set_position(engine, entity, &pos, -1, false);
        }
    }
    eng_vector_t center, deviation = v3(0.0f, 0.0f, 0.0f);
    eng_entity_bary_center(engine, entity, &center);
    nmo_object_id_t *obstacles = NULL;
    size_t count = obstacles_listed(engine, &obstacles);
    for (size_t i = 0; i < count; i++) {
        bool near;
        eng_vector_t push = obstacle_push(engine, obstacles[i], center, factor, &near);
        if (near) {
            deviation.x += push.x;
            if (!keep) {
                deviation.y += push.y;
            }
            deviation.z += push.z;
        }
    }
    eng_storage_free(engine->host_allocator, obstacles);
    eng_vector_normalize(&deviation);
    float rest = 1.0f - inertia;
    dir = v3(dir.x * inertia + deviation.x * rest, dir.y * inertia + deviation.y * rest,
             dir.z * inertia + deviation.z * rest);
    if (ref >= 0) {
        local = dir;
        eng_entity_transform_vector(engine, ref, &dir, &local, -1, true);
    }
    eng_vector_normalize(&dir);
    *direction = dir;
}

nmo_engine_homing_result_t nmo_engine_collision_home(nmo_engine_t *engine, nmo_object_id_t id,
                                                     nmo_object_id_t target_id, float speed, float inertia,
                                                     float factor, nmo_object_id_t *contact)
{
    if (engine == NULL || contact == NULL) {
        return NMO_ENGINE_HOMING_TRAVELING;
    }
    int32_t missile = eng_entity_index(engine, id), target = eng_entity_index(engine, target_id);
    if (missile < 0 || target < 0) {
        return NMO_ENGINE_HOMING_TRAVELING;
    }
    eng_vector_t dir, up, right;
    eng_entity_orientation(engine, missile, &dir, &up, &right, -1);
    eng_vector_t velocity = dir;
    eng_vector_normalize(&velocity);
    eng_vector_t center = eng_entity_position(engine, missile, -1),
                 goal = eng_entity_position(engine, target, -1);
    eng_vector_t deviation = vsub(goal, center);
    eng_vector_normalize(&deviation);
    nmo_object_id_t *obstacles = NULL;
    size_t count = obstacles_listed(engine, &obstacles);
    for (size_t i = 0; i < count; i++) {
        bool near;
        eng_vector_t push = obstacle_push(engine, obstacles[i], center, factor, &near);
        if (near) {
            deviation = v3(push.x + deviation.x, push.y + deviation.y, push.z + deviation.z);
            eng_vector_normalize(&deviation);
        }
    }
    float rest = 1.0f - inertia;
    deviation = v3(velocity.x * inertia + deviation.x * rest, velocity.y * inertia + deviation.y * rest,
                   velocity.z * inertia + deviation.z * rest);
    eng_vector_normalize(&deviation);
    up = eng_vector_cross(&deviation, &dir);
    eng_vector_normalize(&up);
    dir = deviation;
    eng_vector_normalize(&dir);
    right = eng_vector_cross(&up, &dir);
    eng_vector_t scale = eng_entity_scale(engine, missile, true);
    eng_entity_set_orientation(engine, missile, &dir, &up, &right, -1, false);
    eng_entity_set_scale(engine, missile, &scale, false, true);
    eng_vector_t next =
        v3(center.x + velocity.x * speed, center.y + velocity.y * speed, center.z + velocity.z * speed);
    eng_entity_set_position(engine, missile, &next, -1, false);
    eng_vector_t to_goal = vsub(next, goal);
    if (nmo_vector_magnitude(&to_goal) < eng_entity_radius(engine, target)) {
        *contact = target_id;
        eng_storage_free(engine->host_allocator, obstacles);
        return NMO_ENGINE_HOMING_REACHED_TARGET;
    }
    for (size_t i = 0; i < count; i++) {
        int32_t index = eng_entity_index(engine, obstacles[i]);
        eng_vector_t oc;
        eng_entity_bary_center(engine, index, &oc);
        eng_vector_t d = vsub(next, oc);
        if (nmo_vector_magnitude(&d) < eng_entity_radius(engine, index)) {
            *contact = obstacles[i];
            eng_storage_free(engine->host_allocator, obstacles);
            return NMO_ENGINE_HOMING_REACHED_OBSTACLE;
        }
    }
    eng_storage_free(engine->host_allocator, obstacles);
    return NMO_ENGINE_HOMING_TRAVELING;
}
