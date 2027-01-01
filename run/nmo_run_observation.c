#include "nmo_run_observation.h"

#ifdef NMO_HAS_CHECKPOINT_PROBE

#include "nmo_engine.h"
#include "engine/nmo_engine_render.h"
#include "engine/nmo_engine_physics.h"

/* The body section begins on a 128-bit boundary. Every record has
 * eight blocks, so the hot loop never has a partial word to carry over. */
static void digest_body(run_digest_t *h, const nmo_physics_ivp_body_state_t *b)
{
    uint64_t flags = (uint64_t)b->present | ((uint64_t)b->fixed << 1);
    run_digest_block(h, b->entity, flags);
    run_digest_block(h, b->movement, run_double_bits(b->position[0]));
    run_digest_block(h, run_double_bits(b->position[1]), run_double_bits(b->position[2]));
    run_digest_block(h, run_double_bits(b->orientation[0]), run_double_bits(b->orientation[1]));
    run_digest_block(h, run_double_bits(b->orientation[2]), run_double_bits(b->orientation[3]));
    run_digest_block(h, run_double_bits(b->velocity[0]), run_double_bits(b->velocity[1]));
    run_digest_block(h, run_double_bits(b->velocity[2]), run_double_bits(b->angular_velocity[0]));
    run_digest_block(h, run_double_bits(b->angular_velocity[1]), run_double_bits(b->angular_velocity[2]));
    h->words += 16;
}

static bool run_digest_diagnostics(run_digest_t *h, nmo_engine_t *engine,
                                   const nmo_physics_ivp_t *physics)
{
    nmo_engine_diagnostic_summary_t e;
    nmo_physics_ivp_diagnostic_t p = {0};
    if (!nmo_engine_diagnostic_summary(engine, &e) ||
        (physics && !nmo_physics_ivp_diagnostic(physics, &p))) return false;
    run_digest_word(h, e.time_bits);
    run_digest_word(h, e.random_state);
    run_digest_word(h, e.next_engine_id);
    run_digest_word(h, e.live_object_count);
    run_digest_word(h, e.pending_message_count);
    run_digest_word(h, e.pending_message_hash);
    run_digest_word(h, e.received_message_count);
    run_digest_word(h, e.received_message_hash);
    run_digest_word(h, e.delayed_link_count);
    run_digest_word(h, e.delayed_link_hash);
    run_digest_word(h, e.wait_count);
    run_digest_word(h, e.wait_hash);
    run_digest_word(h, e.active_script_count);
    run_digest_word(h, e.active_behavior_count);
    run_digest_word(h, e.joint_count);
    run_digest_word(h, p.has_env);
    run_digest_word(h, p.time_bits);
    run_digest_word(h, p.next_psi_time_bits);
    run_digest_word(h, (uint32_t)p.movement_check_countdown);
    run_digest_word(h, p.joint_count);
    run_digest_word(h, p.liquid_count);
    return true;
}

/* Canonical proof is independent of reply suppression, bodies and omit_bodies.
 * Use the raw camera and both positions, before projection and differencing. */
bool run_digest_state(const run_node_world_t *world, const nmo_physics_ivp_t *physics,
                      const char *patterns, run_pool_observation_t *out)
{
    nmo_engine_t *engine = world->engine;
    const run_control_t *c = world->control;
    const run_steer_t *s = world->steer;
    const run_gameplay_t *g = &world->progress->gameplay;
    run_digest_t h = {0};
    run_digest_word(&h, nmo_engine_frame(engine));
    run_digest_f64(&h, nmo_engine_time(engine));
    run_digest_word(&h, g->deaths);
    run_digest_word(&h, g->death_messages);
    run_digest_word(&h, g->death_frame);
    run_digest_word(&h, g->checkpoints);
    run_digest_word(&h, g->checkpoint_frame);
    run_digest_word(&h, g->finished);
    if (g->pickup_count || g->pickup_overflow) {
        run_digest_word(&h, g->pickup_overflow);
        run_digest_word(&h, g->pickup_count);
        if (g->life_hit_step && g->life_hit_step == nmo_engine_frame(engine))
            run_digest_word(&h, g->life_hit_step);
        for (unsigned i = 0; i < g->pickup_count; ++i) {
            const run_pickup_t *p = &g->pickups[i];
            run_digest_f32(&h, p->x);
            run_digest_f32(&h, p->y);
            run_digest_f32(&h, p->z);
            run_digest_word(&h, p->life);
            run_digest_word(&h, p->pieces);
        }
    }
    run_digest_word(&h, c->has_grounded);
    if (c->has_grounded)
        for (int i = 0; i < 3; ++i) run_digest_f32(&h, c->grounded[i]);
    run_digest_word(&h, c->ball);
    if (c->ball) {
        run_digest_name(&h, nmo_engine_object_name(engine, c->ball));
        for (int i = 0; i < 3; ++i) {
            run_digest_f32(&h, c->at[i]);
            run_digest_f32(&h, c->before[i]);
        }
    }
    run_digest_word(&h, c->steering);
    run_digest_word(&h, c->steering ? s->last_keys : c->keys);
    if (c->steering) {
        run_digest_word(&h, (uint64_t)s->next);
        run_digest_word(&h, (uint64_t)s->route.count);
    }
    run_digest_word(&h, world->has_camera);
    if (world->has_camera)
        for (int i = 0; i < 16; ++i) run_digest_f32(&h, world->camera[i]);

    int32_t bodies = nmo_engine_physics_object_count(engine);
    for (int32_t i = 0; i < bodies; ++i) {
        nmo_engine_physics_object_t object;
        float m[16];
        if (!nmo_engine_physics_object_at(engine, i, &object)) return false;
        if (object.fixed || !nmo_engine_entity_world_matrix(engine, object.entity, m)) continue;
        run_digest_word(&h, object.entity);
        run_digest_name(&h, nmo_engine_object_name(engine, object.entity));
        for (int k = 0; k < 16; ++k) run_digest_f32(&h, m[k]);
    }
    run_digest_word(&h, 0); /* IDs are nonzero */
    size_t count = nmo_physics_ivp_body_count(physics);
    run_digest_word(&h, count);
    if (h.words & 1) run_digest_word(&h, 0);
    enum { BATCH = 16 };
    nmo_physics_ivp_body_state_t batch[BATCH];
    for (size_t i = 0; i < count;) {
        size_t n = count - i < BATCH ? count - i : BATCH;
        if (!nmo_physics_ivp_body_states(physics, i, n, batch)) return false;
        for (size_t k = 0; k < n; ++k) digest_body(&h, &batch[k]);
        i += n;
    }
    if (c->report_ivp >= 2 && !run_digest_diagnostics(&h, engine, physics)) return false;

    nmo_object_id_t match = run_unique_observed(engine, patterns);
    size_t entities = match ? 1 : patterns ? nmo_engine_entity_count(engine) : 0;
    for (size_t i = 0; i < entities; ++i) {
        nmo_object_id_t id = match ? match : nmo_engine_entity_id(engine, i);
        const char *name = nmo_engine_object_name(engine, id);
        float m[16];
        if (!run_observe_matches(patterns, name) ||
            !nmo_engine_entity_world_matrix(engine, id, m)) continue;
        run_digest_word(&h, id);
        run_digest_name(&h, name);
        run_digest_word(&h, nmo_engine_object_is_visible(engine, id));
        for (int k = 0; k < 16; ++k) run_digest_f32(&h, m[k]);
    }
    *out = run_digest_finish(h);
    return true;
}
#endif
