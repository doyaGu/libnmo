/** @file evolution.c Particle integration, lifetimes and incremental bounds. */

#include "particles_internal.h"

#include <math.h>

static inline void include_position(eng_vector_t *low, eng_vector_t *high, const float pos[3])
{
    *low = (eng_vector_t){pos[0] < low->x ? pos[0] : low->x, pos[1] < low->y ? pos[1] : low->y,
                          pos[2] < low->z ? pos[2] : low->z};
    *high = (eng_vector_t){high->x < pos[0] ? pos[0] : high->x, high->y < pos[1] ? pos[1] : high->y,
                           high->z < pos[2] ? pos[2] : high->z};
}

static inline void integrate_one(eng_particle_t *dst, const eng_particle_t *p, float dt,
                                 float lo[4], float hi[4])
{
    float life = p->life;
    float pos[4], velocity[4];
    memcpy(pos, p, sizeof(pos));
    memcpy(velocity, (const unsigned char *)p + offsetof(eng_particle_t, dir), sizeof(velocity));
    for (int c = 0; c < 4; ++c) {
        /* Reduce this segment before extending the running bounds.
           Ties retain the start (including signed zero). A NaN end
           cannot displace it, and a NaN start also yields a NaN end. */
        float start = pos[c];
        pos[c] += velocity[c] * dt;
        float left = pos[c] < start ? pos[c] : start;
        float right = start < pos[c] ? pos[c] : start;
        lo[c] = left < lo[c] ? left : lo[c];
        hi[c] = hi[c] < right ? right : hi[c];
    }
    float color[4];
    for (int c = 0; c < 4; ++c) {
        float v = p->color[c] + p->dcolor[c] * dt;
        color[c] = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
    }
    memcpy(dst, pos, sizeof(pos));
    memcpy(dst->color, color, sizeof(color));
    dst->size = p->size + p->dsize * dt;
    dst->life = life - dt;
    dst->dt = dt;
}

/* Integrate and reduce the whole position/angle tuple. Keeping the
   four lanes together avoids two partial vector loads and a scalar Z
   reduction. Only XYZ enter the world box. Preserve ordered FP selects
   for both endpoints, including ties, negative zero and NaNs. */
size_t eng_particle_integrate_size_color(eng_particle_t *particles, size_t count, float delta,
                                         float low[4], float high[4])
{
    _Static_assert(offsetof(eng_particle_t, angle) == 3 * sizeof(float), "position and angle");
    _Static_assert(offsetof(eng_particle_t, dangle) == offsetof(eng_particle_t, dir) + 3 * sizeof(float),
                   "direction and angular velocity");
    float lo[4], hi[4];
    memcpy(lo, low, sizeof(lo));
    memcpy(hi, high, sizeof(hi));
    /* Until a particle needs clipping or removal, every particle uses
       the full step and stays in place. Unordered life values, nonpositive
       deltas and the remaining suffix retain the ordered scalar tests. */
    eng_particle_t *dst = particles;
    while (delta > 0.0f && count && dst->life >= delta) {
        integrate_one(dst, dst, delta, lo, hi);
        ++dst;
        --count;
    }
    for (const eng_particle_t *p = dst; count; --count, ++p) {
        if (p->life <= 0.0f) continue;
        if (dst != p) {
            const size_t tail = offsetof(eng_particle_t, dsize);
            memcpy((unsigned char *)dst + tail, (const unsigned char *)p + tail, sizeof(*p) - tail);
        }
        integrate_one(dst++, p, p->life < delta ? p->life : delta, lo, hi);
    }
    memcpy(low, lo, sizeof(lo));
    memcpy(high, hi, sizeof(hi));
    return dst == particles ? 0 : (size_t)(dst - particles);
}

static size_t evolve_general(eng_particle_t *particles, size_t count, const nmo_engine_particle_settings_t *in,
                             float delta, bool wave, bool animate, eng_vector_t *low, eng_vector_t *high)
{
    size_t kept = 0;
    for (size_t i = 0; i < count; i++) {
        if (particles[i].life <= 0.0f) {
            continue; /* back to the pool */
        }
        /* Integrate into a local value, then write the survivor once. The
           destination never passes the next unread particle. */
        eng_particle_t next = particles[i];
        float dt = next.life < delta ? next.life : delta;
        include_position(low, high, next.pos);
        for (int c = 0; c < 3; c++) next.pos[c] += next.dir[c] * dt;
        if (!wave) {
            next.angle += next.dangle * dt;
            include_position(low, high, next.pos);
        }
        if (in->evolutions & NMO_ENGINE_PARTICLE_EVOLVE_COLOR) {
            for (int c = 0; c < 4; c++) {
                next.color[c] += next.dcolor[c] * dt;
                next.color[c] = next.color[c] < 0.0f ? 0.0f : next.color[c] > 1.0f ? 1.0f : next.color[c];
            }
        }
        if (in->evolutions & NMO_ENGINE_PARTICLE_EVOLVE_SIZE) {
            next.size += next.dsize * dt;
        }
        if (animate && next.dframe_time != 0.0f) {
            next.frame_time += dt;
            float step = fabsf(next.dframe_time);
            int dir = next.dframe_time < 0.0f ? -1 : 1;
            while (next.frame_time > step) {
                next.frame += dir;
                if (next.frame >= in->frame_count) {
                    next.frame = in->frame_loop == NMO_ENGINE_PARTICLE_FRAMES_LOOP ? 0 : in->frame_count - (in->frame_loop == NMO_ENGINE_PARTICLE_FRAMES_PING_PONG ? 2 : 1);
                    if (in->frame_loop == NMO_ENGINE_PARTICLE_FRAMES_PING_PONG) {
                        next.dframe_time = -next.dframe_time;
                    }
                } else if (next.frame < 0) {
                    next.frame = in->frame_loop == NMO_ENGINE_PARTICLE_FRAMES_LOOP ? in->frame_count - 1 : in->frame_loop == NMO_ENGINE_PARTICLE_FRAMES_PING_PONG ? 1 : 0;
                    if (in->frame_loop == NMO_ENGINE_PARTICLE_FRAMES_PING_PONG) {
                        next.dframe_time = -next.dframe_time;
                    }
                }
                next.frame_time -= step;
            }
        }
        next.life -= dt;
        next.dt = dt;
        if (kept == i && !animate)
            memcpy(&particles[kept], &next, offsetof(eng_particle_t, dir));
        else
            particles[kept] = next;
        ++kept;
    }
    return kept;
}

/* ParticleEmitter::UpdateParticles, the interactors first, the deflectors last: then the emitter's
   box (SetBoundingBox, in the world) is where its living particles were and went, which an emitter
   whose particles all died leaves inverted. A wave skips rotation and bounds only its initial positions */
void eng_particle_evolve(nmo_engine_t *engine, eng_emitter_t *e, const nmo_engine_particle_settings_t *in, float delta,
                         bool wave)
{
    e->impacts.count = 0; /* m_Impacts.Clear() */
    e->current_impact = 0;
    if (e->particles.count == 0) {
        return; /* no particles yet: nothing to do */
    }
    if (in->interactors) eng_particle_apply_interactors(engine, e, in->interactors, delta);
    eng_vector_t low = {100000.0f, 100000.0f, 100000.0f}, high = {-100000.0f, -100000.0f, -100000.0f};
    eng_particle_t *particles = e->particles.data;
    const bool animate = (in->evolutions & NMO_ENGINE_PARTICLE_EVOLVE_TEXTURE) &&
                         in->render_mode != NMO_ENGINE_PARTICLE_DRAW_OBJECT;
    const unsigned both = NMO_ENGINE_PARTICLE_EVOLVE_COLOR | NMO_ENGINE_PARTICLE_EVOLVE_SIZE;
    if (!wave && !animate && (in->evolutions & both) == both) {
        float lo[4] = {low.x, low.y, low.z, 0}, hi[4] = {high.x, high.y, high.z, 0};
        e->particles.count = eng_particle_integrate_size_color(particles, e->particles.count, delta, lo, hi);
        low = (eng_vector_t){lo[0], lo[1], lo[2]};
        high = (eng_vector_t){hi[0], hi[1], hi[2]};
    } else
        e->particles.count = evolve_general(particles, e->particles.count, in, delta, wave, animate, &low, &high);
    eng_entity_set_user_box(engine, eng_entity_index(engine, e->entity), &low, &high, false);
    if (in->deflectors) {
        eng_particle_apply_deflectors(engine, e, in, delta);
    }
}
