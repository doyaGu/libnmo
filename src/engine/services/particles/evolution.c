/** @file evolution.c Particle integration, lifetimes and incremental bounds. */

#include "particles_internal.h"

#include <math.h>

/* ParticleEmitter::UpdateParticles, the interactors first, the deflectors last: then the emitter's
   box (SetBoundingBox, in the world) is where its living particles were and went, which an emitter
   whose particles all died leaves inverted. A wave emitter's UpdateParticles2 neither turns nor
   moves them (the box is where they were) */
void eng_particle_evolve(nmo_engine_t *engine, eng_emitter_t *e, const nmo_engine_particle_settings_t *in, float delta,
                             bool wave)
{
    e->impacts.count = 0; /* m_Impacts.Clear() */
    e->current_impact = 0;
    if (e->particles.count == 0) {
        return; /* no particles yet: nothing to do */
    }
    eng_particle_apply_interactors(engine, e, in->interactors, delta);
    eng_vector_t low = {100000.0f, 100000.0f, 100000.0f}, high = {-100000.0f, -100000.0f, -100000.0f};
    size_t kept = 0;
    for (size_t i = 0; i < e->particles.count; i++) {
        eng_particle_t *p = &NMO_ARRAY_DATA(eng_particle_t, &e->particles)[i];
        if (p->life <= 0.0f) {
            continue; /* back to the pool */
        }
        float dt = p->life < delta ? p->life : delta;
        if (!wave) {
            p->angle += p->dangle * dt;
        }
        for (int moved = 0; moved < (wave ? 1 : 2); moved++) {
            low = (eng_vector_t){p->pos[0] < low.x ? p->pos[0] : low.x, p->pos[1] < low.y ? p->pos[1] : low.y,
                                 p->pos[2] < low.z ? p->pos[2] : low.z};
            high = (eng_vector_t){high.x < p->pos[0] ? p->pos[0] : high.x, high.y < p->pos[1] ? p->pos[1] : high.y,
                                  high.z < p->pos[2] ? p->pos[2] : high.z};
            for (int c = 0; moved == 0 && c < 3; c++) {
                p->pos[c] += p->dir[c] * dt;
            }
        }
        if (in->evolutions & NMO_ENGINE_PARTICLE_EVOLVE_COLOR) {
            for (int c = 0; c < 4; c++) {
                p->color[c] += p->dcolor[c] * dt;
                p->color[c] = p->color[c] < 0.0f ? 0.0f : p->color[c] > 1.0f ? 1.0f : p->color[c];
            }
        }
        if (in->evolutions & NMO_ENGINE_PARTICLE_EVOLVE_SIZE) {
            p->size += p->dsize * dt;
        }
        if (p->dframe_time != 0.0f && (in->evolutions & NMO_ENGINE_PARTICLE_EVOLVE_TEXTURE) && in->render_mode != NMO_ENGINE_PARTICLE_DRAW_OBJECT) {
            p->frame_time += dt;
            float step = fabsf(p->dframe_time);
            int dir = p->dframe_time < 0.0f ? -1 : 1;
            while (p->frame_time > step) {
                p->frame += dir;
                if (p->frame >= in->frame_count) {
                    p->frame = in->frame_loop == NMO_ENGINE_PARTICLE_FRAMES_LOOP ? 0 : in->frame_count - (in->frame_loop == NMO_ENGINE_PARTICLE_FRAMES_PING_PONG ? 2 : 1);
                    if (in->frame_loop == NMO_ENGINE_PARTICLE_FRAMES_PING_PONG) {
                        p->dframe_time = -p->dframe_time;
                    }
                } else if (p->frame < 0) {
                    p->frame = in->frame_loop == NMO_ENGINE_PARTICLE_FRAMES_LOOP ? in->frame_count - 1 : in->frame_loop == NMO_ENGINE_PARTICLE_FRAMES_PING_PONG ? 1 : 0;
                    if (in->frame_loop == NMO_ENGINE_PARTICLE_FRAMES_PING_PONG) {
                        p->dframe_time = -p->dframe_time;
                    }
                }
                p->frame_time -= step;
            }
        }
        p->life -= dt;
        p->dt = dt;
        NMO_ARRAY_DATA(eng_particle_t, &e->particles)[kept++] = *p;
    }
    e->particles.count = kept;
    eng_entity_set_user_box(engine, eng_entity_index(engine, e->entity), &low, &high, false);
    if (in->deflectors) {
        eng_particle_apply_deflectors(engine, e, in, delta);
    }
}
