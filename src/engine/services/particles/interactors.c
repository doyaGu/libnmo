/** @file interactors.c Ordered application of particle force and mutation fields. */

#include "particles_internal.h"

#include <math.h>

static void attribute_value(nmo_engine_t *engine, const eng_attribute_t *attribute, void *out, size_t size)
{
    memset(out, 0, size);
    const eng_param_t *value = eng_attribute_read_parameter(engine, attribute);
    if (value != NULL && eng_param_value(engine, value)->data != NULL) {
        memcpy(out, eng_param_value(engine, value)->data, eng_param_value(engine, value)->size < size ? eng_param_value(engine, value)->size : size);
    }
}

static bool inside_box(const float pos[3], const eng_vector_t *min, const eng_vector_t *max)
{
    return pos[0] >= min->x && pos[0] <= max->x && pos[1] >= min->y && pos[1] <= max->y && pos[2] >= min->z &&
           pos[2] <= max->z;
}

/* Gravity: down Y by the force times each particle's weight */
static void manage_gravity(nmo_engine_t *engine, eng_emitter_t *e, float dt)
{
    int32_t type = eng_particle_attribute(engine, "Particle Gravity");
    FOR_EACH_INTERACTOR(engine, type, attribute, at) {
        float g;
        attribute_value(engine, attribute, &g, sizeof(g));
        for (size_t i = 0; i < e->particles.count; i++) {
            eng_particle_t *p = &NMO_ARRAY_DATA(eng_particle_t, &e->particles)[i];
            p->dir[1] = g * p->weight * dt + p->dir[1];
        }
    }
}

/* Atmosphere: the motion slowed by the friction times each particle's surface */
static void manage_atmosphere(nmo_engine_t *engine, eng_emitter_t *e, float dt)
{
    int32_t type = eng_particle_attribute(engine, "Particle Atmosphere");
    FOR_EACH_INTERACTOR(engine, type, attribute, at) {
        float f;
        attribute_value(engine, attribute, &f, sizeof(f));
        for (size_t i = 0; i < e->particles.count; i++) {
            eng_particle_t *p = &NMO_ARRAY_DATA(eng_particle_t, &e->particles)[i];
            for (int c = 0; c < 3; c++) {
                p->dir[c] = p->dir[c] - f * p->dir[c] * dt * p->surface;
            }
        }
    }
}

/* Global Wind: along the object's Z by the force times each particle's surface */
static void manage_global_wind(nmo_engine_t *engine, eng_emitter_t *e, float dt)
{
    int32_t type = eng_particle_attribute(engine, "Particle Global Wind : Force");
    FOR_EACH_INTERACTOR(engine, type, attribute, at) {
        float force;
        attribute_value(engine, attribute, &force, sizeof(force));
        eng_vector_t dir;
        eng_entity_orientation(engine, at, &dir, NULL, NULL, -1);
        for (size_t i = 0; i < e->particles.count; i++) {
            eng_particle_t *p = &NMO_ARRAY_DATA(eng_particle_t, &e->particles)[i];
            float k = force * p->surface * dt;
            p->dir[0] += dir.x * k, p->dir[1] += dir.y * k, p->dir[2] += dir.z * k;
        }
    }
}

/* Local Wind: along the object's Z, in front of it within its radius, the force falling off with
   the distance by the decay */
static void manage_local_wind(nmo_engine_t *engine, eng_emitter_t *e, float dt)
{
    int32_t type = eng_particle_attribute(engine, "Particle Local Wind : Force/Decay");
    FOR_EACH_INTERACTOR(engine, type, attribute, at) {
        float wind[2];
        attribute_value(engine, attribute, wind, sizeof(wind));
        eng_vector_t dir;
        eng_entity_orientation(engine, at, &dir, NULL, NULL, -1);
        float radius = eng_entity_radius(engine, at);
        for (size_t i = 0; i < e->particles.count; i++) {
            eng_particle_t *p = &NMO_ARRAY_DATA(eng_particle_t, &e->particles)[i];
            eng_vector_t local, pos = {p->pos[0], p->pos[1], p->pos[2]};
            eng_entity_inverse_transform(engine, at, &local, &pos, -1);
            if (local.z > 0.0f && radius * radius > local.y * local.y + local.x * local.x) {
                float k = 1.0f / (local.z * wind[1] + 1.0f) * p->surface * wind[0] * dt;
                p->dir[0] += dir.x * k, p->dir[1] += dir.y * k, p->dir[2] += dir.z * k;
            }
        }
    }
}

/* Magnet: toward the object (or slowed inside its radius) */
static void manage_magnet(nmo_engine_t *engine, eng_emitter_t *e, float dt)
{
    int32_t type = eng_particle_attribute(engine, "Particle Magnet");
    FOR_EACH_INTERACTOR(engine, type, attribute, at) {
        float radius = eng_entity_radius(engine, at);
        float force;
        attribute_value(engine, attribute, &force, sizeof(force));
        eng_vector_t pos = eng_entity_position(engine, at, -1);
        for (size_t i = 0; i < e->particles.count; i++) {
            eng_particle_t *p = &NMO_ARRAY_DATA(eng_particle_t, &e->particles)[i];
            float w[3] = {pos.x - p->pos[0] + dt * p->dir[0], pos.y - p->pos[1] + dt * p->dir[1],
                          pos.z - p->pos[2] + dt * p->dir[2]};
            float distance = sqrtf(w[2] * w[2] + w[1] * w[1] + w[0] * w[0]);
            if (distance <= 0.0f) {
                continue;
            }
            if (distance <= radius) {
                float k = 1.0f / (distance + 1.0f);
                p->dir[0] *= k, p->dir[1] *= k, p->dir[2] *= k;
            } else {
                float inv = 1.0f / (distance * distance);
                for (int c = 0; c < 3; c++) {
                    p->dir[c] = inv * w[c] * force * dt * 0.001f + p->dir[c];
                }
            }
        }
    }
}

/* Vortex: each particle turned about the object by the angles, less with the distance */
static void manage_vortex(nmo_engine_t *engine, eng_emitter_t *e, float dt)
{
    (void)dt;
    int32_t type = eng_particle_attribute(engine, "Particle Vortex");
    FOR_EACH_INTERACTOR(engine, type, attribute, at) {
        float angles[3];
        attribute_value(engine, attribute, angles, sizeof(angles));
        for (size_t i = 0; i < e->particles.count; i++) {
            eng_particle_t *p = &NMO_ARRAY_DATA(eng_particle_t, &e->particles)[i];
            eng_vector_t local, pos = {p->pos[0], p->pos[1], p->pos[2]}, turned;
            eng_entity_inverse_transform(engine, at, &local, &pos, -1);
            float k = 1.0f / (local.z * local.z + local.y * local.y + local.x * local.x + 1.0f);
            eng_matrix_t m;
            eng_matrix_from_euler(&m, angles[0] * k, angles[1] * k, angles[2] * k);
            eng_vector_rotate(&turned, &m, &local);
            eng_entity_transform(engine, at, &pos, &turned, -1);
            p->pos[0] = pos.x, p->pos[1] = pos.y, p->pos[2] = pos.z;
        }
    }
}

/* Disruption Box: inside the object's box (when it meets the emitter's), toward a random point of
   it by the strengths */
static void manage_disruption_box(nmo_engine_t *engine, eng_emitter_t *e, float dt)
{
    int32_t type = eng_particle_attribute(engine, "Particle Disruption Box");
    int32_t emitter = eng_entity_index(engine, e->entity);
    if (emitter < 0) {
        return;
    }
    FOR_EACH_INTERACTOR(engine, type, attribute, at) {
        float strength[3];
        attribute_value(engine, attribute, strength, sizeof(strength));
        eng_vector_t min, max, emin, emax;
        eng_particle_world_box(engine, at, &min, &max);
        eng_particle_world_box(engine, emitter, &emin, &emax);
        if (!eng_particle_boxes_meet(&emin, &emax, &min, &max)) {
            continue;
        }
        for (size_t i = 0; i < e->particles.count; i++) {
            eng_particle_t *p = &NMO_ARRAY_DATA(eng_particle_t, &e->particles)[i];
            if (!inside_box(p->pos, &min, &max)) {
                continue;
            }
            float x = eng_particle_rand01(e) * (max.x - min.x) + min.x;
            float y = eng_particle_rand01(e) * (max.y - min.y) + min.y;
            float z = eng_particle_rand01(e) * (max.z - min.z) + min.z;
            p->dir[0] = strength[0] * (x - p->pos[0]) * dt + p->dir[0];
            p->dir[1] = strength[1] * (y - p->pos[1]) * dt + p->dir[1];
            p->dir[2] = (z - p->pos[2]) * strength[2] * dt + p->dir[2];
        }
    }
}

/* Mutation Box: inside the object's box (when it meets the emitter's), the size and the color
   brought toward the attribute's at their speeds, their own evolutions stopped */
static void manage_mutation_box(nmo_engine_t *engine, eng_emitter_t *e, float dt)
{
    int32_t type = eng_particle_attribute(engine, "Particle Mutation Box");
    int32_t emitter = eng_entity_index(engine, e->entity);
    if (emitter < 0) {
        return;
    }
    FOR_EACH_INTERACTOR(engine, type, attribute, at) {
        eng_vector_t min, max, emin, emax;
        eng_particle_world_box(engine, at, &min, &max);
        eng_particle_world_box(engine, emitter, &emin, &emax);
        if (!eng_particle_boxes_meet(&emin, &emax, &min, &max)) {
            continue;
        }
        float size = 0.0f, size_speed = 0.0f, color[4], color_speed = 0.0f;
        eng_particle_attribute_field(engine, attribute, 0, &size, sizeof(size));
        eng_particle_attribute_field(engine, attribute, 1, &size_speed, sizeof(size_speed));
        eng_particle_attribute_field(engine, attribute, 2, color, sizeof(color));
        eng_particle_attribute_field(engine, attribute, 3, &color_speed, sizeof(color_speed));
        size_speed *= dt;
        color_speed *= dt;
        for (size_t i = 0; i < e->particles.count; i++) {
            eng_particle_t *p = &NMO_ARRAY_DATA(eng_particle_t, &e->particles)[i];
            if (!inside_box(p->pos, &min, &max)) {
                continue;
            }
            if (size_speed != 0.0f) {
                p->dsize = 0.0f;
                p->size = (size - p->size) * size_speed + p->size;
            }
            if (color_speed != 0.0f) {
                for (int c = 0; c < 4; c++) {
                    p->color[c] = (color[c] - p->color[c]) * color_speed + p->color[c];
                    p->dcolor[c] = 0.0f;
                }
            }
        }
    }
}

/* Tunnel: along the object's Z within its unit square in front of it; behind it, within the
   radius, drawn into the funnel the shape makes, the speed and the direction pulled by the
   attractions times each particle's weight */
static void manage_tunnel(nmo_engine_t *engine, eng_emitter_t *e, float dt)
{
    int32_t type = eng_particle_attribute(engine, "Particle Tunnel");
    float step = dt * 0.001f;
    FOR_EACH_INTERACTOR(engine, type, attribute, at) {
        float speed, radius, shape, speed_pull, dir_pull;
        eng_particle_attribute_field(engine, attribute, 0, &speed, sizeof(speed));
        eng_particle_attribute_field(engine, attribute, 1, &radius, sizeof(radius));
        eng_particle_attribute_field(engine, attribute, 2, &shape, sizeof(shape));
        eng_particle_attribute_field(engine, attribute, 3, &speed_pull, sizeof(speed_pull));
        eng_particle_attribute_field(engine, attribute, 4, &dir_pull, sizeof(dir_pull));
        const eng_matrix_t *m = &eng_entity_at(engine, at)->world;
        float z_length = sqrtf(m->m[2][0] * m->m[2][0] + m->m[2][1] * m->m[2][1] + m->m[2][2] * m->m[2][2]);
        float x_scale = 1.0f / sqrtf(m->m[0][0] * m->m[0][0] + m->m[0][1] * m->m[0][1] + m->m[0][2] * m->m[0][2]);
        const float axis[3] = {m->m[2][0] / z_length, m->m[2][1] / z_length, m->m[2][2] / z_length};
        eng_vector_t center = eng_entity_position(engine, at, -1);
        for (size_t i = 0; i < e->particles.count; i++) {
            eng_particle_t *p = &NMO_ARRAY_DATA(eng_particle_t, &e->particles)[i];
            eng_vector_t local, pos = {p->pos[0], p->pos[1], p->pos[2]};
            eng_entity_inverse_transform(engine, at, &local, &pos, -1);
            if (local.z >= 1.0f) {
                continue;
            }
            if (local.z >= 0.0f) {
                if (fabsf(local.x) < 1.0f && fabsf(local.y) < 1.0f) {
                    for (int c = 0; c < 3; c++) {
                        p->dir[c] = axis[c] * speed;
                    }
                }
                continue;
            }
            float d[3] = {p->pos[0] - center.x, p->pos[1] - center.y, p->pos[2] - center.z};
            if (sqrtf(d[2] * d[2] + d[1] * d[1] + d[0] * d[0]) >= radius) {
                continue;
            }
            float k = x_scale * z_length * shape;
            float kz = k * local.z;
            float q = kz * kz + 1.0f;
            if (!(fabsf(local.x) < q && fabsf(local.y) < q)) {
                continue;
            }
            float inv_q = 1.0f / q;
            eng_vector_t toward = {inv_q * local.x * kz + inv_q * local.x * kz, inv_q * local.y * kz + inv_q * local.y * kz,
                                   1.0f / k},
                         w;
            eng_entity_transform_vector(engine, at, &w, &toward, -1, false);
            eng_vector_normalize(&w);
            float s = sqrtf(p->dir[0] * p->dir[0] + p->dir[1] * p->dir[1] + p->dir[2] * p->dir[2]);
            float new_speed = (speed - s) * p->weight * speed_pull * step + s;
            float n[3] = {1.0f / s * p->dir[0], 1.0f / s * p->dir[1], 1.0f / s * p->dir[2]};
            float pull = dir_pull * p->weight * step;
            const float wv[3] = {w.x, w.y, w.z};
            for (int c = 0; c < 3; c++) {
                p->dir[c] = ((wv[c] - n[c]) * pull + n[c]) * new_speed;
            }
        }
    }
}

/* Projector: each particle in the 3D sprite's projection takes its texture's texel times its
   material's diffuse, fading with the depth; out of it, transparent black */
static void manage_projector(nmo_engine_t *engine, eng_emitter_t *e, float dt)
{
    (void)dt;
    int32_t type = eng_particle_attribute(engine, "Particle Projector");
    FOR_EACH_INTERACTOR(engine, type, attribute, at) {
        const nmo_sprite3d_state_t *sprite = eng_sprite3d(engine, attribute->object);
        nmo_object_id_t material_id = sprite != NULL ? eng_sprite3d_material(engine, attribute->object) : 0;
        const nmo_material_state_t *material = eng_material(engine, material_id);
        eng_texture_t *texture = material != NULL ? eng_texture(engine, eng_material_texture(engine, material_id)) : NULL;
        if (texture == NULL) {
            continue; /* the DLL reads through the missing material or texture */
        }
        eng_surface_t *surface = eng_texture_surface(engine, texture, -1);
        const nmo_vector2_t box_size = nmo_sprite3d_state_size(sprite);
        float size[2] = {box_size.x, box_size.y};
        float lens[3];
        attribute_value(engine, attribute, lens, sizeof(lens));
        const float diffuse[4] = {material->diffuse.r, material->diffuse.g, material->diffuse.b, material->diffuse.a};
        float half = lens[0] * 0.5f;
        float near_plane = 0.5f / tanf(half);
        float far_plane = lens[2] + near_plane;
        eng_matrix_t projection, frame, inverse, total;
        memset(&projection, 0, sizeof(projection));
        projection.m[0][0] = cosf(half) / sinf(half);
        projection.m[1][1] = lens[1] * projection.m[0][0];
        projection.m[2][2] = far_plane / (far_plane - near_plane);
        projection.m[3][2] = -(projection.m[2][2] * near_plane);
        projection.m[2][3] = 1.0f;
        frame = eng_entity_at(engine, at)->world;
        for (int c = 0; c < 3; c++) {
            frame.m[0][c] *= -size[0];
            frame.m[1][c] *= size[1];
            frame.m[2][c] *= -1.0f;
        }
        float inv = 1.0f / sqrtf(frame.m[2][2] * frame.m[2][2] + frame.m[2][1] * frame.m[2][1] + frame.m[2][0] * frame.m[2][0]);
        for (int c = 0; c < 3; c++) {
            frame.m[3][c] -= frame.m[2][c] * inv * near_plane;
        }
        eng_matrix_inverse(&inverse, &frame);
        eng_matrix_multiply4(&total, &projection, &inverse);
        for (size_t i = 0; i < e->particles.count; i++) {
            eng_particle_t *p = &NMO_ARRAY_DATA(eng_particle_t, &e->particles)[i];
            float h[4];
            for (int c = 0; c < 4; c++) {
                h[c] = p->pos[0] * total.m[0][c] + p->pos[1] * total.m[1][c] + p->pos[2] * total.m[2][c] + total.m[3][c];
            }
            if (h[2] <= 0.0f || h[2] >= h[3] || h[0] <= -h[3] || h[0] >= h[3] || h[1] <= -h[3] || h[1] >= h[3]) {
                p->color[0] = p->color[1] = p->color[2] = p->color[3] = 0.0f;
                continue;
            }
            float iw = 1.0f / h[3];
            float u = (1.0f - iw * h[0]) * 0.5f, v = (1.0f - iw * h[1]) * 0.5f, depth = 1.0f - iw * h[2];
            /* CKBitmapData::GetPixel(x, y, -1): no bounds test, 0 without a picture */
            uint8_t texel[4] = {0, 0, 0, 0};
            if (surface != NULL && surface->rgba != NULL) {
                int64_t x = (int64_t)(u * (float)surface->width), y = (int64_t)(v * (float)surface->height);
                int64_t at_texel = x + y * surface->width;
                if (at_texel >= 0 && at_texel < (int64_t)surface->width * surface->height) {
                    memcpy(texel, &surface->rgba[4 * at_texel], 4);
                }
            }
            for (int c = 0; c < 4; c++) {
                p->color[c] = (float)texel[c] * 0.0039215689f * diffuse[c];
            }
            p->color[3] = depth * p->color[3];
        }
    }
}

/* The interactors the emitter manages, in UpdateParticles' order */
void eng_particle_apply_interactors(nmo_engine_t *engine, eng_emitter_t *e, int32_t flags, float dt)
{
    if (flags & NMO_ENGINE_PARTICLE_INTERACT_GRAVITY) manage_gravity(engine, e, dt);
    if (flags & NMO_ENGINE_PARTICLE_INTERACT_ATMOSPHERE) manage_atmosphere(engine, e, dt);
    if (flags & NMO_ENGINE_PARTICLE_INTERACT_GLOBAL_WIND) manage_global_wind(engine, e, dt);
    if (flags & NMO_ENGINE_PARTICLE_INTERACT_LOCAL_WIND) manage_local_wind(engine, e, dt);
    if (flags & NMO_ENGINE_PARTICLE_INTERACT_MAGNET) manage_magnet(engine, e, dt);
    if (flags & NMO_ENGINE_PARTICLE_INTERACT_VORTEX) manage_vortex(engine, e, dt);
    if (flags & NMO_ENGINE_PARTICLE_INTERACT_DISRUPTION_BOX) manage_disruption_box(engine, e, dt);
    if (flags & NMO_ENGINE_PARTICLE_INTERACT_MUTATION_BOX) manage_mutation_box(engine, e, dt);
    if (flags & NMO_ENGINE_PARTICLE_INTERACT_TUNNEL) manage_tunnel(engine, e, dt);
    if (flags & NMO_ENGINE_PARTICLE_INTERACT_PROJECTOR) manage_projector(engine, e, dt);
}
