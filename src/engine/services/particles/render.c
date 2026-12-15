/** @file render.c Particle draw geometry, texture frames and blend state. */

#include "particles_internal.h"

#include "object/nmo_object_enum_defs.h"

#include <math.h>

static uint32_t particle_color(const float c[4])
{
    uint32_t argb = 0;
    for (int i = 0; i < 4; i++) {
        float v = c[i] < 0.0f ? 0.0f : c[i] > 1.0f ? 1.0f : c[i];
        argb |= (uint32_t)(v * 255.0f + 0.5f) << (i == 3 ? 24 : 16 - 8 * i);
    }
    return argb;
}

static bool push_vertex(nmo_engine_t *engine, const float pos[3], float u, float v, uint32_t color)
{
    nmo_engine_vertex_t *vertex = NULL;
    if (!((vertex = eng_render_push_vertex(engine)) != NULL)) {
        return false;
    }
    *vertex = (nmo_engine_vertex_t){pos[0], pos[1], pos[2], u, v, color, 0.0f, 0.0f, 0.0f};
    return true;
}

/* A particle's color one move ago */
static uint32_t particle_old_color(const eng_particle_t *p)
{
    float old[4];
    for (int c = 0; c < 4; c++) {
        old[c] = p->color[c] - p->dcolor[c] * p->dt;
    }
    return particle_color(old);
}

/* RenderParticles_L: a line from where the particle was, in its color then, to ahead of it by its
   latency */
static void draw_line(nmo_engine_t *engine, const eng_particle_t *p)
{
    float from[3], to[3];
    for (int c = 0; c < 3; c++) {
        from[c] = p->pos[c] - p->dir[c] * p->dt;
        to[c] = p->pos[c] + p->dir[c] * p->angle;
    }
    push_vertex(engine, from, 0.0f, 0.0f, particle_old_color(p));
    push_vertex(engine, to, 0.0f, 0.0f, particle_color(p->color));
}

/* RenderParticles_OS: a quad stretched from where the particle was (at its size then) to ahead
   of it by its latency, its width across the view */
static void draw_oriented_sprite(nmo_engine_t *engine, const eng_particle_t *p, const float eye_z[3],
                                 float u0, float v0, float step)
{
    eng_vector_t old = {p->pos[0] - p->dir[0] * p->dt, p->pos[1] - p->dir[1] * p->dt,
                        p->pos[2] - p->dir[2] * p->dt};
    float old_size = p->size - p->dsize * p->dt;
    eng_vector_t pos = {p->pos[0] + p->dir[0] * p->angle, p->pos[1] + p->dir[1] * p->angle,
                        p->pos[2] + p->dir[2] * p->angle};
    eng_vector_t vv = {pos.x - old.x, pos.y - old.y, pos.z - old.z};
    eng_vector_normalize(&vv);
    eng_vector_t ww = {eye_z[1] * vv.z - eye_z[2] * vv.y, eye_z[2] * vv.x - eye_z[0] * vv.z,
                       eye_z[0] * vv.y - eye_z[1] * vv.x};
    eng_vector_normalize(&ww);
    float q[4][3];
    const float along[4] = {p->size, p->size, -old_size, -old_size};
    const float across[4] = {p->size, -p->size, -old_size, old_size};
    for (int k = 0; k < 4; k++) {
        const eng_vector_t *at = k < 2 ? &pos : &old;
        q[k][0] = at->x + vv.x * along[k] + ww.x * across[k];
        q[k][1] = at->y + vv.y * along[k] + ww.y * across[k];
        q[k][2] = at->z + vv.z * along[k] + ww.z * across[k];
    }
    const float uv[4][2] = {{u0, v0}, {u0 + step, v0}, {u0 + step, v0 + step}, {u0, v0 + step}};
    uint32_t color = particle_color(p->color), old_color = particle_old_color(p);
    static const int order[6] = {0, 1, 2, 0, 2, 3};
    for (int k = 0; k < 6; k++) {
        int i = order[k];
        push_vertex(engine, q[i], uv[i][0], uv[i][1], i < 2 ? color : old_color);
    }
}

/*
 * The render callbacks of the shown emitters: Line a line a particle,
 * Orientable Sprite a quad along its motion, Fast Sprite a triangle and
 * Sprite (and the other sprite modes) a quad, each facing the eye and turned
 * by its angle; frames of a texture grid as its animation.
 */
/* RenderParticles_*: the emitter's particles as its render mode draws them (its entity's post render
   callback, so they draw where the entity renders, a render-last one among the transparent objects) */
void eng_particle_draw(nmo_engine_t *engine, const eng_emitter_t *e, const float view[16])
{
    const float right[3] = {view[0], view[1], view[2]}, up[3] = {view[4], view[5], view[6]};
    const float eye_z[3] = {view[8], view[9], view[10]};
    int32_t entity = e->entity != 0 ? eng_entity_index(engine, e->entity) : -1;
    if (!e->shown || e->particles.count == 0 || entity < 0 || !eng_in_scene(engine, e->entity) ||
        !nmo_engine_object_is_visible(engine, e->entity)) {
        return;
    }
    bool line = e->render_mode == NMO_ENGINE_PARTICLE_DRAW_LINE;
    bool fast = e->render_mode == NMO_ENGINE_PARTICLE_DRAW_FAST_SPRITE;
    float step = 1.0f;
    int grid = 0;
    if (e->frame_count > 1) {
        grid = 1 + (int)sqrtf((float)(e->frame_count - 1));
        step = 1.0f / (float)grid;
    }
    int32_t first = (int32_t)eng_render_vertex_count(engine);
    for (size_t k = 0; k < e->particles.count; k++) {
        eng_particle_t scratch;
        const eng_particle_t *p = eng_particle_read(e, k, &scratch);
        if (line) {
            draw_line(engine, p);
            continue;
        }
        float u0 = 0.0f, v0 = 0.0f;
        if (grid > 0) {
            u0 = (float)(p->frame % grid) * step;
            v0 = (float)(p->frame / grid) * step;
        }
        if (e->render_mode == NMO_ENGINE_PARTICLE_DRAW_ORIENTED_SPRITE) {
            draw_oriented_sprite(engine, p, eye_z, u0, v0, step);
            continue;
        }
        float cr[3], cu[3];
        float ca = cosf(p->angle), sa = sinf(p->angle);
        for (int c = 0; c < 3; c++) {
            float r = right[c] * p->size * 0.5f, u = up[c] * p->size * 0.5f;
            cr[c] = p->angle != 0.0f ? r * ca - u * sa : r;
            cu[c] = p->angle != 0.0f ? r * sa + u * ca : u;
        }
        uint32_t color = particle_color(p->color);
        float a[3], bb[3], c3[3];
        for (int c = 0; c < 3; c++) {
            a[c] = p->pos[c] + cu[c];
            bb[c] = p->pos[c] + cr[c] - cu[c];
            c3[c] = p->pos[c] - cr[c] - cu[c];
        }
        if (fast) {
            push_vertex(engine, a, u0 + step * 0.5f, v0, color);
            push_vertex(engine, bb, u0 + step, v0 + step, color);
            push_vertex(engine, c3, u0, v0 + step, color);
            continue;
        }
        float tl[3], tr[3], br[3], bl[3];
        for (int c = 0; c < 3; c++) {
            tl[c] = p->pos[c] - cr[c] + cu[c];
            tr[c] = p->pos[c] + cr[c] + cu[c];
            br[c] = p->pos[c] + cr[c] - cu[c];
            bl[c] = p->pos[c] - cr[c] - cu[c];
        }
        push_vertex(engine, tl, u0, v0, color);
        push_vertex(engine, tr, u0 + step, v0, color);
        push_vertex(engine, br, u0 + step, v0 + step, color);
        push_vertex(engine, tl, u0, v0, color);
        push_vertex(engine, br, u0 + step, v0 + step, color);
        push_vertex(engine, bl, u0, v0 + step, color);
    }
    nmo_engine_draw_t *draw = eng_render_push(engine);
    if (draw == NULL) {
        return;
    }
    draw->kind = line ? NMO_ENGINE_DRAW_LINES : NMO_ENGINE_DRAW_TRIANGLES;
    draw->object = e->entity;
    draw->first_vertex = first;
    draw->vertex_count = (int32_t)eng_render_vertex_count(engine) - first;
    draw->source_blend = e->source_blend;
    draw->dest_blend = e->dest_blend;
    if (line) {
        /* no texture; blending unless the destination factor is zero */
        draw->blend = e->dest_blend != VXBLEND_ZERO;
    } else {
        draw->texture = e->texture;
        draw->alpha_test = eng_texture_keyed(engine, e->texture);
        /* SetState: no blending for an opaque destination factor */
        draw->blend = !(e->dest_blend == VXBLEND_ZERO &&
                        (e->source_blend == VXBLEND_SRCALPHA || e->source_blend == VXBLEND_SRCCOLOR ||
                         e->source_blend == VXBLEND_ONE));
    }
    draw->transparent = true;
    const float *center4 = eng_entity_at(engine, entity)->world.m[3];
    eng_vector_t center = {center4[0], center4[1], center4[2]};
    draw->world[0] = draw->world[5] = draw->world[10] = draw->world[15] = 1.0f;
    draw->world[12] = center.x, draw->world[13] = center.y, draw->world[14] = center.z;
}
