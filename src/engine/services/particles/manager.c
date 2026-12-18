/** @file manager.c Emitter lifetime, seeded random streams and frame scheduling. */

#include "particles_internal.h"
#include <math.h>

/* In region worlds reserve a bounded prefix of dormant emitters. The
 * emitter count alone publishes a slot. Its arrays already belong to
 * the receiving world, including when the sender activated it later. */
static size_t emitter_slots(const eng_particles_t *state)
{
#ifdef NMO_COW_ENABLED
    if (state->reserved > state->emitters.count) return state->reserved;
#endif
    return state->emitters.count;
}

static void particle_manager_destroy(nmo_engine_t *engine, void *state)
{
    (void)engine;
    eng_particles_t *particles = state;
    for (size_t i = 0; i < emitter_slots(particles); i++) {
        nmo_array_dispose(&NMO_ARRAY_DATA(eng_emitter_t, &particles->emitters)[i].particles);
        nmo_array_dispose(&NMO_ARRAY_DATA(eng_emitter_t, &particles->emitters)[i].impacts);
    }
    nmo_array_dispose(&particles->emitters);
}

static eng_particles_t *particle_state(const nmo_engine_t *engine);

static void render_emitter(nmo_engine_t *engine, nmo_object_id_t entity, int32_t node, bool transparent)
{
    (void)entity;
    (void)transparent;
    const eng_particles_t *state = eng_particles_state(engine);
    for (size_t i = 0; eng_render_scene_view(engine) != NULL && i < state->emitters.count; i++) {
        if (NMO_ARRAY_DATA(eng_emitter_t, &state->emitters)[i].node == node) {
            eng_particle_draw(engine, &NMO_ARRAY_DATA(eng_emitter_t, &state->emitters)[i], eng_render_scene_view(engine));
            return;
        }
    }
}

static void particle_manager_render(nmo_engine_t *engine, void *state, eng_render_stage_t stage,
                                    const eng_render_args_t *args)
{
    (void)args;
    if (stage != ENG_RENDER_PREPARE) {
        return;
    }
    const eng_particles_t *particles = state;
    for (size_t i = 0; i < particles->emitters.count; i++) {
        const eng_emitter_t *e = &NMO_ARRAY_DATA(eng_emitter_t, &particles->emitters)[i];
        if (e->shown && e->entity != 0) {
            eng_entity_callback_t callback = {e->entity, ENG_ENTITY_POST_RENDER, render_emitter, e->node, true, NULL};
            eng_add_entity_callback(engine, &callback);
        }
    }
}

/* ParticleManager */
#ifdef NMO_COW_ENABLED
static void visit_particles(const nmo_engine_t *engine, const void *state, eng_transfer_visitor_t *v)
{
    (void)engine;
    const eng_particles_t *systems = state;
    const eng_emitter_t *items = NMO_ARRAY_DATA(eng_emitter_t, &systems->emitters);
    ENG_TRANSFER(v, systems->emitters.count);
    for (size_t i = 0; i < emitter_slots(systems); ++i) {
        const eng_emitter_t *em = &items[i];
        v->visit(v, em, offsetof(eng_emitter_t, particles));
        ENG_TRANSFER(v, em->particles.count);
        v->visit(v, em->particles.data, em->particles.capacity * sizeof(eng_particle_t));
        ENG_TRANSFER(v, em->impacts.count);
        v->visit(v, em->impacts.data, em->impacts.capacity * sizeof(nmo_engine_particle_impact_t));
        ENG_TRANSFER(v, em->current_impact);
    }
}
#endif

static const eng_manager_desc_t particle_manager = {
#ifdef NMO_COW_ENABLED
    .visit_transfer = visit_particles,
#endif
    .name = "Particle Manager",
    .state_size = sizeof(eng_particles_t),
    .slot = ENG_MANAGER_SLOT_PARTICLES,
    .destroy = particle_manager_destroy,
    .render = particle_manager_render,
};

static eng_particles_t *particle_state(const nmo_engine_t *engine)
{
    return eng_manager_slot_state(engine, ENG_MANAGER_SLOT_PARTICLES);
}

const eng_particles_t *eng_particles_state(const nmo_engine_t *engine)
{
    return particle_state(engine);
}

nmo_status_t nmo_engine_particles_register(nmo_engine_t *engine)
{
    return eng_add_manager(engine, &particle_manager, NULL);
}

static eng_emitter_t *emitter_find(const nmo_engine_block_t *block)
{
    eng_particles_t *state = block != NULL ? particle_state(block->engine) : NULL;
    for (size_t i = 0; state != NULL && i < state->emitters.count; i++) {
        if (NMO_ARRAY_DATA(eng_emitter_t, &state->emitters)[i].node == block->node) {
            return &NMO_ARRAY_DATA(eng_emitter_t, &state->emitters)[i];
        }
    }
    return NULL;
}

static uint32_t emitter_seed_bytes(uint32_t hash, const void *bytes, size_t size)
{
    const unsigned char *p = (const unsigned char *)bytes;
    for (size_t i = 0; i < size; i++) {
        hash = (hash ^ p[i]) * 16777619u; /* FNV-1a */
    }
    return hash;
}

static uint32_t emitter_seed_text(uint32_t hash, const char *text)
{
    hash = emitter_seed_bytes(hash, text != NULL ? text : "", text != NULL ? strlen(text) : 0u);
    return emitter_seed_bytes(hash, "", 1u);
}

/*
 * Where an emitter's random numbers start: from the run's seed and the
 * emitter's place in the game (its owner's name, and the names and positions
 * of the block and the graphs holding it), not from engine indexes or object
 * ids. Objects added to a file elsewhere then leave the particles unchanged,
 * so two runs of a game and a mod of it compare frame by frame.
 */
static uint32_t emitter_seed(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = b->engine;
    uint32_t hash = emitter_seed_bytes(2166136261u, &engine->options.random_seed,
                                       sizeof(engine->options.random_seed));
    hash = emitter_seed_text(hash, nmo_engine_object_name(engine, NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[b->node].owner));
    for (int32_t n = b->node; n >= 0; n = NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[n].parent) {
        const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[n];
        hash = emitter_seed_text(hash, nmo_engine_object_name(engine, node->id));
        uint32_t position = 0;
        if (node->parent >= 0) {
            const eng_node_t *parent = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node->parent];
            for (uint32_t i = 0; i < parent->child_count; i++) {
                if (*eng_index(engine, parent->first_child + i) == n) {
                    position = i;
                    break;
                }
            }
        }
        hash = emitter_seed_bytes(hash, &position, sizeof(position));
    }
    return 0x9e3779b9u ^ hash;
}

bool nmo_engine_block_prepare_particles(nmo_engine_block_t *block)
{
    if (block == NULL) {
        return false;
    }
    if (emitter_find(block) != NULL) {
        return true;
    }
    eng_particles_t *state = particle_state(block->engine);
    eng_emitter_t *emitter = NULL;
    if (!state) return false;
#ifdef NMO_COW_ENABLED
    if (!state->emitters.capacity && block->engine->runtime_region &&
        NMO_ARRAY_RESERVE(eng_emitter_t, &state->emitters, 64, block->engine->world_allocator)) {
        state->reserved = state->emitters.capacity;
        memset(state->emitters.data, 0, state->reserved * sizeof(*emitter));
        for (size_t i = 0; i < state->reserved; ++i) {
            eng_emitter_t *slot = &NMO_ARRAY_DATA(eng_emitter_t, &state->emitters)[i];
            if (!NMO_ARRAY_RESERVE(eng_particle_t, &slot->particles, 128,
                                   block->engine->world_allocator)) break;
        }
    }
    if (state->emitters.count < state->reserved) {
        emitter = &NMO_ARRAY_DATA(eng_emitter_t, &state->emitters)[state->emitters.count++];
    } else
#endif
    if (!NMO_ARRAY_PUSH(&state->emitters, block->engine->world_allocator, emitter)) {
        return false;
    }
    emitter->node = block->node;
    emitter->random = emitter_seed(block);
    return true;
}

void nmo_engine_block_reset_particles(nmo_engine_block_t *block)
{
    eng_emitter_t *emitter = emitter_find(block);
    if (emitter != NULL) {
        emitter->particles.count = 0;
        emitter->packed = 0;
    }
}

void nmo_engine_block_show_particles(nmo_engine_block_t *block, bool shown)
{
    eng_emitter_t *emitter = emitter_find(block);
    if (emitter != NULL) {
        emitter->shown = shown;
    }
}

void nmo_engine_block_set_particle_target(nmo_engine_block_t *block, nmo_object_id_t target)
{
    eng_emitter_t *emitter = emitter_find(block);
    if (emitter != NULL) {
        emitter->entity = target;
    }
}

void nmo_engine_block_set_particle_appearance(nmo_engine_block_t *block, nmo_object_id_t texture,
    int32_t render_mode, int32_t source_blend, int32_t dest_blend, int32_t frame_count)
{
    eng_emitter_t *emitter = emitter_find(block);
    if (emitter != NULL) {
        emitter->texture = texture;
        emitter->render_mode = render_mode;
        emitter->source_blend = source_blend;
        emitter->dest_blend = dest_blend;
        emitter->frame_count = frame_count;
    }
}

bool nmo_engine_block_next_particle_impact(nmo_engine_block_t *block, nmo_engine_particle_impact_t *impact)
{
    eng_emitter_t *emitter = emitter_find(block);
    if (emitter == NULL || impact == NULL || emitter->current_impact >= emitter->impacts.count) {
        return false;
    }
    *impact = NMO_ARRAY_DATA(nmo_engine_particle_impact_t, &emitter->impacts)[emitter->current_impact++];
    return true;
}

bool nmo_engine_block_has_particles(const nmo_engine_block_t *block)
{
    const eng_emitter_t *emitter = emitter_find(block);
    return emitter != NULL && emitter->particles.count != 0;
}

static bool step_particles(nmo_engine_block_t *block, eng_emitter_t *emitter, nmo_engine_particle_shape_t shape,
    const nmo_engine_particle_settings_t *settings, const nmo_engine_particle_emission_t *emission,
    float delta, bool emitting, float *emission_time, const nmo_engine_particle_batch_t *batch)
{
    if (emitter == NULL || settings == NULL || emission == NULL || emission_time == NULL) {
        return false;
    }
    nmo_engine_t *engine = block->engine;
    if (emitter->updated == engine->frame + 1) {
        return false;
    }
    emitter->updated = engine->frame + 1;
    if (emitting && shape == NMO_ENGINE_PARTICLE_TIME_POINT) {
        eng_particle_spawn_trail(engine, emitter, settings, emission, delta);
    } else if (emitting) {
        float delay = batch ? batch->delay : emission->delay != NULL && emission->delay->read_delay != NULL
            ? emission->delay->read_delay(emission->user)
            : 0.0f;
        float variance = batch ? batch->variance : emission->delay != NULL && emission->delay->read_delay_variance != NULL
            ? emission->delay->read_delay_variance(emission->user)
            : 0.0f;
        delay += variance * eng_particle_rand(emitter);
        if (delay > 0.0f) {
            while (*emission_time >= delay) {
                float before = *emission_time;
                *emission_time -= delay;
                if (!(*emission_time < before)) {
                    /* Below the accumulator's precision, subtraction can no
                     * longer consume a tick. Fill only the remaining slots,
                     * stopping on zero emission or allocation failure. */
                    *emission_time = isfinite(before) ? fmodf(before, delay) : 0.0f;
                    size_t count;
                    do {
                        count = emitter->particles.count;
                        eng_particle_spawn(engine, emitter, settings, shape, emission->limit);
                    } while (emitter->particles.count > count);
                    break;
                }
                eng_particle_spawn(engine, emitter, settings, shape, emission->limit);
            }
        } else {
            eng_particle_spawn(engine, emitter, settings, shape, emission->limit);
        }
    }
    eng_particle_evolve(engine, emitter, settings, delta, shape == NMO_ENGINE_PARTICLE_WAVE);
    return true;
}

bool nmo_engine_block_step_particles(nmo_engine_block_t *block, nmo_engine_particle_shape_t shape,
    const nmo_engine_particle_settings_t *settings, const nmo_engine_particle_emission_t *emission,
    float delta, bool emitting, float *emission_time)
{
    return step_particles(block, emitter_find(block), shape, settings, emission, delta, emitting, emission_time, NULL);
}

bool nmo_engine_block_step_particle_batch(nmo_engine_block_t *block, nmo_engine_particle_shape_t shape,
    const nmo_engine_particle_batch_t *batch, float delta, bool emitting, float *emission_time)
{
    if (!block || !batch || !emission_time || shape == NMO_ENGINE_PARTICLE_TIME_POINT) return false;
    nmo_object_id_t target = nmo_engine_block_target(block);
    eng_emitter_t *e = emitter_find(block);
    if (!e) return false;
    e->entity = target;
    e->texture = batch->texture;
    e->render_mode = batch->settings.render_mode;
    e->source_blend = batch->source_blend;
    e->dest_blend = batch->dest_blend;
    e->frame_count = batch->settings.frame_count;
    const nmo_engine_particle_emission_t emission = {.limit = batch->limit};
    return step_particles(block, e, shape, &batch->settings, &emission, delta, emitting, emission_time, batch);
}
