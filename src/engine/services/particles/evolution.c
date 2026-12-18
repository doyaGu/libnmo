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
    /* A clipped survivor does not create a hole. Resume the full-step
       run immediately after it. Only a hole, unordered lifetime or
       nonpositive/unordered step needs the general compaction loop. */
    eng_particle_t *dst = particles;
full_steps:
    /* Test a run before modifying any of its lanes. The bitwise predicate
       lets the compiler combine the independent comparisons. Keep endpoint
       reductions in input order for NaNs and signed-zero ties. A partial
       run stops at the first exception and resumes after a clipped step. */
    while (count >= 5 && delta > 0.0f &&
           ((dst[0].life >= delta) & (dst[1].life >= delta) & (dst[2].life >= delta) &
            (dst[3].life >= delta) & (dst[4].life >= delta))) {
        integrate_one(dst, dst, delta, lo, hi);
        integrate_one(dst + 1, dst + 1, delta, lo, hi);
        integrate_one(dst + 2, dst + 2, delta, lo, hi);
        integrate_one(dst + 3, dst + 3, delta, lo, hi);
        integrate_one(dst + 4, dst + 4, delta, lo, hi);
        dst += 5;
        count -= 5;
    }
    while (delta > 0.0f && count && dst->life >= delta) {
        integrate_one(dst, dst, delta, lo, hi);
        ++dst;
        --count;
    }
    if (count && dst->life > 0.0f && delta > 0.0f) {
        integrate_one(dst, dst, dst->life, lo, hi);
        ++dst;
        --count;
        goto full_steps;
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

/* The canonical world allocation contains complete tiles followed by a
   scalar suffix. A tile occupies exactly four particle records. Copy via
   bytes so the array never aliases an unrelated struct through a cast. */
typedef struct particle_tile {
    float pos[4][4], color[4][4];
    float size[4], life[4], dt[4], dsize[4];
    float velocity[4][4], dcolor[4][4];
    unsigned char cold[4][sizeof(eng_particle_t) - offsetof(eng_particle_t, frame)];
} particle_tile_t;
_Static_assert(sizeof(particle_tile_t) == 4 * sizeof(eng_particle_t), "tile stride");

static void pack_tile(particle_tile_t *t, const eng_particle_t *p)
{
    for (int i = 0; i < 4; ++i) {
        memcpy(t->pos[i], p + i, 16);
        memcpy(t->color[i], p[i].color, 16);
        t->size[i] = p[i].size;
        t->life[i] = p[i].life;
        t->dt[i] = p[i].dt;
        t->dsize[i] = p[i].dsize;
        memcpy(t->velocity[i], (const unsigned char *)(p + i) + offsetof(eng_particle_t, dir), 16);
        memcpy(t->dcolor[i], p[i].dcolor, 16);
        memcpy(t->cold[i], (const unsigned char *)(p + i) + offsetof(eng_particle_t, frame), sizeof(t->cold[i]));
    }
}

static void unpack_lane(const particle_tile_t *t, size_t i, eng_particle_t *p)
{
    memcpy(p, t->pos[i], 16);
    memcpy(p->color, t->color[i], 16);
    p->size = t->size[i];
    p->life = t->life[i];
    p->dt = t->dt[i];
    p->dsize = t->dsize[i];
    memcpy((unsigned char *)p + offsetof(eng_particle_t, dir), t->velocity[i], 16);
    memcpy(p->dcolor, t->dcolor[i], 16);
    memcpy((unsigned char *)p + offsetof(eng_particle_t, frame), t->cold[i], sizeof(t->cold[i]));
}

const eng_particle_t *eng_particle_read(const eng_emitter_t *e, size_t index, eng_particle_t *scratch)
{
    const eng_particle_t *p = e->particles.data;
    if (index >= e->packed) return p + index;
    particle_tile_t tile;
    memcpy(&tile, p + (index & ~(size_t)3), sizeof(tile));
    unpack_lane(&tile, index & 3, scratch);
    return scratch;
}

static void unpack_from(eng_emitter_t *e, size_t first)
{
    eng_particle_t *p = e->particles.data;
    for (size_t i = first; i < e->packed; i += 4) {
        particle_tile_t tile;
        memcpy(&tile, p + i, sizeof(tile));
        for (int j = 0; j < 4; ++j) unpack_lane(&tile, j, p + i + j);
    }
    e->packed = first;
}

/* Access the packed representation through bytes. Read just the live
   columns, keeping the cold tail and velocities off the write path. */
static inline void integrate_tile(unsigned char *restrict base, float life, float dt,
                                  float *restrict lo, float *restrict hi)
{
    float size[4], rate[4], remaining[4], elapsed[4];
    memcpy(size, base + offsetof(particle_tile_t, size), sizeof(size));
    memcpy(rate, base + offsetof(particle_tile_t, dsize), sizeof(rate));
    for (int j = 0; j < 4; ++j) {
        size[j] += rate[j] * dt;
        remaining[j] = life - dt;
        elapsed[j] = dt;
    }
    memcpy(base + offsetof(particle_tile_t, size), size, sizeof(size));
    memcpy(base + offsetof(particle_tile_t, life), remaining, sizeof(remaining));
    memcpy(base + offsetof(particle_tile_t, dt), elapsed, sizeof(elapsed));
    /* Preserve the scalar endpoint tie order across particles. */
    for (int j = 0; j < 4; ++j) {
        float pos[4], velocity[4], color[4], change[4];
        unsigned char *lane = base + j * sizeof(pos);
        memcpy(pos, lane + offsetof(particle_tile_t, pos), sizeof(pos));
        memcpy(velocity, lane + offsetof(particle_tile_t, velocity), sizeof(velocity));
        memcpy(color, lane + offsetof(particle_tile_t, color), sizeof(color));
        memcpy(change, lane + offsetof(particle_tile_t, dcolor), sizeof(change));
        for (int k = 0; k < 4; ++k) {
            float start = pos[k];
            float end = start + velocity[k] * dt;
            pos[k] = end;
            float left = end < start ? end : start;
            float right = start < end ? end : start;
            lo[k] = left < lo[k] ? left : lo[k];
            hi[k] = hi[k] < right ? right : hi[k];
            float v = color[k] + change[k] * dt;
            color[k] = v < 0 ? 0 : v > 1 ? 1 : v;
        }
        memcpy(lane + offsetof(particle_tile_t, pos), pos, sizeof(pos));
        memcpy(lane + offsetof(particle_tile_t, color), color, sizeof(color));
    }
}

static size_t integrate_tiles(eng_emitter_t *e, float delta, float lo[4], float hi[4])
{
    eng_particle_t *p = e->particles.data;
    const size_t count = e->particles.count, packed = e->packed;
    float low[4], high[4];
    memcpy(low, lo, sizeof(low));
    memcpy(high, hi, sizeof(high));
    size_t i = 0;
    for (; i + 4 <= count; i += 4) {
        unsigned char *base = (unsigned char *)p + i * sizeof(*p);
        float life;
        if (i < packed) {
            memcpy(&life, base + offsetof(particle_tile_t, life), sizeof(life));
            if (!(life > 0)) break;
        } else {
            /* Avoid repacking streams of independently expiring particles. */
            life = p[i].life;
            if (!(life > 8.0f * delta) || life != p[i + 1].life ||
                life != p[i + 2].life || life != p[i + 3].life) break;
            particle_tile_t tile;
            pack_tile(&tile, p + i);
            memcpy(base, &tile, sizeof(tile));
        }
        integrate_tile(base, life, life < delta ? life : delta, low, high);
    }
    memcpy(lo, low, sizeof(low));
    memcpy(hi, high, sizeof(high));
    /* A hole invalidates lane alignment for every following tile. */
    unpack_from(e, i);
    return i + eng_particle_integrate_size_color(p + i, e->particles.count - i, delta, lo, hi);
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
            while (next.frame_time > step) {
                float remaining = next.frame_time - step;
                if (remaining == next.frame_time) {
                    next.frame_time = isfinite(remaining) ? fmodf(remaining, step) : 0.0f;
                    break;
                }
                next.frame += next.dframe_time < 0.0f ? -1 : 1;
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
                next.frame_time = remaining;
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
    eng_vector_t low = {100000.0f, 100000.0f, 100000.0f}, high = {-100000.0f, -100000.0f, -100000.0f};
    const bool animate = (in->evolutions & NMO_ENGINE_PARTICLE_EVOLVE_TEXTURE) &&
                         in->render_mode != NMO_ENGINE_PARTICLE_DRAW_OBJECT;
    const unsigned both = NMO_ENGINE_PARTICLE_EVOLVE_COLOR | NMO_ENGINE_PARTICLE_EVOLVE_SIZE;
    bool simple = !wave && !animate && (in->evolutions & both) == both;
#ifdef NMO_PARTICLE_SOA
    bool tiled = simple && !in->interactors && !in->deflectors && delta > 0 &&
                 !(in->variances & NMO_ENGINE_PARTICLE_VARY_LIFESPAN) && e->particles.count >= 16;
    if (!tiled && e->packed) unpack_from(e, 0);
#else
    const bool tiled = false;
#endif
    if (in->interactors) eng_particle_apply_interactors(engine, e, in->interactors, delta);
    eng_particle_t *particles = e->particles.data;
    if (simple) {
        float lo[4] = {low.x, low.y, low.z, 0}, hi[4] = {high.x, high.y, high.z, 0};
        e->particles.count = tiled ? integrate_tiles(e, delta, lo, hi)
            : eng_particle_integrate_size_color(particles, e->particles.count, delta, lo, hi);
        low = (eng_vector_t){lo[0], lo[1], lo[2]};
        high = (eng_vector_t){hi[0], hi[1], hi[2]};
    } else
        e->particles.count = evolve_general(particles, e->particles.count, in, delta, wave, animate, &low, &high);
    eng_entity_set_user_box(engine, eng_entity_index(engine, e->entity), &low, &high, false);
    if (in->deflectors) {
        eng_particle_apply_deflectors(engine, e, in, delta);
    }
}
