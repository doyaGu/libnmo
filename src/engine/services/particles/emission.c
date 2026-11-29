/** @file emission.c Particle emission, shape sampling and timed trails. */

#include "particles_internal.h"
#include "../../kernel/graph/block_util.h"

#include "object/builtin/nmo_mesh_schemas.h"
#include "type/nmo_object_guids.h"

#include <math.h>

/* A particle from the pool, while fewer than Maximum Number live; NULL when there is none */
static eng_particle_t *new_particle(nmo_engine_block_t *b, eng_emitter_t *e, const nmo_engine_particle_settings_t *in, int limit_local)
{
    int32_t limit = in->number;
    int32_t maximum = get_local_int(b, limit_local, 100);
    if (maximum > 0 && limit > maximum) {
        limit = maximum;
    }
    eng_particle_t *p = NULL;
    if ((int32_t)e->particles.count >= limit || !ENG_RUNTIME_PUSH(b->engine, e->particles, p)) {
        return NULL;
    }
    memset(p, 0, sizeof(*p));
    return p;
}

/* ParticleEmitter::InitiateDirection: within the yaw and pitch variances around the entity's Z */
static void initiate_direction(eng_emitter_t *e, const nmo_engine_particle_settings_t *in, const eng_matrix_t *world,
                               eng_vector_t *dir)
{
    float z = cosf(in->pitch * eng_particle_rand(e));
    eng_vector_t local;
    local.x = z * sinf(in->yaw * eng_particle_rand(e));
    local.z = z * cosf(in->yaw * eng_particle_rand(e));
    local.y = sinf(in->pitch * eng_particle_rand(e));
    eng_vector_rotate(dir, world, &local);
}

/* The rest of AddParticles for a particle at `pos` going along `dir`: its speed, angle, life,
   colors, sizes and texture frame */
static void init_particle(eng_emitter_t *e, const nmo_engine_particle_settings_t *in, eng_particle_t *p,
                          const eng_vector_t *pos, const eng_vector_t *dir)
{
    float speed = in->speed + (in->variances & NMO_ENGINE_PARTICLE_VARY_SPEED ? in->speed_var * eng_particle_rand(e) : 0.0f);
    p->pos[0] = pos->x, p->pos[1] = pos->y, p->pos[2] = pos->z;
    p->dir[0] = dir->x * speed, p->dir[1] = dir->y * speed, p->dir[2] = dir->z * speed;
    switch (in->render_mode) {
    case NMO_ENGINE_PARTICLE_DRAW_LINE:
    case NMO_ENGINE_PARTICLE_DRAW_ORIENTED_SPRITE:
    case NMO_ENGINE_PARTICLE_DRAW_COMET:
        /* the latency */
        p->angle = in->ang_speed;
        p->dangle = in->ang_speed_var;
        break;
    default:
        p->dangle = in->variances & NMO_ENGINE_PARTICLE_VARY_ANGULAR_SPEED
                        ? in->ang_speed + in->ang_speed_var * eng_particle_rand(e)
                        : 0.0f;
        break;
    }
    p->life = in->life + (in->variances & NMO_ENGINE_PARTICLE_VARY_LIFESPAN ? in->life_var * eng_particle_rand(e) : 0.0f);
    if (p->life <= 0.0f) {
        p->life = 0.001f;
    }
    float inv_life = 1.0f / p->life;
    for (int c = 0; c < 4; c++) {
        p->color[c] = in->start_color[c] +
                      (in->variances & NMO_ENGINE_PARTICLE_VARY_INITIAL_COLOR ? in->start_color_var[c] * eng_particle_rand(e) : 0.0f);
    }
    for (int c = 0; c < 4; c++) {
        float end = in->end_color[c] +
                    (in->variances & NMO_ENGINE_PARTICLE_VARY_ENDING_COLOR ? in->end_color_var[c] * eng_particle_rand(e) : 0.0f);
        p->dcolor[c] = in->evolutions & NMO_ENGINE_PARTICLE_EVOLVE_COLOR ? (end - p->color[c]) * inv_life : 0.0f;
    }
    p->size = in->start_size +
              (in->variances & NMO_ENGINE_PARTICLE_VARY_INITIAL_SIZE ? in->start_size_var * eng_particle_rand(e) : 0.0f);
    float end_size = in->end_size +
                     (in->variances & NMO_ENGINE_PARTICLE_VARY_ENDING_SIZE ? in->end_size_var * eng_particle_rand(e) : 0.0f);
    p->dsize = in->evolutions & NMO_ENGINE_PARTICLE_EVOLVE_SIZE ? (end_size - p->size) * inv_life : 0.0f;
    p->frame = in->start_frame + (in->variances & NMO_ENGINE_PARTICLE_VARY_INITIAL_TEXTURE
                                      ? (int)((float)in->start_frame_var * eng_particle_rand01(e))
                                      : 0);
    p->dframe_time = (in->evolutions & NMO_ENGINE_PARTICLE_EVOLVE_TEXTURE) && in->frame_count > 1
                         ? (float)in->frame_speed + (in->variances & NMO_ENGINE_PARTICLE_VARY_TEXTURE_SPEED
                                                         ? (float)in->frame_speed_var * eng_particle_rand(e)
                                                         : 0.0f)
                         : 0.0f;
    if (in->deflectors) {
        p->bounce = in->bounce + (in->variances & NMO_ENGINE_PARTICLE_VARY_BOUNCE ? in->bounce_var * eng_particle_rand(e) : 0.0f);
    }
    if (in->interactors & NMO_ENGINE_PARTICLE_INTERACT_GRAVITY) {
        p->weight = in->weight + (in->variances & NMO_ENGINE_PARTICLE_VARY_WEIGHT ? in->weight_var * eng_particle_rand(e) : 0.0f);
    }
    p->dt = 0.01f;
    if (in->interactors & NMO_ENGINE_PARTICLE_INTERACT_SURFACES) {
        p->surface = in->surface + (in->variances & NMO_ENGINE_PARTICLE_VARY_SURFACE ? in->surface_var * eng_particle_rand(e) : 0.0f);
    }
}

/* ObjectEmitter's shape: the entity's current mesh as it is now (its vertices, indices and face
   normals); false without one */
static bool object_shape(nmo_engine_t *engine, nmo_object_id_t id, const nmo_vertex_t **vertices, uint32_t *vertex_count,
                         const uint16_t **indices, const nmo_face_t **faces, uint32_t *face_count)
{
    nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, id);
    const nmo_mesh_state_t *mesh_state = eng_object_typed_state(engine, mesh, CKPGUID_MESH);
    if (mesh_state == NULL || mesh_state->face_count == 0 || mesh_state->face_vertex_indices == NULL) {
        return false;
    }
    eng_mesh_copy_t *copy = eng_mesh_copy_find(engine, mesh);
    *vertices = copy != NULL && copy->vertices != NULL ? copy->vertices : mesh_state->vertices;
    *vertex_count = mesh_state->vertex_count;
    *indices = mesh_state->face_vertex_indices;
    *faces = copy != NULL ? eng_mesh_copy_faces(engine, copy) : mesh_state->faces;
    *face_count = mesh_state->face_count;
    return *vertices != NULL && *faces != NULL;
}

/* The emitter's InitiateParticle, and with true its own InitiateDirection (Spherical, Cylindrical
   and Object leave the direction InitiateParticle gave, Wave none, Curve along the curve's Y);
   false: ParticleEmitter::InitiateDirection's, around the entity's Z */
static bool initiate_shape(nmo_engine_t *engine, eng_emitter_t *e, const nmo_engine_particle_settings_t *in, int32_t entity,
                           nmo_engine_particle_shape_t shape, eng_vector_t *pos, eng_vector_t *dir)
{
    const eng_matrix_t *world = &engine->entities.data[entity].world;
    eng_vector_t r = {0.0f, 0.0f, 0.0f};
    switch (shape) {
    case NMO_ENGINE_PARTICLE_SPHERICAL:
        /* SphericalEmitter: from a random point of the unit sphere, outward */
        r.x = eng_particle_rand(e), r.y = eng_particle_rand(e), r.z = eng_particle_rand(e);
        eng_vector_normalize(&r);
        eng_vector_transform(pos, world, &r);
        eng_vector_rotate(dir, world, &r);
        eng_vector_normalize(dir);
        return true;
    case NMO_ENGINE_PARTICLE_CYLINDRICAL:
        /* CylindricalEmitter: a random point of the unit tube about Z (height -1..1), outward */
        r.y = eng_particle_rand(e);
        r.x = eng_particle_rand(e);
        eng_vector_normalize(&r);
        eng_vector_rotate(dir, world, &r);
        eng_vector_normalize(dir);
        r.z = eng_particle_rand(e);
        eng_vector_transform(pos, world, &r);
        return true;
    case NMO_ENGINE_PARTICLE_PLANAR:
        /* PlanarEmitter: a random point of the entity's local XY square */
        r.y = eng_particle_rand(e);
        r.x = eng_particle_rand(e);
        eng_vector_transform(pos, world, &r);
        return false;
    case NMO_ENGINE_PARTICLE_LINEAR:
        /* LineEmitter: a random point of the entity's local X from -1 to 1 */
        r.x = eng_particle_rand(e);
        eng_vector_transform(pos, world, &r);
        return false;
    case NMO_ENGINE_PARTICLE_CUBIC:
        /* CubicEmitter: a random point of the entity's local -1..1 cube */
        r.z = eng_particle_rand(e);
        r.y = eng_particle_rand(e);
        r.x = eng_particle_rand(e);
        eng_vector_transform(pos, world, &r);
        return false;
    case NMO_ENGINE_PARTICLE_DISC:
        /* DiscEmitter: a random point of the local XY square, halved outside the unit disc */
        r.y = eng_particle_rand(e);
        r.x = eng_particle_rand(e);
        if (r.x * r.x + r.y * r.y > 1.0f) {
            r.x *= 0.5f, r.y *= 0.5f;
        }
        eng_vector_transform(pos, world, &r);
        return false;
    case NMO_ENGINE_PARTICLE_OBJECT: {
        /* ObjectEmitter: a random point of a random face of the entity's mesh, along the face's
           normal turned within the yaw and pitch variances */
        const nmo_vertex_t *vertices;
        const uint16_t *indices;
        const nmo_face_t *faces;
        uint32_t vertex_count, face_count;
        if (!object_shape(engine, e->entity, &vertices, &vertex_count, &indices, &faces, &face_count)) {
            break; /* the DLL reads through the missing mesh: the entity's position */
        }
        uint32_t face = (uint32_t)eng_particle_rand_u15(e) % face_count;
        const nmo_vector_t n = faces[face].normal;
        float w[3];
        for (int k = 0; k < 3; k++) {
            w[k] = fabsf(eng_particle_rand(e));
        }
        float inv = 1.0f / (w[2] + w[1] + w[0]);
        eng_vector_t local = {0.0f, 0.0f, 0.0f};
        for (int k = 0; k < 3; k++) {
            uint16_t v = indices[3u * face + (uint32_t)k];
            const nmo_vector_t c = v < vertex_count ? vertices[v].position : (nmo_vector_t){0.0f, 0.0f, 0.0f};
            local.x += c.x * w[k], local.y += c.y * w[k], local.z += c.z * w[k];
        }
        local.x *= inv, local.y *= inv, local.z *= inv;
        eng_vector_transform(pos, world, &local);
        eng_vector_t tip_local = {n.x + local.x, n.y + local.y, n.z + local.z}, base, tip;
        eng_vector_transform(&base, world, &local);
        eng_vector_transform(&tip, world, &tip_local);
        eng_vector_t normal = {tip.x - base.x, tip.y - base.y, tip.z - base.z};
        float pitch = eng_particle_rand(e) * in->pitch;
        float yaw = eng_particle_rand(e) * in->yaw;
        eng_matrix_t m;
        eng_matrix_from_euler(&m, yaw, pitch, 0.0f);
        eng_vector_rotate(dir, &m, &normal);
        return true;
    }
    case NMO_ENGINE_PARTICLE_CURVE: {
        /* CurveEmitter: a random point of the entity's curve, along the entity's Y turned within the
           variances */
        float step = (float)eng_particle_rand_u15(e) * 0.000030518499f;
        if (!eng_curve_position(engine, e->entity, step, pos)) {
            *pos = (eng_vector_t){world->m[3][0], world->m[3][1], world->m[3][2]};
        }
        eng_vector_t up;
        eng_entity_orientation(engine, entity, NULL, &up, NULL, -1);
        float pitch = eng_particle_rand(e) * in->pitch;
        float yaw = eng_particle_rand(e) * in->yaw;
        eng_matrix_t m;
        eng_matrix_from_euler(&m, yaw, 0.0f, pitch);
        eng_vector_rotate(dir, &m, &up);
        return true;
    }
    case NMO_ENGINE_PARTICLE_WAVE:
        /* WaveEmitter: the entity's position, no direction */
        *pos = (eng_vector_t){world->m[3][0], world->m[3][1], world->m[3][2]};
        *dir = (eng_vector_t){0.0f, 0.0f, 0.0f};
        return true;
    default:
        break;
    }
    /* PointEmitter: the entity's position */
    *pos = (eng_vector_t){world->m[3][0], world->m[3][1], world->m[3][2]};
    return false;
}

/* ParticleEmitter::AddParticles: up to Emission (plus variance) new particles, within Maximum
   Number, placed and aimed by the emitter's shape */
void eng_particle_spawn(nmo_engine_block_t *b, eng_emitter_t *e,
    const nmo_engine_particle_settings_t *in, nmo_engine_particle_shape_t shape, int limit_local)
{
    nmo_engine_t *engine = b->engine;
    int32_t entity = target_entity(b);
    if (entity < 0) {
        return;
    }
    const eng_matrix_t *world = &engine->entities.data[entity].world;
    int emits = in->emission + (in->variances & NMO_ENGINE_PARTICLE_VARY_EMISSION ? (int)((float)in->emission_var * eng_particle_rand(e)) : 0);
    for (; emits > 0; emits--) {
        eng_particle_t *p = new_particle(b, e, in, limit_local);
        if (p == NULL) {
            return;
        }
        eng_vector_t pos, dir;
        if (!initiate_shape(engine, e, in, entity, shape, &pos, &dir)) {
            initiate_direction(e, in, world, &dir);
        }
        init_particle(e, in, p, &pos, &dir);
    }
}

/*
 * ParticleEmitter::AddParticles2 (TimePointEmitter): Emission Delay is a rate, particles a
 * second; once rate * time passes 0.9 that many are laid evenly from the entity back to where
 * it last emitted, so a moving emitter leaves a trail. The first call only marks the place.
 */
void eng_particle_spawn_trail(nmo_engine_block_t *b, eng_emitter_t *e, const nmo_engine_particle_settings_t *in,
    const nmo_engine_particle_emission_ports_t *ports, float delta)
{
    nmo_engine_t *engine = b->engine;
    int32_t entity = target_entity(b);
    if (entity < 0) {
        return;
    }
    const eng_matrix_t *world = &engine->entities.data[entity].world;
    eng_vector_t here = {world->m[3][0], world->m[3][1], world->m[3][2]};
    float time = (e->trail_time + delta) * 0.001f;
    float rate = get_in_float(b, ports->delay, 0.0f);
    if (in->variances & NMO_ENGINE_PARTICLE_VARY_EMISSION) {
        rate += (float)in->emission_var * eng_particle_rand(e);
    }
    if (rate * time <= 0.9f || !e->trail_started) {
        e->trail_time += delta;
        if (!e->trail_started) {
            e->trail_started = true;
            e->trail_pos[0] = here.x, e->trail_pos[1] = here.y, e->trail_pos[2] = here.z;
        }
        return;
    }
    int count = (int)(rate * time);
    e->trail_time = 0.0f;
    eng_vector_t step = {0.0f, 0.0f, 0.0f};
    if (count > 0) {
        float inv = 1.0f / (float)count;
        step = (eng_vector_t){(e->trail_pos[0] - here.x) * inv, (e->trail_pos[1] - here.y) * inv,
                              (e->trail_pos[2] - here.z) * inv};
    }
    eng_vector_t pos = here;
    do {
        eng_particle_t *p = new_particle(b, e, in, ports->limit);
        if (p != NULL) {
            eng_vector_t dir;
            initiate_direction(e, in, world, &dir);
            init_particle(e, in, p, &pos, &dir);
            pos.x += step.x, pos.y += step.y, pos.z += step.z;
        }
    } while (--count > 0);
    e->trail_pos[0] = here.x, e->trail_pos[1] = here.y, e->trail_pos[2] = here.z;
}
