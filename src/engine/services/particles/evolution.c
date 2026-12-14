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
    size_t kept = 0;
    for (size_t i = 0; i < e->particles.count; i++) {
        if (particles[i].life <= 0.0f) {
            continue; /* back to the pool */
        }
        /* Integrate into a local value, then write the survivor once. The
           destination never passes the next unread particle. */
        eng_particle_t next = particles[i];
        float dt = next.life < delta ? next.life : delta;
        include_position(&low, &high, next.pos);
        for (int c = 0; c < 3; c++) next.pos[c] += next.dir[c] * dt;
        if (!wave) {
            next.angle += next.dangle * dt;
            include_position(&low, &high, next.pos);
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
    e->particles.count = kept;
    eng_entity_set_user_box(engine, eng_entity_index(engine, e->entity), &low, &high, false);
    if (in->deflectors) {
        eng_particle_apply_deflectors(engine, e, in, delta);
    }
}
